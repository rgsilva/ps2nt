# cp0probe results (PCSX2 v2.9.12, BIOS SCPH-70012 v12, 2026-12-24)

Raw logs: `logs/` in this directory.

- Interpreter: `logs/interp.log` / `logs/interp.txt` (full ELF, all sub-cases ran).
- Interpreter + EE cache emulation: `logs/interp-cache.*`.
- Recompiler: `logs/rec-notimer.*` (build `SKIP="4c 9a 9b 9c 9d"`, all other sub-cases ran).
  Same results in `logs/rec-nofastmem-notimer.*` and `logs/rec-nohacks-notimer.*`.
- Recompiler, full ELF: `logs/rec-full.*` (VM paused at 4c). Recompiler with only 4c
  skipped: `logs/rec.*` (died in 9a). `logs/rec-nohacks-skip9d.*` (died in 9a too).

Real console: not run yet. The "expected" column is NOT measured. Sources:
[R4K] = standard MIPS III / R4000 behaviour (R4000 User's Manual, from memory);
[EE] = Sony EE Core User's Manual, from memory, **unverified**;
[Linux] = PS2 Linux traps and emulates these.

## Table

| Case | Expected on real R5900 | PCSX2 interpreter | PCSX2 recompiler |
|---|---|---|---|
| 1a PRId / Config / FCR0 | PRId 0x2Exx; FCR0 0x2E30 [EE, unverified] | PRId 00002e20, Config 00073443, FCR0 00002e00 | PRId 00002e20, Config 00073443, FCR0 00002e30, FCR31 01000001 |
| 1b Status at entry | user mode, IE+EIE on | user 70030c11, kernel 70030c01 | same |
| 1c Wired, TLB layout | (kernel setup) | Wired=31, 39 valid entries (0-38), all global; 39-47 unused (kseg0 VPN, V=0) | same |
| 1d/1e Random | counts down every cycle in [Wired,47]; Wired write sets Random=47 [R4K] | **always 0** (also after Wired write) | same |
| 1f Count rate | 294.912 MHz [EE] | **317.4 MHz** (5294985 per vblank) | 294.91 MHz (4920120 per vblank) |
| 2a TLBWI+TLBR | read back = written (G read as AND of lo0/lo1 G) [R4K] | read back = written | same |
| 2b TLBP hit | Index = entry (46) [R4K] | **Index=80000000 (miss)**. PCSX2 bug: TLBP decodes EntryHi with a wrong bit-field order (COP0.cpp) | same |
| 2c TLBP miss | Index bit 31 set [R4K] | 80000000 | same |
| 2d G in lo0 only | TLBR gives G=0 in both [R4K] | lo0/lo1 both G=0 (as expected) | same |
| 2e PageMask 16K | reads 0x6000 | 00006000 | same |
| 2f TLBWR, Wired=47 | lands at index 47 [R4K] | **lands at index 0** (Random=0); overwrites the kernel's entry 0 | same |
| 3a/3b kuseg and kseg2 mapping, even/odd page | works | works | works |
| 3c ASID 5 entry, current ASID 0 | TLB refill (0x000, ExcCode 2) [R4K] | **no exception, data read** (ASID ignored) | same |
| 3d ASID match | works | works | works |
| 3e G=1, ASID mismatch | works | works | works |
| 3f G only in lo0, ASID mismatch | refill (G is AND) [R4K] | **no exception, data read** | same |
| 4a refill lw | v000, ExcCode 2, BadVAddr, EntryHi=VPN2, Context=PTEBase+BadVPN2 [R4K/EE] | v000 c2, EPC/BadVAddr/EntryHi/Context ok, retry after TLBWI ok | **no exception; load returns 0** |
| 4b refill sw | v000, ExcCode 3 | v000 c3, all ok | **no exception; store lost** |
| 4c refill ifetch | v000, ExcCode 2, EPC=BadVAddr=target | v000 c2, all ok | **VM paused**: "Jump to unmapped recLUT page (PC: 0x40010000)" |
| 4d refill lw, kseg2 | v000, ExcCode 2 | v000 c2, all ok | **no exception; returns 0** |
| 5a invalid lw (V=0) | v180, ExcCode 2 [R4K/EE] | **v000** c2 (refill vector, not 0x180) | **no exception; returns 0** |
| 5b invalid sw | v180, ExcCode 3 | **v000** c3 | **no exception; store lost** |
| 6a modified sw (D=0) | v180, ExcCode 1 [R4K/EE] | **no exception; store done** | same |
| 6b lw from D=0 page | no exception | no exception | no exception |
| 7a refill lw in delay slot | v000 c2, EPC=branch, BD=1 | v000 c2 bd1 EPC=branch | **no exception; 0** |
| 7b refill sw in DS | v000 c3 BD=1 | v000 c3 bd1 ok | **no exception; store lost** |
| 7c invalid lw in DS | v180 c2 BD=1 | **v000** c2 bd1 | **no exception; 0** |
| 7d modified sw in DS | v180 c1 BD=1 | **no exception; store done** | same |
| 8a/8b refill with EXL=1 | v180, ExcCode 2/3, EPC and BD unchanged [R4K] | v180 c2 / c3, EPC unchanged | **no exception** |
| 8c invalid with EXL=1 | v180 c2 | v180 c2 | **no exception** |
| 8d modified with EXL=1 | v180 c1 | **no exception** | **no exception** |
| 9a timer IM7, IE=0 EIE=0 | not taken [EE, unverified] | **taken**: v200 once, then 80 nested entries at v180 while EXL=1 | **unstable**: once not taken, once taken twice at v200 and then the run died (jump to PC 0) |
| 9b timer, IE only | not taken (needs EIE) [EE, unverified] | **taken** (as 9a) | skipped (kills run) |
| 9c timer, EIE only | not taken (needs IE) | **taken** (as 9a) | skipped |
| 9d timer, IE+EIE | taken at v200, ExcCode 0, IP7 [EE, unverified] | taken at v200, then 80 nested v180 entries (timer ignores EXL) | skipped (first run: not taken) |
| 9e-9g vblank (INTC, IM2) without IE+EIE | not taken | not taken | not taken |
| 9h vblank, IE+EIE | v200, ExcCode 0, IP2 [EE, unverified] | v200 c0 IP=04 | v200 c0 IP=04 |
| 10a-d LL, SC, LLD, SCD | Reserved Instruction, ExcCode 10 [Linux] | **no exception, no effect** (register and memory unchanged) | same |
| 10e-h DMULT(U), DDIV(U) | Reserved Instruction, ExcCode 10 [Linux] | **no exception, no effect** (HI/LO unchanged) | same |
| 11a add.s, CU1=0 | CpU, ExcCode 11, CE=1 [R4K] | **no exception** | same |
| 11b add.d, CU1=0 | CpU, ExcCode 11, CE=1 [R4K] | **no exception** | same |
| 11c add.s control | 2.75+1 = 0x40700000 | 40700000 | 40700000 |
| 11d-l add.d, ldc1, sdc1, dmtc1, dmfc1, cvt.d.s, c.eq.d, trunc.w.s, sqrt.d (CU1=1) | unknown (RI or undefined) | no exception, no effect (all target regs/memory unchanged) | same |
| 11m div.s 1/0 | 0x7f7fffff, D flag [EE, unverified] | 7f7fffff, FCR31 00010020 (D, SD) | 7f7fffff, FCR31 01010021 |
| 11n div.s 0/0 | 0x7f7fffff, I flag [EE, unverified] | 7f7fffff, FCR31 00020040 (I, SI) | 7f7fffff, FCR31 01020041 |
| 11o mul.s FLT_MAX*2 | 0x7f7fffff, O flag [EE, unverified] | 7f7fffff, **no O flag** | 7f7fffff, no O flag |
| 11p add.s 0x7f800000+1 | 0x7f800000 is a normal number (no Inf) [EE, unverified] | 7f7fffff | 7f7fffff |
| 11q mul.s underflow | 0, U flag [EE, unverified] | 0, **no U flag** | 0, no U flag |
| 12a lw unaligned | AdEL, ExcCode 4, BadVAddr [R4K] | **no exception, load not done** (log says "Address Error") | **no exception, unaligned load done** (22111111) |
| 12b sw unaligned | AdES, ExcCode 5 | **no exception, store not done** | **no exception, unaligned store done** |
| 12c user-mode lw 0x80000000 | AdEL, ExcCode 4 [R4K] | **no exception, data read** | same |
| 12d syscall | v180 c8 | v180 c8, EPC ok | same |
| 12e break | v180 c9 | v180 c9, EPC ok | same |
| 12f add overflow | v180 c12, EPC=add, rd unchanged [R4K] | v180 c12, **EPC = add+4** | **no exception, rd written** (80000000) |
| 12g teq | v180 c13 | v180 c13, EPC ok | same |
| 13a CACHE ops in the EE kernel | (what Sony uses) | ops 00:2 07:6 0b:1 0c:1 10:2 14:6 16:4 18:1 | same |
| 13b-e CACHE ops 0x00-0x1f | unknown; R5900 op table differs from R4000 [EE, unverified] | no exception for any op; log says "Cache mode N not implemented" for 21 ops | no exception for any op |
| 14a Status |= 0x0fbfffe0 | unknown; bits that exist on R5900 should stick | sticks: 00879c00 (IM2/3/7, BEM, EIE, EDI, CH, DEV) | sticks: **all** (0fbfffe0) |
| 14b mfc0 regs 7,17-23,26,27,31 | unknown (undefined) | all read 0, no exception | same |
| 14c write 0xffffffff to EntryLo0/1, Context, PageMask, EntryHi | only real bits stick | all read back ffffffff (no masking) | same |

Interp + EE cache emulation (`interp-cache`): same as interp except 3b, 7b and 7d: a
store through the mapped address is not seen when the page is read through its other
(kuseg) address. A real R5900 cache is physically tagged, so this is a PCSX2 effect.

## What PCSX2 gets wrong or does not raise

Interpreter:
- TLBP never finds an entry (Index=0x80000000 always). Source bug in COP0.cpp TLBP.
- Random is always 0; TLBWR always writes entry 0.
- ASID is ignored: an entry with another ASID and G=0 still matches (no refill).
- TLB invalid (V=0) goes to the refill vector 0x000, not 0x180.
- TLB modified (D=0 store) is not raised; the store is done.
- COP0 timer interrupt (IM7) is taken with IE=0 and EIE=0, and again and again while
  EXL=1 (nested entries at 0x180 for ~1000 cycles).
- No Reserved Instruction for LL/SC/LLD/SCD/DMULT/DMULTU/DDIV/DDIVU: silent no-op.
- No Coprocessor Unusable with CU1=0. Double-precision COP1 ops are silent no-ops.
- FPU overflow and underflow flags are not set.
- Address errors (unaligned lw/sw, user access to kseg0) are not raised.
- Overflow exception has EPC one instruction too far.
- No CACHE op raises anything; most are not implemented.
- Count runs at 317 MHz, not 294.912 MHz.
- Correct: refill (load, store, ifetch, kseg2), BD/EPC in delay slots, nested EXL
  refill to 0x180, INTC interrupt at 0x200 needing IE+EIE, syscall/break/trap.

Recompiler (all of the interpreter list, plus):
- No TLB refill, no TLB invalid, at all. A load from an unmapped page returns 0, a store
  is lost. An instruction fetch from an unmapped page pauses the VM.
- COP0 timer interrupt: unstable; when taken it can kill the run.
- No overflow exception; the result is written.
- Unaligned lw/sw are done as unaligned accesses, no exception.
- Status keeps every written bit; FCR31 reads with bits 24 and 0 set after `ctc1 $0, $31`.
- Fastmem off and speed hacks off do not change any of this.

## Verdict for NT development

NT demand paging needs refill, invalid and modified exceptions, TLBP, TLBWR/Random and
ASIDs. The recompiler has none of them. The interpreter has refill only, with invalid on
the wrong vector, no modified, no TLBP, no Random, no ASID check. Stock PCSX2 cannot run
the NT memory manager. A patched PCSX2 (interpreter first) is needed, or real hardware.

## Not done

- No run on a real console. The expected column is not verified.
- Screen output was not checked (PCSX2 ran with the null renderer).
- TLBP with two matching entries (R4000: machine check / TLB shutdown) is not tested: risky.
- Config K0 write (NT HALs may change kseg0 cacheability) is not tested.

## Real console (2026-12-24)

Console: retail PS2, PRId 0x2e43, FCR0 0x2e40, Config 0x00073443. Started with ps2link, output captured over the network.
Raw logs: `logs/console/full-console.txt` (all cases), `logs/console/safe-console.txt`.
This replaces the "expected" column above: these values are measured.

| Case | Real R5900 (measured) |
|---|---|
| Random | counts down, stays in [Wired, 47] |
| Count | 294.912 MHz (4920121 per vblank) |
| TLBWI/TLBR/TLBP/TLBWR | all work as on an R4000; TLBWR with Wired=47 lands at 47 |
| ASID / G bit | work: ASID mismatch with G=0 gives refill; G needs both EntryLo |
| TLB refill (load, store, fetch, kseg2) | vector 0x000, code 2/3, BadVAddr/EntryHi/Context correct |
| TLB invalid | vector 0x180, code 2/3 |
| TLB modified | vector 0x180, code 1; a load from a D=0 page is fine |
| Faults in a delay slot | BD=1, EPC = branch |
| Faults with EXL=1 | vector 0x180, EPC unchanged |
| Timer (IM7), INTC vblank (IM2) | taken only with IE=1 and EIE=1; vector 0x200 |
| LL, SC, LLD, SCD, DMULT(U), DDIV(U) | Reserved Instruction (code 10), registers and memory not changed |
| add.s with CU1=0 | Coprocessor Unusable (code 11), CE=1 |
| add.d with CU1=0 | Reserved Instruction (code 10), not Coprocessor Unusable |
| With CU1=1: add.d, ldc1, sdc1, dmtc1, dmfc1, cvt.d.s, c.eq.d, sqrt.d, trunc.w.s | Reserved Instruction (code 10), FP registers and memory not changed |
| div.s 1/0, 0/0 | no exception, result 7fffffff, FCR31 flags 01010021 / 01020041 |
| mul.s overflow | 7fffffff, no flag; Inf input passes through; underflow gives 0 with flags 01004009 |
| Unaligned lw / sw | AdEL (4) / AdES (5), BadVAddr correct, no access |
| User-mode load from kseg0 | AdEL (4) |
| syscall / break / add overflow / teq | codes 8 / 9 / 12 / 13, EPC correct |
| CACHE, all 32 op codes | no exception |
| Status writable bits (of 0x0fbfffe0) | 0x00879c00: DEV, CH, EDI, EIE, IM7, BEM, IM3, IM2. KX/SX/UX/FR/RE do not exist |
| mfc0 of regs 17-19 | read as Config; 20-23 read fffffff0; 7 reads 1f |
| EntryLo0 bit 31 (scratchpad) | writable |

Found on the way: CACHE loops without `sync.l` (D cache) / `sync.p` (I cache) around every op hang the console at random.
With the barriers they are stable. PCSX2 does not show this.

Tooling facts: `printf` over ps2link keeps only the first line of a long write, so print one line per call.
`ps2client reset` does not work reliably; ask the user to reset the console (L2 held at boot starts ps2link).

## Patched PCSX2 interpreter (2026-12-24)

Build: PCSX2 v2.9.12 from source + `patches/pcsx2/0001..0005` (`tools/pcsx2/build-patched.sh`,
`tools/pcsx2/README.md`). EE interpreter only (`data-patched`: `EnableEE = false`, no fastmem,
no EE cache). Same ELF as the console run (`cp0probe.elf`, all cases), same BIOS as the PCSX2 runs above.
Logs: `logs/patched.log`, `logs/patched.txt`. Compare: `python3 compare.py logs/patched.txt logs/console/full-console.txt`.

Result: 73 of 86 lines are identical to the console (all of cases 2-8 and 10-12, and 1b, 1g, 1h, 9d, 9h, 13b-e, 14a, 14c).
The 13 other lines:

| Line | Console | Patched PCSX2 | Why |
|---|---|---|---|
| 1a | PRId 2e43, FCR0 2e40 | PRId 2e20, FCR0 2e00 | not changed (BIOS safety); see below |
| 1c | Context ff800a10 | Context 00000000 | power-on value. 0xa10 is the BadVPN2 of 12a/12b (membuf+1 = 0x143c81), so it is left over from an earlier run on the console |
| 1d, 1e | Random samples | other samples, all in [Wired, 47] | timing jitter |
| 1f | 4920120 per vblank | 4920118 per vblank | Count jitter (294.91 MHz in both) |
| 9a-9c | Cause after 50008420 | 00008420 | IP bits equal (IP7, IP2). Bit 30 (BD2) and CE are left over on the console (CE=1 before any CpU of this run); PCSX2 has no BD2 |
| 9e-9g | Cause after d0000400 | 00000400 | IP bits equal (IP2). BD=1 on the console: the 9d interrupt hit a delay slot. PCSX2 takes interrupts only between blocks (after a branch), so BD is always 0 for interrupts. BD2/CE as above |
| 13a | CACHE op scan of kernel RAM | other ops | different kernel RAM contents (expected) |
| 14b | 20-23: fffffff0, 26: 7bf8007, 27: 1, 31: 2e43 | 20-23, 26, 27: 0; 31: 2e20 | undefined registers 20-23, 26, 27 not modelled; 31 mirrors PRId (PRId differs). 7, 17-19 match |

Patched PCSX2 (all measured with the probe, same as the console unless noted above):
- TLB: refill (load, store, fetch, kseg2) at 0x000; invalid (V=0) at 0x180 code 2/3; modified (D=0 store)
  at 0x180 code 1; BadVAddr, EntryHi, Context correct; BD/EPC in delay slots; EXL=1 to 0x180 with EPC unchanged.
- ASID compare and G = G0 AND G1; TLBP hit/miss; Random in [Wired, 47]; TLBWR with Wired=47 at 47.
- Reserved Instruction (code 10) for all measured opcodes; add.s with CU1=0: CpU (CE=1); add.d with CU1=0: RI.
- AdEL/AdES for unaligned lw/sw and user-mode load from kseg0, no access done.
- Overflow EPC = the add. Timer IM7 only with IE and EIE, at 0x200, one entry.
- Status/EntryLo/PageMask/EntryHi/Context write masks as on the console.
- FPU: div.s 1/0 and 0/0 = 7fffffff with D/I flags, FLT_MAX*2 = 7fffffff without O, 0x7f800000+1 = 7f800000,
  underflow 0 with U; FCR31 reads 01000001 after `ctc1 $0`.
- The BIOS boots to the OSDSYS language menu (screenshot checked) and a small ps2sdk test program
  prints `TEST PASS` in the patched build, as in the stock build. During the BIOS boot only syscall and
  interrupt exceptions occur (no RI, AdE or TLB exceptions).

Not changed, reported only:
- PRId (PCSX2 0x2e20, console 0x2e43) and FCR0 (PCSX2 interpreter 0x2e00, recompiler 0x2e30, console 0x2e40).
  The BIOS kernel may read PRId; NT takes its default TLB path for both values.

Assumed (not measured on the console; R4000 rule or inference):
- Reserved Instruction for every opcode that PCSX2 decodes as undefined: primary-table holes (COP3, LWC2, SWC2,
  0x1d, ...), SPECIAL/REGIMM holes, MMI holes, COP0 holes, COP1 holes other than the measured ones (all D-format
  and L-format ops, BC1 with rt >= 4, S-format funct holes such as round/ceil/floor.w.s, cvt.l.s, c.un.s and
  the other compare conditions except c.f/c.eq/c.lt/c.le). COP2 holes are still ignored (not changed).
- Coprocessor Unusable for COP0 instructions and CACHE in user/supervisor mode with CU0=0, and for COP2/LQC2/SQC2
  with CU2=0. RI has priority over CpU for undefined encodings (measured for add.d only).
- An address error also writes Context.BadVPN2 (inferred from the console values of 1c and 14c); EntryHi is not
  changed by an address error.
- Supervisor mode may access 0x00000000-0x7fffffff and 0xc0000000-0xdfffffff.
- A TLB fault in SWL/SWR/SDL/SDR is a store fault (code 3), also when the read part faults.
- IP7 is set when Count reaches Compare and is cleared by a Compare write (console: IP7 stays set after the
  timer fired, as in 9a). Cause.IP2/IP3 are read from INTC_STAT & INTC_MASK and the DMAC status/mask.
- TLB entries with a VPN in kseg0/kseg1 have no effect. kuseg has no mapping at reset (only TLB entries map it).
- FPU: results are computed in double precision and truncated to the R5900 format. The R5900 subtraction
  rounding detail (bits lost before the subtract) is not modelled.

Not tested (no console reference): Cause.IP0/IP1 software interrupts (NT uses them; PCSX2 keeps the written
bits and never raises an interrupt for them), TLBP with two matching entries, Config.K0 writes, EE cache
emulation with these patches, the EE recompiler with these patches.
