# cp0probe3 results

PCSX2: stock v2.9.12, EE interpreter (`tools/pcsx2/data-interp`), BIOS SCPH-70012 v12, 2026-12-24.
Logs: `logs/interp.{log,txt}` (cp0probe3.elf), `logs/interp-risky.{log,txt}` (cp0probe3-risky.elf).
Both ELFs ran to `CP0PROBE3 END` in PCSX2. Host check: `make hosttest` OK (2152 synthetic configs give
their wanted iteration count in the simulator; all 31 NT extracts end).

**PCSX2 is not the reference.** It does not have the short-loop erratum, so case 30 can only show that
the generator, the simulator, the runner and the checks agree (0 fails), and that the watchdog and the
guard pages work (control line). It also raises no CpU, no TLB invalid, no FP exception, TLBP never
hits, most CP0 registers keep all 32 bits, and PRId reads 0x2e20 (console 0x2e43, cp0probe). The
console column is empty: the section "Console run" has what the console showed.

| Case | What it measures | Why NT needs it | PCSX2 (interpreter) | Console |
|---|---|---|---|---|
| 30a BFH | first `CACHE 0x0c` (BTAC flush) | case 30 flushes the BTAC between runs | returned, no exception | |
| 30a control | wrong expectation, endless loop, runaway pointer | shows that the checks and the safety nets work | detected; watchdog after 3.0 M cycles; TLB refill (c3) at 50002000 | |
| 30a | matrix: L 2-8 x 9 branch kinds x 5 slot kinds x n 1..1000, 5 runs (r4 after BFH), kuseg cached | M6: NT has 99 short loops with a filled slot and 235 with branch-likely, not patchable in place | 2152 configs, 10760 runs, 0 fails | |
| 30b | alignment: top%64 = 0..60 (crossing a cache line), L 2-6 | erratum may depend on fetch alignment | 1296 configs, 3888 runs, 0 fails | |
| 30c | kseg0 code, L 2-6, all kinds | NT kernel runs in kseg0 | 716 configs, 2148 runs, 0 fails | |
| 30d | kseg1 (uncached) code | firmware/boot code, cache-off paths | 375 configs, 750 runs, 0 fails | |
| 30e | timer interrupt inside 1000-iteration loops, return to EPC | NT takes interrupts everywhere | 208 runs, 0 fails; irq taken 208, EPC in loop 208, BD=1 0 | |
| 30f | 31 NT loop extracts (KiInitializeSystem vector copies, Rtl* inner loops, 10+ filled-slot and branch-likely loops), 4 alignments, 3 runs | NT's exact words | 488 configs, 1464 runs, 0 fails | |
| 30g | RtlZero/Fill/Move(overlap)/FillMemoryUlong/KdpComputeChecksum vs C, len 0-64/100/255/1000, all alignments | NT memory functions everywhere | 17244 calls, 0 fails | |
| 30h / 30x | Count cycles with BPE=1 / BPE=0: 4-word loop x100000, RtlMoveMemory 4 KB (aligned, src+1), checksum 4 KB | cost of the BPE=0 work-around | 575175, 2296, 3262, 30897 / same (PCSX2 has no BTAC model) | |
| 30i | Config write same value, BPE=0, restore (kseg1 code) | BPE=0 as a global work-around | 00073443 -> 00072443 -> 00073443, BPE writable | |
| 30q-30w | 30a-30g with Config.BPE=0 | does BPE=0 remove the erratum | all 0 fails (same counts as 30a-30g) | |
| 31a | Config, regs 17/18/19 read | NT uses 17 (LLAddr) as scratch, writes 18/19 | 00073443, 0, 0, 0 (console: 17-19 read as Config, cp0probe) | |
| 31b | write the current Config value to 17/18/19 | M2 safe step | Config unchanged; reg reads the written value | |
| 31c | write Config^BPE to 17/18/19 (risky ELF) | M2: does a write reach Config | Config unchanged (reg keeps the value) | |
| 32a | EntryLo0/1 bits 30/31 via mtc0/mfc0 | NT PTE bits 30 (Write) / 31 (CopyOnWrite) go raw into EntryLo | all bits kept (40../80../c0.., ffffffff) | |
| 32b | TLB entry with the bits: tlbr, load/store, where the data goes | group E needed or not; SwapContext/KiSwapProcess write bit 30 | tlbr drops lo0 bit 30/31 and lo1 bit 30, keeps lo1 bit 31; lo0 bit 31 data not found in RAM or at 70000000 (PCSX2 SPR model); other cases RAM | |
| 33a | 100 timer interrupts: Status in handler and after eret | M8: EIE kept by hardware on entry/exit | vector 180 (PCSX2 bug); EIE always 1, after 70038001 (IE=1 EIE=1) | |
| 33b | 20 vblank interrupts (INTC) | same for INTC | vector 200; EIE always 1, after IE=1 EIE=1 | |
| 33c | di/ei in kernel, user EDI=0/1 | M8, user mode interrupt control | di clears EIE, ei sets it, in all modes (no EDI check in PCSX2) | |
| 34a | FCR0, FCR31 writable bits, traps | M10: emulator FCR31 design, group F | FCR0 00002e00; all 32 bits writable; no trap | |
| 34b | RM bits 1:0 vs add.s / cvt.w.s | IEEE rounding modes | results do not change (truncate: 3f800000/bf800000, cvt 2,-2,2,-2) | |
| 34c | flags after div 1/0, 0/0, overflow, underflow, sqrt -1 | which bits the hardware sets | div 1/0 -> 00010020, 0/0 and sqrt -1 -> 00020040, others 0 | |
| 34d | enable bits set, then div 1/0, overflow | can FCR31 enables give ExcCode 15 | no exception | |
| 34e | FP exceptions in case 34 | KiEmulateFloating path (only from ExcCode 15) | 0 exceptions | |
| 35a | Status CU3/CU2 writable | NT user PSR has bit 31 set | CU3 sticks; CU2 is 1 in the base value and clears when written 0 | |
| 35b | COP2 qmfc2/cfc2/vnop/sqc2 with CU2=0/1 | VU0 use in user mode | all run (no CpU in PCSX2); vf0 = 0,0,0,1.0 | |
| 35c | MMI paddw/pextlw with CU0-3 off (kernel) and CU0 only (user) | MMI in any mode | run, results ok | |
| 35d | COP3 opcode 0x4c000000 CU3=0/1 (risky ELF) | user PSR bit 31 (CU3) | runs | |
| 36a/b | 2 / 4 invalid entries with the same VPN2: tlbp, load, Status.TS (risky ELF) | M9 | tlbp misses (PCSX2 bug); refill; TS 0 | |
| 36c | NT KiFlushTb copy over entries 39-47, BPE=1 / 0 (risky ELF) | M6 + M9: NT's TLB flush loop (4-word filled slot `mtc0 Index`) | 9/9 written, t0 = 48, both | |
| 36d | tlbp with 9 matching entries (risky ELF) | M9: R4000 TLB shutdown on multiple match | miss, TS 0 | |
| 37a | write/read Index, Random, EntryLo0/1, Context, PageMask, Wired, BadVAddr, EntryHi, Compare, EPC, PRId, TagLo, TagHi, ErrorEPC | M3: writable bits; ErrorEPC as k1 save (group C alternative) | all 32 bits kept for every register | |
| 37b | Random after Wired = 0/20/47/63 | TLBWR placement (NT refill uses tlbwr) | Random 0 always (PCSX2 bug, as cp0probe) | |
| 37c | Count = Compare = 0, IP7; Compare = Count+16 | M11: KiSystemBegin leaves Count = Compare = 0 | IP7 never shown in Cause | |
| 37d | PCCR, PCR0, PCR1, BPC read | perf counter vector 0x80 holds KiXTbMiss | all 0, no exception | |

## Notes for the console run

- Run `cp0probe3.elf` first. Reset. Then `cp0probe3-risky.elf`.
- If cp0probe3.elf stops, the last printed line names the group or step; rebuild with `SKIP="..."`
  (sub-case ids as in the README, e.g. `30d 30t` for the uncached groups, `30a0` for the control runs).
- The key result is the set of `30a`-`30g` totals against `30q`-`30w`: if the first set has fails and
  the second has none, BPE=0 is a global work-around; the `30h`/`30x` lines give its cost.
- 30e needs that a Compare write clears IP7 (cp0probe2 25b measures it). If it does not, every 30e run
  ends as `watchdog` and the line says so.

## Console run (2026-12-25, PRId 0x2e43)

`cp0probe3.elf`:

- **The short-loop erratum is real with branch prediction on** (Config.BPE = 1, as Sony's kernel leaves it, 0x00073443). Generated loops:
  3 of 2152, 32 of 1296 (alignment), 2 of 716 (kseg0), 2 of 375 (kseg1) configurations fail; loops of Windows NT: 79 of 488; whole
  functions: 1 of 17244 calls.
- **With Config.BPE = 0 (0x00072443): 0 failures in all groups.** The firmware clears BPE for this reason.
- Cost of BPE = 0 in Count cycles: a 4-word loop, 100,000 times: 200,135 -> 500,135; RtlMoveMemory of 4096 bytes: 2,686 -> 2,938;
  KdpComputeChecksum of 4096 bytes: 12,855 -> 25,101.
- EntryLo0 bit 31 maps the scratchpad in place of RAM. EntryLo bit 30 and EntryLo1 bit 31 do not stick.
- FCR31 has no rounding-mode bits (always toward zero), writable bits 0x0183c079, no FP exception.
- CU3 sticks, CU2 does not. EIE stays 1 over interrupts. TagLo, TagHi, ErrorEPC, Compare and EPC keep all 32 bits.

`cp0probe3-risky.elf` ran to the end, no hang:

- A different value written to CP0 registers 17, 18, 19 does not change Config; they always read as Config.
- Two and four invalid TLB entries with the same VPN2: no TLB shutdown; `tlbp` returns one of them.
- The copy of KiFlushTb works with BPE on and off. COP3 opcode: Reserved Instruction.
