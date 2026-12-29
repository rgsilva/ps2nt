/* divbench: time of Build's divscale (64/32 division) with GCC's __divdi3 and with our
   nt_div64_32 (Engine/src/fixedPoint_math.c), in PCSX2 or on the console.
   divbench [N]   N divisions per test (default 1000000) */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>

int32_t nt_sdiv64_32(int64_t n, int32_t d);

static inline int32_t nt_div64_32(int64_t n, int32_t d)
{
	if ((int64_t)(int32_t)n == n)
		return (int32_t)n / d;
	return nt_sdiv64_32(n, d);
}

static int32_t va[1024], vb[1024], vs[1024];

static unsigned ms(void)
{
	LARGE_INTEGER q, f;

	QueryPerformanceCounter(&q);
	QueryPerformanceFrequency(&f);
	return (unsigned)((unsigned long long)q.QuadPart / (unsigned)(f.QuadPart / 1000));
}

static void fill(int big)
{
	uint32_t x = 12345;
	int i;

	for (i = 0; i < 1024; i++) {
		x = x * 1103515245 + 12345;
		va[i] = (int32_t)(x >> 8) - (1 << 23);
		x = x * 1103515245 + 12345;
		vb[i] = (int32_t)(x >> 4) | 0x10000;  /* divisor >= 65536 */
		if (x & 1)
			vb[i] = -vb[i];
		vs[i] = big ? 16 + (int)(x >> 28) % 8 : (int)(x >> 28) % 8;
	}
}

int main(int argc, char **argv)
{
	int n = argc > 1 ? atoi(argv[1]) : 1000000, i, big;
	volatile int32_t sink = 0;

	for (big = 0; big < 2; big++) {
		unsigned t0, t1, t2;
		int bad = 0;

		fill(big);
		t0 = ms();
		for (i = 0; i < n; i++) {
			int k = i & 1023;
			sink += (int32_t)(((int64_t)va[k] << vs[k]) / vb[k]);
		}
		t1 = ms();
		for (i = 0; i < n; i++) {
			int k = i & 1023;
			sink += nt_div64_32((int64_t)va[k] << vs[k], vb[k]);
		}
		t2 = ms();
		for (i = 0; i < 1024; i++)
			bad += nt_div64_32((int64_t)va[i] << vs[i], vb[i]) != (int32_t)(((int64_t)va[i] << vs[i]) / vb[i]);
		printf("%s dividends (shift %s): __divdi3 %u ms, nt_div64_32 %u ms for %d divisions; %d differ\n",
		       big ? "64-bit" : "32-bit", big ? "16-23" : "0-7", t1 - t0, t2 - t1, n, bad);
	}
	return (int)(sink & 0);
}
