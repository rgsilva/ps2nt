/* hidprobe.elf: learns about the USB keyboards and mice on the console. Started by ps2link
 * (Sony kernel stays, no IOP reset). Loads usbd.irx, nthid.irx (debug build: the IOP prints the
 * descriptors and the first raw reports of each interface) and hidmon.irx (nthid API over RPC),
 * then for SECS seconds prints the API output: scan codes and mouse motion. Second half: all boot
 * interfaces in report protocol. TV: device table and the last events. No storage writes.
 * Arguments (execee host:hidprobe.elf ARGS): secs=N  mode=auto|boot|report (whole run, no
 * second phase)  typematic=D,P  raw=N */
#include <kernel.h>
#include <sifrpc.h>
#include <loadfile.h>
#include <sbv_patches.h>
#include <debug.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include "../nthid.h"
#include "hidmon/hidmon.h"

#define BUILD "hidprobe " __DATE__ " " __TIME__
#define COUNT_MS 294912u
#define EV_TOP 14
#define EV_ROWS 14

extern unsigned char irx_usbd[], irx_usbd_end[], irx_nthid[], irx_nthid_end[], irx_hidmon[], irx_hidmon_end[];

static SifRpcClientData_t cd __attribute__((aligned(64)));
static unsigned char rbuf[2048] __attribute__((aligned(64)));
static unsigned char sbuf[64] __attribute__((aligned(64)));

/* ---- clock ---- */

static u32 last_count;
static u64 acc;

static u32 count(void)
{
	u32 v;
	__asm__ volatile("mfc0 %0, $9" : "=r"(v));
	return v;
}

static u32 ms(void)
{
	u32 c = count();
	acc += c - last_count;
	last_count = c;
	return (u32)(acc / COUNT_MS);
}

static void wait_ms(u32 n)
{
	u32 t = ms();
	while (ms() - t < n)
		;
}

/* ---- output: printf one line at a time, events also on the TV ---- */

static char ev[EV_ROWS][81];
static int ev_n, ev_dirty;

static void tv_line(int row, const char *s)
{
	char b[81];
	snprintf(b, sizeof(b), "%-79.79s", s);
	scr_setXY(0, row);
	scr_printf("%s", b);
}

static void out(int tv, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void out(int tv, const char *fmt, ...)
{
	char b[256];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(b, sizeof(b), fmt, ap);
	va_end(ap);
	printf("%s\n", b);
	fflush(stdout);
	if (tv) {
		if (ev_n == EV_ROWS) {
			memmove(ev[0], ev[1], sizeof(ev[0]) * (EV_ROWS - 1));
			ev_n--;
		}
		snprintf(ev[ev_n++], sizeof(ev[0]), "%.80s", b);
		ev_dirty = 1;
	}
}

static void tv_events(void)
{
	int i;
	if (!ev_dirty)
		return;
	ev_dirty = 0;
	for (i = 0; i < EV_ROWS; i++)
		tv_line(EV_TOP + i, i < ev_n ? ev[i] : "");
}

/* ---- RPC ---- */

static int call(int fn, const void *send, int slen, int rlen)
{
	if (slen)
		memcpy(sbuf, send, (size_t)slen);
	return SifCallRpc(&cd, fn, 0, sbuf, slen ? 64 : 0, rbuf, rlen, NULL, NULL);
}

static void call_u32(int fn, unsigned int v)
{
	call(fn, &v, 4, 16);
}

/* ---- set 1 byte stream -> names ---- */

static const char *const set1_names[0x59] = {
	0, "Esc", "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "-", "=", "Backspace", "Tab",
	"Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "[", "]", "Enter", "LCtrl", "A", "S",
	"D", "F", "G", "H", "J", "K", "L", ";", "'", "`", "LShift", "\\", "Z", "X", "C", "V",
	"B", "N", "M", ",", ".", "/", "RShift", "KP*", "LAlt", "Space", "CapsLock", "F1", "F2", "F3",
	"F4", "F5", "F6", "F7", "F8", "F9", "F10", "NumLock", "ScrollLock", "KP7", "KP8", "KP9", "KP-", "KP4",
	"KP5", "KP6", "KP+", "KP1", "KP2", "KP3", "KP0", "KP.", 0, 0, "NonUS\\", "F11", "F12",
};

static const char *e0_name(unsigned int c)
{
	switch (c) {
	case 0x1c: return "KPEnter";
	case 0x1d: return "RCtrl";
	case 0x35: return "KP/";
	case 0x37: return "PrintScreen";
	case 0x38: return "RAlt";
	case 0x47: return "Home";
	case 0x48: return "Up";
	case 0x49: return "PageUp";
	case 0x4b: return "Left";
	case 0x4d: return "Right";
	case 0x4f: return "End";
	case 0x50: return "Down";
	case 0x51: return "PageDown";
	case 0x52: return "Insert";
	case 0x53: return "Delete";
	case 0x5b: return "LWin";
	case 0x5c: return "RWin";
	case 0x5d: return "Menu";
	case 0x20: return "Mute";
	case 0x2e: return "VolDown";
	case 0x30: return "VolUp";
	case 0x22: return "PlayPause";
	}
	return 0;
}

static int st_e0, st_e1;
static unsigned int leds, n_keys, n_makes;

static int names(const unsigned char *k, int n, char *b, int max)
{
	int i, o = 0;
	for (i = 0; i < n && o < max - 24; i++) {
		unsigned int c = k[i], code = c & 0x7f;
		const char *nm;
		if (c == 0xe0) {
			st_e0 = 1;
			continue;
		}
		if (c == 0xe1) {
			st_e1 = 5;
			o += snprintf(b + o, (size_t)(max - o), " Pause");
			continue;
		}
		if (st_e1) {
			st_e1--;
			continue;
		}
		nm = st_e0 ? e0_name(code) : code < 0x59 ? set1_names[code] : 0;
		o += snprintf(b + o, (size_t)(max - o), " %s%s%s", nm ? nm : "?", (c & 0x80) ? "-up" : "", st_e0 && !nm ? "(e0)" : "");
		if (!(c & 0x80)) {
			n_makes++;
			if (!st_e0 && (code == 0x3a || code == 0x45 || code == 0x46)) {
				leds ^= code == 0x45 ? NTHID_LED_NUM : code == 0x3a ? NTHID_LED_CAPS : NTHID_LED_SCROLL;
				call_u32(HM_SETLEDS, leds);
				o += snprintf(b + o, (size_t)(max - o), " [LEDs %x]", leds);
			}
		}
		st_e0 = 0;
	}
	b[o] = 0;
	return o;
}

/* ---- device table ---- */

static struct nthid_info info;
static unsigned int last_att = ~0u, last_det = ~0u;

static const char *mode_s(unsigned int m)
{
	return m == 1 ? "boot" : m == 2 ? "report" : "none";
}

static const char *has_s(unsigned int h, char *b)
{
	b[0] = 0;
	if (h & 1) strcat(b, "kbd ");
	if (h & 2) strcat(b, "mouse ");
	if (h & 4) strcat(b, "cons ");
	if (h & 8) strcat(b, "sys ");
	if (h & 32) strcat(b, "vendor ");
	if (!b[0]) strcat(b, "- ");
	return b;
}

static void get_info(void)
{
	call(HM_INFO, 0, 0, sizeof(info));
	memcpy(&info, rbuf, sizeof(info));
}

static void dev_name(unsigned int dev, char *b, int max)
{
	call(HM_NAME, &dev, 4, 64);
	snprintf(b, (size_t)max, "%.63s", (char *)rbuf);
}

static void table(int print)
{
	unsigned int i, lastdev = 0;
	int row = 4;
	char b[100], h[48], nm[64];
	tv_line(3, "dev if  id        class    function           mode    reports err ids");
	for (i = 0; i < info.nif && row < EV_TOP - 1; i++) {
		struct nthid_ifstat *x = &info.ifs[i];
		if (x->dev != lastdev) {
			lastdev = x->dev;
			dev_name(x->dev, nm, sizeof(nm));
			snprintf(b, sizeof(b), "d%u  %04x:%04x  port %x  \"%s\"", x->dev, x->vidpid >> 16, x->vidpid & 0xffff, x->port, nm);
			tv_line(row++, b);
			if (print)
				out(0, "HIDPROBE device %s", b);
		}
		snprintf(b, sizeof(b), "d%u  if%u %04x:%04x %02x/%02x/%02x %-18s %-6s%s %7u %3u %s", x->dev, x->ifnum,
			 x->vidpid >> 16, x->vidpid & 0xffff, x->cls_sub_proto >> 16, (x->cls_sub_proto >> 8) & 0xff,
			 x->cls_sub_proto & 0xff, has_s(x->has, h), mode_s(x->mode), x->switched ? "*" : " ", x->reports,
			 x->errors, x->uses_ids ? "yes" : "no");
		tv_line(row++, b);
		if (print)
			out(0, "HIDPROBE   %s%s", b, x->state == 2 ? " FAILED" : "");
	}
	if (!info.nif)
		tv_line(row++, "no HID device yet: plug in / press a key on the receiver's devices");
	while (row < EV_TOP - 1)
		tv_line(row++, "");
	snprintf(b, sizeof(b), "devices %u (attached %u, detached %u), key bytes %u (lost %u), mouse reports %u",
		 info.ndev, info.attaches, info.detaches, info.kbd_bytes, info.kbd_lost, info.mouse_reports);
	tv_line(EV_TOP - 1, b);
}

/* ---- main ---- */

static int load(const char *name, void *p, void *e, const char *args, int alen)
{
	int res = 0, id = SifExecModuleBuffer(p, (u32)((u8 *)e - (u8 *)p), (u32)alen, args, &res);
	out(1, "HIDPROBE load %s (%u bytes): id %d, result %d%s", name, (unsigned)((u8 *)e - (u8 *)p), id, res,
	    id >= 0 && res == 1 ? " (not resident: already loaded?)" : "");
	return id < 0 ? id : res;
}

int main(int argc, char *argv[])
{
	char args[128], b[256];
	int alen = 0, i, fixed_mode = -1, phase2 = 0;
	unsigned int secs = 60, t0, t_info = 0, t_mouse = 0, tend, polls = 0;
	int mdx = 0, mdy = 0, mwh = 0, tdx = 0, tdy = 0;
	unsigned int mbtn = 0, mbtn_shown = 0, n_mouse = 0, t_led, led_step = 0;

	SifInitRpc(0);
	init_scr();
	scr_clear();
	last_count = count();
	tv_line(0, BUILD);
	out(1, "HIDPROBE %s", BUILD);
	alen += snprintf(args + alen, sizeof(args) - (size_t)alen, "raw=200") + 1;
	for (i = 1; i < argc; i++) {
		if (!strncmp(argv[i], "secs=", 5))
			secs = (unsigned int)atoi(argv[i] + 5);
		else if (!strncmp(argv[i], "mode=", 5) || !strncmp(argv[i], "typematic=", 10) || !strncmp(argv[i], "raw=", 4)) {
			if (!strncmp(argv[i], "mode=", 5))
				fixed_mode = !strcmp(argv[i] + 5, "boot") ? 1 : !strcmp(argv[i] + 5, "report") ? 2 : 0;
			if ((size_t)alen + strlen(argv[i]) + 1 < sizeof(args))
				alen += snprintf(args + alen, sizeof(args) - (size_t)alen, "%s", argv[i]) + 1;
		}
	}
	if (secs < 5 || secs > 600)
		secs = 60;
	out(1, "HIDPROBE %u s, %s", secs, fixed_mode < 0 ? "first half auto (boot protocol), second half report protocol"
						      : "one mode for the whole run");
	sbv_patch_enable_lmb();
	load("usbd.irx", irx_usbd, irx_usbd_end, 0, 0);
	if (load("nthid.irx (debug)", irx_nthid, irx_nthid_end, args, alen) != 0 ||
	    load("hidmon.irx", irx_hidmon, irx_hidmon_end, 0, 0) != 0) {
		out(1, "HIDPROBE module load failed, stop");
		out(1, "HIDPROBE END");
		tv_events();
		SleepThread();
	}
	for (i = 0; i < 200 && !cd.server; i++) {
		if (SifBindRpc(&cd, HIDMON_SID, 0) < 0)
			break;
		if (!cd.server)
			wait_ms(5);
	}
	if (!cd.server) {
		out(1, "HIDPROBE hidmon RPC bind failed, stop");
		out(1, "HIDPROBE END");
		tv_events();
		SleepThread();
	}
	call(HM_DYNAMIC, 0, 0, 16);
	{
		struct hm_dyn *dy = (struct hm_dyn *)rbuf;
		out(0, "HIDPROBE nthid run-time lookup: %s, version %u", dy->found ? "found" : "NOT found", dy->version);
	}
	out(1, "HIDPROBE ready: press keys (letters, arrows, Caps Lock, held key), move the mouse, click, wheel");
	t0 = ms();
	t_led = t0;
	tend = t0 + secs * 1000u;
	for (;;) {
		u32 t = ms();
		struct hm_poll p;
		if ((int)(t - tend) >= 0)
			break;
		if (fixed_mode < 0 && !phase2 && t - t0 >= secs * 500u) {
			phase2 = 1;
			t_led = t;
			call_u32(HM_SETMODE, NTHID_MODE_REPORT);
			out(1, "HIDPROBE PHASE 2: report protocol now. Press keys and move the mouse again.");
		}
		/* LED test 2 s after each phase start: all on for 1 s, then as before */
		if (led_step < 2 * (phase2 + 1) && t - t_led >= 2000u + 1000u * (unsigned int)(led_step & 1)) {
			unsigned int v = (led_step & 1) ? leds : 7;
			call_u32(HM_SETLEDS, v);
			out(1, "HIDPROBE LED test: LEDs %x %s", v, (led_step & 1) ? "(back)" : "(all on for 1 s)");
			led_step++;
		}
		call(HM_POLL, 0, 0, sizeof(p));
		memcpy(&p, rbuf, sizeof(p));
		polls++;
		if (p.nkeys) {
			char hx[3 * HM_MAXKEYS + 1];
			int o = 0;
			for (i = 0; i < (int)p.nkeys && o < (int)sizeof(hx) - 4; i++)
				o += snprintf(hx + o, sizeof(hx) - (size_t)o, " %02x", p.keys[i]);
			names(p.keys, (int)p.nkeys, b, sizeof(b));
			n_keys += p.nkeys;
			out(1, "KEYS%s  =%s", hx, b);
		}
		if (p.changed) {
			mdx += p.dx;
			mdy += p.dy;
			mwh += p.wheel;
			tdx += p.dx;
			tdy += p.dy;
			mbtn = p.buttons;
			n_mouse++;
		}
		if ((mdx || mdy || mwh || mbtn != mbtn_shown) && t - t_mouse >= 100) {
			t_mouse = t;
			out(1, "MOUSE dx %d dy %d wheel %d buttons %x  (total %d, %d)", mdx, mdy, mwh, mbtn, tdx, tdy);
			mdx = mdy = mwh = 0;
			mbtn_shown = mbtn;
		}
		if (t - t_info >= 1000) {
			t_info = t;
			get_info();
			if (info.attaches != last_att || info.detaches != last_det) {
				last_att = info.attaches;
				last_det = info.detaches;
				wait_ms(300);
				get_info();
				table(1);
			} else
				table(0);
			snprintf(b, sizeof(b), "%s  %u s left%s  LEDs %x", BUILD, (tend - t) / 1000u,
				 phase2 ? "  PHASE 2 (report protocol)" : fixed_mode < 0 ? "  phase 1 (auto)" : "", leds);
			tv_line(0, b);
			tv_line(1, "keys, arrows, Caps Lock, hold a key 2 s, move the mouse, click, wheel");
		}
		tv_events();
		wait_ms(10);
	}
	get_info();
	out(1, "HIDPROBE summary: %u device(s), %u interface(s), %u attach, %u detach, key bytes %u (lost %u), mouse "
	       "reports %u, %u polls", info.ndev, info.nif, info.attaches, info.detaches, info.kbd_bytes, info.kbd_lost,
	    info.mouse_reports, polls);
	table(1);
	out(1, "HIDPROBE API totals: %u key bytes (%u makes), %u mouse changes, motion %d, %d", n_keys, n_makes, n_mouse,
	    tdx, tdy);
	out(1, "HIDPROBE END");
	tv_events();
	tv_line(1, "done: you can turn the console off (or start the next ELF from ps2link)");
	SleepThread();
	return 0;
}
