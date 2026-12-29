/* Hand-checked COP1 cases: NaN rules, traps, FCR31, moves, decode limits. */
#include <string.h>
#include "harness.h"

#define COP1(fmt, ft, fs, fd, fn) (0x44000000u | (fmt) << 21 | (ft) << 16 | (fs) << 11 | (fd) << 6 | (fn))
#define D_ 17
#define S_ 16
#define DNAN 0x7ff7ffffffffffffull
#define SNAN_D 0x7ff8000000000001ull /* legacy: top fraction bit set = signaling */
#define QNAN_D 0x7ff0000000000123ull
#define ONE 0x3ff0000000000000ull

static struct hctx X;
static uint32_t *fpr;

/* set up a trap on w at 0x1000; mem: CU1 = 0 */
static void setup(int mem, uint32_t w, uint32_t fcr31)
{
	int i, cpu = mem && ((w >> 26) == 0x11) && (((w >> 21) & 31) != D_) && (((w >> 21) & 31) != 21);
	h_reset();
	h_code(0x1000, w);
	h_frame(&X, 0x1000, 0, cpu ? R59EMU_EXC_CPU : R59EMU_EXC_RI);
	if (mem)
		X.f.status &= ~0x20000000u;
	fpr = mem ? X.fpu.fpr : h_fpr;
	for (i = 0; i < 32; i++)
		fpr[i] = 0xdead0000u + i;
	h_fcsr = 0x01000001u;
	if (mem)
		X.fpu.fcr31 = fcr31;
	else
		X.st.fcr31 = fcr31;
}

static void setd(int n, uint64_t v)
{
	fpr[n] = (uint32_t)v;
	fpr[n + 1] = (uint32_t)(v >> 32);
}

static uint64_t getd(int n)
{
	return (uint64_t)fpr[n + 1] << 32 | fpr[n];
}

static uint32_t f31(int mem)
{
	return mem ? X.fpu.fcr31 : X.st.fcr31;
}

/* binary D op: returns result, *fcr = FCR31 after */
static int dop(int mem, int fn, uint64_t a, uint64_t b, uint32_t fcr, uint64_t *r, uint32_t *fo)
{
	int res;
	setup(mem, COP1(D_, 4, 2, 6, fn), fcr);
	setd(2, a);
	setd(4, b);
	res = r59emu_handle(&X.f);
	*r = getd(6);
	*fo = f31(mem);
	return res;
}

int t_fpu_special(void)
{
	struct tgroup g = {"fpu-special"};
	uint64_t r;
	uint32_t fo;
	int mem, res, cond;

	for (mem = 0; mem < 2; mem++) {
		/* NaN propagation */
		res = dop(mem, 0, SNAN_D, ONE, 0, &r, &fo);
		t_check(&g, res == 0 && r == DNAN && fo == 0x10040, "snan+1 %d %016llx %08x", res, (unsigned long long)r, fo);
		res = dop(mem, 0, QNAN_D, ONE, 0, &r, &fo);
		t_check(&g, res == 0 && r == QNAN_D && fo == 0, "qnan+1 %016llx %08x", (unsigned long long)r, fo);
		res = dop(mem, 2, ONE, QNAN_D | 0x8000000000000000ull, 0, &r, &fo);
		t_check(&g, res == 0 && r == (QNAN_D | 0x8000000000000000ull) && fo == 0, "1*-qnan %016llx", (unsigned long long)r);
		res = dop(mem, 1, QNAN_D, 0x7ff0000000000456ull, 0, &r, &fo);
		t_check(&g, res == 0 && r == QNAN_D, "qnan-qnan takes fs %016llx", (unsigned long long)r);
		res = dop(mem, 0, QNAN_D, SNAN_D, 0, &r, &fo);
		t_check(&g, res == 0 && r == DNAN && fo == 0x10040, "qnan+snan %016llx %08x", (unsigned long long)r, fo);
		res = dop(mem, 1, 0x7ff0000000000000ull, 0x7ff0000000000000ull, 0, &r, &fo);
		t_check(&g, r == DNAN && fo == 0x10040, "inf-inf %016llx %08x", (unsigned long long)r, fo);
		res = dop(mem, 3, 0, 0, 0, &r, &fo);
		t_check(&g, r == DNAN && fo == 0x10040, "0/0 %016llx %08x", (unsigned long long)r, fo);
		res = dop(mem, 3, 0xbff0000000000000ull, 0, 0, &r, &fo);
		t_check(&g, r == 0xfff0000000000000ull && fo == 0x8020, "-1/0 %016llx %08x", (unsigned long long)r, fo);

		/* sqrt, abs, neg, mov */
		setup(mem, COP1(D_, 0, 2, 6, 4), 0);
		setd(2, 0xbff0000000000000ull);
		res = r59emu_handle(&X.f);
		t_check(&g, getd(6) == DNAN && f31(mem) == 0x10040, "sqrt(-1)");
		setup(mem, COP1(D_, 0, 2, 6, 4), 0);
		setd(2, 0x8000000000000000ull);
		res = r59emu_handle(&X.f);
		t_check(&g, getd(6) == 0x8000000000000000ull && f31(mem) == 0, "sqrt(-0)");
		setup(mem, COP1(D_, 0, 2, 6, 5), 0);
		setd(2, SNAN_D | 0x8000000000000000ull);
		res = r59emu_handle(&X.f);
		t_check(&g, getd(6) == DNAN && f31(mem) == 0x10040, "abs(snan)");
		setup(mem, COP1(D_, 0, 2, 6, 7), 0);
		setd(2, QNAN_D);
		res = r59emu_handle(&X.f);
		t_check(&g, getd(6) == QNAN_D && f31(mem) == 0, "neg(qnan) unchanged");
		setup(mem, COP1(D_, 0, 2, 6, 6), 0x3f000);
		setd(2, SNAN_D);
		res = r59emu_handle(&X.f);
		t_check(&g, getd(6) == SNAN_D && f31(mem) == 0x3f000, "mov(snan): no flags, cause kept");
		setup(mem, COP1(D_, 0, 3, 6, 6), 0);
		t_check(&g, r59emu_handle(&X.f) == (mem ? R59EMU_NOTMINE : R59EMU_NOTMINE), "mov.d odd fs");

		/* conversions of NaN and out of range */
		setup(mem, COP1(D_, 0, 2, 7, 32), 0);
		setd(2, QNAN_D);
		r59emu_handle(&X.f);
		t_check(&g, fpr[7] == 0x7fbfffffu && f31(mem) == 0, "cvt.s.d qnan %08x %08x", fpr[7], f31(mem));
		setup(mem, COP1(D_, 0, 2, 7, 32), 0);
		setd(2, SNAN_D);
		r59emu_handle(&X.f);
		t_check(&g, fpr[7] == 0x7fbfffffu && f31(mem) == 0x10040, "cvt.s.d snan");
		setup(mem, COP1(S_, 0, 3, 6, 33), 0);
		fpr[3] = 0x7f800001u;
		r59emu_handle(&X.f);
		t_check(&g, getd(6) == DNAN && f31(mem) == 0, "cvt.d.s qnan");
		setup(mem, COP1(D_, 0, 2, 7, 36), 0);
		setd(2, QNAN_D);
		r59emu_handle(&X.f);
		t_check(&g, fpr[7] == 0x7fffffffu && f31(mem) == 0x10040, "cvt.w.d nan");
		setup(mem, COP1(D_, 0, 2, 7, 13), 0);
		setd(2, 0xfff0000000000000ull);
		r59emu_handle(&X.f);
		t_check(&g, fpr[7] == 0x7fffffffu && f31(mem) == 0x10040, "trunc.w.d -inf");
		setup(mem, COP1(D_, 0, 2, 7, 13), 0);
		setd(2, 0xc1e0000000000000ull);
		r59emu_handle(&X.f);
		t_check(&g, fpr[7] == 0x80000000u && f31(mem) == 0, "trunc.w.d -2^31");
		setup(mem, COP1(D_, 0, 2, 6, 9), 0);
		setd(2, 0x43e0000000000000ull);
		r59emu_handle(&X.f);
		t_check(&g, getd(6) == 0x7fffffffffffffffull && f31(mem) == 0x10040, "trunc.l.d 2^63");

		/* compares with NaN, all 16 conditions */
		for (cond = 0; cond < 16; cond++) {
			int q, c;
			for (q = 0; q < 2; q++) {
				setup(mem, COP1(D_, 4, 2, 0, 48 + cond), 0);
				if (!mem)
					h_fcsr = 0x01000001u | (cond & 1 ? 0 : 0x00800000u);
				else
					X.fpu.fcr31 = cond & 1 ? 0 : 0x00800000u;
				setd(2, ONE);
				setd(4, q ? SNAN_D : QNAN_D);
				res = r59emu_handle(&X.f);
				c = mem ? (X.fpu.fcr31 >> 23) & 1 : (h_fcsr >> 23) & 1;
				t_check(&g, res == 0 && c == (cond & 1) && (f31(mem) & 0x7f07c) == ((q || (cond & 8)) ? 0x10040u : 0),
				        "c.%d.d with %s: c=%d fcr31=%08x", cond, q ? "snan" : "qnan", c, f31(mem));
			}
		}

		/* traps: enabled exceptions; destination, C and flags unchanged, cause set */
		res = dop(mem, 3, 0, 0, 0x800, &r, &fo);
		t_check(&g, res == R59EMU_RAISE && X.f.raise_code == 15 && r == 0xdead0007dead0006ull && fo == 0x10800,
		        "V trap 0/0: %d %016llx %08x", res, (unsigned long long)r, fo);
		res = dop(mem, 3, ONE, 0x4008000000000000ull, 0x80 | 0x4, &r, &fo);
		t_check(&g, res == R59EMU_RAISE && fo == (0x1000 | 0x80 | 0x4), "I trap 1/3: %08x", fo);
		res = dop(mem, 3, ONE, 0x4008000000000000ull, 0x100, &r, &fo);
		t_check(&g, res == 0 && fo == (0x1000 | 0x100 | 0x4), "U enabled, 1/3 no trap: %08x", fo);
		res = dop(mem, 3, ONE, 0, 0x400, &r, &fo);
		t_check(&g, res == R59EMU_RAISE && fo == (0x8000 | 0x400), "Z trap: %08x", fo);
		res = dop(mem, 2, 0x7fefffffffffffffull, 0x4000000000000000ull, 0x200, &r, &fo);
		t_check(&g, res == R59EMU_RAISE && fo == (0x5000 | 0x200), "O trap: %08x", fo);
		res = dop(mem, 2, 0x7fefffffffffffffull, 0x4000000000000000ull, 0x1, &r, &fo);
		t_check(&g, res == 0 && r == 0x7fefffffffffffffull && fo == (0x5000 | 0x14 | 1), "O, RZ: max %016llx %08x",
		        (unsigned long long)r, fo);
		res = dop(mem, 2, 0x0010000000000000ull, 0x3fe0000000000000ull, 0x100, &r, &fo);
		t_check(&g, res == R59EMU_RAISE && fo == (0x2000 | 0x100), "U trap, exact tiny: %08x", fo);
		res = dop(mem, 2, 0x0010000000000000ull, 0x3fe0000000000000ull, 0, &r, &fo);
		t_check(&g, res == 0 && r == 0x0008000000000000ull && fo == 0, "exact tiny, no trap: %016llx %08x",
		        (unsigned long long)r, fo);
		res = dop(mem, 2, 0x8010000000000000ull, 0x3fe0000000000000ull, 0x01000000, &r, &fo);
		t_check(&g, res == 0 && r == 0x8000000000000000ull && fo == (0x01000000 | 0x3000 | 0xc),
		        "FS flush: %016llx %08x", (unsigned long long)r, fo);
		t_check(&g, (mem ? 1 : (h_fcsr == 0x01000009u)), "FS flush: only flag U in the hw fcsr %08x", h_fcsr);
		res = dop(mem, 0, ONE, ONE, 0x3f07c, &r, &fo);
		t_check(&g, res == 0 && fo == 0x7c, "cause cleared by next op: %08x", fo);

		/* c.cond trap leaves C */
		setup(mem, COP1(D_, 4, 2, 0, 48 + 2), 0x800);
		setd(2, ONE);
		setd(4, SNAN_D);
		res = r59emu_handle(&X.f);
		t_check(&g, res == R59EMU_RAISE && (mem ? !(X.fpu.fcr31 & 0x800000) : h_fcsr == 0x01000001u) &&
		                (f31(mem) & 0x3f000) == 0x10000,
		        "c.eq.d snan V trap");
	}

	/* HW mode: c.eq.d sets only bit 23 of the hardware FCR31 */
	setup(0, COP1(D_, 4, 2, 0, 50), 0);
	setd(2, ONE);
	setd(4, ONE);
	h_fcsr = 0x01000001u;
	res = r59emu_handle(&X.f);
	t_check(&g, res == 0 && h_fcsr == 0x01800001u && X.st.fcr31 == 0, "hw c.eq.d true %08x", h_fcsr);

	/* HW mode: the flags of an emulated op go to the hardware FCR31 (R4000 places), sticky.
	 * (unsigned)double of the MS compiler: ctc1 RZ, trunc.w.d, cfc1, andi 0x78 */
	setup(0, COP1(D_, 0, 2, 6, 13), 0); /* trunc.w.d */
	setd(2, 0x41e0000000000000ull);     /* 2^31 */
	res = r59emu_handle(&X.f);
	t_check(&g, res == 0 && fpr[6] == 0x7fffffffu && h_fcsr == 0x01000041u, "hw flag V, trunc.w.d 2^31: %08x", h_fcsr);
	h_frame(&X, 0x1000, 0, R59EMU_EXC_RI);
	setd(2, 0x3ff8000000000000ull);
	res = r59emu_handle(&X.f);
	t_check(&g, res == 0 && fpr[6] == 1 && h_fcsr == 0x01000041u, "hw flag V stays, inexact not shown: %08x", h_fcsr);
	setup(0, COP1(D_, 0, 2, 6, 13), 0);
	setd(2, 0x3ff8000000000000ull);
	res = r59emu_handle(&X.f);
	t_check(&g, res == 0 && fpr[6] == 1 && h_fcsr == 0x01000001u, "hw flags none, trunc.w.d 1.5: %08x", h_fcsr);
	setup(0, COP1(D_, 4, 2, 6, 3), 0); /* div.d 1/0 */
	setd(2, ONE);
	setd(4, 0);
	res = r59emu_handle(&X.f);
	t_check(&g, res == 0 && h_fcsr == 0x01000021u, "hw flag Z, 1/0: %08x", h_fcsr);
	setup(0, COP1(D_, 2, 2, 6, 2), 0); /* mul.d */
	setd(2, 0x7fefffffffffffffull);
	res = r59emu_handle(&X.f);
	t_check(&g, res == 0 && h_fcsr == 0x01000011u, "hw flag O: %08x", h_fcsr);
	setup(0, COP1(D_, 2, 2, 6, 2), 0);
	setd(2, 0x1800000000000001ull);
	res = r59emu_handle(&X.f);
	t_check(&g, res == 0 && h_fcsr == 0x01000009u, "hw flag U: %08x", h_fcsr);
	setup(0, COP1(D_, 4, 2, 0, 60), 0); /* c.lt.d with a NaN */
	setd(2, QNAN_D);
	setd(4, ONE);
	h_fcsr = 0x01800001u;
	res = r59emu_handle(&X.f);
	t_check(&g, res == 0 && h_fcsr == 0x01000041u, "hw c.lt.d NaN: C clear, V: %08x", h_fcsr);
	setup(1, COP1(D_, 4, 2, 6, 3), 0); /* memory mode: hardware FCR31 not used */
	setd(2, ONE);
	setd(4, 0);
	res = r59emu_handle(&X.f);
	t_check(&g, res == 0 && h_fcsr == 0x01000001u, "memory mode leaves the hw fcsr: %08x", h_fcsr);

	/* FCR31 moves: CFC1 / CTC1 (memory mode) */
	setup(1, 0x4442f800u, 0x00800003u); /* cfc1 v0, $31 */
	X.fpu.fcr31 = 0x00800003u;
	res = r59emu_handle(&X.f);
	t_check(&g, res == 0 && X.f.gpr[2][0] == 0x00800003u, "cfc1 $31");
	setup(1, 0x44420000u, 0); /* cfc1 v0, $0 */
	res = r59emu_handle(&X.f);
	t_check(&g, res == 0 && X.f.gpr[2][0] == 0x500, "cfc1 $0");
	setup(1, 0x44c2f800u, 0); /* ctc1 v0, $31 */
	X.f.gpr[2][0] = 0xffffffffu;
	res = r59emu_handle(&X.f);
	t_check(&g, res == R59EMU_RAISE && X.f.raise_code == 15 && X.fpu.fcr31 == 0x0183ffffu && X.f.epc == 0x1000,
	        "ctc1 all ones: raise, written %08x", X.fpu.fcr31);
	setup(1, 0x44c2f800u, 0);
	X.f.gpr[2][0] = 0x00000f83u;
	res = r59emu_handle(&X.f);
	t_check(&g, res == 0 && X.fpu.fcr31 == 0xf83 && X.f.epc == 0x1004, "ctc1 no cause");
	setup(0, 0x44c2f800u, 0); /* hw mode ctc1 (only if it traps): C to hardware */
	X.f.gpr[2][0] = 0x00800002u;
	res = r59emu_handle(&X.f);
	t_check(&g, res == 0 && X.st.fcr31 == 2 && h_fcsr == 0x01800001u, "hw ctc1");

	/* MFC1 MTC1 DMFC1 DMTC1 LWC1 SWC1 (memory mode) */
	setup(1, 0x44023800u, 0); /* mfc1 v0, $f7 */
	fpr[7] = 0x80000001u;
	r59emu_handle(&X.f);
	t_check(&g, X.f.gpr[2][0] == 0xffffffff80000001ull, "mfc1 sign-extends");
	setup(1, 0x44823800u, 0); /* mtc1 v0, $f7 */
	X.f.gpr[2][0] = 0x123456789ull;
	r59emu_handle(&X.f);
	t_check(&g, fpr[7] == 0x23456789u && fpr[6] == 0xdead0006u, "mtc1");
	setup(0, 0x44223000u, 0); /* dmfc1 v0, $f6 */
	setd(6, 0x1122334455667788ull);
	r59emu_handle(&X.f);
	t_check(&g, X.f.gpr[2][0] == 0x1122334455667788ull, "dmfc1");
	setup(0, 0x44a23000u, 0); /* dmtc1 v0, $f6 */
	X.f.gpr[2][0] = 0x8877665544332211ull;
	r59emu_handle(&X.f);
	t_check(&g, getd(6) == 0x8877665544332211ull, "dmtc1");
	setup(0, 0x44223800u, 0); /* dmfc1 v0, $f7: odd = the pair $f6:$f7 (FR = 0) */
	setd(6, 0x1122334455667788ull);
	res = r59emu_handle(&X.f);
	t_check(&g, res == 0 && X.f.gpr[2][0] == 0x1122334455667788ull, "dmfc1 odd");
	setup(0, 0x44a23800u, 0); /* dmtc1 v0, $f7 */
	X.f.gpr[2][0] = 0x8877665544332211ull;
	res = r59emu_handle(&X.f);
	t_check(&g, res == 0 && getd(6) == 0x8877665544332211ull && fpr[8] == 0xdead0008u, "dmtc1 odd");
	setup(1, 0x4422f800u, 0); /* dmfc1 v0, $f31, memory mode */
	setd(30, 0x0102030405060708ull);
	res = r59emu_handle(&X.f);
	t_check(&g, res == 0 && X.f.gpr[2][0] == 0x0102030405060708ull, "dmfc1 $f31 mem mode");
	setup(0, 0x44223000u, 0);
	X.f.status |= 0x10; /* user mode */
	t_check(&g, r59emu_handle(&X.f) == R59EMU_NOTMINE, "dmfc1 in user mode");
	X.st.opts = R59EMU_OPT_USER64;
	t_check(&g, r59emu_handle(&X.f) == R59EMU_HANDLED, "dmfc1 in user mode, USER64");

	/* decode limits and mode selection */
	setup(0, COP1(D_, 0, 2, 6, 33), 0); /* cvt.d.d */
	t_check(&g, r59emu_handle(&X.f) == R59EMU_NOTMINE, "cvt.d.d not mine");
	setup(0, COP1(20, 0, 2, 6, 0), 0); /* add.w */
	t_check(&g, r59emu_handle(&X.f) == R59EMU_NOTMINE, "add.w not mine");
	setup(0, COP1(D_, 4, 2, 1 << 2, 50), 0); /* c.eq.d with cc != 0 */
	t_check(&g, r59emu_handle(&X.f) == R59EMU_NOTMINE, "c.eq.d cc=1 not mine");
	setup(1, COP1(D_, 4, 3, 6, 0), 0); /* add.d odd fs, CpU-mode trap via RI */
	t_check(&g, r59emu_handle(&X.f) == R59EMU_NOTMINE, "add.d odd (RI trap)");
	setup(1, COP1(S_, 4, 2, 6, 0), 0);
	X.f.cause = (11 << 2) | 0x20000000u; /* CE = 2 */
	t_check(&g, r59emu_handle(&X.f) == R59EMU_NOTMINE, "CpU CE=2 not mine");
	setup(1, COP1(S_, 4, 2, 6, 0), 0);
	X.f.fpu = 0;
	t_check(&g, r59emu_handle(&X.f) == R59EMU_NOTMINE, "CpU without memory FP: not mine");
	setup(1, COP1(D_, 4, 2, 6, 0), 0);
	X.f.fpu = 0;
	res = r59emu_handle(&X.f);
	t_check(&g, res == R59EMU_RAISE && X.f.raise_code == 11, "add.d, CU1=0, no memory FP: raise CpU");
	setup(1, COP1(S_, 4, 2, 6, 0), 0);
	X.f.status |= 0x20000000u; /* CpU trap but CU1 = 1: not a memory-mode trap */
	t_check(&g, r59emu_handle(&X.f) == R59EMU_NOTMINE, "CpU with CU1=1 not mine");
	setup(1, COP1(S_, 4, 2, 6, 0x18), 0); /* R5900 adda.s encoding: not R4000 */
	t_check(&g, r59emu_handle(&X.f) == R59EMU_RAISE && X.f.raise_code == 10, "S fn 0x18 after CpU: RI");

	/* single precision in memory mode */
	setup(1, COP1(S_, 4, 2, 6, 0), 0);
	fpr[2] = 0x40300000u; /* 2.75 */
	fpr[4] = 0x3f800000u;
	res = r59emu_handle(&X.f);
	t_check(&g, res == 0 && fpr[6] == 0x40700000u && X.f.epc == 0x1004, "add.s mem");
	setup(1, COP1(S_, 4, 2, 6, 3), 0);
	fpr[2] = 0x3f800000u;
	fpr[4] = 0;
	res = r59emu_handle(&X.f);
	t_check(&g, res == 0 && fpr[6] == 0x7f800000u && X.fpu.fcr31 == 0x8020, "div.s 1/0 IEEE inf");

	t_report(&g);
	return 0;
}
