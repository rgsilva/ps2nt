/* ps2arc launcher (part A): runs under the Sony EE kernel. Sets the video mode, loads the IOP
 * modules (USB, file systems, nthid.irx, ntbridge.irx), reads PS2NT.CFG through the bridge, opens
 * the log file and the bridge slots (disk image, CD-ROM image, NVRAM file, setup disk) and hands the
 * machine to the firmware (part B). Without PS2NT.CFG it stops.
 * Arguments: argv[0] gives the launcher directory ("host:", "mass:/PS2NT/"); an argument
 * "bootdir=DIR" replaces it (PCSX2 -gameargs: the launcher started over HostFs acts as if started
 * from DIR). A directory other than host: resets the IOP and loads the embedded modules. */
#include <kernel.h>
#include <sifrpc.h>
#include <loadfile.h>
#include <iopcontrol.h>
#include <sbv_patches.h>
#include <graph.h>
#include <gs_psm.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdlib.h>
#include "../common/bootinfo.h"
#include "../common/gscons.h"
#include "../common/gsvideo.h"
#include "../../iop/ntbridge/ntbridge.h"
#include "../../iop/ntbridge/ntbsnd.h"

#ifndef PS2ARC_PAUSE
#define PS2ARC_PAUSE 0
#endif
#ifndef PS2ARC_BOOTDIR
#define PS2ARC_BOOTDIR "host:"
#endif
#ifndef PS2ARC_DIAG
#define PS2ARC_DIAG 0
#endif
#ifndef PS2ARC_USBD
#define PS2ARC_USBD "stock"
#endif
#define USBD_NAME "usbd (" PS2ARC_USBD ")"

#define SIF_SYSREG_SUBADDR 0x80000000

extern unsigned char fw_blob[], fw_blob_end[];
extern void takeover(const struct bootinfo *bi, const void *blob, unsigned len) __attribute__((noreturn));

/* embedded IOP modules (irx.S) */
#define IRX(n) extern unsigned char irx_##n[], irx_##n##_end[];
IRX(iomanX) IRX(usbd) IRX(bdm) IRX(bdmfs_fatfs) IRX(usbmass_bd) IRX(nthid) IRX(ntbridge)
IRX(sio2man) IRX(padman) IRX(nttty)
IRX(ps2dev9) IRX(netman) IRX(ntnet) IRX(smap)
IRX(libsd) IRX(audsrv)

static struct bootinfo bi __attribute__((aligned(64)));
static unsigned char xbuf[NTB_BUFSIZE] __attribute__((aligned(64)));
static SifRpcClientData_t cd __attribute__((aligned(64)));
static char bootdir[64];
static int have_bridge, log_on;
static unsigned wait_s = 30;
static char ntbargs[96];
static int ntbargs_n;
static struct gscons_env cons_env = {0x10000000u, 0x20000000u, 0, 0, 0, 0, 0, 0, 0};
static struct gsvideo vid;
static struct gsvgeo geo;

/* launcher lines until the log file is open; then each line goes to it at once */
static char backlog[8192];
static unsigned backlog_n, backlog_lost;

static int br_call(unsigned op, unsigned slot, unsigned off, const void *in, unsigned len_in, unsigned len_out,
		   unsigned flags, struct ntb_rep *rep);

static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...)
{
	char line[256];
	unsigned n;
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(line, sizeof(line) - 3, fmt, ap);
	va_end(ap);
	printf("%s\n", line);
	n = strlen(line);
	if (log_on) {
		line[n] = '\n';
		br_call(NTB_LOG, 0, 0, line, n + 1, 0, NTB_LOG_FILEONLY, 0);
	} else if (backlog_n + n + 1 < sizeof(backlog)) {
		memcpy(backlog + backlog_n, line, n);
		backlog[backlog_n + n] = '\n';
		backlog_n += n + 1;
	} else {
		backlog_lost++;
	}
	strcpy(line + n, "\r\n");
	gscons_puts(line);
}

static int load_irx_args(const char *name, unsigned char *p, unsigned char *e, int alen, const char *args)
{
	int res = 0, id = SifExecModuleBuffer(p, (u32)(e - p), (u32)alen, args, &res);
	say("IOP module %-12s %6u bytes: id %d, result %d", name, (unsigned)(e - p), id, res);
	return id >= 0 && res != 1 ? 0 : -1;
}

static int load_irx(const char *name, unsigned char *p, unsigned char *e)
{
	return load_irx_args(name, p, e, 0, NULL);
}

static const char *cfg(const char *key);

/* built-in network adapter for NT (ntnet.irx on netman + smap): Mode B only; in Mode A ps2link
   owns the adapter */
static void net_load(int reset)
{
	const char *v = cfg("NET");
	if (!reset) {
		say("network for NT: off in Mode A (ps2link owns the network adapter; start from the pendrive)");
		return;
	}
	if (v && v[0] == '0') {
		say("network for NT: off (NET=0 in PS2NT.CFG)");
		return;
	}
	if (load_irx("ps2dev9", irx_ps2dev9, irx_ps2dev9_end) || load_irx("netman", irx_netman, irx_netman_end) ||
	    load_irx("ntnet", irx_ntnet, irx_ntnet_end)) {
		say("network for NT: off (no DEV9 expansion bay or network adapter)");
		return;
	}
	if (load_irx("smap", irx_smap, irx_smap_end))
		say("network for NT: smap did not start (no network adapter?)");
}

/* NTB_SNDINFO (flags NTB_SNDI_*): 0 = answered */
static int snd_info(unsigned flags, struct ntb_sndinfo *si)
{
	struct ntb_rep rep;
	int s = br_call(NTB_SNDINFO, 0, flags, 0, 0, sizeof(*si), 0, &rep);
	if (s != NTB_OK)
		return s ? s : -1;
	memcpy(si, xbuf + NTB_HDR, sizeof(*si));
	return si->magic == NTB_SNDINFO_MAGIC ? 0 : -1;
}

/* sound for NT (Mode A and Mode B): libsd.irx (ps2sdk freesd) and audsrv.irx, started by ntbridge
   (snd.c); every step and return code goes to the log */
static void snd_load(void)
{
	const char *v = cfg("SOUND");
	struct ntb_sndinfo si;
	unsigned free0;
	int s;
	if (v && v[0] == '0') {
		say("sound for NT: off (SOUND=0 in PS2NT.CFG)");
		return;
	}
	if ((s = snd_info(0, &si)) != 0) {
		say("sound for NT: off (ntbridge without sound ops: %d)", s);
		return;
	}
	free0 = si.iop_free;
	say("sound for NT: IOP free %u KB (largest %u KB); SPU2 bus setup %08x %08x %08x %08x; libsd %s, audsrv %s",
	    si.iop_free >> 10, si.iop_maxfree >> 10, si.ssbus[0], si.ssbus[1], si.ssbus[2], si.ssbus[3],
	    (si.flags & NTB_SNDF_LIBSD) ? "already there" : "not loaded", (si.flags & NTB_SNDF_AUDSRV) ? "already there" : "not loaded");
	if (!(si.flags & NTB_SNDF_LIBSD) && load_irx("libsd (freesd)", irx_libsd, irx_libsd_end)) {
		say("sound for NT: off (libsd.irx did not start)");
		return;
	}
	if (!(si.flags & NTB_SNDF_AUDSRV) && load_irx("audsrv", irx_audsrv, irx_audsrv_end)) {
		say("sound for NT: off (audsrv.irx did not start)");
		return;
	}
	if ((v = cfg("PS2SNDCAP")) != 0 && strlen(v) < 100) {
		/* test aid: the PCM given to audsrv also goes to this file (host: paths) */
		char p[192];
		struct ntb_rep rep;
		snprintf(p, sizeof(p), "%s%s", strchr(v, ':') ? "" : bootdir, v);
		br_call(NTB_SNDINFO, 0, NTB_SNDI_CAPTURE, p, strlen(p) + 1, sizeof(si), 0, &rep);
	}
	if ((s = snd_info(NTB_SNDI_INIT, &si)) != 0) {
		say("sound for NT: off (sound init call failed: %d)", s);
		return;
	}
	say("sound for NT: libsd %s, audsrv %s, audsrv_init %d, set_format %d, set_volume %d, feeder thread %d",
	    (si.flags & NTB_SNDF_LIBSD) ? "found" : "NOT FOUND", (si.flags & NTB_SNDF_AUDSRV) ? "found" : "NOT FOUND",
	    si.init_rc, si.fmt_rc, si.vol_rc, si.thread_id);
	say("sound for NT: SPU2 core0/1 attr %04x %04x -> %04x %04x, core1 admas %04x -> %04x, statx %04x -> %04x; "
	    "IOP DMA ch7 %08x",
	    si.spu_before[0], si.spu_before[1], si.spu_after[0], si.spu_after[1], si.spu_before[5], si.spu_after[5],
	    si.spu_before[3], si.spu_after[3], si.dma[1]);
	say("sound for NT: %s; IOP free %u KB after (largest %u KB): the sound modules and the ring take %u KB",
	    (si.flags & NTB_SNDF_READY) ? "READY" : "NOT READY", si.iop_free >> 10, si.iop_maxfree >> 10,
	    free0 > si.iop_free ? (free0 - si.iop_free) >> 10 : 0);
}

/* ---- bridge calls (ps2sdk SIF RPC) ---- */

static int br_call(unsigned op, unsigned slot, unsigned off, const void *in, unsigned len_in, unsigned len_out,
		   unsigned flags, struct ntb_rep *rep)
{
	struct ntb_req *q = (struct ntb_req *)xbuf;
	struct ntb_rep *r = (struct ntb_rep *)xbuf;
	static unsigned seq;
	unsigned ssize = NTB_HDR + ((len_in + 15) & ~15u), rsize = NTB_HDR + ((len_out + 15) & ~15u);
	memset(q, 0, sizeof(*q));
	q->magic = NTB_MAGIC;
	q->op = op;
	q->slot = slot;
	q->off_lo = off;
	q->len = op == NTB_READ ? len_out : len_in;
	q->flags = flags;
	q->seq = ++seq;
	if (in && len_in)
		memcpy(xbuf + NTB_HDR, in, len_in);
	if (SifCallRpc(&cd, op, 0, xbuf, ssize, xbuf, rsize, NULL, NULL) < 0)
		return -1;
	if (r->magic != NTB_MAGIC)
		return -1;
	if (rep)
		memcpy(rep, r, sizeof(*rep));
	return (int)r->status;
}

static int bridge_start(void)
{
	struct ntb_rep rep;
	int i;
	for (i = 0; i < 200; i++) {
		if (SifBindRpc(&cd, NTB_SID, 0) < 0)
			return -1;
		if (cd.server)
			break;
		nopdelay();
		nopdelay();
	}
	if (!cd.server) {
		say("ntbridge: no RPC server");
		return -1;
	}
	if (br_call(NTB_PING, 0, 0, 0, 0, 64, 0, &rep) != NTB_OK) {
		say("ntbridge: ping failed");
		return -1;
	}
	xbuf[NTB_HDR + 63] = 0;
	say("ntbridge: %s, protocol %u, keyboard %s", (char *)xbuf + NTB_HDR, rep.result,
	    (rep.kbdflags & 1) ? "open" : "not open");
	return 0;
}

static int last_err;

/* iomanX result of an open: mass: = bdmfs_fatfs (-FRESULT), else errno */
static const char *err_name(int r, const char *path)
{
	static const char *const fr[] = {"", " disk error", " FatFs internal error", " FatFs: no FAT/exFAT on the device",
		" no such file",
		" no such folder", " bad name", " denied", " exists", " bad object", " write protected", " bad drive",
		" FatFs: no volume mounted", " FatFs: no FAT/exFAT file system", "", " timeout", " locked",
		" out of memory", " too many files", " bad parameter"};
	if (!strncmp(path, "mass", 4) || !strncmp(path, "usb", 3)) {
		if (r == -19)
			return " no mass: device";
		if (r < 0 && r > -20)
			return fr[-r];
	}
	return r == -2 ? " no such file" : r == -19 ? " no such device" : r == -5 ? " I/O error" : "";
}

static void path_of(char *out, unsigned n, const char *name)
{
	if (strchr(name, ':'))
		snprintf(out, n, "%s", name);
	else
		snprintf(out, n, "%s%s", bootdir, name);
}

/* opens a slot; returns the size or -1; quiet: no line when the file is not there */
static int br_open_q(unsigned slot, const char *name, unsigned flags, int quiet)
{
	struct ntb_rep rep;
	char p[NTB_PATHMAX];
	static const char *const why[] = {"?", "size 0", "size not a multiple of 512",
		"the device empties files opened read/write (old ps2client?)", "test file failed",
		"size changed on open"};
	int st;
	path_of(p, sizeof(p), name);
	st = br_call(NTB_OPEN, slot, 0, p, strlen(p) + 1, 0, flags, &rep);
	if (st == NTB_EREFUSED) {
		say("bridge slot %u: %s: %u bytes: REFUSED: %s", slot, p, rep.size_lo,
		    why[rep.result < 6 ? rep.result : 0]);
		return -1;
	}
	if (st != NTB_OK) {
		last_err = (int)rep.result;
		if (!quiet)
			say("bridge slot %u: %s: cannot open (%d%s)", slot, p, (int)rep.result, err_name((int)rep.result, p));
		return -1;
	}
	say("bridge slot %u: %s: %u bytes (%u MB)%s", slot, p, rep.size_lo, rep.size_lo >> 20,
	    (flags & NTB_O_RDWR) ? ", read/write" : (flags & NTB_O_PUT) ? ", replaced whole" : "");
	return (int)rep.size_lo;
}

static int br_open(unsigned slot, const char *name, unsigned flags)
{
	return br_open_q(slot, name, flags, 0);
}

static int br_readall(unsigned slot, unsigned char *dst, unsigned len)
{
	unsigned done = 0;
	while (done < len) {
		unsigned n = len - done > NTB_MAXDATA ? NTB_MAXDATA : len - done;
		if (br_call(NTB_READ, slot, done, 0, 0, n, 0, 0) != NTB_OK)
			return -1;
		memcpy(dst + done, xbuf + NTB_HDR, n);
		done += n;
	}
	return 0;
}

/* PS2NT.CFG: NAME=value lines; '#' comments */
static char cfg_text[2048];
static const char *cfg(const char *name)
{
	static char val[128];
	const char *p = cfg_text;
	unsigned n = strlen(name);
	while (*p) {
		if (!strncmp(p, name, n) && p[n] == '=') {
			unsigned k = 0;
			p += n + 1;
			while (*p && *p != '\r' && *p != '\n' && k < sizeof(val) - 1)
				val[k++] = *p++;
			while (k && (val[k - 1] == ' ' || val[k - 1] == '\t'))
				k--;
			val[k] = 0;
			return k ? val : 0;
		}
		while (*p && *p != '\n')
			p++;
		if (*p)
			p++;
	}
	return 0;
}

static int read_cfg(int quiet)
{
	static int big_shown;
	int size = br_open_q(7, "PS2NT.CFG", NTB_O_READ, quiet);
	if (size >= (int)sizeof(cfg_text) && !big_shown++)
		say("%sPS2NT.CFG is %d bytes: too big (at most %u)", bootdir, size, (unsigned)sizeof(cfg_text) - 1);
	if (size <= 0 || size >= (int)sizeof(cfg_text))
		return -1;
	if (br_readall(7, (unsigned char *)cfg_text, (unsigned)size))
		return -1;
	cfg_text[size] = 0;
	return 0; /* slot 7 stays open: the firmware reads PS2NT.CFG options from it (mouse.c, wd.c) */
}

/* PS2NT.CFG LOG=name (default ps2nt-log.txt, 0 = off), LOGMAX=KB (default 4096) */
static void log_open(void)
{
	struct ntb_rep rep;
	const char *v = cfg("LOG");
	char p[NTB_PATHMAX];
	unsigned max = 0;
	if (v && v[0] == '0' && !v[1]) {
		say("log file: off (LOG=0)");
		return;
	}
	path_of(p, sizeof(p), v ? v : "ps2nt-log.txt");
	if ((v = cfg("LOGMAX")) != 0)
		max = (unsigned)strtoul(v, 0, 10) * 1024u;
	if (br_call(NTB_LOGFILE, 0, max, p, strlen(p) + 1, 0, 0, &rep) != NTB_OK) {
		say("log file %s: cannot open", p);
		return;
	}
	if (backlog_lost)
		say("launcher: %u lines before the log file did not fit the backlog", backlog_lost);
	if (backlog_n)
		br_call(NTB_LOG, 0, 0, backlog, backlog_n, 0, NTB_LOG_FILEONLY, 0);
	log_on = 1;
	say("log file %s: boot %u", p, rep.result);
}

/* ---- Mode B wait: PS2NT.CFG on the pendrive, USB state on the TV ---- */

static unsigned ms_now(void)
{
	static unsigned last, ms, frac;
	unsigned c, d;
	__asm__ volatile("mfc0 %0, $9" : "=r"(c));
	d = c - last;
	last = c;
	frac += d;
	ms += frac / 294912u;
	frac %= 294912u;
	return ms;
}

static char diag_txt[4096];
static char ttyl[6][80];
static unsigned ttyl_n, diag_seq, diag_vols, diag_storage;

/* prints one line of at most 78 columns per row */
static void tv_line(const char *s, unsigned n)
{
	char b[84];
	while (n) {
		unsigned k = n > 78 ? 78 : n;
		memcpy(b, s, k);
		strcpy(b + k, "\r\n");
		gscons_puts(b);
		s += k;
		n -= k;
	}
}

/* NTB_DIAG table + new IOP lines. show: the TV is redrawn (head, tried, table, last 6 IOP lines);
   log: the table and the last 4 IOP lines go through say() (TV and log file) */
static void diag_screen(const char *head, const char *tried, int show, int log)
{
	struct ntb_rep rep;
	const char *p, *e;
	unsigned i;
	if (br_call(NTB_DIAG, 0, diag_seq, 0, 0, sizeof(diag_txt), NTB_DIAG_TABLE, &rep) != NTB_OK)
		return;
	memcpy(diag_txt, xbuf + NTB_HDR, sizeof(diag_txt));
	diag_txt[sizeof(diag_txt) - 1] = 0;
	diag_seq = rep.result;
	diag_vols = rep.size_lo;
	diag_storage = strstr(diag_txt, " storage") != 0;
	if (show) {
		gscons_clear();
		tv_line(head, strlen(head));
		tv_line(tried, strlen(tried));
	}
	for (p = diag_txt; *p; p = *e ? e + 1 : e) {
		for (e = p; *e && *e != '\n'; e++)
			;
		if (p[0] == '>' && p[1] == ' ') {
			unsigned k = (unsigned)(e - p - 2) < 79 ? (unsigned)(e - p - 2) : 78;
			memcpy(ttyl[ttyl_n % 6], p + 2, k);
			ttyl[ttyl_n % 6][k] = 0;
			ttyl_n++;
			continue;
		}
		if (show)
			tv_line(p, (unsigned)(e - p));
		if (log)
			say("USB| %.*s", (int)(e - p), p);
	}
	if (show && ttyl_n) {
		gscons_puts("IOP messages (newest last):\r\n");
		for (i = ttyl_n > 6 ? ttyl_n - 6 : 0; i < ttyl_n; i++)
			tv_line(ttyl[i % 6], strlen(ttyl[i % 6]));
	}
	if (log)
		for (i = ttyl_n > 4 ? ttyl_n - 4 : 0; i < ttyl_n; i++)
			say("IOP| %s", ttyl[i % 6]);
}

static char cands[9][64];
static unsigned ncand;

static void cand_add(const char *d)
{
	unsigned i;
	if (strlen(d) >= sizeof(cands[0]))
		return;
	for (i = 0; i < ncand; i++)
		if (!strcmp(cands[i], d))
			return;
	strcpy(cands[ncand++], d);
}

/* 0 = PS2NT.CFG read (bootdir = its folder) */
static int wait_cfg(unsigned secs)
{
	char d[64], head[96], tried[160];
	const char *c = strchr(bootdir, ':');
	unsigned i, t0 = ms_now(), shown = 0, el = 0, extended = 0;
	cand_add(bootdir);
	for (i = 0; i < 4; i++) {
		snprintf(d, sizeof(d), "mass%u:%s", i, c ? c + 1 : "");
		cand_add(d);
	}
	for (i = 0; i < 4; i++) {
		snprintf(d, sizeof(d), "mass%u:/PS2NT/", i);
		cand_add(d);
	}
	say("waiting for PS2NT.CFG (up to %u s) in %s and %u other places", secs, cands[0], ncand - 1);
	for (;;) {
		int first_err = 0;
		for (i = 0; i < ncand; i++) {
			strcpy(bootdir, cands[i]);
			last_err = 0;
			if (!read_cfg(1)) {
				say("PS2NT.CFG found in %s after %u.%u s", bootdir, el / 1000, el / 100 % 10);
				snprintf(head, sizeof(head), "found in %s after %u s", bootdir, el / 1000);
				diag_screen(head, "", 0, 1);
				return 0;
			}
			if (i == 0)
				first_err = last_err;
		}
		el = ms_now() - t0;
		snprintf(tried, sizeof(tried), "%s: %d%s; also %u other places", cands[0], first_err,
			 err_name(first_err, cands[0]), ncand - 1);
		if (el >= secs * 1000u && diag_storage && !diag_vols && !extended) {
			/* a USB storage device is there but not mounted yet: slow stick, wait as long again */
			extended = 1;
			say("a USB storage device is there, no volume yet: waiting %u s more", secs);
			secs *= 2;
		}
		if (el >= secs * 1000u) {
			snprintf(head, sizeof(head), "ps2arc: PS2NT.CFG NOT FOUND after %u s (Mode B, pendrive)", secs);
			strcpy(bootdir, cands[0]);
			gscons_clear();
			say("%s", head);
			say("%s", tried);
			diag_screen(head, tried, 0, 1);
			return -1;
		}
		if (el / 1000 != shown) {
			shown = el / 1000;
			snprintf(head, sizeof(head), "ps2arc launcher: Mode B, waiting for PS2NT.CFG: %u of %u s", shown,
				 secs);
			diag_screen(head, tried, 1, 0);
		}
		usleep(250000);
	}
}

static void mode_b_stop(void)
{
	static const char *const m[] = {
		"No host: in Mode B: stop. Check: folder PS2NT with PS2NT.CFG on the stick;",
		"stick FAT32/exFAT/FAT16 (MBR, GPT or none), directly in a console port.",
		"vol -12 = no volume mounted: see 'bd' (block devices), 'dev' (USB devices).",
		"Take a photo of this screen. Then turn the console off."};
	unsigned i;
	for (i = 0; i < sizeof(m) / sizeof(m[0]); i++)
		say("%s", m[i]);
	SleepThread();
}

/* ---- video output (PS2NT.CFG VIDEO, VIDEO_X/Y/W/H, VIDEO_DESKTOP, VIDEO_CONFIRM) ---- */

/* sync registers by the Sony kernel (libgraph: GS reset, SetGsCrt), then DISPLAY/DISPFB/PMODE */
static void video_set(unsigned mode)
{
	if (mode == GSV_480I)
		graph_set_mode(GRAPH_MODE_INTERLACED, GRAPH_MODE_NTSC, GRAPH_MODE_FIELD, GRAPH_DISABLE);
	else if (mode == GSV_720P)
		graph_set_mode(GRAPH_MODE_NONINTERLACED, GRAPH_MODE_HDTV_720P, GRAPH_MODE_FRAME, GRAPH_DISABLE);
	else
		graph_set_mode(GRAPH_MODE_NONINTERLACED, GRAPH_MODE_HDTV_480P, GRAPH_MODE_FRAME, GRAPH_DISABLE);
	vid.mode = mode;
	gsvideo_geometry(&vid, &geo);
	gsvideo_apply(0x12000000u, &geo);
	cons_env.fb_h = geo.buf_h;
	cons_env.top = geo.con_top;
	cons_env.fbw = geo.fbw;
	cons_env.psm = geo.psm;
	cons_env.left = geo.con_left;
	cons_env.zbp = geo.gsm_z;
	gscons_init(&cons_env);
}

static int cfg_int(const char *name, int def)
{
	const char *v = cfg(name);
	return v ? (int)strtol(v, 0, 0) : def;
}

/* newest padman record in PAD_PHYS: button bits (1 = down), -1 = no valid data */
static int pad_now(void)
{
	volatile unsigned char *p = (volatile unsigned char *)(0x20000000u | PAD_PHYS), *r;
	unsigned f0 = p[0] | p[1] << 8 | p[2] << 16 | (unsigned)p[3] << 24;
	unsigned f1 = p[64] | p[65] << 8 | p[66] << 16 | (unsigned)p[67] << 24;
	r = (int)(f1 - f0) > 0 ? p + 64 : p;
	if (!(f0 | f1) || (r[4] != 6 && r[4] != 2) || r[8] != 0 || !(r[40] | r[41]))
		return -1;
	return 0xffff ^ (r[10] | r[11] << 8);
}

static int pad_open(void)
{
	struct ntb_rep rep;
	memset((void *)(0x20000000u | PAD_PHYS), 0, 128);
	return br_call(NTB_PAD, 0, PAD_PHYS, 0, 0, 0, NTB_PAD_OPEN, &rep) == NTB_OK ? 0 : -1;
}

/* a key went down since the last call (make code) */
static int kbd_down(void)
{
	struct ntb_rep rep;
	unsigned i;
	if (br_call(NTB_KBD, 0, 0, 0, 0, 0, 0, &rep) != NTB_OK)
		return 0;
	for (i = 0; i < rep.nkeys && i < NTB_MAXKEYS; i++)
		if (rep.keys[i] != 0xe0 && rep.keys[i] != 0xe1 && !(rep.keys[i] & 0x80))
			return 1;
	return 0;
}

static void video_say(void)
{
	say("VIDEO %s: frame buffer %ux%u %s, picture %ux%u at %u,%u, offset %d,%d; DISPLAY dx %u dy %u magh %u "
	    "dw %u dh %u", gsvideo_name(vid.mode), geo.buf_w, geo.buf_h, geo.psm ? "PSMCT16" : "PSMCT32", geo.pic_w,
	    geo.pic_h, geo.pic_x, geo.pic_y, geo.x, geo.y, geo.dx, geo.dy, geo.magh, geo.dw, geo.dh);
}

/* frame around the picture area (720p: around the whole 1280x720 picture, cyan line around the
   NT picture area), corner marks */
static void video_frame(void)
{
	int x0 = (int)geo.pic_x, y0 = (int)geo.pic_y, x1 = x0 + (int)geo.pic_w, y1 = y0 + (int)geo.pic_h;
	if (geo.buf_w > 640) {
		gscons_fill(x0 - 2, y0 - 2, x1 + 2, y0, 0x00ffff);
		gscons_fill(x0 - 2, y1, x1 + 2, y1 + 2, 0x00ffff);
		gscons_fill(x0 - 2, y0, x0, y1, 0x00ffff);
		gscons_fill(x1, y0, x1 + 2, y1, 0x00ffff);
		x0 = y0 = 0;
		x1 = (int)geo.buf_w;
		y1 = (int)geo.buf_h;
	}
	gscons_fill(x0, y0, x1, y0 + 2, 0xffffff);
	gscons_fill(x0, y1 - 2, x1, y1, 0xffffff);
	gscons_fill(x0, y0, x0 + 2, y1, 0xffffff);
	gscons_fill(x1 - 2, y0, x1, y1, 0xffffff);
	gscons_fill(x0, y0, x0 + 16, y0 + 16, 0xff0000);
	gscons_fill(x1 - 16, y0, x1, y0 + 16, 0x00ff00);
	gscons_fill(x0, y1 - 16, x0 + 16, y1, 0x0000ff);
	gscons_fill(x1 - 16, y1 - 16, x1, y1, 0xffff00);
}

/* PS2NT.CFG VIDEO*: mode on the screen before the takeover. The VIDEO= mode is used as it is; a
   pad button or key held at start forces 480i (rescue). VIDEO_CONFIRM=N (off by default): the mode
   must be confirmed within N seconds, else 480i comes back. */
static void video_select(void)
{
	const char *v = cfg("VIDEO");
	int want = v ? gsvideo_parse(v) : GSV_480I, secs = cfg_int("VIDEO_CONFIRM", 0), pad = -1, i;
	vid.x = cfg_int("VIDEO_X", 0);
	vid.y = cfg_int("VIDEO_Y", 0);
	vid.w = (unsigned)cfg_int("VIDEO_W", 0);
	vid.h = (unsigned)cfg_int("VIDEO_H", 0);
	bi.vdesk = (unsigned)cfg_int("VIDEO_DESKTOP", 0);
	if (bi.vdesk != 448 && bi.vdesk != 480)
		bi.vdesk = 0;
	if (want < 0) {
		say("VIDEO=%s: not known (480i, 480p, 448p, 720p): 480i", v);
		bi.vflags |= BI_V_BADNAME;
		want = GSV_480I;
	}
	bi.vwant = (unsigned)want;
	if (want != GSV_480I && have_bridge) {
		say("VIDEO=%s. No picture? Hold any gamepad button while the console starts: 480i.", gsvideo_name(want));
		if (!pad_open())
			for (i = 0; i < 20 && (pad = pad_now()) < 0; i++)
				usleep(100000);
		for (i = 0; i < 10 && pad <= 0; i++) {
			usleep(100000);
			pad = pad_now();
		}
		if (pad > 0 || kbd_down()) {
			say("VIDEO=%s: a pad button or key is held: 480i (rescue)", gsvideo_name(want));
			bi.vflags |= BI_V_FORCED;
			want = GSV_480I;
		}
	}
	if (want == GSV_480I && !vid.x && !vid.y && !vid.w && !vid.h) {
		gsvideo_geometry(&vid, &geo);
		bi.video = GSV_480I;
		return;
	}
	video_set((unsigned)want);
	video_say();
	if (want != GSV_480I && secs > 0 && have_bridge) {
		int t, ok = 0, last = pad_now();
		char line[96];
		if (secs > 60)
			secs = 60;
		gscons_clear();
		video_frame();
		gscons_puts("\x9b" "8;9H\x9b" "1mps2nt video mode check\x9b" "0m");
		snprintf(line, sizeof(line), "\x9b" "10;9HOutput %s (%ux%u), NT picture %ux%u.", gsvideo_name(want), geo.buf_w,
			 geo.buf_h, geo.pic_w, geo.pic_h);
		gscons_puts(line);
		gscons_puts("\x9b" "12;9HPress any button on the gamepad or any key on the keyboard"
			    "\x9b" "13;9Hto keep this mode.");
		for (t = secs * 10; t > 0 && !ok; t--) {
			int b = pad_now();
			if (t % 10 == 0) {
				snprintf(line, sizeof(line), "\x9b" "15;9HNo answer: back to 480i in %2d s ", t / 10);
				gscons_puts(line);
			}
			if ((b > 0 && (b & ~(last > 0 ? last : 0))) || kbd_down())
				ok = 1;
			last = b;
			usleep(100000);
		}
		if (!ok) {
			vid.x = vid.y = 0;
			vid.w = vid.h = 0;
			video_set(GSV_480I);
			bi.vflags |= BI_V_FALLBACK;
			say("VIDEO %s: not confirmed in %d s: back to 480i", gsvideo_name(want), secs);
			want = GSV_480I;
		} else {
			bi.vflags |= BI_V_CONFIRMED;
			gscons_clear();
			say("VIDEO %s: confirmed", gsvideo_name(want));
		}
		video_say();
	}
	bi.video = (unsigned)want;
}

/* PS2NT.CFG OEMDISK= (default ps2nt-oem.img, 0 = none): floppy image with our HAL and drivers,
   slot 6, firmware unit 4 */
static void oem_open(void)
{
	const char *v = cfg("OEMDISK");
	if (v && v[0] == '0' && !v[1]) {
		say("setup disk: off (OEMDISK=0)");
		return;
	}
	br_open(6, v ? v : "ps2nt-oem.img", NTB_O_READ);
}

int main(int argc, char *argv[])
{
	const char *v;
	unsigned blen = (unsigned)(fw_blob_end - fw_blob), i;
	int reset;
	SifInitRpc(0);
	FlushCache(0);
	video_set(GSV_480I);
	say("ps2arc launcher " __DATE__ " " __TIME__ "%s", PS2ARC_DIAG ? " (diagnostics build)" : "");
	/* launcher directory from argv[0] ("host:ps2arc.elf", "mass:/PS2NT/ps2arc.elf") */
	strcpy(bootdir, PS2ARC_BOOTDIR);
	if (argc > 0 && argv[0] && strchr(argv[0], ':')) {
		const char *s = strrchr(argv[0], '/'), *c = strchr(argv[0], ':');
		const char *end = s && s > c ? s + 1 : c + 1;
		unsigned k = (unsigned)(end - argv[0]);
		if (k < sizeof(bootdir)) {
			memcpy(bootdir, argv[0], k);
			bootdir[k] = 0;
		}
	}
	for (i = 1; i < (unsigned)argc; i++) {
		if (argv[i] && !strncmp(argv[i], "bootdir=", 8) && strlen(argv[i] + 8) < sizeof(bootdir))
			strcpy(bootdir, argv[i] + 8);
		if (argv[i] && !strncmp(argv[i], "wait=", 5))
			wait_s = (unsigned)strtoul(argv[i] + 5, 0, 10);
		if (argv[i] && !strncmp(argv[i], "ntbargs=", 8) && strlen(argv[i] + 8) < sizeof(ntbargs)) {
			/* "a=1,b=2" -> module arguments "a=1\0b=2\0" */
			char *q;
			strcpy(ntbargs, argv[i] + 8);
			ntbargs_n = (int)strlen(ntbargs) + 1;
			for (q = ntbargs; *q; q++)
				if (*q == ',')
					*q = 0;
		}
	}
	say("argv[0] \"%s\", directory \"%s\"%s", argc > 0 && argv[0] ? argv[0] : "", bootdir,
	    argc > 1 ? " (bootdir= argument)" : "");
	if (wait_s < 1 || wait_s > 600)
		wait_s = 30;
	say("firmware %u bytes -> %08x", blen, FW_LOAD);
	/* IOP: keep it when started over host: (ps2link serves the files); else a clean IOP */
	reset = strncmp(bootdir, "host", 4) != 0;
	if (reset) {
		/* as ps2sdk samples and ps2go: reset with the ROM's default modules, wait for the IOP,
		   bind SIF RPC again; the sbv patches below let SifExecModuleBuffer load from EE memory */
		say("IOP reset");
		while (!SifIopReset("", 0))
			;
		while (!SifIopSync())
			;
		SifInitRpc(0);
		say("IOP reset done");
	}
	SifLoadFileInit();
	sbv_patch_enable_lmb();
	sbv_patch_disable_prefix_check();
	if (reset) {
		load_irx("nttty", irx_nttty, irx_nttty_end);
		load_irx("iomanX", irx_iomanX, irx_iomanX_end);
		load_irx(USBD_NAME, irx_usbd, irx_usbd_end);
		load_irx("bdm", irx_bdm, irx_bdm_end);
		load_irx("bdmfs_fatfs", irx_bdmfs_fatfs, irx_bdmfs_fatfs_end);
		load_irx("usbmass_bd", irx_usbmass_bd, irx_usbmass_bd_end);
	} else {
		load_irx(USBD_NAME, irx_usbd, irx_usbd_end);
	}
	/* USB keyboards and mice (ntbridge serves them to the firmware), gamepad (opened by ntbridge) */
	load_irx("nthid", irx_nthid, irx_nthid_end);
	load_irx("sio2man", irx_sio2man, irx_sio2man_end);
	load_irx("padman", irx_padman, irx_padman_end);
	if (!load_irx_args("ntbridge", irx_ntbridge, irx_ntbridge_end, ntbargs_n, ntbargs_n ? ntbargs : NULL) &&
	    !bridge_start())
		have_bridge = 1;
	memset(&bi, 0, sizeof(bi));
	for (i = 0; i < 3; i++)
		bi.slot_size[i] = 0xffffffffu;
	if (have_bridge && !reset) {
		read_cfg(0);
	} else if (have_bridge) {
		/* Mode B: USB enumeration, BDM and FatFs mount take seconds; PS2NT.CFG is searched in the
		   launcher directory on mass0: to mass3: (bdmfs_fatfs numbers the volumes in mount order) */
		if (wait_cfg(wait_s)) {
			mode_b_stop();
		}
	}
	if (have_bridge && cfg_text[0]) {
		log_open();
		say("PS2NT.CFG read (%u bytes)", (unsigned)strlen(cfg_text));
		if ((v = cfg("DISK")) != 0) {
			bi.slot_size[0] = (unsigned)br_open(0, v, NTB_O_RDWR | NTB_O_BLOCK);
			if (bi.slot_size[0] == 0xffffffffu) {
				bi.bflags |= BI_F_DISKBAD;
				say("DISK %s unusable: NT is not started.", v);
				say("Restore the disk image from your backup or make a new one.");
				if (!PS2ARC_DIAG) {
					say("ps2arc: stop");
					SleepThread();
				}
			}
		}
		if ((v = cfg("CDROM")) != 0)
			bi.slot_size[1] = (unsigned)br_open(1, v, NTB_O_READ);
		if ((v = cfg("CDROM2")) != 0) /* second CD-ROM unit: slot 5, firmware unit 3 */
			br_open(5, v, NTB_O_READ);
		oem_open();
		if ((v = cfg("NVRAM")) != 0)
			bi.slot_size[2] = (unsigned)br_open(2, v, NTB_O_READ | NTB_O_PUT | NTB_O_CREATE);
		net_load(reset);
		snd_load();
		if ((v = cfg("DIAG")) != 0 && v[0] == '1')
			bi.bflags |= BI_F_DIAG;
		if ((v = cfg("PS2BPE")) != 0 && v[0] == '1')
			bi.bflags |= BI_F_BPE;
	} else {
		if (reset)
			mode_b_stop();
		say("no %sPS2NT.CFG: stop", bootdir);
		SleepThread();
	}
	video_select();
	bi.video = vid.mode;
	bi.vx = geo.x;
	bi.vy = geo.y;
	bi.vw = vid.w;
	bi.vh = vid.h;
	bi.magic = BOOTINFO_MAGIC;
	bi.size = sizeof(bi);
	bi.fbp = 0;
	memcpy(bi.bootdir, bootdir, sizeof(bi.bootdir) - 1);
	bi.iop_cmdbuf = (unsigned)SifGetReg(SIF_SYSREG_SUBADDR);
	if (have_bridge)
		bi.bflags |= BI_F_BRIDGE;
	if (PS2ARC_DIAG)
		bi.bflags |= BI_F_DIAG;
	say("SIF: IOP command buffer %08x, bridge %s", (unsigned)bi.iop_cmdbuf, have_bridge ? "ready" : "absent");
#if PS2ARC_PAUSE
	sleep(PS2ARC_PAUSE); /* screenshot pause */
#endif
	{
		/* PCSX2 artifact: until the OSD config was set once, PCSX2 takes any EE syscall whose v1
		   is GetOsdConfigParam(2) as that BIOS call and writes to memory at a0 (NT system calls
		   set v1 freely). Writing the current values back sets PCSX2's "set once" flags; on the
		   console it rewrites the same values into the Sony kernel's RAM, which is dropped. */
		static unsigned char osd1[16] __attribute__((aligned(16))), osd2[16] __attribute__((aligned(16)));
		GetOsdConfigParam(osd1);
		SetOsdConfigParam(osd1);
		GetOsdConfigParam2(osd2, 4, 0);
		SetOsdConfigParam2(osd2, 4, 0);
	}
	say("taking over the EE: interrupts off, Sony kernel abandoned, jump to %08x", FW_LOAD);
	if (log_on)
		br_call(NTB_LOG, 0, 0, "", 0, 0, NTB_LOG_FILEONLY | NTB_LOG_FLUSH, 0);
	FlushCache(0);
	ee_kmode_enter();
	__asm__ volatile("mfc0 %0, $12" : "=r"(bi.ee_status));
	takeover(&bi, fw_blob, blen);
}
