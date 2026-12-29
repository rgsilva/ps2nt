/* IOP bridge client: calls of the ntbridge.irx RPC server (../../iop/ntbridge/ntbridge.h) over
 * the firmware SIF layer. One call runs at a time. Synchronous calls for the loader phase and the
 * environment file; asynchronous block requests, keyboard polls and mouse reads for the NT
 * drivers. Every ntbridge reply carries the queued USB keyboard scan codes.
 *
 * Input polls: with ntbridge version 3 (and PS2BRINPUT not 0) each keyboard poll also brings the
 * USB mouse state (NTB_RQ_MOUSE), and polls are also started and collected from the firmware's
 * own vblank and timer 1 interrupts (br_input_tick), so NT's poll DPC finds fresh data. Else (an
 * older ntbridge): separate ps2mouse reads, started and collected only from NT's calls.
 *
 * Turns (a reply takes ~0.2-1 ms on the console; NT's poll DPC reads the mouse, then the keyboard;
 * ps2disk has one request at a time):
 * - a queued block request starts first when the engine is idle, except when an input poll was
 *   refused for it and has waited INPUT_TURN_MS (a network call or a mouse read: TURN_MS): that
 *   one goes first, once;
 * - a new block request waits up to spin_ms for a running input poll, then starts at once;
 * - old protocol: no mouse read right after a mouse read while a keyboard poll is due or keyboard
 *   work waits (log text, LEDs, typematic, pad flags): mouse and keyboard alternate;
 * - input poll: engine idle, nothing queued, last poll INPUT_MS ago (old protocol: 10 ms);
 *   protocol 5: a receive call (K_NET, NTB_NETIO) carries the input poll too, and a due input poll
 *   goes as a receive call when net.c has one due;
 * - sound (snd.c): a call goes first when the engine is free; behind a queued block request it
 *   waits TURN_MS, except an urgent one (IOP ring below half): it goes before the queued block
 *   request, waits up to spin_ms for a running keyboard poll, mouse read or network call, and when
 *   the engine is busy it holds the next block request back for up to SND_HOLD_MS; input polls
 *   still run during the hold.
 *
 * Input push (ntbridge version 6, PS2BRPUSH not 0): the IOP writes keys, mouse sums and its counters
 * into inp_area by SIF DMA (NTB_INPUT); inp_take reads it uncached from NT's calls and the vblank /
 * timer path. Input then never waits for a block call; keyboard polls remain only for log text, LEDs,
 * typematic, pad flags and as a sign of life for the IOP (KEEP_MS).
 * Policy in ../README.md "Bridge turns: disk, input, network, sound". */
#include "fw.h"
#include "sif.h"
#include "../common/ps2nt.h"
#include "../../iop/ntbridge/ntbridge.h"

#define COUNT_MS 294912u
#define CALL_MS 20000u
#define TURN_MS 50u
#define INPUT_TURN_MS 20u /* a refused input poll goes before a queued block request after this */
#define INPUT_MS 8u
#define KEEP_MS 1000u /* push: keyboard poll at least this often */
#define PUSH_LATE 40000u /* push: a gap or an age over this (us) is counted (heartbeat 20 ms + NT poll 10 ms) */
#define STALE_MS 120000u /* a given-up call whose reply does not come: SIF forced free after this */

static uint8_t xbuf[NTB_BUFSIZE] __attribute__((aligned(64)));
static uint32_t seq, present, ntb_version, input_on = 1, next_rq;
uint32_t br_kbd_flags;

enum { K_NONE, K_SYNC, K_BLK, K_KBD, K_MOUSE, K_NET, K_SND, K_NKINDS };

/* USB mouse: RPC server with the ps2mouse.irx id and reply format (ntbridge serves it from nthid.irx):
   motion since the last read */
#define PS2MOUSE_SID  0x500c001u
#define PS2MOUSE_READ 1
static uint32_t mrx[16] __attribute__((aligned(64))); /* struct mouse_data: x, y, wheel, buttons */
static uint32_t mouse_srv, mouse_buf, mouse_calls;
static uint64_t mouse_t;

struct brdev {
	struct blkdev d;
	uint32_t slot;
};
static struct brdev devs[7]; /* slots 0 disk, 1 CD-ROM, 5 CD-ROM 2, 6 OEM floppy */

static struct {
	int kind;
	uint32_t len_out;
	uint64_t t0;
	struct ps2nt_blkreq *blk, *queued;
	struct blkdev *qdev;
	uint64_t kbd_t;
	uint32_t leds, leds_pending, pad_flags, tm_delay, tm_period, tm_pending;
	uint32_t kbd_want, mouse_want; /* a turn was refused: engine busy or a block request queued */
	uint64_t ntb_t, net_t;
	uint32_t last_kind, started[K_NKINDS], done[K_NKINDS]; /* ntb_t: last ntbridge reply (it carries the keys) */
	uint32_t net_want, turns_net;                  /* network calls (net.c) */
	uint32_t snd_want, turns_snd;                  /* sound calls (snd.c) */
	uint64_t snd_t, snd_hold_t;                    /* snd_hold_t: an urgent sound call was refused */
	uint32_t snd_holds;
	uint32_t turns_kbd, turns_mouse;               /* turns taken before a queued block request */
	uint32_t spin_ms;
	uint64_t stale_t;
	uint32_t stale, stale_op, stale_kind; /* a given-up call: its late reply is awaited and dropped */
	uint32_t late_n;
	uint32_t blk_calls, blk_spin_done, blk_pending, kbd_calls, blk_flushes;
	uint32_t mouse_off; /* K_NET with NTB_RQ_MOUSE: offset of the struct ntb_mouse in the reply data */
	uint32_t rq_mouse, mouse_replies, mouse_moves, tick_polls, tick_done, blk_waited; /* rq_mouse: running poll has NTB_RQ_MOUSE */
	uint64_t blk_cycles, blk_bytes;
} eng;

/* input poll timing for the "STAT| inp" line: window values, reset by br_inp_line */
static struct {
	uint32_t polls, net, gap_max, late, reads, stale, age_max, fresh;
	uint32_t by_blk, by_net, by_queue; /* a due poll found a block call / network call running, or a block request queued */
	uint64_t age_sum, done_t, data_t; /* last poll done; start of the newest poll with mouse data */
} inp;

static uint8_t kq[256];
static uint32_t kq_head, kq_tail;

/* input push area: written by the IOP's DMA, read only through kseg1 (no line of it in the D cache) */
static struct ntb_inp inp_area __attribute__((aligned(64)));
static struct {
	uint32_t on, token, seq, keys;    /* seq / keys: last push taken, key bytes taken */
	int32_t mx, my, mw;
	uint64_t t;                       /* last new push seen */
	/* window values for "STAT| inp" */
	uint32_t seen, gap_max, late, torn, lost, late_reads;
	uint32_t iop_gap, iop_wait, hid_gap; /* largest IOP maxima seen */
	struct ntb_inph last, line;       /* header of the newest push; of the newest at the last STAT line */
} pu;

/* text for the IOP log, sent by the next keyboard poll (or by br_tick): callable at any level */
static char logq[4096];
static uint32_t logq_n, logq_lost, abandoned;
static uint32_t origin; /* request pad[0] of the call being started: 1 = made by br_tick */

/* input polls carry the mouse state (ntbridge version 3, PS2BRINPUT not 0, mouse server bound) */
static int combined(void)
{
	return !pu.on && input_on && ntb_version >= 3 && mouse_srv;
}

static uint32_t r16(uint32_t n)
{
	return (n + 15) & ~15u;
}

static uint32_t irq_off(void)
{
	uint32_t s;
	__asm__ volatile("mfc0 %0, $12" : "=r"(s));
	__asm__ volatile("mtc0 %0, $12\n\tsync.p" ::"r"(s & ~1u) : "memory");
	return s;
}

static void irq_on(uint32_t s)
{
	uint32_t c;
	if (!(s & 1u))
		return;
	__asm__ volatile("mfc0 %0, $12" : "=r"(c));
	__asm__ volatile("mtc0 %0, $12\n\tsync.p" ::"r"(c | 1u) : "memory");
}

/* drops the first n bytes of the log queue (the rest came in while they were sent) */
static void logq_drop(uint32_t n)
{
	uint32_t f = irq_off();
	memmove(logq, logq + n, logq_n - n);
	logq_n -= n;
	irq_on(f);
}

static void reply_keys(const struct ntb_rep *r)
{
	uint32_t i, n = r->nkeys > NTB_MAXKEYS ? NTB_MAXKEYS : r->nkeys;
	br_kbd_flags = r->kbdflags | 0x80000000u;
	for (i = 0; i < n; i++) {
		stats_key(r->keys[i]);
		if (((kq_head + 1) & 255) == kq_tail)
			break;
		kq[kq_head] = r->keys[i];
		kq_head = (kq_head + 1) & 255;
	}
}

_Static_assert(sizeof(struct ntb_inph) == 128 && sizeof(struct ntb_inp) == 448, "ntb_inp layout");

static volatile uint32_t *inp_w(void)
{
	return (volatile uint32_t *)PTR(KSEG1(PHYS(&inp_area)));
}

/* a new push: its key bytes into kq, the mouse motion to mouse.c; 1 = new data taken. Any level
   (VV calls with interrupts off, vblank / timer 1 with EXL = 1). */
static int inp_take(void)
{
	volatile uint32_t *w;
	volatile const uint8_t *kb;
	uint32_t h[sizeof(struct ntb_inph) / 4], s1, s2, n, i, head, kh, try;
	uint64_t now;
	if (!pu.on)
		return 0;
	sif_service(); /* the receive channel runs again after a reply packet: pushes land */
	w = inp_w();
	kb = (volatile const uint8_t *)(w + offsetof(struct ntb_inp, keys) / 4);
	for (try = 0;; try++) {
		s2 = w[offsetof(struct ntb_inp, seq_end) / 4];
		if (s2 == pu.seq)
			return 0;
		for (i = 0; i < sizeof(h) / 4; i++)
			h[i] = w[i];
		head = h[offsetof(struct ntb_inph, key_head) / 4];
		n = head - pu.keys;
		if (n > NTB_INP_KEYS) {
			kh = head - NTB_INP_KEYS;
			n = NTB_INP_KEYS;
		} else
			kh = pu.keys;
		/* copied ahead of kq_head; kept only if the push was whole */
		for (i = 0; i < n && ((kq_head + i + 1) & 255) != kq_tail; i++)
			kq[(kq_head + i) & 255] = kb[(kh + i) % NTB_INP_KEYS];
		n = i;
		s1 = w[0];
		if (s1 == s2 && h[1] == NTB_INP_MAGIC && h[2] == pu.token)
			break;
		if (s1 == s2 || try >= 3) {
			if (s1 != s2)
				pu.torn++;
			return 0; /* an old area (other token) or still landing */
		}
		pu.torn++;
	}
	memcpy(&pu.last, h, sizeof(h));
	if (kh != pu.keys)
		pu.lost += kh - pu.keys;
	for (i = 0; i < n; i++)
		stats_key(kq[(kq_head + i) & 255]);
	kq_head = (kq_head + n) & 255;
	pu.keys = kh + n;
	pu.seq = s2;
	mouse_usb_report(pu.last.mx - pu.mx, pu.last.my - pu.my, pu.last.mwheel - pu.mw, pu.last.buttons & 7u);
	pu.mx = pu.last.mx;
	pu.my = pu.last.my;
	pu.mw = pu.last.mwheel;
	br_kbd_flags = pu.last.kbdflags | 0x80000000u;
	now = fw_now64();
	if (pu.t) {
		uint32_t g = (uint32_t)((now - pu.t) / 295);
		if (g > pu.gap_max)
			pu.gap_max = g;
		if (g > PUSH_LATE)
			pu.late++;
	}
	pu.t = now;
	pu.seen++;
	eng.ntb_t = now;
	if (pu.last.push_gap_max > pu.iop_gap)
		pu.iop_gap = pu.last.push_gap_max;
	if (pu.last.dma_wait_max > pu.iop_wait)
		pu.iop_wait = pu.last.dma_wait_max;
	if (pu.last.hid_gap_max > pu.hid_gap)
		pu.hid_gap = pu.last.hid_gap_max;
	return 1;
}

/* the running call is given up: no new call is sent until its late reply came (the IOP writes
   that reply into its server buffer and into xbuf, so a new request there would be overwritten) */
static void give_up(int k, uint32_t op)
{
	eng.stale = 1;
	eng.stale_t = fw_now64();
	eng.stale_op = op;
	eng.stale_kind = (uint32_t)k;
	eng.kind = K_NONE;
	abandoned++;
}

/* 1 = a given-up call still waits for its reply */
static int stale_poll(void)
{
	char m[112];
	uint32_t ms;
	if (!eng.stale)
		return 0;
	ms = (fw_now64() - eng.stale_t) / COUNT_MS;
	if (sif_rpc_poll() == 1) {
		eng.stale = 0;
		eng.late_n++;
		snprintf_(m, sizeof(m), "ARC: bridge: late reply of op %u came %u ms after the give-up, dropped; "
			  "bridge free again\n", eng.stale_op, ms);
	} else if (ms > STALE_MS) {
		eng.stale = 0;
		sif.busy = 0;
		sif.done = 0;
		snprintf_(m, sizeof(m), "ARC: bridge: no late reply of op %u in %u s: SIF forced free (IOP lost?)\n",
			  eng.stale_op, STALE_MS / 1000);
	} else {
		return 1;
	}
	sio_puts(m);
	br_log_async(m);
	return 0;
}

/* no call runs and none is awaited */
static int eng_free(void)
{
	return eng.kind == K_NONE && !stale_poll();
}

/* an urgent sound call was refused SND_HOLD_MS ago or less: a queued block request waits so that
   the sound timer of NT (10 ms) finds the engine free */
#define SND_HOLD_MS 20u
static int snd_calling; /* br_snd_start runs service(): no input poll started there */
static int snd_hold(void)
{
	return eng.snd_hold_t && fw_now64() - eng.snd_hold_t < SND_HOLD_MS * COUNT_MS;
}

/* request header + data are in xbuf; starts the call */
static int start(int kind, uint32_t op, uint32_t slot, uint64_t off, uint32_t len_in, uint32_t len_out,
		 uint32_t flags)
{
	struct ntb_req *q = (struct ntb_req *)xbuf;
	uint32_t ssize = NTB_HDR + r16(len_in), rsize = NTB_HDR + r16(len_out);
	memset(q, 0, sizeof(*q));
	q->magic = NTB_MAGIC;
	q->op = op;
	q->slot = slot;
	q->off_lo = (uint32_t)off;
	q->off_hi = (uint32_t)(off >> 32);
	q->len = op == NTB_READ ? len_out : len_in;
	q->flags = flags;
	q->seq = ++seq;
	/* for the IOP watch: bit 31 firmware, bit 1 NT running, bit 0 made by br_tick; ticks */
	q->pad[0] = 0x80000000u | (fw_ntmode ? 2u : 0) | origin;
	q->pad[1] = wd_clock_ticks();
	q->pad[2] = wd_t1_ticks();
	q->pad[NTB_RQ_WORD] = next_rq;
	eng.rq_mouse = next_rq & NTB_RQ_MOUSE;
	next_rq = 0;
	sif_dcache_wbinv(xbuf, ssize > rsize ? ssize : rsize);
	if (sif_call_start(op, PHYS(xbuf), ssize, PHYS(xbuf), rsize))
		return -1;
	eng.kind = kind;
	eng.last_kind = (uint32_t)kind;
	eng.started[kind]++;
	eng.len_out = len_out;
	eng.t0 = fw_now64();
	return 0;
}

static void finish_blk(void);
static void start_queued(void);
static int kbd_due(void);
static void kbd_start(void);
static void input_kick(void);
static int mouse_start(void);

/* an input poll with mouse state came back */
static void inp_done(int net)
{
	uint64_t now = fw_now64();
	if (inp.done_t) {
		uint32_t g = (uint32_t)((now - inp.done_t) / 295);
		if (g > inp.gap_max)
			inp.gap_max = g;
		if (g > 15000)
			inp.late++;
	}
	inp.done_t = now;
	inp.data_t = eng.t0;
	inp.fresh = 1;
	inp.polls++;
	if (net)
		inp.net++;
}

/* NT's mouse read (mouse.c): stale = no input poll came back since the last read */
void br_inp_read(void)
{
	uint32_t a;
	if (!present)
		return;
	if (pu.on) {
		/* age = time since the newest push came */
		inp.reads++;
		if (pu.t) {
			a = (uint32_t)((fw_now64() - pu.t) / 295);
			inp.age_sum += a;
			if (a > inp.age_max)
				inp.age_max = a;
			if (a > PUSH_LATE)
				pu.late_reads++;
		}
		return;
	}
	if (!combined())
		return;
	inp.reads++;
	if (!inp.fresh)
		inp.stale++;
	inp.fresh = 0;
	if (inp.data_t) {
		a = (uint32_t)((fw_now64() - inp.data_t) / 295);
		inp.age_sum += a;
		if (a > inp.age_max)
			inp.age_max = a;
	}
}

/* "STAT| inp" line (stats.c, EXL = 1) */
static void push_line(void)
{
	char b[400];
	const struct ntb_inph *l = &pu.last, *o = &pu.line;
	snprintf_(b, sizeof(b), "STAT| inp push seen %u gap max %u ms, >40 ms %u | reads %u age avg %u max %u ms, "
		  ">40 ms %u | torn %u keys lost %u | IOP pushes %u gap max %u ms, busy %u wait max %u ms, fail %u | "
		  "HID reports %u motion %u gap max %u ms, 30-1000 ms %u\n", pu.seen, pu.gap_max / 1000, pu.late,
		  inp.reads, inp.reads ? (uint32_t)(inp.age_sum / inp.reads / 1000) : 0, inp.age_max / 1000,
		  pu.late_reads, pu.torn, pu.lost, l->pushes - o->pushes, pu.iop_gap / 1000, l->dma_busy - o->dma_busy,
		  pu.iop_wait / 1000, l->dma_fail - o->dma_fail, l->hid_reports - o->hid_reports,
		  l->hid_motion - o->hid_motion, pu.hid_gap / 1000, l->hid_gaps - o->hid_gaps);
	sio_puts(b);
	br_log_async(b);
	pu.line = pu.last;
	pu.seen = pu.gap_max = pu.late = pu.torn = pu.lost = pu.late_reads = 0;
	pu.iop_gap = pu.iop_wait = pu.hid_gap = 0;
	inp.reads = inp.age_max = 0;
	inp.age_sum = 0;
}

void br_inp_line(void)
{
	char b[200];
	if (!present)
		return;
	if (pu.on) {
		push_line();
		return;
	}
	if (!combined())
		return;
	snprintf_(b, sizeof(b), "STAT| inp polls %u (net %u) gap max %u ms, >15 ms %u | reads %u stale %u age avg %u max %u ms "
		  "| waited for blk %u net %u queue %u\n", inp.polls, inp.net, inp.gap_max / 1000, inp.late, inp.reads,
		  inp.stale, inp.reads ? (uint32_t)(inp.age_sum / inp.reads / 1000) : 0, inp.age_max / 1000, inp.by_blk,
		  inp.by_net, inp.by_queue);
	sio_puts(b);
	br_log_async(b);
	inp.polls = inp.net = inp.gap_max = inp.late = inp.reads = inp.stale = inp.age_max = 0;
	inp.by_blk = inp.by_net = inp.by_queue = 0;
	inp.age_sum = 0;
}

/* completion of the running call; returns 1 when a call ended (result in xbuf) */
static int complete(void)
{
	struct ntb_rep *r = (struct ntb_rep *)xbuf;
	int k = eng.kind;
	if (k == K_NONE)
		return 0;
	if (sif_rpc_poll() != 1) {
		if (fw_now64() - eng.t0 > (uint64_t)CALL_MS * COUNT_MS && k != K_SYNC) {
			/* no reply: the call is given up; its late reply is dropped by stale_poll */
			char m[112];
			uint32_t op = k == K_MOUSE ? 0 : ((struct ntb_req *)xbuf)->op;
			snprintf_(m, sizeof(m), "ARC: bridge: call kind %d (op %u) given up after %u s; its reply is "
				  "awaited\n", k, op, CALL_MS / 1000);
			sio_puts(m);
			br_log_async(m);
			give_up(k, op);
			if (k == K_BLK && eng.blk) {
				eng.blk->status = PS2NT_BLKS_IO;
				eng.blk->fw[0] = 0;
				eng.blk = 0;
			}
			return 1;
		}
		return 0;
	}
	eng.kind = K_NONE;
	eng.done[k]++;
	if (k != K_MOUSE)
		eng.ntb_t = fw_now64();
	if (k == K_MOUSE) {
		sif_dcache_wbinv(mrx, sizeof(mrx));
		mouse_usb_report((int32_t)mrx[0], (int32_t)mrx[1], (int32_t)mrx[2], mrx[3] & 7u);
		return 1;
	}
	sif_dcache_wbinv(xbuf, NTB_HDR + r16(eng.len_out));
	if (r->magic == NTB_MAGIC)
		reply_keys(r);
	if ((k == K_KBD || k == K_NET) && eng.rq_mouse) {
		const struct ntb_mouse *m = (const struct ntb_mouse *)(xbuf + NTB_HDR + (k == K_NET ? eng.mouse_off : 0));
		if (r->magic == NTB_MAGIC && m->magic == NTB_MOUSE_MAGIC) {
			eng.mouse_replies++;
			inp_done(k == K_NET);
			if (m->dx || m->dy || m->wheel)
				eng.mouse_moves++;
			mouse_usb_report(m->dx, m->dy, m->wheel, m->buttons & 7u);
		}
	}
	if (k == K_BLK)
		finish_blk();
	else if (k == K_NET)
		net_done(r, xbuf + NTB_HDR);
	else if (k == K_SND)
		snd_done(r, xbuf + NTB_HDR);
	return 1;
}

/* runs the engine: completes the running call, starts the queued block request (or first a
   keyboard poll / mouse read that waited TURN_MS for it) */
static void service(void)
{
	uint64_t now;
	if (eng.kind != K_NONE && eng.kind != K_SYNC)
		complete();
	if (!eng_free() || !eng.queued)
		return;
	now = fw_now64();
	if (eng.kbd_want && now - eng.kbd_t > INPUT_TURN_MS * COUNT_MS) {
		eng.turns_kbd++;
		kbd_start();
		return;
	}
	if (eng.mouse_want && now - mouse_t > TURN_MS * COUNT_MS && mouse_start() == 0) {
		eng.turns_mouse++;
		return;
	}
	if (eng.net_want && now - eng.net_t > TURN_MS * COUNT_MS) {
		if (net_turn() == 0) {
			eng.turns_net++;
			return;
		}
		eng.net_want = 0;
	}
	if (eng.snd_want && now - eng.snd_t > TURN_MS * COUNT_MS) {
		if (snd_turn() == 0) {
			eng.turns_snd++;
			return;
		}
		eng.snd_want = 0;
	}
	if (snd_hold()) {
		if (kbd_due() && !snd_calling)
			kbd_start();
		return;
	}
	start_queued();
}

/* 0 = free; -1 = a call (or the late reply of a given-up one) still runs after CALL_MS */
static int wait_idle(void)
{
	uint64_t t0 = fw_now64();
	while (eng.kind != K_NONE && eng.kind != K_SYNC)
		complete();
	while (stale_poll())
		if (fw_now64() - t0 > (uint64_t)CALL_MS * COUNT_MS)
			return -1;
	return 0;
}

void br_idle(void)
{
	if (!present)
		return;
	if (wait_idle())
		return;
	while (eng.queued) {
		start_queued();
		if (wait_idle())
			return;
	}
}

/* synchronous call; data_in copied to the request, reply data stays in xbuf + NTB_HDR */
static int call(uint32_t op, uint32_t slot, uint64_t off, const void *data_in, uint32_t len_in, uint32_t len_out,
		uint32_t flags, struct ntb_rep *rep)
{
	struct ntb_rep *r = (struct ntb_rep *)xbuf;
	if (!sif.server)
		return -1;
	if (wait_idle())
		return -1;
	if (logq_n && op != NTB_LOG && present) {
		/* queued log text first (loader phase: no keyboard polls send it) */
		uint32_t n = logq_n;
		if (call(NTB_LOG, 0, 0, logq, n, 0, 0, 0) == NTB_OK)
			logq_drop(n);
	}
	if (data_in && len_in)
		memcpy(xbuf + NTB_HDR, data_in, len_in);
	if (start(K_SYNC, op, slot, off, len_in, len_out, flags))
		return -1;
	if (sif_rpc_wait(CALL_MS)) {
		char m[96];
		snprintf_(m, sizeof(m), "ARC: bridge: op %u: no reply in %u ms, given up; its reply is awaited\n", op,
			  fw_ms_since(eng.t0));
		br_log_async(m);
		give_up(K_SYNC, op);
		return -1;
	}
	sif_dcache_wbinv(xbuf, NTB_HDR + r16(len_out));
	eng.kind = K_NONE;
	eng.done[K_SYNC]++;
	eng.ntb_t = fw_now64();
	if (r->magic != NTB_MAGIC) {
		sio_printf("ARC: bridge: bad reply magic %08x (op %u)\n", r->magic, op);
		return -1;
	}
	reply_keys(r);
	if (rep)
		memcpy(rep, r, sizeof(*rep));
	return (int)r->status;
}

void br_configure(void)
{
	const char *e = env_get("PS2BRSPIN");
	if (e) {
		eng.spin_ms = strtou_(e, 0, 10);
		sio_printf("ARC: bridge: a block request spins %u ms, then PENDING\n", eng.spin_ms);
	}
	input_on = fw_opt_u("PS2BRINPUT", 1) != 0;
}

/* input push on (after PS2NT.CFG is read: mouse_init); PS2BRPUSH=0 keeps the polls. Also the test
   option PS2BLKDELAY=MIN[-MAX][,N]: every Nth block call from NT waits MIN..MAX ms on the IOP. */
void br_push_init(void)
{
	struct ntb_rep rep;
	char v[48];
	volatile uint32_t *w = inp_w();
	uint32_t i, tok;
	if (!present || ntb_version < 6)
		return;
	if (fw_opt("PS2BLKDELAY", v, sizeof(v)) && v[0]) {
		const char *p = v;
		uint32_t lo = strtou_(p, &p, 10), hi = lo, every = 1;
		if (*p == '-')
			hi = strtou_(p + 1, &p, 10);
		if (*p == ',')
			every = strtou_(p + 1, &p, 10);
		call(NTB_TESTDELAY, every, lo | (uint64_t)hi << 32, 0, 0, 0, 0, 0);
		fw_diag("bridge: TEST: block calls from NT wait %u-%u ms (every %u. call) on the IOP\r\n", lo, hi,
			every ? every : 1);
	}
	if (!fw_opt_u("PS2BRPUSH", 1))
		return;
	sif_dcache_wbinv(&inp_area, sizeof(inp_area));
	for (i = 0; i < sizeof(inp_area) / 4; i++)
		w[i] = 0;
	tok = read_count() | 1u;
	if (call(NTB_INPUT, 0, PHYS(&inp_area) | (uint64_t)tok << 32, 0, 0, 0, 0, &rep) != NTB_OK) {
		fw_diag("bridge: input push refused by the IOP: keyboard and mouse polls\r\n");
		return;
	}
	memset(&pu, 0, sizeof(pu));
	pu.token = tok;
	pu.on = 1;
	fw_diag("bridge: input pushed by the IOP (area %08x, poll %u us)\r\n", PHYS(&inp_area), rep.result);
}

/* before a restart: the IOP stops writing the area */
void br_push_off(void)
{
	if (!pu.on)
		return;
	inp_take();
	pu.on = 0;
	call(NTB_INPUT, 0, 0, 0, 0, 0, 0, 0);
}

int br_present(void)
{
	return present;
}

uint32_t br_version(void)
{
	return present ? ntb_version : 0;
}

int br_init(void)
{
	struct ntb_rep rep;
	uint64_t t0;
	memset(&eng, 0, sizeof(eng));
	memset(&pu, 0, sizeof(pu));
	eng.spin_ms = 2;
	present = 0;
	if (sif_bind(NTB_SID, 3000)) {
		/* other send/receive forms (probes/sifprobe variants), one line each */
		static const uint32_t opts[] = {SIF_OPT_D5RESET, SIF_OPT_D6DIR, SIF_OPT_NORMAL,
						SIF_OPT_D6DIR | SIF_OPT_D5RESET};
		uint32_t i, iopbuf = sif.iopbuf;
		fw_printf("bridge: no ntbridge RPC server on the IOP\r\n");
		sif_regdump(fw_diag);
		for (i = 0; i < sizeof(opts) / sizeof(opts[0]); i++) {
			int r;
			sif_opt = opts[i];
			r = sif_init(iopbuf) ? -2 : sif_bind(NTB_SID, 1000);
			fw_diag("SIF retry with option %x: %s\r\n", sif_opt, r ? "no bind" : "BOUND");
			if (!r)
				break;
		}
		if (i == sizeof(opts) / sizeof(opts[0])) {
			sif_opt = 0;
			sif_regdump(fw_diag);
			return -1;
		}
	}
	{
		/* first IOP log line: SIF works in both directions after the takeover */
		static const char m[] = "DIAG| bridge: bound to ntbridge, SIF works after the takeover\n";
		call(NTB_LOG, 0, 0, m, sizeof(m) - 1, 0, 0, 0);
	}
	t0 = fw_now64();
	if (call(NTB_PING, 0, 0, 0, 0, 64, 0, &rep) != NTB_OK) {
		fw_printf("bridge: ping failed\r\n");
		sif_regdump(fw_diag);
		return -1;
	}
	present = 1;
	ntb_version = rep.result;
	xbuf[NTB_HDR + 63] = 0;
	fw_diag("bridge: %s, protocol %u, ping %u us, keyboard %s\r\n", (char *)xbuf + NTB_HDR, rep.result,
		(uint32_t)((fw_now64() - t0) / 295), (rep.kbdflags & 1) ? "open" : "not open");
	return 0;
}

int br_slot_size(uint32_t slot, uint64_t *size)
{
	struct ntb_rep rep;
	int s = call(NTB_SIZE, slot, 0, 0, 0, 0, 0, &rep);
	if (s)
		return -1;
	*size = rep.size_lo | (uint64_t)rep.size_hi << 32;
	return 0;
}

int br_read(uint32_t slot, uint64_t off, void *buf, uint32_t len)
{
	while (len) {
		uint32_t n = len > NTB_MAXDATA ? NTB_MAXDATA : len;
		if (call(NTB_READ, slot, off, 0, 0, n, 0, 0) != NTB_OK)
			return -1;
		memcpy(buf, xbuf + NTB_HDR, n);
		buf = (uint8_t *)buf + n;
		off += n;
		len -= n;
	}
	return 0;
}

int br_write(uint32_t slot, uint64_t off, const void *buf, uint32_t len)
{
	while (len) {
		uint32_t n = len > NTB_MAXDATA ? NTB_MAXDATA : len;
		if (call(NTB_WRITE, slot, off, buf, n, 0, 0, 0) != NTB_OK)
			return -1;
		buf = (const uint8_t *)buf + n;
		off += n;
		len -= n;
	}
	return 0;
}

int br_put(uint32_t slot, const void *buf, uint32_t len)
{
	return call(NTB_PUT, slot, 0, buf, len, 0, 0, 0) == NTB_OK ? 0 : -1;
}

int br_sync(uint32_t slot)
{
	return call(NTB_SYNC, slot, 0, 0, 0, 0, 0, 0) == NTB_OK ? 0 : -1;
}

/* opens a slot (NTB_O_* flags, off = NTB_O_SCRATCH size); *result = reply result, *raw = raw sectors */
int br_open_slot(uint32_t slot, const char *path, uint32_t flags, uint32_t off, uint64_t *size, uint32_t *result,
		 int *raw)
{
	struct ntb_rep rep;
	if (call(NTB_OPEN, slot, off, path, (uint32_t)strlen(path) + 1, 0, flags, &rep) != NTB_OK)
		return -1;
	*result = rep.result;
	if (call(NTB_SIZE, slot, 0, 0, 0, 0, 0, &rep) != NTB_OK)
		return -1;
	*size = rep.size_lo | (uint64_t)rep.size_hi << 32;
	*raw = (int)(rep.result & 1);
	return 0;
}

int br_close(uint32_t slot, int remove)
{
	return call(NTB_CLOSE, slot, 0, 0, 0, 0, remove ? NTB_CLOSE_REMOVE : 0, 0) == NTB_OK ? 0 : -1;
}

void br_log_async(const char *s)
{
	uint32_t n = (uint32_t)strlen(s), f = irq_off();
	if (logq_n + n >= sizeof(logq)) {
		logq_lost++;
	} else {
		memcpy(logq + logq_n, s, n);
		logq_n += n;
	}
	irq_on(f);
}

/* starts a LOG call with the queued text (engine idle) */
static int log_start(void)
{
	uint32_t n = logq_n;
	if (!n)
		return 0;
	memcpy(xbuf + NTB_HDR, logq, n);
	logq_drop(n);
	next_rq = combined() ? NTB_RQ_MOUSE : 0;
	start(K_KBD, NTB_LOG, 0, 0, n, next_rq ? sizeof(struct ntb_mouse) : 0, 0);
	return 1;
}

/* queued, then sent at once with the queue when no call runs */
void br_log(const char *s)
{
	static int in;
	uint32_t n;
	br_log_async(s);
	if (!present || in || !eng_free())
		return;
	in = 1;
	n = logq_n;
	if (n && call(NTB_LOG, 0, 0, logq, n, 0, 0, 0) == NTB_OK)
		logq_drop(n);
	in = 0;
}

/* ---- block devices on bridge slots ---- */

static int bdev_read(struct blkdev *d, uint64_t lba, uint32_t count, void *buf)
{
	struct brdev *b = (struct brdev *)d;
	if (lba + count > d->nsectors)
		return -1;
	return br_read(b->slot, lba * d->sector_size, buf, count * d->sector_size);
}

static int bdev_write(struct blkdev *d, uint64_t lba, uint32_t count, const void *buf)
{
	struct brdev *b = (struct brdev *)d;
	if (lba + count > d->nsectors || (d->flags & PS2NT_BLKF_RO))
		return -1;
	return br_write(b->slot, lba * d->sector_size, buf, count * d->sector_size);
}

struct blkdev *br_blkdev(uint32_t slot, uint32_t sector_size, int readonly, const char *name)
{
	struct brdev *b;
	uint64_t size;
	if (!present || slot >= sizeof(devs) / sizeof(devs[0]) || br_slot_size(slot, &size) || size < sector_size)
		return 0;
	b = &devs[slot];
	memset(b, 0, sizeof(*b));
	b->slot = slot;
	b->d.name = name;
	b->d.sector_size = sector_size;
	b->d.nsectors = size / sector_size;
	b->d.read = bdev_read;
	b->d.write = bdev_write;
	b->d.start = br_blk_start;
	b->d.poll = br_blk_poll;
	b->d.type = sector_size == 2048 ? PS2NT_BLK_CDROM : PS2NT_BLK_DISK;
	b->d.flags = readonly ? (PS2NT_BLKF_RO | PS2NT_BLKF_REMOVABLE) : 0;
	if (readonly && sector_size == 512)
		b->d.flags |= PS2NT_BLKF_FLOPPY;
	return &b->d;
}

/* ---- asynchronous block requests (ps2disk through ntdev.c) ----
   r->fw[0] = 1 while queued or running, r->fw[1] = blkdev, r->status when done */

static void finish_blk(void)
{
	struct ps2nt_blkreq *r = eng.blk;
	struct ntb_rep *rep = (struct ntb_rep *)xbuf;
	struct blkdev *d = PTR(r->fw[1]);
	uint32_t n = r->op == PS2NT_BLK_FLUSH ? 0 : r->count * d->sector_size;
	eng.blk = 0;
	if (rep->magic != NTB_MAGIC || rep->status != NTB_OK) {
		r->status = rep->status == NTB_ERANGE ? PS2NT_BLKS_RANGE : PS2NT_BLKS_IO;
	} else {
		if (r->op == PS2NT_BLK_READ)
			memcpy(PTR(r->buf), xbuf + NTB_HDR, n);
		r->status = PS2NT_BLKS_OK;
	}
	eng.blk_cycles += read_count() - r->fw[2];
	eng.blk_bytes += n;
	r->fw[0] = 0;
}

static int blk_go(struct blkdev *d, struct ps2nt_blkreq *r)
{
	struct brdev *b = (struct brdev *)d;
	uint64_t off = (r->lba_lo | (uint64_t)r->lba_hi << 32) * d->sector_size;
	uint32_t n = r->count * d->sector_size;
	int st;
	if (r->op == PS2NT_BLK_FLUSH) {
		st = start(K_BLK, NTB_SYNC, b->slot, 0, 0, 0, 0); /* NT SYNCHRONIZE CACHE */
		eng.blk_flushes++;
	} else {
		if (r->op == PS2NT_BLK_WRITE)
			memcpy(xbuf + NTB_HDR, PTR(r->buf), n);
		st = start(K_BLK, r->op == PS2NT_BLK_WRITE ? NTB_WRITE : NTB_READ, b->slot, off,
			   r->op == PS2NT_BLK_WRITE ? n : 0, r->op == PS2NT_BLK_WRITE ? 0 : n, 0);
	}
	if (st) {
		r->status = PS2NT_BLKS_IO;
		r->fw[0] = 0;
		return -1;
	}
	eng.blk = r;
	eng.blk_calls++;
	return 0;
}

static void start_queued(void)
{
	struct ps2nt_blkreq *r = eng.queued;
	eng.queued = 0;
	blk_go(eng.qdev, r);
}

/* the running call is an input poll (also a network call with the mouse state) */
static int inp_running(void)
{
	return eng.kind == K_KBD || (eng.kind == K_NET && eng.rq_mouse);
}

/* the running call is a keyboard poll, mouse read or network call (not a block call) */
static int short_running(void)
{
	return eng.kind == K_KBD || eng.kind == K_MOUSE || eng.kind == K_NET;
}

int br_blk_start(struct blkdev *d, struct ps2nt_blkreq *r)
{
	uint64_t t0;
	if (r->count * d->sector_size > NTB_MAXDATA) {
		r->status = PS2NT_BLKS_BADREQ;
		return 1;
	}
	r->fw[0] = 1;
	r->fw[1] = U32(d);
	r->fw[2] = read_count();
	service();
	if (inp_running() && !eng.queued) {
		/* an input poll is short: wait for it instead of waiting for the next poll of ps2disk */
		t0 = fw_now64();
		while (inp_running() && fw_now64() - t0 < eng.spin_ms * COUNT_MS)
			complete();
		if (eng.kind == K_NONE)
			eng.blk_waited++;
	}
	if (!eng_free() || eng.queued || snd_hold()) {
		eng.queued = r;
		eng.qdev = d;
		eng.blk_pending++;
		return 0;
	}
	if (blk_go(d, r))
		return 1;
	t0 = fw_now64();
	while (r->fw[0] && fw_now64() - t0 < eng.spin_ms * COUNT_MS)
		service();
	if (!r->fw[0]) {
		eng.blk_spin_done++;
		return 1;
	}
	eng.blk_pending++;
	return 0;
}

int br_blk_poll(struct blkdev *d, struct ps2nt_blkreq *r)
{
	(void)d;
	service();
	return r->fw[0] ? 0 : 1;
}

/* ---- keyboard ---- */

int br_kbd_byte(void)
{
	int b;
	if (!present)
		return -1;
	service();
	inp_take();
	if (kq_tail != kq_head) {
		b = kq[kq_tail];
		kq_tail = (kq_tail + 1) & 255;
		return b;
	}
	input_kick();
	return -1;
}

static int kbd_due(void)
{
	uint32_t ms = combined() ? INPUT_MS : 10u;
	if (pu.on)
		ms = (logq_n || eng.leds_pending || eng.tm_pending || eng.pad_flags) ? INPUT_MS : KEEP_MS;
	return fw_now64() - eng.kbd_t > (uint64_t)ms * COUNT_MS;
}

/* keyboard poll (engine idle): LEDs/typematic, else log text, else pad flags, else keys only;
   every ntbridge reply carries the keyboard bytes, so each of them is a keyboard poll */
static void kbd_start(void)
{
	uint32_t f = (eng.leds_pending ? (NTB_KBD_SETLED | eng.leds) : 0) | (eng.tm_pending ? NTB_KBD_TYPEMATIC : 0);
	uint64_t tm = eng.tm_delay | (uint64_t)eng.tm_period << 32;
	uint32_t mo = combined() ? sizeof(struct ntb_mouse) : 0;
	eng.kbd_t = fw_now64();
	eng.kbd_want = 0;
	eng.kbd_calls++;
	if (!f && !eng.pad_flags && log_start())
		return;
	if (!f && !eng.pad_flags && mo && ntb_version >= 5 && net_input_turn() == 0)
		return; /* network call with the mouse state */
	next_rq = mo ? NTB_RQ_MOUSE : 0;
	if (eng.pad_flags && !f) {
		f = eng.pad_flags;
		eng.pad_flags = 0;
		start(K_KBD, NTB_PAD, 0, 0, 0, mo, f);
		return;
	}
	eng.leds_pending = eng.tm_pending = 0;
	start(K_KBD, NTB_KBD, 0, tm, 0, mo, f);
}

/* why a due input poll waits (STAT| inp) */
static void inp_refused(void)
{
	if (eng.kind == K_BLK)
		inp.by_blk++;
	else if (eng.kind == K_NET)
		inp.by_net++;
	else if (eng.queued)
		inp.by_queue++;
}

/* an input poll when one is due: now if the engine is free and no block request waits, else
   as the next turn */
static void input_kick(void)
{
	if (!kbd_due())
		return;
	if (eng_free() && (!eng.queued || snd_hold())) {
		kbd_start();
	} else {
		inp_refused();
		eng.kbd_want = 1;
	}
}

/* ---- pointing devices (mouse.c) ---- */

int br_pad_open(uint32_t area_phys)
{
	struct ntb_rep rep;
	int s;
	if (!present)
		return -1;
	s = call(NTB_PAD, 0, area_phys, 0, 0, 0, NTB_PAD_OPEN, &rep);
	sio_printf("ARC: bridge: pad open, area %08x: status %d result %u\n", area_phys, s, rep.result);
	return s == NTB_OK ? 0 : -1;
}

void br_pad_request(uint32_t flags)
{
	eng.pad_flags |= flags;
}

int br_mouse_present(void)
{
	return mouse_srv != 0;
}

/* loader phase: binds the mouse server (synchronous, up to 300 ms) */
int br_mouse_bind(void)
{
	if (!present || wait_idle())
		return -1;
	if (sif_bind_to(PS2MOUSE_SID, 300, &mouse_srv, &mouse_buf)) {
		mouse_srv = 0;
		return -1;
	}
	return 0;
}

/* mouse read (engine idle); 0 = started */
static int mouse_start(void)
{
	uint32_t m = PHYS(mrx);
	mouse_t = fw_now64();
	eng.mouse_want = 0;
	sif_dcache_wbinv(mrx, sizeof(mrx));
	if (sif_call_start_to(mouse_srv, mouse_buf, PS2MOUSE_READ, m, 0, m, 16))
		return -1;
	eng.kind = K_MOUSE;
	eng.last_kind = K_MOUSE;
	eng.started[K_MOUSE]++;
	eng.len_out = 0;
	eng.t0 = fw_now64();
	mouse_calls++;
	return 0;
}

void br_mouse_service(void)
{
	if (!present)
		return;
	service();
	if (pu.on) {
		inp_take();
		input_kick();
		return;
	}
	if (combined()) {
		input_kick();
		return;
	}
	if (!mouse_srv || fw_now64() - mouse_t < 10 * COUNT_MS)
		return;
	if (!eng_free() || eng.queued) {
		eng.mouse_want = 1;
		return;
	}
	/* a mouse reply is not back before NT's keyboard read right after (console): a mouse read
	   after a mouse read would leave the keyboard poll no turn */
	if (eng.last_kind == K_MOUSE &&
	    (kbd_due() || logq_n || eng.leds_pending || eng.tm_pending || eng.pad_flags))
		return;
	mouse_start();
}

/* va..va+n reachable without a TLB exception (kseg0/kseg1, or valid and dirty in the TLB) */
static int va_ok(uint32_t va, uint32_t n)
{
	uint32_t a;
	if ((va & 0xc0000000u) == 0x80000000u)
		return 1;
	for (a = va & ~0xfffu; a < va + n; a += 0x1000)
		if (nt_mem_check(a, 4, 1))
			return 0;
	return 1;
}

static int blk_ok(const struct ps2nt_blkreq *r)
{
	const struct blkdev *d;
	if (!r || !va_ok(U32(r), sizeof(*r)))
		return 0;
	d = PTR(r->fw[1]);
	return va_ok(r->buf, r->count * d->sector_size);
}

/* watchdog tick (EXL = 1, from wd.c) while NT has made no firmware call for idle_ms: takes
   replies (every tick: D5 runs again, so padman's data comes in), and while NT is idle completes
   calls, sends the queued log text, and polls the keyboard every 500 ms (Ctrl + Scroll Lock works
   with NT stopped). */
void br_tick(uint32_t idle_ms)
{
	fw_now64(); /* keeps the 64-bit time base counting Count wraps */
	if (!present)
		return;
	sif_service(); /* every tick: received packets taken, D5 running again (padman) */
	inp_take();
	if (idle_ms < 200) {
		br_input_tick();
		return;
	}
	if (eng.kind == K_KBD || eng.kind == K_MOUSE || eng.kind == K_NET || eng.kind == K_SND ||
	    (eng.kind == K_BLK && blk_ok(eng.blk)))
		complete();
	if (!eng_free() || eng.queued)
		return;
	origin = 1;
	if (!log_start() && fw_now64() - eng.kbd_t > 500 * COUNT_MS) {
		eng.kbd_t = fw_now64();
		start(K_KBD, NTB_KBD, 0, 0, 0, 0, 0);
	}
	origin = 0;
}

/* vblank and timer 1 (EXL = 1; never during a VV call: those run with interrupts off), only with
   combined polls: collects a finished input poll or network call (and a block call whose buffer is
   mapped), then starts the queued block request or the next input poll (same turn rule as service) */
void br_input_tick(void)
{
	uint64_t now;
	if (!present || !(pu.on || combined()))
		return;
	inp_take();
	if (eng.kind == K_KBD || eng.kind == K_NET || eng.kind == K_SND || (eng.kind == K_BLK && blk_ok(eng.blk))) {
		if (complete())
			eng.tick_done++;
	}
	if (!eng_free())
		return;
	now = fw_now64();
	if (eng.queued) {
		if (eng.kbd_want && now - eng.kbd_t > INPUT_TURN_MS * COUNT_MS) {
			eng.turns_kbd++;
			eng.tick_polls++;
			kbd_start();
		} else if (eng.net_want && now - eng.net_t > TURN_MS * COUNT_MS) {
			/* the network call has its turn in NT's next bridge call (service) */
		} else if (snd_hold()) {
			/* the sound call has its turn in NT's next sound timer call; an input poll may run */
			if (kbd_due()) {
				eng.tick_polls++;
				kbd_start();
			}
		} else if (blk_ok(eng.queued)) {
			start_queued();
		}
		return;
	}
	if (kbd_due()) {
		eng.tick_polls++;
		kbd_start();
	}
}

/* for the state report */
void br_state(struct br_state *b)
{
	b->kind = (uint32_t)eng.kind;
	b->age_ms = eng.kind == K_NONE ? 0 : (fw_now64() - eng.t0) / COUNT_MS;
	b->op = eng.kind == K_NONE || eng.kind == K_MOUSE ? 0 : ((struct ntb_req *)xbuf)->op;
	b->queued = eng.queued != 0;
	b->kbd_calls = eng.kbd_calls;
	b->blk_calls = eng.blk_calls;
	b->abandoned = abandoned;
	b->stale_ms = eng.stale ? (fw_now64() - eng.stale_t) / COUNT_MS : 0;
	b->late = eng.late_n;
	b->logq = logq_n;
	b->loglost = logq_lost;
	b->token = sif.client_token;
	b->ntb_ms = (fw_now64() - eng.ntb_t) / COUNT_MS;
	b->turns = eng.turns_kbd | eng.turns_mouse << 16;
	memcpy(b->started, eng.started, sizeof(b->started));
	memcpy(b->done, eng.done, sizeof(b->done));
}

void br_kbd_leds(uint32_t leds)
{
	eng.leds = leds & 0x1f;
	eng.leds_pending = 1;
}

void br_kbd_typematic(uint32_t delay_ms, uint32_t period_ms)
{
	eng.tm_delay = delay_ms;
	eng.tm_period = period_ms;
	eng.tm_pending = 1;
}

void br_stats(void)
{
	struct ntb_stats st;
	if (!present)
		return;
	if (call(NTB_STATS, 0, 0, 0, 0, sizeof(st), 0, 0) == NTB_OK) {
		memcpy(&st, xbuf + NTB_HDR, sizeof(st));
		char m[320];
		snprintf_(m, sizeof(m), "ARC: bridge IOP: %u calls, %u reads (%u KB, %u ms in the device), %u writes "
			  "(%u KB, %u ms), %u raw, %u errors, %u key bytes (%u lost); log file %u KB in %u writes "
			  "(%u ms), %u bytes lost\n", st.calls, st.reads, st.read_bytes >> 10, st.read_us / 1000, st.writes,
			  st.write_bytes >> 10, st.write_us / 1000, st.raw_ops, st.errors, st.keys, st.keys_lost,
			  st.log_bytes >> 10, st.log_flushes, st.log_us / 1000, st.log_lost);
		sio_puts(m);
		br_log_async(m);
	}
	{
		char m[320];
		snprintf_(m, sizeof(m), "ARC: bridge: %u block calls (%u done while spinning, %u pending, %u flushes), "
			  "%u keyboard polls, %u mouse polls (%u/%u before a queued block), %u KB, avg %u cycles; sif "
			  "sent %u received %u other %u timeouts %u; log queue lost %u\n", eng.blk_calls, eng.blk_spin_done,
			  eng.blk_pending, eng.blk_flushes, eng.kbd_calls, mouse_calls, eng.turns_kbd, eng.turns_mouse,
			  (uint32_t)(eng.blk_bytes >> 10),
			  eng.blk_calls ? (uint32_t)(eng.blk_cycles / eng.blk_calls) : 0, sif.sent, sif.received,
			  sif.rx_other, sif.timeouts, logq_lost);
		sio_puts(m);
		br_log_async(m);
	}
	{
		char m[320];
		snprintf_(m, sizeof(m), "ARC: bridge: input: ntbridge protocol %u, %s; %u replies with mouse state "
			  "(%u with motion); interrupt path: %u polls started, %u calls collected; %u block requests "
			  "waited for an input poll; push: %u pushes (IOP %u, busy %u, fail %u), %u key bytes\n",
			  ntb_version, pu.on ? "pushed by the IOP" : combined() ? "mouse in every keyboard poll" :
			  "separate mouse reads", eng.mouse_replies, eng.mouse_moves, eng.tick_polls, eng.tick_done,
			  eng.blk_waited, pu.last.seq, pu.last.pushes, pu.last.dma_busy, pu.last.dma_fail, pu.keys);
		sio_puts(m);
		br_log_async(m);
	}
}

/* ---- network calls (net.c): one at a time like the others; a refused call gets a turn before a
   queued block request after TURN_MS (service) ---- */

/* starts a network call with data in the request; 0 = started, 1 = engine busy (turn wanted),
   -1 = no bridge. force: also when a block request is queued (the turn). */
int br_net_start(uint32_t op, const void *data, uint32_t len_in, uint32_t len_out, uint64_t off, uint32_t flags,
		 int force)
{
	uint32_t mo;
	if (!present)
		return -1;
	if (!force)
		service();
	if (!eng_free() || (eng.queued && !force)) {
		eng.net_want = 1;
		return 1;
	}
	if (len_in)
		memcpy(xbuf + NTB_HDR, data, len_in);
	/* version 5: a receive call is also an input poll (the mouse state after the receive area) */
	mo = op == NTB_NETIO && combined() && ntb_version >= 5 && off == len_out && !(len_out & 15u) &&
	     len_out + sizeof(struct ntb_mouse) <= NTB_MAXDATA ? sizeof(struct ntb_mouse) : 0;
	next_rq = mo ? NTB_RQ_MOUSE : 0;
	if (start(K_NET, op, 0, off, len_in, len_out + mo, flags))
		return -1;
	eng.mouse_off = len_out;
	eng.net_want = 0;
	eng.net_t = eng.t0;
	if (mo) {
		eng.kbd_t = eng.t0;
		eng.kbd_want = 0;
	}
	return 0;
}

int br_net_busy(void)
{
	return eng.kind == K_NET;
}

uint32_t br_net_turns(void)
{
	return eng.turns_net;
}

/* ---- sound calls (snd.c): as the network calls. force 1 = urgent (IOP ring below half): before a
   queued block request, waits for a running input poll, holds the next block request when the
   engine is busy; force 2 = the turn given by service() ---- */

int br_snd_start(uint32_t op, const void *data, uint32_t len_in, uint32_t len_out, uint64_t off, uint32_t flags,
		 int force)
{
	if (!present)
		return -1;
	if (force != 2) {
		snd_calling = 1;
		service();
		snd_calling = 0;
	}
	if (force == 1 && short_running()) {
		/* urgent: wait for a short call (NT's network and sound timers tick together: without
		   this the receive call of the same tick refuses the sound call every time) */
		uint64_t t0 = fw_now64();
		while (short_running() && fw_now64() - t0 < eng.spin_ms * COUNT_MS)
			complete();
	}
	if (!eng_free() || (eng.queued && !force)) {
		eng.snd_want = 1;
		if (force == 1) { /* urgent: the next queued block request waits for the next try */
			if (!snd_hold())
				eng.snd_holds++;
			eng.snd_hold_t = fw_now64();
		}
		return 1;
	}
	if (len_in)
		memcpy(xbuf + NTB_HDR, data, len_in);
	if (start(K_SND, op, 0, off, len_in, len_out, flags))
		return -1;
	eng.snd_want = 0;
	eng.snd_hold_t = 0;
	eng.snd_t = fw_now64();
	return 0;
}

int br_snd_busy(void)
{
	return eng.kind == K_SND;
}

uint32_t br_snd_holds(void)
{
	return eng.snd_holds;
}

/* runs the engine (completes the running call, starts a queued block request) */
void br_service(void)
{
	if (present)
		service();
}

/* synchronous call (loader phase, diagnostics); reply data copied to out */
int br_call_sync(uint32_t op, uint64_t off, const void *in, uint32_t len_in, void *out, uint32_t len_out, uint32_t flags,
		 struct ntb_rep *rep)
{
	int s;
	if (!present)
		return -1;
	s = call(op, 0, off, in, len_in, len_out, flags, rep);
	if (s >= 0 && out && len_out)
		memcpy(out, xbuf + NTB_HDR, len_out);
	return s;
}
