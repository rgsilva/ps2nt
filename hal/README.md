# halps2: NT 4.0 MIPS HAL for the PS2

halps2 is our `hal.dll`. It is on the setup disk (`tools/mkoem`) as `HALPS2.DLL`: SETUPLDR loads it when the user
picks "Sony PlayStation 2", and setup copies it to the system partition as `\os\winnt40\hal.dll`. The kernel
is the stock file of the user's CD; the HAL patches it in memory (section "Kernel builds").

## Files

| path | what |
|---|---|
| `init.c` | HalInitializeProcessor (kernel check, vector install, EIE), HalInitSystem (IRQL tables, routines, clock, display, bug check callback) |
| `intr.c` | clock (EE timer 0), HalEnable/DisableSystemInterrupt, HalGetInterruptVector, level dispatch, profile/IPI stubs |
| `time.c` | performance counter, stall, time increment, real-time clock |
| `display.c` | HalDisplayString and the display parameter calls (firmware GS console) |
| `misc.c` | cache page routines, buses, DMA adapters, partitions, Kd port, firmware environment, processors, beep, return to firmware |
| `cache.S` | cache sweeps, HalZeroPage, KeFlushWriteBuffer, CP0 helpers, interrupt routines |
| `fw.c` | firmware services (SPB vendor vector), ARC calls, own small formatter, SIO print |
| `trace.c`, `traceids.h` | call counters; `HALCALLS:`/`HALSTATS:` lines on the EE SIO |
| `selftest.c` | phase 1 test of the emulator fault delivery (`SELFTEST=0` removes it) |
| `hal.def` | the 69 exports, names and ordinals of HALFXS.DLL |
| `tools/check.sh` | `make check` |
| `tools/halcalls.py` | call summary of a log |

## Build and run

    make            # build/halps2.dll
    make check      # text-mode setup of the user's CD to the Welcome screen: PASS = kernel patched, banner, self test

Compiler: `tools/ntpe/ntcc` with `-ffixed-s0..s7,fp`: the HAL C code never uses s0-s8. Reason:
ntlink refuses every store of a callee-saved register after the prologue (also outgoing arguments),
and s8 must stay the trap frame in interrupt routines.

## Firmware services and vectors

The resident firmware (FirmwarePermanent at 0x81f00000) keeps the GS console, the EE SIO output,
r59emu and the exception vectors. NT does not use FirmwarePermanent pages:
ExpInitializeExecutive and MmInitSystem give MmInitializeMemoryLimits an include table with types
3 (Bad), 6 (FirmwarePermanent) and 22 (SpecialMemory) set to 0 [seen 0x1204f8-0x120500,
0x11daf0-0x11daf8]; kseg0 reaches the pages without the TLB.

The HAL finds the services in the SPB vendor vector (`firmware/common/ps2nt.h`: version,
console write, SIO write, NT vector install, shared state, source enable, end of interrupt,
halt). Each entry is an o32 thunk to n32 C; each service disables interrupts itself.

HalInitializeProcessor (the first call of KiInitializeKernel; no exception or interrupt is
possible after NT's own vector copy until then, docs/kernel-analysis.md Q1):
1. finds the kernel image (page-aligned MZ/PE below the address of KeBugCheckEx), selects the
   kernel build and checks all its patch words (section "Kernel builds" below);
2. calls the firmware install with the build's values: KiGeneralException (address, 0x238 bytes)
   is copied from the image to firmware memory, its word `mfc0 t7,Cause` (offset +0xb4) becomes `lw t7,-16(zero)` (Cause image in PCR+0xff0); the three exit-to-user sites
   go to the PCSX2-only APC stub; vectors written, caches flushed with sync.l/sync.p, Compare
   written far ahead;
3. sets Status.EIE (bit 16). All later kernel Status writes keep it (Q3).

| vector | code |
|---|---|
| 0x000 | NT's KiTbMiss 3.x with PTE bits 31:30 cleared before EntryLo0/1, sync.p after the EntryLo writes, after tlbwr and after the TagLo writes |
| 0x080 | performance counter: counters off (`mtps $0,0`), eret |
| 0x100 | debug: firmware panic |
| 0x180 | k0 only: real Cause to PCR+0xff0; RI/CpU to r59emu, Trap to the teq handler, else LL flag cleared and NT's handler copy (k1 unchanged for the nested refill path) |
| 0x200 | firmware interrupt decision (below), then eret or NT's handler copy with a Cause image |

r59emu results under NT (`firmware/fw/ntvec.S` nt_after_emu). The memory hooks never fault:
for mapped addresses they probe the TLB with the current ASID (tlbp/tlbr, CP0 state restored).
- HANDLED: eret.
- NOTMINE: NT's handler (illegal instruction).
- RAISE refill (no TLB entry): the firmware does KiTbMiss for the address (EntryHi = VPN2|ASID,
  k1 = address and TagLo = PTE address while the PTEs load, so a fault on the page table takes
  NT's own nested path), then eret: the instruction traps again and is emulated.
- RAISE TLB invalid / modified (codes 2, 1, 3): the access is done again natively with EXL = 1
  (load for 2, `sw $0` for 1/3; the probe showed that it faults). The CPU raises the exception at
  0x180 with EPC and BD unchanged and sets BadVAddr, EntryHi, Context: NT handles a normal fault.
- RAISE AdEL/AdES: an 8-byte native access at the address (at address + 1 if it is 8-byte aligned:
  user access to kernel space; BadVAddr is then 1 too high).
- other codes (7, 10, 11, 12, 15): NT's handler with that ExcCode in the Cause image (CE = 1 for
  11); BadVAddr is not set. Code 15 cannot happen now: in the hardware FP mode the enables are in
  the emulator's FCR31, which nothing can write (emu/README.md gap).
- RF_BD (memory FP mode only, not used): firmware panic.
The self test (phase 1, `HALTEST:` line) runs LL/SC and MTC1/SDC1 from .data on fresh paged pool
pages: result PASS, 2 refills and 2 invalid faults delivered and resolved by NT. The modified path
and the address-error path did not occur in a run (no clean page found; see "not done").

## Interrupts and IRQL

The R5900 has only IM2 (INTC), IM3 (DMAC), IM7 (Count/Compare). NT gets a virtual R4000 with 8
lines: the firmware gives NT a Cause image with virtual IP(L-1) for the level L it delivers, so
NT's own KiInterruptException, stacks, IRQL handling and exit polling run unchanged.
IrqlMask (PCR+0x4e0) is the HALFXS one: IPn -> IRQL n+1. IrqlTable (PCR+0x500) holds the real
mask bits NT writes into Status at each IRQL.

Sources and levels:

| NT level | source | real line |
|---|---|---|
| 1 APC, 2 DISPATCH | virtual Cause bits PCR+0xff8 (kernel group D: `teq` traps write it) | carrier: IP7 (Compare = Count + 64) |
| 3-6 | device sources: INTC bits (vector 16+s) or DMAC channels (vector 32+c), level given by HalEnableSystemInterrupt (none in stage 1) | IP2 / IP3 |
| 7 (clock) | EE timer 0, INTC bit 9, 10 ms | IP2 |
| 8 (profile) | EE timer 1, INTC bit 10 (not started in stage 1) | IP2 |

IrqlTable and what can interrupt at each IRQL:

| IRQL | IM byte | real lines on | sources NT runs at this IRQL (level above it) | sources held back |
|---|---|---|---|---|
| 0 | 0x8c | IP2 IP3 IP7 | APC, DPC, devices 3-6, clock, profile | none |
| 1 | 0x8c | IP2 IP3 IP7 | DPC, devices, clock, profile | APC |
| 2 | 0x8c | IP2 IP3 IP7 | devices, clock, profile | APC, DPC |
| 3 | 0x8c | IP2 IP3 IP7 | devices 4-6, clock, profile | APC, DPC, devices 3 |
| 4 | 0x8c | IP2 IP3 IP7 | devices 5-6, clock, profile | ... devices 3-4 |
| 5 | 0x8c | IP2 IP3 IP7 | devices 6, clock, profile | ... devices 3-5 |
| 6 | 0x84 | IP2 IP7 | clock, profile | all devices (IP3 off: no DMAC source above 6) |
| 7 | 0x84 | IP2 IP7 | profile | clock and below |
| 8 | 0x00 | none | none | all |

Rules that make the table exact (`firmware/fw/nt.c`):
1. Safety. At 0x200 (EXL = 1) the firmware reads CurrentIrql (PCR+0x509; NT writes it together
   with Status while interrupts are off, seen KeRaiseIrql/KeLowerIrql). It passes only sources with
   level > CurrentIrql: the highest level L goes into the image, its sources are masked "in
   service" (INTC_MASK/D_STAT CIM) until the HAL routine for L ends them (end of interrupt). A
   source with level <= CurrentIrql that fires because its line is on for a higher source is
   masked ("deferred") and never runs early.
2. Liveness. A pending source with level d > IRQL either has its line on in the table (IP2 for
   all INTC levels at IRQL <= 7, IP3 at IRQL <= 5 and DMAC levels are <= 6) or is deferred. While
   anything is deferred or a virtual bit is set, the carrier is armed, and IM7 is on in the table
   at every IRQL <= 7. When NT lowers the IRQL below d, the table write enables IM7, the carrier
   enters, deferred sources with level > IRQL go back into the mask (their line asserts again),
   and APC/DPC bits that are deliverable go into the image. The carrier is written far ahead
   after a delivery; NT acknowledges every APC/DPC delivery with a `teq` (KiApcInterrupt,
   KiDispatchInterrupt, the exit polls), which arms the carrier again if something is left.
   A delivery together with a clock or device interrupt has no such `teq` for the APC: NT runs the
   higher interrupt and returns. The carrier stays armed then and enters again at the return (since
   2026-12-28; before, the APC waited for the next clock tick: a synchronous request looked complete
   without its result. Seen as STOP 0x1E in IofCallDriver, called by xHalIoReadPartitionTable with the
   sector size that IopCreateArcNames had not got yet; one of about 25 restarts in PCSX2).
3. When every pending event is blocked at the current IRQL, the carrier entry leaves IP7 pending
   and clears IM7 in the live Status. Every lowering of the IRQL writes IM7 again from the table.
   The interrupt exit restores a Status of the interrupted IRQL, where these events are also
   blocked, so nothing is lost.
4. Known delay: a DPC requested at IRQL 1 after a carrier entry at IRQL 1 cleared IM7 (APC
   pending) waits for the next IRQL change or the next clock interrupt exit, which polls the DPC
   bit (at most 10 ms). The idle loop runs at IRQL 2 with a Status taken once at boot (IM7 on):
   while a DPC request is set and no DPC is queued, each idle pass takes one carrier entry
   (`im7off` counter).
Counters of the check run: 381 entries at 0x200, 322 passed to NT (321 clock, 1 DPC), 59 carrier
entries that cleared IM7, 61 `teq` writes.

## HAL functions (what each does)

| function | stage 1 behaviour |
|---|---|
| HalInitializeProcessor | kernel check, firmware vector install, Status.EIE |
| HalInitSystem | phase 0: bus error routines, PRCB version check, StallScaleFactor, KeSetTimeIncrement(100000, 100000), cache error routine, display, bug check callback, IRQL tables, InterruptRoutine[3..8], ReservedVectors, clock start; phase 1: self test, call dump |
| HalDisplayString | text to the firmware GS console, `\n` -> CR LF, bright white on blue; after HalAcquireDisplayOwnership: calls the reset routine (videoprt -> ps2vid HwResetHw), then firmware `PS2NT_FB_CONSOLE` (frame buffer upload off), then clears the screen (stage 3) |
| HalQueryDisplayParameters / HalSetDisplayParameters | ARC GetDisplayStatus (80x25, cursor) / cursor position by CSI |
| HalAcquireDisplayOwnership | keeps the reset routine, marks the display not owned |
| HalSweepDcache / HalSweepIcache | all lines, index writeback-invalidate (D) / index invalidate (I), both ways, sync.l/sync.p around each op |
| HalSweepDcacheRange / HalSweepIcacheRange | hit ops per 64-byte line; whole cache for 8/16 KB or more |
| HalFlushDcachePage / HalPurgeDcachePage | hit writeback-invalidate of the page range through kseg0 (no D aliases: 4 KB per way) |
| HalPurgeIcachePage | whole I cache (8 KB per way: aliases possible) |
| HalChangeColorPage | nothing (no D aliases) |
| HalZeroPage | 1024 `sw $0` through kseg0 |
| HalFlushIoBuffers | D writeback-invalidate of the MDL pages; I sweep after a read |
| KeFlushWriteBuffer | `sync.l` |
| HalEnableSystemInterrupt / HalDisableSystemInterrupt | INTC/DMAC device vectors at levels 3-6 through the firmware |
| HalGetInterruptVector | no device interrupts: vector 0, affinity 0 (IoConnectInterrupt fails) |
| clock routine (InterruptRoutine[7]) | ack timer 0 (EQUF, INTC_STAT), end of interrupt, performance counter wrap, KeUpdateSystemTime(trap frame, 100000) |
| level routine (InterruptRoutine[3-6, 8]) | calls the connected routines of the in-service sources of the level (a0 = routine, s8 = trap frame), end of interrupt; not used yet |
| KeQueryPerformanceCounter | 64-bit CP0 Count (294.912 MHz), high word kept by the clock |
| KeStallExecutionProcessor | busy wait on Count, 295 cycles per microsecond |
| HalCalibratePerformanceCounter | one processor: decrements the count, nothing else |
| HalSetTimeIncrement | fixed 10 ms (returns 100000) |
| HalQueryRealTimeClock | ARC GetTime (fixed date 2026-12-24 12:00 plus time since the firmware start) |
| HalSetRealTimeClock | ignored, FALSE |
| HalSetProfileInterval / Start/StopProfileInterrupt | not implemented (interval returned, start prints) |
| HalTranslateBusAddress | Internal bus 0 below 0x20000000: identity, memory space; anything else FALSE (and 0) |
| HalGetBusData(ByOffset) / HalSetBusData(ByOffset) | 0 bytes |
| HalAssignSlotResources | STATUS_NOT_SUPPORTED |
| HalAdjustResourceList | STATUS_SUCCESS, unchanged |
| HalReportResourceUsage | nothing reported; call dump |
| HalGetAdapter, HalAllocateAdapterChannel, HalAllocateCommonBuffer, HalAllocateCrashDumpRegisters, IoMapTransfer | no DMA adapters: NULL / STATUS_INSUFFICIENT_RESOURCES / 0 |
| HalFlushCommonBuffer, IoFlushAdapterBuffers | FALSE; HalFreeCommonBuffer, IoFreeAdapterChannel, IoFreeMapRegisters: nothing; HalReadDmaCounter: 0 |
| HalGetDmaAlignmentRequirement | PCR DcacheFillSize (64) |
| IoAssignDriveLetters, IoRead/SetPartitionInformation, IoWritePartitionTable | the kernel routines through HalDispatchTable +0x18..+0x24 (as HALFXS) |
| KdPortInitialize | FALSE (no debugger port); Get/PollByte: no data; PutByte: EE SIO; Save/Restore: nothing |
| HalGetEnvironmentVariable / HalSetEnvironmentVariable | ARC calls to the firmware environment (not persistent) |
| HalAllProcessorsStarted | TRUE; HalStartNextProcessor FALSE; HalRequestIpi nothing |
| HalProcessorIdle | interrupts on |
| HalMakeBeep, HalCallBios | FALSE |
| HalReturnToFirmware | call dump, firmware halt |

`tools/halcalls.py LOG` prints the call sequence and counts of a run. Prototypes: argument use of the
stock HALFXS where marked in `ntsdk/inc/nthal.h`, and the DDK header (NTDDK.H) for
HalAcquireDisplayOwnership (the reset routine returns BOOLEAN), HalGetInterruptVector,
HalTranslateBusAddress, KeQueryPerformanceCounter, KeStallExecutionProcessor, IoMapTransfer,
HalAllocateCommonBuffer, KeRegisterBugCheckCallback, the MIPS KPCR (to 0x51c) and the IRQL levels.

## PCSX2 artifacts seen

- "Mode b8 is not supported ... Set GS CRTC configuration": PCSX2 reads v1 at every EE `syscall`
  as a BIOS call number; NT system calls from kernel mode with v1 = 2 look like SetGsCrt. The
  console has no such hook. The screenshots can show a changed video mode because of it.
- `COP0_TLBWR` lines are PCSX2 log noise.

## Must be re-checked on the real console

- Cache routines: index and hit op codes (0x14, 0x07, 0x18, 0x0b) with sync.l/sync.p; PCSX2 runs
  without caches, so no coherence error shows here (vector copy, NT handler copy, self test code).
- CP0 hazards: sync.p in our vectors and helpers; NT's own R4000 nop padding (M7).
- TagLo as the "refill in progress" flag (M3), EntryLo writes with bits 31:30 cleared, bit 30 of
  the PDE pair written by SwapContext/KiSwapProcess and by NT's nested refill path (M4).
- Software interrupt scheme: Compare write clears IP7, IP7 latches at Count = Compare, arming at
  Count + 64 (M11); IM7 clearing in the live Status; EIE kept through exception entry and eret (M8).
- Timer rate: EE timer 0 at BUSCLK/256 = 576 kHz (ps2sdk timer.h kBUSCLK 147456000), compare
  5760 = 10 ms; Count at 294.912 MHz (measured) for the stall and the performance counter.
- Vector timing: the window between NT's vector copy and HalInitializeProcessor (Q1).
- Native re-execution of a faulting access with EXL = 1 (measured: EPC unchanged, vector 0x180;
  BD unchanged with EXL = 1 is an R4000 rule, not measured).
- `mtps $0,0` at vector 0x080; vector 0x100 use.
- Short loops in the kernel and the drivers: unresolved (cp0probe3 pending).
- INTC_MASK/D_STAT toggle writes from the firmware at interrupt time.

## Not done

- Profile interrupt (EE timer 1), device interrupts of drivers (they poll the firmware), DMA adapters.
- The modified and address-error delivery paths were not exercised by a run.
- Asm routines (cache sweeps, HalZeroPage, KeFlushWriteBuffer, HalProcessorIdle) are not counted
  in the call trace; first-call lines have no caller address (ntlink would refuse the `ra` store).
- HalSetRealTimeClock is not persistent.

## Stage 5 fix: clock time increment

`HalpClockInterrupt` (cache.S) passed the time increment to KeUpdateSystemTime as
`lui a1,%hi(100000); ori a1,a1,%lo(100000)` = 0x286a0 (165,536): `%hi` is rounded for a signed
`addiu`, not for `ori`. NT time ran 1.66 times too fast and KiTickOffset lost 65,536 per tick
(KeMaximumIncrement 100,000 - increment 165,536): after 32,768 ticks (327.68 s of uptime) the
`sub` in KeUpdateSystemTime+0x10 overflowed: STOP 0x1E (0xC0000095, KeUpdateSystemTime+0x10) in
GUI-mode setup (seen twice; found with the firmware PS2WATCH word watch on KiTickOffset). Now
`lui a1,1; ori a1,a1,0x86a0`. No run before stage 5 lasted 327 s of uptime.

## Hang audit fixes (2026-12-25, after the console run)

The console froze on a GUI-mode setup page in the installation. HAL changes:

- **Clock acknowledge order** (`intr.c` `HalpClockAck`). Measured (cp0probe2 25e): the INTC bit
  of timer 0 is set when the compare flag EQUF rises; writing 1 to INTC_STAT clears it and it
  stays clear while EQUF stays 1; EQUF is cleared by writing 1 to it in T0_MODE. The old order
  (EQUF first, INTC_STAT second) loses the clock for good when a compare comes between the two
  writes: EQUF rises (INTC set), the second write clears INTC, EQUF stays 1, no further edge.
  Assumption: the INTC bit is set only by the rising edge (PCSX2 models it so; the probe saw that
  a set EQUF does not set the bit again). New order: INTC_STAT first, then EQUF; a compare between
  them leaves EQUF set from the current tick, so no edge and one tick is lost, but the EQUF write
  then clears it and the next compare makes an edge. Then a re-check: EQUF set and the INTC bit
  clear -> EQUF cleared again (`clock_heals` in the shared state; the firmware reports it).
  Reproduced in the patched PCSX2 with `PS2STRESS` (iop/README.md "Fault injection"): the old order
  stops the clock at the first injected compare, the new order loses one tick.
- **HalProcessorIdle**: 8 `nop` after the enabling `mtc0` + `sync.p`. The console takes a
  pending interrupt 5 instructions after the enabling mtc0 (cp0probe2 21d, 1000/1000) and
  KiIdleLoop disables again about 9 instructions after the HAL's mtc0 (KiIdleLoop+0x44); the
  nops give the idle loop a window that does not depend on that margin.
- Not changed: the time base (lost ticks are not counted again; each lost tick makes NT time 10 ms
  late).

## Kernel builds

The HAL knows the kernel builds of `tools/ntpatch/kcatalog.py`: today one, the uniprocessor kernel of the Workstation CD
(1996-08-03; `docs/kernel-builds.md`). `build/kbuilds.h` is made by `tools/ntpatch/mkhaltab.py` from the data
file `tools/ntpatch/ntoskrnl-0013fb59.patches`. Per build: TimeDateStamp, SizeOfImage, stock CheckSum, name,
KiGeneralException RVA and size, the offset of its `mfc0 t7,Cause`, the RVAs of the teq 0x3cc sites in
KiAlternateExit, KiSystemServiceExit and KiInterruptExit, and all 52 A-E words (RVA, old, new, group).

HalInitializeProcessor reads TimeDateStamp from the loaded PE header and the image size from the
loaded section table (the loader cuts the SizeOfImage field to the loaded sections: seen 0x122000, the file
value is 0x133d40). Each A-E word must hold its old (stock) word or its new word. An old word is replaced by the new
one in memory (kseg0), then HalSweepDcache + HalSweepIcache (index writeback / invalidate, sync.l / sync.p
around each CACHE op). Group B (KiInitializeSystem WatchLo/WatchHi writes) is left: it ran before the HAL and is
harmless. The firmware then copies KiGeneralException with the patched C words. EE SIO line:

    HAL: kernel 1996-08-03 (Workstation CD build), TimeDateStamp 3202bcb9, base 80022000: 50 words patched in memory, 0 already patched, 2 group B words left stock

A kernel of another build, or a word that is neither old nor new, stops the machine before NT does anything else
(EE SIO and GS console, "ARC: system halted (...)"):

    HAL: unknown kernel build (TimeDateStamp 3202bcda, SizeOfImage 00137800); known builds: tools/ntpatch

## Setup from a stock CD (2026-12-28, ../docs/clean-port.md)

- `HalpStopPcDrivers` (init.c, HalInitSystem phase 1): boot drivers `atdisk.sys` and `pcmcia.sys` in the
  loader's list get an entry point that returns STATUS_NO_SUCH_DEVICE. The stock TXTSETUP.SIF loads
  them; atdisk writes to address 2 without a check. SIO line `HAL: boot driver atdisk.sys: PC hardware
  only, not started`.
- `HalTranslateBusAddress` refuses physical page 0 (exception vectors): the stock `i8042prt.sys` asks
  for addresses 0 and 1 and would write to them.
