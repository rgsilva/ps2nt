# r59emu PS2 test

Runs R4000 instructions that the R5900 lacks as real instructions (`.word`), lets them trap,
and checks what the r59emu core (`../../emu`) did. Same pattern as cp0probe: kernel mode,
interrupts off, own vectors at 0x000-0x200, cache flush with sync.l/sync.p, results printed
after the vectors are restored, one printf per line.

## ELFs

| File | Use |
|---|---|
| `r59emu.elf` | real traps (RI / CpU). For the console. |
| `r59emu-selftrap.elf` | each emulated instruction is a `break`; the stub takes ExcCode 9 as RI and the fetch hook returns the real word from a table. For stock PCSX2 |

Build (`../../emu/tests/genvec` is built with host gcc and writes `vec_gen.S` / `vec_gen.h`):

    cd probes/r59emu
    make                # r59emu.elf
    make SELFTRAP=1     # r59emu-selftrap.elf

## Run on the console

Reset the console, start ps2link (L2 held at boot), then:

    docker run --rm --network host -v $PWD:$PWD -w $PWD ps2dev/ps2dev:v2.0.0 ps2client -h CONSOLE_IP -t 60 execee host:r59emu.elf

Without ps2link (uLaunchELF, not tried yet on the console): the last TV page has all results; take a photo.

Expected: about 90 lines, in about a minute (PCSX2) or a few seconds (console, estimated). The first pass uses only the
full path (`r59stub.S` + C), the second pass (`fast-*`) the vector with the fast path (`r59fast.S`), as in the firmware:

    R59EMU BEGIN hwtrap, 225 vectors
    R59EMU llsc pass=11 fail=0
    R59EMU muldiv pass=32 fail=0
    R59EMU fpu pass=83 fail=0
    R59EMU fpu-s pass=3 fail=0
    R59EMU ldst pass=39 fail=0
    R59EMU ds pass=29 fail=0
    R59EMU raise pass=10 fail=0
    R59EMU memfp pass=18 fail=0
    R59EMU retry pass=110 fail=0
    R59EMU ctx pass=49 fail=0
    R59EMU bc1native pass=4 fail=0
    R59EMU upper128 pass=3 fail=0
    R59EMU info jal with a faulting emulated slot: ra=... (link written before the slot trap | old value), traps=1
    R59EMU first pass: 0 traps by the fast path
    R59EMU fast-llsc pass=11 fail=0          (the same groups and numbers again)
    ...
    R59EMU second pass: 1272 traps by the fast path
    R59EMU fuzz-kernel pass=1500 fail=0
    R59EMU fuzz-kernel: 12043 emulated; fast path: 10571 instructions in 6430 traps, 2374 faults given to the full path
    R59EMU fuzz-user pass=1500 fail=0
    R59EMU fuzz-user: 11729 emulated; fast path: 10256 instructions in 6237 traps, 1785 faults given to the full path
    R59EMU time: Count cycles per loop round, minus the empty loop (5); avg of 2000
    R59EMU time ldc1                               trap+eret only     9
    ...
    R59EMU END PASS

A failing group prints up to 10 lines `R59EMU <group> FAIL <vector>: <first difference>`
before its count line. The same summary is on the TV screen. An unexpected exception (any
vector other than 0x180, or a trap at 0x180 that is not RI/CpU while no test runs) or the
watchdog (more than 100000 full-path emulations in one group, or more than 30000 other traps) prints
`R59EMU PANIC ...` (vector, Cause, EPC, BadVAddr, Status, ra, sp, and the emulator frame) and
`R59EMU END (panic)`, then stops.

Groups that depend on unmeasured console behaviour (a failure there is a finding, not
necessarily a bug):

- `fpu-s`: ROUND/CEIL/FLOOR.W.S with CU1 = 1 (only TRUNC.W.S is measured as RI).
- `memfp`: COP1 ops with CU1 = 0 other than ADD.S/ADD.D (MFC1, MTC1, LWC1, SWC1, LDC1,
  CFC1, CTC1, C.LT.S, BC1T/BC1F/BC1FL/BC1TL as a trapped branch).
- `ds` BC1x cases and `bc1native`: CTC1 must write the condition bit (bit 23) of the
  R5900 FCR31.
- `ds` W/L formats (CVT.D.W, CVT.D.L, CVT.S.L, CVT.L.D in `fpu`): expected to trap like the
  D format.
- `info`: does the hardware write the JAL link register before a trap in the delay slot.
- `upper128`: bits 127..64 of the destination of an emulated LL stay as they were.

## Groups

| Group | Content |
|---|---|
| llsc | LL/SC/LLD/SCD: sign extension, link set/clear, SC without link, rt = base |
| muldiv | DMULT/DMULTU/DDIV/DDIVU, 8 operand pairs each (incl. divide by zero, -2^63 / -1) |
| fpu | D arithmetic in all rounding modes, flags, denormals, FS, NaN, Inf, sqrt, abs/neg/mov, all conversions, round/trunc/ceil/floor, TRUNC.W.S, 16 compares (C to the hardware FCR31) |
| ldst | LDC1 and SDC1 of all 16 even registers, negative offset, DMTC1, DMFC1 |
| ds | emulated instruction in the delay slot of every branch type (taken and not), branch-likely taken (`beql` + `ll`), BxxZAL[L], J, JAL, JR, JALR (link checks), BC1T/BC1F/BC1TL/BC1FL, a not-taken branch-likely (slot must not run) |
| raise | unaligned LDC1/SDC1/LL/LLD/SCD (AdEL/AdES + BadVAddr), FPE with V/Z enabled, LDC1 odd register (not mine), faulting slot after JAL and BEQ |
| memfp | memory FP mode (CU1 = 0): IEEE single (1/0 = Inf), ADD.D, moves, loads/stores, CFC1/CTC1, trapped BC1x with its delay slot |
| retry | retry loops in the form that compilers make for interlocked functions (LL, one ALU instruction, SC, `beql` back with the next LL in its delay slot): swap (x100), increment into a second register, increment with one register and an offset (x1000), LLD/SCD add, and the swap with a `teq` between LL and SC (the trap clears the link, SC fails once, the loop runs again) |
| ctx | FP context save and load: 16 x SDC1, then 16 x LDC1 of other values, all 32 registers checked |
| bc1native | emulated C.EQ.D / C.LT.D followed by a native BC1T / BC1F |
| upper128 | 128-bit registers around an emulated LL |
| info | JAL + faulting slot: which value $31 has afterwards |
| fuzz-kernel, fuzz-user | 1500 random pieces of code each (runs of LDC1/SDC1, interlocked sequences with one changed bit, delay slots, DMTC1/DMFC1, TRUNC.W.S and compares on special values), run with the full path and with the fast path from the same start: registers, FP registers, FCR31, two memory pages, link, trap EPCs and raise data must be the same. Base registers point to normal, read-only (D = 0), invalid (V = 0), unmapped, not aligned, kernel and over-32-MB addresses. The user half runs with KSU = user |
| time | cost split: Count cycles per loop round for 9 cases x 6 handlers: trap + eret only; + the register save/restore of the stub; + the C code with simple memory hooks; + hooks that ask the TLB as the firmware does for NT; + statistics (= the firmware before the fast path); the fast path |

Each vector: the C runner loads all GPRs, HI/LO, 32 FP registers, the hardware FCR31, the
emulator FCR31, LLbit and 32 bytes of memory, runs a generated function (`vec_gen.S`) that
loads them into the registers and executes the instruction, then compares everything with
the values that the core produced on the host (`emu/tests/genvec.c`), plus the branch path
taken, the result code, the raise code/BadVAddr, the number of non-emulated traps and the
number of emulations.

## PCSX2 (stock v2.9.12, interpreter)

    ./run.sh                          # r59emu-selftrap.elf: all groups pass (logs/r59emu-selftrap-interp.txt)
    ELF=r59emu.elf ./run.sh interp    # hardware-trap ELF: fails, as expected (no RI in stock PCSX2), but ends

The hardware-trap ELF in stock PCSX2 shows how a "no trap" case looks: `result bad` lines,
the `retry` group skipped ("ll/sc do not trap"), and `R59EMU END FAIL` (logs/r59emu-interp.txt).
Timing numbers from PCSX2 are not meaningful.

## Not done

- Delivery of RAISE results to an OS (see `../../emu/README.md`).
- User-mode traps for the vectors (only the `fuzz-user` group runs in user mode).
