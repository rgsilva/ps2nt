/* LL/SC, LDC1/SDC1 and memory faults: no side effects on failure. */
#include <stddef.h>
#include <string.h>
#include "harness.h"

#define MEMVA 0x00500000u
#define ROVA  0x00600000u
#define INVA  0x00700000u
#define BUSVA 0x00800000u
#define PC    0x00401000u

static uint8_t mem[64], rom[64], inval[64], bus[64];
static struct hctx c;

static void setup(uint32_t w, unsigned code)
{
	int i;
	h_reset();
	h_region(MEMVA, sizeof(mem), 0, mem);
	h_region(ROVA, sizeof(rom), HM_RO, rom);
	h_region(INVA, sizeof(inval), HM_INVAL, inval);
	h_region(BUSVA, sizeof(bus), HM_BUS, bus);
	h_code(PC, w);
	h_frame(&c, PC, 0, code);
	for (i = 1; i < 32; i++) {
		c.f.gpr[i][0] = 0x1000 + i;
		c.f.gpr[i][1] = 0xabcd0000 + i;
	}
	c.f.gpr[4][0] = MEMVA;
	for (i = 0; i < 32; i++)
		h_fpr[i] = 0xf0000000u + i;
	for (i = 0; i < (int)sizeof(mem); i++)
		mem[i] = (uint8_t)(0x80 + i);
}

static int upper_ok(void)
{
	int i;
	for (i = 1; i < 32; i++)
		if (c.f.gpr[i][1] != 0xabcd0000u + i)
			return 0;
	return 1;
}

static int run(void)
{
	return r59emu_handle(&c.f);
}

#define LL(rt, off, base) (0xc0000000u | (base) << 21 | (rt) << 16 | ((off) & 0xffff))
#define SC(rt, off, base) (0xe0000000u | (base) << 21 | (rt) << 16 | ((off) & 0xffff))
#define LLD(rt, off, base) (0xd0000000u | (base) << 21 | (rt) << 16 | ((off) & 0xffff))
#define SCD(rt, off, base) (0xf0000000u | (base) << 21 | (rt) << 16 | ((off) & 0xffff))
#define LDC1(ft, off, base) (0xd4000000u | (base) << 21 | (ft) << 16 | ((off) & 0xffff))
#define SDC1(ft, off, base) (0xf4000000u | (base) << 21 | (ft) << 16 | ((off) & 0xffff))
#define LWC1(ft, off, base) (0xc4000000u | (base) << 21 | (ft) << 16 | ((off) & 0xffff))
#define SWC1(ft, off, base) (0xe4000000u | (base) << 21 | (ft) << 16 | ((off) & 0xffff))

/* frame bytes up to the output fields: must be unchanged when nothing happens */
static struct r59emu_frame snap;
static void take(void)
{
	snap = c.f;
}
static int same(void)
{
	return !memcmp(&snap, &c.f, offsetof(struct r59emu_frame, result));
}

int t_mem(void)
{
	struct tgroup g = {"llsc-mem"};
	int r;
	uint64_t v;

	/* LL: sign-extended load, link set */
	setup(LL(8, 4, 4), R59EMU_EXC_RI);
	r = run();
	t_check(&g, r == 0 && c.f.gpr[8][0] == 0xffffffff87868584ull && c.st.llbit == 1 && c.f.epc == PC + 4 && upper_ok(),
	        "ll: %llx", (unsigned long long)c.f.gpr[8][0]);
	/* SC with link: store, rt = 1, link cleared */
	h_code(PC + 4, SC(9, 4, 4));
	c.f.gpr[9][0] = 0x1122334455667788ull;
	c.f.cause = R59EMU_EXC_RI << 2;
	r = run();
	t_check(&g, r == 0 && c.f.gpr[9][0] == 1 && mem[4] == 0x88 && mem[7] == 0x55 && mem[8] == 0x88 && c.st.llbit == 0 &&
	                c.f.epc == PC + 8,
	        "sc ok");
	/* SC again: fails, no store */
	h_code(PC + 8, SC(10, 4, 4));
	c.f.gpr[10][0] = 0x99;
	r = run();
	t_check(&g, r == 0 && c.f.gpr[10][0] == 0 && mem[4] == 0x88 && h_nstore == 1, "sc without link fails");
	/* LL, clear_link (another exception), SC fails */
	setup(LL(8, 0, 4), R59EMU_EXC_RI);
	run();
	r59emu_clear_link(&c.st);
	h_code(PC + 4, SC(8, 0, 4));
	r = run();
	t_check(&g, r == 0 && c.f.gpr[8][0] == 0 && mem[0] == 0x80, "ll, clear_link, sc fails");
	/* LLD / SCD */
	setup(LLD(8, 8, 4), R59EMU_EXC_RI);
	r = run();
	t_check(&g, r == 0 && c.f.gpr[8][0] == 0x8f8e8d8c8b8a8988ull && c.st.llbit, "lld");
	h_code(PC + 4, SCD(8, 8, 4));
	c.f.gpr[8][0] = 0x0102030405060708ull;
	r = run();
	t_check(&g, r == 0 && c.f.gpr[8][0] == 1 && mem[8] == 0x08 && mem[15] == 0x01, "scd");
	/* negative offset, base + offset wraps in 32 bits */
	setup(LL(8, -4, 5), R59EMU_EXC_RI);
	c.f.gpr[5][0] = MEMVA + 8;
	r = run();
	t_check(&g, r == 0 && c.f.gpr[8][0] == 0xffffffff87868584ull, "ll -4(base)");

	/* faults: nothing changes */
	setup(LL(8, 2, 4), R59EMU_EXC_RI);
	take();
	r = run();
	t_check(&g, r == R59EMU_RAISE && c.f.raise_code == 4 && c.f.raise_badvaddr == MEMVA + 2 && same() && !c.st.llbit,
	        "ll unaligned: AdEL");
	setup(SC(8, 2, 4), R59EMU_EXC_RI);
	take();
	r = run();
	t_check(&g, r == R59EMU_RAISE && c.f.raise_code == 5 && same(), "sc unaligned, no link: AdES");
	setup(LLD(8, 4, 4), R59EMU_EXC_RI);
	take();
	r = run();
	t_check(&g, r == R59EMU_RAISE && c.f.raise_code == 4 && same(), "lld 4-aligned: AdEL");
	setup(SC(8, 0, 4), R59EMU_EXC_RI);
	c.f.gpr[4][0] = ROVA;
	c.st.llbit = 1;
	take();
	r = run();
	t_check(&g, r == R59EMU_RAISE && c.f.raise_code == 1 && c.f.raise_badvaddr == ROVA && same() && rom[0] == 0 && c.st.llbit,
	        "sc read-only: Mod");
	setup(LL(8, 0, 4), R59EMU_EXC_RI);
	c.f.gpr[4][0] = 0x00900000u;
	take();
	r = run();
	t_check(&g, r == R59EMU_RAISE && c.f.raise_code == 2 && c.f.raise_flags == R59EMU_RF_REFILL && same(),
	        "ll unmapped: TLBL refill");
	setup(LL(8, 0, 4), R59EMU_EXC_RI);
	c.f.gpr[4][0] = INVA;
	take();
	r = run();
	t_check(&g, r == R59EMU_RAISE && c.f.raise_code == 2 && c.f.raise_flags == 0 && same(), "ll invalid: TLBL");
	setup(SC(8, 0, 4), R59EMU_EXC_RI);
	c.f.gpr[4][0] = INVA;
	c.st.llbit = 1;
	r = run();
	t_check(&g, r == R59EMU_RAISE && c.f.raise_code == 3 && c.f.raise_flags == 0, "sc invalid: TLBS");
	setup(LL(8, 0, 4), R59EMU_EXC_RI);
	c.f.gpr[4][0] = BUSVA;
	r = run();
	t_check(&g, r == R59EMU_RAISE && c.f.raise_code == 7, "ll bus error: DBE");
	setup(LL(8, 0, 4), R59EMU_EXC_RI);
	c.f.status |= 0x10;
	c.f.gpr[4][0] = 0x80001000u;
	take();
	r = run();
	t_check(&g, r == R59EMU_RAISE && c.f.raise_code == 4 && c.f.raise_badvaddr == 0x80001000u && same(),
	        "user ll from kseg0: AdEL");
	setup(LL(8, 0, 4), R59EMU_EXC_RI);
	c.f.status |= 0x10;
	r = run();
	t_check(&g, r == 0 && c.f.gpr[8][0] == 0xffffffff83828180ull, "user ll from kuseg");
	setup(LLD(8, 0, 4), R59EMU_EXC_RI);
	c.f.status |= 0x10;
	take();
	t_check(&g, run() == R59EMU_NOTMINE && same(), "user lld: not mine (UX=0)");

	/* LDC1 / SDC1, hardware registers */
	setup(LDC1(4, 8, 4), R59EMU_EXC_RI);
	r = run();
	t_check(&g, r == 0 && h_fpr[4] == 0x8b8a8988u && h_fpr[5] == 0x8f8e8d8cu && h_fpr[6] == 0xf0000006u, "ldc1");
	setup(SDC1(30, 16, 4), R59EMU_EXC_RI);
	r = run();
	t_check(&g, r == 0 && mem[16] == 0x1e && mem[19] == 0xf0 && mem[20] == 0x1f && mem[23] == 0xf0 && mem[24] == 0x98,
	        "sdc1 $f30");
	setup(LDC1(4, 4, 4), R59EMU_EXC_RI);
	take();
	r = run();
	t_check(&g, r == R59EMU_RAISE && c.f.raise_code == 4 && h_fpr[4] == 0xf0000004u && same(), "ldc1 4-aligned: AdEL");
	setup(SDC1(4, 0, 4), R59EMU_EXC_RI);
	c.f.gpr[4][0] = ROVA;
	r = run();
	t_check(&g, r == R59EMU_RAISE && c.f.raise_code == 1 && rom[0] == 0, "sdc1 read-only: Mod");
	setup(LDC1(4, 0, 4), R59EMU_EXC_RI);
	c.f.gpr[4][0] = 0x00900000u;
	r = run();
	t_check(&g, r == R59EMU_RAISE && c.f.raise_code == 2 && h_fpr[4] == 0xf0000004u && h_fpr[5] == 0xf0000005u,
	        "ldc1 refill: regs unchanged");
	setup(LDC1(5, 8, 4), R59EMU_EXC_RI);
	r = run();
	t_check(&g, r == 0 && h_fpr[4] == 0x8b8a8988u && h_fpr[5] == 0x8f8e8d8cu && h_fpr[6] == 0xf0000006u,
	        "ldc1 odd ft: the pair $f4:$f5");
	setup(SDC1(31, 16, 4), R59EMU_EXC_RI);
	r = run();
	t_check(&g, r == 0 && mem[16] == 0x1e && mem[19] == 0xf0 && mem[20] == 0x1f && mem[23] == 0xf0 && mem[24] == 0x98,
	        "sdc1 odd ft: the pair $f30:$f31");
	/* memory FP mode: LWC1 / SWC1 trap with CpU */
	setup(LWC1(7, 4, 4), R59EMU_EXC_CPU);
	c.f.status &= ~0x20000000u;
	r = run();
	t_check(&g, r == 0 && c.fpu.fpr[7] == 0x87868584u && h_fpr[7] == 0xf0000007u, "lwc1 mem mode");
	setup(SWC1(7, 4, 4), R59EMU_EXC_CPU);
	c.f.status &= ~0x20000000u;
	c.fpu.fpr[7] = 0x01020304u;
	r = run();
	t_check(&g, r == 0 && mem[4] == 4 && mem[7] == 1, "swc1 mem mode");
	setup(LDC1(2, 0, 4), R59EMU_EXC_RI);
	c.f.status &= ~0x20000000u;
	r = run();
	t_check(&g, r == 0 && c.fpu.fpr[2] == 0x83828180u && c.fpu.fpr[3] == 0x87868584u, "ldc1 mem mode");

	/* LL in the delay slot of beql (NT retry loop): goes to the target */
	setup(0x5009fffdu, R59EMU_EXC_RI); /* beql zero, t1, -3 */
	h_code(PC + 4, LL(2, 0, 4));
	c.f.cause |= 0x80000000u;
	c.f.gpr[9][0] = 0;
	r = run();
	t_check(&g, r == 0 && c.f.epc == PC + 4 - 12 && c.f.gpr[2][0] == 0xffffffff83828180ull && c.st.llbit,
	        "beql + ll slot: epc=%08x", c.f.epc);

	/* not mine: other codes, other instructions; frame untouched */
	setup(LL(8, 0, 4), 8);
	take();
	t_check(&g, run() == R59EMU_NOTMINE && same(), "syscall code: not mine");
	setup(0x7c000000u, R59EMU_EXC_RI);
	take();
	t_check(&g, run() == R59EMU_NOTMINE && same() && c.st.count == 0, "unknown word: not mine");
	setup(LL(8, 0, 4), R59EMU_EXC_CPU);
	take();
	t_check(&g, run() == R59EMU_NOTMINE && same(), "ll with CpU code: not mine");
	setup(0x0000000cu, R59EMU_EXC_RI);
	take();
	t_check(&g, run() == R59EMU_NOTMINE && same(), "syscall word with RI code: not mine");
	setup(LL(8, 0, 4), R59EMU_EXC_RI);
	run();
	t_check(&g, c.st.count == 1, "count");
	(void)v;
	t_report(&g);
	return 0;
}
