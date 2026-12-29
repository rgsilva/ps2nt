/* Watchdog, state report and heartbeat under NT (README.md "Watchdog and state report").
 * EE timer 1 (free, cp0probe2 25d) interrupts every 100 ms; nt_intr takes it and never gives it
 * to NT. Checks run on it and at every firmware entry from NT (interrupt, teq, vendor vector). */
#include "fw.h"
#include "sif.h"
#include "../common/ps2nt.h"
#include "../common/gscons.h"
#include "../common/gsvideo.h"
#include "../../emu/r59emu.h"

#define COUNT_MS 294912u
#define T0_COUNT KSEG1(0x10000000)
#define T0_MODE  KSEG1(0x10000010)
#define T0_COMP  KSEG1(0x10000020)
#define T1_COUNT KSEG1(0x10000800)
#define T1_MODE  KSEG1(0x10000810)
#define T1_COMP  KSEG1(0x10000820)
#define INTC_STAT KSEG1(0x1000f000)
#define INTC_MASK KSEG1(0x1000f010)
#define D_STAT   KSEG1(0x1000e010)
#define D5_CHCR  KSEG1(0x1000c000)
#define D6_CHCR  KSEG1(0x1000c400)
#define T0BIT (1u << PS2NT_INTC_TIM0)
#define T1BIT (1u << PS2NT_INTC_TIM1)
#define EQUF 0x400u
#define OVL_FBP (video_geo()->gsm_ovl) /* report overlay, PSMCT32 640x480 (ntdev.c draws it) */
#define LIMIT_MS 2000u
#define BR_LIMIT_MS 5000u

#define MFC0(r) ({ uint32_t v_; __asm__ volatile("mfc0 %0, $" #r : "=r"(v_)); v_; })

static inline uint32_t rd32(uint32_t a) { return *(volatile uint32_t *)PTR(a); }
static inline void wr32(uint32_t a, uint32_t v) { *(volatile uint32_t *)PTR(a) = v; }

extern struct ps2nt_shared nt_sh;
extern struct r59emu_state fw_emu_state;
extern uint32_t nt_late_ie[2];
extern uint32_t nt_exc_counts[32];
extern uint32_t nt_im7fix;

uint32_t wd_stress;

enum { EV_CLOCK = 1, EV_CARRIER = 2, EV_BRIDGE = 4, EV_MASK = 8, EV_MANUAL = 16, EV_KEYS = 32 };
static const char *const kname[7] = {"none", "sync", "block", "kbd", "mouse", "net", "snd"};

static struct {
	int on, heart, nt, console;
	uint32_t own, last32;
	uint64_t kbd_t, hi, t0, clk_t, car_t, pend_t, vv_t, chk_t, rep_t, heal_t;
	uint32_t heals, clk_n, kbd_n, t1_n, req, hold, held, active, reports, autos, ovl_rows;
	uint32_t vv_max, vv_max_n, vv_long;
} wd;

static struct {
	uint32_t t, epc, a, kb;
} ring[16];
static uint32_t ring_i;

static uint64_t vv_t0;

static uint64_t now64(void)
{
	return fw_now64();
}

static uint32_t ms_since(uint64_t n, uint64_t t)
{
	uint64_t d = (n - t) / COUNT_MS;
	return d > 0xffffffffull ? 0xffffffffu : (uint32_t)d;
}

/* ---- options: environment (NVRAM file) first, then PS2NT.CFG ---- */

int fw_opt(const char *name, char *out, uint32_t max)
{
	const char *e = env_get(name);
	if (e) {
		strlcpy_(out, e, max);
		return 1;
	}
	return cfg_value(fw_cfg, name, out, max);
}

uint32_t fw_opt_u(const char *name, uint32_t def)
{
	char v[32];
	return fw_opt(name, v, sizeof(v)) && v[0] ? strtou_(v, 0, 0) : def;
}

void wd_init(void)
{
	memset(&wd, 0, sizeof(wd));
	memset(ring, 0, sizeof(ring));
	ring_i = 0;
	wd.on = (int)fw_opt_u("PS2WD", 1);
	wd.heart = (int)fw_opt_u("PS2HEART", 0);
	wd_stress = fw_opt_u("PS2STRESS", 0);
	/* SIO under NT: one character costs ~50 us on the console (a 120 ms HAL dump with
	   interrupts off, seen 2026-12-25) and nothing reads it there: off unless PS2SIO=1 */
	sio_nt_on = fw_opt_u("PS2SIO", (MFC0(15) & 0xffffu) == 0x2e20u);
	sio_printf("ARC: wd: watchdog %s, heartbeat %s, stress %x\n", wd.on ? "on" : "off", wd.heart ? "on" : "off",
		   wd_stress);
}

/* nt_install (interrupts off): timer 1 every 100 ms (BUSCLK/256, compare 57600, ZRET) */
void wd_nt_start(void)
{
	uint64_t n;
	wd.nt = 1;
	n = now64();
	wd.t0 = wd.clk_t = wd.car_t = wd.pend_t = wd.vv_t = wd.chk_t = n;
	if (!wd.on)
		return;
	wr32(T1_MODE, 0);
	wr32(T1_COUNT, 0);
	wr32(T1_COMP, 57600);
	wr32(INTC_STAT, T1BIT);
	wr32(T1_MODE, 0x5c2u);
	wd.own = T1BIT;
}

uint32_t wd_intc_own(void)
{
	return wd.own;
}

uint32_t wd_clock_ticks(void)
{
	return wd.clk_n;
}

uint32_t wd_t1_ticks(void)
{
	return wd.t1_n;
}

void wd_clock(void)
{
	wd.clk_n++;
	wd.clk_t = now64();
}

void wd_carrier(void)
{
	wd.car_t = now64();
}

/* PS2NT_FB_CONSOLE: on = the frame buffer mode was on (the HAL takes the display back from the
   video driver: bug check); the first HAL text at boot does not count */
void wd_fb_console(int on)
{
	if (wd.nt && on) {
		wd.console = 1;
		wd.ovl_rows = 0;
	}
}

/* NT's picture is back (mode change): reports, overlay and bars work again */
void wd_fb_on(void)
{
	wd.console = 0;
}

void wd_manual(void)
{
	wd.req = 1;
}

void wd_ring(uint32_t kind, uint32_t epc, uint32_t a, uint32_t b)
{
	uint32_t i = ring_i++ & 15;
	ring[i].t = read_count();
	ring[i].epc = epc;
	ring[i].a = a;
	ring[i].kb = kind << 24 | (b & 0xffffffu);
}

int wd_heart(uint32_t pos[4])
{
	pos[0] = wd.clk_n / 10;
	pos[1] = fb_upload_count();
	pos[2] = wd.kbd_n / 3;
	pos[3] = wd.t1_n;
	return wd.heart && wd.nt && !wd.console;
}

int wd_overlay(uint32_t *fbp, uint32_t *src_y, uint32_t *rows)
{
	if (!wd.ovl_rows || wd.console)
		return 0;
	*fbp = OVL_FBP;
	*src_y = 0; /* cons_overlay: text from row 0 */
	*rows = wd.ovl_rows;
	return 1;
}

/* ---- the state report ---- */

#define RL 24
static char rep[RL][96];
static uint32_t nrep;

static void rl(const char *fmt, ...)
{
	va_list ap;
	if (nrep >= RL)
		return;
	va_start(ap, fmt);
	vsnprintf_(rep[nrep], 80, fmt, ap);
	va_end(ap);
	nrep++;
}

static const char *src_name(uint32_t src, char *b)
{
	if (src == 0)
		return "int";
	if (src == 1)
		return "teq";
	if (src == 99)
		return "t1";
	snprintf_(b, 8, "vv%u", src - 2);
	return b;
}

/* appends to b (size max, length *n), never past the end */
static void cat(char *b, uint32_t *n, uint32_t max, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	*n += (uint32_t)vsnprintf_(b + *n, max - *n, fmt, ap);
	va_end(ap);
	if (*n >= max)
		*n = max - 1;
}

/* self-healing actions; text into act */
static void heal(uint32_t ev, char *act, uint32_t max)
{
	uint32_t n = 0, fixed = 0, m0 = rd32(T0_MODE), irql = *(volatile uint8_t *)PTR(PS2NT_PCR_IRQL);
	act[0] = 0;
	if (ev & EV_CLOCK) {
		if ((m0 & EQUF) && !(rd32(INTC_STAT) & T0BIT)) {
			wr32(T0_MODE, (m0 & 0x3ffu) | EQUF);
			cat(act, &n, max, "T0 EQUF set without INTC bit: cleared; ");
			fixed = 1;
		}
		if (!(m0 & 0x80u))
			cat(act, &n, max, "T0 stopped (mode %x); ", m0);
		if (nt_sh.intc_inservice & T0BIT)
			cat(act, &n, max, "T0 in service (no EOI); ");
		if (irql >= 7)
			cat(act, &n, max, "IRQL %u blocks the clock; ", irql);
	}
	if (ev & (EV_CLOCK | EV_MASK)) {
		if ((rd32(INTC_MASK) & 0x7fffu) != nt_intc_want() || ((rd32(D_STAT) >> 16) & 0x3ffu) != nt_dmac_want()) {
			nt_masks_apply();
			cat(act, &n, max, "masks re-applied; ");
			fixed = 1;
		}
	}
	if (ev & (EV_CARRIER | EV_CLOCK)) {
		/* IRQL table byte (PCR+0x500): the Status mask NT writes at this IRQL */
		uint32_t tbl = *(volatile uint8_t *)PTR(0xfffff500u + (irql & 15)), st = MFC0(12);
		if (!(MFC0(13) & 0x8000u)) {
			if (ev & EV_CARRIER) {
				nt_carrier_rearm();
				cat(act, &n, max, "carrier re-armed; ");
				fixed = 1;
			}
		} else if (!(st & 0x8000u) && (tbl & 0x80u) && irql < 8) {
			/* IP7 pending, IM7 off although the IRQL allows it: deferred sources and APC/DPC
			   wait for a carrier entry that cannot come; the interrupted Status gets IM7 back */
			__asm__ volatile("mtc0 %0, $12\n\tsync.p" ::"r"(st | 0x8000u) : "memory");
			cat(act, &n, max, "IM7 off at IRQL %u (table %02x): set again; ", irql, tbl);
			fixed = 1;
		} else if (!(st & 0x8000u))
			cat(act, &n, max, "IP7 pending, IM7 off at IRQL %u; ", irql);
	}
	if (ev & EV_BRIDGE)
		cat(act, &n, max, "no reply yet: given up at 20 s, late reply awaited; ");
	if (!n)
		snprintf_(act, max, "none");
	if (fixed)
		wd.heals++;
}

static void report(uint32_t ev, uint32_t src)
{
	static const char kc[4] = {'?', 'I', 'T', 'R'};
	char sb[8], act[160], evs[64];
	uint64_t n = now64();
	uint32_t st = MFC0(12), ca = MFC0(13), epc = MFC0(14), i, k, cnt = read_count();
	uint32_t irql = *(volatile uint8_t *)PTR(PS2NT_PCR_IRQL), soft = *(volatile uint32_t *)PTR(PS2NT_PCR_SOFT);
	struct br_state b;
	uint32_t t = ms_since(n, wd.t0); /* since the NT vector install */
	br_state(&b);
	snprintf_(evs, sizeof(evs), "%s%s%s%s%s%s", ev & EV_CLOCK ? "no clock tick for 2 s " : "",
		  ev & EV_CARRIER ? "carrier pending 2 s " : "", ev & EV_BRIDGE ? "bridge call > 5 s " : "",
		  ev & EV_MASK ? "mask differs " : "", ev & EV_KEYS ? "keyboard polled, no reply 3 s " : "",
		  ev & EV_MANUAL ? "manual " : "");
	wd.reports++;
	wd.rep_t = n;
	nrep = 0;
	rl("PS2NT WATCHDOG #%u at %u.%u s from %s: %s", wd.reports, t / 1000, t / 100 % 10, src_name(src, sb), evs);
	rl("action:"); /* filled after the state lines: the registers are shown before the repair */
	rl("Status %08x Cause %08x EPC %08x IRQL %u soft %03x pend %x", st, ca, epc, irql, soft & 0x300u,
	   nt_pending());
	rl("INTC stat %04x mask %04x want %04x | en %04x def %04x isv %04x", rd32(INTC_STAT) & 0x7fffu,
	   rd32(INTC_MASK) & 0x7fffu, nt_intc_want(), nt_sh.intc_enabled, nt_sh.intc_deferred, nt_sh.intc_inservice);
	rl("D_STAT %08x want %03x def %03x isv %03x | D5 %08x D6 %08x", rd32(D_STAT), nt_dmac_want(),
	   nt_sh.dmac_deferred, nt_sh.dmac_inservice, rd32(D5_CHCR), rd32(D6_CHCR));
	rl("T0 mode %04x cnt %04x cmp %04x | T1 mode %04x cnt %04x | ackheal %u", rd32(T0_MODE), rd32(T0_COUNT),
	   rd32(T0_COMP), rd32(T1_MODE), rd32(T1_COUNT), nt_sh.clock_heals);
	rl("Count %08x Cmp %08x | clk %u last %ums | car last %ums", cnt, MFC0(11), wd.clk_n, ms_since(n, wd.clk_t),
	   ms_since(n, wd.car_t));
	rl("ints %u nt %u spur %u def %u car %u", nt_sh.st.ints, nt_sh.st.deliver, nt_sh.st.spurious,
	   nt_sh.st.deferred, nt_sh.st.carrier);
	rl("im7off %u fix %u teq %u | late-ie %u at %08x | heals %u", nt_sh.st.im7off, nt_im7fix, nt_sh.st.teq,
	   nt_late_ie[0], nt_late_ie[1], wd.heals);
	rl("SIF sent %u recv %u other %u tmo %u busy %u | logq %u lost %u", sif.sent, sif.received, sif.rx_other,
	   sif.timeouts, sif.busy, b.logq, b.loglost);
	rl("bridge %s op %u %ums q%u gaveup %u late %u stale %ums | ntb %ums", kname[b.kind % 7], b.op, b.age_ms,
	   b.queued, b.abandoned, b.late, b.stale_ms, b.ntb_ms);
	rl("done sync %u+%u blk %u+%u kbd %u+%u mouse %u+%u | turns %u/%u", b.done[1], b.started[1] - b.done[1],
	   b.done[2], b.started[2] - b.done[2], b.done[3], b.started[3] - b.done[3], b.done[4],
	   b.started[4] - b.done[4], b.turns & 0xffffu, b.turns >> 16);
	rl("emu %u raise %u | sys %u tlb %u | sio drop %u", exc_emulated(), nt_sh.st.raise, nt_exc_counts[8],
	   nt_exc_counts[1] + nt_exc_counts[2] + nt_exc_counts[3], sio_dropped);
	rl("longest call vv%u %u us | calls >10ms %u | kbd %u blk %u", wd.vv_max_n, wd.vv_max / 295, wd.vv_long,
	   b.kbd_calls, b.blk_calls);
	rl("t1 %u uploads %u | pad %04x", wd.t1_n, fb_upload_count(), pad_buttons());
	/* ring, newest first, 9 entries: I = interrupt (Cause IP byte:IRQL>level given to NT),
	   T = teq (code:virtual bits); EPC; age in ms */
	for (k = 0; k < 3; k++) {
		char l[160];
		uint32_t m = 0;
		for (i = 0; i < 3; i++) {
			uint32_t e = (ring_i - 1 - (k * 3 + i)) & 15, kind = ring[e].kb >> 24, d = ring[e].kb & 0xffffffu;
			uint32_t age = (cnt - ring[e].t) / COUNT_MS;
			if (!kind)
				continue;
			if (kind == 1)
				cat(l, &m, sizeof(l), "%c %08x %02x:%u>%x %ums  ", kc[1], ring[e].epc, (ring[e].a >> 8) & 0xff,
				    ring[e].a >> 16, d, age > 9999 ? 9999 : age);
			else
				cat(l, &m, sizeof(l), "%c %08x %03x:%x %ums  ", kc[kind & 3], ring[e].epc, ring[e].a, d,
				    age > 9999 ? 9999 : age);
		}
		l[m] = 0;
		if (m)
			rl("%s", l);
	}
	rl("START+SELECT (pad) or Ctrl+Scroll Lock: hide / new report");
	if (ev & EV_MANUAL)
		snprintf_(act, sizeof(act), "none (manual)");
	else
		heal(ev, act, sizeof(act));
	wd.heal_t = n;
	snprintf_(rep[1], 80, "action: %s", act);
	/* SIO and the IOP log */
	for (i = 0; i < nrep; i++) {
		char l[104];
		snprintf_(l, sizeof(l), "WD| %s\n", rep[i]);
		sio_puts(l);
		br_log_async(l);
	}
	/* screen: overlay over the NT picture, or the text console before the video driver */
	if (wd.console)
		return;
	if (fb_on) {
		cons_overlay("\x9b" "0;37;44m\x9b" "2J", 12, OVL_FBP);
		for (i = 0; i < nrep; i++) {
			char l[104];
			uint32_t m = (uint32_t)snprintf_(l, sizeof(l), i ? "%s\r\n" : "\x9b" "1;33;41m%s\x9b" "0;37;44m\r\n",
							 rep[i]);
			cons_overlay(l, m, OVL_FBP);
		}
		cons_overlay("\x9b" "0m", 3, OVL_FBP);
		wd.ovl_rows = nrep;
		fb_kick(0);
	} else {
		for (i = 0; i < nrep; i++) {
			cons_write(rep[i], (uint32_t)strlen(rep[i]));
			cons_write("\r\n", 2);
		}
	}
}

static void manual(uint32_t src)
{
	if (wd.ovl_rows) {
		wd.ovl_rows = 0;
		sio_puts("WD| overlay hidden\n");
		return;
	}
	report(EV_MANUAL, src);
}

/* every firmware entry from NT (interrupts off or EXL = 1); full checks every 100 ms */
void wd_check(uint32_t src)
{
	uint64_t n;
	uint32_t ev = 0, nw;
	struct br_state b;
	if (!wd.nt)
		return;
	n = now64();
	if (wd.req) {
		wd.req = 0;
		manual(src);
	}
	if (!wd.on || n - wd.chk_t < 100ull * COUNT_MS)
		return;
	wd.chk_t = n;
	if (wd.console)
		return; /* the HAL owns the display (bug check): no automatic report */
	if (wd.clk_n && ms_since(n, wd.clk_t) > LIMIT_MS)
		ev |= EV_CLOCK;
	if (!nt_pending())
		wd.pend_t = n;
	else if (ms_since(n, wd.pend_t) > LIMIT_MS && ms_since(n, wd.car_t) > LIMIT_MS)
		ev |= EV_CARRIER;
	br_state(&b);
	if (((b.kind && b.age_ms > BR_LIMIT_MS) || b.stale_ms > BR_LIMIT_MS) && sif.busy && wd.t1_n >= 10)
		ev |= EV_BRIDGE; /* no reply yet, also after br_tick took the received packets */
	if (wd.kbd_n && ms_since(n, wd.kbd_t) < 500 && b.ntb_ms > 3000)
		ev |= EV_KEYS; /* NT polls the keyboard, but no ntbridge reply (they carry the keys) */
	if ((rd32(INTC_MASK) & 0x7fffu) != nt_intc_want() || ((rd32(D_STAT) >> 16) & 0x3ffu) != nt_dmac_want())
		ev |= EV_MASK;
	wd.active &= ev;
	nw = ev & ~wd.active;
	if (nw && wd.autos < 20 && (!wd.autos || ms_since(n, wd.rep_t) > 10000)) {
		wd.autos++;
		wd.active |= nw;
		report(nw, src);
	} else if (ev && ms_since(n, wd.heal_t) > LIMIT_MS) {
		/* no report (rate limit): the repair still runs, one line on SIO and the IOP log */
		char act[160], l[200];
		heal(ev, act, sizeof(act));
		wd.heal_t = n;
		wd.active |= ev;
		if (act[0] != 'n') {
			snprintf_(l, sizeof(l), "WD| event %x at %u s, no report (rate limit): %s\n", ev,
				  ms_since(n, wd.t0) / 1000, act);
			sio_puts(l);
			br_log_async(l);
		}
	}
}

/* timer 1 (EXL = 1, after wd_check): pad trigger, upload and bridge when NT is silent */
void wd_t1(void)
{
	uint32_t b = pad_buttons(), idle;
	uint64_t n = now64();
	wd.t1_n++;
	if ((b & 9u) == 9u) { /* select + start */
		if (++wd.hold >= 3 && !wd.held) {
			wd.held = 1;
			manual(99);
		}
	} else
		wd.hold = wd.held = 0;
	fb_kick(100);
	idle = ms_since(n, wd.vv_t);
	br_tick(idle);
}

uint32_t wd_vv_in(uint32_t n)
{
	if (n == 14) {
		wd.kbd_n++;
		wd.kbd_t = now64();
	}
	if (n >= 8 && n != 11 && n != 12 && n != 13 && n != 16)
		wd.vv_t = now64(); /* NT calls that use the bridge */
	wd_check(2 + n);
	vv_t0 = fw_now64(); /* VV calls run with interrupts off: never nested */
	return read_count();
}

void wd_vv_out(uint32_t n, uint32_t t0)
{
	uint64_t d64 = fw_now64() - vv_t0;
	uint32_t d = d64 > 0xffffffffull ? 0xffffffffu : (uint32_t)d64;
	(void)t0;
	if (d > 10 * COUNT_MS)
		wd.vv_long++;
	if (d > wd.vv_max) {
		wd.vv_max = d;
		wd.vv_max_n = n;
	}
}

/* STAT line additions (stats.c) */
void wd_stat(char *b, uint32_t max)
{
	struct br_state bs;
	br_state(&bs);
	snprintf_(b, max, " | clk %u t1 %u late-ie %u ackheal %u long %u max vv%u %u us drop %u wd %u/%u rechk %u fix %u"
		  " | br kbd %u/%u mouse %u/%u blk %u/%u", wd.clk_n, wd.t1_n, nt_late_ie[0], nt_sh.clock_heals, wd.vv_long,
		  wd.vv_max_n, wd.vv_max / 295, sio_dropped, wd.reports, wd.heals, nt_recheck_count(), nt_im7fix,
		  bs.started[3], bs.done[3], bs.started[4], bs.done[4], bs.started[2], bs.done[2]);
}
