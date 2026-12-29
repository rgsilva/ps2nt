/* Delay-slot emulation: a hand-checked table of branches, and trapped BC1x (memory FP mode). */
#include <string.h>
#include "harness.h"

#define PC 0x00401000u
#define DS_RA 0x03ed001du /* dmultu $31, $13: LO = $31 as the slot sees it */
#define NOLINK 0

struct bcase {
	const char *name;
	uint32_t pc, br;
	uint64_t s, t; /* $8, $9 */
	int c;         /* FP condition bit */
	int res;       /* expected result */
	uint32_t epc;  /* expected new EPC */
	int link;      /* register that gets pc + 8 */
};

static const struct bcase tab[] = {
	{"beq taken", PC, 0x11090010u, 5, 5, 0, 0, 0x00401044u, NOLINK},
	{"beq not taken", PC, 0x11090010u, 5, 6, 0, 0, 0x00401008u, NOLINK},
	{"beq 64-bit compare", PC, 0x11090010u, 5, 0x100000005ull, 0, 0, 0x00401008u, NOLINK},
	{"beq backward", PC, 0x1109fff0u, 1, 1, 0, 0, 0x00400fc4u, NOLINK},
	{"bne taken", PC, 0x15090010u, 5, 6, 0, 0, 0x00401044u, NOLINK},
	{"bne not taken", PC, 0x15090010u, 7, 7, 0, 0, 0x00401008u, NOLINK},
	{"blez 0", PC, 0x19000010u, 0, 0, 0, 0, 0x00401044u, NOLINK},
	{"blez 1", PC, 0x19000010u, 1, 0, 0, 0, 0x00401008u, NOLINK},
	{"blez -1", PC, 0x19000010u, ~0ull, 0, 0, 0, 0x00401044u, NOLINK},
	{"blez 2^63", PC, 0x19000010u, 1ull << 63, 0, 0, 0, 0x00401044u, NOLINK},
	{"bgtz 1", PC, 0x1d000010u, 1, 0, 0, 0, 0x00401044u, NOLINK},
	{"bgtz 0", PC, 0x1d000010u, 0, 0, 0, 0, 0x00401008u, NOLINK},
	{"beql taken", PC, 0x51090010u, 3, 3, 0, 0, 0x00401044u, NOLINK},
	{"bnel taken", PC, 0x55090010u, 3, 4, 0, 0, 0x00401044u, NOLINK},
	{"blezl taken", PC, 0x59000010u, ~0ull, 0, 0, 0, 0x00401044u, NOLINK},
	{"bgtzl taken", PC, 0x5d000010u, 9, 0, 0, 0, 0x00401044u, NOLINK},
	{"bltz taken", PC, 0x05000010u, ~0ull, 0, 0, 0, 0x00401044u, NOLINK},
	{"bltz not taken", PC, 0x05000010u, 0, 0, 0, 0, 0x00401008u, NOLINK},
	{"bgez 0 taken", PC, 0x05010010u, 0, 0, 0, 0, 0x00401044u, NOLINK},
	{"bgez -1 not taken", PC, 0x05010010u, ~0ull, 0, 0, 0, 0x00401008u, NOLINK},
	{"bltzl taken", PC, 0x05020010u, ~0ull, 0, 0, 0, 0x00401044u, NOLINK},
	{"bgezl taken", PC, 0x05030010u, 4, 0, 0, 0, 0x00401044u, NOLINK},
	{"bltzal not taken, links", PC, 0x05100010u, 1, 0, 0, 0, 0x00401008u, 31},
	{"bltzal taken", PC, 0x05100010u, ~0ull, 0, 0, 0, 0x00401044u, 31},
	{"bgezal taken", PC, 0x05110010u, 0, 0, 0, 0, 0x00401044u, 31},
	{"bltzall taken", PC, 0x05120010u, -5ull, 0, 0, 0, 0x00401044u, 31},
	{"bgezall taken", PC, 0x05130010u, 5, 0, 0, 0, 0x00401044u, 31},
	{"j", PC, 0x08123456u, 0, 0, 0, 0, 0x0048d158u, NOLINK},
	{"j in kseg0", 0x80401000u, 0x08123456u, 0, 0, 0, 0, 0x8048d158u, NOLINK},
	{"j at end of 256MB region", 0x8ffffffcu, 0x08000010u, 0, 0, 0, 0, 0x90000040u, NOLINK},
	{"jal", PC, 0x0c123456u, 0, 0, 0, 0, 0x0048d158u, 31},
	{"jr", PC, 0x01000008u, 0xffffffff80001230ull, 0, 0, 0, 0x80001230u, NOLINK},
	{"jalr $9, $8", PC, 0x01004809u, 0x00402000u, 0, 0, 0, 0x00402000u, 9},
	{"jalr $31, $8", PC, 0x0100f809u, 0x00402000u, 0, 0, 0, 0x00402000u, 31},
	{"bc1t C=1", PC, 0x45010010u, 0, 0, 1, 0, 0x00401044u, NOLINK},
	{"bc1t C=0", PC, 0x45010010u, 0, 0, 0, 0, 0x00401008u, NOLINK},
	{"bc1f C=0", PC, 0x45000010u, 0, 0, 0, 0, 0x00401044u, NOLINK},
	{"bc1f C=1", PC, 0x45000010u, 0, 0, 1, 0, 0x00401008u, NOLINK},
	{"bc1tl C=1", PC, 0x45030010u, 0, 0, 1, 0, 0x00401044u, NOLINK},
	{"bc1fl C=0", PC, 0x45020010u, 0, 0, 0, 0, 0x00401044u, NOLINK},
	{"bc1t cc=1", PC, 0x45050010u, 0, 0, 1, R59EMU_NOTMINE, PC, NOLINK},
	{"bc0t", PC, 0x41010010u, 0, 0, 0, R59EMU_NOTMINE, PC, NOLINK},
	{"addu at EPC", PC, 0x01095021u, 0, 0, 0, R59EMU_NOTMINE, PC, NOLINK},
};

static uint8_t mem[64];

int t_branch(void)
{
	struct tgroup g = {"branch-ds"}, m = {"bc1-mem"};
	static struct hctx c;
	unsigned i;
	int r;

	for (i = 0; i < sizeof(tab) / sizeof(tab[0]); i++) {
		const struct bcase *b = &tab[i];
		uint64_t ra = 0x1234, lo;
		h_reset();
		h_code(b->pc, b->br);
		h_code(b->pc + 4, DS_RA);
		h_frame(&c, b->pc, 1, R59EMU_EXC_RI);
		c.f.gpr[8][0] = b->s;
		c.f.gpr[9][0] = b->t;
		c.f.gpr[13][0] = 1;
		c.f.gpr[31][0] = ra;
		h_fcsr = 0x01000001u | (b->c ? 0x00800000u : 0);
		r = r59emu_handle(&c.f);
		lo = b->link == 31 ? (uint64_t)(int64_t)(int32_t)(b->pc + 8) : ra;
		if (b->res == 0) {
			int okl = b->link == 0 || c.f.gpr[b->link][0] == (uint64_t)(int64_t)(int32_t)(b->pc + 8);
			t_check(&g, r == 0 && c.f.epc == b->epc && okl && c.f.lo == lo && c.f.hi == 0,
			        "%s: res=%d epc=%08x lo=%016llx", b->name, r, c.f.epc, (unsigned long long)c.f.lo);
		} else
			t_check(&g, r == b->res && c.f.epc == b->pc && c.f.gpr[31][0] == ra && c.f.lo == 0, "%s: res=%d", b->name, r);
	}

	/* DS fault after a jal: link register restored, EPC unchanged */
	h_reset();
	h_region(0x00500000u, sizeof(mem), 0, mem);
	h_code(PC, 0x0c123456u);
	h_code(PC + 4, 0xc08a0001u); /* ll $10, 1($4) */
	h_frame(&c, PC, 1, R59EMU_EXC_RI);
	c.f.gpr[4][0] = 0x00500000u;
	c.f.gpr[31][0] = 0x777;
	r = r59emu_handle(&c.f);
	t_check(&g, r == R59EMU_RAISE && c.f.raise_code == 4 && c.f.raise_badvaddr == 0x00500001u && c.f.epc == PC &&
	                c.f.gpr[31][0] == 0x777 && c.f.raise_flags == 0,
	        "jal + unaligned ll: res=%d code=%u ra=%llx", r, c.f.raise_code, (unsigned long long)c.f.gpr[31][0]);

	/* not an emulated instruction in the slot */
	h_reset();
	h_code(PC, 0x11090010u);
	h_code(PC + 4, 0x01095021u);
	h_frame(&c, PC, 1, R59EMU_EXC_RI);
	t_check(&g, r59emu_handle(&c.f) == R59EMU_NOTMINE && c.f.epc == PC, "beq + addu slot: not mine");

	/* ---- trapped BC1x, FP state in memory (CU1 = 0, CpU) ---- */
	{
		static const struct {
			const char *name;
			uint32_t br, ds;
			int c, res;
			uint32_t epc;
			uint64_t r10;
		} mt[] = {
			{"bc1t taken, addiu slot", 0x45010010u, 0x254a0001u, 1, 0, 0x00401044u, 0x101},
			{"bc1t not taken: slot runs natively", 0x45010010u, 0x254a0001u, 0, 0, PC + 4, 0x100},
			{"bc1tl not taken: slot skipped", 0x45030010u, 0x254a0001u, 0, 0, PC + 8, 0x100},
			{"bc1f taken, nop slot", 0x45000010u, 0, 0, 0, 0x00401044u, 0x100},
			{"bc1f taken, lw slot", 0x45000010u, 0x8c8a0004u, 0, 0, 0x00401044u, 0x44332211},
			{"bc1f taken, sw slot", 0x45000010u, 0xac8a0008u, 0, 0, 0x00401044u, 0x100},
			{"bc1f taken, daddiu slot", 0x45000010u, 0x654affffu, 0, 0, 0x00401044u, 0xff},
			{"bc1f taken, unaligned lw slot", 0x45000010u, 0x8c8a0002u, 0, R59EMU_RAISE, PC, 0x100},
			{"bc1f taken, lwl slot (not handled)", 0x45000010u, 0x888a0002u, 0, R59EMU_NOTMINE, PC, 0x100},
			{"bc1f taken, add overflow slot", 0x45000010u, 0x018b5020u, 0, R59EMU_RAISE, PC, 0x100},
			{"bc1f taken, branch in slot", 0x45000010u, 0x10000003u, 0, R59EMU_NOTMINE, PC, 0x100},
		};
		for (i = 0; i < sizeof(mt) / sizeof(mt[0]); i++) {
			memset(mem, 0, sizeof(mem));
			mem[4] = 0x11;
			mem[5] = 0x22;
			mem[6] = 0x33;
			mem[7] = 0x44;
			h_reset();
			h_region(0x00500000u, sizeof(mem), 0, mem);
			h_code(PC, mt[i].br);
			h_code(PC + 4, mt[i].ds);
			h_frame(&c, PC, 0, R59EMU_EXC_CPU);
			c.f.status &= ~0x20000000u;
			c.fpu.fcr31 = mt[i].c ? 0x00800000u : 0;
			c.f.gpr[4][0] = 0x00500000u;
			c.f.gpr[10][0] = 0x100;
			c.f.gpr[11][0] = 0x7fffffff;
			c.f.gpr[12][0] = 1;
			r = r59emu_handle(&c.f);
			t_check(&m, r == mt[i].res && c.f.epc == mt[i].epc && c.f.gpr[10][0] == mt[i].r10 &&
			                (r != R59EMU_RAISE || c.f.raise_flags == R59EMU_RF_BD) &&
			                (mt[i].ds != 0xac8a0008u || (mem[8] == 0x00 && mem[9] == 0x01)),
			        "%s: res=%d epc=%08x r10=%llx flags=%x", mt[i].name, r, c.f.epc,
			        (unsigned long long)c.f.gpr[10][0], c.f.raise_flags);
		}
		/* mov.d in the slot of a trapped bc1t */
		h_reset();
		h_code(PC, 0x45010010u);
		h_code(PC + 4, 0x46201086u); /* mov.d $f2, $f2 -> use fd 2, fs 2; then check */
		h_frame(&c, PC, 0, R59EMU_EXC_CPU);
		c.f.status &= ~0x20000000u;
		c.fpu.fcr31 = 0x00800000u;
		c.fpu.fpr[2] = 1;
		c.fpu.fpr[3] = 2;
		h_code(PC + 4, 0x46201106u); /* mov.d $f4, $f2 */
		r = r59emu_handle(&c.f);
		t_check(&m, r == 0 && c.fpu.fpr[4] == 1 && c.fpu.fpr[5] == 2 && c.f.epc == 0x00401044u, "bc1t + mov.d slot");
	}
	t_report(&g);
	t_report(&m);
	return 0;
}
