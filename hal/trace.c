/* Call counters of the HAL exports. First call: one SIO line with the caller. Dump: lines
 * "HALCALLS: Name=count ..." on SIO (hal/tools/halcalls.py makes the summary). */
#include "halp.h"

ULONG HalpCalls[T_COUNT];

static const char *const HalpNames[T_COUNT] = {
#define X(n) #n,
#include "traceids.h"
#undef X
};

VOID HalpTraceFirst(ULONG Id)
{
	HalpPrint("HAL: first call %s (IRQL %u)\n", HalpNames[Id], (ULONG)PCR->CurrentIrql);
}

VOID HalpTraceDump(const char *why)
{
	char line[200];
	ULONG i, n = 0, k;
	struct ps2nt_shared *sh = HalpVendor ? HalpShared() : NULL;
	HalpPrint("HALCALLS: begin (%s)\n", why);
	for (i = 0; i < T_COUNT; i++) {
		const char *s = HalpNames[i];
		if (!HalpCalls[i])
			continue;
		if (n > 140) {
			line[n] = 0;
			HalpPrint("HALCALLS:%s\n", line);
			n = 0;
		}
		line[n++] = ' ';
		for (k = 0; s[k] && n < 180; k++)
			line[n++] = s[k];
		line[n++] = '=';
		{
			char num[12];
			ULONG v = HalpCalls[i], j = 0;
			do {
				num[j++] = (char)('0' + v % 10);
				v /= 10;
			} while (v);
			while (j && n < 190)
				line[n++] = num[--j];
		}
	}
	line[n] = 0;
	if (n)
		HalpPrint("HALCALLS:%s\n", line);
	if (sh) {
		HalpPrint("HALSTATS: ints %u spurious %u deliver %u carrier %u apc %u dpc %u deferred %u im7off %u teq %u\n",
			  sh->st.ints, sh->st.spurious, sh->st.deliver, sh->st.carrier, sh->st.soft_apc, sh->st.soft_dpc,
			  sh->st.deferred, sh->st.im7off, sh->st.teq);
		HalpPrint("HALSTATS: levels %u %u %u %u %u %u %u %u %u emulated %u raise %u refill %u invalid %u modified %u ticks %u\n",
			  sh->st.level[0], sh->st.level[1], sh->st.level[2], sh->st.level[3], sh->st.level[4],
			  sh->st.level[5], sh->st.level[6], sh->st.level[7], sh->st.level[8], sh->emulated, sh->st.raise,
			  sh->st.refill, sh->st.invalid, sh->st.modified, HalpClockTicks);
	}
	HalpPrint("HALCALLS: end\n");
}
