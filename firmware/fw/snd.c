/* Sound for the NT wave driver (common/ps2nt.h VV_SND*, drivers/ps2snd; design
 * ../../drivers/ps2snd/README.md): PCM through the bridge ops NTB_SNDINFO / NTB_SNDIO to
 * ntbridge's ring on the IOP, which feeds audsrv. No PCM queue here: VV_SNDWRITE copies the
 * bytes straight into the bridge buffer of a new call, when the IOP ring has room for them.
 * The free room is the one of the last reply, minus the bytes sent since, plus what the IOP
 * played since (time x byte rate x 0.95, only while it plays). The IOP ring is 64 KB; we fill
 * it to at most RING_FILL bytes or lead_ms of sound (PS2SNDMS, default 750: the most that
 * NT's data can be ahead of the speaker), so an estimate that is a little high loses nothing. */
#include "fw.h"
#include "sif.h"
#include "../common/ps2nt.h"
#include "../../iop/ntbridge/ntbridge.h"
#include "../../iop/ntbridge/ntbsnd.h"

#define COUNT_MS 294912u
#define RING_FILL 49152u
#define CALL_MAX 16384u
#define BATCH 8192u
#define POLL_MS 50u
#define DIAG_SCRATCH 0x00c00000u /* 12 MB: free RAM while the diagnostics run */

static int present;
static uint32_t inflight, inflight_bytes, want_flags, vol = 0x3fff;
static uint32_t cur_fmt, bps;              /* format of the data sent last; bytes per second */
static struct ntb_sndstat rs;              /* last reply */
static uint64_t rs_t, call_t0;
static uint32_t sent, calls, errors, lost, polls, refused, call_us_max;
static uint32_t w_busy, w_room; /* VV_SNDWRITE returned 0: bridge busy, IOP ring full (estimate) */
static struct ntb_sndinfo info;
static uint32_t lead_ms = 750, fill = RING_FILL; /* fill: RING_FILL or lead_ms of the format */

static uint32_t ms_since(uint64_t t)
{
	return (uint32_t)((fw_now64() - t) / COUNT_MS);
}

static uint32_t rate_bps(uint32_t f)
{
	return NTB_SND_RATE(f) * NTB_SND_FRAME(f);
}

static int fmt_ok(uint32_t f)
{
	uint32_t r = NTB_SND_RATE(f);
	return (f & ~0x3fffffu) == 0 && (r == 11025 || r == 22050 || r == 44100 || r == 32000 || r == 48000);
}

static void lost_check(void)
{
	if (inflight && !br_snd_busy()) { /* the bridge gave the call up: no snd_done */
		inflight = 0;
		lost += inflight_bytes;
		inflight_bytes = 0;
		errors++;
	}
}

/* bytes the IOP ring surely can take now (below RING_FILL) */
static uint32_t est_free(void)
{
	uint32_t used = rs.ring_used + inflight_bytes, done = 0;
	if (rs.state == NTB_SNDST_RUN && bps) {
		uint64_t d = (fw_now64() - rs_t) / COUNT_MS;
		done = (uint32_t)(d * bps / 1000 * 95 / 100);
		if (done > rs.ring_used)
			done = rs.ring_used;
	}
	used -= done;
	return used >= fill ? 0 : fill - used;
}

/* starts a call: data (may be 0 bytes) and the pending control flags; 0 = started */
static int go(const void *data, uint32_t len, uint32_t fmt, uint32_t more, int force)
{
	uint32_t fl = want_flags | (more ? NTB_SND_MORE : 0);
	int r = br_snd_start(NTB_SNDIO, data, len, sizeof(struct ntb_sndstat), fmt | (uint64_t)vol << 32, fl, force);
	if (r)
		return r;
	want_flags = 0;
	inflight = 1;
	inflight_bytes = len;
	call_t0 = fw_now64();
	calls++;
	if (!len)
		polls++;
	return 0;
}

int snd_turn(void)
{
	lost_check();
	if (!present || inflight || !want_flags)
		return 1;
	return go(0, 0, cur_fmt, 0, 2);
}

void snd_done(const struct ntb_rep *r, const uint8_t *data)
{
	uint32_t us = (uint32_t)((fw_now64() - call_t0) / 295), n = inflight_bytes;
	inflight = 0;
	inflight_bytes = 0;
	if (us > call_us_max)
		call_us_max = us;
	if (r->magic != NTB_MAGIC || r->status != NTB_OK) {
		errors++;
		lost += n;
		if (r->status == NTB_EOPEN || r->status == NTB_EBADOP)
			present = 0;
		return;
	}
	if (r->result < n)
		lost += n - r->result;
	memcpy(&rs, data, sizeof(rs));
	rs_t = fw_now64();
}

static void poll(int force_status)
{
	br_service();
	lost_check();
	if (!inflight && (want_flags || (force_status && ms_since(rs_t) >= POLL_MS)))
		go(0, 0, cur_fmt, 0, 0);
}

/* ---- vendor vector services ---- */

int snd_vv_info(struct ps2nt_sndinfo *si)
{
	if (!present || !si)
		return -1;
	memset(si, 0, sizeof(*si));
	si->ring = RING_FILL;
	si->rates = 0x1f;
	strlcpy_(si->name, "PS2 SPU2 (audsrv)", sizeof(si->name));
	return 0;
}

int snd_vv_write(const void *pcm, uint32_t len, uint32_t fmt, uint32_t flags)
{
	uint32_t n, f;
	if (!present || !fmt_ok(fmt))
		return -1;
	br_service();
	lost_check();
	if (!len)
		return 0;
	if (inflight) {
		w_busy++;
		return 0;
	}
	if (fmt != rs.fmt && rs.fmt && (rs.state != NTB_SNDST_IDLE || rs.ring_used)) {
		/* another format still plays: the IOP takes the new one when it is idle */
		refused++;
		if (ms_since(rs_t) >= 20)
			go(0, 0, cur_fmt, 0, 0);
		return 0;
	}
	f = est_free();
	n = len < CALL_MAX ? len : CALL_MAX;
	if (f < (n < BATCH ? n : BATCH)) {
		w_room++;
		if (ms_since(rs_t) >= POLL_MS)
			go(0, 0, cur_fmt, 0, 0);
		return 0;
	}
	if (n > f)
		n = f;
	n -= n % NTB_SND_FRAME(fmt);
	if (!n)
		return 0;
	/* below half of the fill target: before a queued block request (a disk busy for long must not
	   starve the sound) */
	if (go(pcm, n, fmt, (flags & PS2NT_SNDW_MORE) || n < len, fill - f < fill / 2)) {
		w_busy++;
		return 0;
	}
	if (fmt != cur_fmt) {
		cur_fmt = fmt;
		bps = rate_bps(fmt);
		rs.fmt = fmt;
		fill = (uint32_t)((uint64_t)bps * lead_ms / 1000);
		if (fill > RING_FILL)
			fill = RING_FILL;
		if (fill < BATCH)
			fill = BATCH;
	}
	if (rs.state == NTB_SNDST_IDLE) {
		/* the estimate counts from this call */
		rs.state = NTB_SNDST_RUN;
		rs_t = fw_now64();
	}
	sent += n;
	return (int)n;
}

int snd_vv_ctl(uint32_t op, uint32_t arg)
{
	if (!present)
		return -1;
	switch (op) {
	case PS2NT_SND_PAUSE:
		want_flags = (want_flags & ~NTB_SND_RESUME) | NTB_SND_PAUSE;
		break;
	case PS2NT_SND_RESUME:
		want_flags = (want_flags & ~NTB_SND_PAUSE) | NTB_SND_RESUME;
		break;
	case PS2NT_SND_RESET:
		want_flags = (want_flags & ~NTB_SND_PAUSE) | NTB_SND_RESET;
		break;
	case PS2NT_SND_VOLUME: {
		uint32_t l = arg & 0xffff, r = arg >> 16;
		vol = ((l + r) / 2) >> 2;
		want_flags |= NTB_SND_VOLUME;
		break;
	}
	case PS2NT_SND_POLL:
		poll(1);
		return 0;
	case PS2NT_SND_STATUS: {
		struct ps2nt_sndstatus *s = PTR(arg);
		poll(0);
		memset(s, 0, sizeof(*s));
		s->state = rs.state;
		s->sent = sent;
		s->played = rs.played;
		s->underruns = rs.underruns;
		s->calls = calls;
		s->errors = errors;
		s->lost = lost;
		s->iop_fed = rs.fed;
		s->iop_dry = rs.dry;
		return 0;
	}
	default:
		return -1;
	}
	poll(0);
	return 0;
}

/* "STAT| snd" line (stats.c) */
void snd_stat_line(void)
{
	char b[320];
	if (!present)
		return;
	snprintf_(b, sizeof(b), "STAT| snd sent %u calls %u polls %u err %u lost %u refused %u max %u us wait busy %u room %u holds %u "
		  "| iop state %u fmt %x used %u fed %u dry %u silence %u underruns %u switches %u resets %u audsrv err %u\n",
		  sent, calls, polls, errors, lost, refused, call_us_max, w_busy, w_room, br_snd_holds(), rs.state, rs.fmt, rs.ring_used,
		  rs.fed, rs.dry, rs.silence, rs.underruns, rs.switches, rs.resets, rs.errors);
	sio_puts(b);
	br_log_async(b);
}

/* ---- init and diagnostics ---- */

void snd_init(void)
{
	struct ntb_rep rep;
	int s;
	char m[200];
	present = 0;
	inflight = inflight_bytes = want_flags = 0;
	lead_ms = fw_opt_u("PS2SNDMS", 750);
	if (lead_ms < 100)
		lead_ms = 100;
	memset(&rs, 0, sizeof(rs));
	memset(&info, 0, sizeof(info));
	if (!br_present())
		return;
	s = br_call_sync(NTB_SNDINFO, 0, 0, 0, &info, sizeof(info), 0, &rep);
	if (s != NTB_OK || info.magic != NTB_SNDINFO_MAGIC) {
		snprintf_(m, sizeof(m), "ARC: sound: none for NT (ntbridge without sound ops: status %d)\n", s);
	} else if (!(info.flags & NTB_SNDF_READY)) {
		snprintf_(m, sizeof(m), "ARC: sound: none for NT (%s; see the launcher's \"sound for NT\" lines)\n",
			  !(info.flags & NTB_SNDF_AUDSRV) ? "audsrv not loaded: SOUND=0 or a load error"
			  : !(info.flags & NTB_SNDF_INIT) ? "audsrv not started" : "audsrv start failed");
	} else {
		present = 1;
		rs_t = fw_now64();
		snprintf_(m, sizeof(m), "ARC: sound: ready (audsrv_init %d, IOP ring %u KB, filled to %u ms / 48 KB, IOP "
			  "free %u KB)\n", info.init_rc, info.ring_size >> 10, lead_ms, info.iop_free >> 10);
	}
	sio_puts(m);
	br_log_async(m);
}

void snd_diag_line(void)
{
	if (!present) {
		fw_diag("sound: none for NT (SOUND=0, or libsd/audsrv did not start: see the launcher lines)\r\n");
		return;
	}
	fw_diag("sound: audsrv ready, init %d, IOP ring %u KB; SPU2 core1 attr %04x before, %04x after the init\r\n",
		info.init_rc, info.ring_size >> 10, info.spu_before[1], info.spu_after[1]);
}

/* quarter sine, 65 points (0..90 degrees), amplitude 32767 */
static const uint16_t qsin[65] = {
	0, 804, 1608, 2410, 3212, 4011, 4808, 5602, 6393, 7179, 7962, 8739, 9512, 10278, 11039, 11793, 12539, 13279,
	14010, 14732, 15446, 16151, 16846, 17530, 18204, 18868, 19519, 20159, 20787, 21403, 22005, 22594, 23170,
	23731, 24279, 24811, 25329, 25832, 26319, 26790, 27245, 27683, 28105, 28510, 28898, 29268, 29621, 29956,
	30273, 30571, 30852, 31113, 31356, 31580, 31785, 31971, 32137, 32285, 32412, 32521, 32609, 32678, 32728,
	32757, 32767};

static int32_t sine(uint32_t ph)
{
	uint32_t i = (ph >> 24) & 255, q = i & 63;
	int32_t v = (i & 64) ? qsin[64 - q] : qsin[q];
	return (i & 128) ? -v : v;
}

struct tone {
	const char *what;
	uint32_t rate, bits, ch, hz, ms, left, right; /* left/right: channel on */
};

/* one tone through VV_SNDWRITE as NT would send it; played rate measured between 1/4 and 3/4 */
static void diag_tone(const struct tone *t, uint32_t *underruns0)
{
	uint8_t *buf = PTR(KSEG0(DIAG_SCRATCH)); /* diagnostics only: NT is not started, the RAM is free */
	const uint32_t bufsize = 8192;
	uint32_t fmt = PS2NT_SNDFMT(t->rate, t->bits, t->ch), fs = (t->bits / 8) * t->ch;
	uint32_t total = t->rate * t->ms / 1000 * fs, done = 0, ph = 0, step, i, base, q1 = 0, q3 = 0, n, have = 0, off = 0;
	uint32_t calls0 = calls, waits = 0;
	uint64_t t0 = fw_now64(), tq1 = 0, tq3 = 0;
	struct ps2nt_sndstatus s;
	step = (uint32_t)(((uint64_t)t->hz << 32) / t->rate);
	snd_vv_ctl(PS2NT_SND_STATUS, U32(&s));
	base = s.sent;
	while (done < total || (int32_t)(s.played - base) < (int32_t)total) {
		if (fw_ms_since(t0) > t->ms + 8000) {
			fw_diag("SOUND: %s: TIMEOUT: %u of %u bytes taken, %d played (IOP state %u, fed %u)\r\n", t->what, done,
				total, (int32_t)(s.played - base), s.state, s.iop_fed);
			return;
		}
		if (done < total) {
			if (off == have) {
				n = total - done < bufsize ? total - done : bufsize;
				for (i = 0; i < n / fs; i++, ph += step) {
					int32_t v = sine(ph) / 2;
					if (t->bits == 16) {
						int16_t *p = (int16_t *)(buf + i * fs);
						p[0] = (int16_t)(t->left ? v : 0);
						if (t->ch == 2)
							p[1] = (int16_t)(t->right ? v : 0);
					} else {
						buf[i * fs] = (uint8_t)((t->left ? v >> 8 : 0) + 128);
						if (t->ch == 2)
							buf[i * fs + 1] = (uint8_t)((t->right ? v >> 8 : 0) + 128);
					}
				}
				have = n;
				off = 0;
			}
			n = (uint32_t)snd_vv_write(buf + off, have - off, fmt, done + have - off < total ? PS2NT_SNDW_MORE : 0);
			if ((int)n < 0) {
				fw_diag("SOUND: %s: VV_SNDWRITE refused the format\r\n", t->what);
				return;
			}
			off += n;
			done += n;
			if (!n)
				waits++;
		} else {
			snd_vv_ctl(PS2NT_SND_POLL, 0);
		}
		snd_vv_ctl(PS2NT_SND_STATUS, U32(&s));
		if (!tq1 && (int32_t)(s.played - base) >= (int32_t)(total / 4)) {
			tq1 = fw_now64();
			q1 = s.played - base;
		}
		if (!tq3 && (int32_t)(s.played - base) >= (int32_t)(total * 3 / 4)) {
			tq3 = fw_now64();
			q3 = s.played - base;
		}
		while (br_kbd_byte() >= 0)
			;
	}
	{
		uint32_t ms = tq3 > tq1 ? (uint32_t)((tq3 - tq1) / COUNT_MS) : 0;
		uint32_t got = ms ? (uint32_t)((uint64_t)(q3 - q1) * 1000 / ms) : 0, want = t->rate * fs;
		fw_diag("SOUND: %s: %u bytes in %u calls (%u waits for room), played in %u ms; rate %u B/s, expected %u "
			"(%u.%u %%); underruns %u, lost %u\r\n", t->what, total, calls - calls0, waits, fw_ms_since(t0), got,
			want, got * 100 / want, got * 1000 / want % 10, s.underruns - *underruns0, lost);
		*underruns0 = s.underruns;
	}
}

/* diagnostics build: test tones through the whole path (firmware, bridge, ntbridge, audsrv, SPU2) */
void snd_diag(void)
{
	static const struct tone tones[] = {
		{"tone 1: 440 Hz LEFT only, 22050 Hz 16-bit stereo", 22050, 16, 2, 440, 1000, 1, 0},
		{"tone 2: 660 Hz RIGHT only, 22050 Hz 16-bit stereo", 22050, 16, 2, 660, 1000, 0, 1},
		{"tone 3: 880 Hz both, 22050 Hz 16-bit stereo", 22050, 16, 2, 880, 1000, 1, 1},
		{"tone 4: 330 Hz, 11025 Hz 8-bit mono", 11025, 8, 1, 330, 1000, 1, 1},
		{"tone 5: 1000 Hz both, 44100 Hz 16-bit stereo", 44100, 16, 2, 1000, 1500, 1, 1},
	};
	struct ps2nt_sndstatus s;
	uint32_t i, u0 = 0;
	uint64_t t0;
	if (!present) {
		fw_diag("SOUND: no sound for NT: test skipped\r\n");
		return;
	}
	fw_diag("SOUND: test tones: left, right, both (higher), a low one, a high one; listen to the TV\r\n");
	snd_vv_ctl(PS2NT_SND_STATUS, U32(&s));
	u0 = s.underruns;
	for (i = 0; i < sizeof(tones) / sizeof(tones[0]); i++)
		diag_tone(&tones[i], &u0);
	t0 = fw_now64();
	do {
		snd_vv_ctl(PS2NT_SND_POLL, 0);
		snd_vv_ctl(PS2NT_SND_STATUS, U32(&s));
	} while (s.state != PS2NT_SNDS_IDLE && fw_ms_since(t0) < 5000);
	fw_diag("SOUND: done: IOP state %u (0 = idle), %u chunks to audsrv (%u short), underruns %u, bridge calls %u "
		"(%u errors, %u bytes lost), longest call %u us\r\n", s.state, s.iop_fed, s.iop_dry, s.underruns, s.calls,
		s.errors, s.lost, call_us_max);
	snd_stat_line();
}
