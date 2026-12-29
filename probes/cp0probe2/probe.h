/* Layout of exc_ctl, shared by C and assembly. */
#ifndef PROBE_H
#define PROBE_H

#define CTL_SAVE     0x00 /* 4 x 128-bit: t0..t3 */
#define CTL_N        0x40 /* exceptions taken in this case */
#define CTL_ACTION   0x44 /* ACT_* */
#define CTL_RESUME   0x48 /* address the handler returns to */
#define CTL_LIMIT    0x4c /* after this many exceptions: always resume */
#define CTL_FIX_HI   0x50
#define CTL_FIX_LO0  0x54
#define CTL_FIX_LO1  0x58
#define CTL_FIX_MASK 0x5c
#define CTL_FIX_IDX  0x60
#define CTL_FIXED    0x64 /* TLB fixes done */
#define CTL_HITS     0x68 /* per-vector entry counters, counted in the vector stub */
#define CTL_CNT      0x7c /* Count at handler entry (last exception) */
#define CTL_LOG      0x80 /* NLOG records of 32 bytes */
#define NLOG         8
#define CTL_SIZE     (CTL_LOG + NLOG * 32)

#define ACT_RESUME    0 /* return to CTL_RESUME; interrupts return to EPC */
#define ACT_TLBFIX    1 /* write the fix entry with TLBWI, retry once */
#define ACT_IRQRESUME 2 /* as ACT_RESUME, and interrupts also return to CTL_RESUME */

#ifndef __ASSEMBLER__
#include <tamtypes.h>
struct exc_rec {
	u32 vec, cause, epc, badv, ehi, ctx, status, errorepc;
};
struct exc_ctl {
	u64 save[8];
	volatile u32 n, action, resume, limit;
	u32 fix_hi, fix_lo0, fix_lo1, fix_mask, fix_idx;
	volatile u32 fixed;
	volatile u32 hits[5];
	volatile u32 cnt;
	struct exc_rec log[NLOG];
};
extern struct exc_ctl exc_ctl;
extern u32 st_res[32];
#endif

#endif
