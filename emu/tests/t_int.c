/* DMULT, DMULTU, DDIV, DDIVU against __int128 and host division. */
#include "harness.h"

static uint64_t rs = 0x243f6a8885a308d3ull;
static uint64_t rnd(void)
{
	rs ^= rs << 13;
	rs ^= rs >> 7;
	rs ^= rs << 17;
	return rs;
}

static uint64_t gen(void)
{
	static const uint64_t sp[] = {0, 1, 2, 3, ~0ull, ~0ull - 1, 1ull << 63, (1ull << 63) - 1, (1ull << 63) + 1,
	                              0xffffffffull, 0x100000000ull, 0xffffffff80000000ull, 0x7fffffffull};
	switch (rnd() % 4) {
	case 0: return sp[rnd() % (sizeof(sp) / 8)];
	case 1: return rnd() >> (rnd() % 64);
	case 2: return -(rnd() >> (rnd() % 64));
	default: return rnd();
	}
}

/* runs funct fn (0x1c..0x1f) with rs = $5 = a, rt = $6 = b */
static int run(uint32_t fn, uint64_t a, uint64_t b, uint64_t *hi, uint64_t *lo, int user)
{
	static struct hctx c;
	int r;
	h_reset();
	h_code(0x2000, 0x00a60000u | fn);
	h_frame(&c, 0x2000, 0, R59EMU_EXC_RI);
	if (user)
		c.f.status |= 0x10;
	c.f.gpr[5][0] = a;
	c.f.gpr[6][0] = b;
	c.f.gpr[5][1] = 0x5555;
	c.f.hi = 0x1111;
	c.f.lo = 0x2222;
	c.f.hi1 = 0x3333;
	r = r59emu_handle(&c.f);
	*hi = c.f.hi;
	*lo = c.f.lo;
	if (c.f.hi1 != 0x3333 || c.f.gpr[5][1] != 0x5555 || (r == 0 && c.f.epc != 0x2004))
		r = 99;
	return r;
}

int t_int(void)
{
	struct tgroup g = {"dmult-ddiv"};
	int i, r;
	uint64_t hi, lo;
	for (i = 0; i < 200000; i++) {
		uint64_t a = gen(), b = gen();
		__int128 ps = (__int128)(int64_t)a * (int64_t)b;
		unsigned __int128 pu = (unsigned __int128)a * b;
		r = run(0x1c, a, b, &hi, &lo, 0);
		t_check(&g, r == 0 && hi == (uint64_t)(ps >> 64) && lo == (uint64_t)ps, "dmult %016llx %016llx",
		        (unsigned long long)a, (unsigned long long)b);
		r = run(0x1d, a, b, &hi, &lo, 0);
		t_check(&g, r == 0 && hi == (uint64_t)(pu >> 64) && lo == (uint64_t)pu, "dmultu %016llx %016llx",
		        (unsigned long long)a, (unsigned long long)b);
		if (b == 0)
			continue;
		r = run(0x1f, a, b, &hi, &lo, 0);
		t_check(&g, r == 0 && lo == a / b && hi == a % b, "ddivu %016llx %016llx", (unsigned long long)a,
		        (unsigned long long)b);
		if (a == 1ull << 63 && b == ~0ull)
			continue;
		r = run(0x1e, a, b, &hi, &lo, 0);
		t_check(&g, r == 0 && lo == (uint64_t)((int64_t)a / (int64_t)b) && hi == (uint64_t)((int64_t)a % (int64_t)b),
		        "ddiv %016llx %016llx", (unsigned long long)a, (unsigned long long)b);
	}
	/* documented choices for the undefined cases */
	r = run(0x1e, 5, 0, &hi, &lo, 0);
	t_check(&g, r == 0 && lo == ~0ull && hi == 5, "ddiv 5/0");
	r = run(0x1e, -5ull, 0, &hi, &lo, 0);
	t_check(&g, r == 0 && lo == 1 && hi == -5ull, "ddiv -5/0");
	r = run(0x1f, 7, 0, &hi, &lo, 0);
	t_check(&g, r == 0 && lo == ~0ull && hi == 7, "ddivu 7/0");
	r = run(0x1e, 1ull << 63, ~0ull, &hi, &lo, 0);
	t_check(&g, r == 0 && lo == 1ull << 63 && hi == 0, "ddiv min/-1");
	/* user mode: R4000 with UX = 0 gives RI */
	r = run(0x1c, 2, 3, &hi, &lo, 1);
	t_check(&g, r == R59EMU_NOTMINE && hi == 0x1111 && lo == 0x2222, "dmult in user mode not mine");
	/* rd != 0: not an R4000 encoding */
	{
		static struct hctx c;
		h_reset();
		h_code(0x2000, 0x00a6401cu);
		h_frame(&c, 0x2000, 0, R59EMU_EXC_RI);
		t_check(&g, r59emu_handle(&c.f) == R59EMU_NOTMINE, "dmult with rd != 0 not mine");
	}
	t_report(&g);
	return 0;
}
