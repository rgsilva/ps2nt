/* r59emu: COP1 with Status.FR = 0, IEEE 754 by SoftFloat, R4000 FCR31 rules. */
#include "r59int.h"
#include "softfloat.h"

#define RS(w) (((w) >> 21) & 31)
#define FT(w) (((w) >> 16) & 31)
#define FS(w) (((w) >> 11) & 31)
#define FD(w) (((w) >> 6) & 31)
#define FN(w) ((w) & 63)

#define FMT_S 16
#define FMT_D 17
#define FMT_W 20
#define FMT_L 21

#define X_I 1
#define X_U 2
#define X_O 4
#define X_Z 8
#define X_V 16
#define CAUSE_ALL 0x3f000u /* cause bits, E included */
#define CAUSE_E 0x20000u

static const uint8_t rmmap[4] = {softfloat_round_near_even, softfloat_round_minMag, softfloat_round_max,
                                 softfloat_round_min};

/* ---- state access: hardware registers (CU1 = 1) or f->fpu (CU1 = 0) ---- */
static uint32_t fget(struct emu *e, unsigned n)
{
	return e->mem ? e->f->fpu->fpr[n] : r59emu_hw_getfpr(n);
}

static void fset(struct emu *e, unsigned n, uint32_t v)
{
	if (e->mem)
		e->f->fpu->fpr[n] = v;
	else
		r59emu_hw_setfpr(n, v);
}

static uint64_t dget(struct emu *e, unsigned n)
{
	return (uint64_t)fget(e, n + 1) << 32 | fget(e, n);
}

static void dset(struct emu *e, unsigned n, uint64_t v)
{
	fset(e, n, (uint32_t)v);
	fset(e, n + 1, (uint32_t)(v >> 32));
}

static uint32_t *fcsr(struct emu *e)
{
	return e->mem ? &e->f->fpu->fcr31 : &e->f->st->fcr31;
}

int r59_fpu_cond(struct emu *e)
{
	uint32_t v = e->mem ? e->f->fpu->fcr31 : r59emu_hw_getfcsr();
	return (v >> 23) & 1;
}

static void setcond(struct emu *e, int c)
{
	uint32_t v = e->mem ? e->f->fpu->fcr31 : r59emu_hw_getfcsr();
	v = c ? (v | FCSR_C) : (v & ~FCSR_C);
	if (e->mem)
		e->f->fpu->fcr31 = v;
	else
		r59emu_hw_setfcsr(v);
}

/* Sticky flags U O Z V in the hardware FCR31: same bits (3-6) on the R4000 and the R5900, so
 * native CFC1 sees them. The inexact flag has no place there. x = softfloat_exceptionFlags. */
static void hwflags(struct emu *e, unsigned x)
{
	x = (x & (X_U | X_O | X_Z | X_V)) << 2;
	if (x && !e->mem)
		r59emu_hw_setfcsr(r59emu_hw_getfcsr() | x);
}

/* ---- LWC1 LDC1 SWC1 SDC1 (LDC1/SDC1: FR = 0 pair, bit 0 of the register not used) ---- */
int r59_fpu_ldst(struct emu *e, uint32_t w)
{
	uint32_t va = (uint32_t)(getr(e, RS(w)) + (uint64_t)(int64_t)(int16_t)w);
	unsigned ft = FT(w);
	uint64_t v;
	int r;
	switch (w >> 26) {
	case 0x31: /* LWC1 */
		r = r59_load(e, va, 4, &v);
		if (r)
			return r;
		fset(e, ft, (uint32_t)v);
		return OK;
	case 0x35: /* LDC1 */
		r = r59_load(e, va, 8, &v);
		if (r)
			return r;
		dset(e, ft & ~1u, v);
		return OK;
	case 0x39: /* SWC1 */
		return r59_store(e, va, 4, fget(e, ft));
	default: /* SDC1 */
		return r59_store(e, va, 8, dget(e, ft & ~1u));
	}
}

/* ---- value classes ---- */
static int isnan_(uint64_t v, int d)
{
	return d ? ((v >> 52) & 0x7ff) == 0x7ff && (v << 12) : ((v >> 23) & 0xff) == 0xff && (v & 0x7fffff);
}

/* legacy MIPS: top fraction bit set = signaling */
static int issnan(uint64_t v, int d)
{
	return d ? (v & 0x7ff8000000000000ull) == 0x7ff8000000000000ull : (v & 0x7fc00000u) == 0x7fc00000u;
}

static int isden(uint64_t v, int d)
{
	return d ? !((v >> 52) & 0x7ff) && (v << 12) : !((v >> 23) & 0xff) && (v & 0x7fffff);
}

static uint64_t signbit_(int d)
{
	return d ? 0x8000000000000000ull : 0x80000000u;
}

static uint64_t defnan(int d)
{
	return d ? 0x7ff7ffffffffffffull : 0x7fbfffffu;
}

/* c.cond.fmt: bit 0 unordered, bit 1 equal, bit 2 less, bit 3 signal on any NaN */
static int fcmp(uint64_t a, uint64_t b, int d, unsigned cond, unsigned *x)
{
	uint64_t sb = signbit_(d), ma = a & ~sb, mb = b & ~sb;
	int eq, lt;
	if (isnan_(a, d) || isnan_(b, d)) {
		if ((cond & 8) || (isnan_(a, d) && issnan(a, d)) || (isnan_(b, d) && issnan(b, d)))
			*x |= X_V;
		return cond & 1;
	}
	eq = a == b || (ma == 0 && mb == 0);
	if (eq)
		lt = 0;
	else if ((a ^ b) & sb)
		lt = (a & sb) != 0;
	else if (a & sb)
		lt = ma > mb;
	else
		lt = ma < mb;
	return ((cond & 2) && eq) || ((cond & 4) && lt);
}

static inline float32_t F32(uint64_t v)
{
	float32_t r;
	r.v = (uint32_t)v;
	return r;
}

static inline float64_t F64(uint64_t v)
{
	float64_t r;
	r.v = v;
	return r;
}

/* rounding mode of round/trunc/ceil/floor (fn 8..15) */
static uint_fast8_t rmfix(unsigned fn)
{
	static const uint8_t m[4] = {softfloat_round_near_even, softfloat_round_minMag, softfloat_round_max,
	                             softfloat_round_min};
	return m[fn & 3];
}

enum { K_FLOAT, K_INT, K_COND, K_MOVE };

/* S D W L arithmetic, conversions, compares */
static int arith(struct emu *e, uint32_t w)
{
	unsigned fmt = RS(w), ft = FT(w), fs = FS(w), fd = FD(w), fn = FN(w), x;
	int sd = fmt == FMT_D || fmt == FMT_L; /* 64-bit source */
	int fl = fmt == FMT_S || fmt == FMT_D; /* float source */
	int dd = sd, kind = K_FLOAT, c = 0;
	uint32_t *pf = fcsr(e), f31 = *pf;
	uint64_t a, b = 0, r = 0;
	uint_fast8_t rm = rmmap[f31 & 3];

	if (sd && (fs & 1))
		return r59_bad(e);
	a = sd ? dget(e, fs) : fget(e, fs);
	softfloat_roundingMode = rm;
	softfloat_exceptionFlags = 0;

	if (fn <= 3) {
		if (!fl || (sd && (ft & 1)))
			return r59_bad(e);
		b = sd ? dget(e, ft) : fget(e, ft);
		switch (fn) {
		case 0: r = sd ? f64_add(F64(a), F64(b)).v : f32_add(F32(a), F32(b)).v; break;
		case 1: r = sd ? f64_sub(F64(a), F64(b)).v : f32_sub(F32(a), F32(b)).v; break;
		case 2: r = sd ? f64_mul(F64(a), F64(b)).v : f32_mul(F32(a), F32(b)).v; break;
		default: r = sd ? f64_div(F64(a), F64(b)).v : f32_div(F32(a), F32(b)).v; break;
		}
	} else if (fn <= 15) {
		if (!fl || ft)
			return r59_bad(e);
		switch (fn) {
		case 4: r = sd ? f64_sqrt(F64(a)).v : f32_sqrt(F32(a)).v; break;
		case 5: /* ABS: arithmetic, a signaling NaN gives invalid */
		case 7: /* NEG */
			if (isnan_(a, sd)) {
				if (issnan(a, sd)) {
					softfloat_exceptionFlags |= X_V;
					r = defnan(sd);
				} else
					r = a;
			} else
				r = fn == 5 ? a & ~signbit_(sd) : a ^ signbit_(sd);
			break;
		case 6: /* MOV */
			r = a;
			kind = K_MOVE;
			break;
		default: { /* 8..11 round/trunc/ceil/floor.l, 12..15 .w */
			uint_fast8_t m = rmfix(fn);
			kind = K_INT;
			if (fn < 12) {
				dd = 1;
				r = (uint64_t)(sd ? f64_to_i64(F64(a), m, 1) : f32_to_i64(F32(a), m, 1));
			} else {
				dd = 0;
				r = (uint32_t)(sd ? f64_to_i32(F64(a), m, 1) : f32_to_i32(F32(a), m, 1));
			}
			break;
		}
		}
	} else if (fn == 32) { /* CVT.S */
		dd = 0;
		switch (fmt) {
		case FMT_D: r = f64_to_f32(F64(a)).v; break;
		case FMT_W: r = i32_to_f32((int32_t)a).v; break;
		case FMT_L: r = i64_to_f32((int64_t)a).v; break;
		default: return r59_bad(e);
		}
	} else if (fn == 33) { /* CVT.D */
		dd = 1;
		switch (fmt) {
		case FMT_S: r = f32_to_f64(F32(a)).v; break;
		case FMT_W: r = i32_to_f64((int32_t)a).v; break;
		case FMT_L: r = i64_to_f64((int64_t)a).v; break;
		default: return r59_bad(e);
		}
	} else if (fn == 36 || fn == 37) { /* CVT.W, CVT.L */
		if (!fl)
			return r59_bad(e);
		kind = K_INT;
		dd = fn == 37;
		if (dd)
			r = (uint64_t)(sd ? f64_to_i64(F64(a), rm, 1) : f32_to_i64(F32(a), rm, 1));
		else
			r = (uint32_t)(sd ? f64_to_i32(F64(a), rm, 1) : f32_to_i32(F32(a), rm, 1));
	} else if (fn >= 48) { /* C.cond */
		if (!fl || fd || (sd && (ft & 1)))
			return r59_bad(e);
		b = sd ? dget(e, ft) : fget(e, ft);
		kind = K_COND;
		x = 0;
		c = fcmp(a, b, sd, fn & 15, &x);
		softfloat_exceptionFlags |= x;
	} else
		return r59_bad(e);

	if (kind != K_COND && dd && (fd & 1))
		return r59_bad(e);
	if (kind == K_MOVE) {
		if (dd)
			dset(e, fd, r);
		else
			fset(e, fd, (uint32_t)r);
		return OK;
	}

	x = softfloat_exceptionFlags & 0x1f;
	if (kind == K_FLOAT && isden(r, dd)) {
		if (f31 & FCSR_FS) {
			r &= signbit_(dd);
			x |= X_U | X_I;
		} else if (f31 & (X_U << 7))
			x |= X_U; /* underflow trap: tiny, also when exact */
	}
	f31 = (f31 & ~CAUSE_ALL) | (x << 12);
	if (x & (f31 >> 7) & 0x1f) {
		*pf = f31;
		return r59_raise(e, R59EMU_EXC_FPE, 0, 0);
	}
	*pf = f31 | (x << 2);
	hwflags(e, x);
	if (kind == K_COND)
		setcond(e, c);
	else if (dd)
		dset(e, fd, r);
	else
		fset(e, fd, (uint32_t)r);
	return OK;
}

/* ---- MFC1 DMFC1 CFC1 MTC1 DMTC1 CTC1 and the arithmetic formats ---- */
int r59_fpu(struct emu *e, uint32_t w)
{
	unsigned rt = FT(w), fs = FS(w);
	uint32_t v, *pf;
	switch (RS(w)) {
	case 0: /* MFC1 */
		if (w & 0x7ff)
			return r59_bad(e);
		setr(e, rt, sx32(fget(e, fs)));
		return OK;
	case 1: /* DMFC1 */
		if ((w & 0x7ff) || r59_no64(e))
			return r59_bad(e);
		setr(e, rt, dget(e, fs & ~1u));
		return OK;
	case 2: /* CFC1 */
		if (w & 0x7ff)
			return r59_bad(e);
		if (fs == 0)
			v = e->mem ? e->f->fpu->fcr0 : 0;
		else if (fs == 31)
			v = e->mem ? e->f->fpu->fcr31
			           : (e->f->st->fcr31 & ~FCSR_C) | (r59emu_hw_getfcsr() & FCSR_C);
		else
			return r59_bad(e);
		setr(e, rt, sx32(v));
		return OK;
	case 4: /* MTC1 */
		if (w & 0x7ff)
			return r59_bad(e);
		fset(e, fs, (uint32_t)getr(e, rt));
		return OK;
	case 5: /* DMTC1 */
		if ((w & 0x7ff) || r59_no64(e))
			return r59_bad(e);
		dset(e, fs & ~1u, getr(e, rt));
		return OK;
	case 6: /* CTC1: FCR0 is read-only. A cause bit with its enable set (or E) raises FPE. */
		if (w & 0x7ff)
			return r59_bad(e);
		if (fs == 0)
			return OK;
		if (fs != 31)
			return r59_bad(e);
		v = (uint32_t)getr(e, rt) & FCSR_MASK;
		pf = fcsr(e);
		if (e->mem)
			*pf = v;
		else {
			*pf = v & ~FCSR_C;
			setcond(e, (v & FCSR_C) != 0);
		}
		if ((v & CAUSE_E) || ((v >> 12) & (v >> 7) & 0x1f))
			return r59_raise(e, R59EMU_EXC_FPE, 0, 0);
		return OK;
	case FMT_S:
	case FMT_D:
	case FMT_W:
	case FMT_L:
		return arith(e, w);
	}
	return r59_bad(e);
}
