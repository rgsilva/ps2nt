/* wavelen: wave output with write lengths that are not a multiple of the sample frame.
   Part 1 (winmm): 16-bit stereo and 8-bit mono, lengths 0, 1, block-1, block, block+1, 5 frames + 1,
   8 KB + 1, then a tone of 1 s; one by one, then all queued together. Part 2 (\\.\WaveOut0): the
   format changes while writes are queued. "ok" = the buffer came back. The last line is
   "wavelen: N bad". */
#include <stdio.h>
#include <string.h>
#include <windows.h>

typedef struct {
	unsigned short tag, ch;
	DWORD rate, bps;
	unsigned short align, bits, extra;
} WFMT;
typedef struct whdr {
	char *data;
	DWORD len, recorded, user, flags, loops;
	struct whdr *next;
	DWORD reserved;
} WHDR;
typedef struct {
	DWORD type, value, pad;
} MMTIM;
typedef struct {
	DWORD internal, high, off, offhigh;
	HANDLE ev;
} OVL;
unsigned waveOutOpen(HANDLE *, unsigned, const WFMT *, DWORD, DWORD, DWORD);
unsigned waveOutPrepareHeader(HANDLE, WHDR *, unsigned);
unsigned waveOutUnprepareHeader(HANDLE, WHDR *, unsigned);
unsigned waveOutWrite(HANDLE, WHDR *, unsigned);
unsigned waveOutReset(HANDLE);
unsigned waveOutClose(HANDLE);
unsigned waveOutGetPosition(HANDLE, MMTIM *, unsigned);
BOOL GetOverlappedResult(HANDLE, OVL *, DWORD *, BOOL);
#define SNDCTL(n) (0x1du << 16 | 2u << 14 | (n) << 2) /* FILE_WRITE_ACCESS */

#define NB 8
static int bad;
static char tone[8][176400];
static WHDR h[NB];

static void fill(char *p, const WFMT *f, int hz)
{
	DWORD i, n = f->rate, half = f->rate / hz / 2;
	for (i = 0; i < n; i++) {
		int hi = i / half & 1;
		if (f->bits == 8)
			p[i] = (char)(hi ? 0x98 : 0x68);
		else
			((short *)p)[2 * i] = ((short *)p)[2 * i + 1] = hi ? 6000 : -6000;
	}
}

static void check(const char *how, int k, DWORD ms, DWORD t0)
{
	while (!(h[k].flags & 1) && GetTickCount() - t0 < ms)
		Sleep(10);
	printf("  %s %6lu bytes: %s after %lu ms\n", how, (unsigned long)h[k].len, h[k].flags & 1 ? "ok" : "NOT DONE",
	       (unsigned long)(GetTickCount() - t0));
	fflush(stdout);
	if (!(h[k].flags & 1))
		bad++;
}

static void part1(const WFMT *f)
{
	DWORD len[NB], b = f->align, t0;
	HANDLE w;
	MMTIM t;
	unsigned r, pass, k;
	len[0] = 0;
	len[1] = 1;
	len[2] = b - 1;
	len[3] = b;
	len[4] = b + 1;
	len[5] = 5 * b + 1;
	len[6] = 8193;
	len[7] = f->bps;
	printf("%lu Hz, %u bit, %u channel(s)\n", (unsigned long)f->rate, f->bits, f->ch);
	r = waveOutOpen(&w, 0xffffffffu, f, 0, 0, 0);
	if (r) {
		printf("waveOutOpen %u\n", r);
		bad++;
		return;
	}
	for (k = 0; k < NB; k++)
		fill(tone[k], f, 440);
	for (pass = 0; pass < 2; pass++) {
		for (k = 0; k < NB; k++) {
			memset(&h[k], 0, sizeof(h[k]));
			h[k].data = tone[k];
			h[k].len = len[k];
			waveOutPrepareHeader(w, &h[k], sizeof(WHDR));
		}
		t0 = GetTickCount();
		for (k = 0; k < NB; k++) {
			if (!pass)
				t0 = GetTickCount();
			r = waveOutWrite(w, &h[k], sizeof(WHDR));
			if (r) {
				printf("  waveOutWrite %lu bytes: error %u\n", (unsigned long)len[k], r);
				h[k].flags |= 1;
			} else if (!pass) {
				check("alone ", k, 4000, t0);
			}
		}
		if (pass)
			for (k = 0; k < NB; k++)
				check("queued", k, 6000, t0);
		Sleep(500);
		memset(&t, 0, sizeof(t));
		t.type = 4; /* TIME_BYTES */
		waveOutGetPosition(w, &t, sizeof(t));
		printf("  position type %lu: %lu\n", (unsigned long)t.type, (unsigned long)t.value);
		waveOutReset(w);
		for (k = 0; k < NB; k++)
			waveOutUnprepareHeader(w, &h[k], sizeof(WHDR));
	}
	waveOutClose(w);
}

static void part2(const WFMT *a, const WFMT *b)
{
	static const DWORD len[6] = {22050 * 2 / 4 * 4, 7, 4097, 11025, 1, 4097};
	OVL o[6];
	DWORD n, k, st, t0, done;
	HANDLE w = CreateFileA("\\\\.\\WaveOut0", GENERIC_WRITE, 3, NULL, 3, 0x40000000u, NULL);
	OVL c;
	printf("format change with writes queued\n");
	if (w == (HANDLE)-1) {
		printf("  open: error %lu\n", (unsigned long)GetLastError());
		bad++;
		return;
	}
	memset(&c, 0, sizeof(c));
	c.ev = CreateEventA(NULL, TRUE, FALSE, NULL);
#define IOC(code, p, s) do { if (!DeviceIoControl(w, code, p, s, NULL, 0, &n, &c) && !GetOverlappedResult(w, &c, &n, TRUE)) { \
		printf("  ioctl %x: error %lu\n", code, (unsigned long)GetLastError()); bad++; } } while (0)
	fill(tone[0], a, 440);
	fill(tone[1], b, 880);
	IOC(SNDCTL(2), (void *)a, 16);
	st = 1; /* WAVE_DD_STOP */
	IOC(SNDCTL(4), &st, 4);
	for (k = 0; k < 6; k++) {
		if (k == 3)
			IOC(SNDCTL(2), (void *)b, 16);
		memset(&o[k], 0, sizeof(o[k]));
		o[k].ev = CreateEventA(NULL, TRUE, FALSE, NULL);
		if (!WriteFile(w, tone[k / 3], len[k], &n, &o[k]) && GetLastError() != 997)
			printf("  WriteFile: error %lu\n", (unsigned long)GetLastError());
	}
	st = 2; /* WAVE_DD_PLAY */
	IOC(SNDCTL(4), &st, 4);
	t0 = GetTickCount();
	for (k = 0; k < 6; k++) {
		done = WaitForSingleObject(o[k].ev, 10000) == 0;
		n = 0;
		if (done)
			GetOverlappedResult(w, &o[k], &n, FALSE);
		printf("  %s %5lu bytes: %s after %lu ms, %lu written\n", k < 3 ? "16-bit stereo" : "8-bit mono   ",
		       (unsigned long)len[k], done ? "ok" : "NOT DONE", (unsigned long)(GetTickCount() - t0),
		       (unsigned long)n);
		fflush(stdout);
		if (!done || n != len[k])
			bad++;
	}
	Sleep(1500);
	st = 4; /* WAVE_DD_RESET */
	IOC(SNDCTL(4), &st, 4);
	CloseHandle(w);
}

void OutputDebugStringA(LPCSTR);

int main(void)
{
	char end[80];
	static const WFMT s16 = {1, 2, 22050, 88200, 4, 16, 0}, m8 = {1, 1, 11025, 11025, 1, 8, 0};
	part1(&s16);
	part1(&m8);
	part2(&s16, &m8);
	sprintf(end, "wavelen: %d bad\n", bad);
	OutputDebugStringA(end); /* shows in the firmware log as "NT| " */
	fputs(end, stdout);
	return bad != 0;
}
