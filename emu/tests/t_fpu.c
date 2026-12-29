/* COP1 results and flags against the host FPU (SSE, fenv), all four rounding modes.
   Inputs are never NaN here (the host uses the other NaN encoding); see t_special.c. */
#include <fenv.h>
#include <math.h>
#include <string.h>
#include <emmintrin.h>
#include "harness.h"

#define N_PER_OP 6000

enum {
	O_ADD, O_SUB, O_MUL, O_DIV, O_SQRT, O_ABS, O_MOV, O_NEG,
	O_ROUNDL, O_TRUNCL, O_CEILL, O_FLOORL, O_ROUNDW, O_TRUNCW, O_CEILW, O_FLOORW,
	O_CVTS = 32, O_CVTD = 33, O_CVTW = 36, O_CVTL = 37, O_C = 48
};
#define F_S 16
#define F_D 17
#define F_W 20
#define F_L 21

static uint64_t rs = 0x9e3779b97f4a7c15ull;
static uint64_t rnd(void)
{
	rs ^= rs << 13;
	rs ^= rs >> 7;
	rs ^= rs << 17;
	return rs;
}

static const int hrm[4] = {FE_TONEAREST, FE_TOWARDZERO, FE_UPWARD, FE_DOWNWARD};

static unsigned hflags(void)
{
	int x = fetestexcept(FE_ALL_EXCEPT);
	return (x & FE_INEXACT ? 1 : 0) | (x & FE_UNDERFLOW ? 2 : 0) | (x & FE_OVERFLOW ? 4 : 0) |
	       (x & FE_DIVBYZERO ? 8 : 0) | (x & FE_INVALID ? 16 : 0);
}

static int isnan64(uint64_t v)
{
	return ((v >> 52) & 0x7ff) == 0x7ff && (v << 12);
}
static int isnan32(uint32_t v)
{
	return ((v >> 23) & 0xff) == 0xff && (v & 0x7fffff);
}

/* ---- input generators (never NaN) ---- */
static const uint64_t sp64[] = {
	0, 0x8000000000000000ull, 0x7ff0000000000000ull, 0xfff0000000000000ull,
	1, 0x8000000000000001ull, 0x000fffffffffffffull, 0x800fffffffffffffull,
	0x0010000000000000ull, 0x8010000000000000ull, 0x7fefffffffffffffull, 0xffefffffffffffffull,
	0x3ff0000000000000ull, 0xbff0000000000000ull, 0x3fe0000000000000ull, 0x4000000000000000ull,
	0x41e0000000000000ull, 0xc1e0000000000000ull, 0x41dfffffffc00000ull, 0xc1e0000000200000ull,
	0x43e0000000000000ull, 0xc3e0000000000000ull, 0x43dfffffffffffffull, 0x3fe0000000000001ull,
	0x3ff8000000000000ull, 0x4004000000000000ull, 0xbff8000000000000ull, 0x0008000000000000ull,
	0x36a0000000000000ull, 0x3810000000000000ull, 0x380fffffffffffffull, 0x47efffffe0000000ull,
	0x47efffffffffffffull, 0x3690000000000000ull, 0x0000000000000003ull, 0x4330000000000000ull,
};
static const uint32_t sp32[] = {
	0, 0x80000000u, 0x7f800000u, 0xff800000u, 1, 0x80000001u, 0x007fffffu, 0x807fffffu,
	0x00800000u, 0x80800000u, 0x7f7fffffu, 0xff7fffffu, 0x3f800000u, 0xbf800000u, 0x3f000000u,
	0x40000000u, 0x4f000000u, 0xcf000000u, 0x4effffffu, 0xcf000001u, 0x5f000000u, 0xdf000000u,
	0x5effffffu, 0x3fc00000u, 0x40200000u, 0xbfc00000u, 0x00400000u, 0x3f000001u, 0x4b000000u,
};

static uint64_t gen64(int mode)
{
	uint64_t s = rnd() & 0x8000000000000000ull, f = rnd() & 0x000fffffffffffffull, x;
	static const int ex[] = {0, 1, 2, 3, 30, 52, 53, 54, 900, 1000, 1022, 1023, 1024, 1025, 1050, 1053,
	                         1054, 1085, 1086, 1087, 2000, 2044, 2045, 2046};
	switch (rnd() % 4) {
	case 0:
		x = rnd();
		break;
	case 1:
		x = sp64[rnd() % (sizeof(sp64) / 8)];
		break;
	case 2:
		x = s | ((uint64_t)ex[rnd() % (sizeof(ex) / sizeof(ex[0]))] << 52) | f;
		break;
	default:
		x = s | ((uint64_t)(1023 + (int)(rnd() % 70) - 35) << 52) | (rnd() % 3 ? f : f & ~0xffffull);
		break;
	}
	if (mode && !(rnd() % 8))
		x &= ~0xfffffffffull;
	if (isnan64(x))
		x &= 0xfff0000000000000ull;
	return x;
}

static uint32_t gen32(void)
{
	uint32_t s = (uint32_t)rnd() & 0x80000000u, f = (uint32_t)rnd() & 0x7fffff, x;
	static const int ex[] = {0, 1, 2, 23, 24, 25, 100, 126, 127, 128, 150, 151, 157, 158, 159, 189, 190, 191, 252, 253, 254};
	switch (rnd() % 4) {
	case 0:
		x = (uint32_t)rnd();
		break;
	case 1:
		x = sp32[rnd() % (sizeof(sp32) / 4)];
		break;
	case 2:
		x = s | ((uint32_t)ex[rnd() % (sizeof(ex) / sizeof(ex[0]))] << 23) | f;
		break;
	default:
		x = s | ((uint32_t)(127 + (int)(rnd() % 40) - 20) << 23) | (rnd() % 3 ? f : f & ~0xffu);
		break;
	}
	if (isnan32(x))
		x &= 0xff800000u;
	return x;
}

/* b close to a sometimes (cancellation, rounding ties) */
static uint64_t gen64b(uint64_t a)
{
	uint64_t b;
	switch (rnd() % 6) {
	case 0: b = a ^ 0x8000000000000000ull; break;
	case 1: b = a + (rnd() % 5) - 2; break;
	case 2: b = (a & 0xfff0000000000000ull) | (rnd() & 0x000fffffffffffffull); break;
	default: b = gen64(0); break;
	}
	return isnan64(b) ? b & 0xfff0000000000000ull : b;
}
static uint32_t gen32b(uint32_t a)
{
	uint32_t b;
	switch (rnd() % 6) {
	case 0: b = a ^ 0x80000000u; break;
	case 1: b = a + (uint32_t)(rnd() % 5) - 2; break;
	case 2: b = (a & 0xff800000u) | ((uint32_t)rnd() & 0x7fffff); break;
	default: b = gen32(); break;
	}
	return isnan32(b) ? b & 0xff800000u : b;
}

/* ---- host reference ---- */
static double D(uint64_t v)
{
	double d;
	memcpy(&d, &v, 8);
	return d;
}
static float S(uint32_t v)
{
	float f;
	memcpy(&f, &v, 4);
	return f;
}
static uint64_t BD(double d)
{
	uint64_t v;
	memcpy(&v, &d, 8);
	return v;
}
static uint32_t BS(float f)
{
	uint32_t v;
	memcpy(&v, &f, 4);
	return v;
}

/* fixed rounding for fn 8..15 */
static int fixrm(int fn, int rm)
{
	static const int m[4] = {0, 1, 2, 3};
	return fn >= 8 && fn <= 15 ? m[fn & 3] : rm;
}

/* returns result bits; *nan = 1 if the host result is a NaN; *c = compare result */
static uint64_t host(int fmt, int fn, uint64_t a, uint64_t b, int rm, unsigned *fl, int *c)
{
	volatile double x = D(a), y = D(b), rd = 0;
	volatile float xs = S((uint32_t)a), ys = S((uint32_t)b), rf = 0;
	volatile int32_t ri = 0;
	volatile int64_t rl = 0;
	uint64_t r = 0;
	fesetround(hrm[fixrm(fn, rm)]);
	feclearexcept(FE_ALL_EXCEPT);
	if (fmt == F_D) {
		switch (fn) {
		case O_ADD: rd = x + y; r = BD(rd); break;
		case O_SUB: rd = x - y; r = BD(rd); break;
		case O_MUL: rd = x * y; r = BD(rd); break;
		case O_DIV: rd = x / y; r = BD(rd); break;
		case O_SQRT: rd = _mm_cvtsd_f64(_mm_sqrt_sd(_mm_set_sd(0), _mm_set_sd(x))); r = BD(rd); break;
		case O_ABS: r = a & ~0x8000000000000000ull; break;
		case O_NEG: r = a ^ 0x8000000000000000ull; break;
		case O_MOV: r = a; break;
		case O_CVTS: rf = (float)x; r = BS(rf); break;
		case O_ROUNDW: case O_TRUNCW: case O_CEILW: case O_FLOORW: case O_CVTW:
			ri = _mm_cvtsd_si32(_mm_set_sd(x)); r = (uint32_t)ri; break;
		case O_ROUNDL: case O_TRUNCL: case O_CEILL: case O_FLOORL: case O_CVTL:
			rl = _mm_cvtsd_si64(_mm_set_sd(x)); r = (uint64_t)rl; break;
		default: { /* compare */
			int cond = fn & 15;
			*c = ((cond & 2) && x == y) || ((cond & 4) && x < y);
			break;
		}
		}
	} else if (fmt == F_S) {
		switch (fn) {
		case O_ADD: rf = xs + ys; r = BS(rf); break;
		case O_SUB: rf = xs - ys; r = BS(rf); break;
		case O_MUL: rf = xs * ys; r = BS(rf); break;
		case O_DIV: rf = xs / ys; r = BS(rf); break;
		case O_SQRT: rf = _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(xs))); r = BS(rf); break;
		case O_ABS: r = (uint32_t)a & ~0x80000000u; break;
		case O_NEG: r = (uint32_t)a ^ 0x80000000u; break;
		case O_MOV: r = (uint32_t)a; break;
		case O_CVTD: rd = (double)xs; r = BD(rd); break;
		case O_ROUNDW: case O_TRUNCW: case O_CEILW: case O_FLOORW: case O_CVTW:
			ri = _mm_cvtss_si32(_mm_set_ss(xs)); r = (uint32_t)ri; break;
		case O_ROUNDL: case O_TRUNCL: case O_CEILL: case O_FLOORL: case O_CVTL:
			rl = _mm_cvtss_si64(_mm_set_ss(xs)); r = (uint64_t)rl; break;
		default: {
			int cond = fn & 15;
			*c = ((cond & 2) && xs == ys) || ((cond & 4) && xs < ys);
			break;
		}
		}
	} else if (fmt == F_W) {
		volatile int32_t i = (int32_t)a;
		if (fn == O_CVTS) {
			rf = (float)i;
			r = BS(rf);
		} else {
			rd = (double)i;
			r = BD(rd);
		}
	} else {
		volatile int64_t i = (int64_t)a;
		if (fn == O_CVTS) {
			rf = (float)i;
			r = BS(rf);
		} else {
			rd = (double)i;
			r = BD(rd);
		}
	}
	*fl = hflags();
	fesetround(FE_TONEAREST);
	return r;
}

/* ---- run one instruction in the emulator ---- */
#define FS_R 2
#define FT_R 4
#define FD_R 6

static int srcd(int fmt)
{
	return fmt == F_D || fmt == F_L;
}

static int dstd(int fmt, int fn)
{
	if (fn == O_CVTS || fn == O_ROUNDW || fn == O_TRUNCW || fn == O_CEILW || fn == O_FLOORW || fn == O_CVTW)
		return 0;
	if (fn == O_CVTD || fn == O_CVTL || (fn >= O_ROUNDL && fn <= O_FLOORL))
		return 1;
	return srcd(fmt);
}

static int isint(int fn)
{
	return fn == O_CVTW || fn == O_CVTL || (fn >= O_ROUNDL && fn <= O_FLOORW);
}

/* mem: FP state in the memory block (CU1 = 0) */
static uint64_t emu(int mem, int fmt, int fn, uint64_t a, uint64_t b, int rm, unsigned *fl, unsigned *cause,
                    int *c, int *res)
{
	static struct hctx hc;
	struct hctx *x = &hc;
	uint32_t *fpr;
	uint32_t w = 0x44000000u | (uint32_t)fmt << 21 | FT_R << 16 | FS_R << 11 | FD_R << 6 | (uint32_t)fn;
	uint32_t code = (mem && fmt == F_S) ? R59EMU_EXC_CPU : R59EMU_EXC_RI;
	uint32_t f31;
	int i;
	if (fn >= O_C)
		w &= ~(31u << 6);
	if (fn == O_SQRT || fn == O_ABS || fn == O_MOV || fn == O_NEG || (fn >= O_ROUNDL && fn <= O_CVTL))
		w &= ~(31u << 16);
	h_reset();
	h_code(0x1000, w);
	h_frame(x, 0x1000, 0, code);
	if (mem)
		x->f.status &= ~0x20000000u;
	fpr = mem ? x->fpu.fpr : h_fpr;
	for (i = 0; i < 32; i++)
		fpr[i] = 0xdead0000u + i;
	fpr[FS_R] = (uint32_t)a;
	fpr[FS_R + 1] = srcd(fmt) ? (uint32_t)(a >> 32) : fpr[FS_R + 1];
	fpr[FT_R] = (uint32_t)b;
	fpr[FT_R + 1] = srcd(fmt) ? (uint32_t)(b >> 32) : fpr[FT_R + 1];
	h_fcsr = 0x01000001u; /* the R5900 reads bits 24 and 0 as 1 */
	if (mem)
		x->fpu.fcr31 = (uint32_t)rm;
	else
		x->st.fcr31 = (uint32_t)rm;
	*res = r59emu_handle(&x->f);
	f31 = mem ? x->fpu.fcr31 : x->st.fcr31;
	*fl = (f31 >> 2) & 31;
	*cause = (f31 >> 12) & 63;
	*c = mem ? (x->fpu.fcr31 >> 23) & 1 : (h_fcsr >> 23) & 1;
	/* hardware FCR31: only C and the flags U O Z V (bits 3-6) change */
	if (!mem && (h_fcsr & ~0x00800000u) != (0x01000001u | (f31 & 0x78)))
		*res = 99;
	if (x->f.epc != 0x1004 && *res == 0)
		*res = 98;
	return dstd(fmt, fn) ? ((uint64_t)fpr[FD_R + 1] << 32 | fpr[FD_R]) : fpr[FD_R];
}

static const char *opname(int fn)
{
	static const char *n[] = {"add", "sub", "mul", "div", "sqrt", "abs", "mov", "neg", "round.l", "trunc.l",
	                          "ceil.l", "floor.l", "round.w", "trunc.w", "ceil.w", "floor.w"};
	if (fn < 16)
		return n[fn];
	if (fn == O_CVTS)
		return "cvt.s";
	if (fn == O_CVTD)
		return "cvt.d";
	if (fn == O_CVTW)
		return "cvt.w";
	if (fn == O_CVTL)
		return "cvt.l";
	return "c.cond";
}

static void one(struct tgroup *g, int mem, int fmt, int fn, uint64_t a, uint64_t b, int rm)
{
	unsigned hf, ef, ec;
	int hc = 0, ecnd = 0, res, dn = dstd(fmt, fn);
	uint64_t h = host(fmt, fn, a, b, rm, &hf, &hc);
	uint64_t r = emu(mem, fmt, fn, a, b, rm, &ef, &ec, &ecnd, &res);
	int ok;
	if (fn == O_MOV)
		hf = 0;
	if (isint(fn) && (hf & 16))
		h = dn ? 0x7fffffffffffffffull : 0x7fffffffu; /* MIPS invalid result */
	if (fn >= O_C)
		ok = ecnd == hc;
	else if (!isint(fn) && (dn ? isnan64(h) : isnan32((uint32_t)h)))
		ok = dn ? r == 0x7ff7ffffffffffffull : r == 0x7fbfffffu; /* default NaN */
	else
		ok = r == h;
	ok = ok && res == 0 && ef == hf && ec == (fn == O_MOV ? 0 : hf);
	t_check(g, ok, "%s %s.%c rm%d a=%016llx b=%016llx: emu %016llx fl=%02x cause=%02x c=%d res=%d; host %016llx fl=%02x c=%d",
	        mem ? "mem" : "hw", opname(fn), fmt == F_S ? 's' : fmt == F_D ? 'd' : fmt == F_W ? 'w' : 'l', rm,
	        (unsigned long long)a, (unsigned long long)b, (unsigned long long)r, ef, ec, ecnd, res,
	        (unsigned long long)h, hf, hc);
}

static void run_op(struct tgroup *g, int fmt, int fn)
{
	int i, rm;
	for (i = 0; i < N_PER_OP; i++) {
		uint64_t a, b;
		if (fmt == F_D) {
			a = gen64(isint(fn));
			b = gen64b(a);
		} else if (fmt == F_S) {
			a = gen32();
			b = gen32b((uint32_t)a);
		} else if (fmt == F_W) {
			a = (uint32_t)rnd() >> (rnd() % 32);
			if (rnd() & 1)
				a = (uint32_t)-(int32_t)a;
			b = 0;
		} else {
			a = rnd() >> (rnd() % 64);
			if (rnd() & 1)
				a = -a;
			b = 0;
		}
		for (rm = 0; rm < 4; rm++)
			one(g, (i + rm) & 1, fmt, fn, a, b, rm);
	}
}

int t_fpu(void)
{
	struct tgroup gd = {"fpu-d"}, gs = {"fpu-s"}, gc = {"fpu-cvt"}, gk = {"fpu-cmp"};
	int fn;
	for (fn = O_ADD; fn <= O_NEG; fn++) {
		run_op(&gd, F_D, fn);
		run_op(&gs, F_S, fn);
	}
	for (fn = O_ROUNDL; fn <= O_FLOORW; fn++) {
		run_op(&gc, F_D, fn);
		run_op(&gc, F_S, fn);
	}
	run_op(&gc, F_D, O_CVTS);
	run_op(&gc, F_D, O_CVTW);
	run_op(&gc, F_D, O_CVTL);
	run_op(&gc, F_S, O_CVTD);
	run_op(&gc, F_S, O_CVTW);
	run_op(&gc, F_S, O_CVTL);
	run_op(&gc, F_W, O_CVTS);
	run_op(&gc, F_W, O_CVTD);
	run_op(&gc, F_L, O_CVTS);
	run_op(&gc, F_L, O_CVTD);
	for (fn = O_C; fn < O_C + 16; fn++) {
		run_op(&gk, F_D, fn);
		run_op(&gk, F_S, fn);
	}
	t_report(&gd);
	t_report(&gs);
	t_report(&gc);
	t_report(&gk);
	return 0;
}
