/* Latency and gap test of apps/common/ntsnd: sndlat [lead ms] [rate] [burn ms].
   Phase 1: a quiet tone without end + a loud click every ~0.7 s. Phase 2: 100 ms beeps every ~0.6 s with
   silence between. Phase 3: beeps every 3 s (the IOP stream has stopped). The main thread is busy
   all the time (as a game) and writes the time into a page that spucap.py reads out of PCSX2. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include "../ntsnd.h"

static volatile struct {
	char magic[16];
	unsigned hb, phase, n, done;
	unsigned trig[500];
} pg __attribute__((aligned(4096)));

static int rate = 11025, tone, click, beep, ph;

static int mix(short *o, int n)
{
	int i, any = tone || click > 0 || beep > 0;

	for (i = 0; any && i < n; i++) {
		int v = 0;

		if (tone)
			v = (ph += 65536 * 300 / rate) & 0x8000 ? 500 : -500;
		if (click > 0)
			v = click-- & 2 ? 20000 : -20000;
		if (beep > 0)
			v = beep-- & 8 ? 12000 : -12000;
		*o++ = (short)v;
		*o++ = (short)v;
	}
	return any;
}

static unsigned qpc(void)
{
	LARGE_INTEGER q;

	QueryPerformanceCounter(&q);
	return q.u.LowPart;
}

static void busy(unsigned ms)
{
	unsigned t = qpc();

	while (qpc() - t < ms * 294912u)
		pg.hb = qpc();
}

static void fire(int *what, int frames)
{
	ntsnd_lock();
	*what = frames;
	ntsnd_unlock();
	ntsnd_mark();
	pg.trig[pg.n] = qpc();
	pg.n++;
}

int main(int argc, char **argv)
{
	int lead = argc > 1 ? atoi(argv[1]) : 0, i;
	char b[512];
	FILE *f = fopen("sndlat.log", "a");

	if (argc > 2)
		rate = atoi(argv[2]);
	memcpy((void *)pg.magic, "SNDLAT-", 7);
	memcpy((void *)(pg.magic + 7), "PAGE-01", 8);
	printf("open %d, lead %d ms, %d Hz\n", ntsnd_open(rate, mix, lead), lead, rate);
	busy(1500);
	pg.phase = 1;
	tone = 1;
	busy(1000);
	for (i = 0; i < 25; i++) {
		fire(&click, 60);
		busy(700 + i * 7);
	}
	tone = 0;
	ntsnd_stats(b, sizeof(b));
	printf("1: %s", b);
	fprintf(f, "lead %d rate %d: 1: %s", lead, rate, b);
	busy(400);
	pg.phase = 2;
	for (i = 0; i < 12; i++) {
		fire(&beep, rate / 10);
		busy(600 + i * 7);
	}
	ntsnd_stats(b, sizeof(b));
	printf("2: %s", b);
	fprintf(f, "2: %s", b);
	pg.phase = 3;
	busy(2500);
	for (i = 0; i < 5; i++) {
		fire(&beep, rate / 10);
		busy(3000 + i * 7);
	}
	ntsnd_stats(b, sizeof(b));
	printf("3: %s", b);
	fprintf(f, "3: %s", b);
	fclose(f);
	pg.done = 1;
	busy(1000);
	ntsnd_close();
	pg.magic[0] = 0;
	return 0;
}
