/* Host test of the user-mode runtime helpers (urt/int64.c, urt/softfp.c) against the host's
   own 64-bit integer and IEEE float arithmetic.  make -C ntsdk urttest */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <math.h>

#define __clzsi2 t_clzsi2
#define __ctzsi2 t_ctzsi2
#define __udivmoddi4 t_udivmoddi4
#define __udivdi3 t_udivdi3
#define __umoddi3 t_umoddi3
#define __divdi3 t_divdi3
#define __moddi3 t_moddi3
#define __ashldi3 t_ashldi3
#define __lshrdi3 t_lshrdi3
#define __ashrdi3 t_ashrdi3
#define __muldi3 t_muldi3
#include "../urt/int64.c"

#define __addsf3 t_addsf3
#define __subsf3 t_subsf3
#define __mulsf3 t_mulsf3
#define __divsf3 t_divsf3
#define __negsf2 t_negsf2
#define __adddf3 t_adddf3
#define __subdf3 t_subdf3
#define __muldf3 t_muldf3
#define __divdf3 t_divdf3
#define __negdf2 t_negdf2
#define __extendsfdf2 t_extendsfdf2
#define __truncdfsf2 t_truncdfsf2
#define __fixsfsi t_fixsfsi
#define __fixdfsi t_fixdfsi
#define __fixsfdi t_fixsfdi
#define __fixdfdi t_fixdfdi
#define __fixunssfsi t_fixunssfsi
#define __fixunsdfsi t_fixunsdfsi
#define __floatsisf t_floatsisf
#define __floatsidf t_floatsidf
#define __floatunsisf t_floatunsisf
#define __floatunsidf t_floatunsidf
#define __floatdisf t_floatdisf
#define __floatdidf t_floatdidf
#define __eqsf2 t_eqsf2
#define __nesf2 t_nesf2
#define __ltsf2 t_ltsf2
#define __lesf2 t_lesf2
#define __gtsf2 t_gtsf2
#define __gesf2 t_gesf2
#define __eqdf2 t_eqdf2
#define __nedf2 t_nedf2
#define __ltdf2 t_ltdf2
#define __ledf2 t_ledf2
#define __gtdf2 t_gtdf2
#define __gedf2 t_gedf2
#define __unordsf2 t_unordsf2
#define __unorddf2 t_unorddf2
#include "../urt/softfp.c"

static uint64_t s = 88172645463325252ull;
static uint64_t rnd(void)
{
	s ^= s << 13;
	s ^= s >> 7;
	s ^= s << 17;
	return s;
}

static uint64_t pick(void)
{
	uint64_t x = rnd();

	switch (rnd() % 6) {
	case 0: return x & 0xffff;
	case 1: return x & 0xffffffffu;
	case 2: return x >> (rnd() % 64);
	case 3: return (int64_t)(int32_t)x;
	case 4: return x & 0xffffffffffffull;
	default: return x;
	}
}

static int is_nan_f(uint32_t u) { return (u & 0x7fffffff) > 0x7f800000; }
static int is_nan_d(uint64_t u) { return (u & 0x7fffffffffffffffull) > 0x7ff0000000000000ull; }

static float randf(void)
{
	union { uint32_t u; float f; } x;

	switch (rnd() % 4) {
	case 0: x.f = (float)(int32_t)rnd() / (float)(1 + (rnd() & 0xffff)); return x.f;
	case 1: x.f = (float)(int)(rnd() % 2000) - 1000; return x.f;
	default: x.u = (uint32_t)rnd(); return x.f;
	}
}

static double randd(void)
{
	union { uint64_t u; double f; } x;

	switch (rnd() % 4) {
	case 0: return (double)(int64_t)rnd() / (double)(1 + (rnd() & 0xffffff));
	case 1: return (double)(int)(rnd() % 2000) - 1000;
	default: x.u = rnd(); return x.f;
	}
}

#define CHKF(expr, ref) do { union { float f; uint32_t u; } a_, b_; a_.f = (expr); b_.f = (ref); \
	n++; if (a_.u != b_.u && !(is_nan_f(a_.u) && is_nan_f(b_.u))) { if (bad++ < 10) \
	printf("FAIL %s: %08x != %08x\n", #expr, a_.u, b_.u); } } while (0)
#define CHKD(expr, ref) do { union { double f; uint64_t u; } a_, b_; a_.f = (expr); b_.f = (ref); \
	n++; if (a_.u != b_.u && !(is_nan_d(a_.u) && is_nan_d(b_.u))) { if (bad++ < 10) \
	printf("FAIL %s: %016llx != %016llx\n", #expr, (unsigned long long)a_.u, (unsigned long long)b_.u); } } while (0)
#define CHKI(expr, ref) do { n++; if ((int64_t)(expr) != (int64_t)(ref)) { if (bad++ < 10) \
	printf("FAIL %s: %lld != %lld\n", #expr, (long long)(expr), (long long)(ref)); } } while (0)

int main(void)
{
	long n = 0, bad = 0;
	int i;

	for (i = 0; i < 2000000; i++) {
		uint64_t a = pick(), b = pick();
		int sh = rnd() % 64;

		if (b) {
			CHKI(t_udivdi3(a, b), a / b);
			CHKI(t_umoddi3(a, b), a % b);
			if (!((int64_t)a == INT64_MIN && (int64_t)b == -1)) {
				CHKI(t_divdi3(a, b), (int64_t)a / (int64_t)b);
				CHKI(t_moddi3(a, b), (int64_t)a % (int64_t)b);
			}
		}
		CHKI(t_ashldi3(a, sh), a << sh);
		CHKI(t_lshrdi3(a, sh), a >> sh);
		CHKI(t_ashrdi3(a, sh), (int64_t)a >> sh);
		CHKI(t_muldi3(a, b), a * b);
		CHKI(t_clzsi2((uint32_t)a), a & 0xffffffffu ? __builtin_clz((uint32_t)a) : 32);
	}
	for (i = 0; i < 1000000; i++) {
		float x = randf(), y = randf();
		double p = randd(), q = randd();
		int32_t k = (int32_t)rnd();

		CHKF(t_addsf3(x, y), x + y);
		CHKF(t_subsf3(x, y), x - y);
		CHKF(t_mulsf3(x, y), x * y);
		CHKF(t_divsf3(x, y), x / y);
		CHKD(t_adddf3(p, q), p + q);
		CHKD(t_subdf3(p, q), p - q);
		CHKD(t_muldf3(p, q), p * q);
		CHKD(t_divdf3(p, q), p / q);
		CHKD(t_extendsfdf2(x), (double)x);
		CHKF(t_truncdfsf2(p), (float)p);
		CHKF(t_floatsisf(k), (float)k);
		CHKD(t_floatsidf(k), (double)k);
		CHKF(t_floatunsisf((uint32_t)k), (float)(uint32_t)k);
		if (!isnan(x) && fabsf(x) < 2e9f)
			CHKI(t_fixsfsi(x), (int32_t)x);
		if (!isnan(p) && fabs(p) < 2e9)
			CHKI(t_fixdfsi(p), (int32_t)p);
		CHKI(t_ltsf2(x, y) < 0, x < y);
		CHKI(t_lesf2(x, y) <= 0, x <= y);
		CHKI(t_gtsf2(x, y) > 0, x > y);
		CHKI(t_gesf2(x, y) >= 0, x >= y);
		CHKI(t_eqsf2(x, y) == 0, x == y);
		CHKI(t_nesf2(x, y) != 0, x != y);
		CHKI(t_ltdf2(p, q) < 0, p < q);
		CHKI(t_gedf2(p, q) >= 0, p >= q);
		CHKI(t_eqdf2(p, p) == 0, p == p);
		CHKI(t_unordsf2(x, y) != 0, isnan(x) || isnan(y));
	}
	printf("urthost: %ld checks, %ld failures\n", n, bad);
	return bad != 0;
}
