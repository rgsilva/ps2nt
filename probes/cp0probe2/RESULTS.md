# cp0probe2 results

PCSX2: stock v2.9.12, EE interpreter (`tools/pcsx2/data-interp`), BIOS SCPH-70012 v12, 2026-12-24.
Logs: `logs/interp.{log,txt}` (cp0probe2.elf), `logs/interp-cache.{log,txt}` (cp0probe2-cache.elf),
`logs/interp-pf.*` (PREFLIGHT build). Both ELFs ran to `CP0PROBE2 END` in PCSX2.

**PCSX2 is not the reference.** Stock PCSX2 raises no RI, CpU or AdEL, TLBP never hits, Random is 0
(TLBWR writes entry 0), Cause and Status keep bits that the console does not have, IP7/IP2 are not
shown in Cause before the interrupt, and the timer is not cycle exact. The console column is empty: the section
"Console run" has what the console showed.

| Case | What it measures | Why NT needs it | PCSX2 (interpreter) | Console |
|---|---|---|---|---|
| 20a | Cause.IP0/IP1 write 1 / write 0 | NT requests APC/DPC by setting Cause bits 8/9 (KiRequestSoftwareInterrupt) | both stick (00000320), clear on write 0 | |
| 20b | Cause writable mask (write ffffffff / 0) | which Cause bits the OS can change | all 32 bits follow the write (PCSX2 has no masking) | |
| 20c | Status.IM0/IM1 writable | NT unmasks APC/DPC with IM0/IM1 (KeLowerIrql table) | do not stick (70020000) | |
| 20d-g | IP0/IP1 + IM0/IM1 with the 4 IE/EIE combinations | does a software interrupt ever get delivered | never taken (IM0/IM1 do not exist) | |
| 20h-i | NT KiRequestSoftwareInterrupt copy, level 1 and 2 | the real NT path | Cause gets 0x100 / 0x200, not taken | |
| 21a | mtc0 Status -> mfc0 Status, 0-3 nops | NT writes Status and uses the new value at once (no sync.p) | 0 bad for all N | |
| 21b | mtc0 EntryLo0 / EntryHi -> tlbwi (0 nops) -> lw, 0-2 nops | KeFillEntryTb / refill handlers have 0-2 instructions between mtc0, tlbwi, and the next access | all ok | |
| 21c | tlbwi->tlbr, tlbr->mfc0, tlbwi->tlbp, mtc0 EntryHi->tlbp, tlbp->mfc0 Index | NT: mtc0 EntryHi; 3 nops; tlbp; 2 nops; mfc0 Index | tlbr ok; every tlbp misses (PCSX2 bug, as cp0probe) | |
| 21d | IRQ latency after enable; IRQ taken after the disabling mtc0 | KiSwapThread / KiDispatchInterrupt disable with mtc0 Status and run critical code at once | timeout (PCSX2 shows no IP7/IP2 before the IRQ); disable sweep: none taken | |
| 21e | mtc0 EPC -> eret, 0-2 nops; NT KiServiceExit tail | NT: mtc0 Status; mtc0 EPC; 2 nops; eret | always new EPC | |
| 21f | CU1 0->1 / 1->0 then FP insn, 0-2 nops | FP state switch, lazy FP, CU1 in Status constants | FP always runs (no CpU in PCSX2) | |
| 21g | KSU -> user, first faulting kernel load | return to user mode, kernel/user boundary | no fault at all (no AdEL in PCSX2) | |
| 21h | NT KeFillEntryTb copy (tlbwi path, tlbwr path) | NT's own TLB fill sequence without sync.p | loads ok; TLBWR lands at entry 0 (Random=0) | |
| 21i | NT KiFlushSingleTb copy, then load | NT's own TLB flush (1 nop between mtc0 EntryHi and tlbwi) | no exception (tlbp misses, flush does nothing) | |
| 21j | NT KiTbMissStartAddress3.x as the refill handler | NT's refill handler (TagLo scratch, 2 nops before eret) on the R5900 | 1000/1000 ok, TagLo 0 after | |
| 22a-p | CACHE index/hit ops with and without sync.l/sync.p, cached and kseg1 code | an R4000 HAL flushes without barriers; cp0probe saw random hangs | all 16 variants finish, no exception | |
| 23a | Status.BEV writable | firmware design: can the boot code use BEV=0/1 | sticks (70420c00) | |
| 23b | ROM words at the BEV vectors | where BEV exceptions go | all 5 vectors: 3c1abfc0 275a0680 0340d809 00000000 (lui k0,0xbfc0; addiu k0,0x680; jalr) | |
| 23c | entries at 0x080 / 0x100 over all cases | perf counter / debug vectors are not in NT's vector set | 0 / 0 | |
| 23d | EE kernel words at its vectors | reference for the firmware | 3c1a8001 08005057 08005057 3c1a8001 3c1a8000 | |
| 24a | 128-bit regs, HI/LO, SA without exception (control) | baseline | all kept | |
| 24b | 128-bit state across break, handler with sq/lq | does an exception itself change bits 127..64 | all kept; k0/k1 lower 64 changed by the stub, upper 64 kept | |
| 24c | same, handler with sd/ld (NT style) | NT saves only 64 bits | t0/t1 upper 64 kept (PCSX2 ld keeps upper bits) | |
| 24d | upper 64 bits after ld, lw, lui, addiu, addu, daddu, or, sll, dsll32, mfhi, mfc0 | does plain MIPS III code keep or clear bits 127..64 | all keep bits 127..64 | |
| 24e | mult, mult rd, multu, mult1, div, div1, mthi, madd vs HI1/LO1 | NT code uses mult/div; MMI pipeline 1 state | mult/div do not touch HI1/LO1; LO/HI sign-extended | |
| 25a | Count at handler entry - Compare | HAL clock interrupt accuracy | taken at v180 (PCSX2 timer bug), 1001..1008 | |
| 25b | IP7 after match, Count write, Compare rewrite, Compare new value | HAL acknowledges the clock with a Compare write | IP7 stays 1 in all steps | |
| 25c | Count writable | HAL may reset Count | writable (reads 12345679) | |
| 25d | T0-T3 registers | which EE timers are free for the HAL | T0/T1 idle, T2 MODE 0382 and T3 MODE 0083 counting (EE kernel / ps2sdk) | |
| 25e | INTC_MASK toggle, T0 compare IRQ through INTC, ack order | HAL clock or profile interrupt on an EE timer | toggles on write 1; IRQ at v200 IP2; INTC_STAT bit 1 and EQUF 1 after; write 0 no effect; write 1 clears; stays clear with EQUF set; EQUF clears on write 1 | |
| 26a | RAM in 1 MB steps, kseg1 | firmware memory map | MB 0-1 read, MB 2-31 rw ok | |
| 26b | mirror at physical 32 MB | memory size detection | no mirror (reads 0), no exception | |
| 26c | BIOS ROM first 16 bytes | firmware reference | 401a7800 00000000 2b410059 14200005 | |
| 27a | TagLo / TagHi write/read | NT uses TagLo as scratch in the refill handler and KiGeneralException | all bits kept (PCSX2) | |
| 27b | dmfc0 Status, EPC, XContext | NT's KiXTbMiss and KiInvalidUserAddress use dmfc0 XContext | no exception, no effect (register unchanged) | |
| 27c | write to CP0 reg 17/18/19 (RESREG=1 only) | NT writes k1 to LLAddr (reg 17) on every exception; 0 to WatchLo/Hi | not run (off by default) | |

## Notes for the console run

- Run `cp0probe2.elf` first. Then reset and run `cp0probe2-cache.elf` (expect a possible hang).
- If cp0probe2.elf hangs, the last `CP0PROBE2 CASE n` line tells the case; rebuild with `SKIP`.
- Case 21d needs the console to show IP7 in Cause before the interrupt (cp0probe 9a: yes,
  IP=84). The disable sweep needs that a Compare write clears IP7 (see 25b); if not, all
  runs count as `pre`.

## Console run (2026-12-25, PRId 0x2e43, Config 0x00073443)

The run went to the end.

- **Software interrupts do not exist**: Cause.IP0/IP1 and Status.IM0/IM1 do not stick; the copy of KiRequestSoftwareInterrupt
  has no effect.
- **CP0 latency without `sync.p`** (PCSX2 shows none of it):
  - `tlbwi`, then a load through the new mapping after 0-2 nops: exception 1000 of 1000 times;
  - `mtc0 Status` that sets CU1, then an FP instruction after 0-2 nops: Coprocessor Unusable 1000 of 1000; CU1 1 -> 0: FP still runs;
  - interrupts enabled with IP7 pending: taken 5 instructions after the `mtc0`; interrupts disabled: one can still be taken up to
    3 instructions after the `mtc0`;
  - `mtc0`/`mfc0` Status, `tlbwi` -> `tlbr`, `tlbwi` -> `tlbp`, EntryHi -> `tlbp`, `tlbp` -> Index, EPC -> `eret`: no error with 0 nops.
- The copied Windows NT sequences (KeFillEntryTb, KiFlushSingleTb, the refill handler at 0x80000000) pass 1000 of 1000.
- Timer: IP7 is set at Count = Compare, cleared by a Compare write and by a Count write; handler entry 24-168 cycles after the match.
- INTC: the mask toggles on a write of 1; the timer 0 compare interrupt comes at 0x200 with IP2. Timers 0 and 1 are free, 2 and 3 are
  used by Sony's kernel.
- `dmfc0` gives Reserved Instruction (PCSX2: nothing happens).
- Bits 127..64 of the GPRs are kept by all tested MIPS III instructions and over an exception. `mult`/`div` do not touch HI1/LO1.
- RAM: 32 MB, no mirror above it. TagLo/TagHi keep 32 bits. Status.BEV can be written.
- `cp0probe2-cache.elf`: all 16 variants ran 1000 times, no hang. The hang that cp0probe saw twice with its first flush loop is not
  explained by them; its cause is unknown.
