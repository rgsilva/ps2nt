/* Generates the PS2 test vectors (probes/r59emu): runs each case through the core on the host
   and writes the asm functions (vec_gen.S) and the expected values (vec_gen.h).
   usage: genvec OUT.S OUT.h */
#include <stdlib.h>
#include <string.h>
#include "harness.h"
#include "../../probes/r59emu/vio.h"

#define MEMFAKE 0x00700000u
#define CODE0 0x00400000u

/* ---- encoders ---- */
#define I(op, rs, rt, imm) ((uint32_t)(op) << 26 | (uint32_t)(rs) << 21 | (uint32_t)(rt) << 16 | ((uint32_t)(imm)&0xffff))
#define R(rs, rt, rd, sa, fn) ((uint32_t)(rs) << 21 | (uint32_t)(rt) << 16 | (uint32_t)(rd) << 11 | (uint32_t)(sa) << 6 | (fn))
#define C1(fmt, ft, fs, fd, fn) (0x44000000u | (uint32_t)(fmt) << 21 | (uint32_t)(ft) << 16 | (uint32_t)(fs) << 11 | (uint32_t)(fd) << 6 | (fn))
#define LL(rt, off, b) I(0x30, b, rt, off)
#define LLD(rt, off, b) I(0x34, b, rt, off)
#define SC(rt, off, b) I(0x38, b, rt, off)
#define SCD(rt, off, b) I(0x3c, b, rt, off)
#define LWC1(ft, off, b) I(0x31, b, ft, off)
#define LDC1(ft, off, b) I(0x35, b, ft, off)
#define SWC1(ft, off, b) I(0x39, b, ft, off)
#define SDC1(ft, off, b) I(0x3d, b, ft, off)
#define FS_ 16
#define FD_ 17
#define FW_ 20
#define FL_ 21

enum { B_NONE, B_WORD, B_J, B_JAL, B_TRAPBR }; /* B_TRAPBR: the branch itself traps */

struct spec {
	struct vec v;
	int btype;
	uint32_t br, w;
	int notrap;
};

static struct spec cur;
static struct spec *all;
static int nall, cap;

static void vbegin(const char *group, const char *name)
{
	int i;
	memset(&cur, 0, sizeof(cur));
	cur.v.group = strdup(group);
	cur.v.name = strdup(name);
	for (i = 1; i < 32; i++)
		cur.v.gin[i] = 0x0001000100010001ull * (uint64_t)i;
	cur.v.gin[4] = 0; /* $4 = memory unless set */
	cur.v.kin[4] = VK_MEM;
	for (i = 0; i < 32; i++)
		cur.v.fin[i] = 0x3f800000u + ((uint32_t)i << 16);
	cur.v.hi_in = 0x1111111122222222ull;
	cur.v.lo_in = 0x3333333344444444ull;
	cur.v.fcsr_in = 0x01000001u;
	for (i = 0; i < 4; i++)
		cur.v.mem_in[i] = 0x8070605040302010ull + 0x0101010101010101ull * (uint64_t)i;
}
static void gpr(int r, uint64_t v)
{
	cur.v.gin[r] = v;
	cur.v.kin[r] = VK_LIT;
}
static void gmem(int r, uint32_t off)
{
	cur.v.gin[r] = off;
	cur.v.kin[r] = VK_MEM;
}
static void gtgt(int r)
{
	cur.v.gin[r] = 0;
	cur.v.kin[r] = VK_TGT;
}
static void fpr(int n, uint32_t v)
{
	cur.v.fin[n] = v;
}
static void fprd(int n, uint64_t v)
{
	cur.v.fin[n] = (uint32_t)v;
	cur.v.fin[n + 1] = (uint32_t)(v >> 32);
}
static void cbit(int c)
{
	cur.v.fcsr_in = 0x01000001u | (c ? 0x00800000u : 0);
	if (cur.v.mem)
		cur.v.f31_in = (cur.v.f31_in & ~0x00800000u) | (c ? 0x00800000u : 0);
}

static uint64_t sx(uint32_t v)
{
	return (uint64_t)(int64_t)(int32_t)v;
}

/* resolves an input kind to a host value */
static uint64_t hostval(uint8_t k, uint64_t v, uint32_t pc)
{
	switch (k) {
	case VK_MEM: return sx(MEMFAKE + (uint32_t)v);
	case VK_TGT: return sx(pc + 20);
	case VK_LINK: return sx(pc + 8);
	}
	return v;
}

static void classify(uint64_t v, uint32_t pc, uint8_t *k, uint64_t *out)
{
	if (v >= sx(MEMFAKE) && v < sx(MEMFAKE + 32)) {
		*k = VK_MEM;
		*out = v - sx(MEMFAKE);
	} else if (v == sx(pc + 20)) {
		*k = VK_TGT;
		*out = 0;
	} else if (v == sx(pc + 8)) {
		*k = VK_LINK;
		*out = 0;
	} else {
		*k = VK_LIT;
		*out = v;
	}
}

/* runs the case on the host core and stores the expected values */
static void vend(void)
{
	static struct hctx c;
	static uint8_t mem[32];
	uint32_t pc = CODE0 + 0x100u * (uint32_t)nall;
	int i, bd = cur.btype != B_NONE && cur.btype != B_TRAPBR, r;
	uint32_t code;
	struct vec *v = &cur.v;

	h_reset();
	memcpy(mem, v->mem_in, 32);
	h_region(MEMFAKE, 32, 0, mem);
	if (cur.btype == B_TRAPBR) {
		h_code(pc, cur.br);
		h_code(pc + 4, cur.w);
	} else if (bd) {
		uint32_t b = cur.br;
		if (cur.btype == B_J || cur.btype == B_JAL)
			b = (cur.btype == B_J ? 0x08000000u : 0x0c000000u) | (((pc + 20) >> 2) & 0x03ffffffu);
		h_code(pc, b);
		h_code(pc + 4, cur.w);
	} else
		h_code(pc, cur.w);
	/* the console: D-format traps RI; with CU1 = 0 other COP1 ops are taken as CpU */
	code = R59EMU_EXC_RI;
	{
		uint32_t t = cur.btype == B_TRAPBR ? cur.br : cur.w;
		if (v->mem && (t >> 26) == 0x11 && ((t >> 21) & 31) != FD_ && ((t >> 21) & 31) != FL_ && ((t >> 21) & 31) != FW_)
			code = R59EMU_EXC_CPU;
	}
	h_frame(&c, pc, bd, code);
	if (v->mem)
		c.f.status &= ~0x20000000u;
	for (i = 1; i < 32; i++)
		c.f.gpr[i][0] = hostval(v->kin[i], v->gin[i], pc);
	c.f.hi = v->hi_in;
	c.f.lo = v->lo_in;
	memcpy(h_fpr, v->fin, sizeof(h_fpr));
	h_fcsr = v->fcsr_in;
	c.st.llbit = v->llbit_in;
	if (v->mem) {
		memcpy(c.fpu.fpr, v->fin, sizeof(c.fpu.fpr));
		c.fpu.fcr31 = v->f31_in;
	} else
		c.st.fcr31 = v->f31_in;

	if (cur.notrap) {
		r = VR_NOTRAP;
		v->path = VP_FALL;
	} else {
		r = r59emu_handle(&c.f);
		if (r == R59EMU_HANDLED) {
			if (cur.btype == B_TRAPBR)
				v->path = c.f.epc == pc + 20 ? VP_TAKEN : VP_FALL;
			else if (!bd) {
				v->path = VP_NONE;
				if (c.f.epc != pc + 4) {
					fprintf(stderr, "genvec %s: epc %08x\n", v->name, c.f.epc);
					exit(1);
				}
			} else if (c.f.epc == pc + 20)
				v->path = VP_TAKEN;
			else if (c.f.epc == pc + 8)
				v->path = VP_FALL;
			else {
				fprintf(stderr, "genvec %s: epc %08x\n", v->name, c.f.epc);
				exit(1);
			}
		} else
			v->path = (bd || cur.btype == B_TRAPBR) ? VP_FALL : VP_NONE;
		v->ntrap = r != R59EMU_HANDLED;
		v->count = r == R59EMU_HANDLED;
	}
	v->result = (uint32_t)r;
	v->rcode = c.f.raise_code;
	v->rflags = c.f.raise_flags;
	{
		uint64_t o;
		classify(sx(c.f.raise_badvaddr), pc, &v->rbkind, &o);
		v->rbadv = (uint32_t)o;
	}
	for (i = 1; i < 32; i++)
		classify(c.f.gpr[i][0], pc, &v->kout[i], &v->gout[i]);
	v->hi_out = c.f.hi;
	classify(c.f.lo, pc, &v->lokind, &v->lo_out);
	memcpy(v->fout, v->mem ? c.fpu.fpr : h_fpr, sizeof(v->fout));
	v->c_out = v->mem ? (c.fpu.fcr31 >> 23) & 1 : (h_fcsr >> 23) & 1;
	v->hwfl_out = h_fcsr & 0x78;
	v->f31_out = v->mem ? c.fpu.fcr31 : c.st.fcr31;
	memcpy(v->mem_out, mem, 32);
	v->llbit_out = (uint8_t)c.st.llbit;
	if (nall == cap) {
		cap = cap ? cap * 2 : 256;
		all = realloc(all, sizeof(*all) * (size_t)cap);
	}
	all[nall++] = cur;
}

static void plain(const char *g, const char *n, uint32_t w)
{
	vbegin(g, n);
	cur.w = w;
}

static void ds(const char *g, const char *n, uint32_t br, uint32_t w)
{
	vbegin(g, n);
	cur.btype = B_WORD;
	cur.br = br;
	cur.w = w;
}

/* ---- the cases ---- */
static void g_llsc(void)
{
	plain("llsc", "ll sign-extends", LL(8, 4, 4));
	cur.v.mem_in[0] = 0x87654321aaaaaaaaull;
	vend();
	plain("llsc", "ll positive", LL(8, 0, 4));
	cur.v.mem_in[0] = 0x123456787fffffffull;
	vend();
	plain("llsc", "ll -8(base)", LL(9, -8, 5));
	gmem(5, 16);
	vend();
	plain("llsc", "ll $0", LL(0, 0, 4));
	vend();
	plain("llsc", "sc with link", SC(9, 8, 4));
	gpr(9, 0xffffffffdeadbeefull);
	cur.v.llbit_in = 1;
	vend();
	plain("llsc", "sc without link", SC(9, 8, 4));
	gpr(9, 0x5555);
	vend();
	plain("llsc", "ll rt = base", LL(4, 0, 4));
	vend();
	plain("llsc", "sc rt = base-relative value", SC(5, 0, 4));
	gpr(5, 0xabcdef01u);
	cur.v.llbit_in = 1;
	vend();
	plain("llsc", "lld", LLD(10, 8, 4));
	vend();
	plain("llsc", "scd with link", SCD(10, 16, 4));
	gpr(10, 0x0123456789abcdefull);
	cur.v.llbit_in = 1;
	vend();
	plain("llsc", "scd without link", SCD(10, 16, 4));
	vend();
}

static void g_muldiv(void)
{
	static const struct {
		uint64_t a, b;
	} v[] = {
		{3, 5}, {~0ull, ~0ull}, {0x8000000000000000ull, 2}, {0x123456789abcdef0ull, 0xfedcba9876543210ull},
		{0x7fffffffffffffffull, 0x7fffffffffffffffull}, {-7ull, 3}, {100, 0}, {0x8000000000000000ull, ~0ull},
	};
	static const char *nm[] = {"dmult", "dmultu", "ddiv", "ddivu"};
	unsigned i, f;
	char name[64];
	for (f = 0; f < 4; f++)
		for (i = 0; i < sizeof(v) / sizeof(v[0]); i++) {
			snprintf(name, sizeof(name), "%s %llx,%llx", nm[f], (unsigned long long)v[i].a, (unsigned long long)v[i].b);
			plain("muldiv", name, R(5, 6, 0, 0, 0x1c + f));
			gpr(5, v[i].a);
			gpr(6, v[i].b);
			vend();
		}
}

#define ONE 0x3ff0000000000000ull
#define TWO 0x4000000000000000ull
#define THREE 0x4008000000000000ull
#define PI 0x400921fb54442d18ull
#define E_ 0x4005bf0a8b145769ull
#define DMAX 0x7fefffffffffffffull
#define DMIN 0x0010000000000000ull
#define DINF 0x7ff0000000000000ull
#define QNAN 0x7ff0000000000123ull
#define SNAN 0x7ff8000000000001ull

static void dbin(const char *n, unsigned fn, uint64_t a, uint64_t b, uint32_t f31)
{
	plain("fpu", n, C1(FD_, 4, 2, 6, fn));
	fprd(2, a);
	fprd(4, b);
	cur.v.f31_in = f31;
	vend();
}

static void dun(const char *g, const char *n, unsigned fmt, unsigned fn, uint64_t a, unsigned fd, uint32_t f31)
{
	plain(g, n, C1(fmt, 0, 2, fd, fn));
	if (fmt == FD_ || fmt == FL_)
		fprd(2, a);
	else
		fpr(2, (uint32_t)a);
	cur.v.f31_in = f31;
	vend();
}

static void g_fpu(void)
{
	int rm, cond;
	char n[64];
	for (rm = 0; rm < 4; rm++) {
		snprintf(n, sizeof(n), "add.d pi+e rm%d", rm);
		dbin(n, 0, PI, E_, (uint32_t)rm);
		snprintf(n, sizeof(n), "div.d 1/3 rm%d", rm);
		dbin(n, 3, ONE, THREE, (uint32_t)rm);
		snprintf(n, sizeof(n), "mul.d max*2 rm%d", rm);
		dbin(n, 2, DMAX, TWO, (uint32_t)rm);
		snprintf(n, sizeof(n), "cvt.s.d pi rm%d", rm);
		dun("fpu", n, FD_, 32, PI, 7, (uint32_t)rm);
		snprintf(n, sizeof(n), "cvt.w.d -2.5 rm%d", rm);
		dun("fpu", n, FD_, 36, 0xc004000000000000ull, 7, (uint32_t)rm);
	}
	dbin("sub.d pi-pi", 1, PI, PI, 0);
	dbin("sub.d pi-pi rm3 (-0)", 1, PI, PI, 3);
	dbin("mul.d min*0.5 (denormal)", 2, DMIN, 0x3fe0000000000000ull, 0);
	dbin("mul.d tiny inexact", 2, DMIN, 0x3fe0000000000001ull, 0);
	dbin("div.d 1/0", 3, ONE, 0, 0);
	dbin("div.d 0/0", 3, 0, 0, 0);
	dbin("add.d inf-inf", 0, DINF, DINF | 0x8000000000000000ull, 0);
	dbin("add.d qnan+1", 0, QNAN, ONE, 0);
	dbin("add.d snan+1", 0, SNAN, ONE, 0);
	dbin("add.d flags kept", 0, ONE, ONE, 0x7c);
	dbin("mul.d FS flush", 2, DMIN, 0x3fe0000000000000ull, 0x01000000);
	dun("fpu", "sqrt.d 2", FD_, 4, TWO, 6, 0);
	dun("fpu", "sqrt.d -1", FD_, 4, 0xbff0000000000000ull, 6, 0);
	dun("fpu", "abs.d -pi", FD_, 5, PI | 0x8000000000000000ull, 6, 0);
	dun("fpu", "neg.d pi", FD_, 7, PI, 6, 0);
	dun("fpu", "mov.d pi", FD_, 6, PI, 8, 0);
	dun("fpu", "cvt.d.s 2.75", FS_, 33, 0x40300000u, 6, 0);
	dun("fpu", "cvt.d.s denormal", FS_, 33, 0x00000001u, 6, 0);
	dun("fpu", "cvt.d.w -7", FW_, 33, 0xfffffff9u, 6, 0);
	dun("fpu", "cvt.d.l 2^53+1", FL_, 33, 0x0020000000000001ull, 6, 0);
	dun("fpu", "cvt.s.l 2^60+1", FL_, 32, 0x1000000000000001ull, 7, 0);
	dun("fpu", "cvt.l.d -pi", FD_, 37, PI | 0x8000000000000000ull, 6, 0);
	dun("fpu", "cvt.w.d 2^31", FD_, 36, 0x41e0000000000000ull, 7, 0);
	dun("fpu", "round.w.d 2.5", FD_, 12, 0x4004000000000000ull, 7, 0);
	dun("fpu", "trunc.w.d -2.7", FD_, 13, 0xc00599999999999aull, 7, 0);
	dun("fpu", "ceil.w.d 2.1", FD_, 14, 0x4000cccccccccccdull, 7, 0);
	dun("fpu", "floor.w.d -2.1", FD_, 15, 0xc000cccccccccccdull, 7, 0);
	dun("fpu", "trunc.l.d 1e18", FD_, 9, 0x43abc16d674ec800ull, 6, 0);
	dun("fpu", "trunc.w.s 2.75 (measured RI)", FS_, 13, 0x40300000u, 7, 0);
	dun("fpu-s", "round.w.s 2.5", FS_, 12, 0x40200000u, 7, 0);
	dun("fpu-s", "ceil.w.s 2.25", FS_, 14, 0x40100000u, 7, 0);
	dun("fpu-s", "floor.w.s -2.25", FS_, 15, 0xc0100000u, 7, 0);
	/* compares: C to the hardware FCR31 */
	for (cond = 0; cond < 16; cond++) {
		snprintf(n, sizeof(n), "c.%d.d 1,2", cond);
		plain("fpu", n, C1(FD_, 4, 2, 0, 48 + cond));
		fprd(2, ONE);
		fprd(4, TWO);
		cbit(!(cond & 4));
		vend();
		snprintf(n, sizeof(n), "c.%d.d 2,2", cond);
		plain("fpu", n, C1(FD_, 4, 2, 0, 48 + cond));
		fprd(2, TWO);
		fprd(4, TWO);
		cbit(!(cond & 2));
		vend();
	}
	plain("fpu", "c.eq.d qnan", C1(FD_, 4, 2, 0, 50));
	fprd(2, QNAN);
	fprd(4, QNAN);
	cbit(1);
	vend();
	plain("fpu", "c.seq.d qnan (signals)", C1(FD_, 4, 2, 0, 58));
	fprd(2, QNAN);
	fprd(4, ONE);
	vend();
}

static void g_ldst(void)
{
	int n;
	char nm[64];
	for (n = 0; n < 32; n += 2) {
		snprintf(nm, sizeof(nm), "ldc1 $f%d", n);
		plain("ldst", nm, LDC1(n, 8, 4));
		vend();
	}
	for (n = 0; n < 32; n += 2) {
		snprintf(nm, sizeof(nm), "sdc1 $f%d", n);
		plain("ldst", nm, SDC1(n, 16, 4));
		fprd(n, 0xc0de000000000000ull | (uint64_t)n << 32 | 0xbeef0000u | (uint32_t)n);
		vend();
	}
	plain("ldst", "ldc1 -8(base)", LDC1(30, -8, 5));
	gmem(5, 24);
	vend();
	plain("ldst", "ldc1 $f5 (pair $f4:$f5)", LDC1(5, 8, 4));
	vend();
	plain("ldst", "sdc1 $f7 (pair $f6:$f7)", SDC1(7, 16, 4));
	fprd(6, 0xc0de0607beef0607ull);
	vend();
	plain("ldst", "dmtc1 $8, $f7 (pair $f6:$f7)", C1(5, 8, 7, 0, 0));
	gpr(8, 0x1122334455667788ull);
	vend();
	plain("ldst", "dmfc1 $9, $f7 (pair $f6:$f7)", C1(1, 9, 7, 0, 0));
	fprd(6, 0x8877665544332211ull);
	vend();
	plain("ldst", "dmtc1 $8, $f6", C1(5, 8, 6, 0, 0));
	gpr(8, 0x1122334455667788ull);
	vend();
	plain("ldst", "dmfc1 $9, $f6", C1(1, 9, 6, 0, 0));
	fprd(6, 0x8877665544332211ull);
	vend();
}

static void dsset(void)
{
	gpr(13, 1);
	gpr(31, 0x7777);
}

static void g_ds(void)
{
	/* slot: dmultu $31, $13 (LO = $31 as the slot sees it) unless said */
	const uint32_t S = R(31, 13, 0, 0, 0x1d);
	ds("ds", "beq taken + dmultu", I(4, 8, 9, 4), S);
	dsset();
	gpr(8, 5);
	gpr(9, 5);
	vend();
	ds("ds", "beq not taken + dmultu", I(4, 8, 9, 4), S);
	dsset();
	gpr(8, 5);
	gpr(9, 6);
	vend();
	ds("ds", "bne taken + ll", I(5, 8, 9, 4), LL(10, 0, 4));
	gpr(8, 1);
	gpr(9, 2);
	vend();
	ds("ds", "blez taken + add.d", I(6, 8, 0, 4), C1(FD_, 4, 2, 6, 0));
	gpr(8, (uint64_t)-3);
	vend();
	ds("ds", "bgtz not taken + add.d", I(7, 8, 0, 4), C1(FD_, 4, 2, 6, 0));
	gpr(8, 0);
	vend();
	ds("ds", "bltz taken + ldc1", I(1, 8, 0, 4), LDC1(4, 0, 4));
	gpr(8, (uint64_t)-1);
	vend();
	ds("ds", "bgez not taken + sdc1", I(1, 8, 1, 4), SDC1(4, 0, 4));
	gpr(8, (uint64_t)-1);
	vend();
	ds("ds", "beql taken + ll (NT retry)", I(0x14, 0, 9, 4), LL(2, 0, 4));
	gpr(9, 0);
	vend();
	ds("ds", "bnel taken + sc", I(0x15, 8, 0, 4), SC(9, 8, 4));
	gpr(8, 1);
	cur.v.llbit_in = 1;
	vend();
	ds("ds", "blezl taken + dmult", I(0x16, 8, 0, 4), R(5, 6, 0, 0, 0x1c));
	gpr(8, 0);
	gpr(5, (uint64_t)-2);
	gpr(6, 3);
	vend();
	ds("ds", "bgtzl taken + ddiv", I(0x17, 8, 0, 4), R(5, 6, 0, 0, 0x1e));
	gpr(8, 9);
	gpr(5, 100);
	gpr(6, 7);
	vend();
	ds("ds", "bltzl taken + lld", I(1, 8, 2, 4), LLD(10, 8, 4));
	gpr(8, (uint64_t)-9);
	vend();
	ds("ds", "bgezl taken + mov.d", I(1, 8, 3, 4), C1(FD_, 0, 2, 8, 6));
	gpr(8, 0);
	vend();
	ds("ds", "bltzal not taken: link", I(1, 8, 0x10, 4), S);
	dsset();
	gpr(8, 1);
	vend();
	ds("ds", "bgezal taken: link", I(1, 8, 0x11, 4), S);
	dsset();
	gpr(8, 1);
	vend();
	ds("ds", "bltzall taken: link", I(1, 8, 0x12, 4), S);
	dsset();
	gpr(8, (uint64_t)-1);
	vend();
	ds("ds", "bgezall taken: link", I(1, 8, 0x13, 4), S);
	dsset();
	gpr(8, 0);
	vend();
	vbegin("ds", "j + dmultu");
	cur.btype = B_J;
	cur.w = S;
	dsset();
	vend();
	vbegin("ds", "jal + dmultu: slot sees link");
	cur.btype = B_JAL;
	cur.w = S;
	dsset();
	vend();
	ds("ds", "jr + ll", R(25, 0, 0, 0, 8), LL(10, 0, 4));
	gtgt(25);
	vend();
	ds("ds", "jalr $9, $25 + dmultu", R(25, 0, 9, 0, 9), R(9, 13, 0, 0, 0x1d));
	dsset();
	gtgt(25);
	vend();
	ds("ds", "jalr $31, $25 + dmultu", R(25, 0, 31, 0, 9), S);
	dsset();
	gtgt(25);
	vend();
	ds("ds", "bc1t C=1 + add.d", 0x45010004u, C1(FD_, 4, 2, 6, 0));
	cbit(1);
	vend();
	ds("ds", "bc1t C=0 + add.d", 0x45010004u, C1(FD_, 4, 2, 6, 0));
	cbit(0);
	vend();
	ds("ds", "bc1f C=0 + c.eq.d", 0x45000004u, C1(FD_, 4, 2, 0, 50));
	fprd(2, ONE);
	fprd(4, ONE);
	cbit(0);
	vend();
	ds("ds", "bc1tl C=1 + sdc1", 0x45030004u, SDC1(2, 0, 4));
	cbit(1);
	vend();
	ds("ds", "bc1fl C=0 + dmfc1", 0x45020004u, C1(1, 9, 2, 0, 0));
	cbit(0);
	vend();
	ds("ds", "beq backward-safe: beq $0,$0 + ll", I(4, 0, 0, 4), LL(0, 0, 4));
	vend();
	ds("ds", "beql not taken: slot skipped (no trap)", I(0x14, 8, 9, 4), LL(10, 0, 4));
	gpr(8, 1);
	gpr(9, 2);
	cur.notrap = 1;
	vend();
}

static void g_raise(void)
{
	plain("raise", "ldc1 4-aligned: AdEL", LDC1(4, 4, 4));
	vend();
	plain("raise", "sdc1 4-aligned: AdES", SDC1(4, 12, 4));
	vend();
	plain("raise", "ll unaligned: AdEL", LL(8, 2, 4));
	vend();
	plain("raise", "lld 4-aligned: AdEL", LLD(8, 4, 4));
	vend();
	plain("raise", "scd 4-aligned, link: AdES", SCD(8, 4, 4));
	cur.v.llbit_in = 1;
	vend();
	plain("raise", "div.d 0/0, V enabled: FPE", C1(FD_, 4, 2, 6, 3));
	fprd(2, 0);
	fprd(4, 0);
	cur.v.f31_in = 0x800;
	vend();
	plain("raise", "div.d 1/0, Z enabled: FPE", C1(FD_, 4, 2, 6, 3));
	fprd(2, ONE);
	fprd(4, 0);
	cur.v.f31_in = 0x400;
	vend();
	plain("raise", "c.lt.d snan, V enabled: FPE, C kept", C1(FD_, 4, 2, 0, 60));
	fprd(2, SNAN);
	fprd(4, ONE);
	cbit(1);
	cur.v.f31_in = 0x800;
	vend();
	vbegin("raise", "jal + unaligned ll: AdEL, ra kept");
	cur.btype = B_JAL;
	cur.w = LL(8, 1, 4);
	dsset();
	vend();
	all[nall - 1].v.kout[31] = VK_EITHER;
	ds("raise", "beq taken + sdc1 unaligned: AdES", I(4, 0, 0, 4), SDC1(2, 4, 4));
	vend();
}

static void trapbr(const char *n, uint32_t br, uint32_t w, int c)
{
	vbegin("memfp", n);
	cur.btype = B_TRAPBR;
	cur.br = br;
	cur.w = w;
	cur.v.mem = 1;
	cbit(c);
	vend();
}

static void g_memfp(void)
{
	plain("memfp", "add.s (CpU) IEEE", C1(FS_, 4, 2, 6, 0));
	cur.v.mem = 1;
	fpr(2, 0x40300000u);
	fpr(4, 0x3f800000u);
	vend();
	plain("memfp", "div.s 1/0 = inf (CpU)", C1(FS_, 4, 2, 6, 3));
	cur.v.mem = 1;
	fpr(2, 0x3f800000u);
	fpr(4, 0);
	vend();
	plain("memfp", "mul.s max*2 = inf, O", C1(FS_, 4, 2, 6, 2));
	cur.v.mem = 1;
	fpr(2, 0x7f7fffffu);
	fpr(4, 0x40000000u);
	vend();
	plain("memfp", "add.d (RI, CU1=0)", C1(FD_, 4, 2, 6, 0));
	cur.v.mem = 1;
	fprd(2, PI);
	fprd(4, E_);
	vend();
	plain("memfp", "c.lt.s", C1(FS_, 4, 2, 0, 60));
	cur.v.mem = 1;
	fpr(2, 0x3f800000u);
	fpr(4, 0x40000000u);
	vend();
	plain("memfp", "cvt.d.s", C1(FS_, 0, 3, 6, 33));
	cur.v.mem = 1;
	fpr(3, 0x40490fdbu);
	vend();
	plain("memfp", "mfc1 $8, $f3", C1(0, 8, 3, 0, 0));
	cur.v.mem = 1;
	fpr(3, 0x80000002u);
	vend();
	plain("memfp", "mtc1 $8, $f3", C1(4, 8, 3, 0, 0));
	cur.v.mem = 1;
	gpr(8, 0x12345678u);
	vend();
	plain("memfp", "lwc1 $f9", LWC1(9, 4, 4));
	cur.v.mem = 1;
	vend();
	plain("memfp", "swc1 $f9", SWC1(9, 8, 4));
	cur.v.mem = 1;
	vend();
	plain("memfp", "ldc1 $f10", LDC1(10, 8, 4));
	cur.v.mem = 1;
	vend();
	plain("memfp", "cfc1 $8, $31", C1(2, 8, 31, 0, 0));
	cur.v.mem = 1;
	cur.v.f31_in = 0x00800f83u;
	vend();
	plain("memfp", "ctc1 $8, $31", C1(6, 8, 31, 0, 0));
	cur.v.mem = 1;
	gpr(8, 0x00000003u);
	vend();
	trapbr("bc1t taken (trapped branch), addiu slot", 0x45010004u, 0x254a0001u, 1);
	trapbr("bc1t taken, nop slot", 0x45010004u, 0, 1);
	trapbr("bc1f not taken, nop slot runs natively", 0x45000004u, 0, 1);
	trapbr("bc1fl not taken, slot skipped", 0x45020004u, 0x254a0001u, 1);
	trapbr("bc1tl taken, sw slot", 0x45030004u, 0xac8a0010u, 1);
}

/* ---- output ---- */
static void wr_asm(FILE *o)
{
	int i;
	fprintf(o, "/* generated by emu/tests/genvec: do not edit */\n#include \"vecmac.h\"\n\t.set noreorder\n\t.set noat\n\t.text\n");
	fprintf(o, "TAB_BEGIN(vtab)\n");
	for (i = 0; i < nall; i++) {
		struct spec *s = &all[i];
		fprintf(o, "\n/* %s: %s */\n\t.p2align 3\n\t.globl v_%d\n\t.ent v_%d\nv_%d:\n\tVPRO\n", s->v.group, s->v.name, i, i, i);
		if (s->v.mem)
			fprintf(o, "\tMEMON\n");
		if (s->btype == B_NONE)
			fprintf(o, "\tEMU(0x%08x)\n", s->w);
		else {
			fprintf(o, "\t.globl v_%d_br\nv_%d_br:\n", i, i);
			if (s->btype == B_WORD)
				fprintf(o, "\t.word 0x%08x\n", s->br);
			else if (s->btype == B_TRAPBR)
				fprintf(o, "\tEMU(0x%08x)\n", s->br);
			else
				fprintf(o, "\t%s v_%d_tgt\n", s->btype == B_J ? "j" : "jal", i);
			if (s->btype == B_TRAPBR)
				fprintf(o, "\t.word 0x%08x\n", s->w);
			else
				fprintf(o, "\tEMU(0x%08x)\n", s->w);
			fprintf(o, "\tsw $0, VIO_PATH($29)\n\tb 2f\n\tnop\n\t.globl v_%d_tgt\nv_%d_tgt:\n"
			           "\tsw $29, VIO_PATH($29)\n2:\n",
			        i, i);
		}
		if (s->v.mem)
			fprintf(o, "\tMEMOFF\n");
		fprintf(o, "\tVEPI\n\t.end v_%d\n", i);
	}
	fprintf(o, "TAB_END(vtab)\n");
}

static void arr64(FILE *o, const char *n, const uint64_t *a, int k)
{
	int i;
	fprintf(o, ".%s = {", n);
	for (i = 0; i < k; i++)
		fprintf(o, "%s0x%llxull", i ? "," : "", (unsigned long long)a[i]);
	fprintf(o, "},\n");
}
static void arr32(FILE *o, const char *n, const uint32_t *a, int k)
{
	int i;
	fprintf(o, ".%s = {", n);
	for (i = 0; i < k; i++)
		fprintf(o, "%s0x%x", i ? "," : "", a[i]);
	fprintf(o, "},\n");
}
static void arr8(FILE *o, const char *n, const uint8_t *a, int k)
{
	int i;
	fprintf(o, ".%s = {", n);
	for (i = 0; i < k; i++)
		fprintf(o, "%s%u", i ? "," : "", a[i]);
	fprintf(o, "},\n");
}

static void wr_hdr(FILE *o)
{
	int i;
	fprintf(o, "/* generated by emu/tests/genvec: do not edit */\n#include \"vio.h\"\n");
	for (i = 0; i < nall; i++) {
		fprintf(o, "extern void v_%d(struct vio *);\n", i);
		if (all[i].btype != B_NONE)
			fprintf(o, "extern const char v_%d_br[], v_%d_tgt[];\n", i, i);
	}
	fprintf(o, "#define NVEC %d\nstatic const struct vec vecs[NVEC] = {\n", nall);
	for (i = 0; i < nall; i++) {
		struct vec *v = &all[i].v;
		fprintf(o, "{\n.group = \"%s\", .name = \"%s\", .fn = v_%d,\n", v->group, v->name, i);
		if (all[i].btype != B_NONE)
			fprintf(o, ".br = v_%d_br, .tgt = v_%d_tgt,\n", i, i);
		fprintf(o, ".mem = %u,\n", v->mem);
		arr8(o, "kin", v->kin, 32);
		arr8(o, "kout", v->kout, 32);
		arr64(o, "gin", v->gin, 32);
		arr64(o, "gout", v->gout, 32);
		fprintf(o, ".hi_in = 0x%llxull, .lo_in = 0x%llxull, .hi_out = 0x%llxull, .lo_out = 0x%llxull,\n",
		        (unsigned long long)v->hi_in, (unsigned long long)v->lo_in, (unsigned long long)v->hi_out,
		        (unsigned long long)v->lo_out);
		arr32(o, "fin", v->fin, 32);
		arr32(o, "fout", v->fout, 32);
		fprintf(o, ".fcsr_in = 0x%x, .c_out = %u, .hwfl_out = 0x%x, .f31_in = 0x%x, .f31_out = 0x%x,\n", v->fcsr_in, v->c_out, v->hwfl_out,
		        v->f31_in, v->f31_out);
		arr64(o, "mem_in", v->mem_in, 4);
		arr64(o, "mem_out", v->mem_out, 4);
		fprintf(o, ".llbit_in = %u, .llbit_out = %u, .path = %u, .ntrap = %u, .count = %u, .rbkind = %u, .lokind = %u,\n",
		        v->llbit_in, v->llbit_out, v->path, v->ntrap, v->count, v->rbkind, v->lokind);
		fprintf(o, ".result = 0x%x, .rcode = %u, .rbadv = 0x%x, .rflags = %u,\n},\n", v->result, v->rcode, v->rbadv,
		        v->rflags);
	}
	fprintf(o, "};\n");
}

int main(int argc, char **argv)
{
	FILE *a, *h;
	if (argc != 3) {
		fprintf(stderr, "usage: genvec OUT.S OUT.h\n");
		return 2;
	}
	g_llsc();
	g_muldiv();
	g_fpu();
	g_ldst();
	g_ds();
	g_raise();
	g_memfp();
	a = fopen(argv[1], "w");
	h = fopen(argv[2], "w");
	if (!a || !h)
		return 1;
	wr_asm(a);
	wr_hdr(h);
	fclose(a);
	fclose(h);
	fprintf(stderr, "genvec: %d vectors\n", nall);
	return 0;
}
