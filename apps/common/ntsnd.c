/* waveOut stream for the games (ntsnd.h).

   Clock: frames since the device was opened, from QueryPerformanceCounter. "base" is the clock time
   at which frame 0 of the stream would play, so the next frame written plays at base + written and
   the lead is base + written - now. waveOutGetPosition gives frames that surely have played (it is
   up to about 50 ms old and moves in steps of 21 ms), so now - position is never below base: base
   is the smallest value of the last half to one second.
   When the queue ends, the IOP puts silence into its ring and new data comes after it: base moves
   to now + ring (about 100 ms, less when audsrv had stopped).
   The position of ps2snd.sys counts bytes given to audsrv, not bytes played (ntbridge reads a full
   audsrv ring as an empty one), so it is one ring (107 ms) early. This is found out, not assumed
   (posfed): real play begins 8 to 40 ms after the base set at a start, so now - position is above it
   for a true position and 50 to 100 ms below it for an early one. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <mmsystem.h>
#include "ntsnd.h"

#define HDRS 8
#define RING_MS 107   /* audsrv's ring */
#define FULL_MS 100   /* what is in it while a stream runs, at least */
#define IDLE_MS 45    /* its silence at the start of a stream */
#define STOP_MS 900   /* it stops about 1 s after the last data */
#define MIN_MS 18     /* smallest write */
#define SPU_MS 21     /* audsrv's double buffer and the SPU2 (only added to the reported latency) */

static WAVEHDR hdr[HDRS];
static short buf[HDRS][NTSND_MAXFRAMES * 2];
static HWAVEOUT dev;
static HANDLE thr, ev;
static ntsnd_mix_fn mixer;
static int rate, lead;                          /* lead in frames */
static volatile int quit, on = 1, gate, mixing;
static int depth;

static LARGE_INTEGER q0, qf;
static int written, base, playing, tail;        /* playing: data is queued; tail: end of the queue (clock) */
static int hold, win_t, win_cur, win_old;       /* position window; hold: not used before this time */
static int start_base, posfed;                  /* base at the last start */

static volatile int mark_set;                   /* 1: waits for the mix, 2: waits for the position */
static LARGE_INTEGER mark_q;
static int mark_pos;

static struct {
	unsigned opens, busy, writes, write_us, frames, polls, poll_us, mixes, mix_us, mix_max, skipped, late, starts, full, errors;
	unsigned lead_sum, lead_n, lead_min;
	unsigned lat_n, lat_sum, lat_min, lat_max, raw_sum, raw_max;
} st;

#define MS(ms) ((ms) * rate / 1000)
#define BARRIER() __asm__ volatile("" : : : "memory")

static int to_clock(LARGE_INTEGER q)
{
	return (int)((q.QuadPart - q0.QuadPart) * rate / qf.QuadPart);
}

static int clock_now(void)
{
	LARGE_INTEGER q;

	QueryPerformanceCounter(&q);
	return to_clock(q);
}

static unsigned us_since(LARGE_INTEGER a)
{
	LARGE_INTEGER b;

	QueryPerformanceCounter(&b);
	return (unsigned)(b.u.LowPart - a.u.LowPart) / ((unsigned)qf.u.LowPart / 1000000u);
}

static unsigned f2ms(int f)
{
	return f > 0 ? (unsigned)f * 1000u / (unsigned)rate : 0;
}

static void dev_close(void)
{
	int i;

	waveOutReset(dev);
	for (i = 0; i < HDRS; i++)
		waveOutUnprepareHeader(dev, &hdr[i], sizeof(hdr[i]));
	waveOutClose(dev);
	dev = NULL;
	playing = 0;
	if (mark_set == 2)
		mark_set = 0;
}

static int dev_open(void)
{
	WAVEFORMATEX f;
	int i;

	f.wFormatTag = WAVE_FORMAT_PCM;
	f.nChannels = 2;
	f.nSamplesPerSec = rate;
	f.nAvgBytesPerSec = rate * 4;
	f.nBlockAlign = 4;
	f.wBitsPerSample = 16;
	f.cbSize = 0;
	if (waveOutOpen(&dev, 0, &f, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
		dev = NULL;
		st.busy++;
		return 0;
	}
	for (i = 0; i < HDRS; i++) {
		memset(&hdr[i], 0, sizeof(hdr[i]));
		hdr[i].lpData = (LPSTR)buf[i];
		hdr[i].dwBufferLength = sizeof(buf[i]);
		waveOutPrepareHeader(dev, &hdr[i], sizeof(hdr[i]));
	}
	QueryPerformanceCounter(&q0);
	written = playing = 0;
	base = 0;
	tail = MS(-2 * STOP_MS);
	st.opens++;
	return 1;
}

/* newest position into the window, base from it. A position costs several system calls and thread
   switches in mmdrv: every 60 ms is enough */
static void track(int now)
{
	static int last;
	LARGE_INTEGER a;
	MMTIME mt;
	int pos, b;

	if (now - last >= 0 && now - last < MS(60))
		return;
	last = now;
	mt.wType = TIME_SAMPLES;
	QueryPerformanceCounter(&a);
	if (waveOutGetPosition(dev, &mt, sizeof(mt)) != MMSYSERR_NOERROR)
		return;
	st.polls++;
	st.poll_us += us_since(a);
	pos = (int)(mt.wType == TIME_BYTES ? mt.u.cb / 4 : mt.u.sample);
	if (now - hold >= 0 && !posfed && now - pos < start_base - MS(28)) {
		posfed = 1;
		win_t = 0;
	}
	if (posfed)
		pos -= MS(RING_MS);
	if (mark_set == 2 && pos > mark_pos) {
		unsigned ms = f2ms(now - to_clock(mark_q));

		st.raw_sum += ms;
		if (ms > st.raw_max)
			st.raw_max = ms;
		mark_set = 0;
	}
	if (now - hold < 0)
		return;
	b = now - pos;
	if (win_t == 0) {
		win_cur = win_old = b;
		win_t = now + MS(500);
	} else if (now - win_t >= 0) {
		win_old = win_cur;
		win_cur = b;
		win_t = now + MS(500);
	} else if (b < win_cur) {
		win_cur = b;
	}
	base = win_cur < win_old ? win_cur : win_old;
}

/* one turn: fills the queue up to the lead */
static void turn(void)
{
	static int next;
	LARGE_INTEGER a;
	int now = clock_now(), n, floor, got;
	unsigned us;

	if (playing) {
		track(now);
		tail = base + written;
		if (tail - now <= 0)
			playing = 0;
	}
	/* where new data can start at the earliest */
	floor = now + MS(!playing && now - tail > MS(STOP_MS) ? IDLE_MS : FULL_MS);
	n = now + lead - (tail - floor > 0 ? tail : floor);
	if (n < MS(MIN_MS))
		return;
	if (n > NTSND_MAXFRAMES)
		n = NTSND_MAXFRAMES;
	n &= ~1;
	if (hdr[next].dwFlags & WHDR_INQUEUE) {
		st.full++;
		return;
	}
	mixing = 1;
	BARRIER();
	if (gate) {
		mixing = 0;
		st.skipped++;
		return;
	}
	QueryPerformanceCounter(&a);
	got = mixer(buf[next], n);
	us = us_since(a);
	BARRIER();
	mixing = 0;
	if (!got)
		return;
	st.mixes++;
	st.mix_us += us;
	if (us > st.mix_max)
		st.mix_max = us;
	if (tail - floor < 0) {
		if (playing)
			st.late++;
		else
			st.starts++;
		base = start_base = floor - written;
		hold = floor + MS(60);
		win_t = 0;
		playing = 1;
	} else {
		unsigned l = f2ms(tail - now);

		st.lead_sum += l;
		if (!st.lead_n++ || l < st.lead_min)
			st.lead_min = l;
	}
	if (mark_set == 1) {
		unsigned ms = f2ms(base + written - to_clock(mark_q)) + SPU_MS;

		mark_pos = written;
		mark_set = 2;
		st.lat_sum += ms;
		if (!st.lat_n++ || ms < st.lat_min)
			st.lat_min = ms;
		if (ms > st.lat_max)
			st.lat_max = ms;
	}
	hdr[next].dwBufferLength = n * 4;
	QueryPerformanceCounter(&a);
	if (waveOutWrite(dev, &hdr[next], sizeof(hdr[next])) != MMSYSERR_NOERROR) {
		st.errors++;
		return;
	}
	st.write_us += us_since(a);
	written += n;
	tail = base + written;
	st.writes++;
	st.frames += n;
	next = (next + 1) % HDRS;
}

/* no device open: the sounds go on unheard, so that the game sees them end */
static void discard(void)
{
	static int last;
	int now = clock_now(), n = now - last;

	last = now;
	if (n <= 0 || n > MS(500))
		return;
	mixing = 1;
	BARRIER();
	while (!gate && n > 0) {
		if (!mixer(buf[0], n > NTSND_MAXFRAMES ? NTSND_MAXFRAMES : n))
			break;
		n -= NTSND_MAXFRAMES;
	}
	BARRIER();
	mixing = 0;
}

static DWORD sound_thread(void *arg)
{
	DWORD t = GetTickCount() - 1000;

	(void)arg;
	SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
	while (!quit) {
		if (dev && !on)
			dev_close();
		if (!dev && on && GetTickCount() - t >= 1000) {
			t = GetTickCount();
			dev_open();
		}
		if (!dev) {
			discard();
			if (WaitForSingleObject(ev, 50) == 0)
				t = GetTickCount() - 1000;
			continue;
		}
		turn();
		Sleep(5); /* to the next clock tick (10 ms) */
	}
	if (dev)
		dev_close();
	return 0;
}

int ntsnd_open(int r, ntsnd_mix_fn mix, int lead_ms)
{
	DWORD id;

	if (thr)
		return 1;
	if (!waveOutGetNumDevs())
		return 0;
	QueryPerformanceFrequency(&qf);
	QueryPerformanceCounter(&q0);
	if (qf.QuadPart < 1000000)
		return 0;
	rate = r;
	mixer = mix;
	lead = MS(lead_ms > 0 ? lead_ms : NTSND_LEAD);
	quit = 0;
	ev = CreateEventA(NULL, FALSE, FALSE, NULL);
	thr = CreateThread(NULL, 0x4000, sound_thread, NULL, 0, &id);
	atexit(ntsnd_close);
	return thr != NULL;
}

void ntsnd_close(void)
{
	if (!thr)
		return;
	quit = 1;
	SetEvent(ev);
	WaitForSingleObject(thr, 2000);
	CloseHandle(thr);
	CloseHandle(ev);
	thr = NULL;
}

void ntsnd_active(int a)
{
	if (on == a)
		return;
	on = a;
	if (thr)
		SetEvent(ev);
}

void ntsnd_lock(void)
{
	if (depth++ || !thr)
		return;
	gate = 1;
	BARRIER();
	while (mixing)
		Sleep(1);
}

void ntsnd_unlock(void)
{
	BARRIER();
	if (!--depth)
		gate = 0;
}

void ntsnd_mark(void)
{
	if (!thr || !dev || mark_set)
		return;
	QueryPerformanceCounter(&mark_q);
	BARRIER();
	mark_set = 1;
}

void ntsnd_stats(char *out, int size)
{
	unsigned ln = st.lead_n ? st.lead_n : 1, tn = st.lat_n ? st.lat_n : 1, mn = st.mixes ? st.mixes : 1;

	if (!thr) {
		snprintf(out, size, "sound: off or no wave device\n");
		return;
	}
	snprintf(out, size,
		 "sound: %s, opens %u busy %u, writes %u (%u ms of sound, %u us each), positions %u (%u us each), mix avg %u us max %u us, lead before a write avg "
		 "%u min %u ms, starts %u late %u skipped %u full %u err %u; trigger to speaker: %u sounds, avg %u min %u max "
		 "%u ms (seen in the position%s: avg %u max %u ms)\n",
		 dev ? "on" : "device closed", st.opens, st.busy, st.writes, f2ms(st.frames),
		 st.write_us / (st.writes ? st.writes : 1), st.polls, st.poll_us / (st.polls ? st.polls : 1), st.mix_us / mn, st.mix_max,
		 st.lead_sum / ln, st.lead_min, st.starts, st.late, st.skipped, st.full, st.errors, st.lat_n, st.lat_sum / tn,
		 st.lat_min, st.lat_max, posfed ? " + ring" : "", st.raw_sum / tn, st.raw_max);
	memset(&st, 0, sizeof(st));
}
