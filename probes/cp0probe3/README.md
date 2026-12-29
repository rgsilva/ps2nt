# cp0probe3

A third PS2 EE test program. It measures the R5900 behaviour that cp0probe and cp0probe2 did not
measure: the short-loop erratum (M6) first, then M2, M4, M5, M8, M9, M10 and the rest of M3
(the marks M1, M2, ... in `docs/kernel-patches.md`). Case numbers start at 30.

The infrastructure is a copy of cp0probe2: kernel mode entry, own stubs at the five exception vectors,
one common handler, `c_panic` for an unexpected exception, cache flush with `sync.l`/`sync.p` around
every CACHE op, one `printf` per output line, `CP0PROBE3 CASE n` markers, the result pages on screen.
cp0probe and cp0probe2 are not changed.

Changes to the handler, compared to cp0probe2:

- `ACT_IRQONCE`: the first interrupt sets Compare = Count + `exc_ctl.wd` and returns to EPC with
  Status unchanged; the next interrupt returns to the resume label (watchdog). Used by 30e.
- `ACT_IRQCOUNT`: every interrupt ANDs/ORs Status into `exc_ctl.stand/stor`, writes `exc_ctl.intcack`
  to INTC_STAT (if not 0), sets Compare = Count + wd, returns to EPC with Status unchanged. Used by 33.
- only the `sq`/`lq` handler (no `exc_entry64`).

## The short-loop erratum: what is documented

**binutils**, `gas/config/tc-mips.c`, function `can_swap_branch_p` (source:
https://sourceware.org/git/?p=binutils-gdb.git;a=blob_plain;f=gas/config/tc-mips.c;hb=HEAD, read 2026-12-24),
verbatim:

    /* On the R5900 short loops need to be fixed by inserting a NOP in the
       branch delay slot.

       The short loop bug under certain conditions causes loops to execute
       only once or twice.  We must ensure that the assembler never
       generates loops that satisfy all of the following conditions:

       - a loop consists of less than or equal to six instructions
         (including the branch delay slot);
       - a loop contains only one conditional branch instruction at the end
         of the loop;
       - a loop does not contain any other branch or jump instructions;
       - a branch delay slot of the loop is not NOP (EE 2.9 or later).

       We need to do this because of a hardware bug in the R5900 chip.  */

The code under that comment: the check is done only for a branch with a 16-bit PC-relative
target in the same frag whose value is known; `beq $0,$0`, `bgez $0` and `bgezal $0` (unconditional)
are excluded; the loop is short if `branch address - target address <= 20` bytes (before the swap, so
with the slot filled from the instruction before the branch: at most 6 words with the slot); if no
instruction in the loop is a branch or jump, the swap is refused and a `nop` stays in the slot.
`mips_fix_r5900` is on by default when `-march=r5900` and no `-m[no-]fix-r5900` is given.
This code runs only when gas fills delay slots itself (`.set reorder`). Code written with
`.set noreorder` or as `.word` is never changed.

**GNU as manual** (`as.info` in `tools/ps2dev/iop/share/info`): "`-mfix-r5900` ... Do not attempt
to schedule the preceding instruction into the delay slot of a branch instruction placed at the end of a
short loop of six instructions or fewer and always schedule a `nop` instruction there instead. The short
loop bug under certain conditions causes loops to execute only once or twice, due to a hardware bug in
the R5900 chip." **GCC** `mips.opt`: "Work around the R5900 short loop erratum." The ps2dev GCC has
`-mfix-r5900` enabled and `-mabi=n32` (measured: `gcc -Q --help=target`).

Not documented in these sources: the "certain conditions", whether branch-likely loops are affected,
and whether branch prediction is involved. "EE 2.9 or later" means that a `nop` slot avoids the bug
only on later EE revisions. Console PRId is 0x2e43 (cp0probe); that this is "later than 2.9" is my
reading of the revision field (from memory, not verified).

**Config bits** (frno7 Linux `ps2-v5.4`, `arch/mips/include/asm/mipsregs.h`, verbatim):
`R5900_CONF_BPE (1 << 12) /* Enable branch prediction. */`, `NBE (1 << 13)` non-blocking load,
`BE (1 << 15)` big-endian (read-only), `DCE (1 << 16)`, `ICE (1 << 17)`, `DIE (1 << 18)` double issue.
Console Config = 0x00073443 (cp0probe): BPE, NBE, DCE, ICE, DIE all 1.
**BFH**: `CACHE 0x0c` = BTAC flush (from memory, EE Core manual; not checked against a source).

## How case 30 works

The loops under test are never seen by the assembler. They are built at run time from instruction
words (`loopgen.c`) or copied word by word from NTOSKRNL.EXE (`ntcode.h`), written into `cbuf`
(16 KB, 64-byte aligned, filled with `break 0x3ff` before each placement), and flushed with
`flush_all`. So no `nop` can be added. The probe's own asm is `.set noreorder` and assembles as written
(checked in the disassembly: `make dis`, e.g. `flush_all`).

- **Runner** `lt_run` (asm): loads `$1-$24, $30` from `lt_in`, sets Compare = Count + watchdog,
  sets Status = IE|EIE|IM7, `jalr` to the loop code, stores `$1-$25, $30` to `lt_out`, restores.
  The loop code is `nop` (entry), the loop, `jr ra`, `nop`.
- **Reference**: a small MIPS simulator (`sim_run` in `loopgen.c`) runs the same words on a copy of the
  registers and of the data window. Real result and simulator result must be equal: all registers
  `$1-$24, $30` (low 32 bits) and the window bytes that the loop touched (plus 64 bytes on each side).
  The NT functions (30g) are checked against C `memset`/`memmove`/byte sum instead.
  `make hosttest` runs the generator and the simulator on the host: every synthetic loop must give its
  wanted iteration count (2152 configs, 0 bad), every NT extract must end (all end).
- **Data window**: VA 0x50000000-0x50001fff, one TLB pair (entry chosen like cp0probe2, index 46 on the
  console) on the static array `win`. The pages before and after are not mapped, so a loop that runs
  away with a pointer gets a TLB refill (reported as `exc`).
- **Watchdog**: Compare = Count + 3000000 (about 10 ms) before each run, IE+EIE+IM7, action
  `ACT_IRQRESUME`: a run that does not end is stopped and reported as `watchdog`.

Generated loop (words from the branch target to the delay slot = L):

    top: [addiu s0,s0,1]        iteration counter, only if there is room
         [addiu s7,s7,1 ...]    fillers up to L
         [update]               if the slot is not the update
         [sltiu s4,s1,1]        beq/beql only (s4 = (s1 == 0))
         branch -> top
         slot

Branch kinds: `bne s1,s2` (s1 a pointer, +4), `bnez s1` (-1), `beq s4,$0` (-1), `bgtz s1` (-1),
`bltz s1` (+1, from -n), `bgez s1` (-1), `bnel s1,s2`, `bnezl s1` (= `bnel s1,$0`), `beql s4,$0`.
Slot kinds: `nop`; `upd` (the update of s1, `addiu s1,s1,step`: the slot that the loop needs);
`load` (`lw s6,-4(s1)` for bne/bnel, else `lw s6,0(s3)`); `store` (`sw s1,-4(s1)` for bne/bnel, so every
element gets its own address, else `sw s1,0(s3)`); `unrel` (`addiu s5,s5,7`, not used by the loop).
s1/s2 start values give exactly n iterations (checked by `make hosttest`).

NT loop extracts (30f): 31 loops from `gen_ntcode.py` (`LOOPS`): the four KiInitializeSystem vector copy
loops (the "KiSystemBegin" copies to 0x000/0x080/0x100/0x180), the KiInitializeSystem `bgtz` table fill,
RtlFillMemory (word, byte), RtlMoveMemory (word, byte, lwr/lwl, backward word, backward lwr/lwl),
RtlFillMemoryUlong, and 10+ of the shortest loops of the kernel with a filled slot (KdpComputeChecksum,
KdpQuickMoveMemory, CmpCopyCompressedName, IopLookupBusStringFromID, MiCreateImageFileMap,
MiMapViewOfPhysicalSection, RtlCreateHeap, RtlCopyString, ProbeForWrite) and with branch-likely
(PfxRemovePrefix x2, RtlNextUnicodePrefix x2, MmLoadSystemImage, IopAssignResourcesPhase2,
FsRtlIsNameInExpressionPrivate, IopReadyDeviceObjects, MapPhysicalMemory). Loops with `ll` are left out
(Reserved Instruction on the R5900, cp0probe). Each extract runs with its own register and memory setup
(`su_*` in `loopgen.c`: lists, strings, buffers in the window) for 2-4 parameters, at its original
address mod 64 and shifted by 4, 12, 36 bytes.

NT functions (30g): RtlZeroMemory/memset/RtlFillMemory/RtlMoveMemory (= memcpy = memmove = RtlCopyMemory)
as one copy of 0xa8710-0xa8ce8, RtlFillMemoryUlong, KdpComputeChecksum. Lengths 0-64, 100, 255, 1000;
destination alignment 0-7, source alignment 0-7 (move), overlapping moves with distance
±1, ±3, ±4, ±8, ±13; code at the original address mod 64 and +32.
KiFlushTb runs in case 36 (risky ELF) because it makes duplicate TLB entries.

## Files

| File | Content |
|---|---|
| `cp0probe3.c` | cases, output, driver |
| `loopgen.c`, `loopgen.h` | loop generator, NT extract setups, MIPS simulator (also built for the host) |
| `hosttest.c` | host check of `loopgen.c` (`make hosttest`) |
| `probe_asm.S` | handler, `lt_run`, TLB helpers, test stubs |
| `ntcode.h` | NT kernel code (generated, do not edit) |
| `gen_ntcode.py` | writes `ntcode.h` (checks: no relocation, no j/jal, branches stay inside) |
| `probe.h` | `exc_ctl` layout shared by C and assembly |
| `run.sh` | PCSX2 runs |
| `RESULTS.md` | result table of PCSX2, summary of the console runs |
| `logs/` | PCSX2 logs |

## Build

Needs the Docker image `ps2dev/ps2dev:v2.0.0` (wrappers in `../../tools`) and the SDK copy in
`tools/ps2dev` (`tools/get-ps2dev.sh`).

    cd probes/cp0probe3
    make both                       # cp0probe3.elf and cp0probe3-risky.elf
    make                            # cp0probe3.elf: cases 30 31 32 33 34 35 37 (31 without 31c)
    make risky                      # cp0probe3-risky.elf: cases 31 (with 31c) 35 (with 35d) 36
    make CASES="30 34"              # only some cases
    make SKIP="30q 30r 33b"         # skip sub-cases (the line says "skipped")
    make EXTRA=-DFAIL_CAP=40        # more FAIL lines per group (default 12)
    make hosttest                   # host check of the generator and the simulator
    make dis                        # cp0probe3.dis

## Run in PCSX2

    ./run.sh interp                                     # logs/interp.{log,txt}
    ELF=cp0probe3-risky.elf TAG=-risky ./run.sh interp  # logs/interp-risky.{log,txt}

Stock PCSX2 does not have the erratum and is not the reference. It also raises no CpU, no TLB invalid
and no FP-related exception, TLBP never hits, and many CP0 bits are fully writable there.
The PCSX2 run shows that the generator, the simulator and the result checks agree (0 fails).

## Run on the console

With ps2link on the console:

    docker run --rm --network host -v $PWD:$PWD -w $PWD ps2dev/ps2dev:v2.0.0 ps2client -h CONSOLE_IP -t 300 execee host:cp0probe3.elf

and, after a console reset, the same with `host:cp0probe3-risky.elf`.
Reset the console by hand before each run. Case 30 runs about 38000 loop runs and 34500 NT function
calls; in PCSX2 it took 17 s, on the console expect less than a minute. `-t 300` gives margin
(cp0probe2 used `-t 60`).

If the output stops, the last `CP0PROBE3 CASE n` line or the last printed line tells where. Case 30
prints its lines after every group (checkpoints), and before the first BFH.

## Line format

`<case><letter> <what>: <result>`. Common parts: `v180 c9 bd0 epc=...` = vector 0x180, ExcCode 9,
Cause.BD 0, EPC; `ce2` = Cause.CE for a Coprocessor Unusable exception.

### 30: short loops (M6)

Groups with Config as found (BPE=1 on the console): `30a`-`30g`. The same groups with Config.BPE=0:
`30q`=a, `30r`=b, `30s`=c, `30t`=d, `30u`=e, `30v`=f, `30w`=g.

- `30a BTAC flush (CACHE 0x0c BFH) first use` / `30a BFH returned, exceptions N`: printed around the
  first BFH. If the output stops between them, BFH hangs the console.
- `30a control`: checks of the checks, before the groups: a correct run must pass, the same run with
  a wrong expectation must be `detected`; an endless register loop must end by `watchdog` (cycles,
  iterations, the interrupt record); a pointer loop that runs away must end with a TLB exception at
  `badv=50002000` (the guard page). Skip with `SKIP=30a0`.
- `30h` (BPE as found) and `30x` (BPE=0): Count cycles, best of 3: a 4-word `bnez` loop x100000,
  RtlMoveMemory 4096 bytes aligned and 4095 bytes with src+1, KdpComputeChecksum 4096 bytes.
  The difference between 30h and 30x is the cost of BPE=0.
- `30i`: Config, then Config written from kseg1 code with the same value, with BPE=0, and restored;
  the value read back after each write. If BPE does not clear, 30q-30x are skipped.
- `<id> FAIL L<L> <branch>/<slot> n=<n> top%64=<A> <kuseg|kseg0|kseg1> [irq@<k>] runs <mask>: <detail>`:
  one failing configuration. `<mask>` has one character per run: `.` pass, `X` fail. Runs: r0 = first
  run after the code was written (the BTAC can still hold entries of the previous configuration at the
  same address), r1, r2, ... = repeated at once, the run after the BTAC flush is named in the
  "by run index" line (r4 in 30a, r2 in 30b/30c, r1 in 30d, none in 30e). `<detail>` is from the first
  failing run: `exc|watchdog vXXX cN epc=top+K badv=...` (K = words from the loop top);
  `iters want n got m` (s0, only if the loop has the counter); up to 4 registers `name want X got Y`;
  `mem N diffs, first +OFF want X got Y` (OFF = offset in the window). At most 12 FAIL lines per group.
- `<id> total (<group>, <mode>, Config=X): C configs, R runs, F failed runs (bad, exc, watchdog),
  N failed configs`. "bad" = the loop ended normally with a wrong result. `sim errors` must be absent
  (else the probe has a bug).
- Only when there are failures: `<id> failed configs by L / branch / slot / n` and
  `<id> failed runs by run index ...; failed configs by top%64` (30b).
- Groups: `a` matrix L 2-8 x 9 branch kinds x 5 slot kinds x n 1,2,3,4,5,8,100,1000 (2152 configs,
  5 runs each, top at offset 16 of a 64-byte line, kuseg code = the ELF's own mapping, cached);
  `b` alignment: L 2-6, bne/bnez/bnel, slot upd/store, n 2/3/1000, top%64 = 0..60 step 4 (loops that
  cross a cache line included); `c` same as a but kseg0 code, L 2-6, n 1/2/3/1000; `d` kseg1
  (uncached) code, L 2-6, 6 branch kinds, slots upd/store/load, n 1/2/3/5/100; `e` a timer interrupt
  (Compare = Count + 150/400/1000/2500) inside 1000-iteration loops, the handler returns to EPC; extra
  counts `irq taken`, `EPC in loop` (EPC inside the loop words), `BD=1` (EPC was a branch, interrupt
  taken in its delay slot); `f` NT loop extracts; `g` NT functions.
- `30f FAIL <NT symbol+offset> (<words>) p=<param> iters <n> top%64=<A> runs <mask>: <detail>`
  (n from the simulator; runs r0, r1, r2 after BFH). `30f total` and `30f failed configs by loop`.
- `30g FAIL <function> dst= src= len= fn%64=: <returned|watchdog|exception>; v0 want/got; mem ...`.
  `30g total`: calls and failures per function.

### 31: CP0 registers 17-19 (M2)

- `31a`: Config and regs 17, 18, 19 read (cp0probe: on the console they read as Config).
- `31b`: from kseg1 code, interrupts off: write the current Config value to reg 17/18/19, read Config
  and the register, restore Config with `sync.p`. Config "after" = Config right after the write.
- `31c` (risky ELF only, RESREG=1): the same with Config ^ BPE: `unchanged` = the write did not reach
  Config; `CHANGED` = it did (then the NT writes to 17-19 must be patched, groups B/C).

### 32: EntryLo bits 30/31 (M4)

- `32a`: `mtc0`/`mfc0` of EntryLo0/EntryLo1 with bit 30, bit 31, both, and ffffffff (no TLB write).
- `32b EntryLo<0|1>|<bits>`: a TLB entry for VA 0x40000000 (pair: two RAM pages of `pages[]`) with the
  bits set in one EntryLo; `tlbr` read back; through VA +0x100 (even) or +0x1100 (odd): `lw` the old
  word, `sw` a pattern, `lw` back (`same`/`DIFFERENT`/`exc`). Then the pattern is searched in RAM
  (`RAM pageN+OFF` = the normal page) and in the scratchpad view at 0x70000000-0x70003fff (the EE
  kernel's TLB entry; the count of unreadable words is shown). The old word is written back through
  the same mapping.

### 33: EIE across interrupts, EI/DI (M8)

- `33a`: timer: 100 interrupts in a row (Compare re-armed in the handler, Status not touched by the
  handler). Status AND/OR over all handler entries, the first handler Status, and Status in the main
  code after the last `eret`. "EIE always 1: yes" and "after ... EIE=1" = nothing clears EIE.
- `33b`: the same with 20 INTC vblank interrupts (INTC_MASK = vblank start only, acked in the handler).
- `33c`: `di`/`ei` in kernel mode and in user mode with EDI=0 and EDI=1: Status before -> after, or
  `exc cN`. (User mode needs CU0 for the `mfc0`; the line says `skipped` if CU0 is 0.)

### 34: FPU control (M10)

- `34a`: FCR0; FCR31 written 0 and ffffffff and read back; each bit alone: which bits read back, which
  read 1 after writing 0, which writes trapped.
- `34b`: FCR31 = 0..3 (the R4000 RM field): `add.s` 1+0.75 ulp and -1-0.75 ulp, `cvt.w.s` of
  2.5, -2.5, 2.7, -2.7. If the results do not change with FCR31, RM does not exist.
- `34c`: FCR31 = 0, then div 1/0, div 0/0, mul max*max, mul min*min, sqrt -1, add 1+1, cvt.s.w 16777217:
  result bits / FCR31 after (which flag and cause bits the hardware sets).
- `34d`: FCR31 = 00000f80 (R4000 enable bits), the value read after writing ffffffff, and the
  single-bit mask from 34a; then div 1/0 and mul max*max: result/FCR31 or `exc cN`.
- `34e`: exceptions in case 34 and how many were FP exceptions (ExcCode 15).

### 35: CU2/CU3, COP2, MMI (M5)

- `35a`: Status with CU3, CU2, both, CU1-3 cleared: read back (interrupts off, kseg0 code).
- `35b`: `qmfc2`, `cfc2`, `vnop`, `sqc2 $vf0` with CU2=0 and CU2=1: `ran` or `exc cN ceM`
  (expected on the console: `exc c11 ce2` with CU2=0, from memory).
- `35c`: `paddw`/`pextlw` with CU0-3 all 0 (kernel mode) and in user mode with CU0 only.
- `35d` (risky ELF only): COP3 opcode 0x4c000000 with CU3=0 and CU3=1. A line is printed before it.

### 36: TLB entries with the same VPN2 (M9, risky ELF only)

NT (seen in the kernel, `docs/kernel-analysis.md` Q5): KiFlushTb writes EntryHi = 0x80000000|ASID and
EntryLo0 = EntryLo1 = 0 into every flushed entry: many entries get the same VPN2.

- `36a`/`36b`: 2 / 4 INVALID entries (EntryLo 0) with EntryHi 0x40000000|ASID at index 46 down; then
  `tlbp` (Index), a load from 0x40000010 (exception), cleanup (distinct VPN2), a load again. Status
  after each step; `TS=` shows Status bit 21 (R4000 TLB shutdown) after tlbp, after the load, after cleanup.
- `36c`: the NT KiFlushTb copy (0xaf29c, 26 words) with t0 = 39, t3 = 48, BPE=1 and BPE=0: entries
  39-47 are first set to markers; the line gives how many got the new EntryHi (9 = no short-loop
  failure), t0 after the loop (48), and the readback of entries 39 and 47.
- `36d`: after the BPE=0 run of 36c, `tlbp` for 0x80000000|ASID with 9 matching entries: Index, TS.
- Every step prints a `start` line first; if the output stops there, that step hung.

### 37: CP0 write/read (M3 rest, M11, other)

- `37a <reg>`: write ffffffff, 0, c0123458, 80001234 and read back, for Index, Random, EntryLo0/1,
  Context, PageMask, Wired, BadVAddr, EntryHi, Compare, EPC, PRId, TagLo, TagHi, ErrorEPC
  (each restored at once; kseg0 code; interrupts off).
- `37b`: Wired = 0/20/47/63, Random read right after.
- `37c` (M11): Count = Compare = 0 as KiSystemBegin does: Cause.IP7 at once, after 16 and 116 nops;
  then Compare = Count + 16: IP7 after 32 nops.
- `37d`: PCCR, PCR0, PCR1 (`mfps`/`mfpc`), BPC (`mfbpc`) read (encodings from memory; an exception
  is caught and shown). NT puts KiXTbMiss at 0x80 (performance counter vector): PCCR must be off.

The last lines: `CP0PROBE3 vector entries over all cases` (counts per vector) and `CP0PROBE3 END`.

## Risks on the console

- 30: all loop code is new for the console. A wrong loop is stopped by the watchdog or by the guard
  pages; it can only write inside the 8 KB window. The first BFH (`CACHE 0x0c`) is new: if it is not
  BFH on this silicon, it can give an exception (then `c_panic` prints it and the probe stops) or hang
  (the line before it tells). BPE=0 is written from kseg1 code with `sync.p`; `leave()` always writes
  the start value back before printing.
- 30d runs code uncached; 30e takes timer interrupts inside the loops.
- 31b writes the current Config value to regs 17-19 (no change if the write goes to Config).
  31c (risky ELF) changes BPE for 3 instructions if regs 17-19 alias Config.
- 32b maps two RAM pages and, with EntryLo0 bit 31, the scratchpad; it writes one word and writes the
  old value back. If bit 30 changes the physical address in an unknown way, one word at that address
  is written and restored (not expected: the R5900 PFN field is bits 6-25, from memory).
- 33a/33b enable the timer / vblank interrupt for 100 / 20 interrupts; INTC_MASK is restored.
- 33c runs `di`/`ei` in user mode (IM bits 0, no interrupt possible).
- 34 writes FCR31 with all bits set (restored); on an R4000 this traps at once (here it is caught).
- 35b runs COP2 instructions that read VU0 (vf0, vi0) only. 35d (risky ELF) runs a COP3 opcode.
- 36 (risky ELF) makes duplicate TLB entries on purpose and does a `tlbp` with several matches.
  An R4000 can shut down its TLB (Status.TS); the R5900 behaviour is unknown. It runs last in the risky
  ELF; leave() rewrites all 48 entries.
- 37a writes every listed CP0 register for a few instructions (Wired, PageMask, EntryHi, Compare
  included) and restores it; the code runs from kseg0 with no TLB access in between.

## Not covered (still open)

- Self-modifying or DMA-loaded code paths of NT, user-mode binaries and drivers with short loops
  (only kernel loops are tested; the same encodings appear in user code).
- Double issue (Config.DIE) off: not tested (only BPE).
- Short loops in the delay slot of an interrupt return path with a real NT handler (30e uses our handler).
- M7 is in cp0probe2 (case 21), M1 in cp0probe2 (case 20), M11 partly in cp0probe2 (25b) and 37c here.
- Reg21 (R10000 FrameMask, written by NT only for PRId impl 9): not written (not reached on the R5900).
- KiFlushTb on all non-wired entries (NT's real range Wired..47): only 39-47 (unused by the EE kernel).
- The R5900 debug registers (BPC etc.) are only read.
