/* nthid.irx: USB HID driver for ps2nt. One usbd LDD that takes every device with a HID interface
 * (not mass storage), configures it, reads the report descriptor of each HID interface, puts
 * boot interfaces in boot protocol (mode auto/boot) and reads all interrupt IN endpoints. Keys of
 * all keyboards -> one queue of PC scan codes set 1 (typematic in a thread); motion of all mice
 * -> one accumulator. API: nthid.h (export table). Parsing: hid.c.
 * Load arguments: mode=auto|boot|report  typematic=DELAY,PERIOD (ms)  raw=N (debug: raw reports
 * printed per interface). */
#include "irx_imports.h"
#include <usbd_macro.h>
#include "nthid.h"
#include "hid.h"

IRX_ID("nthid", 1, 1);
extern struct irx_export_table _exp_nthid;

#define BUILD "nthid " __DATE__ " " __TIME__
#define MAXDEV 8
#define RDESC_MAX 2048
#define LANG_EN 0x0409

#ifdef NTHID_DEBUG
#define LOGSZ 65536
#define DBG 1
#else
#define LOGSZ 4096
#define DBG 0
#endif

enum { D_FREE, D_SETUP, D_ACTIVE };
enum { S_STR1, S_STR2, S_CFG, S_RDESC, S_PROTO, S_IDLE, S_START, S_DONE };
enum { I_SETUP, I_RUN, I_FAILED, I_GONE };

struct dev;

struct iface {
	struct hid_ifinfo inf;
	struct hid_layout L;
	int pipe, mode, state, layout_ok, switched, led_busy, led_dirty;
	unsigned int reports, errors, consec, shown, buttons;
	unsigned char keys[32];
	unsigned char buf[64] __attribute__((aligned(4)));
	unsigned char led[8] __attribute__((aligned(4)));
};

struct dev {
	int state, id, ctl, step, cur;
	unsigned int gen, vidpid, port;
	const unsigned char *dd, *cfg;
	int cfglen;
	unsigned char *rd;
	struct hid_cfginfo ci;
	struct iface ifs[HID_MAXIF];
	char name[64];
	unsigned char sbuf[256] __attribute__((aligned(4)));
};

static struct dev devs[MAXDEV];
static struct hid_keys keys;
static int m_dx, m_dy, m_wheel, m_changed;
static unsigned int m_last_buttons, m_reports, g_mode, g_leds, g_delay = 500, g_period = 50;
static unsigned int n_attach, n_detach, raw_max = 200;
static int evf_rep = -1, evf_log = -1;
static struct nthid_counters hc;
static struct wmax m_gap;
static unsigned int m_motion_t;

/* ---- helpers ---- */

static int lock(void)
{
	int s;
	CpuSuspendIntr(&s);
	return s;
}

static void unlock(int s)
{
	CpuResumeIntr(s);
}

static unsigned int now_us(void)
{
	iop_sys_clock_t c;
	u32 s, us;
	GetSystemTime(&c);
	SysClock2USec(&c, &s, &us);
	return s * 1000000u + us;
}

/* ---- log: lines into a ring, printed by a low-priority thread (one printf per line) ---- */

static char logbuf[LOGSZ];
static unsigned int log_head, log_tail, log_lost;

static void logl(const char *fmt, ...)
{
	char b[232];
	va_list ap;
	int n, s, i;
	n = hfmt(b, 8, "nthid: ");
	va_start(ap, fmt);
	n += hvfmt(b + n, (int)sizeof(b) - n, fmt, ap);
	va_end(ap);
	s = lock();
	if ((log_head - log_tail) + (unsigned int)n + 1 > LOGSZ) {
		log_lost++;
		unlock(s);
		return;
	}
	for (i = 0; i < n; i++)
		logbuf[(log_head++) % LOGSZ] = b[i];
	logbuf[(log_head++) % LOGSZ] = 0;
	unlock(s);
	if (evf_log >= 0)
		SetEventFlag(evf_log, 1);
}

static void (*log_hook)(const char *line);

void nthid_set_log_hook(void (*fn)(const char *line))
{
	log_hook = fn;
}

static void logger(void *arg)
{
	char b[240];
	unsigned int lost_shown = 0;
	(void)arg;
	for (;;) {
		u32 bits;
		int s, n = 0;
		WaitEventFlag(evf_log, 1, WEF_OR | WEF_CLEAR, &bits);
		for (;;) {
			s = lock();
			if (log_tail == log_head) {
				unlock(s);
				break;
			}
			n = 0;
			while (log_tail != log_head) {
				char c = logbuf[(log_tail++) % LOGSZ];
				if (!c)
					break;
				if (n < (int)sizeof(b) - 1)
					b[n++] = c;
			}
			unlock(s);
			b[n] = 0;
			printf("%s\n", b);
			if (log_hook)
				log_hook(b);
		}
		if (log_lost != lost_shown) {
			lost_shown = log_lost;
			printf("nthid: %u log lines lost (ring full)\n", lost_shown);
		}
	}
}

struct pctx {
	const char *pre;
};

static void line_cb(void *ctx, const char *l)
{
	logl("%s%s", ((struct pctx *)ctx)->pre, l);
}

/* ---- callback argument: slot, interface, generation (stale callbacks are ignored) ---- */

#define ARG(d, i) ((void *)(((unsigned int)((d) - devs) << 12) | ((unsigned int)(i) << 8) | ((d)->gen & 0xff)))

static struct dev *arg_dev(void *a, int *ifi)
{
	unsigned int v = (unsigned int)a, slot = v >> 12;
	struct dev *d;
	if (slot >= MAXDEV)
		return 0;
	d = &devs[slot];
	if (d->state == D_FREE || (d->gen & 0xff) != (v & 0xff))
		return 0;
	if (ifi)
		*ifi = (int)((v >> 8) & 15);
	return d;
}

/* ---- keyboard / mouse state ---- */

static void wake_repeat(void)
{
	if (evf_rep >= 0)
		SetEventFlag(evf_rep, 1);
}

static void repeat_thread(void *arg)
{
	(void)arg;
	for (;;) {
		u32 bits;
		int s = lock(), held = keys.rep_key != 0;
		unlock(s);
		if (!held) {
			WaitEventFlag(evf_rep, 1, WEF_OR | WEF_CLEAR, &bits);
			continue;
		}
		DelayThread(10000);
		{
			unsigned int t = now_us();
			s = lock();
			hk_tick(&keys, t);
			unlock(s);
		}
	}
}

static void show_bytes(struct dev *d, int ifi, unsigned int h0, int n)
{
	char b[120];
	int i, o = 0;
	for (i = 0; i < n && o < (int)sizeof(b) - 4; i++)
		o += hfmt(b + o, (int)sizeof(b) - o, " %02x", keys.q[(h0 + (unsigned int)i) % HK_QUEUE]);
	logl("d%d if%d scan codes:%s", (int)(d - devs) + 1, ifi, b);
}

static const char *mode_name(int m)
{
	return m == HID_MODE_BOOT ? "boot protocol" : m == HID_MODE_REPORT ? "report protocol" : "not decoded";
}

static int is_boot(const struct iface *f)
{
	return f->inf.sub == 1 && (f->inf.proto == 1 || f->inf.proto == 2);
}

static void report_in(struct dev *d, int ifi, int n)
{
	struct iface *f = &d->ifs[ifi];
	struct hid_event e;
	int r, s, nb, sw, show = DBG && f->shown < raw_max;
	unsigned int t = now_us(), h0;
	f->reports++;
	hc.reports++;
	sw = f->switched;
	r = hid_decode(&f->L, f->layout_ok, is_boot(f) ? f->inf.proto : 0, g_mode == NTHID_MODE_AUTO, &f->mode,
		       &f->switched, f->buf, n, &e);
	if (f->switched && !sw)
		logl("d%d if%d: report ID %u with %d bytes on a boot interface: decoding by the report descriptor now",
		     (int)(d - devs) + 1, ifi, f->buf[0], n);
	if (show) {
		char hx[200], ev[200];
		f->shown++;
		hid_hex(hx, sizeof(hx), f->buf, n);
		if (r == 0)
			hid_dump_event(&e, ev, sizeof(ev));
		else
			hfmt(ev, sizeof(ev), "%s", f->mode == HID_MODE_NONE ? "(interface not decoded)" : "(not decoded)");
		logl("d%d if%d raw %u (%d bytes): %s", (int)(d - devs) + 1, ifi, f->shown, n, hx);
		logl("d%d if%d   -> %s", (int)(d - devs) + 1, ifi, ev);
		if (f->shown == raw_max)
			logl("d%d if%d: %u raw reports shown, no more for this interface", (int)(d - devs) + 1, ifi, raw_max);
	}
	if (r)
		return;
	s = lock();
	h0 = keys.head;
	nb = hk_update(&keys, f->keys, &e, t);
	if (e.mouse) {
		m_dx += e.dx;
		m_dy += e.dy;
		m_wheel += e.wheel;
		if (e.dx || e.dy || e.wheel)
			m_changed = 1;
		m_reports++;
		if (e.dx || e.dy) {
			unsigned int g = t - m_motion_t;
			if (hc.motion && g < 1000000u) {
				wmax_put(&m_gap, g, t);
				if (g >= 30000u)
					hc.gaps++;
			}
			m_motion_t = t;
			hc.motion++;
		}
	}
	if (e.btn_valid && e.buttons != f->buttons) {
		f->buttons = e.buttons;
		m_changed = 1;
	}
	unlock(s);
	if (nb) {
		wake_repeat();
		if (show)
			show_bytes(d, ifi, h0, nb);
	}
}

/* ---- interrupt IN ---- */

static void intr_cb(int result, int count, void *arg);

static void intr_start(struct dev *d, int ifi)
{
	struct iface *f = &d->ifs[ifi];
	unsigned int len = f->inf.ep_mps;
	int r;
	if (len > sizeof(f->buf))
		len = sizeof(f->buf);
	r = sceUsbdTransferPipe(f->pipe, f->buf, len, NULL, intr_cb, ARG(d, ifi));
	if (r != USB_RC_OK) {
		f->state = I_FAILED;
		logl("d%d if%d: interrupt transfer not started (usbd %d)", (int)(d - devs) + 1, ifi, r);
	}
}

static void intr_cb(int result, int count, void *arg)
{
	int ifi;
	struct dev *d = arg_dev(arg, &ifi);
	struct iface *f;
	if (!d || ifi >= d->ci.nhid)
		return;
	f = &d->ifs[ifi];
	if (f->state != I_RUN)
		return;
	if ((result == USB_RC_OK || result == USB_RC_DATAOVER || result == USB_RC_DATAUNDER) && count > 0) {
		f->consec = 0;
		report_in(d, ifi, count > (int)sizeof(f->buf) ? (int)sizeof(f->buf) : count);
	} else if (result != USB_RC_OK) {
		f->errors++;
		if (f->errors <= 5)
			logl("d%d if%d: interrupt transfer error %x (%d bytes)", (int)(d - devs) + 1, ifi, result, count);
		if (++f->consec > 50) {
			f->state = I_FAILED;
			logl("d%d if%d: 50 errors in a row, interface stopped", (int)(d - devs) + 1, ifi);
			return;
		}
	}
	intr_start(d, ifi);
}

/* ---- setup sequence (one control transfer at a time per device) ---- */

static void setup_cb(int result, int count, void *arg);

static int ctl(struct dev *d, int rt, int req, int val, int idx, int len, void *buf)
{
	return sceUsbdControlTransfer(d->ctl, rt, req, val, idx, len, buf, setup_cb, ARG(d, 0));
}

static void str_append(struct dev *d, int count)
{
	int n = (int)strlen(d->name), i;
	if (count < 2 || d->sbuf[1] != 3)
		return;
	if (count > d->sbuf[0])
		count = d->sbuf[0];
	if (n && n < (int)sizeof(d->name) - 1)
		d->name[n++] = ' ';
	for (i = 2; i + 1 < count && n < (int)sizeof(d->name) - 1; i += 2) {
		unsigned int c = d->sbuf[i] | (unsigned int)d->sbuf[i + 1] << 8;
		d->name[n++] = (char)(c >= 32 && c < 127 ? c : '?');
	}
	d->name[n] = 0;
}

static void rdesc_done(struct dev *d, int result, int count)
{
	struct iface *f = &d->ifs[d->cur];
	int k = (int)(d - devs) + 1;
	if (result == USB_RC_OK || result == USB_RC_DATAUNDER) {
		char pre[24];
		struct pctx c;
		hfmt(pre, sizeof(pre), "d%d if%d rdesc: ", k, d->cur);
		c.pre = pre;
		if (DBG) {
			int o;
			logl("d%d if%d report descriptor, %d bytes:", k, d->cur, count);
			for (o = 0; o < count; o += 16) {
				char hx[64];
				hid_hex(hx, sizeof(hx), d->rd + o, count - o > 16 ? 16 : count - o);
				logl("d%d if%d rdesc hex %04x: %s", k, d->cur, o, hx);
			}
		}
		hid_parse(d->rd, count, &f->L, DBG ? line_cb : 0, &c);
		f->layout_ok = f->L.nfields > 0 && !f->L.errors;
		if (DBG) {
			hfmt(pre, sizeof(pre), "d%d if%d ", k, d->cur);
			hid_dump_layout(&f->L, line_cb, &c);
		}
		if (f->L.errors || f->L.truncated)
			logl("d%d if%d: report descriptor: %d error(s), %d item(s) not kept", k, d->cur, f->L.errors,
			     f->L.truncated);
	} else
		logl("d%d if%d: GET_DESCRIPTOR(report) failed (usbd %x)", k, d->cur, result);
	if (d->rd) {
		int s = lock();
		FreeSysMemory(d->rd);
		unlock(s);
		d->rd = 0;
	}
}


static void proto_done(struct dev *d, int result)
{
	struct iface *f = &d->ifs[d->cur];
	if (!is_boot(f)) {
		f->mode = f->layout_ok ? HID_MODE_REPORT : HID_MODE_NONE;
		return;
	}
	if (g_mode == NTHID_MODE_REPORT)
		f->mode = f->layout_ok ? HID_MODE_REPORT : HID_MODE_BOOT;
	else if (result == USB_RC_OK)
		f->mode = HID_MODE_BOOT;
	else
		f->mode = f->layout_ok ? HID_MODE_REPORT : HID_MODE_BOOT;
	if (result != USB_RC_OK)
		logl("d%d if%d: SET_PROTOCOL(%d) failed (usbd %x)", (int)(d - devs) + 1, d->cur,
		     g_mode == NTHID_MODE_REPORT ? 1 : 0, result);
}

static void if_start(struct dev *d)
{
	struct iface *f = &d->ifs[d->cur];
	int k = (int)(d - devs) + 1;
	const char *kind = f->inf.proto == 1 && f->inf.sub == 1 ? "boot keyboard" : f->inf.proto == 2 && f->inf.sub == 1
			   ? "boot mouse" : "HID";
	if (f->inf.ep_off < 0) {
		f->state = I_FAILED;
		logl("d%d if%d: %s, no interrupt IN endpoint", k, d->cur, kind);
		return;
	}
	f->pipe = sceUsbdOpenPipe(d->id, (UsbEndpointDescriptor *)(d->cfg + f->inf.ep_off));
	if (f->pipe < 0) {
		f->state = I_FAILED;
		logl("d%d if%d: open endpoint %02x failed (%d)", k, d->cur, f->inf.ep_addr, f->pipe);
		return;
	}
	f->state = I_RUN;
	logl("d%d if%d: %s (%02x/%02x/%02x), %s, endpoint %02x %u bytes every %u ms; descriptor%s%s%s%s%s%s", k,
	     d->cur, kind, f->inf.cls, f->inf.sub, f->inf.proto, mode_name(f->mode), f->inf.ep_addr, f->inf.ep_mps,
	     f->inf.ep_interval, (f->L.has & HL_KBD) ? " keyboard" : "", (f->L.has & HL_MOUSE) ? " mouse" : "",
	     (f->L.has & HL_CONS) ? " consumer" : "", (f->L.has & HL_SYS) ? " system" : "",
	     (f->L.has & HL_VENDOR) ? " vendor" : "", f->L.uses_ids ? ", report IDs" : "");
	intr_start(d, d->cur);
}

/* starts the transfer of d->step; steps without a transfer are done here */
static void setup_issue(struct dev *d)
{
	for (;;) {
		struct iface *f = &d->ifs[d->cur];
		int r = USB_RC_OK, k = (int)(d - devs) + 1;
		switch (d->step) {
		case S_STR1:
		case S_STR2: {
			int idx = d->dd[d->step == S_STR1 ? 14 : 15];
			if (idx && (r = ctl(d, USB_DIR_IN | USB_RECIP_DEVICE, USB_REQ_GET_DESCRIPTOR, (USB_DT_STRING << 8) | idx,
					    LANG_EN, 255, d->sbuf)) == USB_RC_OK)
				return;
			break;
		}
		case S_CFG:
			if ((r = ctl(d, USB_DIR_OUT | USB_RECIP_DEVICE, USB_REQ_SET_CONFIGURATION, d->ci.cfgval, 0, 0, 0)) ==
			    USB_RC_OK)
				return;
			logl("d%d: SET_CONFIGURATION not sent (usbd %x)", k, r);
			break;
		case S_RDESC: {
			unsigned int len = f->inf.rdesc_len;
			if (!len || !f->inf.has_hid)
				break;
			if (len > RDESC_MAX)
				len = RDESC_MAX;
			{
				int s = lock();
				d->rd = AllocSysMemory(ALLOC_FIRST, len, NULL);
				unlock(s);
			}
			if (d->rd && (r = ctl(d, USB_DIR_IN | USB_RECIP_INTERFACE, USB_REQ_GET_DESCRIPTOR, 0x2200, f->inf.ifnum,
					      (int)len, d->rd)) == USB_RC_OK)
				return;
			logl("d%d if%d: report descriptor not read (%s %x)", k, d->cur, d->rd ? "usbd" : "no memory", r);
			if (d->rd) {
				int s = lock();
				FreeSysMemory(d->rd);
				unlock(s);
				d->rd = 0;
			}
			break;
		}
		case S_PROTO:
			if (is_boot(f) && (r = ctl(d, USB_DIR_OUT | USB_TYPE_CLASS | USB_RECIP_INTERFACE, USB_REQ_SET_PROTOCOL,
						    g_mode == NTHID_MODE_REPORT ? 1 : 0, f->inf.ifnum, 0, 0)) == USB_RC_OK)
				return;
			proto_done(d, is_boot(f) ? r : USB_RC_OK);
			break;
		case S_IDLE:
			if (f->mode != HID_MODE_NONE &&
			    ctl(d, USB_DIR_OUT | USB_TYPE_CLASS | USB_RECIP_INTERFACE, USB_REQ_SET_IDLE, 0, f->inf.ifnum, 0, 0) ==
				    USB_RC_OK)
				return;
			break;
		case S_START:
			if_start(d);
			if (++d->cur < d->ci.nhid) {
				d->step = S_RDESC;
				continue;
			}
			d->step = S_DONE;
			continue;
		case S_DONE:
			d->state = D_ACTIVE;
			logl("d%d: ready", k);
			return;
		}
		d->step++;
	}
}

static void setup_cb(int result, int count, void *arg)
{
	struct dev *d = arg_dev(arg, 0);
	if (!d || d->state != D_SETUP)
		return;
	switch (d->step) {
	case S_STR1:
	case S_STR2:
		if (result == USB_RC_OK || result == USB_RC_DATAUNDER)
			str_append(d, count);
		if (d->step == S_STR2)
			logl("d%d: \"%s\"", (int)(d - devs) + 1, d->name);
		break;
	case S_CFG:
		if (result != USB_RC_OK)
			logl("d%d: SET_CONFIGURATION(%u) failed (usbd %x)", (int)(d - devs) + 1, d->ci.cfgval, result);
		break;
	case S_RDESC:
		rdesc_done(d, result, count);
		break;
	case S_PROTO:
		proto_done(d, result);
		break;
	case S_IDLE:
		if (result != USB_RC_OK && DBG)
			logl("d%d if%d: SET_IDLE failed (usbd %x), ignored", (int)(d - devs) + 1, d->cur, result);
		break;
	}
	d->step++;
	setup_issue(d);
}

/* ---- usbd driver ---- */

static int has_class(const unsigned char *c, int len, int cls)
{
	int p;
	for (p = c[0]; p + 9 <= len && c[p] >= 2; p += c[p])
		if (c[p + 1] == 4 && c[p + 5] == cls)
			return 1;
	return 0;
}

static int probe(int id)
{
	const unsigned char *dd = sceUsbdScanStaticDescriptor(id, NULL, USB_DT_DEVICE), *c;
	struct hid_cfginfo ci;
	int i, n, len;
	if (!dd || dd[4] == USB_CLASS_HUB)
		return 0;
	c = sceUsbdScanStaticDescriptor(id, (void *)dd, USB_DT_CONFIG);
	if (!c)
		return 0;
	len = c[2] | c[3] << 8;
	n = hid_walk_config(c, len, &ci);
	if (n <= 0 || has_class(c, len, USB_CLASS_MASS_STORAGE))
		return 0;
	for (i = 0; i < n; i++)
		if (ci.ifs[i].ep_off >= 0)
			break;
	if (i == n)
		return 0;
	for (i = 0; i < MAXDEV; i++)
		if (devs[i].state == D_FREE)
			return 1;
	logl("device %d: HID, but %d devices are in use already", id, MAXDEV);
	return 0;
}

static int connect(int id)
{
	struct dev *d = 0;
	unsigned char path[8];
	int i, k, s;
	unsigned int gen;
	s = lock();
	for (i = 0; i < MAXDEV; i++)
		if (devs[i].state == D_FREE) {
			d = &devs[i];
			break;
		}
	if (!d) {
		unlock(s);
		return 1;
	}
	gen = d->gen + 1;
	memset(d, 0, sizeof(*d));
	d->gen = gen;
	d->state = D_SETUP;
	unlock(s);
	k = (int)(d - devs) + 1;
	n_attach++;
	d->id = id;
	d->dd = sceUsbdScanStaticDescriptor(id, NULL, USB_DT_DEVICE);
	d->cfg = sceUsbdScanStaticDescriptor(id, (void *)d->dd, USB_DT_CONFIG);
	d->cfglen = d->cfg[2] | d->cfg[3] << 8;
	hid_walk_config(d->cfg, d->cfglen, &d->ci);
	d->vidpid = (unsigned int)(d->dd[8] | d->dd[9] << 8) << 16 | (unsigned int)(d->dd[10] | d->dd[11] << 8);
	memset(path, 0, sizeof(path));
	if (sceUsbdGetDeviceLocation(id, path) == USB_RC_OK)
		for (i = 0; i < 7 && path[i]; i++)
			d->port |= (unsigned int)(path[i] & 15) << (4 * i);
	for (i = 0; i < HID_MAXIF; i++) {
		d->ifs[i].inf = d->ci.ifs[i];
		d->ifs[i].pipe = -1;
	}
	logl("d%d: attached: usbd id %d, port %x, %04x:%04x, %u HID interface(s) of %u%s", k, id, d->port, d->vidpid >> 16,
	     d->vidpid & 0xffff, d->ci.nhid, d->ci.nif, d->ci.skipped ? " (some not kept)" : "");
	if (DBG) {
		char pre[16];
		struct pctx c;
		hfmt(pre, sizeof(pre), "d%d ", k);
		c.pre = pre;
		hid_dump_device(d->dd, line_cb, &c);
		hid_dump_config(d->cfg, d->cfglen, line_cb, &c);
	}
	d->ctl = sceUsbdOpenPipe(id, NULL);
	d->step = S_STR1;
	d->cur = 0;
	setup_issue(d);
	return 0;
}

static int disconnect(int id)
{
	int i, j, s;
	for (i = 0; i < MAXDEV; i++) {
		struct dev *d = &devs[i];
		if (d->state == D_FREE || d->id != id)
			continue;
		s = lock();
		for (j = 0; j < d->ci.nhid; j++) {
			hk_release_all(&keys, d->ifs[j].keys);
			if (d->ifs[j].buttons)
				m_changed = 1;
			d->ifs[j].buttons = 0;
			d->ifs[j].state = I_GONE;
		}
		d->state = D_FREE;
		d->gen++;
		unlock(s);
		if (d->rd) {
			s = lock();
			FreeSysMemory(d->rd);
			unlock(s);
			d->rd = 0;
		}
		n_detach++;
		logl("d%d: detached (usbd id %d)", i + 1, id);
	}
	return 0;
}

static sceUsbdLddOps drv = {NULL, NULL, "nthid", probe, connect, disconnect, 0, 0, 0, 0, 0, NULL};

/* ---- API ---- */

int nthid_kbd_read(unsigned char *buf, int max)
{
	int s = lock(), n = hk_read(&keys, buf, max);
	unlock(s);
	return n;
}

int nthid_mouse_read(int *dx, int *dy, int *wheel, unsigned int *buttons)
{
	unsigned int b = 0;
	int i, j, s = lock(), ch;
	for (i = 0; i < MAXDEV; i++)
		if (devs[i].state != D_FREE)
			for (j = 0; j < devs[i].ci.nhid; j++)
				b |= devs[i].ifs[j].buttons;
	if (dx)
		*dx = m_dx;
	if (dy)
		*dy = m_dy;
	if (wheel)
		*wheel = m_wheel;
	if (buttons)
		*buttons = b;
	ch = m_changed || b != m_last_buttons;
	m_dx = m_dy = m_wheel = m_changed = 0;
	m_last_buttons = b;
	unlock(s);
	return ch;
}

static void led_cb(int result, int count, void *arg);

static void led_send(struct dev *d, int ifi)
{
	struct iface *f = &d->ifs[ifi];
	const struct hid_field *lf = f->mode == HID_MODE_REPORT ? hid_led_field(&f->L) : 0;
	int len = 1, rid = 0, i;
	memset(f->led, 0, sizeof(f->led));
	if (lf) {
		int base = f->L.uses_ids ? 1 : 0;
		rid = lf->rid;
		len = hid_output_bytes(&f->L, rid);
		if (len < 1 || len + base > (int)sizeof(f->led))
			return;
		if (base)
			f->led[0] = (unsigned char)rid;
		for (i = 0; i < lf->count; i++) {
			unsigned int u = lf->umin + (unsigned int)i, bit = lf->bitoff + (unsigned int)i * lf->size;
			if (u >= 1 && u <= 5 && (g_leds & (1u << (u - 1))))
				f->led[base + (bit >> 3)] |= (unsigned char)(1u << (bit & 7));
		}
		len += base;
	} else
		f->led[0] = (unsigned char)(g_leds & 0x1f);
	f->led_busy = 1;
	f->led_dirty = 0;
	if (sceUsbdControlTransfer(d->ctl, USB_DIR_OUT | USB_TYPE_CLASS | USB_RECIP_INTERFACE, USB_REQ_SET_REPORT,
				   0x200 | rid, f->inf.ifnum, len, f->led, led_cb, ARG(d, ifi)) != USB_RC_OK)
		f->led_busy = 0;
}

static void led_cb(int result, int count, void *arg)
{
	int ifi;
	struct dev *d = arg_dev(arg, &ifi);
	(void)count;
	if (!d)
		return;
	d->ifs[ifi].led_busy = 0;
	if (result != USB_RC_OK)
		logl("d%d if%d: SET_REPORT(LEDs) failed (usbd %x)", (int)(d - devs) + 1, ifi, result);
	else if (DBG)
		logl("d%d if%d: LEDs %x sent (SET_REPORT ok)", (int)(d - devs) + 1, ifi, g_leds);
	if (d->ifs[ifi].led_dirty)
		led_send(d, ifi);
}

static int is_kbd(const struct iface *f)
{
	if (f->state != I_RUN)
		return 0;
	if (f->mode == HID_MODE_BOOT)
		return f->inf.proto == 1;
	return f->mode == HID_MODE_REPORT && hid_led_field(&f->L) != 0;
}

void nthid_kbd_setleds(unsigned int leds)
{
	int i, j;
	g_leds = leds & 0x1f;
	for (i = 0; i < MAXDEV; i++) {
		struct dev *d = &devs[i];
		if (d->state != D_ACTIVE)
			continue;
		for (j = 0; j < d->ci.nhid; j++) {
			struct iface *f = &d->ifs[j];
			if (!is_kbd(f))
				continue;
			if (f->led_busy)
				f->led_dirty = 1;
			else
				led_send(d, j);
		}
	}
}

void nthid_kbd_config(unsigned int delay_ms, unsigned int period_ms)
{
	int s = lock();
	g_delay = delay_ms;
	g_period = period_ms ? period_ms : 50;
	keys.delay_us = g_delay * 1000u;
	keys.period_us = g_period * 1000u;
	if (!keys.delay_us)
		keys.rep_key = 0;
	unlock(s);
}

static void proto_cb(int result, int count, void *arg)
{
	int ifi;
	struct dev *d = arg_dev(arg, &ifi);
	struct iface *f;
	(void)count;
	if (!d)
		return;
	f = &d->ifs[ifi];
	if (result != USB_RC_OK) {
		logl("d%d if%d: SET_PROTOCOL failed (usbd %x), mode stays %s", (int)(d - devs) + 1, ifi, result,
		     mode_name(f->mode));
		return;
	}
	f->mode = g_mode == NTHID_MODE_REPORT && f->layout_ok ? HID_MODE_REPORT : HID_MODE_BOOT;
	f->switched = 0;
	logl("d%d if%d: now %s", (int)(d - devs) + 1, ifi, mode_name(f->mode));
}

void nthid_set_mode(int mode)
{
	int i, j;
	g_mode = (unsigned int)mode;
	for (i = 0; i < MAXDEV; i++) {
		struct dev *d = &devs[i];
		if (d->state != D_ACTIVE)
			continue;
		for (j = 0; j < d->ci.nhid; j++) {
			struct iface *f = &d->ifs[j];
			if (f->state != I_RUN || !is_boot(f))
				continue;
			sceUsbdControlTransfer(d->ctl, USB_DIR_OUT | USB_TYPE_CLASS | USB_RECIP_INTERFACE, USB_REQ_SET_PROTOCOL,
					       mode == NTHID_MODE_REPORT ? 1 : 0, f->inf.ifnum, 0, NULL, proto_cb, ARG(d, j));
		}
	}
}

int nthid_get_info(struct nthid_info *o)
{
	int i, j, n = 0, s;
	memset(o, 0, sizeof(*o));
	s = lock();
	o->version = NTHID_VERSION;
	o->attaches = n_attach;
	o->detaches = n_detach;
	o->kbd_bytes = keys.bytes;
	o->kbd_lost = keys.lost;
	o->mouse_reports = m_reports;
	o->mode = g_mode;
	o->delay_ms = g_delay;
	o->period_ms = g_period;
	o->leds = g_leds;
	for (i = 0; i < MAXDEV; i++) {
		struct dev *d = &devs[i];
		if (d->state == D_FREE)
			continue;
		o->ndev++;
		for (j = 0; j < d->ci.nhid && n < NTHID_MAXIFS; j++, n++) {
			struct iface *f = &d->ifs[j];
			struct nthid_ifstat *x = &o->ifs[n];
			x->dev = (unsigned int)i + 1;
			x->devid = (unsigned int)d->id;
			x->vidpid = d->vidpid;
			x->ifnum = f->inf.ifnum;
			x->cls_sub_proto = (unsigned int)f->inf.cls << 16 | (unsigned int)f->inf.sub << 8 | f->inf.proto;
			x->mode = (unsigned int)f->mode;
			x->has = f->L.has;
			x->state = (unsigned int)f->state;
			x->reports = f->reports;
			x->errors = f->errors;
			x->rdesc_len = f->inf.rdesc_len;
			x->uses_ids = (unsigned int)f->L.uses_ids;
			x->ep = f->inf.ep_addr;
			x->mps = f->inf.ep_mps;
			x->switched = (unsigned int)f->switched;
			x->port = d->port;
		}
	}
	o->nif = (unsigned int)n;
	unlock(s);
	return n;
}

void nthid_get_counters(struct nthid_counters *c)
{
	unsigned int t = now_us();
	int s = lock();
	*c = hc;
	c->gap_max_us = wmax_get(&m_gap, t);
	unlock(s);
}

int nthid_get_name(unsigned int dev, char *buf, int max)
{
	if (dev < 1 || dev > MAXDEV || devs[dev - 1].state == D_FREE || max <= 0)
		return 0;
	return hfmt(buf, max, "%s", devs[dev - 1].name);
}

/* ---- module ---- */

static unsigned int num(const char *s, const char **end)
{
	unsigned int v = 0;
	while (*s >= '0' && *s <= '9')
		v = v * 10 + (unsigned int)(*s++ - '0');
	if (end)
		*end = s;
	return v;
}

static void args(int argc, char *argv[])
{
	int i;
	for (i = 1; i < argc; i++) {
		const char *a = argv[i], *e;
		if (!strncmp(a, "mode=", 5))
			g_mode = !strcmp(a + 5, "boot") ? NTHID_MODE_BOOT : !strcmp(a + 5, "report") ? NTHID_MODE_REPORT
												     : NTHID_MODE_AUTO;
		else if (!strncmp(a, "typematic=", 10)) {
			g_delay = num(a + 10, &e);
			if (*e == ',')
				g_period = num(e + 1, 0);
			if (!g_period)
				g_period = 50;
		} else if (!strncmp(a, "raw=", 4))
			raw_max = num(a + 4, 0);
	}
}

static int thread(void (*fn)(void *), int prio)
{
	iop_thread_t t;
	int id;
	t.attr = TH_C;
	t.option = 0;
	t.thread = fn;
	t.stacksize = 0x800;
	t.priority = prio;
	id = CreateThread(&t);
	if (id > 0)
		StartThread(id, NULL);
	return id;
}

int _start(int argc, char *argv[])
{
	iop_event_t ef;
	int r;
	args(argc, argv);
	printf("%s%s: mode %s, typematic %u ms / %u ms\n", BUILD, DBG ? " (debug)" : "",
	       g_mode == NTHID_MODE_BOOT ? "boot" : g_mode == NTHID_MODE_REPORT ? "report" : "auto", g_delay, g_period);
	if (RegisterLibraryEntries(&_exp_nthid) != 0) {
		printf("nthid: library already registered\n");
		return MODULE_NO_RESIDENT_END;
	}
	hk_init(&keys, g_delay, g_period);
	ef.attr = EA_SINGLE;
	ef.option = 0;
	ef.bits = 0;
	evf_rep = CreateEventFlag(&ef);
	evf_log = CreateEventFlag(&ef);
	if (evf_rep < 0 || evf_log < 0 || thread(repeat_thread, 0x30) <= 0 || thread(logger, 0x70) <= 0) {
		printf("nthid: no event flag or threads\n");
		ReleaseLibraryEntries(&_exp_nthid);
		return MODULE_NO_RESIDENT_END;
	}
	r = sceUsbdRegisterLdd(&drv);
	if (r != USB_RC_OK) {
		printf("nthid: sceUsbdRegisterLdd failed (%d): usbd.irx not loaded?\n", r);
		ReleaseLibraryEntries(&_exp_nthid);
		return MODULE_NO_RESIDENT_END;
	}
	return MODULE_RESIDENT_END;
}
