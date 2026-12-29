/* r59emu: decode, branches, LL/SC, DMULT/DDIV. */
#include "r59int.h"

#if defined(__mips__)
_Static_assert(__builtin_offsetof(struct r59emu_frame, hi) == R59EMU_F_HI, "F_HI");
_Static_assert(__builtin_offsetof(struct r59emu_frame, epc) == R59EMU_F_EPC, "F_EPC");
_Static_assert(__builtin_offsetof(struct r59emu_frame, result) == R59EMU_F_RESULT, "F_RESULT");
_Static_assert(__builtin_offsetof(struct r59emu_frame, insn) == R59EMU_F_INSN, "F_INSN");
_Static_assert(__builtin_offsetof(struct r59emu_frame, pre) == R59EMU_F_PRE, "F_PRE");
_Static_assert(__builtin_offsetof(struct r59emu_frame, st) == R59EMU_F_ST, "F_ST");
_Static_assert(sizeof(struct r59emu_frame) == R59EMU_F_SIZE, "F_SIZE");
_Static_assert(__builtin_offsetof(struct r59emu_state, stats) == R59EMU_ST_STATS, "ST_STATS");
_Static_assert(__builtin_offsetof(struct r59emu_state, fcr31) == R59EMU_ST_FCR31, "ST_FCR31");
_Static_assert(__builtin_offsetof(struct r59emu_stats, weight) == R59EMU_STATS_WEIGHT, "STATS_WEIGHT");
#endif

#define OP(w) ((w) >> 26)
#define RS(w) (((w) >> 21) & 31)
#define RT(w) (((w) >> 16) & 31)
#define RD(w) (((w) >> 11) & 31)
#define SA(w) (((w) >> 6) & 31)
#define FN(w) ((w) & 63)
#define IMM(w) ((uint64_t)(int64_t)(int16_t)(w))

int r59_raise(struct emu *e, uint32_t code, uint32_t badv, uint32_t flags)
{
	e->f->raise_code = code;
	e->f->raise_badvaddr = badv;
	e->f->raise_flags |= flags;
	return R59EMU_RAISE;
}

/* Not an instruction we know. After a CpU trap the OS must see RI. */
int r59_bad(struct emu *e)
{
	if (e->code == R59EMU_EXC_RI)
		return R59EMU_NOTMINE;
	return r59_raise(e, R59EMU_EXC_RI, 0, 0);
}

/* 64-bit op: R4000 with UX = 0 gives RI in user mode. */
int r59_no64(struct emu *e)
{
	return e->user && !(e->f->st->opts & R59EMU_OPT_USER64);
}

static int hookerr(struct emu *e, int r, uint32_t va)
{
	return r59_raise(e, (uint32_t)r & 0xff, va, (r & R59EMU_HOOK_REFILL) ? R59EMU_RF_REFILL : 0);
}

static int check(struct emu *e, uint32_t va, unsigned size, int store)
{
	if ((va & (size - 1)) || (e->user && (va & 0x80000000u)))
		return r59_raise(e, store ? R59EMU_EXC_ADES : R59EMU_EXC_ADEL, va, 0);
	return OK;
}

int r59_load(struct emu *e, uint32_t va, unsigned size, uint64_t *v)
{
	int r = check(e, va, size, 0);
	if (r)
		return r;
	r = r59emu_load(e->f, va, size, v);
	return r ? hookerr(e, r, va) : OK;
}

int r59_store(struct emu *e, uint32_t va, unsigned size, uint64_t v)
{
	int r = check(e, va, size, 1);
	if (r)
		return r;
	r = r59emu_store(e->f, va, size, v);
	return r ? hookerr(e, r, va) : OK;
}

static inline uint32_t ea(struct emu *e, uint32_t w)
{
	return (uint32_t)(getr(e, RS(w)) + IMM(w));
}

/* ---- 64-bit multiply and divide, no 64x64 hardware ops ---- */
static inline uint64_t mulu32(uint32_t a, uint32_t b)
{
	return (uint64_t)a * b;
}

static void mulu64(uint64_t a, uint64_t b, uint64_t *hi, uint64_t *lo)
{
	uint32_t a0 = (uint32_t)a, a1 = (uint32_t)(a >> 32), b0 = (uint32_t)b, b1 = (uint32_t)(b >> 32);
	uint64_t p00 = mulu32(a0, b0), p01 = mulu32(a0, b1), p10 = mulu32(a1, b0), p11 = mulu32(a1, b1);
	uint64_t mid = (p00 >> 32) + (uint32_t)p01 + (uint32_t)p10;
	*lo = (mid << 32) | (uint32_t)p00;
	*hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
}

static uint64_t divu64(uint64_t n, uint64_t d, uint64_t *rem)
{
	uint64_t q = 0, r = 0;
	int i = 63;
	if (d > n) {
		*rem = n;
		return 0;
	}
	while (i > 0 && !(n >> i))
		i--;
	for (; i >= 0; i--) {
		r = (r << 1) | ((n >> i) & 1);
		if (r >= d) {
			r -= d;
			q |= (uint64_t)1 << i;
		}
	}
	*rem = r;
	return q;
}

/* Divide by zero is undefined on the R4000. Here: LO = all ones (DDIV: -1 or +1 by sign of
   the dividend, as a restoring divider gives), HI = dividend. */
static void muldiv(struct emu *e, uint32_t w)
{
	uint64_t a = getr(e, RS(w)), b = getr(e, RT(w)), hi, lo;
	switch (FN(w)) {
	case 0x1c: /* DMULT */
		mulu64(a, b, &hi, &lo);
		if ((int64_t)a < 0)
			hi -= b;
		if ((int64_t)b < 0)
			hi -= a;
		break;
	case 0x1d: /* DMULTU */
		mulu64(a, b, &hi, &lo);
		break;
	case 0x1e: /* DDIV */
		if (b == 0) {
			lo = (int64_t)a < 0 ? 1 : ~(uint64_t)0;
			hi = a;
		} else if (a == (uint64_t)1 << 63 && b == ~(uint64_t)0) {
			lo = a;
			hi = 0;
		} else {
			uint64_t ua = (int64_t)a < 0 ? -a : a, ub = (int64_t)b < 0 ? -b : b;
			lo = divu64(ua, ub, &hi);
			if (((a ^ b) >> 63) & 1)
				lo = -lo;
			if ((int64_t)a < 0)
				hi = -hi;
		}
		break;
	default: /* DDIVU */
		if (b == 0) {
			lo = ~(uint64_t)0;
			hi = a;
		} else
			lo = divu64(a, b, &hi);
		break;
	}
	e->f->hi = hi;
	e->f->lo = lo;
}

/* ---- branches ---- */
/* Decodes the branch b at pc. Returns 0 if b is not a branch we know. */
static int branch(struct emu *e, uint32_t b, uint32_t pc, uint32_t *target, int *taken, int *likely, int *link)
{
	int64_t s = (int64_t)getr(e, RS(b)), t = (int64_t)getr(e, RT(b));
	uint32_t rel = pc + 4 + ((uint32_t)IMM(b) << 2);
	*likely = 0;
	*link = 0;
	*target = rel;
	switch (OP(b)) {
	case 0x00:
		if (FN(b) == 0x08 || FN(b) == 0x09) { /* JR, JALR */
			*target = (uint32_t)s;
			*taken = 1;
			if (FN(b) == 0x09)
				*link = RD(b);
			return 1;
		}
		return 0;
	case 0x01:
		switch (RT(b)) {
		case 0x00: *taken = s < 0; return 1;                          /* BLTZ */
		case 0x01: *taken = s >= 0; return 1;                         /* BGEZ */
		case 0x02: *taken = s < 0; *likely = 1; return 1;             /* BLTZL */
		case 0x03: *taken = s >= 0; *likely = 1; return 1;            /* BGEZL */
		case 0x10: *taken = s < 0; *link = 31; return 1;              /* BLTZAL */
		case 0x11: *taken = s >= 0; *link = 31; return 1;             /* BGEZAL */
		case 0x12: *taken = s < 0; *likely = 1; *link = 31; return 1; /* BLTZALL */
		case 0x13: *taken = s >= 0; *likely = 1; *link = 31; return 1;/* BGEZALL */
		}
		return 0;
	case 0x02:
	case 0x03: /* J, JAL */
		*target = ((pc + 4) & 0xf0000000u) | ((b & 0x03ffffffu) << 2);
		*taken = 1;
		if (OP(b) == 0x03)
			*link = 31;
		return 1;
	case 0x04: *taken = s == t; return 1;              /* BEQ */
	case 0x05: *taken = s != t; return 1;              /* BNE */
	case 0x06: *taken = s <= 0; return 1;              /* BLEZ */
	case 0x07: *taken = s > 0; return 1;               /* BGTZ */
	case 0x14: *taken = s == t; *likely = 1; return 1; /* BEQL */
	case 0x15: *taken = s != t; *likely = 1; return 1; /* BNEL */
	case 0x16: *taken = s <= 0; *likely = 1; return 1; /* BLEZL */
	case 0x17: *taken = s > 0; *likely = 1; return 1;  /* BGTZL */
	case 0x11: /* BC1F, BC1T, BC1FL, BC1TL; R4000 has only condition 0 */
		if (RS(b) != 8 || (b & 0x001c0000u))
			return 0;
		if (e->mem && !e->f->fpu)
			return 0;
		*taken = r59_fpu_cond(e) == (int)((b >> 16) & 1);
		*likely = (b >> 17) & 1;
		return 1;
	}
	return 0;
}

/* ---- integer subset, used only for the delay slot of a trapped BC1x ---- */
static int intop(struct emu *e, uint32_t w)
{
	struct r59emu_frame *f = e->f;
	uint64_t s = getr(e, RS(w)), t = getr(e, RT(w)), v, r = 0;
	uint32_t sa = SA(w);
	int is64 = 0, dst;
	switch (OP(w)) {
	case 0x00:
		dst = RD(w);
		switch (FN(w)) {
		case 0x00: v = sx32((uint32_t)t << sa); break;
		case 0x02: v = sx32((uint32_t)t >> sa); break;
		case 0x03: v = sx32((uint32_t)((int32_t)t >> sa)); break;
		case 0x04: v = sx32((uint32_t)t << (s & 31)); break;
		case 0x06: v = sx32((uint32_t)t >> (s & 31)); break;
		case 0x07: v = sx32((uint32_t)((int32_t)t >> (s & 31))); break;
		case 0x0a: if (t) return OK; v = s; break; /* MOVZ */
		case 0x0b: if (!t) return OK; v = s; break; /* MOVN */
		case 0x10: v = f->hi; break;
		case 0x11: f->hi = s; return OK;
		case 0x12: v = f->lo; break;
		case 0x13: f->lo = s; return OK;
		case 0x14: is64 = 1; v = t << (s & 63); break;
		case 0x16: is64 = 1; v = t >> (s & 63); break;
		case 0x17: is64 = 1; v = (uint64_t)((int64_t)t >> (s & 63)); break;
		case 0x18: /* MULT */
		case 0x19: /* MULTU */
			if (dst)
				return R59EMU_NOTMINE;
			if (FN(w) == 0x18)
				v = (uint64_t)((int64_t)(int32_t)s * (int64_t)(int32_t)t);
			else
				v = mulu32((uint32_t)s, (uint32_t)t);
			f->lo = sx32((uint32_t)v);
			f->hi = sx32((uint32_t)(v >> 32));
			return OK;
		case 0x20: /* ADD */
			v = (uint64_t)(int64_t)((int32_t)s + (int64_t)(int32_t)t);
			if (v != sx32((uint32_t)v))
				return r59_raise(e, R59EMU_EXC_OV, 0, 0);
			break;
		case 0x21: v = sx32((uint32_t)(s + t)); break;
		case 0x22: /* SUB */
			v = (uint64_t)(int64_t)((int32_t)s - (int64_t)(int32_t)t);
			if (v != sx32((uint32_t)v))
				return r59_raise(e, R59EMU_EXC_OV, 0, 0);
			break;
		case 0x23: v = sx32((uint32_t)(s - t)); break;
		case 0x24: v = s & t; break;
		case 0x25: v = s | t; break;
		case 0x26: v = s ^ t; break;
		case 0x27: v = ~(s | t); break;
		case 0x2a: v = (int64_t)s < (int64_t)t; break;
		case 0x2b: v = s < t; break;
		case 0x2c: /* DADD */
			is64 = 1;
			v = s + t;
			if ((~(s ^ t) & (s ^ v)) >> 63)
				return r59_no64(e) ? R59EMU_NOTMINE : r59_raise(e, R59EMU_EXC_OV, 0, 0);
			break;
		case 0x2d: is64 = 1; v = s + t; break;
		case 0x2e: /* DSUB */
			is64 = 1;
			v = s - t;
			if (((s ^ t) & (s ^ v)) >> 63)
				return r59_no64(e) ? R59EMU_NOTMINE : r59_raise(e, R59EMU_EXC_OV, 0, 0);
			break;
		case 0x2f: is64 = 1; v = s - t; break;
		case 0x38: is64 = 1; v = t << sa; break;
		case 0x3a: is64 = 1; v = t >> sa; break;
		case 0x3b: is64 = 1; v = (uint64_t)((int64_t)t >> sa); break;
		case 0x3c: is64 = 1; v = t << (sa + 32); break;
		case 0x3e: is64 = 1; v = t >> (sa + 32); break;
		case 0x3f: is64 = 1; v = (uint64_t)((int64_t)t >> (sa + 32)); break;
		default: return R59EMU_NOTMINE;
		}
		break;
	case 0x08: /* ADDI */
		dst = RT(w);
		v = (uint64_t)(int64_t)((int32_t)s + (int64_t)(int16_t)w);
		if (v != sx32((uint32_t)v))
			return r59_raise(e, R59EMU_EXC_OV, 0, 0);
		break;
	case 0x09: dst = RT(w); v = sx32((uint32_t)(s + IMM(w))); break;
	case 0x0a: dst = RT(w); v = (int64_t)s < (int64_t)IMM(w); break;
	case 0x0b: dst = RT(w); v = s < IMM(w); break;
	case 0x0c: dst = RT(w); v = s & (w & 0xffff); break;
	case 0x0d: dst = RT(w); v = s | (w & 0xffff); break;
	case 0x0e: dst = RT(w); v = s ^ (w & 0xffff); break;
	case 0x0f: dst = RT(w); v = sx32(w << 16); break;
	case 0x18: /* DADDI */
		is64 = 1;
		dst = RT(w);
		v = s + IMM(w);
		if ((~(s ^ IMM(w)) & (s ^ v)) >> 63)
			return r59_no64(e) ? R59EMU_NOTMINE : r59_raise(e, R59EMU_EXC_OV, 0, 0);
		break;
	case 0x19: is64 = 1; dst = RT(w); v = s + IMM(w); break;
	case 0x20: case 0x21: case 0x23: case 0x24: case 0x25: case 0x27: case 0x37: {
		static const unsigned char sz[8] = {1, 2, 0, 4, 1, 2, 0, 4};
		unsigned n = OP(w) == 0x37 ? 8 : sz[OP(w) & 7];
		int rr;
		if (n == 8 && r59_no64(e))
			return R59EMU_NOTMINE;
		rr = r59_load(e, ea(e, w), n, &r);
		if (rr)
			return rr;
		dst = RT(w);
		switch (OP(w)) {
		case 0x20: v = (uint64_t)(int64_t)(int8_t)r; break;
		case 0x21: v = (uint64_t)(int64_t)(int16_t)r; break;
		case 0x23: v = sx32((uint32_t)r); break;
		default: v = r; break;
		}
		setr(e, dst, v);
		return OK;
	}
	case 0x28: return r59_store(e, ea(e, w), 1, t & 0xff);
	case 0x29: return r59_store(e, ea(e, w), 2, t & 0xffff);
	case 0x2b: return r59_store(e, ea(e, w), 4, (uint32_t)t);
	case 0x3f:
		if (r59_no64(e))
			return R59EMU_NOTMINE;
		return r59_store(e, ea(e, w), 8, t);
	default:
		return R59EMU_NOTMINE;
	}
	if (is64 && r59_no64(e))
		return R59EMU_NOTMINE;
	setr(e, dst, v);
	return OK;
}

/* ---- one instruction ---- */
enum { CLS_NONE, CLS_INT, CLS_FP };

static int cls(uint32_t w)
{
	switch (OP(w)) {
	case 0x30: case 0x34: case 0x38: case 0x3c: /* LL LLD SC SCD */
		return CLS_INT;
	case 0x00:
		return (FN(w) >= 0x1c && RD(w) == 0 && SA(w) == 0) ? CLS_INT : CLS_NONE; /* DMULT.. DDIVU */
	case 0x11: case 0x31: case 0x35: case 0x39: case 0x3d: /* COP1 LWC1 LDC1 SWC1 SDC1 */
		return CLS_FP;
	}
	return CLS_NONE;
}

static int exec(struct emu *e, uint32_t w, uint32_t pc, uint32_t *npc, int ds);

/* LL, SC, LLD, SCD (uniprocessor) and DMULT..DDIVU */
static int intemu(struct emu *e, uint32_t w)
{
	struct r59emu_state *st = e->f->st;
	uint64_t v;
	int r;
	switch (OP(w)) {
	case 0x30: /* LL */
	case 0x34: /* LLD */
		if (OP(w) == 0x34 && r59_no64(e))
			return R59EMU_NOTMINE;
		r = r59_load(e, ea(e, w), OP(w) == 0x30 ? 4 : 8, &v);
		if (r)
			return r;
		setr(e, RT(w), OP(w) == 0x30 ? sx32((uint32_t)v) : v);
		st->llbit = 1;
		return OK;
	case 0x38: /* SC */
	case 0x3c: /* SCD */
		if (OP(w) == 0x3c && r59_no64(e))
			return R59EMU_NOTMINE;
		if (st->llbit) {
			r = r59_store(e, ea(e, w), OP(w) == 0x38 ? 4 : 8,
			              OP(w) == 0x38 ? (uint32_t)getr(e, RT(w)) : getr(e, RT(w)));
			if (r)
				return r;
		} else {
			r = check(e, ea(e, w), OP(w) == 0x38 ? 4 : 8, 1);
			if (r)
				return r;
		}
		setr(e, RT(w), st->llbit);
		st->llbit = 0;
		return OK;
	}
	if (r59_no64(e))
		return R59EMU_NOTMINE;
	muldiv(e, w);
	return OK;
}

/* Trapped BC1x (FP state in memory, CU1 = 0): the branch and its delay slot. */
static int bc1(struct emu *e, uint32_t w, uint32_t pc, uint32_t *npc)
{
	uint32_t target, d;
	int taken, likely, link, r;
	if (!branch(e, w, pc, &target, &taken, &likely, &link))
		return r59_bad(e);
	if (!taken) {
		*npc = likely ? pc + 8 : pc + 4; /* the delay slot runs natively */
		return OK;
	}
	if (r59emu_fetch(e->f, pc + 4, &d))
		return R59EMU_NOTMINE;
	if (d) {
		uint32_t dummy;
		r = exec(e, d, pc + 4, &dummy, 2);
		if (r) {
			if (r == R59EMU_RAISE)
				e->f->raise_flags |= R59EMU_RF_BD;
			return r;
		}
	}
	*npc = target;
	return OK;
}

/* ds: 0 = trapped instruction, 1 = delay slot of a native branch, 2 = delay slot of a trapped BC1x */
static int exec(struct emu *e, uint32_t w, uint32_t pc, uint32_t *npc, int ds)
{
	int c = cls(w);
	*npc = pc + 4;
	if (c == CLS_NONE) {
		if (ds == 2)
			return intop(e, w);
		return R59EMU_NOTMINE;
	}
	if (c == CLS_INT) {
		if (!ds && e->code != R59EMU_EXC_RI)
			return R59EMU_NOTMINE;
		return intemu(e, w);
	}
	if (e->mem && !e->f->fpu)
		return r59_raise(e, R59EMU_EXC_CPU, 0, 0);
	if (OP(w) != 0x11)
		return r59_fpu_ldst(e, w);
	if (RS(w) == 8) {
		if (ds)
			return r59_bad(e);
		return bc1(e, w, pc, npc);
	}
	return r59_fpu(e, w);
}

static uint32_t stat_class(uint32_t w)
{
	uint32_t op = OP(w), fmt = RS(w), fn = FN(w);
	switch (op) {
	case 0x30: case 0x34: case 0x38: case 0x3c:
		return R59EMU_C_LLSC;
	case 0x00:
		return R59EMU_C_MULDIV;
	case 0x35: case 0x3d:
		return R59EMU_C_LDSD;
	case 0x31: case 0x39:
		return R59EMU_C_SINGLE;
	case 0x11:
		if (fmt == 1 || fmt == 5)
			return R59EMU_C_DMOVE;
		if (fmt == 8)
			return R59EMU_C_BC1;
		if (fmt < 16)
			return R59EMU_C_SINGLE;
		if (fn >= 0x0c && fn <= 0x0f)
			return R59EMU_C_CVT;
		if (fn >= 0x20 && fn <= 0x25)
			return R59EMU_C_CVT;
		if (fmt == 17) {
			if (fn <= 3)
				return R59EMU_C_DARITH;
			if (fn >= 0x30)
				return R59EMU_C_CMP;
			if (fn <= 7)
				return R59EMU_C_DOTHER;
		}
		if (fmt == 16 || fmt == 20)
			return R59EMU_C_SINGLE;
		return R59EMU_C_CVT;
	}
	return R59EMU_C_OTHER;
}

static void stat_count(struct r59emu_stats *s, const struct r59emu_frame *f, uint32_t pc, int r, int user)
{
	uint32_t h, i, k, weight = s->weight ? s->weight : !s->sampled;
	s->weight = 0;
	s->full++;
	if (r == R59EMU_NOTMINE) {
		k = ++s->notmine & 7;
		s->nm_pc[k] = pc;
		s->nm_insn[k] = f->insn;
		s->nm_cause[k] = f->cause;
		return;
	}
	if (r == R59EMU_RAISE) {
		s->raise++;
		return;
	}
	s->cls[user ? 1 : 0][stat_class(f->insn)]++;
	if (f->cause & CAUSE_BD)
		s->slot++;
	if (!weight)
		return;
	h = ((pc >> 2) * 2654435761u) >> 24;
	for (k = 0; k < 8; k++) {
		i = (h + k) & (R59EMU_PCSLOTS - 1);
		if ((s->pc_va[i] == pc && s->pc_w[i] == f->insn) || !s->pc_va[i]) {
			s->pc_va[i] = pc;
			s->pc_w[i] = f->insn;
			s->pc_n[i] += weight;
			return;
		}
	}
	s->pc_lost += weight;
}

int r59emu_handle(struct r59emu_frame *f)
{
	struct emu e;
	uint32_t pc = f->epc, w, b, npc, target;
	int r, taken, likely, link = 0;
	uint64_t oldlink = 0;

	e.f = f;
	e.code = (f->cause >> 2) & 31;
	e.mem = !(f->status & ST_CU1);
	e.user = (f->status & (ST_KSU | ST_ERL)) == 0x10;
	f->raise_code = 0;
	f->raise_badvaddr = 0;
	f->raise_flags = 0;
	f->insn = 0;
	r = R59EMU_NOTMINE;
	if (e.code == R59EMU_EXC_CPU) {
		if (((f->cause >> 28) & 3) != 1 || !e.mem || !f->fpu)
			goto out;
	} else if (e.code != R59EMU_EXC_RI)
		goto out;

	if (!(f->cause & CAUSE_BD)) {
		w = f->pre;
		if (!w && r59emu_fetch(f, pc, &w))
			goto out;
		f->insn = w;
		r = exec(&e, w, pc, &npc, 0);
		if (r == OK)
			f->epc = npc;
		goto out;
	}

	/* Delay slot: the branch at EPC did not complete. Evaluate it with the registers as they
	   are now, write its link register, run the slot, then go to the target or EPC + 8.
	   A branch-likely that is not taken skips its slot, so only the taken case gets here. */
	if (r59emu_fetch(f, pc, &b) || r59emu_fetch(f, pc + 4, &w))
		goto out;
	f->insn = w;
	if (cls(w) == CLS_NONE || !branch(&e, b, pc, &target, &taken, &likely, &link))
		goto out;
	if (link) {
		oldlink = f->gpr[link][0];
		f->gpr[link][0] = sx32(pc + 8);
	}
	r = exec(&e, w, pc + 4, &npc, 1);
	if (r != OK) {
		if (link)
			f->gpr[link][0] = oldlink;
		goto out;
	}
	f->epc = taken ? target : pc + 8;
out:
	if (r == OK)
		f->st->count++;
	if (f->st->stats && (e.code == R59EMU_EXC_RI || e.code == R59EMU_EXC_CPU))
		stat_count(f->st->stats, f, pc, r, e.user);
	f->result = (uint32_t)r;
	return r;
}
