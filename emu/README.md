# r59emu: trap-and-emulate core for the R5900

Emulates the R4000 instructions that the PS2 EE (R5900) does not have: LL/SC/LLD/SCD,
DMULT/DMULTU/DDIV/DDIVU, and the R4000 COP1 (FR=0) that the R5900 FPU lacks. It is linked
into the firmware (`../firmware`), in front of NT's general exception handler.

Console facts used here are from `probes/cp0probe/RESULTS.md`, section "Real console". All
else is marked as an assumption.

## Files

| File | What |
|---|---|
| `r59emu.h` | public interface: frame, state, FP memory block, results, hooks |
| `r59int.h` | internal definitions |
| `r59emu.c` | dispatch, branch / delay-slot logic, LL/SC, DMULT/DDIV, integer subset for BC1x slots |
| `r59fpu.c` | COP1: moves, loads/stores, S/D/W/L arithmetic, compares, conversions, FCR31 rules |
| `r59stub.S` | R5900 entry stub (vector glue), hardware FP register access |
| `r59fast.S` | fast path in assembly for the frequent traps (see "Fast path") |
| `softfloat/` | Berkeley SoftFloat 3e subset, with a MIPS legacy-NaN specialization |
| `Makefile` | `libr59emu.a` for the R5900 + freestanding check |
| `tests/` | host tests (`make -C tests`), `genvec` (vectors for the PS2 test) |

Build: `make -C emu` (Docker toolchain wrappers in `../tools`). It builds the
library and runs `check`: the disassembly must have no FPU, LL/SC, LLD/SCD or
DMULT/DDIV instruction, and the only undefined symbols must be the hooks. Result now:
22.9 KB of code and data, worst stack path 464 bytes (`r59emu_handle -> exec -> exec ->
r59_fpu -> f64_mul -> softfloat_roundPackToF64`, from `-fstack-usage`), plus the hooks.

## Interface

```c
int r59emu_handle(struct r59emu_frame *f);   /* R59EMU_HANDLED / R59EMU_NOTMINE / R59EMU_RAISE */
void r59emu_clear_link(struct r59emu_state *st);
```

`struct r59emu_frame` (fixed offsets `R59EMU_F_*` for assembly):

- `gpr[32][2]`: `[n][0]` = bits 63..0 (the core uses only these), `[n][1]` = bits 127..64.
  The stub saves and restores all 128 bits with `sq`/`lq`, so the upper halves of all GPRs
  stay as they were, also for the destination of an emulated instruction. `$0`, k0, k1 read as 0.
- `hi`, `lo`: bits 63..0 of HI/LO (= the R4000 HI/LO). `hi1`, `lo1`: bits 127..64 (HI1/LO1),
  kept by the stub only. DMULT/DDIV write `hi`/`lo` only. The SA register is not saved (the C
  code does not use it).
- `epc`, `cause`, `status`, `badvaddr`: CP0 values at the trap.
- out: `result`, `raise_code`, `raise_badvaddr`, `raise_flags` (`R59EMU_RF_REFILL`,
  `R59EMU_RF_BD`), `insn` (the word that was looked at).
- `st`: per-CPU `struct r59emu_state` (`llbit`, `fcr31` for the hardware mode, `opts`, `count`).
- `fpu`: `struct r59emu_fpu` (32 x u32 registers, FCR31, FCR0) for the memory FP mode, or NULL.

Results:

- `HANDLED`: done. `f->epc` is the new PC (EPC + 4, or the branch outcome).
- `NOTMINE`: nothing changed. Give the original exception to the OS.
- `RAISE`: nothing changed (exception: the FCR31 cause field for code 15, as on the R4000).
  The OS must see exception `raise_code` at the original EPC, with BadVAddr = `raise_badvaddr`
  for codes 1-5. Codes: 1 Mod, 2/3 TLBL/TLBS (`RF_REFILL`: no TLB entry), 4/5 AdEL/AdES,
  7 DBE, 10 RI, 11 CpU (CE = 1), 12 Ov, 15 FPE. `RF_BD`: the OS must see Cause.BD = 1.

Hooks (link-time, provided by the platform; `va` is already aligned and checked):

```c
int r59emu_fetch(f, va, &insn);            int r59emu_load(f, va, size, &val);
int r59emu_store(f, va, size, val);        /* return 0, or ExcCode | R59EMU_HOOK_REFILL */
uint32_t r59emu_hw_getfpr(n); void r59emu_hw_setfpr(n, v);   /* in r59stub.S */
uint32_t r59emu_hw_getfcsr(void); void r59emu_hw_setfcsr(v); /* in r59stub.S */
```

A failing hook must not change anything. Each emulated instruction makes at most one data
access (one 8-byte access for LDC1/SDC1/LLD/SCD), so no partial store is possible.

## Stub (`r59stub.S`)

`r59emu_vector` goes at 0x80000180 or is jumped to from there (k0/k1 only before it).

1. ExcCode not 10/11: `st->llbit = 0`, `result = NOTMINE`, jump to `*r59emu_next`.
2. ExcCode 10/11: `sq` all GPRs, HI/LO/HI1/LO1, EPC/Cause/Status/BadVAddr into
   `r59emu_frame0`, call `r59emu_handle` on `r59emu_stack` (4 KB) with EXL still 1.
3. HANDLED: restore, EPC = `frame.epc`, `sync.p`, ERET.
   Else: `st->llbit = 0`, restore, jump to `*r59emu_next` with the frame filled in.

The firmware sets `r59emu_frame0.st`, `.fpu` and `r59emu_next` (NT's general handler, or its
own delivery code) before it installs the vector. Guest k0/k1 are lost (as with any exception).
`R59EMU_ALIAS` adds an offset to data addresses (the test uses 0x80000000 to reach its
kuseg-linked data through kseg0). `R59EMU_SELFTRAP` (test only) takes `break` as RI.

## Design decisions

### Trigger and FP mode

| Trap | Status.CU1 | `f->fpu` | Handling |
|---|---|---|---|
| RI (10): LL/SC/LLD/SCD, DMULT.. | any | any | emulated |
| RI (10): COP1 / LDC1 / SDC1 | 1 | any | hardware-register mode |
| RI (10): COP1 / LDC1 / SDC1 | 0 | set | memory mode |
| RI (10): COP1 / LDC1 / SDC1 | 0 | NULL | RAISE CpU (an R4000 with CU1 = 0 gives CpU) |
| CpU (11), CE = 1 | 0 | set | memory mode |
| CpU (11), other CE, or no `fpu` | - | - | NOTMINE |
| anything else | - | - | NOTMINE |

Measured on the console: with CU1 = 1, D-format ops, LDC1/SDC1, DMTC1/DMFC1 and
TRUNC.W.S give RI and leave the FP registers unchanged; with CU1 = 0, ADD.S gives CpU but
ADD.D gives RI. So the memory mode must accept both codes. Which code other COP1 ops give
with CU1 = 0 (MFC1, LWC1, BC1T, CFC1) is not measured; the core accepts both.

Hardware-register mode (CU1 = 1, NT's model): the 32 hardware FP registers are the storage.
A double n is the pair n (low word) and n + 1 (high word). The core reads and writes them with
MFC1/MTC1 (stub functions); this needs CU1 = 1, which is true in this mode, and the stub does
not change Status. Single-precision ops that the R5900 has run natively (not IEEE). The R4000
FCR31 for RM, flags, enables and cause is `st->fcr31` (one per CPU). The condition bit is
kept in the hardware FCR31 bit 23, so a native BC1T/BC1F after an emulated C.cond.D sees it
(assumption: CTC1 writes bit 23 on the R5900; the `bc1native` group of the PS2 test checks it).
**Gap:** NT reads and writes FCR31 with CFC1/CTC1, which do not trap with CU1 = 1, so NT sees
the hardware FCR31, not `st->fcr31`, and RM/enables set by a thread do not reach the emulator.
This is per CPU, not per thread. Full IEEE needs the memory mode.

Memory mode (CU1 = 0): all FP state is in `f->fpu`, every COP1 op is emulated (S, D, W, L,
moves, CFC1/CTC1, LWC1/SWC1, BC1x). A trapped BC1x is a branch: not taken -> EPC + 4 (the slot
runs natively) or EPC + 8 (likely); taken -> the slot is emulated (COP1 ops, LL/SC, DMULT..,
and an integer subset: ALU, shifts, LUI, MULT/MULTU, MFHI.., MOVN/MOVZ, LB..LD, SB..SD), then
EPC = target. Any other slot (LWL/LWR, DIV, branches, ...) gives NOTMINE. A fault in that slot
gives RAISE with `RF_BD`.

### LL/SC (uniprocessor)

- LL/LLD: load, `llbit = 1`. SC/SCD: if `llbit`, store and rt = 1, else rt = 0 and no store
  (the address is still checked: unaligned or user-to-kseg gives AdES). SC clears `llbit`.
  The address of SC is not compared with the LL address (undefined on the R4000).
- Rule: **SC succeeds iff no exception other than our own emulation traps (and TLB refills that
  the refill handler finished) happened since LL.** NT does LL...SC with no call in between, so
  on one CPU the memory can change only if some other code runs, which needs an interrupt or an
  exception that goes to NT.
- Hook: `r59emu_clear_link(st)` (or one `sw $0, 0(st)`). The stub already does it for every
  exception at 0x180 that is not ours and for every non-HANDLED result. **The firmware must also
  do it in its interrupt stub at 0x80000200** (one store, before it jumps to NT). The refill
  vector 0x000 does not need it: NT's refill handler only writes the TLB; a refill that must
  go to NT nests to 0x180 (EXL = 1) and is cleared there. This replaces the R4000 rule "ERET
  clears LLbit", which would need a patch at every ERET in NT.

### DMULT, DMULTU, DDIV, DDIVU

64 x 64 -> 128-bit products and 64-bit quotients, computed with 32-bit multiplies and a
shift-subtract divider (the R5900 has no 64-bit multiply/divide; no libgcc call). HI/LO get
bits 63..0 only. Divide by zero is undefined on the R4000; here LO = all ones (DDIV: +1 for a
negative dividend), HI = dividend. DDIV of -2^63 by -1 gives LO = -2^63, HI = 0.
In user mode (KSU = 2) LLD, SCD, DMULT.., DMFC1, DMTC1 give NOTMINE (RI), as on an R4000 with
Status.UX = 0 (NT's setting). `R59EMU_OPT_USER64` allows them.

### COP1 details (R4000, FR = 0)

- 64-bit formats (D, L) use even/odd pairs; an odd register number is reserved (NOTMINE after
  RI, RAISE RI after CpU). L format: MIPS III/IV define D and L the same way with FR = 0 (the
  `ValueFPR` rule: even/odd pair), so CVT.D.L, CVT.S.L, CVT.L.*, ROUND/TRUNC/CEIL/FLOOR.L.* are
  emulated on pairs. (A real R4000 may hand some of them to software as "unimplemented"; the
  visible result after NT's emulator is the IEEE one.)
- R4000 encodings only: C.cond with cc != 0, BC1x with cc != 0, and the R5900-only COP1
  function codes are not ours.
- IEEE 754 by SoftFloat. Rounding mode from FCR31.RM (RN, RZ, RP, RM).
- NaN: legacy MIPS encoding (top fraction bit set = signaling). Default NaN:
  0x7FF7FFFF_FFFFFFFF / 0x7FBFFFFF. A signaling NaN operand: invalid, default NaN. Else the
  first NaN operand (fs, then ft) is returned unchanged. A conversion of a NaN to another FP
  format gives the default NaN of that format. Invalid conversion to integer: 2^31-1 / 2^63-1.
- ABS/NEG are arithmetic (a signaling NaN gives invalid); MOV is not.
- Every arithmetic/convert/compare op sets the cause field to the exceptions that happened.
  If one of them is enabled: RAISE code 15, the destination, the condition bit and the flags
  stay unchanged. Else the flags get them and the result is written. E (unimplemented) is
  never set.
- Underflow: tininess after rounding (**assumption**: the R4000 hands such results to NT's
  software emulator; the host x86 reference also uses after rounding). With the underflow
  enable set, an exact tiny result also signals underflow. FS = 1: a denormal result becomes
  a signed zero with U and I (**assumption** about the R4000 flush).
- CTC1 $31 writes the R4000 writable bits (0x0183FFFF); if it sets a cause bit whose enable
  is set (or E), it returns RAISE 15 after the write, at the CTC1 (R4000 behaviour). CFC1 $0
  returns `fpu->fcr0` (memory mode).

### Delay slots

With Cause.BD = 1 the branch at EPC did not complete. The core decodes it (all R4000 branches
and jumps, branch-likely, BC1T/BC1F/BC1TL/BC1FL with the condition from the hardware FCR31 in
hardware mode or `fpu->fcr31` in memory mode), evaluates it with the registers as they are,
writes the link register (JAL, JALR rd, BxxZAL[L]: EPC + 8) before the slot, runs the slot,
then sets EPC to the target or EPC + 8. A not-taken branch-likely skips its slot, so it never
traps there; only the taken case exists. If the slot raises, the link register gets its old
value back (on PCSX2 the hardware has already written it; the console run prints an `info`
line about this).

### Faults on emulated memory accesses

The core checks alignment and user access to kseg0-3 itself (AdEL/AdES) and calls the hooks
for the rest. A hook reports a fault by its return value; the core then returns RAISE with
code, BadVAddr and `RF_REFILL`, and nothing is changed.

Delivery of a RAISE is the firmware's job (not done yet). Proposal, to be checked on the
console: for codes 1-5, the next handler repeats the access natively (same address, same
direction, e.g. `lw $0`/`sw` of the old value) while EXL is still 1. The CPU then sets Cause,
BadVAddr, EntryHi, Context itself and enters 0x180 again with EPC and BD unchanged (measured:
"Faults with EXL=1: vector 0x180, EPC unchanged"), so NT's handler sees the fault on the
original instruction. A simpler variant: the PS2 hooks do the access natively and let a
nested TLB fault go to NT directly (the emulation is restarted after NT fixes the page).
Code 11 can be raised the same way with any COP1 op while CU1 = 0 (measured for ADD.S with
EXL = 0 only). Code 15 and `RF_BD` have no hardware source: they need a small NT patch
(e.g. the first `mfc0 Cause` in KiGeneralException reads a shadow value) - open.

### Re-entrancy and state

All state is passed by pointer. The only globals are SoftFloat's rounding mode and exception
flags: the core sets them at the start of each FP op and reads them right after, with no hook
call or possible fault in between; the handler runs with EXL = 1 (interrupts off), so nothing
can run in the middle. No global constructors, no libc, no libgcc, no FP instructions in the
core (checked by `make check`).

## SoftFloat

Berkeley SoftFloat 3e (BSD licence, `softfloat/COPYING.txt`), from
github.com/ucb-bar/berkeley-softfloat-3 commit a0c6494 (2025-03-07). Only the f32/f64 files
that the core needs. Changes:

- `platform.h`: own (little-endian, `SOFTFLOAT_FAST_INT64`, no `FAST_DIV64TO32`, no builtin
  CLZ, no `__int128`).
- `mips/specialize.h`, `mips/s_mipsnan.c`: new MIPS legacy-NaN specialization (from the 8086 one).
- `f64_sqrt.c`: one 64 x 64 multiply replaced by `softfloat_mul64To128(...).v0` (avoids `__muldi3`).

## Host tests

`make -C emu/tests` builds and runs everything (x86-64, gcc). Current counts:

| Group | Pass | What |
|---|---|---|
| dmult-ddiv | 789187 | 200000 random/edge pairs vs `__int128` and host division, divide-by-zero choices, user-mode RI |
| branch-ds | 45 | hand-checked table: all branches/jumps in a delay slot, links, BC1x, slot fault restores the link |
| bc1-mem | 12 | trapped BC1x in memory mode with integer, load, store, COP1, faulting and unsupported slots |
| llsc-mem | 34 | LL/SC/LLD/SCD, link rule, faults (AdEL/AdES/Mod/TLBL refill/invalid/DBE), no side effects, LDC1/SDC1, 128-bit halves kept |
| stats | 9 | PC table (weights, sampling, full table), class counts, `frame.pre` |
| fpu-special | 164 | NaN rules, all 16 compares with QNaN/SNaN, traps per enable, FS, FCR31 moves, decode limits, mode selection |
| fpu-d / fpu-s | 192000 each | add/sub/mul/div/sqrt/abs/mov/neg, 6000 inputs x 4 rounding modes, hardware and memory mode, vs host SSE + fenv |
| fpu-cvt | 624000 | all conversions and round/trunc/ceil/floor .w/.l from S/D, cvt from W/L, vs host |
| fpu-cmp | 768000 | 16 conditions x S/D vs host |

Total 2,565,451 checks, 0 failures. NaN inputs are not compared with the host (x86 uses the
other NaN encoding); they are covered by `fpu-special`. A mutation check (RP/RM swapped)
gives about 19000 failures per FP group, so the host comparison does see rounding errors.

## Fast path (`r59fast.S`)

The full path (stub + C) saves and restores all registers with `sq`/`lq` (64 memory operations), asks
the TLB for the instruction and for the data address, and counts. For the frequent traps of NT that is
most of the cost. `r59fast.S` does them with 8 saved registers and native memory accesses.

| Instruction | What the fast path does |
|---|---|
| LDC1, SDC1 | two LWC1/SWC1 on the register pair; then it goes on with the next instruction while that is LDC1/SDC1 too: at most 32, not over the end of the code page. The C library's 64-byte copy loop (8 LDC1 + 8 SDC1) is one trap, not 16 |
| LDC1, SDC1 in the delay slot of BEQ/BNE/BEQL/BNEL, BC1x, J, JAL, JR | evaluates the branch, does the slot, goes on at the new PC as above (the C library's memset loop has its last SDC1 there, the kernel's FP save and restore end with `jr ra; sdc1`) |
| DMFC1, DMTC1 | through a double word in the area |
| LL, SC, LLD, SCD | link rule as in the full path |
| `ll X; addiu Y,X,n; [or T,Y,zero;] sc T` on one address | all of it in one trap (the interlocked add of the compiler and the kernel): X = old, Y = old + n, T = 1. Not done if a register is the base or zero, or the code is not all in one page |
| TRUNC.W.S, C.LT.S, C.LE.S, also in a delay slot as above (not JAL) | integer code; NaN, and a result over 31 bits: full path |

All else goes to the full path, with nothing changed: other instructions, CU1 = 0, another delay slot case, an address that is not aligned, a user access to a kernel address, kseg0/kseg1 above
32 MB.

Interface (firmware `fw/ntvec.S` `nt_v180`, probe `t_vec_fast`):

- ExcCode 10: jump to `r59fast_ri` (k0, k1 free). Every other ExcCode: if the word `r59fast_area` +
  `R59FAST_ARMED` is not 0, jump to `r59fast_fault` with k1 **unchanged**; else as before.
- `r59fast_area[R59FAST_ST / 4]` = address of `struct r59emu_state`, before the vector is installed.
- `R59FAST_CAUSE` (firmware: PCR + 0xff0): the copy of Cause that NT's handler reads.
- User mode: LLD, SCD, DMFC1, DMTC1 are always allowed (`R59EMU_OPT_USER64` is assumed).

Why it is correct:

- **Faults.** The code accesses guest memory natively with EXL = 1, so a TLB refill, invalid or modified
  exception comes to 0x180 with EPC and BD unchanged (measured, cp0probe). `ARMED` is not 0 during these accesses
  and only then. Each access is made before the instruction changes a register, and a double word is in
  one page, so there is no half-done instruction. k1 is the PC of the instruction in work.
  If it is the instruction that trapped, the full path gets it with Cause = RI: it finds the same
  fault with its TLB check and delivers it as before. If instructions before it are done, EPC = that PC and
  `eret`: it traps again as the first one.
- **Interrupts** cannot come in (EXL = 1). The longest run is 33 instructions.
- **User code** cannot reach kernel memory: bit 31 of each address is checked against the mode at the
  trap (KSU) before the access; mapped addresses are checked by the TLB itself.
- **Registers.** Only t0-t7 are saved (`sd`; bits 127..64 are never changed by the code). A guest register is read
  or written by a table of 32 two-instruction entries; the entries of t0-t7 use the save area.
- FCR31: `st->fcr31` gets the same cause and inexact bits as in the full path, C goes to the hardware FCR31.

Counters: `R59FAST_COUNTERS` (class, kernel/user), `R59FAST_TRAPS`, `R59FAST_FAULTS`. One of
`R59FAST_PERIOD` = 127 traps takes the full path with `stats->weight` = 127: the PC table is a sample of all
RI traps and costs nothing on the other 126 (`stats->sampled`).

`frame.pre`: the instruction word that the fast path has read already; the full path then does not
fetch it (one TLB check less). 0 = fetch.

Tests: `probes/r59emu` runs all vectors two times (full path only, then with the fast path) and compares
3000 random pieces of code between the two paths, in kernel and in user mode, with refill, invalid, read-only, not aligned and
kernel addresses. The host tests cover `pre`, `weight` and `sampled` (`t_stats.c`).

Cost, `probes/r59emu` "time" lines in the patched PCSX2 (Count of its interpreter; NOT console cycles):

| | trap + eret | + save/restore | + C, simple hooks | + TLB hooks | + statistics = full path before | fast path |
|---|---|---|---|---|---|---|
| ldc1 | 9 | 195 | 526 | 637 | 736 | 146 |
| ll | 9 | 195 | 488 | 598 | 690 | 159 |
| ll, addiu, or, sc | 22 | 392 | 973 | 1193 | 1376 | 242 |
| 64-byte copy (16 instructions) | 180 | 3133 | 8402 | 10167 | 11757 | 810 |
| 64-byte fill (8, one in a slot) | - | - | 4314 | 5248 | 6048 | 510 |
| dmtc1 | 9 | 195 | 495 | 548 | 642 | 132 |
| trunc.w.s | 9 | 195 | 637 | 689 | 802 | 160 |
| c.lt.s | 9 | 195 | 664 | 717 | 841 | 178 |
| add.d (full path) | 8 | 193 | 787 | 839 | 959 | 922 |

## Statistics (stage 5)

`struct r59emu_state` has a new last member `stats` (NULL: off; the firmware sets it). With it,
`r59emu_handle` counts every RI/CpU trap it looks at: emulated instructions per class and mode
(`cls[kernel|user][R59EMU_C_*]`: LL/SC, DMULT/DDIV, LDC1/SDC1, D arithmetic, other D, conversions,
compares, DMFC1/DMTC1, single/word/moves in memory mode, BC1, other), delay-slot cases, NOTMINE and
RAISE results, and the trapping EPC with its instruction word in a 128-entry open-addressing table (8 probes;
misses go to `pc_lost`). No other behaviour changes; `make -C emu/tests` passes unchanged (2,565,431 checks).
