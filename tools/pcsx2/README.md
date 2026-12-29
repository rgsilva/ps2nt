# PCSX2 for ps2nt

Two PCSX2 binaries can run the probes and test ELFs:

- **stock**: an unpatched PCSX2 v2.9.12 (`PCSX2_STOCK=/path/to/pcsx2-qt`, or `pcsx2-qt` in PATH). Only for the probes.
- **patched**: PCSX2 v2.9.12 built from source with `patches/pcsx2/*.patch`.
  Only the EE **interpreter** is changed. It follows the real console results of
  `probes/cp0probe` (TLB invalid/modified, ASID, TLBP, Random, Reserved Instruction,
  Coprocessor Unusable, address errors, COP0 timer, R5900 float range). The EE recompiler is
  not changed and must not be used with this build.

## Build

    tools/pcsx2/build-patched.sh             # clone tag v2.9.12 (if needed), apply patches, build
    APT=1 tools/pcsx2/build-patched.sh       # first time: also install the apt build packages (sudo)
    BUILD_TYPE=Devel tools/pcsx2/build-patched.sh   # Devel build in tools/pcsx2-src/build-devel

- Source: `tools/pcsx2-src/` (git clone of the tag, not committed; gitignored).
- Dependency bundle (Qt 6.11, SDL3, ffmpeg, shaderc, ...): `tools/pcsx2-work/deps/`, built once
  by the PCSX2 script `.github/workflows/scripts/linux/build-dependencies-qt.sh` (about 40 minutes
  on 8 cores). Ubuntu 24.04 Qt is too old for v2.9.12.
- Compiler: clang 18 + lld (Ubuntu packages). PCSX2 build: about 6 minutes on 8 cores.
- Result: `tools/pcsx2-src/build/bin/pcsx2-qt`.
- The script refuses a source tree with other changes. To rebuild after a patch change:
  `git -C tools/pcsx2-src checkout -- . && tools/pcsx2/build-patched.sh`.

Patch series (apply in order, on tag v2.9.12):

| Patch | Content |
|---|---|
| 0001-ee-exceptions | Reserved Instruction for undefined opcodes (LL/SC/LLD/SCD, DMULT/DDIV, all D/L-format COP1, LDC1/SDC1, DMTC1/DMFC1, TRUNC.W.S, ...); Coprocessor Unusable (CE) for COP0 in user mode, COP1 with CU1=0, COP2 with CU2=0; AdEL/AdES for unaligned access and user/supervisor access to kernel addresses (load, store, fetch) with BadVAddr and Context; overflow EPC; Cause.CE kept, Cause.BD kept when EXL=1 |
| 0002-ee-tlb | TLB invalid (V=0) to 0x180 code 2/3, TLB modified (D=0 store) to 0x180 code 1, ASID compare and G = G0 AND G1 for the vtlb mapping, TLBP fix, kuseg mapped only by the TLB (no identity map at reset), kseg0/kseg1 never translated, SWL/SWR/SDL/SDR faults are store faults |
| 0003-ee-cop0-timer | Random in [Wired, 47] (TLBWR uses it, Wired write sets 47), write masks for EntryLo0/1, Context, PageMask, EntryHi, mfc0 mirrors 7/17-19/31, Count at the EE clock (also inside a block), COP0 timer: IP7 latched at Count = Compare, cleared by a Compare write, taken only with IE, EIE, IM7, EXL=0, ERL=0, vector 0x200; Cause.IP2/IP3/IP7 read from the live INTC/DMAC/timer state |
| 0004-ee-fpu | FPU add/sub/mul/div/madd/msub/compare with the R5900 range (exponent 255 is a normal number, max 0x7fffffff), round toward zero, U flag on underflow to zero; FCR31 bits 24 and 0 read as 1 |
| 0005-ee-debug | `PCSX2_EE_EXCLOG` and `PCSX2_EE_TRACE` (see below); in a Devel build, the breakpoint checks before each instruction read the opcode without a TLB fault (before, a fetch TLB miss was raised there with EPC 4 bytes too low) |
| 0006-ee-syscall-hle-unmapped | PCSX2's system call HLE (sysPrintOut, Deci2Call, SifSetDma log) is skipped for pointers that are not in the EE memory map (mmsys.cpl crashed PCSX2 with SIGSEGV) |
| 0007-ee-syscall-hle-off | `PS2NT_SYSCALL_HLE=0` in the environment: only system calls from kernel mode with the PC in kuseg (the launcher) get the BIOS call emulation. `iop/tools/live.py` sets it: needed for WOW, Office and long cmd.exe runs |

PCSX2's `SYSCALL()` picks its BIOS call emulation by the low byte of v1 (the Sony kernel's call number). NT puts the call number
in v0, so v1 is whatever the program had: without 0007 some NT system calls hit `memRead32(0)` (a program dies with an access to
address 0) or a change of the video mode. The console has no such hook.

## Run an ELF headless

    ln -s /path/to/your/bios tools/pcsx2/bios    # BIOS files of your own console (or PS2NT_BIOS=)
    tools/pcsx2/mkconfigs.sh                     # once: data-NAME directories from base.ini (PINEBASE= other PINE slots)
    python3 tools/pcsx2/runelf.py X.elf --mode patched --bin patched --until "TEXT" --timeout 60 --log $PWD/x.log

- `--bin stock|patched|patched-devel|PATH` selects the binary (default patched; env `PS2NT_PCSX2_BIN`).
- `--mode patched` uses `tools/pcsx2/data-patched` (`EnableEE = false`: EE interpreter).
  Use only interpreter modes (`patched`, `patched-trace`, `interp`) with the patched binary.
- The full PCSX2 log goes to `--log`; EE SIO output (0x1000f180) and printf appear in it.
- cp0probe: `cd probes/cp0probe && ./run.sh patched` (logs `logs/patched.log`, `logs/patched.txt`),
  then `python3 compare.py logs/patched.txt logs/console/full-console.txt`.
- Screenshots: `python3 tools/pcsx2/shots.py X.elf OUTDIR --bin patched` (or `bios` instead of
  an ELF to boot the BIOS menu). Raw frames are 640x224 fields.

## EE debug output (headless, Release build)

Set in the environment of the PCSX2 process (`runelf.py` passes its environment on):

- `PCSX2_EE_EXCLOG=1`: one line per EE exception, after the vector is chosen:
  `EE exc <new pc> code <ExcCode> cause <Cause> epc <EPC> badv <BadVAddr> status <Status> ehi <EntryHi>`.
  The BIOS makes many syscall (code 8) and interrupt (code 0) entries; filter with grep.
- `PCSX2_EE_TRACE=<start pc, hex>[,<count>]`: from the first time the EE executes `start`, log
  `count` instructions (default 100000) as `EE <pc> <opcode> <disassembly>`. `start` 0: trace from reset.
  Example: `PCSX2_EE_TRACE=80001000,5000 PCSX2_EE_EXCLOG=1 python3 tools/pcsx2/runelf.py ...`

Other PCSX2 facilities (not changed):

- PCSX2 trace logs (`[EmuCore/TraceLog] Enabled = true`, `EE.r5900`, `EE.cop0`, `EE.bios`, ...)
  and EE breakpoints in the interpreter work only in a Devel build (`PCSX2_DEVBUILD`):
  `BUILD_TYPE=Devel tools/pcsx2/build-patched.sh`, then `--bin patched-devel --mode patched-trace`
  (EE.cop0 and EE.bios on: TLB writes, BIOS calls). With trace logs on, PCSX2 writes its log to
  `<datadir>/PCSX2/logs/emulog.txt`, not to `-logfile`; `runelf.py` follows that file and copies it to `--log`.
  The Devel build opens the ELF over `host:` only with `[EmuCore] HostFs = true` (set in `patched-trace`).
  Checked: cp0probe gives the same 86 lines in the Devel build with trace logs as in the Release build.
  `EE.r5900` is a per-instruction trace in theory, but the interpreter does not call it; use `PCSX2_EE_TRACE`.
- The debugger (registers, memory, breakpoints, symbols) is part of the Qt GUI; it needs a display.
- PINE (`[EmuCore] EnablePINE = true`, `PINESlot = N`): socket for EE memory read/write and save
  states from a script; works headless. It has no register access and no breakpoints.
- PCSX2 v2.9.12 has no GDB stub.

## Known differences from the console

See `probes/cp0probe/RESULTS.md`, section "Patched PCSX2 interpreter".

## Modes for Windows NT runs (mkconfigs.sh, iop/tools/nt.sh)

- `patched-gui`, `patched-gui2`: HostFs, USB port 1 = HID keyboard, port 2 = HID mouse (bound to `Pointer-0`: PCSX2 grabs the host
  pointer in relative mode, each XTEST motion event becomes a HID delta), PINE (frame buffer reads by live.py). Two, for two runs
  at the same time.
- `patched-mass`, `patched-mass-mouse`: USB port 1 = mass storage (`USB1.Type = Msd`, "Iomega Zip 100" descriptors; nt.sh writes the
  image path), port 2 = HID keyboard or mouse. HostFs stays on only to load the ELF; the launcher gets
  `-gameargs "bootdir=mass:/PS2NT/"`.
- `patched-net`, `patched-net-mouse`: the same with the network adapter (DEV9 "Sockets" backend). `patched-net2`: for a second run at the same
  time (`MODE=patched-net2 NETPORT=18179`).
- `patched-pad`: no USB devices, DualShock 2 on the keyboard keys of base.ini.
- PCSX2 v2.9.12 USB facts (source `pcsx2/USB`): two root ports, no hub device; the Msd device
  answers TEST UNIT READY, REQUEST SENSE, INQUIRY, MODE SENSE, START STOP, PREVENT ALLOW,
  READ FORMAT CAPACITIES, READ CAPACITY(10) (it reports the sector count, not the last LBA: one
  sector too many), READ/WRITE(10/12) straight to the image file (fseek + fread/fwrite); every
  other command (e.g. SYNCHRONIZE CACHE) fails with INVALID OPCODE. The image is opened "r+b"
  (writes go to the host file).
- The hidmouse Pointer binding also takes the host wheel (X buttons 4/5 -> INPUT_BUTTON_WHEEL_UP/
  DOWN -> HID byte 3, sign inverted to the HID convention): `live.py @wheel N`.
