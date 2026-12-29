/* ntbridge: sound ops (NTB_SNDINFO, NTB_SNDIO; protocol ntbsnd.h, design
 * ../../drivers/ps2snd/README.md). PCM from the EE goes into a ring; a feeder thread gives
 * audsrv.irx (found at run time through its IOP export table) one chunk at a time, 16-bit,
 * silence when the ring is empty. Only the feeder calls audsrv after the init; the RPC thread
 * sets requests and wakes it. */
#include "irx_imports.h"
#include "ntbridge.h"
#include "ntbsnd.h"
#include "net.h"
#include "snd.h"

#define RING 65536u         /* our ring, bytes of the stream format; the firmware fills it to 48 KB */
#define OUTMAX 4096u        /* largest chunk: 2 audsrv blocks of 48 kHz stereo */
#define FIFO 32
#define FEED_PRIO 39        /* audsrv's play thread is 39, the RPC thread of ntbridge 40 */

/* audsrv export table indexes (audsrv.h I_audsrv_*) */
#define A_INIT 4
#define A_SET_FORMAT 7
#define A_WAIT 8
#define A_PLAY 9
#define A_STOP 10
#define A_VOLUME 11
#define A_QUEUED 29

static void **ax;
static unsigned int flags;
static struct ntb_sndinfo info;
static unsigned char *ring, *out;
static int lk = -1, wake = -1, cap = -1; /* cap: capture file (test aid, host: only) */
static unsigned int cap_bytes;
static unsigned int last_in_us, last_in_n; /* time and size of the last append (underrun lines) */

/* ring and stream (lock) */
static unsigned int head, tail, used, ring_fmt, in_total, fed_data, played;
static unsigned int want_fmt, pause_want, reset_req, vol_req, vol = 0x3fff, more;
static volatile unsigned int st = NTB_SNDST_IDLE;
static struct ntb_sndstat cnt;
static struct {
	unsigned int a_end, data_end;
} fifo[FIFO];
static unsigned int fifo_h, fifo_n;

/* feeder (audsrv side) */
static unsigned int a_fmt, a_pushed, a_ring, chunk_out, mul, muted, mute_until, silence_run, dry_now;

static unsigned int now_us(void)
{
	iop_sys_clock_t c;
	u32 sec, us;
	GetSystemTime(&c);
	SysClock2USec(&c, &sec, &us);
	return sec * 1000000u + us;
}

static void lock(void)
{
	WaitSema(lk);
}

static void unlock(void)
{
	SignalSema(lk);
}

static int A0(int i)
{
	return ((int (*)(void))ax[i])();
}

static int A1(int i, int a)
{
	return ((int (*)(int))ax[i])(a);
}

static int A2(int i, const void *p, int n)
{
	return ((int (*)(const void *, int))ax[i])(p, n);
}

static int A3(int i, int a, int b, int c)
{
	return ((int (*)(int, int, int))ax[i])(a, b, c);
}

static void **lib(const char *name, unsigned short ver)
{
	static iop_library_t l;
	memset(&l, 0, sizeof(l));
	l.version = ver;
	strncpy(l.name, name, sizeof(l.name));
	return QueryLibraryEntryTable(&l);
}

static unsigned short r16(unsigned int a)
{
	return *(volatile unsigned short *)a;
}

static unsigned int r32(unsigned int a)
{
	return *(volatile unsigned int *)a;
}

/* SPU2 registers of the snapshot: core 0/1 ATTR, STATX, ADMAS, MMIX; core 1 MVOLL, MVOLR, BVOLL; SPDIF_OUT */
static const unsigned short spu_regs[NTB_SNDSPU] = {0x19a, 0x59a, 0x344, 0x744, 0x1b0, 0x5b0, 0x198, 0x598,
						    0x788, 0x78a, 0x794, 0x7c0};

static void spu_snap(unsigned short *v)
{
	int i;
	for (i = 0; i < NTB_SNDSPU; i++)
		v[i] = r16(0xbf900000u + spu_regs[i]);
}

static void spu_say(const char *when, const unsigned short *v)
{
	say("ntbridge: sound: SPU2 %s: attr %x %x statx %x %x admas %x %x mmix %x %x core1 mvol %x %x bvol %x spdif %x",
	    when, v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9], v[10], v[11]);
}

static void mem_info(void)
{
	info.iop_free = QueryTotalFreeMemSize();
	info.iop_maxfree = QueryMaxFreeMemSize();
	info.ssbus[0] = r32(0xbf801404u);
	info.ssbus[1] = r32(0xbf80140cu);
	info.ssbus[2] = r32(0xbf801014u);
	info.ssbus[3] = r32(0xbf801414u);
}

/* ---- feeder ---- */

static unsigned int out_rate(unsigned int f)
{
	return NTB_SND_RATE(f) == 11025 ? 22050 : NTB_SND_RATE(f);
}

/* audsrv bytes consumed since the last set_format */
static unsigned int consumed(void)
{
	int q = A0(A_QUEUED);
	return q > 0 && (unsigned int)q < a_pushed ? a_pushed - (unsigned int)q : q > 0 ? 0 : a_pushed;
}

/* played-byte counter from the chunks audsrv has taken (lock held) */
static void played_update(void)
{
	unsigned int c;
	if (st != NTB_SNDST_RUN && st != NTB_SNDST_PAUSE) {
		fifo_n = 0;
		played = fed_data;
		return;
	}
	c = consumed();
	while (fifo_n && (int)(c - fifo[fifo_h].a_end) >= 0) {
		played = fifo[fifo_h].data_end;
		fifo_h = (fifo_h + 1) % FIFO;
		fifo_n--;
	}
	if (!fifo_n)
		played = fed_data;
}

static int start_stream(void)
{
	unsigned int r = out_rate(ring_fmt), ch = NTB_SND_CH(ring_fmt), feed;
	int rc = A3(A_SET_FORMAT, (int)r, 16, (int)ch);
	if (rc) {
		cnt.errors++;
		say("ntbridge: sound: audsrv_set_format(%u, 16, %u) = %d", r, ch, rc);
		return -1;
	}
	if (ring_fmt != a_fmt) {
		cnt.switches++;
		say("ntbridge: sound: stream %u Hz %u-bit %s (audsrv %u Hz 16-bit)", NTB_SND_RATE(ring_fmt),
		    NTB_SND_BITS(ring_fmt), ch == 2 ? "stereo" : "mono", r);
	}
	a_fmt = ring_fmt;
	mul = NTB_SND_RATE(a_fmt) == 11025 ? 2 : 1;
	feed = ((512 * r) / 48000) << (ch == 2 ? 2 : 1);
	chunk_out = 2 * feed;
	a_ring = 10 * feed;
	a_pushed = (unsigned int)A0(A_QUEUED);
	fifo_n = 0;
	silence_run = 0;
	return 0;
}

/* converts frames of the ring (stream format) to 16-bit audsrv data at o; lock held */
static void take(unsigned char *o, unsigned int frames)
{
	unsigned int fs = NTB_SND_FRAME(a_fmt), ch = NTB_SND_CH(a_fmt), n = frames * fs, i, k;
	while (n) {
		unsigned int seg = RING - tail < n ? RING - tail : n, fr = seg / fs;
		const unsigned char *p = ring + tail;
		if (NTB_SND_BITS(a_fmt) == 16 && mul == 1) {
			memcpy(o, p, seg);
			o += seg;
		} else if (NTB_SND_BITS(a_fmt) == 16) {
			for (i = 0; i < fr; i++, p += fs) {
				for (k = 0; k < mul; k++, o += fs)
					memcpy(o, p, fs);
			}
		} else {
			for (i = 0; i < fr; i++, p += ch) {
				for (k = 0; k < mul; k++) {
					short *s = (short *)o;
					s[0] = (short)((p[0] - 128) << 8);
					if (ch == 2)
						s[1] = (short)((p[1] - 128) << 8);
					o += 2 * ch;
				}
			}
		}
		tail = (tail + seg) % RING;
		used -= seg;
		n -= seg;
	}
}

/* RUN: audsrv plays again (a 0-byte play_audio sets its playing flag, else its ring stays
   frozen and audsrv_wait_audio can wait for ever) */
static void run(void)
{
	st = NTB_SNDST_RUN;
	A2(A_PLAY, out, 0);
}

static void go_idle(void)
{
	A0(A_STOP);
	if (muted) {
		muted = 0;
		A1(A_VOLUME, (int)vol);
	}
	lock();
	st = NTB_SNDST_IDLE;
	fed_data += used; /* a partial frame is dropped */
	in_total = in_total;
	head = tail = used = 0;
	played_update();
	unlock();
}

static void feeder(void *arg)
{
	(void)arg;
	for (;;) {
		unsigned int frames, need, have, got, fs, data;
		int r;
		lock();
		if (reset_req) {
			reset_req = 0;
			if (st != NTB_SNDST_IDLE && !muted) {
				muted = 1;
				mute_until = a_pushed;
				A1(A_VOLUME, 0);
			}
			if (st == NTB_SNDST_PAUSE)
				run();
		}
		if (vol_req) {
			vol_req = 0;
			if (!muted)
				A1(A_VOLUME, (int)vol);
		}
		if (pause_want && st == NTB_SNDST_RUN && !muted) {
			A0(A_STOP);
			st = NTB_SNDST_PAUSE;
		} else if (!pause_want && st == NTB_SNDST_PAUSE) {
			run();
		}
		if (st == NTB_SNDST_IDLE && used >= NTB_SND_FRAME(ring_fmt) && ring_fmt && !pause_want) {
			if (start_stream() == 0)
				run();
		}
		if (st != NTB_SNDST_RUN) {
			unlock();
			WaitSema(wake);
			continue;
		}
		unlock();
		A1(A_WAIT, (int)chunk_out);
		fs = NTB_SND_FRAME(a_fmt);
		frames = chunk_out / 2 / NTB_SND_CH(a_fmt) / mul;
		lock();
		have = used / fs;
		got = have < frames ? have : frames;
		if (got)
			take(out, got);
		data = got * fs;
		need = got * 2 * NTB_SND_CH(a_fmt) * mul;
		if (need < chunk_out)
			memset(out + need, 0, chunk_out - need);
		fed_data += data;
		cnt.fed++;
		if (got < frames) {
			if (got || !silence_run)
				cnt.dry++;
			else
				cnt.silence++;
			if (more && !dry_now) {
				cnt.underruns++;
				if (cnt.underruns <= 20 || cnt.underruns % 50 == 0)
					say("ntbridge: sound: underrun %u: ring empty while NT had more data (stream byte %u, chunk "
					    "%u; last data %u bytes, %u ms ago)", cnt.underruns, fed_data, cnt.fed, last_in_n,
					    (now_us() - last_in_us) / 1000);
			}
			dry_now = 1;
		} else {
			dry_now = 0;
		}
		unlock();
		if (cap >= 0 && need && write(cap, out, (int)need) == (int)need)
			cap_bytes += need;
		r = A2(A_PLAY, out, (int)chunk_out);
		if (r != (int)chunk_out)
			cnt.errors++;
		a_pushed += chunk_out;
		lock();
		if (data) {
			if (fifo_n == FIFO) {
				fifo_h = (fifo_h + 1) % FIFO;
				fifo_n--;
			}
			fifo[(fifo_h + fifo_n) % FIFO].a_end = a_pushed;
			fifo[(fifo_h + fifo_n) % FIFO].data_end = fed_data;
			fifo_n++;
			silence_run = 0;
		} else {
			silence_run += chunk_out;
		}
		unlock();
		if (muted && (int)(consumed() - mute_until) >= 0) {
			muted = 0;
			A1(A_VOLUME, (int)vol);
		}
		/* empty ring: after one audsrv ring of silence (its old data is silence then) stop when another
		   format waits, else after 1 s more */
		if (!got && silence_run >= a_ring + chunk_out &&
		    (want_fmt || silence_run >= a_ring + out_rate(a_fmt) * 2 * NTB_SND_CH(a_fmt)))
			go_idle();
	}
}

/* ---- RPC side ---- */

static int thread_start(void)
{
	iop_thread_t t;
	int id;
	t.attr = TH_C;
	t.option = 0;
	t.thread = feeder;
	t.stacksize = 0x800;
	t.priority = FEED_PRIO;
	id = CreateThread(&t);
	if (id > 0)
		StartThread(id, NULL);
	return id;
}

static void init(void)
{
	iop_sema_t sm;
	void **libsd;
	flags |= NTB_SNDF_INIT;
	libsd = lib("libsd", 0x0104);
	if (!libsd)
		libsd = lib("libsd", 0x0101);
	ax = lib("audsrv", 0x0104);
	if (libsd)
		flags |= NTB_SNDF_LIBSD;
	if (ax)
		flags |= NTB_SNDF_AUDSRV;
	mem_info();
	say("ntbridge: sound: libsd %s, audsrv %s; SPU2 bus setup %x %x %x %x; IOP free %u KB (largest %u KB)",
	    libsd ? "found" : "NOT FOUND", ax ? "found" : "NOT FOUND", info.ssbus[0], info.ssbus[1], info.ssbus[2],
	    info.ssbus[3], info.iop_free >> 10, info.iop_maxfree >> 10);
	if (!libsd || !ax)
		return;
	spu_snap(info.spu_before);
	spu_say("before audsrv_init", info.spu_before);
	info.init_rc = A0(A_INIT);
	say("ntbridge: sound: audsrv_init() = %d", info.init_rc);
	if (info.init_rc)
		return;
	info.fmt_rc = A3(A_SET_FORMAT, 22050, 16, 2);
	info.vol_rc = A1(A_VOLUME, 0x3fff);
	A0(A_STOP);
	spu_snap(info.spu_after);
	spu_say("after audsrv_init", info.spu_after);
	info.dma[0] = r32(0xbf8010c8u);
	info.dma[1] = r32(0xbf801508u);
	info.dma[2] = r32(0xbf8010f0u);
	info.dma[3] = r32(0xbf801570u);
	say("ntbridge: sound: audsrv_set_format(22050, 16, 2) = %d, audsrv_set_volume = %d; IOP DMA ch4 %x ch7 %x "
	    "dpcr %x dpcr2 %x", info.fmt_rc, info.vol_rc, info.dma[0], info.dma[1], info.dma[2], info.dma[3]);
	ring = AllocSysMemory(ALLOC_FIRST, RING + OUTMAX, NULL);
	if (!ring) {
		say("ntbridge: sound: no IOP memory for the %u KB ring", (RING + OUTMAX) >> 10);
		return;
	}
	out = ring + RING;
	memset(ring, 0, RING + OUTMAX);
	sm.attr = 0;
	sm.option = 0;
	sm.initial = 1;
	sm.max = 1;
	lk = CreateSema(&sm);
	sm.initial = 0;
	wake = CreateSema(&sm);
	info.thread_id = lk >= 0 && wake >= 0 ? thread_start() : -1;
	mem_info();
	info.ring_size = RING;
	if (info.thread_id > 0)
		flags |= NTB_SNDF_READY;
	say("ntbridge: sound: %s; ring %u KB, feeder thread %d; IOP free %u KB (largest %u KB)",
	    (flags & NTB_SNDF_READY) ? "READY" : "NOT READY", RING >> 10, info.thread_id, info.iop_free >> 10,
	    info.iop_maxfree >> 10);
}

static void stat_fill(struct ntb_sndstat *s)
{
	*s = cnt;
	s->magic = NTB_SNDSTAT_MAGIC;
	s->state = st;
	s->fmt = ring_fmt;
	s->ring_used = used;
	s->ring_free = RING - used;
	s->in_total = in_total;
	played_update();
	s->played = played;
	s->muted = muted;
}

static void wakeup(void)
{
	if (wake >= 0)
		SignalSema(wake);
}

int snd_op(struct ntb_req *q, struct ntb_rep *r, unsigned char *data)
{
	if (q->op == NTB_SNDINFO) {
		if ((q->off_lo & NTB_SNDI_CAPTURE) && q->len && q->len < 128 && cap < 0) {
			data[q->len - 1] = 0;
			if (!strncmp((char *)data, "host", 4))
				cap = open((char *)data, O_WRONLY | O_CREAT | O_TRUNC);
			say("ntbridge: sound: capture of the audsrv input to %s: %s (test aid)", (char *)data,
			    cap >= 0 ? "open" : "FAILED (host: paths only)");
		}
		r->result = cap_bytes;
		if ((q->off_lo & NTB_SNDI_INIT) && !(flags & NTB_SNDF_INIT))
			init();
		if (!(flags & NTB_SNDF_INIT)) {
			flags &= ~(NTB_SNDF_LIBSD | NTB_SNDF_AUDSRV);
			if (lib("libsd", 0x0104) || lib("libsd", 0x0101))
				flags |= NTB_SNDF_LIBSD;
			if (lib("audsrv", 0x0104))
				flags |= NTB_SNDF_AUDSRV;
		}
		mem_info();
		info.magic = NTB_SNDINFO_MAGIC;
		info.flags = flags;
		memcpy(data, &info, sizeof(info));
		return NTB_OK;
	}
	if (q->op != NTB_SNDIO)
		return NTB_EBADOP;
	if (!(flags & NTB_SNDF_READY))
		return NTB_EOPEN;
	if (q->len > NTB_MAXDATA)
		return NTB_ERANGE;
	lock();
	if (q->flags & NTB_SND_RESET) {
		fed_data += used;
		head = tail = used = 0;
		fifo_n = 0;
		played = fed_data;
		want_fmt = 0;
		pause_want = 0;
		more = 0;
		dry_now = 1;
		reset_req = 1;
		cnt.resets++;
	}
	if (q->flags & NTB_SND_VOLUME) {
		vol = q->off_hi > 0x3fff ? 0x3fff : q->off_hi;
		vol_req = 1;
	}
	if (q->flags & NTB_SND_PAUSE)
		pause_want = 1;
	if (q->flags & NTB_SND_RESUME)
		pause_want = 0;
	r->result = 0;
	if (q->len) {
		unsigned int f = q->off_lo, n = q->len;
		if (f != ring_fmt && !used && st == NTB_SNDST_IDLE && NTB_SND_RATE(f)) {
			ring_fmt = f;
			head = tail = 0;
		}
		if (f != ring_fmt) {
			want_fmt = f;
			cnt.refused++;
		} else {
			unsigned int seg;
			want_fmt = 0;
			if (n > RING - used)
				n = RING - used;
			r->result = n;
			while (n) {
				seg = RING - head < n ? RING - head : n;
				memcpy(ring + head, data, seg);
				data += seg;
				head = (head + seg) % RING;
				used += seg;
				in_total += seg;
				n -= seg;
			}
			data -= r->result;
			last_in_us = now_us();
			last_in_n = r->result;
		}
	}
	if (q->len || (q->flags & NTB_SND_MORE))
		more = (q->flags & NTB_SND_MORE) != 0;
	stat_fill((struct ntb_sndstat *)data);
	unlock();
	wakeup();
	return NTB_OK;
}
