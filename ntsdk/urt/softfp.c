/* libgcc soft-float entry points (-msoft-float) on Berkeley SoftFloat 3e (emu/softfloat).
   IEEE single and double, round to nearest even; all integer code, no FPU instruction. */
#include <stdint.h>
#include "softfloat.h"

typedef union { float f; uint32_t u; float32_t s; } F;
typedef union { double f; uint64_t u; float64_t s; } D;

#define F1(n, a) F n; n.f = a
#define D1(n, a) D n; n.f = a

float __addsf3(float a, float b) { F1(x, a); F1(y, b); F r; r.s = f32_add(x.s, y.s); return r.f; }
float __subsf3(float a, float b) { F1(x, a); F1(y, b); F r; r.s = f32_sub(x.s, y.s); return r.f; }
float __mulsf3(float a, float b) { F1(x, a); F1(y, b); F r; r.s = f32_mul(x.s, y.s); return r.f; }
float __divsf3(float a, float b) { F1(x, a); F1(y, b); F r; r.s = f32_div(x.s, y.s); return r.f; }
float __negsf2(float a) { F1(x, a); x.u ^= 0x80000000u; return x.f; }
double __adddf3(double a, double b) { D1(x, a); D1(y, b); D r; r.s = f64_add(x.s, y.s); return r.f; }
double __subdf3(double a, double b) { D1(x, a); D1(y, b); D r; r.s = f64_sub(x.s, y.s); return r.f; }
double __muldf3(double a, double b) { D1(x, a); D1(y, b); D r; r.s = f64_mul(x.s, y.s); return r.f; }
double __divdf3(double a, double b) { D1(x, a); D1(y, b); D r; r.s = f64_div(x.s, y.s); return r.f; }
double __negdf2(double a) { D1(x, a); x.u ^= 0x8000000000000000ull; return x.f; }

double __extendsfdf2(float a) { F1(x, a); D r; r.s = f32_to_f64(x.s); return r.f; }
float __truncdfsf2(double a) { D1(x, a); F r; r.s = f64_to_f32(x.s); return r.f; }

int32_t __fixsfsi(float a) { F1(x, a); return f32_to_i32(x.s, softfloat_round_minMag, 0); }
int32_t __fixdfsi(double a) { D1(x, a); return f64_to_i32(x.s, softfloat_round_minMag, 0); }
int64_t __fixsfdi(float a) { F1(x, a); return f32_to_i64(x.s, softfloat_round_minMag, 0); }
int64_t __fixdfdi(double a) { D1(x, a); return f64_to_i64(x.s, softfloat_round_minMag, 0); }

uint32_t __fixunssfsi(float a)
{
	F1(x, a);
	int64_t v = f32_to_i64(x.s, softfloat_round_minMag, 0);
	return v < 0 ? 0 : v > 0xffffffffll ? 0xffffffffu : (uint32_t)v;
}

uint32_t __fixunsdfsi(double a)
{
	D1(x, a);
	int64_t v = f64_to_i64(x.s, softfloat_round_minMag, 0);
	return v < 0 ? 0 : v > 0xffffffffll ? 0xffffffffu : (uint32_t)v;
}

float __floatsisf(int32_t i) { F r; r.s = i32_to_f32(i); return r.f; }
double __floatsidf(int32_t i) { D r; r.s = i32_to_f64(i); return r.f; }
float __floatunsisf(uint32_t i) { F r; r.s = i64_to_f32(i); return r.f; }
double __floatunsidf(uint32_t i) { D r; r.s = i64_to_f64(i); return r.f; }
float __floatdisf(int64_t i) { F r; r.s = i64_to_f32(i); return r.f; }
double __floatdidf(int64_t i) { D r; r.s = i64_to_f64(i); return r.f; }

/* compare: -1 less, 0 equal, 1 greater, 2 unordered (NaN) */
static int cmp32(uint32_t a, uint32_t b)
{
	if ((a & 0x7fffffffu) > 0x7f800000u || (b & 0x7fffffffu) > 0x7f800000u)
		return 2;
	if (((a | b) & 0x7fffffffu) == 0)
		return 0;  /* +0 == -0 */
	if ((int32_t)(a & b) < 0)  /* both negative */
		return a == b ? 0 : a > b ? -1 : 1;
	return (int32_t)a == (int32_t)b ? 0 : (int32_t)a < (int32_t)b ? -1 : 1;
}

static int cmp64(uint64_t a, uint64_t b)
{
	const uint64_t m = 0x7fffffffffffffffull, inf = 0x7ff0000000000000ull;

	if ((a & m) > inf || (b & m) > inf)
		return 2;
	if (((a | b) & m) == 0)
		return 0;
	if ((int64_t)(a & b) < 0)
		return a == b ? 0 : a > b ? -1 : 1;
	return (int64_t)a == (int64_t)b ? 0 : (int64_t)a < (int64_t)b ? -1 : 1;
}

#define CMPS(name, fn, T, UN, nan) \
	int name(T a, T b) { UN x, y; int c; x.f = a; y.f = b; c = fn(x.u, y.u); return c == 2 ? nan : c; }
CMPS(__eqsf2, cmp32, float, F, 1)
CMPS(__nesf2, cmp32, float, F, 1)
CMPS(__ltsf2, cmp32, float, F, 1)
CMPS(__lesf2, cmp32, float, F, 1)
CMPS(__gtsf2, cmp32, float, F, -1)
CMPS(__gesf2, cmp32, float, F, -1)
CMPS(__eqdf2, cmp64, double, D, 1)
CMPS(__nedf2, cmp64, double, D, 1)
CMPS(__ltdf2, cmp64, double, D, 1)
CMPS(__ledf2, cmp64, double, D, 1)
CMPS(__gtdf2, cmp64, double, D, -1)
CMPS(__gedf2, cmp64, double, D, -1)
int __unordsf2(float a, float b) { F x, y; x.f = a; y.f = b; return cmp32(x.u, y.u) == 2; }
int __unorddf2(double a, double b) { D x, y; x.f = a; y.f = b; return cmp64(x.u, y.u) == 2; }
