# NTOSKRNL.EXE kernel patches for the R5900

The tables are the words of the Workstation CD kernel (link date 1996-08-03, CheckSum 0x0013fb59), the same as in
`tools/ntpatch/ntoskrnl-0013fb59.patches`. Groups A-E are in the HAL (`hal/README.md` "Kernel builds"); F and G are not used.
Evidence: `docs/kernel-analysis.md`. The analysis was made on the kernel of the Server CD (link date 1996-10-04): addresses in the
text (not in the tables) are of that file. The code is the same at the same symbol + offset.
VA = link-time address (base 0x10000). File offset = VA - 0x10000.
[M1], [M2], ... = open questions when this was written, measured later on the console: `probes/cp0probe2/RESULTS.md`,
`probes/cp0probe3/RESULTS.md` ("Console run").
No patched word has a base relocation, except G3 (see there). None is in a delay slot, except G3
(slot of a plain `bne`, always executed).

Scratch words used in the PCR page (0xFFFFF000, wired, writable, read-only copy for user mode at 0x7FFFF000):
0xff0 merged Cause (group G only), 0xff4 virtual FCR31 (group F only), 0xff8 virtual soft-interrupt bits,
0xffc k1 save. No kernel or HAL code touches PCR offsets above 0x5f4 (scan); the KPCR size is not confirmed.

## Summary

| group | words | needed | what |
|---|---|---|---|
| A | 4 | yes | user/context PSR constants get Status.EIE |
| B | 2 | yes (cheap; critical if M2 shows aliasing) | remove WatchLo/WatchHi writes |
| C | 2 | yes | LLAddr scratch use in KiGeneralException -> PCR+0xffc |
| D | 36 | yes, unless M1 shows working IP0/IP1 | software interrupts: virtual Cause bits + trap on write |
| E | 8 | yes | clear PTE bits 31:30 before EntryLo writes |
| F | 23 | only for the full-IEEE FP design | FCR31 virtualised in PCR+0xff4 |
| G | 22 | only if the HAL does not re-install the vectors | vector install fallback |
| perf | - | later | FP save/restore and LL/SC rewrites |

## Group A: EIE in PSR constants

Reason: KeContextToKframes / PspSetContext build TF.Psr = `0xa00000b3 | IrqlTable[0]<<8` (user) and
`(Psr & 0xd000ff33) | 0xa0000082` (kernel). No EIE: user threads would run with interrupts blocked on the R5900.
`lui at,0xa001` adds bit 16. Variant for the full-IEEE design (user FP traps): new word `3c010001`
(EIE, no CU1, no CU3) at the two `0xb3` sites (KeContextToKframes+0x78, PspSetContext+0x80).

| VA | file off | old | new | new insn | where |
|---|---|---|---|---|---|
| 000eee28 | 0x0dee28 | 3c01a000 | 3c01a001 | `lui at,0xa001` | KeContextToKframes+0x64 |
| 000eee3c | 0x0dee3c | 3c01a000 | 3c01a001 | `lui at,0xa001` | KeContextToKframes+0x78 |
| 000dced8 | 0x0cced8 | 3c01a000 | 3c01a001 | `lui at,0xa001` | PspSetContext+0x6c |
| 000dceec | 0x0cceec | 3c01a000 | 3c01a001 | `lui at,0xa001` | PspSetContext+0x80 |

## Group B: WatchLo/WatchHi

Reason: R5900 regs 18/19 read as Config (measured). A write may change Config (K0, cache enables) [M2].
The R5900 has no watch registers, so `nop` loses nothing.

| VA | file off | old | new | new insn | where |
|---|---|---|---|---|---|
| 00121f18 | 0x111f18 | 40809000 | 00000000 | `nop` | KiInitializeSystem+0x60 |
| 00121f1c | 0x111f1c | 40809800 | 00000000 | `nop` | KiInitializeSystem+0x64 |

## Group C: LLAddr

Reason: KiGeneralException keeps k1 (the original BadVAddr of a nested refill) in LLAddr. R5900 reg 17 reads
Config, so page-table faults during refill would report address 0x00073443. The PCR is wired, so the store
cannot fault, also with EXL=1. Alternative: ErrorEPC (`409bf000` / `401bf000`) if M3 shows it is a full
32-bit read/write register. With the HAL design the HAL copy of the handler contains these words too.

| VA | file off | old | new | new insn | where |
|---|---|---|---|---|---|
| 000eadbc | 0x0dadbc | 409b8800 | ac1bfffc | `sw k1,-4(zero)` | KiGeneralException+0x4 |
| 000eae44 | 0x0dae44 | 401b8800 | 8c1bfffc | `lw k1,-4(zero)` | KiGeneralException+0x8c |

## Group D: software interrupts

Reason: NT requests APC/DISPATCH interrupts by setting Cause IP0/IP1. The R5900 has no IM0/IM1 (measured) and
probably no IP0/IP1 [M1]. Each `mfc0 rX,Cause` becomes a load of the virtual word PCR+0xff8. Each
`mtc0 rX,Cause` becomes `teq zero,zero,0x3c0+rX` (always traps, ExcCode 13). Firmware/HAL side (no kernel
words): the 0x180 stub handles teq codes 0x3c0-0x3df (`*PCR+0xff8 = rX & 0x300`, arm or disarm the carrier,
EPC += 4); the carrier is Count/Compare (IP7); the 0x200 stub delivers when `(V&0x200 && irql<2) ||
(V&0x100 && irql<1)` by giving NT a Cause image `(Cause & ~0x8000) | V`, else clears IM7 and returns.
The HAL puts IM7 in IrqlTable[0] and [1] only and uses EE timers (INTC) for the clock.
Not patched: 0xeb358 and 0xeb40c (KiGeneralException, real Cause), 0xf5020 (KiInvalidUserAddress, dead).
0xc0a6c-0xc0ab0 (KiIpiProcessRequests) are MP-only.

| VA | file off | old | new | new insn | where |
|---|---|---|---|---|---|
| 0009d924 | 0x08d924 | 400c6800 | 8c0cfff8 | `lw t4,-8(zero)` | KiSwapThreadExit+0x40 |
| 0009d930 | 0x08d930 | 408c6800 | 0000f334 | `teq zero,zero,0x3cc` | KiSwapThreadExit+0x4c |
| 000a2130 | 0x092130 | 400b6800 | 8c0bfff8 | `lw t3,-8(zero)` | SwapFromIdle+0x9c |
| 000a213c | 0x09213c | 408b6800 | 0000f2f4 | `teq zero,zero,0x3cb` | SwapFromIdle+0xa8 |
| 000a58e0 | 0x0958e0 | 40096800 | 8c09fff8 | `lw t1,-8(zero)` | KiApcInterrupt+0x4c |
| 000a58ec | 0x0958ec | 40896800 | 0000f274 | `teq zero,zero,0x3c9` | KiApcInterrupt+0x58 |
| 000a623c | 0x09623c | 400e6800 | 8c0efff8 | `lw t6,-8(zero)` | KiSwitchStacks+0xb4 |
| 000a62b0 | 0x0962b0 | 408e6800 | 0000f3b4 | `teq zero,zero,0x3ce` | KiSwitchStacks+0x128 |
| 000a63ec | 0x0963ec | 400c6800 | 8c0cfff8 | `lw t4,-8(zero)` | KiAlternateExit+0x30 |
| 000a63f8 | 0x0963f8 | 408c6800 | 0000f334 | `teq zero,zero,0x3cc` | KiAlternateExit+0x3c |
| 000b04c4 | 0x0a04c4 | 400c6800 | 8c0cfff8 | `lw t4,-8(zero)` | KiInterruptExit+0x34 |
| 000b04d0 | 0x0a04d0 | 408c6800 | 0000f334 | `teq zero,zero,0x3cc` | KiInterruptExit+0x40 |
| 000b0504 | 0x0a0504 | 400e6800 | 8c0efff8 | `lw t6,-8(zero)` | KiContinueInterrupt+0x1c |
| 000b0540 | 0x0a0540 | 408e6800 | 0000f3b4 | `teq zero,zero,0x3ce` | KiContinueInterrupt+0x58 |
| 000b2094 | 0x0a2094 | 400b6800 | 8c0bfff8 | `lw t3,-8(zero)` | KiUnlockDispatcherDatabase+0x90 |
| 000b20a4 | 0x0a20a4 | 408b6800 | 0000f2f4 | `teq zero,zero,0x3cb` | KiUnlockDispatcherDatabase+0xa0 |
| 000b2144 | 0x0a2144 | 40086800 | 8c08fff8 | `lw t0,-8(zero)` | KiDispatchInterrupt+0x24 |
| 000b214c | 0x0a214c | 40886800 | 0000f234 | `teq zero,zero,0x3c8` | KiDispatchInterrupt+0x2c |
| 000b695c | 0x0a695c | 40066800 | 8c06fff8 | `lw a2,-8(zero)` | KeUpdateRunTime+0xec |
| 000b696c | 0x0a696c | 40866800 | 0000f1b4 | `teq zero,zero,0x3c6` | KeUpdateRunTime+0xfc |
| 000b6a04 | 0x0a6a04 | 40096800 | 8c09fff8 | `lw t1,-8(zero)` | KiDecrementQuantum+0x38 |
| 000b6a0c | 0x0a6a0c | 40896800 | 0000f274 | `teq zero,zero,0x3c9` | KiDecrementQuantum+0x40 |
| 000baa58 | 0x0aaa58 | 40086800 | 8c08fff8 | `lw t0,-8(zero)` | KiIdleLoop+0x60 |
| 000baa60 | 0x0aaa60 | 40886800 | 0000f234 | `teq zero,zero,0x3c8` | KiIdleLoop+0x68 |
| 000be4dc | 0x0ae4dc | 400b6800 | 8c0bfff8 | `lw t3,-8(zero)` | KeUpdateSystemTime+0x110 |
| 000be4e4 | 0x0ae4e4 | 408b6800 | 0000f2f4 | `teq zero,zero,0x3cb` | KeUpdateSystemTime+0x118 |
| 000c04dc | 0x0b04dc | 40096800 | 8c09fff8 | `lw t1,-8(zero)` | KiIpiProcessRequests+0x70 |
| 000c04e4 | 0x0b04e4 | 40896800 | 0000f274 | `teq zero,zero,0x3c9` | KiIpiProcessRequests+0x78 |
| 000c0518 | 0x0b0518 | 40096800 | 8c09fff8 | `lw t1,-8(zero)` | KiIpiProcessRequests+0xac |
| 000c0520 | 0x0b0520 | 40896800 | 0000f274 | `teq zero,zero,0x3c9` | KiIpiProcessRequests+0xb4 |
| 000c201c | 0x0b201c | 400a6800 | 8c0afff8 | `lw t2,-8(zero)` | KiCallUserMode+0xcc |
| 000c2028 | 0x0b2028 | 408a6800 | 0000f2b4 | `teq zero,zero,0x3ca` | KiCallUserMode+0xd8 |
| 000c2458 | 0x0b2458 | 400a6800 | 8c0afff8 | `lw t2,-8(zero)` | KiRequestSoftwareInterrupt+0x1c |
| 000c2464 | 0x0b2464 | 408a6800 | 0000f2b4 | `teq zero,zero,0x3ca` | KiRequestSoftwareInterrupt+0x28 |
| 000ed964 | 0x0dd964 | 400c6800 | 8c0cfff8 | `lw t4,-8(zero)` | KiSystemServiceExit+0x4c |
| 000ed970 | 0x0dd970 | 408c6800 | 0000f334 | `teq zero,zero,0x3cc` | KiSystemServiceExit+0x58 |

## Group E: PTE software bits

Reason: NT PTEs carry Write (bit 30) and CopyOnWrite (bit 31) (`MmProtectToPteMask`). They go into EntryLo
unchanged. R5900 EntryLo0 bit 31 = scratchpad (measured). The patches use the R4000 hazard `nop` slots, so the
instruction count between the CP0 writes stays the same. KeFillEntryTb: both EntryLo words, bits 31:30.
KeFillLargeEntryTb: only EntryLo0 (3 slots). KeFillFixedEntryTb (optional): only EntryLo0; its callers
(KiSystemBegin, MmUnmapVideoDisplay) pass PTEs without these bits. SwapContext 0xa2650 and KiSwapProcess
write the process PDE pair (bit 30 set, bit 31 clear) and have no free slot: acceptable only if M4 shows bit 30
is ignored. The refill handler is fixed by the HAL (or group G).

| VA | file off | old | new | new insn | where |
|---|---|---|---|---|---|
| 000c0c28 | 0x0b0c28 | 00000000 | 00084080 | `sll t0,t0,2` | KeFillEntryTb+0x1c |
| 000c0c2c | 0x0b0c2c | 00000000 | 00084082 | `srl t0,t0,2` | KeFillEntryTb+0x20 |
| 000c0c30 | 0x0b0c30 | 00000000 | 00094880 | `sll t1,t1,2` | KeFillEntryTb+0x24 |
| 000c0c4c | 0x0b0c4c | 00000000 | 00094882 | `srl t1,t1,2` | KeFillEntryTb+0x40 |
| 000b3ac0 | 0x0a3ac0 | 00000000 | 00084080 | `sll t0,t0,2` | KeFillLargeEntryTb+0x2c |
| 000b3ac4 | 0x0a3ac4 | 00000000 | 00084082 | `srl t0,t0,2` | KeFillLargeEntryTb+0x30 |
| 000ae3b8 | 0x09e3b8 | 00000000 | 00084080 | `sll t0,t0,2` | KeFillFixedEntryTb+0x14 |
| 000ae3bc | 0x09e3bc | 00000000 | 00084082 | `srl t0,t0,2` | KeFillFixedEntryTb+0x18 |

## Group F (optional): virtual FCR31

Only for the design where all user FP is emulated with IEEE semantics. The R5900 FCR31 cannot hold the
R4000 bits (RM, enables; bit 0 and 24 read 1), and NT saves/restores FCR31 through the hardware register on
every exception. With these words the kernel keeps FCR31 in PCR+0xff4; the emulator uses the same word.
The save in KiGeneralException (+0x110) is done by the HAL copy (option A) or needs one more word
(0xeb468 `4458f800` -> `8c18fff4`, option G). Per-thread state stays correct: NT keeps FCR31 only in trap
frames (saved at entry, restored at exit), and with group F both ends use PCR+0xff4 instead of the hardware.

| VA | file off | old | new | new insn | where |
|---|---|---|---|---|---|
| 000a6204 | 0x096204 | 44c9f800 | ac09fff4 | `sw t1,-12(zero)` | KiSwitchStacks+0x7c |
| 000a63c8 | 0x0963c8 | 44c9f800 | ac09fff4 | `sw t1,-12(zero)` | KiAlternateExit+0xc |
| 000a8c80 | 0x098c80 | 4448f800 | 8c08fff4 | `lw t0,-12(zero)` | KiSquareRootSingle |
| 000a8c88 | 0x098c88 | 44c8f800 | ac08fff4 | `sw t0,-12(zero)` | KiSquareRootSingle+0x8 |
| 000a8c94 | 0x098c94 | 4442f800 | 8c02fff4 | `lw v0,-12(zero)` | KiSquareRootSingle+0x14 |
| 000a8ca8 | 0x098ca8 | 4448f800 | 8c08fff4 | `lw t0,-12(zero)` | KiSquareRootDouble |
| 000a8cb0 | 0x098cb0 | 44c8f800 | ac08fff4 | `sw t0,-12(zero)` | KiSquareRootDouble+0x8 |
| 000a8cbc | 0x098cbc | 4442f800 | 8c02fff4 | `lw v0,-12(zero)` | KiSquareRootDouble+0x14 |
| 000b049c | 0x0a049c | 44c9f800 | ac09fff4 | `sw t1,-12(zero)` | KiInterruptExit+0xc |
| 000b0ca0 | 0x0a0ca0 | 4448f800 | 8c08fff4 | `lw t0,-12(zero)` | KiFloatingException+0x8 |
| 000b0cb0 | 0x0a0cb0 | 44c9f800 | ac09fff4 | `sw t1,-12(zero)` | KiFloatingException+0x18 |
| 000b1f40 | 0x0a1f40 | 44c0f800 | ac00fff4 | `sw zero,-12(zero)` | KiThreadStartup+0x18 |
| 000bcb94 | 0x0acb94 | 44cef800 | ac0efff4 | `sw t6,-12(zero)` | NtCallbackReturn+0x70 |
| 000c1ff4 | 0x0b1ff4 | 444cf800 | 8c0cfff4 | `lw t4,-12(zero)` | KiCallUserMode+0xa4 |
| 000c1ffc | 0x0b1ffc | 44caf800 | ac0afff4 | `sw t2,-12(zero)` | KiCallUserMode+0xac |
| 000c4344 | 0x0b4344 | 4442f800 | 8c02fff4 | `lw v0,-12(zero)` | RtlCaptureContext+0x90 |
| 000ed940 | 0x0dd940 | 44c9f800 | ac09fff4 | `sw t1,-12(zero)` | KiSystemServiceExit+0x28 |
| 000f5ba8 | 0x0e5ba8 | 44c2f800 | ac02fff4 | `sw v0,-12(zero)` | RtlpRestoreContext+0xc4 |
| 000f8e40 | 0x0e8e40 | 4443f800 | 8c03fff4 | `lw v1,-12(zero)` | __ull_divrem_5353+0x10 |
| 000f8e48 | 0x0e8e48 | 44cdf800 | ac0dfff4 | `sw t5,-12(zero)` | __ull_divrem_5353+0x18 |
| 000f8e98 | 0x0e8e98 | 4459f800 | 8c19fff4 | `lw t9,-12(zero)` | __ull_divrem_5353+0x68 |
| 000f8edc | 0x0e8edc | 44c3f800 | ac03fff4 | `sw v1,-12(zero)` | __ull_divrem_5353+0xac |
| 00122224 | 0x112224 | 44c0f800 | ac00fff4 | `sw zero,-12(zero)` | KiInitializeSystem+0x36c |

## Group G (fallback): vectors without the HAL

Use only if the HAL does not re-install the vectors after KiSystemBegin. G1 moves NT's general handler to
0x80000800 (0x80000800-0x80000a37), so the firmware stubs at 0x180 and 0x200 stay in place and jump there.
G2 lets the stubs give NT a merged Cause image (needed for group D) through PCR+0xff0. G3+G4 replace the
default refill handler: the copy starts at 0xb1900 (19 words) and the new code masks PTE bits 31:30 and
adds `sync.p` around `tlbwr`. G3 has a LOW relocation (pair of the HIGHADJ at 0x1229ec, parameter 0x1914):
the loader adds the low half of the load delta; the delta is page aligned, so 0x1900 and 0x1914 give the same
high half. Keep the HIGHADJ parameter. 2.x CPUs also copy from 0xb1900, so they get the same handler.

| VA | file off | old | new | new insn | where |
|---|---|---|---|---|---|
| 00122340 | 0x112340 | 358c0180 | 358c0800 | `ori t4,t4,0x800` | KiInitializeSystem+0x488 |
| 000eae6c | 0x0dae6c | 400f6800 | 8c0ffff0 | `lw t7,-16(zero)` | KiGeneralException+0xb4 |
| 00122278 | 0x112278 | 254a13a8 | 254a1394 | `addiu t2,t2,5012` | KiInitializeSystem+0x3c0 |
| 000b1394 | 0x0a1394 | 00000000 | 401a2000 | `mfc0 k0,Context` | KiTbMiss |
| 000b1398 | 0x0a1398 | 401a6000 | 401b4000 | `mfc0 k1,BadVAddr` | KiTbMiss+0x4 |
| 000b139c | 0x0a139c | 40806000 | 001ad043 | `sra k0,k0,1` | KiTbMiss+0x8 |
| 000b13a0 | 0x0a13a0 | 409a6000 | 409ae000 | `mtc0 k0,TagLo` | KiTbMiss+0xc |
| 000b13a4 | 0x0a13a4 | 00000000 | 8f5b0000 | `lw k1,0(k0)` | KiTbMiss+0x10 |
| 000b13a8 | 0x0a13a8 | 401a2000 | 8f5a0004 | `lw k0,4(k0)` | KiTbMissStartAddress3.x |
| 000b13ac | 0x0a13ac | 401b4000 | 001bd880 | `sll k1,k1,2` | KiTbMissStartAddress3.x+0x4 |
| 000b13b0 | 0x0a13b0 | 001ad043 | 001bd882 | `srl k1,k1,2` | KiTbMissStartAddress3.x+0x8 |
| 000b13b4 | 0x0a13b4 | 409ae000 | 001ad080 | `sll k0,k0,2` | KiTbMissStartAddress3.x+0xc |
| 000b13b8 | 0x0a13b8 | 8f5b0000 | 001ad082 | `srl k0,k0,2` | KiTbMissStartAddress3.x+0x10 |
| 000b13bc | 0x0a13bc | 8f5a0004 | 409b1000 | `mtc0 k1,EntryLo0` | KiTbMissStartAddress3.x+0x14 |
| 000b13c0 | 0x0a13c0 | 409b1000 | 409a1800 | `mtc0 k0,EntryLo1` | KiTbMissStartAddress3.x+0x18 |
| 000b13c4 | 0x0a13c4 | 409a1800 | 0000040f | `sync.p` | KiTbMissStartAddress3.x+0x1c |
| 000b13c8 | 0x0a13c8 | 00000000 | 42000006 | `tlbwr` | KiTbMissStartAddress3.x+0x20 |
| 000b13cc | 0x0a13cc | 42000006 | 0000040f | `sync.p` | KiTbMissStartAddress3.x+0x24 |
| 000b13d0 | 0x0a13d0 | 00000000 | 4080e000 | `mtc0 zero,TagLo` | KiTbMissStartAddress3.x+0x28 |
| 000b13d4 | 0x0a13d4 | 00000000 | 42000018 | `eret` | KiTbMissStartAddress3.x+0x2c |
| 000b13d8 | 0x0a13d8 | 4080e000 | 00000000 | `nop` | KiTbMissStartAddress3.x+0x30 |
| 000b13dc | 0x0a13dc | 42000018 | 00000000 | `nop` | KiTbMissStartAddress3.x+0x34 |

## Handled by firmware / HAL (no kernel words)

1. Vector re-install in the 2nd `HalSweepIcache` call (0x122aec) or in `HalInitializeProcessor` (0x123a6c):
   no exception or interrupt is possible between NT's copy and these calls. Install: refill at 0x000 (mask
   PTE bits 31:30, `sync.p` if M7 needs it), 0x180 stub (emulator: LL/SC/LLD/SCD, DMULT/DDIV, double FP,
   ldc1/sdc1, dmtc1/dmfc1, trunc.w.s, teq codes 0x3c0-0x3df, restart ranges; else NT's handler), 0x200 stub
   (soft-interrupt carrier, then NT's handler). Run NT's handler from a HAL copy taken from the kernel image
   (DllBase + 0xdb358, 0x238 bytes), edited: Cause image at +0xb4, FP save without `sdc1`, LLAddr (if group C
   not applied). Flush with sync.l/sync.p barriers.
2. Set Status.EIE once (read-modify-write) before KiSystemBegin 0x122b3c.
3. IRQL tables: PCR+0x4e0 (pending nibble -> IRQL) and PCR+0x500 (IRQL -> IM byte) for IP2 (INTC),
   IP3 (DMAC), IP7 (carrier).
4. Write Compare before enabling IM7 (KiSystemBegin leaves Count = Compare = 0).
5. Optional: `PCR+0x4bc = 0x00000440` in HalInitializeProcessor to show an R4400 to user mode (KeProcessorLevel).
6. KeSetCacheErrorRoutine with a HAL routine (the default pointer 0xBFC00300 is the PS2 boot ROM).
7. Firmware: performance counters off (vector 0x80 holds KiXTbMiss); loader block cache fields with the R5900
   values; build firmware/HAL code with the R5900 short-loop fix.

## Performance patches (later, not required)

- KiSaveVolatileFloatState 0xb0918 and KiRestoreVolatileFloatState 0xb54ac: first word -> `j FW_ROUTINE`
  (`0x08000000 | ((addr >> 2) & 0x03ffffff)`, target in the same 256 MB region as the kernel). The firmware routine
  does the 18 `swc1`/`lwc1` and `jr ra` (callers put `sdc1/ldc1 $f0` in the delay slot: 1 trap stays).
  Saves 9 traps each per software interrupt.
- SwapContext 0xa25c0-0xa25d4 (6 sdc1) and SwapFromIdle 0xa26a8-0xa26bc (6 ldc1): t0/t1 are dead there and ra
  is live in SwapFromIdle, so use `lui t0,hi; ori t0,lo; jalr t1,t0 (0x01004809); nop; nop; nop` and a
  firmware routine that ends with `jr t1`. Saves 12 traps per context switch.
- KiGeneralException FP save: done in the HAL copy. KiAlternateExit 0xa696c-0xa6994 (10 ldc1, last one in the
  delay slot of `j KiTrapExit`): same jalr method; saves 10 traps per exception.
- LL/SC restartable sequences (see analysis Q9): KeUpdateRunTime 0xb6e7c, ObfReferenceObject 0xa94d4,
  ObfDereferenceObject, IofCompleteRequest, ExAcquire/ReleaseFastMutex first.
