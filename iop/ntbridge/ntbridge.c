/* ntbridge.irx: IOP side of the ps2nt bridge. One SIF RPC server (NTB_SID): files as slots for the
 * firmware block units and the environment file (ROM ioman for host:, iomanX for mass: and the
 * other iomanX devices; big images on a BDM device go as raw sectors of the file's fragments),
 * the USB keyboard and mouse of nthid.irx (keyboard bytes in every reply, mouse through a second
 * RPC server with the ps2mouse id), the gamepad through padman, and the log file (ring buffer,
 * written by a thread). With NTB_INPUT, a thread pushes keys and mouse into EE memory by SIF DMA
 * instead. Protocol: ntbridge.h. */
#include "irx_imports.h"
#include "ntbridge.h"
#include "../nthid/nthid.h"
#include "../nttty/nttty.h"
#include "net.h"
#include "snd.h"
#include <bdm.h>
#include <usbhdfsd-common.h>
#include <usbd.h>

IRX_ID("ntbridge", 1, 2);

#define BUILD "ntbridge " __DATE__ " " __TIME__

static unsigned char rpcbuf[NTB_BUFSIZE] __attribute__((aligned(64)));
static SifRpcDataQueue_t qd;
static SifRpcServerData_t sd;
static struct ntb_stats st;
static int devsema = -1; /* one device access at a time: slots and the log file */

/* EE watch: time of the last call, of the last call made by NT (not by the firmware watchdog
   tick), and the counters the firmware sends in pad[1..2] (NT clock ticks, timer 1 ticks) */
static volatile unsigned int w_call_us, w_nt_us, w_op, w_clk, w_t1, w_on;
/* the call being served: op, slot, start time (0 = none) */
static volatile unsigned int w_in_op, w_in_slot, w_in_us;
/* module argument slowopen=MS (test): every NTB_O_SCRATCH open waits MS first */
static unsigned int slow_open_ms;

static unsigned int now_us(void)
{
	iop_sys_clock_t c;
	u32 s, us;
	GetSystemTime(&c);
	SysClock2USec(&c, &s, &us);
	return s * 1000000u + us;
}

static void **lib_find(const char *name, unsigned short version)
{
	static iop_library_t lib;
	memset(&lib, 0, sizeof(lib));
	lib.version = version;
	strncpy(lib.name, name, sizeof(lib.name));
	return QueryLibraryEntryTable(&lib);
}

static void lock(void)
{
	if (devsema >= 0)
		WaitSema(devsema);
}

static void unlock(void)
{
	if (devsema >= 0)
		SignalSema(devsema);
}

/* ---- log ring: text for the log file, written by logw() ---- */

#define LRING 65536 /* holds the lines before the log file opens (diag build: nthid dumps, IOP| lines) */
static char lring[LRING];
static volatile unsigned int lr_head, lr_tail;

/* text and its newline go in together or not at all (else a full ring kept only the newline:
   blank lines in the log) */
static void log_put(const char *s, unsigned int n, int nl)
{
	int x;
	unsigned int i;
	CpuSuspendIntr(&x);
	if (lr_head - lr_tail + n + (unsigned int)nl > LRING) {
		st.log_lost += n + (unsigned int)nl;
		CpuResumeIntr(x);
		return;
	}
	for (i = 0; i < n; i++)
		lring[(lr_head + i) & (LRING - 1)] = s[i];
	if (nl)
		lring[(lr_head + n) & (LRING - 1)] = '\n';
	lr_head += n + (unsigned int)nl;
	CpuResumeIntr(x);
}

static void log_line(const char *s)
{
	log_put(s, strlen(s), 1);
}

/* own formatter (%s %c %d %u %x %p, width, 0 flag): the IOP's vsprintf gave garbage */
static int fmt(char *b, int max, const char *f, va_list ap)
{
	int n = 0;
	for (; *f && n < max - 1; f++) {
		char c = *f, t[12];
		unsigned int v, base, w = 0, i = 0, zero = 0, neg = 0;
		if (c != '%') {
			b[n++] = c;
			continue;
		}
		c = *++f;
		if (c == '0') {
			zero = 1;
			c = *++f;
		}
		while (c >= '0' && c <= '9') {
			w = w * 10 + (unsigned int)(c - '0');
			c = *++f;
		}
		if (c == 's') {
			const char *p = va_arg(ap, const char *);
			for (p = p ? p : "(null)"; *p && n < max - 1; p++)
				b[n++] = *p;
			continue;
		}
		if (c == 'c') {
			b[n++] = (char)va_arg(ap, int);
			continue;
		}
		if (c == 'p') {
			c = 'x';
			zero = 1;
			w = 8;
		}
		if (c != 'd' && c != 'u' && c != 'x') {
			if (!c)
				break;
			b[n++] = c;
			continue;
		}
		v = va_arg(ap, unsigned int);
		base = c == 'x' ? 16 : 10;
		if (c == 'd' && (int)v < 0) {
			neg = 1;
			v = (unsigned int)-(int)v;
		}
		do {
			t[i++] = "0123456789abcdef"[v % base];
			v /= base;
		} while (v && i < sizeof(t));
		if (neg && n < max - 1)
			b[n++] = '-';
		for (; w > i && n < max - 1; w--)
			b[n++] = zero ? '0' : ' ';
		while (i && n < max - 1)
			b[n++] = t[--i];
	}
	b[n] = 0;
	return n;
}

static int sfmt(char *b, int max, const char *f, ...)
{
	va_list ap;
	int n;
	va_start(ap, f);
	n = fmt(b, max, f, ap);
	va_end(ap);
	return n;
}

static void **ttyx;

/* IOP tty without the nttty capture (the text goes to the log file by itself) */
static void tty_out(const char *s)
{
	if (ttyx)
		((void (*)(const char *))ttyx[NTTTY_X_RAWPUTS])(s);
	else
		printf("%s", s);
}

/* printf and the log file; one line per call, no '\n' at the end */
void say(const char *f, ...)
{
	char b[400];
	va_list ap;
	int n;
	va_start(ap, f);
	n = fmt(b, sizeof(b) - 1, f, ap);
	va_end(ap);
	log_line(b);
	b[n] = '\n';
	b[n + 1] = 0;
	tty_out(b);
}

/* ---- device access: ROM ioman for host:, else iomanX (found at run time) ---- */

struct fio {
	int (*open)(const char *, int, int);
	int (*close)(int);
	int (*read)(int, void *, int);
	int (*write)(int, void *, int);
	int (*lseek)(int, int, int);
	int (*remove)(const char *);
	s64 (*lseek64)(int, s64, int);
	int (*ioctl2)(int, int, void *, unsigned int, void *, unsigned int);
	int (*rename)(const char *, const char *);
};

static int rom_open(const char *p, int f, int m)
{
	(void)m;
	return open(p, f);
}

static const struct fio rom_io = {rom_open, close, (int (*)(int, void *, int))read, (int (*)(int, void *, int))write, lseek,
				 remove, 0, 0, 0};
static struct fio x_io;
static int x_ok;
static int (*x_dopen)(const char *);
static void **bdmx;

static void io_lookup(void)
{
	void **x;
	if (!x_ok && (x = lib_find("iomanx", 0x0101)) != 0) {
		x_io.open = (int (*)(const char *, int, int))x[4];
		x_io.close = (int (*)(int))x[5];
		x_io.read = (int (*)(int, void *, int))x[6];
		x_io.write = (int (*)(int, void *, int))x[7];
		x_io.lseek = (int (*)(int, int, int))x[8];
		x_io.remove = (int (*)(const char *))x[10];
		x_io.rename = (int (*)(const char *, const char *))x[25];
		x_io.lseek64 = (s64 (*)(int, s64, int))x[30];
		x_io.ioctl2 = (int (*)(int, int, void *, unsigned int, void *, unsigned int))x[34];
		x_dopen = (int (*)(const char *))x[13];
		x_ok = 1;
	}
	if (!bdmx)
		bdmx = lib_find("bdm", 0x0101);
}

static const struct fio *io_for(const char *path)
{
	return (!x_ok || !strncmp(path, "host", 4)) ? &rom_io : &x_io;
}

static s64 io_size(const struct fio *io, int fd)
{
	return io->lseek64 ? io->lseek64(fd, 0, SEEK_END) : (s64)io->lseek(fd, 0, SEEK_END);
}

static int io_seek(const struct fio *io, int fd, u64 off)
{
	if (io->lseek64)
		return io->lseek64(fd, (s64)off, SEEK_SET) == (s64)off ? 0 : -1;
	if (off > 0x7fffffffu)
		return -1;
	return io->lseek(fd, (int)off, SEEK_SET) == (int)off ? 0 : -1;
}

/* ---- keyboard and mouse: nthid.irx, found at run time (ntbridge loads without it) ---- */

static void **hidx;
static unsigned int hid_retry_us;

static void **hid_lib(void)
{
	unsigned int t;
	if (hidx)
		return hidx;
	t = now_us();
	if (hid_retry_us && t - hid_retry_us < 2000000u)
		return 0;
	hid_retry_us = t ? t : 1;
	hidx = lib_find("nthid", 0x0101);
	return hidx;
}

#define KQ 256
static unsigned char kq[KQ];
static unsigned int kq_head, kq_tail, kbd_flags, kbd_seen, led_lines;

/* input push (NTB_INPUT): state of the pusher thread; area != 0 = on */
static struct {
	volatile unsigned int area;
	unsigned int token, key_head, buttons, seq, pushes, busy, fail, dirty, last_t, q_t, dma_id, was_busy;
	int mx, my, mw;
	struct wmax gap, wait;
	unsigned char keys[NTB_INP_KEYS];
} ps;
static struct ntb_inp pushbuf __attribute__((aligned(64)));

static void kq_put(unsigned char b)
{
	if (((kq_head + 1) & (KQ - 1)) == kq_tail) {
		kbd_flags |= 2;
		st.keys_lost++;
		return;
	}
	kq[kq_head] = b;
	kq_head = (kq_head + 1) & (KQ - 1);
	st.keys++;
}

static void kbd_poll(void)
{
	unsigned char raw[64];
	void **x = hid_lib();
	int n, i, room;
	if (!x)
		return;
	kbd_flags |= 1;
	room = (int)((kq_tail - kq_head - 1) & (KQ - 1)); /* nthid keeps what does not fit */
	if (room > (int)sizeof(raw))
		room = sizeof(raw);
	if (room <= 0)
		return;
	n = ((int (*)(unsigned char *, int))x[NTHID_X_KBD_READ])(raw, room);
	if (n > 0 && !kbd_seen++)
		say("ntbridge: first keyboard bytes from nthid: %02x (%d bytes)", raw[0], n);
	for (i = 0; i < n; i++)
		kq_put(raw[i]);
}

static void kbd_fill(struct ntb_rep *r)
{
	unsigned int n = 0;
	if (!ps.area)
		kbd_poll();
	while (kq_tail != kq_head && n < NTB_MAXKEYS) {
		r->keys[n++] = kq[kq_tail];
		kq_tail = (kq_tail + 1) & (KQ - 1);
	}
	r->nkeys = n;
	r->kbdflags = kbd_flags;
	kbd_flags &= ~2u;
}

static void do_kbd(struct ntb_req *q)
{
	void **x = hid_lib();
	if (!x)
		return;
	if (q->flags & NTB_KBD_SETLED) {
		((void (*)(unsigned int))x[NTHID_X_KBD_SETLEDS])(q->flags & 7);
		if (led_lines++ < 8)
			say("ntbridge: keyboard LEDs %x (num %u caps %u scroll %u)", q->flags & 7, q->flags & 1,
			    (q->flags >> 1) & 1, (q->flags >> 2) & 1);
	}
	if (q->flags & NTB_KBD_TYPEMATIC) {
		((void (*)(unsigned int, unsigned int))x[NTHID_X_KBD_CONFIG])(q->off_lo, q->off_hi);
		say("ntbridge: typematic from NT: delay %u ms, period %u ms", q->off_lo, q->off_hi);
	}
}

/* mouse RPC server with the ps2mouse.irx id and reply (16 bytes: x, y, wheel, buttons) */
#define MOUSE_SID 0x500c001u
static unsigned int mbuf[16] __attribute__((aligned(64)));
static SifRpcServerData_t sd_mouse;

static void *mouse_rpc(int fno, void *buf, int size)
{
	int *m = buf, dx = 0, dy = 0, w = 0;
	unsigned int b = 0;
	void **x = hidx;
	(void)size;
	if (fno == 1 && x && !ps.area)
		((int (*)(int *, int *, int *, unsigned int *))x[NTHID_X_MOUSE_READ])(&dx, &dy, &w, &b);
	m[0] = dx;
	m[1] = dy;
	m[2] = w;
	m[3] = (int)b;
	return buf;
}

/* NTB_RQ_MOUSE: the mouse state into the reply data of a poll */
static void mouse_fill(struct ntb_mouse *m)
{
	int dx = 0, dy = 0, w = 0;
	unsigned int b = 0;
	void **x = hid_lib();
	if (x && !ps.area)
		((int (*)(int *, int *, int *, unsigned int *))x[NTHID_X_MOUSE_READ])(&dx, &dy, &w, &b);
	memset(m, 0, sizeof(*m));
	m->magic = NTB_MOUSE_MAGIC;
	m->dx = dx;
	m->dy = dy;
	m->wheel = w;
	m->buttons = b;
	m->flags = x ? 1 : 0;
	st.mouse_polls++;
}

static void hid_log(const char *line)
{
	log_line(line);
}

/* ---- input push: keys and mouse of nthid into the EE area by SIF DMA (no IRQ tag: the EE
   receive channel runs on), so input does not wait for the RPC channel ---- */

static volatile unsigned int push_first; /* first key byte of the pusher | 0x100, logged by eewatch */

/* nthid -> push state; pusher thread only (no call that can block: do_input may not run meanwhile) */
static void push_collect(void)
{
	unsigned char raw[64];
	int n, i, dx = 0, dy = 0, w = 0;
	unsigned int b = 0;
	void **x = hid_lib();
	if (!x)
		return;
	kbd_flags |= 1;
	do {
		n = ((int (*)(unsigned char *, int))x[NTHID_X_KBD_READ])(raw, sizeof(raw));
		for (i = 0; i < n; i++)
			ps.keys[ps.key_head++ % NTB_INP_KEYS] = raw[i];
		if (n > 0) {
			st.keys += (unsigned int)n;
			ps.dirty = 1;
			if (!kbd_seen++)
				push_first = raw[0] | 0x100u;
		}
	} while (n == (int)sizeof(raw));
	if (((int (*)(int *, int *, int *, unsigned int *))x[NTHID_X_MOUSE_READ])(&dx, &dy, &w, &b)) {
		ps.mx += dx;
		ps.my += dy;
		ps.mw += w;
		ps.buttons = b;
		ps.dirty = 1;
	}
}

static void push_fill(unsigned int t)
{
	struct nthid_counters hc;
	struct ntb_inph *p = &pushbuf.h;
	memset(&hc, 0, sizeof(hc));
	if (hidx)
		((void (*)(struct nthid_counters *))hidx[NTHID_X_GET_COUNTERS])(&hc);
	p->seq = ++ps.seq;
	p->magic = NTB_INP_MAGIC;
	p->token = ps.token;
	p->key_head = ps.key_head;
	p->mx = ps.mx;
	p->my = ps.my;
	p->mwheel = ps.mw;
	p->buttons = ps.buttons;
	p->kbdflags = kbd_flags;
	p->iop_us = t;
	p->pushes = ps.pushes + 1;
	p->push_gap_max = wmax_get(&ps.gap, t);
	p->dma_busy = ps.busy;
	p->dma_fail = ps.fail;
	p->dma_wait_max = wmax_get(&ps.wait, t);
	p->hid_reports = hc.reports;
	p->hid_motion = hc.motion;
	p->hid_gaps = hc.gaps;
	p->hid_gap_max = hc.gap_max_us;
	memcpy(pushbuf.keys, ps.keys, sizeof(pushbuf.keys));
	pushbuf.seq_end = p->seq;
}

/* the source buffer is written only when the last push has left the SIF queue */
static void pusher(void *arg)
{
	SifDmaTransfer_t d;
	unsigned int t, area;
	int x, id;
	(void)arg;
	for (;;) {
		DelayThread(NTB_INP_US);
		area = ps.area;
		if (!area)
			continue;
		t = now_us();
		push_collect();
		if (ps.dma_id) {
			if (sceSifDmaStat((int)ps.dma_id) >= 0) {
				ps.busy++;
				ps.was_busy = 1;
				continue;
			}
			if (ps.was_busy)
				wmax_put(&ps.wait, t - ps.q_t, t);
			ps.dma_id = 0;
			ps.was_busy = 0;
		}
		if (!ps.dirty && t - ps.last_t < NTB_INP_BEAT_US)
			continue;
		push_fill(t);
		d.src = &pushbuf;
		d.dest = (void *)area;
		d.size = sizeof(pushbuf);
		d.attr = 0;
		CpuSuspendIntr(&x);
		id = sceSifSetDma(&d, 1);
		CpuResumeIntr(x);
		if (!id) {
			ps.fail++;
			ps.seq--;
			continue;
		}
		ps.dma_id = (unsigned int)id;
		ps.q_t = t;
		if (ps.pushes)
			wmax_put(&ps.gap, t - ps.last_t, t);
		ps.pushes++;
		ps.last_t = t;
		ps.dirty = 0;
	}
}

/* RPC thread (lower priority than the pusher: the pusher never runs half-way while this does) */
static int do_input(struct ntb_req *q, struct ntb_rep *r)
{
	unsigned int was = ps.area;
	if (q->off_lo & 63u)
		return NTB_ERANGE;
	ps.area = 0;
	if (q->off_lo) {
		unsigned int id = ps.dma_id, wb = ps.was_busy, qt = ps.q_t;
		memset(&ps, 0, sizeof(ps));
		ps.dma_id = id;
		ps.was_busy = wb;
		ps.q_t = qt;
		ps.token = q->off_hi;
		kbd_poll();
		while (kq_tail != kq_head) {
			ps.keys[ps.key_head++ % NTB_INP_KEYS] = kq[kq_tail];
			kq_tail = (kq_tail + 1) & (KQ - 1);
		}
		ps.dirty = 1;
		ps.area = q->off_lo;
	}
	r->result = NTB_INP_US;
	if (q->off_lo != was)
		say("ntbridge: input push %s, EE area %08x, poll %u us, heartbeat %u ms", q->off_lo ? "on" : "off",
		    q->off_lo ? q->off_lo : was, NTB_INP_US, NTB_INP_BEAT_US / 1000);
	return NTB_OK;
}

/* NTB_TESTDELAY */
static unsigned int td_min, td_max, td_every, td_n, td_seed = 0x2545f491u, td_count, td_ms;

static void test_delay(const struct ntb_req *q)
{
	unsigned int ms;
	if (!td_max || (q->pad[0] & 0x80000002u) != 0x80000002u || ++td_n % td_every)
		return;
	td_seed ^= td_seed << 13;
	td_seed ^= td_seed >> 17;
	td_seed ^= td_seed << 5;
	ms = td_min + (td_max > td_min ? td_seed % (td_max - td_min + 1) : 0);
	td_count++;
	td_ms += ms;
	DelayThread((int)ms * 1000);
}

/* ---- gamepad: padman (ps2sdk padman.irx) found at run time; no import, so ntbridge loads
   without it. padman DMAs the pad state to the EE area of the firmware every frame. ---- */

static void **padx;
static unsigned int pad_open_buf[32];
static unsigned int pad_area;

static int do_pad(struct ntb_req *q, struct ntb_rep *r)
{
	void **x = padx ? padx : (padx = lib_find("padman", 0x0102));
	if (!x) {
		r->result = 1;
		return NTB_EOPEN;
	}
	if (q->flags & NTB_PAD_OPEN) {
		if (!pad_area) {
			((int (*)(void *))x[4])(0);
			say("ntbridge: padman found, padInit done");
		}
		if (pad_area != q->off_lo) {
			r->result = (unsigned int)((int (*)(int, int, int, unsigned int *))x[6])(0, 0, (int)q->off_lo,
												 pad_open_buf);
			say("ntbridge: pad port 0 open, EE area %08x: %u", q->off_lo, r->result);
			if (r->result != 1)
				return NTB_EIO;
			pad_area = q->off_lo;
		}
	}
	if (q->flags & NTB_PAD_ANALOG)
		r->result = ((unsigned int (*)(unsigned int, unsigned int, unsigned int, unsigned int))x[14])(0, 0, 1, 3);
	return NTB_OK;
}

/* ---- files ---- */

#define MAXFRAG 32

struct slot {
	int fd;
	int missing; /* PUT slot, file not created yet */
	unsigned int flags;
	u64 size;
	const struct fio *io;
	struct block_device *bd; /* raw: data as sectors of the fragments on this device */
	int nfrag;
	bd_fragment_t frag[MAXFRAG];
	char path[NTB_PATHMAX];
};
static struct slot slots[NTB_SLOTS];
static unsigned char sec1[512] __attribute__((aligned(64))), sec2[512] __attribute__((aligned(64)));

static int ioflags(unsigned int f)
{
	return (f & NTB_O_RDWR) ? O_RDWR : O_RDONLY;
}

static int slot_open(struct slot *s)
{
	s64 sz;
	s->fd = s->io->open(s->path, ioflags(s->flags), 0644);
	if (s->fd < 0)
		return s->fd;
	s->missing = 0;
	sz = io_size(s->io, s->fd);
	s->size = sz < 0 ? 0 : (u64)sz;
	return 0;
}

static void slot_close(struct slot *s)
{
	if (s->fd >= 0)
		s->io->close(s->fd);
	s->fd = -1;
	s->bd = 0;
	s->nfrag = 0;
}

static struct slot *get(unsigned int n)
{
	return n < NTB_SLOTS && (slots[n].fd >= 0 || slots[n].missing) ? &slots[n] : 0;
}

/* size through a read-only open; < 0 = cannot open (device error) */
static s64 ro_size(const char *path)
{
	const struct fio *io = io_for(path);
	int fd = io->open(path, O_RDONLY, 0);
	s64 sz;
	if (fd < 0)
		return fd;
	sz = io_size(io, fd);
	io->close(fd);
	return sz;
}

/* read/write test of a device: a test file in the same directory must keep its 16 bytes when
   opened O_RDWR. Result cached per device name. */
#define PROBE_NAME "ps2nt-rwtest.tmp"
static const char probe_data[17] = "ps2nt rw test 1\n";
static struct {
	char dev[16];
	int result;
} probes[4];

static int rw_probe_file(const char *path)
{
	char p[NTB_PATHMAX + sizeof(PROBE_NAME)], buf[16];
	const struct fio *io = io_for(path);
	const char *e = strrchr(path, '/');
	int fd, n, sz;
	if (!e)
		e = strchr(path, ':');
	n = e ? (int)(e - path) + 1 : 0;
	memcpy(p, path, n);
	strcpy(p + n, PROBE_NAME);
	fd = io->open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0)
		return NTB_R_PROBE;
	n = io->write(fd, (void *)probe_data, 16);
	io->close(fd);
	if (n != 16) {
		io->remove(p);
		return NTB_R_PROBE;
	}
	fd = io->open(p, O_RDWR, 0);
	if (fd < 0) {
		io->remove(p);
		return NTB_R_PROBE;
	}
	sz = (int)io_size(io, fd);
	io_seek(io, fd, 0);
	n = io->read(fd, buf, 16);
	io->close(fd);
	io->remove(p);
	say("ntbridge: read/write test %s: size %d, read %d", p, sz, n);
	if (sz != 16 || n != 16 || memcmp(buf, probe_data, 16))
		return NTB_R_TRUNCATES;
	return 0;
}

static int rw_probe(const char *path)
{
	unsigned int i, n;
	const char *c = strchr(path, ':');
	n = c ? (unsigned int)(c - path) + 1 : 0;
	if (n >= sizeof(probes[0].dev))
		n = sizeof(probes[0].dev) - 1;
	for (i = 0; i < 4; i++)
		if (probes[i].dev[0] && strlen(probes[i].dev) == n && !strncmp(probes[i].dev, path, n))
			return probes[i].result;
	for (i = 0; i < 4 && probes[i].dev[0]; i++)
		;
	if (i == 4)
		i = 3;
	memcpy(probes[i].dev, path, n);
	probes[i].dev[n] = 0;
	probes[i].result = rw_probe_file(path);
	return probes[i].result;
}

/* ---- raw sector I/O on the fragments of a file (BDM block device under bdmfs_fatfs) ---- */

/* device sector of file sector fs; *avail = sectors left in that fragment; 0 = beyond */
static u64 raw_lba(struct slot *s, u64 fs, unsigned int *avail)
{
	u64 base = 0;
	int i;
	for (i = 0; i < s->nfrag; i++) {
		if (fs < base + s->frag[i].count) {
			*avail = (unsigned int)(base + s->frag[i].count - fs);
			return s->frag[i].sector + (fs - base);
		}
		base += s->frag[i].count;
	}
	*avail = 0;
	return 0;
}

static int raw_rw(struct slot *s, u64 off, unsigned char *buf, unsigned int len, int wr)
{
	struct block_device *bd = s->bd;
	while (len) {
		unsigned int in = (unsigned int)off & 511, avail, n, cnt;
		u64 lba = raw_lba(s, off >> 9, &avail);
		if (!avail)
			return -1;
		if (in || len < 512) {
			n = 512 - in < len ? 512 - in : len;
			if (bd->read(bd, lba, sec1, 1) != 1)
				return -1;
			if (wr) {
				memcpy(sec1 + in, buf, n);
				if (bd->write(bd, lba, sec1, 1) != 1)
					return -1;
			} else {
				memcpy(buf, sec1 + in, n);
			}
		} else {
			cnt = len >> 9;
			if (cnt > avail)
				cnt = avail;
			if (cnt > 128)
				cnt = 128;
			if ((wr ? bd->write(bd, lba, buf, (u16)cnt) : bd->read(bd, lba, buf, (u16)cnt)) != (int)cnt)
				return -1;
			n = cnt << 9;
		}
		off += n;
		buf += n;
		len -= n;
	}
	return 0;
}

/* the same bytes through the file system and as raw sectors (first and last sector) */
static int raw_check(struct slot *s)
{
	u64 offs[2];
	int i;
	offs[0] = 0;
	offs[1] = ((s->size >> 9) - 1) << 9;
	static unsigned char t[512] __attribute__((aligned(64)));
	for (i = 0; i < 2; i++) {
		if (io_seek(s->io, s->fd, offs[i]) || s->io->read(s->fd, sec2, 512) != 512)
			return -1;
		if (raw_rw(s, offs[i], t, 512, 0) || memcmp(t, sec2, 512))
			return -1;
	}
	return 0;
}

static void raw_setup(struct slot *s)
{
	struct block_device *list[32];
	char name[16];
	unsigned int dev = 0, i;
	u64 total = 0;
	int n;
	if (s->io != &x_io || !x_io.ioctl2 || !bdmx || (s->flags & NTB_O_NORAW) || s->size < 1024 * 1024)
		return;
	n = x_io.ioctl2(s->fd, USBMASS_IOCTL_GET_FRAGLIST, NULL, 0, s->frag, sizeof(s->frag));
	if (n <= 0) {
		say("ntbridge: slot %u: no fragment list (%d): file I/O", (unsigned)(s - slots), n);
		return;
	}
	if (n > MAXFRAG) {
		say("ntbridge: slot %u: %s has %d fragments (raw I/O takes %d): file I/O (slow seeks); copy the file "
		    "again to a freshly formatted pendrive", (unsigned)(s - slots), s->path, n, MAXFRAG);
		return;
	}
	memset(name, 0, sizeof(name));
	memset(list, 0, sizeof(list));
	if (x_io.ioctl2(s->fd, USBMASS_IOCTL_GET_DEVICE_NUMBER, NULL, 0, &dev, sizeof(dev)) < 0)
		return;
	x_io.ioctl2(s->fd, USBMASS_IOCTL_GET_DRIVERNAME, NULL, 0, name, sizeof(name) - 1);
	((void (*)(struct block_device **, unsigned int))bdmx[8])(list, 32);
	{
		/* usbmass_bd numbers devices by root port: two sticks behind one hub get the same
		   number, and the name does not tell which block device holds this file */
		unsigned int k, same = 0;
		for (i = 32, k = 0; k < 32; k++)
			if (list[k] && list[k]->name && !strcmp(list[k]->name, name) && list[k]->devNr == dev &&
			    list[k]->parNr == 0) {
				same++;
				i = k;
			}
		if (same > 1) {
			say("ntbridge: slot %u: %u block devices named %s%u (sticks behind one hub): file I/O",
			    (unsigned)(s - slots), same, name, dev);
			return;
		}
	}
	if (i == 32 || list[i]->sectorSize != 512) {
		say("ntbridge: slot %u: no 512-byte block device %s%u: file I/O", (unsigned)(s - slots), name, dev);
		return;
	}
	s->nfrag = n;
	for (n = 0; n < s->nfrag; n++)
		total += s->frag[n].count;
	if ((total << 9) < s->size) {
		say("ntbridge: slot %u: fragments cover %u of %u KB: file I/O", (unsigned)(s - slots), (unsigned)(total >> 1),
		    (unsigned)(s->size >> 10));
		s->nfrag = 0;
		return;
	}
	s->bd = list[i];
	if (raw_check(s)) {
		say("ntbridge: slot %u: raw sectors differ from the file: file I/O", (unsigned)(s - slots));
		s->bd = 0;
		s->nfrag = 0;
		return;
	}
	say("ntbridge: slot %u: %d fragment(s) on %s%u, first sector %u: raw sector I/O", (unsigned)(s - slots),
	    s->nfrag, name, dev, (unsigned)s->frag[0].sector);
}

/* NTB_O_SCRATCH: the file new, n zero bytes; returns microseconds or -1 */
static int scratch_make(struct slot *s, unsigned int n)
{
	unsigned char *z = rpcbuf + NTB_HDR;
	unsigned int done = 0, t0 = now_us(), k;
	int fd = s->io->open(s->path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0)
		return -1;
	memset(z, 0, NTB_MAXDATA);
	while (done < n) {
		k = n - done > NTB_MAXDATA ? NTB_MAXDATA : n - done;
		if (s->io->write(fd, z, (int)k) != (int)k)
			break;
		done += k;
	}
	s->io->close(fd);
	return done == n ? (int)(now_us() - t0) : -1;
}

static const char *const why[] = {"", "size 0", "size not a multiple of 512",
	"the device empties files opened read/write (old ps2client?)", "test file failed", "size changed on open"};

/* NTB_OPEN: 0 = open; else status, r->result = device error or NTB_R_* */
static int slot_open_new(struct slot *s, struct ntb_req *q, struct ntb_rep *r)
{
	s64 sz0, sz;
	int reason = 0;
	s->io = io_for(s->path);
	s->missing = 0;
	if (s->flags & NTB_O_SCRATCH) {
		int us = scratch_make(s, q->off_lo);
		if (us < 0) {
			r->result = (unsigned int)-1;
			return NTB_EOPEN;
		}
		r->result = (unsigned int)us;
	}
	sz0 = ro_size(s->path);
	if (sz0 < 0 && !(s->flags & NTB_O_CREATE)) {
		r->result = (unsigned int)sz0;
		return NTB_EOPEN;
	}
	if ((s->flags & NTB_O_BLOCK) && sz0 <= 0)
		reason = NTB_R_EMPTY;
	else if ((s->flags & NTB_O_BLOCK) && (sz0 & 511))
		reason = NTB_R_ALIGN;
	else if (s->flags & NTB_O_RDWR)
		reason = rw_probe(s->path);
	if (!reason && sz0 < 0 && (s->flags & NTB_O_PUT)) {
		s->missing = 1;
		s->size = 0;
		return NTB_OK;
	}
	if (!reason) {
		s->fd = s->io->open(s->path, ioflags(s->flags) | (sz0 < 0 ? O_CREAT : 0), 0644);
		if (s->fd < 0) {
			r->result = (unsigned int)s->fd;
			return NTB_EOPEN;
		}
		sz = io_size(s->io, s->fd);
		s->size = sz < 0 ? 0 : (u64)sz;
		if (sz0 >= 0 && sz != sz0) {
			reason = NTB_R_CHANGED;
			slot_close(s);
		}
	}
	if (reason) {
		s->size = sz0 < 0 ? 0 : (u64)sz0;
		say("ntbridge: slot %u: %s size %d: refused: %s", (unsigned)(s - slots), s->path, (int)sz0, why[reason]);
		r->result = (unsigned int)reason;
		return NTB_EREFUSED;
	}
	raw_setup(s);
	return NTB_OK;
}

static int do_rw(struct slot *s, struct ntb_req *q, struct ntb_rep *r, unsigned char *data, int wr)
{
	unsigned int len = q->len, done = 0, t0;
	u64 off = q->off_lo | (u64)q->off_hi << 32;
	int n;
	if (len > NTB_MAXDATA)
		return NTB_ERANGE;
	if (wr && !(s->flags & NTB_O_RDWR))
		return NTB_ERO;
	if (!wr && off >= s->size)
		return NTB_ERANGE;
	t0 = now_us();
	if (s->bd) {
		if (wr && off + len > s->size)
			return NTB_ERANGE;
		n = !wr && off + len > s->size ? (int)(s->size - off) : (int)len;
		if (!raw_rw(s, off, data, (unsigned int)n, wr))
			done = (unsigned int)n;
		st.raw_ops++;
	} else {
		if (!s->io->lseek64 && off + len > 0x7fffffffu)
			return NTB_ERANGE;
		if (io_seek(s->io, s->fd, off))
			return NTB_EIO;
		while (done < len) {
			n = wr ? s->io->write(s->fd, data + done, len - done) : s->io->read(s->fd, data + done, len - done);
			if (n <= 0)
				break;
			done += (unsigned int)n;
		}
	}
	if (wr) {
		st.writes++;
		st.write_bytes += done;
		st.write_us += now_us() - t0;
		if (off + done > s->size)
			s->size = off + done;
	} else {
		st.reads++;
		st.read_bytes += done;
		st.read_us += now_us() - t0;
		if (done < len)
			memset(data + done, 0, len - done);
	}
	r->result = done;
	return done == len ? NTB_OK : NTB_EIO;
}

static int do_put(struct slot *s, unsigned char *data, unsigned int len, struct ntb_rep *r)
{
	int fd, n;
	if (len > NTB_MAXDATA)
		return NTB_ERANGE;
	if (!(s->flags & (NTB_O_PUT | NTB_O_RDWR)))
		return NTB_ERO;
	slot_close(s);
	fd = s->io->open(s->path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0) {
		r->result = (unsigned int)fd;
		if (!s->missing)
			slot_open(s);
		return NTB_EOPEN;
	}
	n = s->io->write(fd, data, len);
	s->io->close(fd);
	slot_open(s);
	r->result = (unsigned int)n;
	return n == (int)len ? NTB_OK : NTB_EIO;
}

static void slot_sync(struct slot *s)
{
	if (s->fd < 0)
		return;
	if (s->bd) {
		if (s->bd->flush)
			s->bd->flush(s->bd);
		return;
	}
	if (s->flags & NTB_O_RDWR) { /* FatFs f_sync is in f_close */
		s->io->close(s->fd);
		s->fd = -1;
		slot_open(s);
	}
}

/* ---- log file: the ring written in batches (4 KB or 2 s) by a thread; host: stays open, other
   devices get open, write, close (the file system writes the directory entry at close) ---- */

static char lpath[NTB_PATHMAX], lold[NTB_PATHMAX + 8];
static const struct fio *lio;
static int lfd = -1, lon;
static unsigned int lmax, lsize, lboot, lpart, lflush_t, lshown_lost;
static volatile unsigned int lflush_req;

static void log_rotate(void)
{
	static unsigned char b[4096];
	int in, out, n;
	lio->remove(lold);
	if (lio->rename && lio->rename(lpath, lold) >= 0)
		return;
	in = lio->open(lpath, O_RDONLY, 0);
	if (in < 0)
		return;
	out = lio->open(lold, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (out >= 0) {
		while ((n = lio->read(in, b, sizeof(b))) > 0)
			if (lio->write(out, b, n) != n)
				break;
		lio->close(out);
	}
	lio->close(in);
}

static void log_create(void)
{
	char b[NTB_PATHMAX + 96];
	int fd, n;
	sfmt(b, sizeof(b), "PS2NT log, boot %u%s, %s, %s\n", lboot, lpart ? ", continued" : "", BUILD, lpath);
	fd = lio->open(lpath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0) {
		printf("ntbridge: log file %s: cannot create (%d)\n", lpath, fd);
		lon = 0;
		return;
	}
	n = (int)strlen(b);
	lsize = lio->write(fd, b, n) == n ? (unsigned int)n : 0;
	if (lio == &rom_io)
		lfd = fd;
	else
		lio->close(fd);
	lon = 1;
}

static unsigned int log_begin(void)
{
	char b[64], *e;
	int fd, n;
	unsigned int boot = 0;
	lio = io_for(lpath);
	strcpy(lold, lpath);
	e = strrchr(lold, '.');
	if (!e || e < strrchr(lold, '/') || e < strchr(lold, ':'))
		e = lold + strlen(lold);
	strcpy(e, ".old");
	fd = lio->open(lpath, O_RDONLY, 0);
	if (fd >= 0) {
		n = lio->read(fd, b, sizeof(b) - 1);
		lio->close(fd);
		if (n > 16 && !strncmp(b, "PS2NT log, boot ", 16)) {
			b[n] = 0;
			for (e = b + 16; *e >= '0' && *e <= '9'; e++)
				boot = boot * 10 + (unsigned int)(*e - '0');
		}
		log_rotate();
	}
	lboot = boot + 1;
	lpart = 0;
	log_create();
	return lboot;
}

static void log_flush(void)
{
	static char b[4096];
	unsigned int n, i, t0;
	int fd = -1, x;
	if (!lon || lr_head == lr_tail)
		return;
	lock();
	t0 = now_us();
	while (lr_head != lr_tail && lon) {
		CpuSuspendIntr(&x);
		n = lr_head - lr_tail;
		if (n > sizeof(b))
			n = sizeof(b);
		for (i = 0; i < n; i++)
			b[i] = lring[(lr_tail + i) & (LRING - 1)];
		lr_tail += n;
		CpuResumeIntr(x);
		if (lsize + n > lmax) {
			if (fd >= 0 && lfd < 0)
				lio->close(fd);
			if (lfd >= 0)
				lio->close(lfd);
			fd = lfd = -1;
			log_rotate();
			lpart++;
			log_create();
			if (!lon)
				break;
		}
		if (fd < 0)
			fd = lfd >= 0 ? lfd : lio->open(lpath, O_WRONLY | O_APPEND, 0);
		if (fd < 0) {
			st.log_lost += n;
			break;
		}
		if (lio->write(fd, b, (int)n) == (int)n) {
			lsize += n;
			st.log_bytes += n;
		} else {
			st.log_lost += n;
		}
	}
	if (fd >= 0 && fd != lfd)
		lio->close(fd);
	st.log_us += now_us() - t0;
	unlock();
	st.log_flushes++;
	lflush_t = now_us();
	if (st.log_lost != lshown_lost) {
		lshown_lost = st.log_lost;
		say("ntbridge: log: %u bytes lost so far (ring full or write error)", st.log_lost);
	}
}

static void tty_pull(void);

static void logw(void *arg)
{
	(void)arg;
	for (;;) {
		unsigned int pend;
		DelayThread(200000);
		tty_pull();
		pend = lr_head - lr_tail;
		if (!lon || !pend)
			continue;
		if (pend < 4096 && now_us() - lflush_t < 2000000u && !lflush_req)
			continue;
		lflush_req = 0;
		log_flush();
	}
}

/* ---- IOP text of the other modules (nttty.irx) ---- */

static int ttysema = -1;
#define TL 32
static char tlines[TL][80]; /* lines for the TV (usbd, bdm, usbmass_bd) */
static unsigned int tl_n;   /* number of the newest line */
static char tpart[160];
static unsigned int tpart_n;

static int tv_line(const char *s)
{
	static const char *const pre[] = {"usbmass_bd", "BDM", "USB", "usbd", "hub", "nttty"};
	unsigned int i;
	for (i = 0; i < sizeof(pre) / sizeof(pre[0]); i++)
		if (!strncmp(s, pre[i], strlen(pre[i])))
			return 1;
	return 0;
}

static void tty_line(const char *s)
{
	char b[176];
	if (!*s || !strncmp(s, "ntbridge", 8) || !strncmp(s, "nthid", 5))
		return; /* in the log already (say, nthid log hook) */
	sfmt(b, sizeof(b), "IOP| %s", s);
	log_line(b);
	if (tv_line(s)) {
		strncpy(tlines[tl_n % TL], s, 78);
		tlines[tl_n % TL][78] = 0;
		tl_n++;
	}
}

static void tty_pull(void)
{
	char b[256];
	int n, i;
	if (!ttyx && !(ttyx = lib_find("nttty", 0x0101)))
		return;
	if (ttysema >= 0)
		WaitSema(ttysema);
	while ((n = ((int (*)(char *, int))ttyx[NTTTY_X_READ])(b, sizeof(b))) > 0)
		for (i = 0; i < n; i++) {
			char c = b[i];
			if (c == '\r')
				continue;
			if (c == '\n' || tpart_n >= sizeof(tpart) - 1) {
				tpart[tpart_n] = 0;
				tty_line(tpart);
				tpart_n = 0;
				if (c == '\n')
					continue;
			}
			tpart[tpart_n++] = c;
		}
	if (ttysema >= 0)
		SignalSema(ttysema);
}

/* ---- USB and pendrive report (NTB_DIAG) ---- */

#define OHCI_RHDA  0xbf801648u
#define OHCI_RHPS0 0xbf801654u

static void **usbx;
static int usbsema = -1; /* NTB_DIAG and the hub watcher: one control request of ours at a time */
static volatile int u_busy, u_res, u_cnt;
static unsigned char u_buf[16] __attribute__((aligned(16)));
static UsbDeviceRequest u_req;

static void u_done(int result, int count, void *arg)
{
	(void)arg;
	u_res = result;
	u_cnt = count;
	u_busy = 0;
}

/* control transfer on the default pipe of devId; USB_RC_* (0 = ok), -1 = no answer in 1 s */
static int u_ctl(int devId, u8 type, u8 req, u16 val, u16 idx, u16 len)
{
	int pipe, r, i;
	if (u_busy)
		return -1;
	pipe = ((int (*)(int, void *))usbx[9])(devId, NULL);
	if (pipe < 0)
		return pipe;
	u_req.requesttype = type;
	u_req.request = req;
	u_req.value = val;
	u_req.index = idx;
	u_req.length = len;
	u_busy = 1;
	r = ((int (*)(int, void *, u32, void *, sceUsbdDoneCallback, void *))usbx[11])(pipe, len ? u_buf : NULL, len,
											 &u_req, u_done, NULL);
	if (r) {
		u_busy = 0;
		return r;
	}
	for (i = 0; i < 100 && u_busy; i++)
		DelayThread(10000);
	return u_busy ? -1 : u_res;
}

static int cat(char *o, int n, int max, const char *f, ...);

/* "1.4" for root port 1, hub port 4; returns the depth (0 = no device) */
static int dev_path(int id, char *at, int max, u8 *path)
{
	int k, a = 0;
	memset(path, 0, 8);
	at[0] = 0;
	if (((int (*)(int, u8 *))usbx[13])(id, path) != 0)
		return 0;
	for (k = 0; k < 6 && path[k]; k++)
		a += sfmt(at + a, max - a, k ? ".%u" : "%u", path[k]);
	return k;
}

/* usbd device id at hub path + port, or 0 */
static int dev_at(const u8 *hub, int depth, unsigned int port)
{
	int id, k;
	u8 path[8];
	char at[24];
	for (id = 1; id < 32; id++) {
		if (!((void *(*)(int, void *, u8))usbx[6])(id, NULL, USB_DT_DEVICE) || dev_path(id, at, sizeof(at), path) != depth + 1)
			continue;
		for (k = 0; k < depth && path[k] == hub[k]; k++)
			;
		if (k == depth && path[depth] == port)
			return id;
	}
	return 0;
}

static struct nthid_info hinfo;

/* nthid's view of usbd device id: " nthid d1 kbd mouse ok" */
static int hid_state(char *o, int n, int max, int id)
{
	static const char *const stn[] = {"setting up", "ok", "FAILED", "gone"};
	unsigned int i, has = 0, st = 9, dev = 0;
	for (i = 0; i < hinfo.nif && i < NTHID_MAXIFS; i++)
		if ((int)hinfo.ifs[i].devid == id) {
			has |= hinfo.ifs[i].has;
			dev = hinfo.ifs[i].dev;
			if (st == 9 || hinfo.ifs[i].state > st)
				st = hinfo.ifs[i].state;
		}
	if (st == 9)
		return cat(o, n, max, " HID, not taken by nthid");
	return cat(o, n, max, " HID: nthid d%u%s%s %s", dev, (has & 1) ? " kbd" : "", (has & 2) ? " mouse" : "",
		   st < 4 ? stn[st] : "?");
}

static int cat(char *o, int n, int max, const char *f, ...)
{
	va_list ap;
	if (n >= max - 1)
		return n;
	va_start(ap, f);
	n += fmt(o + n, max - n, f, ap);
	va_end(ap);
	return n;
}

static const char *port_state(unsigned int st)
{
	if ((st >> 16) & 0x1f)
		return (st & 1) ? ((st & 2) ? "dev+change" : "conn,not enabled+change") : "-+change";
	if (st & 8)
		return "over-current";
	if (!(st & 0x100))
		return "no power";
	if (!(st & 1))
		return "-";
	if (!(st & 2))
		return "conn,not enabled";
	return (st & 0x200) ? "dev LS" : (st & 0x400) ? "dev HS" : "dev FS";
}

static int usb_report(char *o, int n, int max)
{
	unsigned int nrp = *(volatile unsigned int *)OHCI_RHDA & 0xff, i, id;
	n = cat(o, n, max, "root:");
	for (i = 0; i < nrp && i < 2; i++)
		n = cat(o, n, max, " port %u %s", i + 1, port_state(((volatile unsigned int *)OHCI_RHPS0)[i] | 0x100));
	n = cat(o, n, max, "\n");
	if (!usbx && !(usbx = lib_find("usbd", 0x0101)))
		return cat(o, n, max, "usbd: not loaded\n");
	memset(&hinfo, 0, sizeof(hinfo));
	if (hid_lib())
		((int (*)(struct nthid_info *))hidx[NTHID_X_GET_INFO])(&hinfo);
	for (id = 1; id < 32; id++) {
		u8 *d = ((void *(*)(int, void *, u8))usbx[6])((int)id, NULL, USB_DT_DEVICE);
		UsbInterfaceDescriptor *f;
		u8 path[8];
		char at[24];
		if (!d)
			continue;
		dev_path((int)id, at, sizeof(at), path);
		f = ((void *(*)(int, void *, u8))usbx[6])((int)id, NULL, USB_DT_INTERFACE);
		n = cat(o, n, max, "dev %u at %s: %04x:%04x USB %x.%02x cls %02x", id, at, d[8] | d[9] << 8,
			d[10] | d[11] << 8, d[3], d[2], d[4]);
		if (f)
			n = cat(o, n, max, " if %02x/%02x/%02x", f->bInterfaceClass, f->bInterfaceSubClass,
				f->bInterfaceProtocol);
		if (d[4] == USB_CLASS_HUB) {
			unsigned int np, p;
			int r = u_ctl((int)id, 0xa0, USB_REQ_GET_DESCRIPTOR, USB_DT_HUB << 8, 0, 9);
			np = r ? 0 : u_buf[2];
			n = cat(o, n, max, " hub, %u ports%s\n ", np, r ? " (no hub descriptor)" : "");
			for (p = 1; p <= np && p <= 8; p++) {
				r = u_ctl((int)id, 0xa3, USB_REQ_GET_STATUS, 0, (u16)p, 4);
				if (r)
					n = cat(o, n, max, " %u:err %d", p, r);
				else
					n = cat(o, n, max, " %u:%s", p,
						port_state(u_buf[0] | (unsigned int)u_buf[1] << 8 | (unsigned int)u_buf[2] << 16));
			}
		} else if (f && f->bInterfaceClass == USB_CLASS_MASS_STORAGE) {
			n = cat(o, n, max, " storage");
		} else if (f && f->bInterfaceClass == USB_CLASS_HID) {
			n = hid_state(o, n, max, (int)id);
		}
		n = cat(o, n, max, "\n");
	}
	return n;
}

static const char *const frname[] = {"ok", "disk error", "internal error",
	"not ready: a device came, FatFs found no FAT/exFAT on it", "no file", "no path",
	"invalid name", "denied", "exists", "invalid object", "write protected", "invalid drive",
	"not enabled: no volume", "no FAT/exFAT file system", "mkfs aborted", "timeout", "locked",
	"no memory", "too many files", "invalid parameter"};

/* name of an iomanX result for a mass: path (bdmfs_fatfs returns -FRESULT) */
static const char *fr_name(int r)
{
	if (r == -19)
		return "no mass: device (bdmfs_fatfs not loaded) or invalid parameter";
	return r < 0 && r > -20 ? frname[-r] : "?";
}

/* what sector 0 of a block device holds */
static const char *sec0_kind(struct block_device *bd)
{
	static unsigned char b[512] __attribute__((aligned(64)));
	if (bd->sectorSize != 512)
		return "sector size not 512: FatFs here takes 512 only";
	if (bd->read(bd, 0, b, 1) != 1)
		return "sector 0 read error";
	if (!memcmp(b + 3, "EXFAT   ", 8))
		return "exFAT boot sector";
	if (!memcmp(b + 3, "NTFS    ", 8))
		return "NTFS (not supported)";
	if (b[510] != 0x55 || b[511] != 0xaa)
		return "no 55aa signature: not formatted?";
	if (!memcmp(b + 82, "FAT32", 5))
		return "FAT32 boot sector";
	if (!memcmp(b + 54, "FAT1", 4))
		return "FAT12/16 boot sector";
	if (b[450] == 0xee)
		return "protective MBR (GPT)";
	return "MBR or boot sector without FAT id";
}

static int bd_report(char *o, int n, int max, int mounted)
{
	struct block_device *list[20];
	unsigned int i;
	int any = 0;
	if (!bdmx)
		return cat(o, n, max, "bdm: not loaded\n");
	memset(list, 0, sizeof(list));
	((void (*)(struct block_device **, unsigned int))bdmx[8])(list, 20);
	for (i = 0; i < 20; i++) {
		struct block_device *bd = list[i];
		if (!bd)
			continue;
		any = 1;
		n = cat(o, n, max, "bd %s%up%u id %02x start %u, %u MB, %u B/sector", bd->name ? bd->name : "?", bd->devNr,
			bd->parNr, bd->parId, (unsigned int)bd->sectorOffset,
			(unsigned int)(bd->sectorCount >> 11) * (bd->sectorSize >> 9), bd->sectorSize);
		if (!mounted) {
			lock();
			n = cat(o, n, max, ": %s", sec0_kind(bd));
			unlock();
		}
		n = cat(o, n, max, "\n");
	}
	if (!any)
		n = cat(o, n, max, "bd: none (usbmass_bd has not given bdm a device)\n");
	return n;
}

/* volumes mass0: to mass3:; returns the number mounted */
static int vol_report(char *o, int *pn, int max)
{
	int i, r, m = 0, n = *pn;
	char p[8];
	n = cat(o, n, max, "vol:");
	for (i = 0; i < 4; i++) {
		sfmt(p, sizeof(p), "mass%d:", i);
		r = x_dopen ? x_dopen(p) : -19;
		if (r >= 0) {
			x_io.close(r);
			m++;
			n = cat(o, n, max, " %s ok", p);
		} else if (i == 0 || r != -12) {
			n = cat(o, n, max, " %s %d %s", p, r, fr_name(r));
		}
	}
	*pn = cat(o, n, max, "\n");
	return m;
}

static unsigned int do_diag(struct ntb_req *q, struct ntb_rep *r, char *o, int max)
{
	int n = 0, m;
	unsigned int i, first;
	tty_pull();
	o[0] = 0;
	if (q->flags & NTB_DIAG_TABLE) {
		m = vol_report(o, &n, max);
		if (usbsema >= 0)
			WaitSema(usbsema);
		n = usb_report(o, n, max);
		if (usbsema >= 0)
			SignalSema(usbsema);
		n = bd_report(o, n, max, m);
		r->size_lo = (unsigned int)m;
	}
	first = q->off_lo < tl_n ? q->off_lo : tl_n;
	if (tl_n - first > TL)
		first = tl_n - TL;
	for (i = first; i < tl_n; i++)
		n = cat(o, n, max, "> %s\n", tlines[i % TL]);
	o[n] = 0;
	return tl_n;
}

/* ---- hub watcher: a hub port that stays "connected, not enabled" (usbd did not enumerate the
   device) gets a port reset, then a port power cycle, from here. Both make the hub raise a port
   change, which usbd's hub driver reads; with its child state "not connected" it then resets the
   port itself and enumerates (hub.c hubGetPortStatusCallback). GET_STATUS changes nothing. ---- */

static unsigned int hubfix_on = 1;
#define HF_MAX 8
static struct {
	int hub;
	unsigned int port, since, step;
} hf[HF_MAX];

static void hf_say(const char *f, ...)
{
	char b[160];
	va_list ap;
	va_start(ap, f);
	fmt(b, sizeof(b), f, ap);
	va_end(ap);
	say("%s", b);
	if (ttysema >= 0)
		WaitSema(ttysema);
	strncpy(tlines[tl_n % TL], b, 78);
	tlines[tl_n % TL][78] = 0;
	tl_n++;
	if (ttysema >= 0)
		SignalSema(ttysema);
}

static unsigned int port_status(int hub, unsigned int port)
{
	if (u_ctl(hub, 0xa3, USB_REQ_GET_STATUS, 0, (u16)port, 4))
		return 0xffffffffu;
	return u_buf[0] | (unsigned int)u_buf[1] << 8 | (unsigned int)u_buf[2] << 16 | (unsigned int)u_buf[3] << 24;
}

static void hubfix_port(int hub, const char *at, unsigned int port, unsigned int chr, unsigned int pgood, int k)
{
	unsigned int t = now_us(), st;
	int r1, r2;
	if (t - hf[k].since < 5000000u)
		return;
	hf[k].since = t;
	switch (hf[k].step++) {
	case 0:
		st = port_status(hub, port);
		hf_say("hubfix: hub %s port %u: connected, not enabled for 5 s (status %04x change %04x)", at, port,
		       st & 0xffff, st >> 16);
		r1 = u_ctl(hub, 0x23, USB_REQ_SET_FEATURE, 4 /* PORT_RESET */, (u16)port, 0);
		DelayThread(200000);
		st = port_status(hub, port);
		hf_say("hubfix: hub %s port %u: PORT_RESET rc %x, then status %04x change %04x", at, port, r1, st & 0xffff,
		       st >> 16);
		break;
	case 1:
		if ((chr & 3) >= 2) {
			hf_say("hubfix: hub %s port %u: still not enabled; hub has no power switching", at, port);
			break;
		}
		r1 = u_ctl(hub, 0x23, USB_REQ_CLEAR_FEATURE, 8 /* PORT_POWER */, (u16)port, 0);
		DelayThread(500000);
		r2 = u_ctl(hub, 0x23, USB_REQ_SET_FEATURE, 8, (u16)port, 0);
		DelayThread(pgood * 2000u + 100000u);
		st = port_status(hub, port);
		hf_say("hubfix: hub %s port %u: power off rc %x, on rc %x%s, then status %04x change %04x", at, port, r1, r2,
		       (chr & 3) == 0 ? " (ganged: all ports)" : "", st & 0xffff, st >> 16);
		break;
	case 2:
		hf_say("hubfix: hub %s port %u: still not enabled: usbd does not take it (stock usbd: hub.c port off by "
		       "one)", at, port);
		break;
	default:
		break;
	}
}

static void hubwatch(void *arg)
{
	(void)arg;
	for (;;) {
		unsigned int id, p, np, chr, pgood, seen = 0;
		DelayThread(1000000);
		if (!hubfix_on || (!usbx && !(usbx = lib_find("usbd", 0x0101))))
			continue;
		if (usbsema >= 0)
			WaitSema(usbsema);
		for (id = 1; id < 32; id++) {
			u8 *d = ((void *(*)(int, void *, u8))usbx[6])((int)id, NULL, USB_DT_DEVICE), path[8];
			char at[24];
			int depth;
			if (!d || d[4] != USB_CLASS_HUB || u_ctl((int)id, 0xa0, USB_REQ_GET_DESCRIPTOR, USB_DT_HUB << 8, 0, 9))
				continue;
			np = u_buf[2];
			chr = u_buf[3];
			pgood = u_buf[5];
			depth = dev_path((int)id, at, sizeof(at), path);
			for (p = 1; p <= np && p <= 8; p++) {
				unsigned int st = port_status((int)id, p);
				int k, free = -1, bad = st != 0xffffffffu && (st & 1) && !(st & 2) && !dev_at(path, depth, p);
				for (k = 0; k < HF_MAX; k++) {
					if (hf[k].hub == (int)id && hf[k].port == p)
						break;
					if (!hf[k].hub && free < 0)
						free = k;
				}
				if (k == HF_MAX && bad && free >= 0) {
					k = free;
					hf[k].hub = (int)id;
					hf[k].port = p;
					hf[k].since = now_us();
					hf[k].step = 0;
				}
				if (k == HF_MAX)
					continue;
				seen |= 1u << k;
				if (bad) {
					hubfix_port((int)id, at, p, chr, pgood, k);
				} else {
					if (hf[k].step)
						hf_say("hubfix: hub %s port %u: now %s", at, p, port_state(st));
					hf[k].hub = 0;
				}
			}
		}
		for (p = 0; p < HF_MAX; p++)
			if (!(seen & (1u << p)))
				hf[p].hub = 0;
		if (usbsema >= 0)
			SignalSema(usbsema);
	}
}

/* ---- RPC ---- */

static void do_log(struct ntb_req *q, unsigned char *data)
{
	/* one printf per line: long strings may not pass the IOP tty in one piece */
	char *p = (char *)data, *e;
	if (q->len >= NTB_MAXDATA)
		return;
	data[q->len] = 0;
	while (*p) {
		for (e = p; *e && *e != '\n'; e++)
			;
		if (*e)
			*e = 0;
		else
			e = 0;
		log_line(p);
		if (!(q->flags & NTB_LOG_FILEONLY)) {
			tty_out(p);
			if (e)
				tty_out("\n");
		}
		if (!e)
			break;
		p = e + 1;
	}
	if (q->flags & NTB_LOG_FLUSH)
		log_flush();
}

/* failed opens already logged (the launcher retries PS2NT.CFG in several places while USB mounts) */
#define NFAIL 12
static struct {
	char path[64];
	int res;
} fails[NFAIL];
static unsigned int nfails;

/* 1 = this path failed with this result before (no new line) */
static const char *fr_name(int r);

static int fail_seen(const char *path, int res, int ok)
{
	unsigned int i;
	for (i = 0; i < nfails && i < NFAIL; i++)
		if (!strncmp(fails[i].path, path, sizeof(fails[i].path) - 1)) {
			int was = fails[i].res == res;
			fails[i].res = ok ? 1 : res;
			return !ok && was;
		}
	if (ok)
		return 0;
	i = nfails++ % NFAIL;
	strncpy(fails[i].path, path, sizeof(fails[i].path) - 1);
	fails[i].path[sizeof(fails[i].path) - 1] = 0;
	fails[i].res = res;
	return 0;
}

static void *rpc(int fno, void *buf, int size)
{
	struct ntb_req q;
	struct ntb_rep *r = buf;
	unsigned char *data = (unsigned char *)buf + NTB_HDR;
	struct slot *s;
	unsigned int i;
	int status = NTB_OK;
	(void)fno;
	(void)size;
	memcpy(&q, buf, sizeof(q));
	memset(r, 0, sizeof(*r));
	r->magic = NTB_MAGIC;
	r->seq = q.seq;
	st.calls++;
	if (q.pad[0] & 0x80000000u) { /* firmware call; bit 1: NT runs, bit 0: made by its watchdog tick */
		unsigned int t = now_us();
		w_call_us = t;
		if (!(q.pad[0] & 1) || !(q.pad[0] & 2))
			w_nt_us = t;
		w_op = q.op;
		w_clk = q.pad[1];
		w_t1 = q.pad[2];
		w_on = 1;
	}
	if (q.magic != NTB_MAGIC) {
		r->status = NTB_EBADOP;
		return buf;
	}
	s = q.slot < NTB_SLOTS ? &slots[q.slot] : 0;
	w_in_op = q.op;
	w_in_slot = q.slot;
	w_in_us = now_us() | 1;
	switch (q.op) {
	case NTB_PING:
		r->result = NTB_VERSION;
		memset(data, 0, 64);
		strncpy((char *)data, BUILD, 63);
		break;
	case NTB_OPEN:
		if (!s || q.len >= NTB_PATHMAX) {
			status = NTB_EBADSLOT;
			break;
		}
		lock();
		slot_close(s);
		data[q.len] = 0;
		strcpy(s->path, (char *)data);
		s->flags = q.flags;
		s->size = 0;
		if (slow_open_ms && (q.flags & NTB_O_SCRATCH)) {
			say("ntbridge: slowopen test: slot %u open waits %u ms", q.slot, slow_open_ms);
			DelayThread(slow_open_ms * 1000u);
		}
		status = slot_open_new(s, &q, r);
		unlock();
		if (fail_seen(s->path, (int)r->result, status != NTB_EOPEN))
			break;
		say("ntbridge: slot %u: %s %s: %s%s%s, %u bytes%s", q.slot, s->path,
		    (s->flags & NTB_O_RDWR) ? "rw" : (s->flags & NTB_O_PUT) ? "ro+put" : "ro",
		    status == NTB_OK ? (s->missing ? "missing (made by the first PUT)" : "open")
				     : status == NTB_EREFUSED ? "REFUSED" : "FAILED",
		    status == NTB_EOPEN ? " " : "", status == NTB_EOPEN ? fr_name((int)r->result) : "", (unsigned)s->size, s->bd ? ", raw sectors" : s->io == &x_io ? ", iomanX" : "");
		r->size_lo = (unsigned int)s->size;
		r->size_hi = (unsigned int)(s->size >> 32);
		break;
	case NTB_CLOSE:
		if (s) {
			lock();
			slot_close(s);
			s->missing = 0;
			if ((q.flags & NTB_CLOSE_REMOVE) && s->path[0] && s->io)
				s->io->remove(s->path);
			unlock();
		}
		break;
	case NTB_READ:
	case NTB_WRITE:
		if (!(s = get(q.slot))) {
			status = NTB_EBADSLOT;
			break;
		}
		lock();
		test_delay(&q);
		status = do_rw(s, &q, r, data, q.op == NTB_WRITE);
		unlock();
		break;
	case NTB_SIZE:
		if (!(s = get(q.slot))) {
			status = NTB_EBADSLOT;
			break;
		}
		r->size_lo = (unsigned int)s->size;
		r->size_hi = (unsigned int)(s->size >> 32);
		r->result = s->bd ? 1 : 0; /* raw sector I/O */
		break;
	case NTB_SYNC:
		lock();
		test_delay(&q);
		for (i = 0; i < NTB_SLOTS; i++)
			if ((q.slot == NTB_ALL || q.slot == i) && slots[i].fd >= 0)
				slot_sync(&slots[i]);
		unlock();
		if (q.slot == NTB_ALL)
			log_flush();
		break;
	case NTB_PUT:
		if (!(s = get(q.slot))) {
			status = NTB_EBADSLOT;
			break;
		}
		lock();
		status = do_put(s, data, q.len, r);
		unlock();
		break;
	case NTB_KBD:
		do_kbd(&q);
		break;
	case NTB_LOG:
		do_log(&q, data);
		break;
	case NTB_STATS:
		memcpy(data, &st, sizeof(st));
		break;
	case NTB_PAD:
		status = do_pad(&q, r);
		break;
	case NTB_LOGFILE:
		if (q.len >= NTB_PATHMAX || !q.len) {
			status = NTB_ERANGE;
			break;
		}
		lock();
		if (lfd >= 0)
			lio->close(lfd);
		lfd = -1;
		lon = 0;
		data[q.len] = 0;
		strcpy(lpath, (char *)data);
		lmax = q.off_lo ? q.off_lo : 4u << 20;
		if (lmax < 65536)
			lmax = 65536;
		r->result = log_begin();
		unlock();
		say("ntbridge: log file %s: %s, boot %u, rotates at %u KB to %s", lpath, lon ? "open" : "FAILED", lboot,
		    lmax >> 10, lold);
		if (!lon)
			status = NTB_EOPEN;
		break;
	case NTB_DIAG:
		r->result = do_diag(&q, r, (char *)data, (int)(q.len && q.len < NTB_MAXDATA ? q.len : 4096));
		break;
	case NTB_NETINFO:
	case NTB_NETIO:
	case NTB_NETCTL:
		status = net_op(&q, r, data);
		break;
	case NTB_INPUT:
		status = do_input(&q, r);
		break;
	case NTB_TESTDELAY:
		td_min = q.off_lo;
		td_max = q.off_hi > q.off_lo ? q.off_hi : q.off_lo;
		td_every = q.slot ? q.slot : 1;
		td_n = 0;
		say("ntbridge: test delay of block calls from NT: %u-%u ms, every %u. call", td_min, td_max, td_every);
		break;
	case NTB_SNDINFO:
	case NTB_SNDIO:
		status = snd_op(&q, r, data);
		break;
	default:
		status = NTB_EBADOP;
		break;
	}
	{
		unsigned int us = now_us() - w_in_us;
		w_in_us = 0;
		if (us >= 2000000u)
			say("ntbridge: op %u slot %u took %u ms", q.op, q.slot, us / 1000);
	}
	if (status != NTB_OK)
		st.errors++;
	r->status = (unsigned int)status;
	kbd_fill(r);
	if ((q.pad[NTB_RQ_WORD] & NTB_RQ_MOUSE) && (q.op == NTB_KBD || q.op == NTB_LOG || q.op == NTB_PAD))
		mouse_fill((struct ntb_mouse *)data);
	else if ((q.pad[NTB_RQ_WORD] & NTB_RQ_MOUSE) && q.op == NTB_NETIO && !(q.off_lo & 15u) &&
		 q.off_lo <= NTB_MAXDATA - sizeof(struct ntb_mouse))
		mouse_fill((struct ntb_mouse *)(data + q.off_lo));
	return buf;
}

static void server(void *arg)
{
	(void)arg;
	sceSifInitRpc(0);
	sceSifSetRpcQueue(&qd, GetThreadId());
	sceSifRegisterRpc(&sd, NTB_SID, rpc, rpcbuf, NULL, NULL, &qd);
	if (hidx)
		sceSifRegisterRpc(&sd_mouse, MOUSE_SID, mouse_rpc, mbuf, NULL, NULL, &qd);
	say("ntbridge: RPC server %08x ready, buffer %p (%u bytes); mouse server %s", NTB_SID, rpcbuf,
	    (unsigned)sizeof(rpcbuf), hidx ? "500c001 (nthid)" : "not registered (no nthid)");
	sceSifRpcLoop(&qd);
}

/* one line when the EE stops calling, or calls only from its watchdog tick (NT not polling) */
static void eewatch(void *arg)
{
	unsigned int quiet = 0, ntq = 0, clk0 = 0, t, a, b, c, in, in0 = 0, busy_shown = 0;
	(void)arg;
	for (;;) {
		DelayThread(1000000);
		if (push_first) {
			say("ntbridge: first keyboard bytes from nthid (input push): %02x", push_first & 0xff);
			push_first = 0;
		}
		if (!w_on)
			continue;
		t = now_us();
		a = (int)(t - w_call_us) > 0 ? (t - w_call_us) / 1000000u : 0; /* the RPC thread may be newer */
		b = (int)(t - w_nt_us) > 0 ? (t - w_nt_us) / 1000000u : 0;
		in = w_in_us;
		if (in != in0) { /* another call (or none) */
			in0 = in;
			busy_shown = 0;
		}
		c = in && (int)(t - in) > 0 ? (t - in) / 1000000u : 0; /* the RPC thread may be newer */
		if (c >= (busy_shown < 3 ? 3u : busy_shown + 5u)) {
			busy_shown = c;
			say("ntbridge: op %u slot %u busy for %u s (slow device)", w_in_op, w_in_slot, busy_shown);
		}
		if (in)
			continue; /* the EE waits for this call: not an EE stop */
		if (a >= 5 && !quiet) {
			quiet = 1;
			say("ntbridge: EE: no call for %u s (last op %u, NT clock ticks %u, timer 1 ticks %u): EE "
			    "stopped, interrupts off for good, or PS2WD=0", a, w_op, w_clk, w_t1);
			lflush_req = 1;
		} else if (a < 5 && quiet) {
			quiet = 0;
			say("ntbridge: EE: calls again (NT clock ticks %u, timer 1 ticks %u)", w_clk, w_t1);
		}
		if (b >= 10 && !ntq && a < 5) {
			ntq = 1;
			clk0 = w_clk;
			say("ntbridge: EE: no call from NT for %u s, firmware watchdog alive (NT clock ticks %u, timer 1 "
			    "ticks %u)", b, w_clk, w_t1);
			lflush_req = 1;
		} else if (ntq == 1 && b >= 20) {
			ntq = 2;
			say("ntbridge: EE: still no call from NT after %u s; NT clock ticks %u -> %u (%s)", b, clk0, w_clk,
			    w_clk == clk0 ? "clock stopped" : "clock runs");
		} else if (b < 10 && ntq) {
			ntq = 0;
			say("ntbridge: EE: NT calls again (NT clock ticks %u)", w_clk);
		}
	}
}

#ifdef NTB_DEBUG
/* IOP sifcmd buffer and DMA 9/10 on each change (printf only: not for the log file) */
static void watch(void *arg)
{
	volatile unsigned int *b = (volatile unsigned int *)0x19600;
	volatile unsigned int *d10 = (volatile unsigned int *)0xbf801530;
	volatile unsigned int *d9 = (volatile unsigned int *)0xbf801520;
	unsigned int last[24] = {0}, i, ch, lines = 0;
	(void)arg;
	for (;;) {
		ch = 0;
		for (i = 0; i < 16; i++)
			if (b[i] != last[i]) {
				ch = 1;
				last[i] = b[i];
			}
		for (i = 0; i < 4; i++) {
			if (d10[i] != last[16 + i]) {
				ch = 1;
				last[16 + i] = d10[i];
			}
			if (d9[i] != last[20 + i]) {
				ch = 1;
				last[20 + i] = d9[i];
			}
		}
		if (ch && lines++ == 400)
			tty_out("ntbridge: watch: 400 changes printed, quiet from now on\n");
		if (ch && lines <= 400) {
			char b[200];
			sfmt(b, sizeof(b), "ntbridge: cmdbuf %08x %08x %08x %08x | %08x %08x %08x %08x | %08x %08x %08x %08x\n",
			       last[0], last[1], last[2], last[3], last[4], last[5], last[6], last[7], last[8], last[9],
			       last[10], last[11]);
			tty_out(b);
			sfmt(b, sizeof(b), "ntbridge: d10 %08x %08x %08x %08x d9 %08x %08x %08x %08x\n", last[16], last[17], last[18],
			       last[19], last[20], last[21], last[22], last[23]);
			tty_out(b);
		}
		DelayThread(2000);
	}
}
#endif

static int thread(void (*fn)(void *), int prio, int stack)
{
	iop_thread_t t;
	int id;
	t.attr = TH_C;
	t.option = 0;
	t.thread = fn;
	t.stacksize = stack;
	t.priority = prio;
	id = CreateThread(&t);
	if (id > 0)
		StartThread(id, NULL);
	return id;
}

int _start(int argc, char *argv[])
{
	iop_sema_t sm;
	int i;
	for (i = 0; i < argc; i++) {
		if (argv[i] && !strncmp(argv[i], "slowopen=", 9)) {
			const char *p;
			for (p = argv[i] + 9; *p >= '0' && *p <= '9'; p++)
				slow_open_ms = slow_open_ms * 10 + (unsigned int)(*p - '0');
		}
		if (argv[i] && !strcmp(argv[i], "hubfix=0"))
			hubfix_on = 0;
	}
	for (i = 0; i < NTB_SLOTS; i++)
		slots[i].fd = -1;
	sm.attr = 0;
	sm.option = 0;
	sm.initial = 1;
	sm.max = 1;
	devsema = CreateSema(&sm);
	ttysema = CreateSema(&sm);
	usbsema = CreateSema(&sm);
	ttyx = lib_find("nttty", 0x0101);
	io_lookup();
	hid_lib();
	say("%s: iomanX %s, bdm %s, nthid %s, nttty %s%s", BUILD, x_ok ? "found" : "not loaded",
	    bdmx ? "found" : "not loaded", hidx ? "found" : "not loaded",
	    ttyx ? "found" : "not loaded", slow_open_ms ? ", slowopen test" : "");
	say("ntbridge: hub watcher %s", hubfix_on ? "on (hubfix=0 turns it off)" : "off");
	if (hidx)
		((void (*)(void (*)(const char *)))hidx[NTHID_X_SET_LOG_HOOK])(hid_log);
	if (thread(server, 0x28, 0x2000) <= 0)
		return MODULE_NO_RESIDENT_END;
	thread(pusher, 0x26, 0x800); /* under usbd (0x1e, 0x24), over the RPC server (0x28) */
	thread(eewatch, 0x50, 0x1000);
	thread(logw, 0x60, 0x2000);
	thread(hubwatch, 0x58, 0x1000);
#ifdef NTB_DEBUG
	thread(watch, 0x68, 0x800);
#endif
	return MODULE_RESIDENT_END;
}
