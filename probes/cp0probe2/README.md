# cp0probe2

A second PS2 EE test program. It measures R5900 behaviour that the first probe
(`../cp0probe`) did not measure. Each measurement helps to decide how the NT 4.0 MIPS
kernel can run on the console. Case numbers start at 20.

The infrastructure is a copy of cp0probe: kernel mode entry, own stubs at the five
exception vectors, one common handler, `c_panic` for an unexpected exception, cache flush
with `sync.l`/`sync.p` around every CACHE op, one `printf` per output line, and the
`PREFLIGHT` build option. cp0probe itself is not changed.

Changes to the handler, compared to cp0probe:

- it stores Count at entry (`exc_ctl.cnt`, used by case 25a);
- on an interrupt it also clears Cause.IP0/IP1 (case 20);
- action `ACT_IRQRESUME`: an interrupt returns to the resume label (watchdog in 21j);
- a second copy, `exc_entry64`, saves t0-t3 with `sd`/`ld` instead of `sq`/`lq` (case 24c).

`ntcode.S` holds four NT functions copied word by word from `NTOSKRNL.EXE` of your own CD (`make` takes it from there; not in git)
(made by `gen_ntcode.py`; the ranges have only PC-relative branches and no base relocations):
KeFillEntryTb, KiFlushSingleTb, KiRequestSoftwareInterrupt, KiTbMissStartAddress3.x.

## Files

| File | Content |
|---|---|
| `cp0probe2.c` | cases, output, driver |
| `probe_asm.S` | handlers, TLB helpers, test stubs |
| `ntcode.S` | NT kernel code copies (generated) |
| `gen_ntcode.py` | writes `ntcode.S` (needs your own Windows NT CD image, `NTCD=`) |
| `probe.h` | `exc_ctl` layout shared by C and assembly |
| `run.sh` | PCSX2 runs (copy of the cp0probe pattern) |
| `RESULTS.md` | result table of PCSX2, summary of the console run |
| `logs/` | PCSX2 logs |

## Build

Needs Docker image `ps2dev/ps2dev:v2.0.0` (wrappers in `../../tools`) and the SDK copy in
`tools/ps2dev` (`tools/get-ps2dev.sh`).

    cd probes/cp0probe2
    make both                       # cp0probe2.elf and cp0probe2-cache.elf
    make                            # cp0probe2.elf: cases 20 21 23 24 25 26 27
    make cache                      # cp0probe2-cache.elf: case 22 only (CASE22=1)
    make CASES="20 24"              # only some cases
    make SKIP="21j 26b"             # skip sub-cases (the line says "skipped")
    make RESREG=1 EE_BIN=x.elf      # also case 27c (risky, see below)
    make EXTRA=-DPREFLIGHT EE_BIN=cp0probe2-pf.elf   # step-by-step enter/leave check first

Build values: `HAZ_N` (iterations per hazard sequence, default 1000) and `C22_RUNS` (loop
runs per case 22 variant, default 1000), e.g. `make EXTRA=-DHAZ_N=100`.

## Run in PCSX2

    ./run.sh interp                                     # logs/interp.{log,txt}
    ELF=cp0probe2-cache.elf TAG=-cache ./run.sh interp  # logs/interp-cache.{log,txt}

Stock PCSX2 is not the reference: it raises no RI/CpU/AdEL, TLBP never hits, Random is 0,
Cause and Status keep bits that the console does not have, and the timer is not cycle exact.

## Run on the console

With ps2link on the console:

    docker run --rm --network host -v $PWD:$PWD -w $PWD ps2dev/ps2dev:v2.0.0 ps2client -h CONSOLE_IP -t 60 execee host:cp0probe2.elf

and, after a console reset, the same with `host:cp0probe2-cache.elf`.
`ps2client reset` is not reliable: reset the console by hand before each run.

Output: `CP0PROBE2 CASE n` is printed before each case. The result lines of a case are
printed after the case. If the output stops, the last `CP0PROBE2 CASE n` line tells which
case hung. Rebuild with `SKIP="<sub-case ids>"` and run again. Case 22 prints a
`22x start: ...` line before each variant, so the last line names the variant that hung.
At the end, the screen shows all lines in pages (as cp0probe: 15 s per page, pad 1
right/left for next/previous).

## Line format

`<case><letter> <what>: <result>`. Common parts:

- `v180 c9 bd0 epc=ok`: vector 0x180, ExcCode 9, Cause.BD 0, EPC as expected.
- `bad/1000: n0=X n1=Y`: in 1000 runs of the sequence with 0, 1, ... nops, X and Y runs
  gave a wrong value.
- `ok/bad/exc`: runs with the right value / a wrong value / an exception.
- Histograms `none:N <0:N 3:N >=24:N`: count per instruction offset (EPC - label)/4;
  `none` = no exception taken.

## Cases and what each line means

### 20: software interrupts (Cause.IP0/IP1)

NT requests APC and DPC interrupts with `mtc0 Cause` (bits 8, 9) and unmasks them with
Status.IM0/IM1.

- `20s`: Status in user and kernel mode at start.
- `20a`: Cause before; Cause after writing bits 8,9 = 1 (which of IP1,IP0 stick); after
  writing them 0.
- `20b`: Cause after writing ffffffff and after writing 0; the XOR is the set of bits that
  follow a write (the writable mask). Cause is restored after.
- `20c`: Status after writing IM0|IM1 (interrupts off): do IM0/IM1 exist.
- `20d`-`20g`: set Cause.IP0|IP1 and Status.IM0|IM1, with the 4 IE/EIE combinations; spin
  10 ms. `taken` gives vector, ExcCode, Cause, Status in the handler; `not taken` gives
  Cause after. The handler clears IP0/IP1.
- `20h`, `20i`: NT's own KiRequestSoftwareInterrupt (copy) for APC (1) and DPC (2), called
  with IM0|IM1, IE and EIE on. Cause after.

### 21: CP0 hazards without sync.p

NT has no `sync.p`. It uses nops (0 to 3) between CP0 writes and their users. Each line
runs a sequence 1000 times without any sync between the parts under test.

- `21a`: `mtc0 Status; N nops; mfc0 Status`, N = 0..3. The written value toggles IE|EIE|EDI
  (IM bits 0, so no interrupt). `n0=` wrong reads per N.
- `21b` (line 1): write PageMask, Index, EntryHi, EntryLo1, then EntryLo0 last, `tlbwi` at
  once, N nops, `lw` through the new mapping. The PFN alternates between two pages, so a
  stale entry gives the other page's value (`bad`).
- `21b` (line 2): same with EntryHi written last; the VPN alternates. A stale EntryHi gives
  a TLB refill (`exc`).
- `21c` lines: `tlbwi; N nops; tlbr` (stale entry read); `tlbr; N nops; mfc0 EntryLo0`
  (stale register); `tlbwi; N nops; tlbp` (new entry not found); `mtc0 EntryHi; N nops;
  tlbp` (probe with the old EntryHi; NT uses 3 nops); `tlbp; N nops; mfc0 Index` (old
  Index; NT uses 2 nops). Numbers in brackets: the last wrong value.
- `21d` (line 1, 2): Cause.IP7 (timer) or IP2 (vblank) is pending, then `mtc0 Status`
  sets IE+EIE; histogram of how many instructions after the mtc0 the interrupt is taken.
- `21d` (line 3): Compare = Count + k (k = 0..99, 10 times each), enable, 24 nops,
  `mtc0 Status` that disables, 8 nops. Histogram of EPC relative to the disabling mtc0:
  `<0` = taken before it, `0` = at it (not yet executed), `1`..`8` = **taken after the
  disable** (the hazard NT code like KiSwapThread does not cover), `none` = not taken,
  `pre` = IP7 was already pending before the enable.
- `21e`: EPC preset (synced) to an "old" label, EXL = 1, `mtc0 EPC` new label, N nops,
  `eret`: `new/old/other` per N. `NT(...)` is the KiServiceExit tail: `mtc0 Status (EXL);
  mtc0 EPC; nop; nop; eret`.
- `21f`: Status.CU1 changed (1 to 0, or 0 to 1), N nops, then `mtc1` or `add.s`:
  `ran/exc(code)`. With CU1 0->1, `exc` means the old CU1=0 was still used. With 1->0,
  `ran` means the old CU1=1 was still used.
- `21g`: `mtc0 Status` with KSU = user, then 6 loads from 0x80000000. Histogram of the
  first faulting load (offset 1 = the load right after the mtc0), and its ExcCode.
- `21h` (line 1): NT KeFillEntryTb copy on an entry that already exists at index 47
  (TLBP hit, TLBWI). Wired = 47, so a TLBWR would also land at 47 and no duplicate is
  possible. `ok/bad/exc` of a load after the return; `entry 47 updated`.
- `21h` (line 2): same with no entry (TLBP miss, TLBWR, Wired = 47): `at 47` / `elsewhere`.
- `21i`: NT KiFlushSingleTb copy, then a load from the flushed page.
  `refill(want)` = correct; `invalid` = TLBWI used the old EntryHi (entry stays with V=0);
  `no-exc` = the flush did not take effect; `entry cleared` = TLBR shows the kseg0 VPN.
- `21j`: NT's TLB refill handler (KiTbMissStartAddress3.x, uses TagLo as scratch, `nop;
  tlbwr; nop; nop; mtc0 TagLo; eret`) copied to 0x80000000. Context PTE base 0, so the
  handler reads the PTE pair from our buffer. 1000 loads from an unmapped VA. A timer
  watchdog (100 ms) ends a refill loop (`watchdog=1`). TagLo after the runs.

### 22: CACHE without barriers (cp0probe2-cache.elf only, CASE22=1)

cp0probe found that a flush loop without `sync.l`/`sync.p` hangs the console at random.
Each variant runs 1000 times. A `22x start` line is printed before it and a `22x ... done`
line after it.

- `22a` D index writeback-invalidate (0x14) over the D cache, `sync.l` after each op (control).
- `22b` same, `sync.l` once before each pass. `22c` same, no sync.
- `22d` I index invalidate (0x07), `sync.p` after each op (control). `22e` same, no sync.
- `22f` DHWBIN (0x18), `22g` DHIN (0x1a), 128 times on one private 64-byte data line, no sync.
- `22h` IHIN (0x0b), 128 times on one code line that is never run, no sync.
- `22i`-`22p`: the same 8 variants run from kseg1 (uncached code).

### 23: vectors for the firmware design

- `23a`: Status |= BEV, read back, restore, within 4 instructions, with interrupts off and
  no memory access: is BEV writable. No exception is taken with BEV = 1.
- `23b`: first 4 words of the ROM at each BEV vector (0xBFC00200 refill, 280 counter,
  300 debug, 380 common, 400 interrupt).
- `23d`: first word of the EE kernel's handler at 0x80000000/080/100/180/200.
- `23c` (printed at the end): entries into the 0x080 and 0x100 vector stubs (performance
  counter / debug) over all cases; 0 expected.

### 24: 128-bit register state

- `24a`: no exception: 10 registers loaded with `lq` / `pmthi` / `pmtlo` and SA read back
  unchanged (control).
- `24b`: same registers, then `break`; the handler saves t0-t3 with `sq`/`lq`. Per
  register: `=` all 128 bits kept, `:U` bits 127..64 changed, `:L` bits 63..0 changed.
  Detail lines show both values. k0/k1 are changed by the vector stub (expected for L);
  the U part tells if 64-bit instructions (`lui`, `addiu`, `lw`) keep bits 127..64.
- `24c`: same with the handler that saves t0-t3 with `sd`/`ld` (as NT): shows if t0/t1 lose
  bits 127..64 when the OS saves only 64 bits.
- `24d`: `$12` = known 128-bit value, then one plain MIPS instruction writes `$12`:
  the 128-bit result and whether bits 127..64 are kept, zeroed, copied from rs, or other.
- `24e`: HI:HI1 and LO:LO1 preset, then `mult`, 3-operand `mult`, `multu`, `mult1`, `div`,
  `div1`, `mthi`, `madd`: all four 64-bit halves and `$12` after. Shows if MIPS III
  `mult`/`div` touch HI1/LO1 and how 32-bit results are sign-extended.

### 25: timers for the HAL

- `25a`: timer interrupt 8 times (Compare = Count + 100000): vector, and Count at handler
  entry minus Compare (includes 15 instructions of stub and handler).
- `25b`: Cause.IP7 after a match; after a Count write; after rewriting the same Compare;
  after writing a new Compare (R4000: Compare write clears IP7).
- `25c`: Count write 0x12345678 and read back; Count is restored after.
- `25d`: T0-T3 MODE/COMP/HOLD and COUNT before and after 300000 CPU cycles (read only).
- `25e`: on the first idle timer (T0, else T1): INTC_MASK toggle-on-write-1 check; one
  compare interrupt (COMP 0x4000, BUSCLK) with INTC_MASK = only that timer; vector, Cause;
  then INTC_STAT and MODE.EQUF; INTC_STAT write 0 and write 1; whether the bit comes back
  while EQUF is still set; MODE write with EQUF = 1. The timer and INTC are restored.

### 26: memory layout (runs last)

- `26a`: one word at +0x80000 of each MB 0-31 through kseg1. MB 0-1 (EE kernel, this ELF)
  read only; MB 2-31: write two patterns, read back, restore (interrupts off).
- `26c`: first 16 bytes of the BIOS ROM at 0xBFC00000.
- `26b`: write two patterns to 0xA0480000 and read 0xA2480000 (physical 32 MB + 4.5 MB)
  through an exception-safe load: `mirror` or `no mirror`. Nothing is written above 32 MB.
  The lines before are printed before this sub-case starts.

### 27: other cheap checks

- `27a`: TagLo and TagHi write/read (NT uses TagLo as scratch in its TLB refill handler and
  reads it in KiGeneralException).
- `27b`: `dmfc0` of Status, EPC, XContext (NT's KiXTbMiss and KiInvalidUserAddress use
  `dmfc0 XContext`): value or exception code.
- `27c` (only with `RESREG=1`): writes Config with BPE (bit 12) toggled to CP0 reg 17, 18,
  19, reads Config and the register, restores Config. NT's KiGeneralException saves k1 in
  reg 17 (LLAddr) on every exception, and KiSystemBegin writes 0 to regs 18/19 (WatchLo/Hi).
  cp0probe found that these registers read as Config on the R5900.

## Risks on the console

- 20b writes ffffffff to Cause (interrupts off). Low risk.
- 21a toggles IE|EIE with all IM bits 0. Low risk.
- 21b/21c/21h/21i write only TLB entries 46 and 47 (and use Wired = 47 for TLBWR). A hazard
  can leave a wrong entry there; leave() restores all 48 entries. No duplicate VPN is made
  on purpose; 21h uses one index for both TLBWI and TLBWR.
- 21g runs 6 instructions in user mode; needs CU0 (skipped if not set).
- 21j replaces the refill vector with NT code for 1000 loads. A refill loop would hang;
  the timer watchdog (IE+EIE+IM7, 100 ms) ends it. Skip with `SKIP=21j`.
- 22 (separate ELF) is made to find a hang: expect to reset the console by hand.
- 23a sets BEV for a few instructions with interrupts off and no memory access. If any
  exception came in that window, it would go to the ROM handler (unknown result).
- 25c changes Count for a moment (restored to within ~100 cycles).
- 25e writes T0 (or T1) registers and INTC_MASK/INTC_STAT for that timer only; skipped if
  both timers are counting.
- 26a writes RAM words in MB 2-31 through kseg1 and restores them at once. An IOP DMA to the
  same word in that window would be lost (very unlikely).
- 26b reads physical 0x02480000 (above 32 MB). It can give a bus error (handled) or, in the
  worst case, hang. It runs last and the other lines are printed first. Skip with `SKIP=26b`.
- 27c (`RESREG=1`, off by default): if a write to reg 17-19 goes to Config, only BPE changes
  for 3 instructions; Config is restored. Unknown side effects of these registers.

## Not done

- KeRaiseIrql/KeLowerIrql are not copied: they use the PCR at 0xFFFFF500, which needs NT's
  PCR TLB entry. Their Status pattern (`mtc0 Status; 3 nops`) is covered by 21a and 21d.
