/* Loop code generator, NT loop extract table and a small MIPS simulator. */
#include "loopgen.h"
#include "ntcode.h"
#include <stdint.h>
#include <string.h>

#define AT 1
#define V0 2
#define V1 3
#define A0 4
#define A1 5
#define A2 6
#define A3 7
#define T0 8
#define T1 9
#define T2 10
#define T3 11
#define T4 12
#define T5 13
#define T6 14
#define T7 15
#define S0 16
#define S1 17
#define S2 18
#define S3 19
#define S4 20
#define S5 21
#define S6 22
#define S7 23
#define T8 24
#define W WIN_VA

const char *const k_name[K_NUM] = {"bne", "bnez", "beq", "bgtz", "bltz", "bgez", "bnel", "bnezl", "beql"};
const char *const s_name[S_NUM] = {"nop", "upd", "load", "store", "unrel"};

#define EI(op, rs, rt, imm) (((u32)(op) << 26) | ((u32)(rs) << 21) | ((u32)(rt) << 16) | ((u32)(imm)&0xffff))
#define ADDIU(rt, rs, i) EI(9, rs, rt, i)
#define SLTIU(rt, rs, i) EI(0xb, rs, rt, i)
#define LW(rt, off, b) EI(0x23, b, rt, off)
#define SW(rt, off, b) EI(0x2b, b, rt, off)
#define NOP 0u
#define JR_RA 0x03e00008u

enum { F_NE, F_NEZ, F_EQ, F_GTZ, F_LTZ, F_GEZ };
static const int k_form[K_NUM] = {F_NE, F_NEZ, F_EQ, F_GTZ, F_LTZ, F_GEZ, F_NE, F_NEZ, F_EQ};

int sc_valid(int L, int kind, int slot)
{
	int req = 2 + (slot != S_UPD) + (k_form[kind] == F_EQ);
	return L >= req && L >= 2;
}

static u32 branch(int kind, int off)
{
	switch (kind) {
	case K_BNE: return EI(5, S1, S2, off);
	case K_BNEZ: return EI(5, S1, 0, off);
	case K_BEQ: return EI(4, S4, 0, off);
	case K_BGTZ: return EI(7, S1, 0, off);
	case K_BLTZ: return EI(1, S1, 0, off);
	case K_BGEZ: return EI(1, S1, 1, off);
	case K_BNEL: return EI(0x15, S1, S2, off);
	case K_BNEZL: return EI(0x15, S1, 0, off);
	default: return EI(0x14, S4, 0, off); /* K_BEQL */
	}
}

void reg_markers(u32 *r)
{
	int i;
	for (i = 0; i < 32; i++)
		r[i] = ((u32)i << 24) | 0x00a5005a;
	r[0] = 0;
}

void win_pattern(u8 *m)
{
	u32 i;
	for (i = 0; i < WIN_SIZE / 4; i++) {
		u32 v = (i * 0x9e3779b1u) ^ 0x5a5a5a5au;
		memcpy(m + 4 * i, &v, 4);
	}
}

int sc_build(const struct sconf *c, u32 *w, int *top, u32 *r, int *has_cnt)
{
	int form = k_form[c->kind], su = c->slot == S_UPD, n = 0, i;
	int req = 2 + !su + (form == F_EQ), extra = c->L - req;
	int step = form == F_NE ? 4 : form == F_LTZ ? 1 : -1;
	u32 upd = ADDIU(S1, S1, step), slotw;
	reg_markers(r);
	r[S0] = 0;
	r[S3] = W + 0x40;
	r[S4] = 0;
	r[S5] = 0;
	r[S6] = 0;
	r[S7] = 0;
	switch (form) {
	case F_NE:
		r[S1] = W + 0x100;
		r[S2] = r[S1] + 4 * (c->n - su);
		break;
	case F_LTZ:
		r[S1] = -(c->n - su);
		break;
	case F_GEZ:
		r[S1] = c->n - 1 - su;
		break;
	default:
		r[S1] = c->n - su;
	}
	switch (c->slot) {
	case S_NOP: slotw = NOP; break;
	case S_UPD: slotw = upd; break;
	case S_LOAD: slotw = form == F_NE ? LW(S6, -4, S1) : LW(S6, 0, S3); break;
	case S_STORE: slotw = form == F_NE ? SW(S1, -4, S1) : SW(S1, 0, S3); break;
	default: slotw = ADDIU(S5, S5, 7);
	}
	w[n++] = NOP; /* entry */
	*top = n;
	*has_cnt = extra > 0;
	for (i = 0; i < extra; i++)
		w[n++] = i == 0 ? ADDIU(S0, S0, 1) : ADDIU(S7, S7, 1);
	if (!su)
		w[n++] = upd;
	if (form == F_EQ)
		w[n++] = SLTIU(S4, S1, 1);
	w[n] = branch(c->kind, *top - (n + 1));
	n++;
	w[n++] = slotw;
	w[n++] = JR_RA;
	w[n++] = NOP;
	return n;
}

/* ---- NT blocks ---- */
#define NTB(nm, va, s) {s, va, sizeof(nm##_w) / 4, nm##_w},
const struct ntblk nt_funcs[] = {NT_FUNCS};
const int nt_nfuncs = sizeof(nt_funcs) / sizeof(nt_funcs[0]);
static const struct ntblk nt_lblk[] = {NT_LOOPS};
#undef NTB

static void w32(u8 *m, u32 va, u32 v) { memcpy(m + (va - W), &v, 4); }
static void w16(u8 *m, u32 va, u32 v)
{
	u16 h = v;
	memcpy(m + (va - W), &h, 2);
}
static u32 r16(const u8 *m, u32 va)
{
	u16 h;
	memcpy(&h, m + (va - W), 2);
	return h;
}
static u32 r32(const u8 *m, u32 va)
{
	u32 v;
	memcpy(&v, m + (va - W), 4);
	return v;
}

/* p = iterations unless noted */
static void su_vec(int p, u32 *r, u8 *m)
{
	r[T2] = W + 0x100;
	r[T3] = r[T2] + 4 * p;
	r[T4] = W + 0x1000;
	(void)m;
}
static void su_disptab(int p, u32 *r, u8 *m)
{
	r[T3] = p;
	r[T4] = W + 0x100;
	r[T2] = 0x000af34c;
	(void)m;
}
static void su_fillw(int p, u32 *r, u8 *m)
{
	r[A0] = W + 0x100;
	r[T2] = r[A0] + 4 * p;
	r[A2] = 0x5a5a5a5a;
	(void)m;
}
static void su_fillb(int p, u32 *r, u8 *m)
{
	r[A0] = W + 0x101;
	r[T2] = r[A0] + p;
	r[A2] = 0x77;
	(void)m;
}
static void su_movw(int p, u32 *r, u8 *m)
{
	r[A0] = W + 0x1000;
	r[A1] = W + 0x100;
	r[T2] = r[A0] + 4 * p;
	(void)m;
}
static void su_movb(int p, u32 *r, u8 *m)
{
	r[A0] = W + 0x1001;
	r[A1] = W + 0x103;
	r[T2] = r[A0] + p;
	(void)m;
}
static void su_movu(int p, u32 *r, u8 *m)
{
	r[A0] = W + 0x1000;
	r[A1] = W + 0x101;
	r[T2] = r[A0] + 4 * p;
	(void)m;
}
static void su_movwb(int p, u32 *r, u8 *m)
{
	r[A0] = W + 0x1000 + 4 * p;
	r[A1] = W + 0x100 + 4 * p;
	r[T2] = W + 0x1000;
	(void)m;
}
static void su_movub(int p, u32 *r, u8 *m)
{
	r[A0] = W + 0x1000 + 4 * p;
	r[A1] = W + 0x101 + 4 * p;
	r[T2] = W + 0x1000;
	(void)m;
}
static void su_cksum(int p, u32 *r, u8 *m)
{
	r[A0] = W + 0x100;
	r[A1] = p;
	r[V1] = 0;
	(void)m;
}
static void su_qmove(int p, u32 *r, u8 *m)
{
	r[A1] = W + 0x100;
	r[A0] = W + 0x1000;
	r[A2] = p;
	(void)m;
}
static void su_cmpname(int p, u32 *r, u8 *m)
{
	r[A1] = W + 0x100;
	r[A3] = r[A1] + p;
	r[V0] = W + 0x1000;
	(void)m;
}
static void su_busstr(int p, u32 *r, u8 *m)
{
	r[V0] = W + 0x100;
	r[A0] = 0;
	r[A1] = p;
	(void)m;
}
static void su_imgmap(int p, u32 *r, u8 *m)
{
	r[T5] = W + 0x100;
	r[S2] = 100;
	r[V0] = 100 - p;
	r[S0] = W + 0x1000;
	(void)m;
}
/* p: iterations; v0 = 4^p - 1 */
static void su_physsec(int p, u32 *r, u8 *m)
{
	r[V0] = (u32)((1ull << (2 * p)) - 1);
	r[S0] = 1;
	(void)m;
}
static void su_heap(int p, u32 *r, u8 *m)
{
	r[A1] = W + 0x100;
	r[V0] = W + 0x200;
	r[A0] = p - 1;
	r[V1] = 0;
	(void)m;
}
static void su_cpystr(int p, u32 *r, u8 *m)
{
	r[V1] = W + 0x100;
	r[V0] = W + 0x1000;
	r[A2] = 50;
	r[A0] = 50 - p;
	(void)m;
}
static void su_probew(int p, u32 *r, u8 *m)
{
	r[V1] = W;
	r[A1] = 0xfffff000;
	r[A0] = W + 0x1000 * p;
	(void)m;
}
/* list of p+1 nodes (stride 16) at W+0x100, next at offset off; last node: next = self (self=1) or 0 */
static u32 chain(u8 *m, int p, int off, int self)
{
	int i;
	u32 b = W + 0x100;
	for (i = 0; i <= p; i++)
		w32(m, b + 16 * i + off, i < p ? b + 16 * (i + 1) : self ? b + 16 * i : 0);
	return b;
}
static void su_pfx1(int p, u32 *r, u8 *m)
{
	r[V0] = r[V1] = chain(m, p, 0, 1);
}
static void su_pfx2(int p, u32 *r, u8 *m)
{
	r[V1] = chain(m, p, 4, 1);
	r[A1] = r[V1] + 16 * p;
	r[A0] = 0;
}
static void su_unipfx1(int p, u32 *r, u8 *m)
{
	r[V0] = chain(m, p, 4, 0);
	r[V1] = 0;
}
static void su_unipfx2(int p, u32 *r, u8 *m)
{
	r[V0] = r[V1] = chain(m, p, 0, 1);
}
/* halfword scan down from v0-4 for v1; hit p halfwords below */
static void su_ldimg(int p, u32 *r, u8 *m)
{
	int i;
	u32 v0 = W + 0x400;
	for (i = 0; i <= p + 2; i++)
		w16(m, v0 - 4 - 2 * i, i == p ? 0xbeef : 0x1111 + i);
	r[V0] = v0;
	r[V1] = 0xbeef;
	r[T8] = r16(m, v0 - 4);
}
/* p nonzero halfwords from v0+2, then 0 */
static void su_wstr(int p, u32 *r, u8 *m)
{
	int i;
	u32 v0 = W + 0x100;
	for (i = 0; i <= p; i++)
		w16(m, v0 + 2 + 2 * i, i < p ? 0x41 + i : 0);
	r[V0] = v0;
	r[V1] = 0;
	r[T2] = r16(m, v0 + 2);
}
static void su_fsrtl(int p, u32 *r, u8 *m)
{
	int i;
	u32 v1 = W + 0x100;
	for (i = 0; i <= p; i++)
		w16(m, v1 + 2 + 2 * i, i < p ? 0x20 + i : 0x7000);
	r[V1] = v1;
	r[S1] = 0;
	r[A0] = 0x100;
	r[V0] = r16(m, v1 + 2);
}
/* p+1 device objects (stride 32): next at +12, flags at +28 */
static void su_devobj(int p, u32 *r, u8 *m)
{
	int i;
	u32 b = W + 0x100;
	for (i = 0; i <= p; i++) {
		w32(m, b + 32 * i + 12, i < p ? b + 32 * (i + 1) : 0);
		w32(m, b + 32 * i + 28, 0x00ff00ff ^ i);
	}
	r[V0] = b;
	r[V1] = 0xffff00ff;
	r[T6] = r32(m, b + 28);
}
/* sum of 0x1000 sized runs until above t1 */
static void su_physmem(int p, u32 *r, u8 *m)
{
	int i;
	u32 v1 = W + 0x100;
	for (i = 0; i <= p + 1; i++)
		w32(m, v1 + 12 + 8 * i, 0x1000);
	r[V1] = v1;
	r[V0] = 0;
	r[T1] = 0x1000 * p - 1;
	r[T7] = r32(m, v1 + 12);
	r[AT] = 0;
}

#define LB(i) &nt_lblk[i]
const struct ntx nt_loops[] = {
    {LB(0), 4, {1, 2, 14, 142}, su_vec},
    {LB(1), 4, {1, 2, 3, 22}, su_vec},
    {LB(2), 4, {1, 2, 3, 8}, su_vec},
    {LB(3), 4, {1, 2, 3, 142}, su_vec},
    {LB(4), 4, {1, 2, 3, 32}, su_disptab},
    {LB(5), 4, {1, 2, 3, 64}, su_fillw},
    {LB(6), 4, {1, 2, 3, 7}, su_fillb},
    {LB(7), 4, {1, 2, 3, 64}, su_movw},
    {LB(8), 4, {1, 2, 3, 7}, su_movb},
    {LB(9), 4, {1, 2, 3, 64}, su_movu},
    {LB(10), 4, {1, 2, 3, 64}, su_movwb},
    {LB(11), 4, {1, 2, 3, 64}, su_movub},
    {LB(12), 4, {1, 2, 3, 100}, su_cksum},
    {LB(13), 4, {1, 2, 3, 50}, su_qmove},
    {LB(14), 4, {1, 2, 3, 40}, su_cmpname},
    {LB(15), 4, {1, 2, 3, 40}, su_busstr},
    {LB(16), 4, {1, 2, 3, 50}, su_imgmap},
    {LB(17), 4, {1, 2, 3, 15}, su_physsec},
    {LB(18), 4, {1, 2, 3, 40}, su_heap},
    {LB(19), 4, {1, 2, 3, 40}, su_cpystr},
    {LB(20), 4, {1, 2, 3, 64}, su_fillw},
    {LB(21), 2, {1, 2}, su_probew},
    {LB(22), 4, {0, 1, 2, 30}, su_pfx1},
    {LB(23), 4, {1, 2, 3, 30}, su_pfx2},
    {LB(24), 4, {0, 1, 2, 30}, su_unipfx1},
    {LB(25), 4, {0, 1, 2, 30}, su_unipfx2},
    {LB(26), 4, {0, 1, 2, 40}, su_ldimg},
    {LB(27), 4, {0, 1, 2, 40}, su_wstr},
    {LB(28), 4, {0, 1, 2, 40}, su_fsrtl},
    {LB(29), 4, {0, 1, 2, 30}, su_devobj},
    {LB(30), 4, {1, 2, 3, 30}, su_physmem},
};
const int nt_nloops = sizeof(nt_loops) / sizeof(nt_loops[0]);
_Static_assert(sizeof(nt_lblk) / sizeof(nt_lblk[0]) == sizeof(nt_loops) / sizeof(nt_loops[0]), "nt_loops");

int nx_build(const struct ntx *x, u32 *w, int *top)
{
	u32 i;
	int n = 0;
	w[n++] = NOP;
	*top = n;
	for (i = 0; i < x->b->n; i++)
		w[n++] = x->b->w[i];
	w[n++] = JR_RA;
	w[n++] = NOP;
	return n;
}

/* ---- simulator ---- */
struct sim {
	u32 *r;
	u8 *m;
	u32 lo, hi;
	int err;
};

static u8 *maddr(struct sim *s, u32 va, u32 size)
{
	if (va < W || va + size > W + WIN_SIZE || (va & (size - 1))) {
		s->err = SIM_EMEM;
		return 0;
	}
	if (va - W < s->lo)
		s->lo = va - W;
	if (va - W + size > s->hi)
		s->hi = va - W + size;
	return s->m + (va - W);
}

/* one non-branch instruction */
static void exec1(struct sim *s, u32 w)
{
	u32 *r = s->r, op = w >> 26, rs = (w >> 21) & 31, rt = (w >> 16) & 31, rd = (w >> 11) & 31, sa = (w >> 6) & 31;
	u32 imm = w & 0xffff, simm = (u32)(int32_t)(int16_t)imm, ea = r[rs] + simm, v;
	u8 *p;
	int dst = -1;
	switch (op) {
	case 0:
		switch (w & 63) {
		case 0x00: v = r[rt] << sa; dst = rd; break;
		case 0x02: v = r[rt] >> sa; dst = rd; break;
		case 0x03: v = (u32)((int32_t)r[rt] >> sa); dst = rd; break;
		case 0x21: v = r[rs] + r[rt]; dst = rd; break;
		case 0x23: v = r[rs] - r[rt]; dst = rd; break;
		case 0x24: v = r[rs] & r[rt]; dst = rd; break;
		case 0x25: v = r[rs] | r[rt]; dst = rd; break;
		case 0x26: v = r[rs] ^ r[rt]; dst = rd; break;
		case 0x27: v = ~(r[rs] | r[rt]); dst = rd; break;
		case 0x2a: v = (int32_t)r[rs] < (int32_t)r[rt]; dst = rd; break;
		case 0x2b: v = r[rs] < r[rt]; dst = rd; break;
		default: s->err = SIM_EOP; return;
		}
		break;
	case 0x09: v = r[rs] + simm; dst = rt; break;
	case 0x0a: v = (int32_t)r[rs] < (int32_t)simm; dst = rt; break;
	case 0x0b: v = r[rs] < simm; dst = rt; break;
	case 0x0c: v = r[rs] & imm; dst = rt; break;
	case 0x0d: v = r[rs] | imm; dst = rt; break;
	case 0x0e: v = r[rs] ^ imm; dst = rt; break;
	case 0x0f: v = imm << 16; dst = rt; break;
	case 0x20: if (!(p = maddr(s, ea, 1))) return; v = (u32)(int32_t)(int8_t)p[0]; dst = rt; break;
	case 0x24: if (!(p = maddr(s, ea, 1))) return; v = p[0]; dst = rt; break;
	case 0x21: if (!(p = maddr(s, ea, 2))) return; v = (u32)(int32_t)(int16_t)(p[0] | p[1] << 8); dst = rt; break;
	case 0x25: if (!(p = maddr(s, ea, 2))) return; v = p[0] | p[1] << 8; dst = rt; break;
	case 0x23: if (!(p = maddr(s, ea, 4))) return; memcpy(&v, p, 4); dst = rt; break;
	case 0x22: /* lwl */
	case 0x26: { /* lwr */
		u32 b = ea & 3, word;
		if (!(p = maddr(s, ea & ~3u, 4))) return;
		memcpy(&word, p, 4);
		if (op == 0x26)
			v = b == 0 ? word : (r[rt] & (0xffffffffu << (32 - 8 * b))) | (word >> (8 * b));
		else
			v = b == 3 ? word : (r[rt] & (0x00ffffffu >> (8 * b))) | (word << (8 * (3 - b)));
		dst = rt;
		break;
	}
	case 0x28: if (!(p = maddr(s, ea, 1))) return; p[0] = r[rt]; break;
	case 0x29: if (!(p = maddr(s, ea, 2))) return; p[0] = r[rt]; p[1] = r[rt] >> 8; break;
	case 0x2b: if (!(p = maddr(s, ea, 4))) return; memcpy(p, &r[rt], 4); break;
	default: s->err = SIM_EOP; return;
	}
	if (dst > 0)
		r[dst] = v;
}

/* 0: not a branch, 1: branch (taken in *t), 2: likely branch */
static int brk(const u32 *r, u32 w, int *t)
{
	u32 op = w >> 26, rs = (w >> 21) & 31, rt = (w >> 16) & 31;
	int32_t a = (int32_t)r[rs];
	switch (op) {
	case 4: *t = r[rs] == r[rt]; return 1;
	case 5: *t = r[rs] != r[rt]; return 1;
	case 6: *t = a <= 0; return 1;
	case 7: *t = a > 0; return 1;
	case 0x14: *t = r[rs] == r[rt]; return 2;
	case 0x15: *t = r[rs] != r[rt]; return 2;
	case 0x16: *t = a <= 0; return 2;
	case 0x17: *t = a > 0; return 2;
	case 1:
		switch (rt) {
		case 0: *t = a < 0; return 1;
		case 1: *t = a >= 0; return 1;
		case 2: *t = a < 0; return 2;
		case 3: *t = a >= 0; return 2;
		}
		return -1;
	case 2: case 3: return -1;
	case 0:
		if ((w & 63) == 8 || (w & 63) == 9)
			return -1;
	}
	return 0;
}

void sim_run(const u32 *code, u32 code_va, u32 n, u32 entry_va, u32 *regs, u8 *mem, u32 count_va, u32 maxsteps,
             struct simr *res)
{
	struct sim s = {regs, mem, WIN_SIZE, 0, SIM_OK};
	u32 pc = entry_va;
	memset(res, 0, sizeof(*res));
	while (!s.err) {
		u32 i = (pc - code_va) >> 2, w;
		int t = 0, k;
		if (pc < code_va || i >= n || (pc & 3)) {
			s.err = SIM_EPC;
			break;
		}
		if (++res->steps > maxsteps) {
			s.err = SIM_ESTEPS;
			break;
		}
		if (pc == count_va)
			res->hits++;
		w = code[i];
		res->bad_pc = pc;
		res->bad_w = w;
		if (w == 0x03e00008u) { /* jr ra: delay slot, then stop */
			if (i + 1 >= n)
				s.err = SIM_EPC;
			else
				exec1(&s, code[i + 1]);
			break;
		}
		k = brk(regs, w, &t);
		if (k < 0) {
			s.err = SIM_EOP;
			break;
		}
		if (k == 0) {
			exec1(&s, w);
			pc += 4;
			continue;
		}
		if (i + 1 >= n) {
			s.err = SIM_EPC;
			break;
		}
		{
			int t2;
			if (brk(regs, code[i + 1], &t2) != 0) {
				s.err = SIM_EOP;
				break;
			}
		}
		{
			u32 tgt = pc + 4 + ((u32)(int32_t)(int16_t)(w & 0xffff) << 2);
			if (t || k == 1)
				exec1(&s, code[i + 1]);
			pc = t ? tgt : pc + 8;
		}
	}
	regs[0] = 0;
	res->status = s.err;
	res->lo = s.lo < s.hi ? s.lo : 0;
	res->hi = s.hi;
}
