/* Statistics (PC table weights, class counts) and the instruction word read by the stub (frame.pre). */
#include <string.h>
#include "harness.h"

#define PC 0x1000u
#define LL 0xc0880000u   /* ll $8, 0($4) */
#define SDC1 0xf4820008u /* sdc1 $f2, 8($4) */

static struct hctx X;
static struct r59emu_stats S;
static uint8_t mem[32];

static int run(uint32_t pc, uint32_t code, uint32_t pre, int bd, uint32_t weight)
{
	h_reset();
	h_region(0x2000, 32, 0, mem);
	if (code)
		h_code(pc, code);
	h_frame(&X, pc, bd, R59EMU_EXC_RI);
	X.f.gpr[4][0] = 0x2000;
	X.f.pre = pre;
	X.st.stats = &S;
	S.weight = weight;
	return r59emu_handle(&X.f);
}

static uint32_t pcn(uint32_t pc, uint32_t w)
{
	uint32_t i, n = 0;
	for (i = 0; i < R59EMU_PCSLOTS; i++)
		if (S.pc_n[i] && S.pc_va[i] == pc && S.pc_w[i] == w)
			n += S.pc_n[i];
	return n;
}

int t_stats(void)
{
	struct tgroup g = {"stats", 0, 0, 0};
	uint32_t i, n;
	memset(&S, 0, sizeof(S));
	/* pre: used instead of a fetch; not in a delay slot; 0 = fetch */
	t_check(&g, run(PC, 0, LL, 0, 0) == R59EMU_HANDLED && X.f.epc == PC + 4 && X.f.insn == LL, "pre without code");
	t_check(&g, run(PC, SDC1, LL, 0, 0) == R59EMU_HANDLED && h_nload == 1 && !h_nstore, "pre has priority");
	t_check(&g, run(PC, 0, 0, 0, 0) == R59EMU_NOTMINE, "no code, no pre");
	t_check(&g, run(PC, 0x10000001u, LL, 1, 0) == R59EMU_NOTMINE, "delay slot: pre is not the slot");
	h_code(PC + 4, LL);
	X.f.pre = 0x24000000u;
	t_check(&g, r59emu_handle(&X.f) == R59EMU_HANDLED && X.f.epc == PC + 8 && X.f.insn == LL, "slot fetched");
	/* weights: every trap counts as 1 */
	memset(&S, 0, sizeof(S));
	for (i = 0; i < 5; i++)
		run(PC, LL, 0, 0, 0);
	run(PC, SDC1, 0, 0, 0);
	t_check(&g, pcn(PC, LL) == 5 && pcn(PC, SDC1) == 1, "same PC, two words: %u %u", pcn(PC, LL), pcn(PC, SDC1));
	t_check(&g, S.cls[0][R59EMU_C_LLSC] == 5 && S.cls[0][R59EMU_C_LDSD] == 1 && S.full == 6, "classes");
	/* sampled: only traps with a weight go into the table; the classes count all */
	memset(&S, 0, sizeof(S));
	S.sampled = 1;
	for (i = 0; i < 3 * R59FAST_PERIOD; i++)
		run(PC, LL, LL, 0, i % R59FAST_PERIOD ? 0 : R59FAST_PERIOD);
	t_check(&g, pcn(PC, LL) == 3 * R59FAST_PERIOD && S.cls[0][R59EMU_C_LLSC] == 3 * R59FAST_PERIOD && !S.weight,
		"sampled: %u", pcn(PC, LL));
	/* a full table: the sum of table and pc_lost stays right */
	memset(&S, 0, sizeof(S));
	for (i = 0; i < 4 * R59EMU_PCSLOTS; i++)
		run(PC + 4 * i, LL, 0, 0, 0);
	for (i = n = 0; i < R59EMU_PCSLOTS; i++)
		n += S.pc_n[i];
	t_check(&g, n + S.pc_lost == 4 * R59EMU_PCSLOTS && n > R59EMU_PCSLOTS / 2, "table %u lost %u", n, S.pc_lost);
	t_report(&g);
	return 0;
}
