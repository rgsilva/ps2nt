# The IOP side: bridge (ntbridge.irx + firmware SIF), USB, log file, test tools

NT runs on the EE without Sony's EE kernel. Disks, the CD-ROM image and the USB keyboard are on
the IOP side. The bridge connects them:

    NT driver (ps2disk / ps2kbd) -> firmware vendor vector (VV_BLK*, VV_KBDREAD)
      -> firmware SIF layer (firmware/fw/sif.c, own code, no Sony EE kernel)
      -> SIF RPC call -> IOP: Sony/ps2sdk sifman + sifcmd (unchanged)
      -> ntbridge.irx RPC server -> ROM ioman (host:) / iomanX + BDM (mass:, raw sectors) / nthid.irx (USB HID)

## Files

| path | what |
|---|---|
| `ntbridge/ntbridge.h` | protocol: requests, replies, operations (shared by IRX, launcher, firmware) |
| `ntbridge/ntbridge.c`, `imports.lst`, `irx_imports.h`, `Makefile` | the IRX (`make DEBUG=1`: plus a thread that prints the IOP sifcmd buffer and DMA 10 registers) |
| `tools/sifdump/` | EE probe: SIF/DMAC registers and the DMA chain the Sony EE kernel builds in `SifSetDma` (reference data) |
| `nthid/` | USB HID driver (keyboards and mice, composite receivers; own README) |
| `usbd-ps2nt/` | ps2sdk usbd with hub fixes |
| `nttty/` | IOP `printf` into the log |
| `ntnet/` | network frames between smap and the bridge |
| `tools/nt.sh` | one run in the patched PCSX2: new installation or a copy of an installed disk, host: files or pendrive image, network |
| `tools/live.py`, `tools/guilib.py` | the run with a window: keys, mouse, text search in the frame buffer, screenshots, from a steps file |
| `tools/steps/` | steps files (`*.steps`) and parts of them (`*.inc`) |
| `tools/check.sh`, `tools/check-install.sh` | the checks of the Makefile |
| `tools/nethost.py` | host side of the network tests |
| `tools/trapmap.py` | names the trapping PCs of a statistics dump (module + symbol) |
| `../tools/mkusb/` | `mkusb.sh` (pendrive image: MBR + FAT32 + /PS2NT files), `usbcheck.sh` (reads one back with mtools) |
| `../firmware/fw/sif.c`, `sif.h` | firmware SIF layer (SIF1 send, SIF0 receive, sifcmd packets, RPC bind/call) |
| `../firmware/fw/bridge.c` | bridge client: calls, block devices on bridge slots, async block requests, keyboard queue |
| `../firmware/fw/iso.c` | ISO 9660 lookup (firmware loads `\MIPS\SETUPLDR` from the CD-ROM unit) |
| `../firmware/launcher/main.c`, `irx.S` | launcher: IOP modules, PS2NT.CFG, bridge slots, hand-off |
| `../tools/mkdisk/` | `disk0.img` (MBR + FAT system partition), `nvram.txt`, `PS2NT.CFG` |

## SIF design (chosen, and why)

The firmware has its own SIF code and speaks the protocol of Sony's IOP `sifman`/`sifcmd`
exactly as the Sony EE kernel and the ps2sdk EE `sifcmd`/`sifrpc` do. EE is the client only.
Chosen: SIF RPC (not a private SIF command), because the IOP RPC server runs in a thread (file
I/O over `host:` or USB blocks; a command handler runs in interrupt context), and because RPC
on the IOP is Sony's own, used by every ps2sdk program: nothing new on the IOP side.

Hand-off: the launcher (Sony EE kernel alive) does `SifInitRpc`, loads the modules and talks to
the bridge with ps2sdk `SifCallRpc`. It passes only one value to the firmware: the IOP sifcmd
receive buffer (`SifGetReg(SIF_SYSREG_SUBADDR)`, 0x00019600 in PCSX2). The firmware then:
1. leaves DMA channel 5 as the Sony kernel left it (armed: CHCR 0x184) or arms it;
2. sends `SIF_CMD_CHANGE_SADDR` (0x80000000) with its own receive buffer: from now on the IOP
   sends every packet into firmware memory (before, it was the launcher's buffer, which NT
   would overwrite);
3. binds the RPC server itself (`SIF_CMD_RPC_BIND`) and calls it (`SIF_CMD_RPC_CALL`).
No client state of the launcher is reused, so a firmware restart (reboot) does the same again.

Wire format (measured with `tools/sifdump` on the Sony EE kernel in PCSX2, and PCSX2's
Sif0.cpp/Sif1.cpp):
- EE -> IOP (DMA 6, chain, CHCR 0x184): the stream is, per transfer, one IOP tag qword
  `{IOP address | flags, word count, 0, 0}` and the data. Flags: bit 30 = interrupt the IOP
  (INT), bit 31 = end (ERT) (Sony kernel and Linux; the first notes had them swapped, harmless
  because the packet always has both). The command packet goes last with both bits, to the IOP
  buffer. The firmware builds the chain as the Sony kernel's SifSetDma does (disassembled from
  kernel memory, 2026-12-25): the IOP tag and the first data qwords (all if fewer than 8, else
  7) are copied into a 128-byte buffer and sent by one REF tag; the rest of the data goes by a
  second REF (or REFE) tag in place. **The IOP tag must not be sent by a REF tag of its own**:
  that works in PCSX2 only; on the console the IOP gets garbage (sifprobe console run 1).
  Sony also stops a running D6 (CHCR 0) under `D_ENABLEW` 0x10000 and restarts with CHCR |= 0x184
  from the current TADR; the firmware only starts D6 when it is idle. On the console D6 CHCR
  reads 0x85 (DIR set by the hardware).
- Command packet: 64 bytes, header `{psize 8 bits | dsize 24 bits, dest, cid, opt}`.
- RPC bind: `{hdr, rec_id, pkt_addr, rpc_id, cd, sid}`; RPC call: `{hdr, rec_id, pkt_addr, rpc_id,
  cd, rpc_number, send_size, recvbuf, recv_size, rmode = 1, sd}`, send data as extra data to the
  server buffer (address from the bind reply). Reply: `SIF_CMD_RPC_END` `{hdr, rec_id, pkt_addr,
  rpc_id, cd, cid, sd, buf, cbuf}`; the IOP writes the return data to `recvbuf` first.
  Seen: the IOP echoes `cd` and `pkt_addr`, not `rpc_id` (0 in the bind reply): the firmware
  uses a new `cd` value per call and matches on it.
- IOP -> EE (DMA 5, dest chain, TIE): the IOP sends the EE tags; the packet has an END tag, so
  the channel stops after it (`D_STAT.CIS5` set, `STR` clear). The firmware polls `CIS5 && !STR`,
  copies the packet, clears CIS5 and starts the channel again (QWC 0, CHCR 0x184).
- Polling only. `D_STAT` mask bits stay off (the takeover clears them). Interrupt later: the HAL
  can give channel 5 (vector 32 + 5) to a driver at a device IRQL; `sif_service()` is the
  handler body (it already copes with "no packet").

Cache and memory rules (real console): packet buffer, tags and IOP tags are 64-byte aligned,
used only through kseg1 after one full D cache writeback-invalidate at init. The call buffer
(64 KB + 64 bytes, firmware .bss) is used through kseg0: hit writeback-invalidate (op 0x18,
`sync.l` before and after each op) over the send and reply range before the DMA starts, and
again before the CPU reads the reply. DMA addresses are physical. All sizes on the wire are
multiples of 16 bytes.

## Bridge protocol (`ntbridge/ntbridge.h`)

RPC server id `0x4e544252`. One call = request header (64 bytes) + data -> reply header (64
bytes) + data; up to 64 KB of data per call. Every reply carries up to 32 queued keyboard
bytes (PC scan code set 1) and the keyboard state.

| op | request | reply |
|---|---|---|
| 0 PING | | protocol version, build text |
| 1 OPEN | slot, flags (read / read-write / create / block / put), path | size; `NTB_EREFUSED` + reason |
| 2 CLOSE | slot | |
| 3 READ | slot, byte offset, length | data |
| 4 WRITE | slot, byte offset, data | bytes written |
| 5 SIZE | slot | size |
| 6 SYNC | slot or 0xff | close + open again (flushes the file system) |
| 7 KBD | LED bits (optional) | keyboard bytes only |
| 8 LOG | text | printed by the IOP (ps2link sends IOP stdout to the host) |
| 9 STATS | | counters, time in ioman read/write |
| 10 PUT | slot, data | the whole file replaced (NVRAM file) |
| 11 PAD | EE area address, flags OPEN / ANALOG | padman opened (port 1) / analog mode asked |
| 12 LOGFILE | path, size cap | boot number; the log file is open |

Later ops (ntbridge.h has the full list): 13 DIAG, 14-16 network (protocol 4), 17 INPUT and 18
TESTDELAY (protocol 6, "Input push" in ../firmware/README.md): INPUT gives the IOP an EE area
(`struct ntb_inp`) that a thread of ntbridge fills by SIF DMA with the keys, the mouse sums and its
counters; TESTDELAY makes block calls from NT slow on purpose (test of a slow USB stick).

Protocol 2: KBD flags: `NTB_KBD_SETLED` (LEDs, HID bit order), `NTB_KBD_TYPEMATIC`
(delay and period from NT). LOG flags: `NTB_LOG_FILEONLY` (log file only, no printf),
`NTB_LOG_FLUSH` (write the log file now). OPEN flags: `NTB_O_NORAW` (never raw sectors),
`NTB_O_SCRATCH` (make the file new with off_lo zero bytes: speed test). CLOSE flag
`NTB_CLOSE_REMOVE`. SIZE reply: result bit 0 = raw sector I/O. SYNC: file slots are closed and
opened again (FatFs writes its buffer and the directory entry), raw slots get the BDM flush; SYNC of
all slots also writes the log file. Offsets are 64-bit (off_hi) on iomanX and raw slots. A second
RPC server with the ps2mouse.irx id 0x500C001 answers the firmware's mouse reads from nthid.

Slots (opened by the launcher from PS2NT.CFG): 0 disk image (read/write, `NTB_O_BLOCK`), 1 CD-ROM
image (read-only), 2 NVRAM file (`NTB_O_PUT`: read-only handle, replaced whole by PUT, created by
the first PUT if missing), 4 scratch file of the diagnostics, 5 second CD-ROM image, 6 setup disk
(ps2nt-oem.img), 7 PS2NT.CFG.

Open rules (ntbridge.c `slot_open_new`, since the console run of 2026-12-25 emptied the disk
image and the NVRAM file):
- No open ever passes O_TRUNC except PUT; O_CREAT only for a missing file with `NTB_O_CREATE`.
- The size is first read through a read-only open. `NTB_O_BLOCK`: size 0 or not a multiple of
  512 is refused (`slot 0: ... size 0: refused: size 0`), before any read/write open.
- Before the first read/write open on a device (`host:`, `mass:`, ...), a test file
  `ps2nt-rwtest.tmp` in the same directory is written (16 bytes), opened O_RDWR, measured, read
  back and removed. If it lost its data, every read/write open on that device is refused
  (`the device empties files opened read/write (old ps2client?)`).
- After the read/write open the size must be the same as before, else the slot is refused.
- PUT: open O_WRONLY | O_CREAT | O_TRUNC, write, close, open again read-only (PUT slots) or
  O_RDWR (read/write slots). PUT on a plain read-only slot is refused (`NTB_ERO`).
The launcher prints each slot's size; a refused or missing DISK stops the normal build
(`DISK ... unusable: NT is not started.`); the diagnostics build goes on and the firmware
shows `unit 0: DISK image refused by the bridge` and halts before NT. Files go through the IOP `ioman` API (`open/lseek/read/write`), the
same calls ps2kbd.irx and bdmfs_fatfs.irx use. Offsets are 32-bit signed on the IOP side: files
up to 2 GB on `host:`.

Keyboard: nthid.irx (ours, `nthid/`) makes PC scan codes set 1 with typematic repeat;
ntbridge takes them with `nthid_kbd_read` (found at run time with QueryLibraryEntryTable, so
ntbridge loads without nthid) into its 256-byte queue.

## Firmware block units with the bridge

SCSI target N = firmware unit N. Unit 0 = bridge slot 0 (512-byte sectors, ARC
`scsi(0)disk(0)rdisk(0)`), unit 1 = bridge slot 1 (2048-byte sectors, read-only, removable, ARC
`scsi(0)cdrom(1)fdisk(0)`), unit 3 = slot 5 (second CD-ROM), unit 4 = slot 6 (setup disk,
`scsi(0)disk(4)fdisk(0)`).

NT requests (`VV_BLKIO`): the firmware copies write data into the call buffer, starts the call
and spins up to `PS2BRSPIN` ms (default 2) for the reply; then it returns PENDING and ps2disk
polls (`VV_BLKPOLL`, miniport timer). Keyboard polls (`VV_KBDREAD`, every 20 ms from ps2kbd)
start a KBD call when nothing else runs and at most every 10 ms; a block request that comes
while a keyboard call runs is queued (one at a time).

ps2disk target 1 is a CD-ROM for cdrom.sys: INQUIRY type 5 removable, READ CAPACITY with 2048,
MODE SENSE(6/10) with a block descriptor (2048) and the read error recovery page 1 (cdrom.sys
asks for it at init, DDK `CDROM.C`), MODE SELECT accepted, READ TOC formats 0 (one data track,
lead-out) and 1 (last session), LBA and MSF.

## Boot flow (chosen)

The same on PCSX2, ps2link and a pendrive, and the same as on an ARC machine:
1. Launcher: modules, bridge, PS2NT.CFG, slots.
2. Firmware: SIF, bridge, units, environment from the NVRAM file, diagnostics, boot selection.
3. First boot: `OSLOADER=scsi(0)cdrom(1)fdisk(0)\mips\setupldr` (nvram.txt). The
   firmware loads SETUPLDR from the ISO 9660 CD; SETUPLDR reads everything from the CD through
   ARC Open/Read; text-mode setup takes `\device\cdrom0` as the source (no
   `SetupSourceDevice` line) and installs to disk 0.
4. Setup writes the boot variables (`HalSetEnvironmentVariable` -> ARC SetEnvironmentVariable):
   every change rewrites the NVRAM file through the bridge (PUT).
5. `HalReturnToFirmware(HalRebootRoutine)` -> ARC Reboot -> firmware restart in place (devices
   quiet, initial .data restored, files synced, all set up again): the environment now selects
   `osloader.exe` on the system partition. Multi-value variables (`a;b`): the first entry is
   booted. Scripted input after the restart comes from `PS2OSKEYS*` (osloader) instead of
   `PS2KEYS*` (setupldr).

## Findings (with evidence)

1. **PCSX2 syscall HLE writes guest memory.** PCSX2 takes any EE `syscall` whose v1 low byte is
   GetOsdConfigParam (0x4b) or GetOsdConfigParam2 (0x6f) as that BIOS call:
   it writes `a1` bytes (or 4 bytes) at `a0` and skips the exception, until the OSD config was
   set once. NT system calls put anything in v1. Seen: STOP 0x3B during the file copy (40%,
   ntvdm.exe) right after two "GetOsdConfigParam2 ..." PCSX2 warnings. Workaround in the
   launcher (set the OSD config once); console unaffected.
2. **Software interrupt latency.** NT requests a user APC (Cause.IP0) in its exit-to-user paths
   and expects it before the first user instruction. The carrier was armed at Count + 64; now
   Count + 8 for teq writes, so IP7 is pending when NT's eret runs (console: to be checked). In
   PCSX2 the interpreter tests interrupts only at branches, so the user code still ran up to its
   first branch before the APC: the first thread of smss read its IAT before the loader APC
   (LdrInitializeThunk) snapped it and jumped to 0x0000b584 (an unsnapped RVA) -> STOP 0x71
   SESSION5_INITIALIZATION_FAILED. PCSX2-only accommodation (PRId 0x2e20; `PS2APCSTUB=0/1`
   overrides): at the three exit-to-user `teq` sites the return PC goes through a 3-instruction
   stub in the free end of the user shared data page (0x7fffef00): `lui k1; ori k1; jr k1`.
3. **64-bit ops in user mode.** NT runs user threads with Status.UX = 1 (PSR 0xa0018cb3 seen)
   and ntdll uses DDIVU (ntdll 0x77f7c33c, seen). r59emu treated user 64-bit ops as RI
   (R4000 with UX = 0): smss died with STATUS_ILLEGAL_INSTRUCTION (STOP c000021a). The firmware
   now sets `R59EMU_OPT_USER64` in NT mode.
4. **NT partition numbering.** Setup created the NT partition as a logical drive in an extended
   partition; ARC `partition(2)` = the first logical drive (NT numbering). The firmware's
   partition lookup now numbers like NT (osloader failed with "could not read from the selected
   boot disk" before).
5. The IOP replies to RPC bind and call with `cd` and `pkt_addr` echoed, `rpc_id` 0 for bind:
   match on `cd`.
6. DIAG/LOG lines from the firmware reach the IOP's stdout (PCSX2 IOP console; ps2link sends
   IOP stdout to ps2client). The IOP log drops backslashes (seen in PCSX2, like the EE SIO log).

## Mouse

Path: USB mouse -> usbd + nthid.irx -> ntbridge (RPC server 0x500C001, as ps2mouse.irx) <- firmware SIF call
(`PS2MOUSE_READ`, difference mode, every 10 ms while NT polls) -> `VV_MOUSEREAD`. Gamepad ->
padman.irx (opened by ntbridge `NTB_PAD`; padman found at run time with `QueryLibraryEntryTable`,
so ntbridge loads without it) -> SIF DMA of the pad record into firmware memory every frame ->
mapping table (PS2NT.CFG `PADMAP`) -> the same `VV_MOUSEREAD` (sum of both sources). NT side:
`drivers/ps2kbd` is one keyboard + mouse port driver.

Gamepad mapping (default, PS2NT.CFG `PADMAP`): cross = left button, circle = right button,
square = middle button, d-pad = move (60 px/s at the start, up to 480 px/s after 1.2 s held),
left stick = move (quadratic in the deflection, dead zone 25 %), R1 held = slow (1/4). L2 has no
function and cannot be mapped (it starts ps2link at boot). The firmware asks padman for the
analog mode when the pad is digital.

## Floating point

Calculator (scientific): 1/3 = 0.3333333333333, sqrt(2) = 1.414213562373, 2^0.5 =
1.414213562373, 69! = 1.711224524281e+98, 170! = 7.257415615308e+306, 171! = "Result is too
large.", 1.5^1000 = 1.233840596906e+176, sin 30 = 0.5: all equal to the IEEE double values (the D
ops trap and SoftFloat computes them with round to nearest). Nothing wrong was seen on screen
(TrueType headings, GDI, cmd number formatting, the clock).

What stays different without full IEEE (known, not seen as an error): single-precision
arithmetic runs on the R5900 FPU (round toward zero, no denormals, no Inf/NaN, overflow gives
the largest value); cfc1/ctc1 reach the R5900 FCR31 (rounding mode and enables set by a program
are not used by the emulator; no FP exception is ever raised). Static count of single-precision
arithmetic words (add/sub/mul/div/sqrt/abs/mov/neg.s) in the installed \WINNT\SYSTEM32: 66 of 376
images; most in opengl32.dll (8717), glu32.dll (1001), mga.dll (946), ole32 (181),
oleaut32 (157), gdi32 (133), perfmon (118), msvcrt (100). So OpenGL, GDI world transforms and
OLE variant conversions are the places where wrong single results could show; not tested.
Decision: kernel patch group F stays off (ntpatch default A-E); the CU1=0 user mode (all FP
trapped, IEEE) is not built: no visible error, and it would trap every single-precision op.

## Statistics and performance

Counts of one installation of the Server CD (2026-12-25, PCSX2 interpreter; emulated time from the
10 ms clock; wall times in PCSX2): text mode 77.5 s emulated (259 s wall), GUI-mode setup 319 s
emulated, boot of the installed system to the Welcome dialog 56.5 s emulated; install to desktop
in about 14.5 minutes wall.

| phase | emulated (kernel / user) | LL/SC | DMULT/DDIV | LDC1/SDC1 | DMxC1 | exceptions to NT (sys / TLB load / TLB store / mod) | ints to NT | teq | RAISE |
|---|---|---|---|---|---|---|---|---|---|
| GUI-mode setup, 319 s | 5,394,299 / 3,189,955 | 6,598,690 | 51,807 | 1,791,351 | 135,978 | 194,180 / 602,996 / 21,610 / 1,630 | 42,483 | 323,686 | 51,224 |
| boot to desktop + shut down, 96.6 s | 2,110,907 / 343,167 | 1,908,901 | 17,218 | 519,611 | 6,388 | 73,222 / 127,113 / 3,078 / 638 | 13,099 | 102,494 | 16,258 |

Traps per second (emulated time): GUI-mode setup about 27,000 emulations/s, plus 610 system calls/s
and 1,900 TLB faults/s given to NT. Idle desktop (60 s STAT lines): about 400
emulations/s, all kernel (LL/SC 245/s, LDC1/SDC1 110/s, DMULT/DDIV 55/s = KiComputeTimerTableIndex),
4 system calls/s, 35 TLB faults/s, 155 interrupt entries/s (100 to NT: the clock), 172 teq/s. No instruction was
"not emulated"; double arithmetic, compares and BC1 did not occur outside Calculator; every RAISE
was delivered (refill 99.9 %, then TLB invalid and modified).

Top trapping PCs of the same installed system (addresses of the Server kernel; boot, logon,
Notepad, cmd, Calculator, System properties, shut down; 252.6 s emulated; `tools/trapmap.py`), all LL/SC pairs (each pair = 2 traps per operation):

| PC | traps | where | rewrite candidate |
|---|---|---|---|
| 800b55f0 / 800b55e0 | 130,958 / 130,928 | ExpInterlockedCompareExchange64+0x18/+0x8 | yes: restartable sequence (kernel-analysis Q9) |
| 800b0878 / 800b0880 | 101,682 each | ExReleaseFastMutex+0x10/+0x18 | yes |
| 800ada20 / 800ada28 | 88,465 each | ExAcquireFastMutex+0x54/+0x5c | yes |
| 8009b068 / 8009b05c | 81,547 each | ObfDereferenceObject+0x28/+0x1c | yes (696 call sites, Q9) |
| 800ab300 / 800ab2e4 | 77,662 each | ExpInterlockedPushEntrySList+0x38/+0x1c | yes |
| 800a7c44 / 800a7c2c | 77,542 each | ExpInterlockedPopEntrySListFault+0x1c/+0x4 | yes (its restart point is the fault label) |
| 77f5215c / 77f52150 | 73,657 each | ntdll RtlEnterCriticalSection+0x14/+0x8 | user mode: needs an ntdll patch (not allowed now) |
| 77f52214 / 77f52208 | 70,526 each | ntdll RtlLeaveCriticalSection+0x28/+0x1c | same |
| 800b916c / 800b9174 | 40,406 each | ObReferenceObjectByHandle+0x120/+0x128 | yes |
| de00b8f0 / de00a0ec | 32,839 / 31,252 | win32k HmgDecrementShareReferenceCount+0x1c / HmgLock+0x74 | driver image: would need a rewrite at load time |

The same session: 2,911,518 emulated (kernel 2,599,981, user 311,537): LL/SC 2,019,508,
LDC1/SDC1 746,642, DMFC1/DMTC1 116,269, DMULT/DDIV 23,243, Calculator's double ops 379 D
arithmetic + 33 other D + 303 conversions + 67 compares, single/moves 4,994; 87,507 system calls,
190,603 TLB faults and 818 TLB modified given to NT; 28,652 interrupts to NT (25,262 clock);
147,663 teq; 19,490 RAISE (refill 19,433, invalid 30, modified 27). The top 20 PCs hold 1,548,951
of the traps.

In text-mode setup (kernel at another base) the same functions lead; KeUpdateRunTime is next
(six LL/SC pairs per tick). Instruction counts cannot be given: the interpreter has no real
timing and the 32-bit Count wraps; the table counts traps.

## PCSX2 artifacts (not on the console)

- SetGsCrt hook: PCSX2 takes every EE `syscall` with v1 low byte 2 as SetGsCrt; an unknown mode
  hits `pxAssertMsg(false, "Unknown video mode detected via SetGsCrt")` in Counters.cpp
  UpdateVSyncRate. Seen twice when Task Manager showed its Performance page (many system calls):
  PCSX2 ended without a message. Fixed for the tests by `patches/pcsx2/0007` (`PS2NT_SYSCALL_HLE=0`, set by `live.py`).
- `freepad: DMA Busy` lines from padman when the firmware does not re-arm SIF0 for a frame
  (between bridge calls): harmless, the record is sent with the next frame.
- The HID keyboard sends Control_R as Left Ctrl and has no Scroll Lock key from Xvfb: the
  statistics hotkey (Ctrl + Scroll Lock) is not usable in PCSX2; the test tools set
  `stats_request` over PINE (`@stats`).

## nthid in the bridge, pendrive mode (Mode B), log file

Mode A: ps2arc started over `host:` (ps2link, PCSX2 HostFs). Mode B: from a pendrive (`mass:/PS2NT/`).

### nthid.irx in the bridge (keyboard, mouse, wheel, LEDs, typematic)

- The launcher loads `nthid.irx` (after usbd, and after usbmass_bd in Mode B) instead of
  ps2sdk `ps2kbd.irx` + `ps2mouse.irx`. ntbridge finds nthid at run time
  (`QueryLibraryEntryTable("nthid", 1.1)`); without it ntbridge still loads (no keyboard, no USB
  mouse, disk and log work). nthid's log lines also go to the log file (`nthid_set_log_hook`,
  export 11).
- Keyboard: `nthid_kbd_read` -> ntbridge queue -> every bridge reply (unchanged firmware path).
- Mouse: ntbridge registers a second RPC server with the ps2mouse.irx id (0x500C001) and reply
  `{dx, dy, wheel, buttons}`, so the firmware mouse read is unchanged.
- Wheel, end to end: nthid (boot report byte 3 or the report descriptor's wheel) -> mouse reply
  word 2 -> firmware `mouse_usb_report` -> new vendor entry `VV_MOUSEREADW` (17, struct
  `ps2nt_mouse` + `wheel`) -> `drivers/ps2kbd/ps2mou.c`: `MOUSE_WHEEL`, `ButtonData = wheel * 120`
  (+ = away from the user; the DDK i8042prt gives +120 for a PS/2 Z byte of -1, i.e. the same
  direction), mouse attributes `WHEELMOUSE_I8042_HARDWARE`. `VV_MOUSEREAD` (15) still writes only
  the first 16 bytes, so an old ps2mou.c with a new firmware is safe; a new ps2mou.c on an old
  firmware falls back to 15 (it checks the vendor vector length: `Ps2FwHas`).
- LEDs, NT to the keyboard: `IOCTL_KEYBOARD_SET_INDICATORS` in ps2kbd.sys -> new vendor entry
  `VV_KBDCTL` (18, op `PS2NT_KBDCTL_LEDS`, NT bits Scroll 1 / Num 2 / Caps 4) -> firmware (HID
  order Num 1 / Caps 2 / Scroll 4) -> next keyboard poll: `NTB_KBD` + `NTB_KBD_SETLED` ->
  `nthid_kbd_setleds` (SET_REPORT to every keyboard). The first 8 calls log
  `ntbridge: keyboard LEDs N (num . caps . scroll .)`.
- Typematic: a PC keyboard repeats by itself; i8042prt only sends the rate and delay
  (`IOCTL_KEYBOARD_SET_TYPEMATIC`); kbdclass and win32k do not repeat keys. So nthid's repeats,
  sent as repeated make codes, are the right model. ps2kbd.sys now checks the range like the stock
  i8042prt (rate 2-30, delay 250-1000 ms, else STATUS_INVALID_PARAMETER) and passes the values on
  (`VV_KBDCTL` op `PS2NT_KBDCTL_TYPEMATIC` -> `NTB_KBD_TYPEMATIC` -> `nthid_kbd_config`, period =
  1000 / rate ms). Log: `ntbridge: typematic from NT: delay D ms, period P ms`.
- Firmware text `(ps2kbd.irx)` / `(ps2mouse.irx)` is now `(nthid.irx)`.

### Pendrive mode (Mode B): start, IOP reset, modules

The launcher takes its directory from argv[0] (`mass:/PS2NT/ps2arc.elf` from uLaunchELF -> 
`mass:/PS2NT/`). An argument `bootdir=DIR` replaces it: PCSX2 loads the ELF over HostFs and
passes `-gameargs "bootdir=mass:/PS2NT/"` (PCSX2 `eeloadHook2`), so the launcher acts exactly as if
uLaunchELF had started it from the pendrive. A directory other than `host:` gives:

1. IOP reset as the ps2sdk samples do it: `SifIopReset("", 0)` until it returns 1,
   `SifIopSync()` until 1, `SifInitRpc(0)`, `SifLoadFileInit()`, `sbv_patch_enable_lmb()`,
   `sbv_patch_disable_prefix_check()` (SifExecModuleBuffer from EE memory). Lines `IOP reset`,
   `IOP reset done`.
2. Modules from the launcher's own copies (ps2sdk of 2026-05 in `tools/ps2dev`, ours from `iop/`): iomanX, usbd, bdm, bdmfs_fatfs, usbmass_bd, nthid, sio2man, padman, ntbridge. fileXio
   is not needed (the launcher reads PS2NT.CFG through the bridge).
3. The wait for `PS2NT.CFG` (USB enumeration and the BDM mount): section "Pendrive wait" below.
4. The firmware's SIF layer binds after the takeover as in Mode A; the IOP command buffer address
   is read from the SIF register after the reset (PCSX2: 00019600 again).

USB sharing: usbd gives each device to one driver. nthid refuses a device with a mass storage
interface; usbmass_bd takes the pendrive. In PCSX2 (port 1 Zip 100 mass storage, port 2 HID
keyboard) both attach, and during the diagnostics write test 20 typed keys arrived (40 bytes)
while 64 KB raw writes ran; the data read back was correct (no lost or wrong block request).

### File I/O on mass: (ntbridge)

- Device access: ROM ioman for `host:` (as before); everything else through iomanX, found at run
  time (`QueryLibraryEntryTable("iomanx", 1.1)`: open 4, close 5, read 6, write 7, lseek 8,
  remove 10, rename 25, lseek64 30, ioctl2 34). One semaphore serialises all device access of the
  bridge (slots and the log file).
- Open flags (bdmfs_fatfs `fs_open`, ps2sdk eea1c68): `O_RDONLY` 1 -> FA_READ, `O_WRONLY` 2 ->
  FA_WRITE, `O_CREAT` -> FA_OPEN_ALWAYS, `O_TRUNC` -> FA_CREATE_ALWAYS, `O_APPEND` -> FA_OPEN_APPEND.
  So `O_RDWR` (3) opens read/write without truncation; the read/write test file still runs once
  per device (`ps2nt-rwtest.tmp`: size 16, read 16 in PCSX2).
- Raw sectors (default for files of 1 MB or more on a BDM device, i.e. the disk image and the ISO):
  at open, `ioctl2(USBMASS_IOCTL_GET_FRAGLIST)` gives the file's fragments as device sectors,
  `GET_DEVICE_NUMBER` / `GET_DRIVERNAME` and `bdm_get_bd` (bdm export 8) give the whole-disk block
  device (parNr 0, 512-byte sectors). Then reads and writes go to `bd->read/write` (usbmass_bd SCSI
  READ(10)/WRITE(10)) without FatFs. Check at open: the first and the last sector through FatFs and
  raw must be equal. Up to 32 fragments (a copy to a fresh stick gives 1). Else file I/O.
  Why: FatFs walks the cluster chain from the start of the file for every backward seek (f_lseek,
  no fast-seek table in bdmfs_fatfs); with 4 KB clusters a 512 MB image has 131,072 clusters = 1,024
  FAT sectors, so one backward seek can cost up to 1,024 USB reads. Raw I/O also never changes FAT
  metadata (no allocation, no size change: the directory entry is not written).
- File I/O (other files, fragmented images, `PS2NT.CFG` `NTB_O_NORAW`): lseek64 when iomanX is
  there (files over 2 GB; FAT32 stops at 4 GB - 1, exFAT would go further), else 32-bit lseek.
- 64-bit offsets in the protocol (off_hi) for iomanX and raw slots; ROM ioman slots keep the 2 GB
  limit.

Flush policy and power loss:
- Raw writes are written to the stick when the call returns (usbmass_bd waits for the SCSI status;
  its `flush` is empty: no SYNCHRONIZE CACHE is sent to the stick). The FAT and the directory entry
  never change.
- NT's SYNCHRONIZE CACHE (ps2disk `PS2NT_BLK_FLUSH`, before: done at once; scsidisk.sys sends it only
  to a disk that reports a write cache, ours does not: 0 flushes in all logs) now goes to the bridge
  as `NTB_SYNC` of that slot (asynchronous like a block request): raw = BDM flush (no-op on
  usbmass_bd), file slots = close + open (FatFs f_sync: its sector buffer and the directory entry).
  ARC Reboot/Restart and the diagnostics halt sync all slots and write the log file.
- Power loss: what NT wrote and got completed is on the stick (the stick's own write cache aside:
  unknown, not flushed); NT's own cache (lazy writer, a few seconds) is lost as on a PC; the NT
  FAT16 inside the image is as consistent as NT left it (chkdsk at the next boot if dirty). The
  pendrive's FAT32 is not at risk from NT writes. The log file loses at most its last 2 s (see
  below) and keeps its directory entry from the last batch.

Throughput (PCSX2 patched, EE interpreter, emulated time: says nothing about the console;
`ps2arc-diag.elf` in pendrive mode, 4 MB scratch file `ps2nt-speed.tmp`, 64 KB calls, data
checked): raw sectors write 3,245 KB/s, read 3,462 KB/s; file I/O (FatFs, sequential, no backward
seeks) write 1,312 KB/s, read 1,320 KB/s; CD-ROM unit read 3,546 KB/s, disk unit 3,543 KB/s;
making the 4 MB file through FatFs 3.3 s. Layers: NT ps2disk -> firmware VV_BLKIO -> SIF RPC (DMA 6
/ DMA 5) -> ntbridge (semaphore) -> raw: bdm block device -> usbmass_bd (SCSI over Bulk-Only:
CBW, data, CSW) -> usbd -> OHCI -> USB 1.1 bus -> stick; file I/O adds iomanX -> bdmfs_fatfs
(FatFs: cluster chain, sector buffer).
Console estimate (not measured; ps2sdk BDM USB figures as seen in homebrew loaders, USB 1.1
full speed 12 Mbit/s = 1.2 MB/s bus limit): raw reads 0.7-1.0 MB/s, raw writes 0.3-0.7 MB/s
(stick-dependent), plus about 0.2-0.4 ms per 64 KB call for SIF and the bridge. Per phase: the
diagnostics write test 4 MB about 6-14 s; text-mode setup (49 MB read, 88 MB written) about 1 min
of reads and 2-5 min of writes; GUI-mode setup about 20 MB read plus registry and file writes;
boot of the installed system to the logon screen: reads dominated, 1-3 min.

### Log file (ntbridge)

- Name: `PS2NT.CFG` `LOG=` (default `ps2nt-log.txt` in the launcher directory; `LOG=0` = off),
  cap `LOGMAX=` KB (default 4096). Mode A: `host:ps2nt-log.txt` (next to the ELF);
  Mode B: `mass:/PS2NT/ps2nt-log.txt`.
- Per start of the launcher: the old file becomes `ps2nt-log.old` (rename on iomanX, copy + new
  file on host:), a new file starts with `PS2NT log, boot N, <ntbridge build>, <path>` (N = the
  old file's N + 1). At the cap the file is rotated the same way (`..., continued`).
- Content: every ntbridge line (`ntbridge: ...`), nthid's log lines, every `NTB_LOG` text from the
  firmware (`DIAG|`, `WD|`, `STAT|`, `ARC: bridge ...`, abandoned-call lines, the late-interrupt
  test line), the firmware console text as `CON|` lines (GS console: loader text, NT's
  HalDisplayString, the STOP screen; queued in the firmware, sent with the next bridge call or by
  the watchdog tick), and the launcher's lines (kept in an 8 KB backlog until the file is open,
  then sent with `NTB_LOG_FILEONLY`: the host has them already from EE stdout).
- Path: text -> 16 KB ring in IOP RAM (interrupts off only for the copy) -> writer thread
  (priority 0x60, wakes every 200 ms) writes when 4 KB are waiting or 2 s passed, or at once on
  `NTB_LOG_FLUSH` / SYNC of all slots / the EE-watch lines. Never in interrupt context. mass:
  open (O_APPEND), write, close per batch (FatFs writes the directory entry at close: the file is
  readable after power loss up to the last batch); host: stays open (ps2client writes at once).
  A block request waits at most one batch (one 4 KB write plus open/close) for the semaphore.
- When NT is frozen: the firmware's timer 1 watchdog tick (`br_tick`) sends the queued text
  (`WD|` report, `CON|` STOP text) with a LOG call; the IOP is not frozen, its writer thread
  writes it within 2 s; the IOP's own EE-watch lines (`EE: no call ...`) ask for a write at once.
- Counters: `ARC: bridge IOP: ... log file N KB in W writes (T ms), L bytes lost` (stats at halt
  and restart).

### Pendrive wait, USB report on the TV, bridge give-up

Console facts. Run 1 (stick behind a USB hub): IOP reset and the nine modules work, then
`mass:PS2NT/PS2NT.CFG: cannot open (-12)` for 10 s and a wrong fallback to `host:`. Run 2 (stick
directly in a console port): Mode B works (one
-12 before the mount, then PS2NT.CFG, log file, raw sectors for the disk image and the ISO, ~891
KB/s reads), but making the 4 MB scratch file took more than 20 s, the firmware gave up the call,
and after that the firmware got no key bytes (nthid decoded 200+ keyboard reports).

**What -12 is** (ps2sdk sources of the embedded IRX, commit b12f8af of 2026-05-16, FatFs
fjtrujy/FatFs branch iop-r0.16 = R0.16 + IOP changes):
- `bdmfs_fatfs/src/fs_driver.c` `fs_open`: `ret = f_open(...); if (ret != FR_OK) ret = -ret;` so
  a `mass:` open returns -FRESULT. -12 = `FR_NOT_ENABLED` ("The volume has no work area", `ff.h`).
  No iomanX path returns -ENOMEM (iomanX open gives only -EMFILE, -ENODEV or the driver result).
- `ff.c` `f_mount`: the work area is registered (`FatFs[vol] = fs`) before the mount is tried, and
  stays registered when the mount fails; `find_volume` returns `FR_NOT_ENABLED` only when
  `FatFs[vol]` is NULL. After a failed mount `connect_bd` clears `mounted_bd`, so later opens get
  -3 (`FR_NOT_READY` from `disk_status` in the IOP `diskio.c`), not -12: seen in PCSX2 on an image
  without a partition table and without a file system (`vol: mass0: -3`).
- `fs_driver.c` `connect_bd` is the only `f_mount(..., 1)` caller; `mass:` unit 0 = volume 0 =
  the first block device that mounted (`fs_driver_resolve_volume`).
- `bdm.c` `bdm_try_mount` offers every new block device to MBR, GPT and then fatfs; partition
  devices go to fatfs too. So **-12 for 10 s = no block device ever reached bdm**: usbmass_bd did
  not finish `scsi_connect` (or a device came and went: `disconnect_bd` -> `f_unmount`).

**Candidate causes for run 1 (hub), ranked** (all from the sources; none confirmed):
1. usbd did not enumerate the stick behind the hub (`usbd/src/hub.c`, `device.c`): every error in
   the hub state machine only returns (`hubGetPortStatusCallback`, `hubDeviceResetCallback`,
   `hubStatusChangeCallback`: `if (resultCode != USB_RC_OK) return;`) and the messages are
   `dbg_printf` (not in the release IRX). After such an error the hub is not polled again, and if
   it happens during a port reset `memPool->m_delayResets` stays 1 (`hub_resets.c`): no other
   device on any port is reset again. A device whose descriptors are larger than 512 bytes
   (`conf=` default 0x200) is dropped silently (`fetchConfigDescriptors`). Evidence that confirms:
   the new report shows the hub (`cls 09 ... hub, N ports`) and its port with `conn,not enabled`,
   and no `dev ... storage` line.
2. usbmass_bd attached but gave up: `usb_mass_update` releases the device for good when
   SET_CONFIGURATION or SET_INTERFACE fails (no retry, `ERROR: sending set_configuration N`);
   `scsi_warmup` loops on TEST UNIT READY without a limit (`ERROR: scsi_cmd_test_unit_ready N`,
   `Sense Data key ...`), and once a reset recovery failed (`USBMASS_DEV_STAT_ERR`) every command
   is refused. Confirms: `dev ... storage` present, no `bd` lines, `usbmass_bd: ERROR ...` lines.
3. Bulk transfers through the hub fail at full speed (USB 2.0/3.x hub on the OHCI root; the TT is
   not used at full speed): would show as 2. with `ERROR` lines after `Vendor:`/`Product:`.
4. Timing only (enumeration through a hub is slower: 501 ms debounce per port, one reset at a time):
   the old wait was 10 s. Confirms: the volume comes late in the new 30/60 s wait.
5. Not the cause: format (the same stick works directly), exFAT (`FF_FS_EXFAT 1`), the partition
   scheme (a device without a usable FAT/exFAT gives -3, not -12), `mass:` vs `mass0:` (same
   volume 0).
The cause was number 1: section "USB hubs" below.

**The bridge give-up bug** (run 2): `firmware/fw/bridge.c` `call()` returned after
`sif_rpc_wait` timed out but left `sif.busy` set: every later `rpc_start` failed, so no keyboard
poll, no log text. Reproduced in PCSX2 with the new ntbridge test argument `slowopen=MS`
(launcher argument `ntbargs=slowopen=25000`; every `NTB_O_SCRATCH` open waits 25 s):
- old firmware: `ARC: sif: call timed out after 20000 ms`, `cannot make the scratch file`,
  `DIAG: 0 key bytes; diagnostics done` (nthid decoded x y z Return meanwhile) = the console run.
- new firmware: `ARC: bridge: op 1: no reply in 20 s, given up; its reply is awaited`, `ntbridge:
  op 1 slot 4 took 25011 ms`, `ARC: bridge: late reply of op 1 came 5011 ms after the give-up,
  dropped; bridge free again`, `DIAG: 16 key bytes; diagnostics done`.
The fix: see `../firmware/README.md` "Bridge". Also: the scratch file is now made by 64 KB writes
(`made 4096 KB in M ms = Z KB/s (file I/O, 64 KB calls)`, progress on the TV), so no single call
is long; ntbridge prints `ntbridge: op N slot S busy for N s (slow device)` and `op N slot S
took M ms` (>= 2 s) instead of the wrong `EE: no call for 5 s` while it serves a long call.

Long IOP operations that remain (all below the 20 s give-up on a working stick; a give-up is now
harmless): file-I/O slots (more than 32 fragments, or no raw sectors) seek by following the FAT
chain from the start (FatFs without fast seek): for the 512 MB image with 4 KB clusters up to
1024 FAT sectors per seek, estimated 1-3 s per NT request on USB 1.1; raw slots (the normal case)
read or write at most 64 KB per call (~70-130 ms at the measured 891 KB/s); NTB_SYNC on raw slots
is the usbmass_bd flush (empty function); log batches (4 KB, open/append/close) and the NVRAM PUT
are small FatFs writes (estimated 0.1-1 s, they hold the device lock, so a block request waits);
log rotation is a rename (the 4 MB copy runs only if rename fails). The launcher's own calls (ps2sdk
`SifCallRpc`) have no timeout.

**New: the wait on the TV.** The launcher loads `nttty.irx` first (new module, `iop/nttty/`): it
replaces `printf` in the stdio export table, so usbd, bdm, bdmfs_fatfs, usbmass_bd and nthid print
into a ring that ntbridge reads (lines `IOP| ...` in the log file; ntbridge's own text bypasses
it). New bridge call `NTB_DIAG` returns a table and the new `usbmass_bd`/`BDM`/`USB`/`hub` lines.
The launcher searches PS2NT.CFG in its folder and on `mass0:`..`mass3:` (also `/PS2NT/`), up to
30 s (`wait=N` argument), 60 s when a USB storage device is there but no volume yet; every second
it redraws the screen:

```
ps2arc launcher: Mode B, waiting for PS2NT.CFG: 7 of 30 s
mass:PS2NT/: -12 FatFs: no volume mounted; also 8 other places
vol: mass0: -12 not enabled: no volume
root: port 1 dev FS port 2 dev FS
dev 1 at 2: 046d:c52b USB 2.00 cls 00 if 03/01/01 HID
dev 2 at 1: 05e3:0610 USB 2.00 cls 09 if 09/00/01 hub, 4 ports
  1:dev FS 2:- 3:conn,not enabled 4:-
dev 3 at 1.1: 0951:1666 USB 2.10 cls 00 if 08/06/50 storage
bd: none (usbmass_bd has not given bdm a device)
IOP messages (newest last):
usbmass_bd: connect: devId=3
usbmass_bd: ERROR: scsi_cmd_test_unit_ready -5
```
(example layout; on the console the content is unknown). `dev N at P`: usbd device id, port path
(root port, then hub port); `cls`: device class, `if`: class/subclass/protocol of interface 0;
hub ports from GET_STATUS (`dev LS/FS/HS` = enabled device and its speed, `conn,not enabled` = a
device the hub sees but usbd did not enumerate, `-` = empty); root ports from the OHCI registers
(`dev FS` = enabled; usbd gives no per-device speed). `bd` lines (bdm block devices: name,
partition id, start, size, sector size; when no volume is mounted also what sector 0 holds:
FAT32/FAT12/16/exFAT boot sector, NTFS, protective MBR, no signature). `vol:` = `massN:` open
result with the FatFs name. Not found: the screen stays with `ps2arc: PS2NT.CFG NOT FOUND after
30 s (Mode B, pendrive)` and what to check; **no host: fallback in Mode B** (the launcher stops).

**Other robustness changes (each from a source finding):**
- PS2NT.CFG on `mass0:`..`mass3:`: bdmfs_fatfs numbers volumes in mount order
  (`fs_driver_resolve_volume`), so with a second stick (the planned FAT16 stick on the hub)
  `mass:` can be the other stick. The folder found becomes the launcher folder for all files.
- Raw sector I/O refused when two block devices have the same name: usbmass_bd sets `devNr` from
  the root port only (`usb_mass_update`: `path[0] == 2` -> 0, `== 1` -> 1, else 2), so two
  sticks behind one hub are both `usbN`; ntbridge then uses file I/O (`N block devices named ...`).
- Wait 30 s (was 10 s), 60 s when a storage device is enumerated but not mounted (cause 4).
- Error names on the TV: `cannot open (-12 FatFs: no volume mounted)`.
Not done (no source reason, or not safe without the console): a USB bus reset (`usbdReboot` only
sets PORT_RESET on the root ports behind usbd's back), `usbd` load arguments (defaults: 32
devices, 8 hubs, 8 ports per hub, 512-byte descriptors: enough for a hub, the receiver and two
sticks), a FAT reader in ntbridge (the report tells what sector 0 holds; FatFs already reads
FAT12/16/32 and exFAT, MBR, GPT and no partition table: see the table).

Formats in PCSX2 (`tools/mkusb/mkusb.sh -l dos|gpt|none -f
fat32|fat16|exfat -c KB -F holes -G gap_MB`; exFAT by the new `tools/mkusb/mkexfat.py`, no
mkfs.exfat here; PCSX2 has no hub and no hot plug in batch mode):

| format (mkusb options) | result in PCSX2 (diag build) | key lines |
|---|---|---|
| MBR + FAT32, 4 KB clusters (default) | works | `vol: mass0: ok`; `bd usb0p1 id 0c start 2048`; slot 0 and 1: `1 fragment(s) on usb0 ... raw sector I/O`; `made 4096 KB in 3436 ms = 1192 KB/s`; raw `write 3385 KB/s, read 3462 KB/s ... data ok`; `DIAG: 8 key bytes` |
| no partition table + FAT32 (`-l none`) | works | `BDM: MBR disk valid_partitions=0`, `BDM: usb0p0 mounted to fatfs`; `bd usb0p0 ... start 0`; raw sector I/O; data ok |
| GPT + FAT32 (`-l gpt`, sgdisk type 0700) | works | `BDM: Found partition 'PS2NT' type=ebd0a0a2`, `usb0p1 mounted to fatfs`; raw sector I/O; data ok |
| MBR + exFAT (`-f exfat`, 32 KB clusters) | works | `bd usb0p1 id 07`; raw sector I/O for both images; `made ... 2981 KB/s`; raw and file I/O data ok |
| GPT + exFAT | works | as above, `mounted to GPT` / `fatfs` |
| no partition table + exFAT | works | `bd usb0p0 ... start 0`; raw sector I/O; data ok |
| MBR + FAT16, 16 KB clusters (`-f fat16 -c 16`) | works | `bd usb0p1 id 0e`; raw sector I/O; data ok |
| MBR + FAT32, 512-byte clusters (`-c 0`) | works | raw sector I/O; `made 4096 KB in 11983 ms = 341 KB/s` (FatFs allocation with tiny clusters), file I/O write 406 KB/s |
| MBR + FAT32, 32 KB clusters, 727 MB (`-c 32`) | NOT FOUND screen | `bd usb0p1 ...: FAT32 boot sector`, `vol: mass0: -3`: fewer than 65525 clusters is not FAT32 (FatFs decides by cluster count); mkfs.fat warns, Windows never makes it (it uses 32 KB clusters only on sticks over 32 GB) |
| MBR + FAT32, 32 KB clusters, 2600 MB (`-c 32 -s 2600`) | works | raw sector I/O; data ok |
| MBR + FAT32, disk image in 9 fragments (`-F 8`) | works | `slot 0: 9 fragment(s) on usb0 ... raw sector I/O` |
| MBR + FAT32, disk image in 41 fragments (`-F 40`) | works, slow | `has 41 fragments (raw I/O takes 32): file I/O (slow seeks)`; disk read 1259 KB/s instead of 3555 |
| MBR + FAT32, 6 GB stick, files after 4.5 GB (`-s 6144 -G 4608`) | works | `bd usb0p1 ... 6143 MB`; `slot 0: 1 fragment(s) on usb0, first sector 9642960: raw sector I/O`; data ok |
| GPT + exFAT, 6 GB, files after 4.5 GB | works | `first sector 9620416: raw sector I/O`; data ok |
| MBR + FAT32 without PS2NT.CFG | stops | `ps2arc: PS2NT.CFG NOT FOUND after 30 s (Mode B, pendrive)`, `mass:/PS2NT/: -4 no such file`, the table, the check list; no `host:` fallback |
| image without any table or file system (first GPT try, sgdisk -q wrote nothing) | NOT FOUND after 60 s | `bd usb0p0 ...: no 55aa signature: not formatted?`, `vol: mass0: -3`; the wait was doubled because a storage device was there |

Speeds are PCSX2 emulated time, not the console. All "works" rows: PS2NT.CFG found at the first
try after 0.5 s (the `-12` lines before it are the USB enumeration), `DIAG: 8 key bytes`. The
check script marks some rows FAIL only because they look for `usb0p1` or `1 fragment(s)` or read
the image with mtools (no exFAT). Hot plug (stick attached after the wait began) cannot be tested:
PCSX2 attaches its USB devices at start in batch mode. usbd handles a connect at any time (root
hub status change), so a stick plugged in during the wait should be found (not tested).

### USB hubs

Console run 3 (new diag build, stick on port 4 of a Terminus 1a40:0101 4-port hub, receiver on
root port 2): `dev 1 at 1: 1a40:0101 USB 2.00 cls 09 ... hub, 4 ports`, `1:- 2:- 3:- 4:conn,not
enabled`, `bd: none`, `vol: mass0: -12`. usbd enumerated the hub but never enabled port 4.

Cause, from the source (`usbd/src/hub.c` at b12f8af): `fetchPortElemByNumber(hub, port)` skips
`port` children, but port 1 is the first child, so it returns the device of port N+1, and NULL for
the last port. For a change on the last port the callback returns before CLEAR_FEATURE, the hub
reports the same change again: endless GET_STATUS, port never reset (exactly the picture above).
For a change on port N < last, usbd resets port N+1 and the global reset lock stays set. So the
stock usbd enumerates no device behind any hub. uLaunchELF uses an older usbd (not checked).
`iop/usbd-ps2nt/` builds the ps2sdk usbd with this and six more fixes (its README.md), and the
launcher embeds it (`IOP module usbd (ps2nt)`; `make -C firmware USBD=stock` for the SDK's).
Host test `make -C iop/usbd-ps2nt test` (simulated 4-port hub, 6 scenarios): stock 0 of 6 enumerate
(scenario "change pending on port 4 of 4": 7996 GET_STATUS in 8 s, port stays `conn,not enabled`,
as on the console), patched 6 of 6 (first device about 670 ms after the hub's ports get power).

Workaround layer in ntbridge (hub watcher thread, every second, module argument `hubfix=0` turns
it off): a hub port that stays `connected, not enabled` with no usbd device behind it for 5 s
gets (1) a log line with port status and change bits, then SET_FEATURE(PORT_RESET), (2) 5 s later a
port power cycle (CLEAR/SET_FEATURE(PORT_POWER), wait bPwrOn2PwrGood; skipped if the hub has no
power switching; with ganged switching all ports cycle), (3) a final line. Lines `hubfix: hub 1
port 4: ...` go to the log file and the wait screen. Why each step is safe: both make the hub set a
port change bit, which usbd's own hub driver reads; usbd then sees "connected" with its child
"not connected" and resets the port itself; nothing of usbd's state is written from here; GET_STATUS
changes nothing on the hub. What the source implies: with the stock usbd neither step can help
(usbd maps the change to the wrong port), with the patched usbd they are not needed (a device is
enabled after about 1 s); they are a net for a hub that loses a change report. CLEAR_FEATURE
(C_PORT_CONNECTION) is not sent: it would remove the one change usbd can still act on.

Wait screen: hub ports show change bits (`conn,not enabled+change`); HID devices show nthid's view
(`HID: nthid d1 kbd mouse ok`, or `HID, not taken by nthid`); `usbd:` and `hubfix:` lines are in the
IOP lines. nthid has no root-port assumption (the port path is only printed); usbmass_bd numbers
sticks by root port (two sticks behind one hub share a name, raw I/O refused).

### 32-bit time-outs, slow FatFs allocation, lost log lines (console runs 4-5)

**Time-outs.** Console log: `op 4 slot 4 took
5751 ms` but `no reply in 20 s, given up` and the late reply 295 ms later: the give-up came after
about 5.45 s. Cause: `bridge.c`/`sif.c` compared 32-bit Count differences with `CALL_MS *
COUNT_MS` = 20000 * 294912 = 5,898,240,000, which wraps to 1,603,272,704 cycles = 5.44 s (Count
wraps every 14.56 s; the 120 s stale limit wrapped too). PCSX2 showed it as well: in the earlier
`slowopen=25000` run the time-out came about 5.4 emulated s after the open started (host
timestamps: open at 10.9 s, `busy for 3 s` at 22.0 s, time-out at 26.8 s, at about 3.5 host s per
emulated s); the line said "20000 ms" because it printed the parameter, and "late reply ... 5011
ms after the give-up" was 19.6 s minus one wrap (14.56 s). Fix: `fw_now64()` (arc.c: Count
extended to 64 bits with interrupts off; read every timer 1 tick through wd/br_tick) and 64-bit
times in `bridge.c` (call, stale, keyboard, mouse, report ages), `sif.c` (call wait, bind),
`wd.c` (its now64, VV call length), `cons.c` (scripted `<WAIT n>`), `main.c` (diag speed times).
Lines now print measured times (`no reply in 20000 ms`, `sif: call timed out after 20000 ms`).
Kept 32-bit (intervals well under 14.5 s): d6_wait (1 s), sif_bind's 10 ms pause, the SIF stress
delay, mouse pad times (clamped to 100 ms), the frame buffer kick, the PAUSE loop (1 s steps),
block request statistics, the watchdog ring ages (display only). The launcher's own wait sums
deltas read every 250 ms. Re-run in PCSX2 (`ntbargs=slowopen=25000`): `busy for 18 s` (89.5),
then `sif: call timed out after 20000 ms` (94.1), `busy for 23 s` (111.0), `took 25011 ms`, `late
reply of op 1 came 5011 ms after the give-up`, `DIAG: 16 key bytes`.

**Slow file creation.** The console wrote 64 KB to a new file in 5.7 s (15 GB Kingston stick,
FAT32). The embedded bdmfs_fatfs uses FatFs R0.16 with FF_FS_TINY 1 (one 512-byte window shared
by data, FAT and directory), FF_USE_FASTSEEK 0, FF_USE_EXPAND 0 (no preallocation call),
FF_FS_NOFSINFO 0 (the FSInfo free-cluster hint is used if valid). Each new cluster is a FAT read,
two FAT writes (two FAT copies) and the data; on a stick each small write is a flash
read-modify-write, so cost per new cluster, not the search, is the likely cause (not measured;
if FSInfo is invalid the first allocation also scans the FAT from the start). Effects: the disk
image and the ISO are not affected (preallocated, raw sectors); the log file grows by one cluster
per 4-32 KB (install run: 11 KB in 37 writes, 2257 ms); the NVRAM PUT and the read/write test
file cost a few allocations at boot. The diag build now stops making the 4 MB scratch file after
30 s and prints `made only N KB in M ms = Z KB/s (file I/O, new clusters): too slow, raw test
skipped`. Proposal (not done): a preallocated log file made on the PC (`mkdisk.sh`, e.g. 4 MB of
spaces) written by ntbridge as raw sectors of its fragments, like the disk image: sector 0 a
header line `PS2NT log ring, next byte N, boot B` padded to 512 bytes, then the text wrapping
around; no FatFs allocation, no directory update, every batch one sector-aligned raw write. A PC
reader (`usbcheck.sh`) prints from N to the end, then from sector 1 to N; without it the file is
still plain text with a `=== newest text ends here ===` line at N.

**Lost log lines and blank lines** (`ps2nt-log.old`, at the IOP reset, then `log: 3286 bytes lost
so far`): ntbridge keeps all lines in its ring until the log file is open; in the diag build the
nthid descriptor dumps and the new `IOP|` lines were more than the 16 KB ring. `log_line` put the
text and its newline separately: when the text did not fit but the newline did, a blank line was
left (the launcher's lines of that time became blank lines; a short one, `IOP reset`, fitted).
Now text and newline go in together or not at all, and the ring is 64 KB.

## Build and run

    make                    # the IOP modules; the firmware ELF holds them: make -C ../firmware
    make check              # text-mode setup, driver pages by hand, to the partition screen
    make check-mass         # the same from a pendrive image, automatic driver pages
    make check-mass-diag    # ps2arc-diag.elf from a pendrive image
    make check-install      # full installation, installed system, network
    NEW=1 tools/nt.sh NAME install.steps          # one run (head of tools/nt.sh: all variables)
    tools/nt.sh NAME kbdtest.steps                # a copy of the disk of make check-install
    tools/trapmap.py build/NAME/live/live.log     # hottest trapping instructions

Runs need the user's own Windows NT CD image (`NTCD=` or `NTWKS40A.ISO` in the project folder), the patched PCSX2
(`../tools/pcsx2/README.md`) and, for GUI-mode setup, the user's CD key in `nt/cdkey-wks.txt`.

Test options of `nvram.txt`: `PS2BRSPIN=ms` (spin time of a block request before PENDING, default 2; 0 = always PENDING),
`PS2APCSTUB=0|1`, `PS2DIAG=1`, `PS2KEYS*`/`PS2OSKEYS*` (scripted input), `PS2MOUSELOG=1` (`MOU|` lines),
`PS2WATCH=addr` (word watch). `PS2BPE=1` (nvram.txt or PS2NT.CFG): leave R5900 branch prediction on (default off, see
../firmware/README.md "Branch prediction off for NT").

## Heartbeat, watchdog report, IOP watch

Design: ../firmware/README.md "Hardware hang of 2026-12-25".

- **Heartbeat on the TV** (only with `PS2HEART=1`): four short bars at the top left of the NT picture, 4 pixels high, one
  lit segment each that moves left to right: green = NT clock ticks, cyan = picture uploads,
  yellow = NT keyboard polls, magenta = firmware timer (10 per second). Normal: all four move. On
  a freeze take **two photos 5 s apart** and note which bars moved.
  - green stopped, cyan and magenta moving: the NT clock path is dead (the firmware keeps the
    picture going from its own timer);
  - green moving, yellow stopped: NT runs, its keyboard poll does not;
  - all stopped: interrupts off for good, CPU stuck at the highest IRQL or in the firmware;
  - all moving but no reaction: the problem is above the firmware (NT or the bridge).
- **Report on the TV**: a blue box over the lower half of the picture with a yellow-on-red first
  line `PS2NT WATCHDOG #n at T s from SRC: EVENT`, up to 16 lines of registers and counters, the
  last 12 interrupts/teq requests. It comes by itself when the clock stopped for 2 s, the software
  interrupt carrier is stuck, a bridge call takes over 5 s, or an interrupt mask is wrong; the
  second line says what the firmware repaired (e.g. `T0 EQUF set without INTC bit: cleared`). By
  hand: **hold START + SELECT on the pad** (port 1) for half a second, or Ctrl + Scroll Lock on the
  USB keyboard; the same keys hide it. Photograph the whole box. The same lines (`WD| ` prefix)
  go to the host log when the bridge works.
- **IOP watch** (ntbridge, host log): `ntbridge: EE: no call for N s (...)` = the EE stopped
  calling the bridge (interrupts off for good, or `PS2WD=0`); `ntbridge: EE: no call from NT for
  N s, firmware watchdog alive (NT clock ticks C, timer 1 ticks T)` = NT stopped polling while
  the firmware lives; 10 s later `... NT clock ticks A -> B (clock stopped | clock runs)`;
  `... calls again` when it recovers. These need no TV.
- Host log lines to expect once NT starts: `ARC: NT: late-interrupt entry test: ok (count +1, EPC
  81f0xxxx)` (the 0x200 path for an interrupt after a disable; FAILED = report it), then every
  30 s `STAT| t N s ... | clk C t1 T late-ie L ackheal H long X max vvN U us drop D wd R/H`
  (clk/t1 must grow together, 10:1; `late-ie` = interrupts that came after a disable on the
  console; `ackheal` = HAL acknowledge repairs; `drop` = SIO characters dropped).

Report back after a freeze: the two heartbeat photos (with `PS2HEART=1`), a photo of the report box (hold START +
SELECT if it did not come by itself), and the host log from the last `STAT|` line on.

### Fault injection in the patched PCSX2 (2026-12-25)

Fault injection: `PS2STRESS=bits` (PS2NT.CFG or the NVRAM file; `PS2NT_STRESS_*` in
../firmware/common/ps2nt.h): 1 = the HAL acknowledges the clock in the old order, 2 = every 500th
tick the HAL waits for the next compare between its two acknowledge writes, 4 = every 97th clock
entry the firmware spins 0-12 ms first (late handler), 8 = every 64th teq request does not arm the
carrier. Runs boot a disk after text-mode setup into GUI-mode setup.

| run | PS2STRESS, PS2WD | result |
|---|---|---|
| A | 3 (old order + a compare between the writes), watchdog off | the NT clock stops at tick 500 (5 s uptime) for good: no more HAL/STAT lines, NT makes no bridge call; IOP: `EE: no call for 5 s (last op 3, NT clock ticks 500, timer 1 ticks 0)`. The hang of the old code. |
| B | 3, watchdog on | each stop is found after 2 s: `no clock tick for 2 s`, `action: T0 EQUF set without INTC bit: cleared`, the clock runs again; boot goes on (STAT t 50 s reached; 9 reports + 5 rate-limited repairs) |
| N | 3, watchdog on, into GUI-mode setup | 15 reports + 11 repairs to STAT t 120 s; the picture shows the automatic report over "Copying Files": T0 mode 05c2 = EQUF set, INTC stat without bit 9: the stuck state, before the repair). Time lost: 168 s of timer 1 for 120 s of NT ticks |
| C | 14 (new order + compare between the writes + late handler 0-12 ms + dropped carrier arms) | no watchdog event to STAT t 420 s (time zone page reached and idle); `ackheal 0`; timer 1 4215 ticks for 42000 clock ticks (no time lost) |
| S | 0 (soak) | time zone page at t 180 s, idle to t 900 s (12 min emulated, 43 min wall) with the heartbeat: no watchdog event, clk 90000 / t1 9000, `late-ie 0`, `drop 0` |
| M, F | 0, report by hand (`@wdreport`) | overlay shown and hidden again |

The late-interrupt path never runs in PCSX2 (it takes interrupts only with IE = 1); the firmware
tests it once at the NT vector install (`ARC: NT: late-interrupt entry test: ok`, SIO and IOP log).

## ps2link `host:` and PCSX2 HostFs (sources read 2026-12-25)

Sources: ps2link (github.com/ps2dev/ps2link, tag v1.9.1 of 2024 and master of 2026-11),
ps2client (github.com/ps2dev/ps2client, commit 0937296 of 2026-05-16, the one in
`ps2dev/ps2dev:v2.0.0`, and master fb22909), PCSX2 `pcsx2/IopBios.cpp` (HostFs).

The truncation (console run 1 of 2026-12-25: disk image and NVRAM file emptied):
- ntbridge opened slots 0 and 2 with ioman flags 3 (`O_RDWR` = 0x0003 in ps2sdk
  `iop/include/sys/fcntl.h`; `O_CREAT` 0x0200 for the NVRAM file). ps2link's IOP driver
  passes the flags unchanged (`net_fsys.c fsysOpen` -> `pko_open_file(name, mode)`).
- ps2client before 751b50a (2026-11-01), `src/utility.c fix_flags`:
  `if (flags & 0x0001) result |= O_RDONLY; if (flags & 0x0002) result |= O_WRONLY | O_TRUNC;`
  so 3 -> O_WRONLY | O_TRUNC (O_RDONLY is 0 on Linux). Proven three ways: the source; the
  binary in the Docker image (x86-64 disassembly of fix_flags: `(flags & 2) ? 0x201 : 0`, 0x201 =
  O_WRONLY | O_TRUNC); and a host test (the image's ps2client against upstream's
  `tests/fake_ps2link.c` with PS2 flags 3: a 300,000-byte file became 0 bytes; the static master
  build kept it and read it back with the same CRC).
- With that ps2client no flag combination gives a read/write handle that keeps the data
  (every open with bit 1 adds O_TRUNC; O_EXCL is dropped). Only O_RDONLY opens and
  whole-file writes are safe; hence PUT slots for the NVRAM file and the refusal for the disk.
- PCSX2 HostFs maps the access mode as a whole (`flags & IOP_O_RDWR`), so all checks passed.

Other differences that matter to us:
- Errors: ps2client answers -1 for every failure (no errno); HostFs returns -IOP_E* codes.
  An open of a missing file without O_CREAT, or of a directory, gives -1.
- Created files get mode 0644 (ps2client); open with O_CREAT on an existing file works.
- `lseek`: 32-bit signed offset and result (ps2client `int offset`, IOP `unsigned int`);
  whence 0/1/2 passed unchanged (same values on Linux). Files above 2 GB break; 512 MB is fine.
  Request 18 bytes, reply 10 bytes.
- `read`: one request per IOP read for the whole length (ps2client reads up to the size in one
  host `read()`, malloc above 64 KB); a short count only at the end of file; a host error
  gives -1. Our 64 KB reads are one request each.
- `write`: ps2link v1.9.x splits a write into 1,446-byte pieces with one round trip each
  (`PKO_MAX_READ_SEGMENT`); ps2link master (ff4c2f9, 2026-11-01) sends one request per
  write. ps2client writes each piece with one `write()`.
- O_APPEND is passed through (we do not use it). O_NBLOCK -> O_NONBLOCK.
- One request at a time: one TCP connection, a semaphore around every call in ps2link's IOP
  driver, one request thread in ps2client. ntbridge has one server thread, so no change.
- Paths: up to 256 bytes; ps2client turns `\` into `/`, drops a leading `/`, relative to its
  working directory. `remove`, `mkdir`, `rmdir`, `dopen/dread` exist; `getstat` in newer pairs.
- After the takeover the EE side of ps2link is gone: `ps2client reset` does not work.

Throughput (estimate, not measured; the diagnostics build measures reads): the IOP (36.9 MHz)
runs lwIP and the SMAP driver and copies every TCP segment; host-side cost is small.
Reads (64 KB requests, one round trip each, then a TCP stream): about 0.5-1.5 MB/s.
Writes with ps2link v1.9.x: 1,446 bytes per round trip; ps2link master's own commit note says
this "held writes to about 0.8 MB/s"; expect 0.3-0.8 MB/s. Text-mode setup (49 MB read, 88 MB
written): about 1-2 min of reads and 2-5 min of writes; a full read of the 86 MB ISO 1-3 min.

## Network for NT

ntnet/README.md, ../drivers/README.md "Stage 8", ../firmware/README.md "Stage 8". Tests:

- `make check-install` step 3 (`tools/check-install.sh net`): a pendrive image with the emulated adapter (PCSX2 mode `patched-net`:
  USB mass storage + USB keyboard + DEV9 Ethernet, "Sockets" backend); Control Panel > Network from the keyboard
  (`tools/steps/net-install.steps`): adapter from A:\NET\PS2NET, TCP/IP from E:\MIPS, DHCP, restart, then ipconfig, ping, arp,
  nslookup, a 4 MB TCP download through ftp.exe (`net-test.inc`).
- `NET=1 DISK=... tools/nt.sh net-soak net-soak.steps`: ftp downloads + file copies + Notepad typing at the same time (a disk with
  the network installed; no ping loop: PCSX2 exits during one here).
- `NET=1 DISK=... tools/nt.sh net-again net-again.steps`: Remove on the page Adapters, restart, the adapter again from A:, restart, ipconfig.
- `NEW=1 NET=1 ELF=diag CFG=PS2NETECHO=IP:18082 UNTIL='ARC: STOP: halt' tools/nt.sh net-diag diag.steps`: MAC, link, DHCP
  discover/offer, ARP request/reply, UDP echo by the firmware, without NT.
- `tools/nethost.py` - TCP helpers on this machine (ports 18079-18081): the FTP greeting server
  is the download test (NT's ftp.exe only does active FTP; PCSX2's Sockets backend has no
  inbound connections, so the data connection cannot work; the greeting is 4 MB of 220- lines).
