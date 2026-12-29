/* Phase 1 self test of the r59emu fault delivery under NT (built with -DHALPS2_SELFTEST).
 * Emulated instructions (LL/SC, MTC1/SDC1 with LDC1 back) touch fresh paged pool pages
 * (demand zero): the first access raises a refill, then a TLB invalid that NT resolves,
 * then (SC on a clean page) a TLB modified. The test code is in .data: ntcheck refuses these
 * opcodes in code sections. */
#include "halp.h"

#ifdef HALPS2_SELFTEST

/* VOID t_llsc(PULONG p): do { x = ll(p); sc(p, x + 1) } while (!ok) */
static ULONG HalpTestLlsc[] __attribute__((aligned(16))) = {
	0xc0880000u, /* 0: ll t0,0(a0) */
	0x25080001u, /* 4: addiu t0,t0,1 */
	0xe0880000u, /* 8: sc t0,0(a0) */
	0x1100fffcu, /* c: beqz t0,0 */
	0x00000000u, /* 10: nop */
	0x03e00008u, /* 14: jr ra */
	0x00000000u, /* 18: nop */
};

/* VOID t_sdc1(PULONG p, ULONG lo, ULONG hi): f0 = lo, f1 = hi, sdc1 f0,0(p) */
static ULONG HalpTestSdc1[] __attribute__((aligned(16))) = {
	0x44850000u, /* mtc1 a1,$f0 */
	0x44860800u, /* mtc1 a2,$f1 */
	0xf4800000u, /* sdc1 $f0,0(a0) */
	0x03e00008u, /* jr ra */
	0x00000000u, /* nop */
};

typedef VOID (*T1)(PULONG);
typedef VOID (*T3)(PULONG, ULONG, ULONG);

VOID HalpSelfTest(VOID)
{
	struct ps2nt_shared *sh = HalpShared();
	ULONG r0 = sh->st.raise, f0 = sh->st.refill, i0 = sh->st.invalid, m0 = sh->st.modified, e0, ok = 1;
	PULONG p = (PULONG)ExAllocatePoolWithTag(PagedPool, 3 * 4096, 0x74535048u);
	if (!p) {
		HalpPrint("HALTEST: no paged pool\n");
		return;
	}
	HalSweepDcacheRange(HalpTestLlsc, sizeof(HalpTestLlsc));
	HalSweepIcacheRange(HalpTestLlsc, sizeof(HalpTestLlsc));
	HalSweepDcacheRange(HalpTestSdc1, sizeof(HalpTestSdc1));
	HalSweepIcacheRange(HalpTestSdc1, sizeof(HalpTestSdc1));
	e0 = HalpShared()->emulated;
	((T1)(PVOID)HalpTestLlsc)(p + 1024);         /* page 1: first touch is LL */
	((T3)(PVOID)HalpTestSdc1)(p + 2048 + 2, 0x11223344u, 0x55667788u); /* page 2: first touch is SDC1 */
	if (p[1024] != 1)
		ok = 0;
	if (p[2050] != 0x11223344u || p[2051] != 0x55667788u)
		ok = 0;
	(void)*(volatile ULONG *)p;                   /* page 0: read first (clean page) */
	((T1)(PVOID)HalpTestLlsc)(p);                 /* SC on a clean page: modified */
	if (p[0] != 1)
		ok = 0;
	sh = HalpShared();
	HalpPrint("HALTEST: LL/SC %u, SDC1 %08x %08x, LL/SC clean page %u; raises %u (refill %u invalid %u modified %u), emulated %u: %s\n",
		  p[1024], p[2050], p[2051], p[0], sh->st.raise - r0, sh->st.refill - f0, sh->st.invalid - i0,
		  sh->st.modified - m0, sh->emulated - e0,
		  ok ? "PASS" : "FAIL");
	ExFreePool(p);
}

#endif
