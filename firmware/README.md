# ps2arc: ARC firmware for the PS2

ps2arc runs the stock Windows NT 4.0 MIPS loaders on a PS2. It gives them the ARC firmware
interface (ARC specification 1.2, as NT/MIPS uses it): System Parameter Block, firmware vector,
configuration tree, memory descriptors, console, disk, environment, time.

This file is an engineering record in the order of the work ("stage N"). File map, build and options come first.

## Files

| Path | What |
|---|---|
| `launcher/main.c` | part A: ps2sdk program. IOP modules, PS2NT.CFG, bridge slots, video mode, takes over the EE |
| `launcher/takeover.S` | the last launcher code: interrupts off, INTC/DMAC masks off, SIF0 stopped, firmware copy, cache flush, jump |
| `fw/` | part B: the firmware (freestanding, no ps2sdk, no libc) |
| `fw/start.S` | entry, exception save, ARC call thunks (o32 to n32), `call_o32`, cache flush, TLB clear |
| `fw/arc.c` | SPB, the 37 firmware vector entries, the call trace, program load/invoke, loader block dump |
| `fw/cfg.c` | configuration tree, ARC path parser |
| `fw/mem.c` | memory descriptors |
| `fw/dev.c` | file table: console, disk and partition devices, read-only FAT files |
| `fw/blk.c` | block device interface, byte access, MBR partitions |
| `fw/fat.c` | read-only FAT12/16/32 (8.3 names) for the loader file |
| `fw/coff.c` | loader for raw MIPS COFF images (machine 0x166) and their symbols |
| `fw/exc.c` | vectors: r59emu (`../emu`) first, then the firmware panic; r59emu memory hooks |
| `fw/nt.c`, `fw/ntvec.S` | NT vectors, interrupt decision, virtual software interrupts, vendor vector services for the HAL |
| `common/ps2nt.h` | firmware/HAL interface (vendor vector, shared state) |
| `fw/cons.c` | GS console glue, EE SIO output, scripted keyboard input |
| `fw/env.c`, `fw/lib.c`, `fw/main.c` | environment variables, small C library, main |
| `fw/cpu.c` | Config.BPE (branch prediction) off before NT, `PS2BPE`, guard on the clock tick |
| `common/gscons.c` | GS text console (80x25, 8x16 cells, ARC/VT100 control sequences), used by both parts |
| `common/font.c` | 8x16 font, code page 437 layout, made by `tools/fontgen.py` (own design, public domain) |
| `common/bootinfo.h` | hand-off from part A to part B, fixed memory map |
| `tools/check.sh` | `make check` |
| `tools/shortloops.py` | R5900 short-loop erratum check of our code (part of `make`) |

## Build and run

    make                 # ps2arc.elf (launcher + firmware), warning-free, short-loop check
    make diag            # ps2arc-diag.elf: diagnostics of the hardware, NT is not started
    make check           # r59emu.elf self test and ps2arc-diag.elf in the patched PCSX2 (no NT file needed)

Make variables: `ARCTRACE=0|1|2` (call trace on the EE SIO, default 1), `KEYS='...'` (built-in
scripted input), `USBD=stock` (usbd.irx of the SDK), `PAUSE=N` (N seconds of pause
before the takeover and after the firmware banner, for screenshots).

Over the network from a PC (ps2link on the console, "Mode A"): from a folder with ps2arc.elf, PS2NT.CFG and the images,
`ps2client -h CONSOLE_IP -t 3600 execee host:ps2arc.elf`. It needs a ps2client from 2026-11-01 or newer
(../iop/README.md, last sections: ps2link and PCSX2 HostFs).

## Memory map (physical; the firmware uses kseg0/kseg1)

| Range | Use | ARC descriptor |
|---|---|---|
| 0x00000000-0x00000fff | exception vectors (0x000, 0x080, 0x100, 0x180, 0x200) | ExceptionBlock |
| 0x00001000-0x00001fff | System Parameter Block at 0x80001000 | SystemBlock |
| 0x00002000-0x01dfffff | free for NT (Sony's kernel is overwritten) | Free, the loader image is LoadedProgram |
| 0x00600000-0x00642fff | SETUPLDR image (its link address); osloader: 0x00600000-0x00645fff | LoadedProgram |
| 0x01e00000-0x01efffff | shadow frame buffer for the NT video driver (up to 704x480x16 = 675,840 bytes) and the pad area | FirmwarePermanent |
| 0x01f00000-0x01fdffff | firmware code, data, bss (`_persist_end` must stay below 0x01fe0000) | FirmwarePermanent |
| 0x01fe0000-0x01ffffbf | firmware stack (also the loader's stack; the kernel switches away) | FirmwarePermanent |

## Boot flow

1. Launcher (user mode, Sony EE kernel alive): `SifInitRpc`, libgraph NTSC 640x448 interlaced
   (field mode), PSMCT32 frame buffer at FBP 0, `gscons` text output, IOP modules, PS2NT.CFG, bridge slots,
   `VIDEO=` mode, `FlushCache(0)`, `ee_kmode_enter()`.
2. `takeover`: Status IE, EIE, EXL, ERL off; continues in kseg0; INTC mask and DMAC interrupt
   masks cleared; firmware copied to 0x81f00000; D cache
   written back and I cache invalidated (sync.l / sync.p around each CACHE op); jump with
   a0 = boot info. The IOP keeps running.
3. Firmware: Status = 0x20000000 (CU1, kernel, interrupts off); bss; TLB: all 48 entries invalid
   (EntryHi in kseg0), Wired 0; vectors; GS console (own drawing environment, DMA channel 2,
   polling); memory descriptors; configuration tree; file table; SIF and bridge; environment
   (built-in: text-mode setup from the CD-ROM, then the NVRAM file); SPB; then `OSLOADER` is loaded and invoked.
4. Program start: `coff_load` reads the raw COFF (file header, a.out optional header, sections) to
   its link address (only kseg0 RAM outside the firmware), zero-fills the rest of
   each section, reads its symbol table (for panic messages and the loader block dump), marks the
   range LoadedProgram, flushes the caches, calls the entry with o32: a0 = argc, a1 = argv,
   a2 = envp, on the firmware stack. argv: `[0]` = OSLOADER path, then `OSLOADER=`,
   `SYSTEMPARTITION=`, `OSLOADPARTITION=`, `OSLOADFILENAME=`, `OSLOADOPTIONS=`, `CONSOLEIN=`,
   `CONSOLEOUT=` from the environment. envp: all variables as `NAME=value`.

## ARC interface

**SPB** (0x80001000): signature 0x53435241 ("ARCS", as in the ARC specification; the loaders do
not check it), version 1, revision 2, RestartBlock 0, DebugBlock 0, FirmwareVectorLength 148 (37
entries), FirmwareVector, the vendor vector (`common/ps2nt.h`), no adapters. The loaders
read only +0xc, +0x1c, +0x20. With RestartBlock 0, BlSetupForNt replaces the CPU identifier with
`"%s - Pr %d/%d, Fp %d/%d"` from PRId/FIR. KiInitializeKernel copies RestartBlock to the PRCB.

**Calling convention**: NT calls with o32 (a0-a3, more arguments at 16(sp), 8-byte stack
alignment, 32-bit values). The firmware is n32 C (the toolchain default, `-mno-abicalls -G0
-msoft-float`). For up to 4 arguments the register use is the same; each vector entry is a thunk
(`fv_N` in start.S) that moves arguments 5 and 6 from the caller's stack to a4/a5, aligns the
stack to 16 and keeps ra. `call_o32` keeps all n32 callee-saved registers with 64-bit stores,
because o32 code saves only 32 bits. No libgcc: own `__udivdi3`, `__umoddi3`, `__divdi3`,
`__moddi3`, `__muldi3` (no FP-ABI mixing warnings).

**Firmware vector**: implemented: Load, Invoke, Execute, Halt/PowerDown/Restart/Reboot/
EnterInteractiveMode (message on the console and SIO, then stop), GetPeer, GetChild, GetParent,
GetConfigurationData, GetComponent, SaveConfiguration (no-op), GetSystemId ("SONY", "PS2"),
GetMemoryDescriptor, GetTime (2026-12-24 12:00 plus seconds since start), GetRelativeTime (CP0
Count, 294.912 MHz, 64-bit tick count, wrap-safe if called at least every 14 s), Open, Close, Read,
GetReadStatus, Write, Seek, Mount (EINVAL), GetEnvironmentVariable, SetEnvironmentVariable
(written to the NVRAM file), GetFileInformation, SetFileInformation (EACCES), FlushAllCaches, TestUnicodeCharacter
(0x20-0x7e and U+2500-U+259F), GetDisplayStatus. Stubs that log their index and return EINVAL:
Reserved1, AddChild, DeleteComponent, Reserved2, GetDirectoryEntry.

**Call trace** (`ARCTRACE=1`, EE SIO, PCSX2 log): one line per call, `ARC> [index] Name(args) =
result`. Polling calls are reduced: GetRelativeTime only when the value changes (with the call
count), GetReadStatus only when fid or result change (plus 4 repeats), console reads (fid 0/1) only
64 times. Console text goes to SIO as `CON| ` lines. PCSX2 removes `\` from the EE SIO log, so the
firmware sends `\` as `/`.

**Configuration tree** (identifier strings; Key; flags):

    arc(0) "SONY-PS2"                            System
      cpu(0) "MIPS-R4000"                        CentralProcessor (affinity 1)
        fpu(0) "MIPS-R4000FPC"
        pic(0x01060002)                          PrimaryIcache: 16 KB, 64-byte line, 1 line per fill
        pdc(0x01060001)                          PrimaryDcache: 8 KB, 64-byte line
      memory(0)                                  SystemMemory
      multi(0) "PS2"                             MultiFunctionAdapter
        video(0) "PS2-GS"                        DisplayController, ConsoleOut|Output
          monitor(0) "640x448"                   ConsoleOut|Output
        key(0) "PS2-KBD"                         KeyboardController, ConsoleIn|Input
          keyboard(0) "PS2-USB-KEYBOARD"         ConsoleIn|Input
        point(0) "PS2-MOUSE"                     PointerController
          pointer(0) "PS2-USB-POINTER"           Input
      scsi(0) "PS2-DISK"                         ScsiAdapter
        disk(0) "PS2BRIDGE"  rdisk(0)            DISK= image, Input|Output
        cdrom(1) "PS2BRIDGE CD"  fdisk(0)        CDROM= image, read-only
        cdrom(3) "PS2BRIDGE CD2"  fdisk(0)       CDROM2= image, read-only
        disk(4) "PS2BRIDGE OEM"  fdisk(0)        OEMDISK= image (setup disk), read-only floppy

Cache Key encoding (from BlSetupForNt 0x80605ca4): bits 31-24 lines per fill, bits 23-16 log2 of
the line size, bits 15-0 log2(size / 4 KB). The loader block gets FirstLevelDcache 0x2000/0x40 and
I 0x4000/0x40, no second level. No configuration data on any component yet.

Identifiers and SETUPLDR (TXTSETUP.SIF and SlpSearchSection): an entry with `*` matches a substring
of the identifier (strstr, case-sensitive), others must match exactly (stricmp); the first match in
section order wins. None of our identifiers matches an entry of the stock file, so SETUPLDR and text-mode setup ask
for the computer, the storage adapters, the display, the keyboard and the pointer, and offer "Other"
(../docs/clean-port.md).

**Console**: ArcWrite to fid 1 (pre-opened) or to an opened `multi(0)video(0)monitor(0)`. Control
sequences: CSI = 0x9b or ESC `[`; `H`/`f` (row;col, 1-based), `A` `B` `C` `D`, `J` (0, 1, 2; 2
also homes the cursor), `K` (0, 1, 2), `m` (0, 1, 4, 7, 22, 24, 27, 30-37, 39, 40-47, 49). The
loaders use `9b2J`, `9bJ`, `9bK`, `9b2K`, `9b%d;%dH`, `9b0m`, `9b1m`, `9b3%dm`, `9b4%dm`, `9b;%dm`.
Bytes 0x80-0xff are code page 437 (SETUPLDR draws its header line with 0xcd). Screen: 80x25 cells
at pixel row 24 of the 640x448 frame. Each write uploads the changed cells with GS image transfers;
scrolling redraws all rows (no GS local-to-local copy).

**Scripted input**: compile-time `KEYS`, replaced by the variables `PS2KEYS`..`PS2KEYS9` (nvram.txt). Escapes
`\r \n \e \\ \xHH`; `{text}` waits until the console has shown `text`; `~` waits one second. GetReadStatus(0) is EAGAIN
while no key is ready.

**Disk**: device paths `scsi(0)disk(0)rdisk(0)` + `partition(n)`: 0 or none = whole disk; n >= 1
counts as NT does: the used primary entries in table order (extended entries not counted), then the
logical partitions of the extended chain (stage 4: setup puts the NT partition in an extended
partition, so `partition(2)` is the first logical drive). A path with `\file` after the partition opens a
read-only FAT file (the loaders do not use this; the firmware uses it for OSLOADER). The loaders read the partition device with Seek + Read (byte offsets) and use their own
FAT code. 

**Exceptions** (loader phase): all vectors jump to firmware code. 0x180: r59emu stub
(`../emu/r59stub.S`, assembled here; `libr59emu.a` linked as is), hardware FP register mode
(Status.CU1 = 1); r59emu hooks accept kseg0/kseg1 RAM only. Not emulated, other vectors, and r59emu
RAISE results: the firmware panic prints the registers (o32 names), EPC/RA with loader symbols,
Cause, Status, BadVAddr, ErrorEPC, EntryHi on the GS and SIO (`ARC PANIC:` lines) and stops.
Checked once with a test `break`. During the SETUPLDR run r59emu emulated 577 instructions (DMULTU
and DDIVU in NTFS/LARGE_INTEGER code, ldc1/sdc1 in `_output`); no panic.

## What the stock loaders do

SETUPLDR (call counts of the first run, from a RAM disk: GetPeer 14, GetChild 18, GetMemoryDescriptor 16,
GetRelativeTime 91584, GetReadStatus 91583, Open 4, Close 3, Read 409, Seek 408, Write 370,
GetEnvironmentVariable 1, GetDisplayStatus 1, FlushAllCaches 1): GetMemoryDescriptor x16,
config tree walk (GetChild/GetPeer), Open partition(1), GetDisplayStatus, a 3 s wait for F5/F6
(SlCheckOemKeypress: GetReadStatus + GetRelativeTime polling), then it reads `\mips\txtsetup.sif` and
loads, from `\mips\`: ntkrnlmp.exe (always this name; it is named ntoskrnl.exe in the module list),
halfxs.dll, setupreg.hiv, vgaoem.fon, c_1252.nls, c_437.nls, l_intl.nls, setupdd.sys,
spddlang.sys, pcmcia.sys, scsiport.sys, atdisk.sys, ntfs.sys, jazzg364.sys, videoprt.sys, floppy.sys,
cdrom.sys, class2.sys, disk.sys, sfloppy.sys, i8042prt.sys, kbdclass.sys, fastfat.sys; it opens
partition(0) for the disk signatures, calls FlushAllCaches and jumps to the kernel. The firmware changes the name
`ntkrnlmp.exe` in the loaded copy of SETUPLDR to `ntoskrnl.exe` (section "Setup disk").

osloader opens CONSOLEOUT and CONSOLEIN by path, prints "OS Loader V4.00", loads
`\winnt\system32\ntoskrnl.exe` and the HAL from the system partition (`\os\winnt40\hal.dll`).

CP0, TLB, cache operations of both loaders (all code words scanned): one `mfc0 t0, PRId` and one
`cfc1 t1, $0` (BlQueryImplementationAndRevision, called from BlSetupForNt). No CP0 writes, no TLB
instruction, no CACHE, no LL/SC. Both run in kseg0 and leave the TLB to the kernel. R5900 risk: none
for CP0 (PRId 0x2e43 and FCR0 0x2e40 only go into the identifier string; cfc1 needs CU1 = 1, set).
64-bit: osloader 10 DMULTU + 2 DDIVU, SETUPLDR 10 DMULTU + 1 DDIVU, plus ldc1/sdc1 in `_output`:
emulated. Short-loop erratum: osloader has about 36 and SETUPLDR about 32 loops of 6 instructions or fewer
with a filled delay slot (RtlMoveMemory, RtlFillMemory, strlen, strcat, bitmap code, ...). PCSX2
does not emulate the erratum; these loops are unverified on hardware.

## NT support for the HAL (stage 1 of the HAL, `fw/nt.c`, `fw/ntvec.S`, `common/ps2nt.h`)

For `../hal` (design and IRQL tables: `../hal/README.md`).
- SPB vendor vector (8 entries, o32 thunks `vv_N` in `start.S`, C `arc_vv_N` in `nt.c`): version,
  GS console write, SIO write, NT vector install, shared interrupt state, source enable, end of
  interrupt, halt. Before, the 8 entries were "not implemented".
- NT vector install: copies NT's KiGeneralException from the loaded kernel (word +0xb4 reads the
  Cause image in PCR+0xff0), writes vectors 0x000 (refill with PTE bits 31:30 cleared, sync.p),
  0x080, 0x100, 0x180 (r59emu / teq / NT), 0x200 (interrupt decision), flushes the caches.
- r59emu in NT mode: `r59emu_next` = `nt_after_emu` (delivery of RAISE results); the memory hooks
  (`exc.c`) probe the TLB for mapped addresses instead of accepting kseg0 only. `emu_state` is now
  the global `fw_emu_state` (the 0x180 stub clears its LL flag).
- Interrupt state shared with the HAL: source levels, enabled/deferred/in-service masks, counters.

## Stage 3 additions (NT drivers, ../drivers/README.md)

- Vendor vector: 15 entries (was 8). New: 8 `VV_BLKINFO`, 9 `VV_BLKIO`, 10 `VV_BLKPOLL` (block
  units), 11 `VV_FBINFO`, 12 `VV_FBCTL`, 13 `VV_FBCLUT` (shadow frame
  buffer), 14 `VV_KBDREAD` (scan codes from the script). Interface and rules: `common/ps2nt.h`,
  ../drivers/README.md. Code: `fw/ntdev.c`, the o32 thunks and `arc_vv_8..14` in `fw/nt.c`.
- Frame buffer upload: from `nt_intr` on each delivered clock interrupt (INTC timer 0 picked for
  service), every 3rd tick: one chain DMA on channel 2 (PSMT8 texture, CLUT, sprite). 28 EE
  cycles of CPU per upload in PCSX2. `PS2NT_FB_CONSOLE` waits for the DMA and runs `cons_init`.
- Screen recognition (`fw/ntdev.c` `ocr_*`): in the frame buffer mode the firmware reads the
  frame buffer through kseg1 (at most every 250 ms, from the keyboard poll) and recognises 8x12
  cells with the glyphs of `\mips\vgaoem.fon` (loaded at boot). A screen that is the same in two
  scans goes to SIO as `SCR| ` lines (highlighted cells in `[ ]`); `{text}` gates search it. A
  screen unchanged for 20 s after the script end (60 s while the script waits) gives one
  `ARC: STOP: screen unchanged ...` line (end marker of the test runs).
- Scripted input (`fw/cons.c`): items are characters or `<NAME>` keys (ENTER, ESC, TAB, BS, SPACE,
  F1-F12, UP, DOWN, LEFT, RIGHT, PGUP, PGDN, HOME, END, INS, DEL, BUGCHECK); gates `{text}`, `~`
  (1 s), `<WAIT n>` (n s). ARC console reads get characters (ENTER = CR; keys without a character
  are dropped), the NT keyboard gets set-1 make/break codes. `PS2KEYS2`..`PS2KEYS4` are appended to
  `PS2KEYS` (environment lines up to 511 characters, script up to 1024 bytes).
- Program loads end below `FB_PHYS`.

## Stage 4 additions (IOP bridge, ../iop/README.md)

- Launcher: loads IOP modules embedded in the ELF (`launcher/irx.S`: ps2sdk usbd, ps2kbd,
  iomanX/bdm/bdmfs_fatfs/usbmass_bd for `mass:`, and `../iop/ntbridge/build/ntbridge.irx`). The
  IOP is reset first unless the launcher directory (from argv[0]) is `host:` (ps2link keeps its
  network stack). Then it binds the bridge (ps2sdk RPC), reads `PS2NT.CFG` from its own
  directory through the bridge and opens the slots (DISK, CDROM, CDROM2, OEMDISK, NVRAM). Without PS2NT.CFG it stops.
  Boot info gains the IOP sifcmd buffer, flags, slot sizes and the directory.
- `launcher/takeover.S` no longer stops DMA channel 5: the firmware SIF layer continues with it.
- PCSX2 artifact workaround (launcher): `GetOsdConfigParam`/`SetOsdConfigParam` and the `2`
  variants once before the takeover. Before that, PCSX2 took NT system calls whose v1 low byte happened
  to be 0x4b or 0x6f (GetOsdConfigParam, GetOsdConfigParam2) as that BIOS call, wrote to memory
  at a0 and skipped the exception (seen: STOP 0x3B during the file copy). The console has no such hook.
- `fw/sif.c`, `fw/bridge.c`: SIF and the bridge client; `fw/iso.c`: ISO 9660 file lookup
  (dev_open on a 2048-byte unit with `\path`); `fw/blk.c`: 2048-byte bounce, 64 KB per call.
- Units and ARC tree: `scsi(0)disk(0)rdisk(0)` bridge disk, `scsi(0)cdrom(1)fdisk(0)` bridge
  CD-ROM (CdromController + FloppyDiskPeripheral). `struct blkdev` has `type`, `flags` and optional `start`/`poll` (async).
- Environment: from the NVRAM file (bridge slot 2) when it exists, else built-in.
  Every SetEnvironmentVariable rewrites the file. Pool 8 KB, 64 variables, compaction.
  Boot selection: the first entry of `a;b` lists. Scripted input: `PS2KEYS`..`PS2KEYS9` for
  setupldr, `PS2OSKEYS`..`PS2OSKEYS9` when the loader is `osloader.exe`; script up to 4 KB.
- ARC Reboot/Restart (and the HAL's HalReturnToFirmware(Reboot/Restart)): `fw_restart`: bridge
  idle and files synced, frame buffer upload off, INTC/DMAC masks and EE timers off, the initial
  .data copied back (copy kept in the NOLOAD `.persist` section), jump to `_start` with the
  saved boot info. `fw_halt` syncs the bridge files too.
- Diagnostics (before every boot, `DIAG|` lines on the GS console, SIO and the IOP log):
  firmware build, launcher directory, restart count, SIF state, units with sizes, MBR and
  partitions or the ISO volume name, keyboard driver state, OSLOADER. `make diag` builds
  `ps2arc-diag.elf`: after the diagnostics it measures read speed (4 MB from the CD-ROM unit, 1
  MB from the disk), shows USB key bytes for 30 s and halts (also `DIAG=1` in PS2NT.CFG or
  `PS2DIAG` in the environment).
- OCR font: `\mips\vgaoem.fon` from the CD-ROM unit.
- NT vectors (`fw/nt.c`, `fw/ntvec.S`): breakpoints (code 9) go through the teq path: DbgPrint
  (`break 0x14`) and image load/unload (`break 0x17/0x18`) are written to SIO as `NT| ` lines
  (first 2000; the arguments are read byte by byte and only from mapped pages, test
  `../probes/nttest/brktest.c`), then NT's handler as before. Carrier for teq software-interrupt requests at
  Count + 8 (was 64); PCSX2-only user APC stub; r59emu `R59EMU_OPT_USER64` in NT mode (see
  ../iop/README.md, findings).

## Stage 5 additions (mouse, statistics; ../iop/README.md "Mouse")

- Vendor vector: 17 entries (was 15). New: 15 `VV_MOUSEREAD` (`int (struct ps2nt_mouse *)`: motion
  since the last call and the button state; 1 = new data, 0 = nothing new), 16 `VV_STATS`
  (`void (what)`: statistics to SIO). Interface in `common/ps2nt.h`.
- `fw/mouse.c`: two sources merged. USB mouse: ps2sdk `ps2mouse.irx`, an RPC server (0x500C001)
  that the firmware binds with its own SIF layer (`sif_bind_to`, `sif_call_start_to`) and reads
  (`PS2MOUSE_READ`, difference mode) from the bridge engine (call kind `K_MOUSE`, at most every
  10 ms). Gamepad: ntbridge opens port 1 slot 0 in padman (`NTB_PAD`) with a 128-byte area in
  firmware memory; padman DMAs the libpad "old" record (frame, state, data[32]) there every frame
  (CNT tags without IRQ: the SIF0 channel does not stop for them). The firmware reads it through
  kseg1 and maps buttons with the PS2NT.CFG table `PADMAP` (bridge slot 7, read at init):
  `button=action` pairs, buttons select l3 r3 start up right down left l2 r2 l1 r1 triangle circle
  cross square lstick rstick, actions button1 button2 button3 move-up move-down move-left
  move-right stick slow none. Default `cross=button1,circle=button2,square=button3,up=move-up,
  down=move-down,left=move-left,right=move-right,lstick=stick,r1=slow`; l2 is refused (ps2link boot
  key). `PADSPEED=start,top,ms` (default 60,480,1200 px/s and ms): the d-pad speed ramps from start
  to top while held; the stick speed is quadratic in the deflection (dead zone 32 of 128); slow =
  1/4. `PADMOUSE=0` turns the gamepad off. The firmware asks for the analog mode
  (`NTB_PAD_ANALOG`, padSetMainMode) when the pad reports digital (up to 5 times, every 2 s).
- `fw/stats.c` and r59emu statistics (../emu/README.md): `STAT| ` lines on SIO. A full dump at
  restart and halt, on VV_STATS, on Ctrl + Scroll Lock (USB keyboard), and when the word
  `stats_request` is set (test tools write it over PINE). `PS2STATS=N` (environment): one delta
  line every N s of clock ticks. Exceptions given to NT are counted per ExcCode in the 0x180 path
  (`nt_exc_to_nt` in ntvec.S, k1 kept). `PS2WATCH=addr` (kseg0, hex): a changed word is logged at
  the clock tick with the interrupted EPC (debug aid; it found the HAL time increment bug).
- `PS2MOUSELOG=1`: one `MOU| dx dy buttons` line per packet given to NT (test tools follow the
  pointer with it).
- `NT| load` lines carry the image base and size (KD_SYMBOLS_INFO in a1 of `break 0x17`).

## Branch prediction off for NT (`fw/cpu.c`, 2026-12-25)

The R5900 short-loop erratum is real on the console with Config.BPE=1 (branch prediction on;
the Sony kernel leaves Config = 0x00073443): stock NT loops fail. With BPE=0 (0x00072443)
cp0probe3 saw no failure (../probes/cp0probe3/RESULTS.md). Our code (firmware, HAL,
drivers, r59emu) is built with the erratum workaround; NT's own code and user programs are not.

- `cpu_bpe_off()` is the first call of `fw_main`: after the takeover and at every firmware
  restart (ARC Reboot/Restart and HalReturnToFirmware jump to `_start`). It runs before any stock
  code (SETUPLDR, osloader, kernel).
- The write (`config_write` in `fw/start.S`, called through kseg1 with Status.IE off):
  `sync.l; sync.p; mtc0 a0, $16; sync.p; lui t0, 0x8000; sync.p; cache 0x0c, 0(t0)` (BFH,
  BTAC flush, as a `.word`) `; sync.p; mfc0 v0, $16`. Same sequence as cp0probe3.
- Line at the start of the diagnostics (GS console, SIO, IOP log; also in `ps2arc-diag.elf`):
  `cpu: Config 00073443 -> 00072443 (branch prediction off)`. The right value is the read-back.
  If the read-back still has BPE: `(branch prediction still on: the write did not clear BPE)`,
  and the guard stays off.
- `PS2BPE=1` (environment, e.g. the NVRAM file; or a `PS2BPE=1` line in PS2NT.CFG, passed by the
  launcher as `BI_F_BPE`) sets BPE again after that line, for experiments:
  `cpu: Config 00072443 -> 00073443 (branch prediction on: PS2BPE=1)`. The environment value
  wins over PS2NT.CFG. Default: off.
- Guard: `cpu_tick()` on the clock interrupt (timer 0 in `nt_intr`, EXL = 1) reads Config once a
  second. If BPE is set again it writes `cpu: Config.BPE came back (Config=xxxxxxxx)` to SIO (first
  10 times) and clears it. At a restart: `cpu: Config.BPE came back N times (last Config=...)` as
  a DIAG line. SIO only from the interrupt, because a bridge call could be in progress there.
- No stock code writes Config: a scan of the code sections of 528 MIPS PE files (an installed
  system and the CD)
  for `mtc0`/`dmtc0` to CP0 16-19 found only the stock kernel's reg 17 (LLAddr) and reg 18/19
  (WatchLo/WatchHi) writes, which patch groups C and B remove, and 4 words in calc.exe, imgscan.ocx and dess.dll that are double
  constants in `.text`, not code. No HAL or driver writes Config. The two loaders (raw COFF
  `SETUPLDR`, `osloader.exe`, whole files scanned) have no such word.
- PCSX2: the patched PCSX2 models Config writes (`WriteCP0Config` keeps the cache size bits)
  and ignores BFH. Its BIOS leaves 0x00073443 too, so the same lines appear there. It does not
  emulate the erratum.
- Tested in the patched PCSX2: firmware, HAL, drivers and iop checks; `ps2arc-diag.elf` with
  `PS2BPE=1` in PS2NT.CFG; with temporary test code (removed): the guard (BPE set at the second
  check: one line, cleared, no repeat) and a restart with BPE on before it (cleared again,
  `restart 1`).

## Hardware hang of 2026-12-25: audit, watchdog, state report, heartbeat (`fw/wd.c`)

The console froze on the GUI-mode setup page "Computer Name" (picture frozen, keyboard dead, IOP
alive, nothing in the host log). The firmware parts of
the fix:

- **Late interrupt after a disable** (`fw/ntvec.S` `nt_int_entry`): the console takes an
  interrupt up to 3 instructions after an `mtc0 Status` that clears IE (cp0probe2 21d). An entry
  at 0x200 with Status.IE = 0 is now not given to NT: `eret` at once (k0/k1 only), the source
  stays pending until the code enables interrupts again. Counter and last EPC: `nt_late_ie`
  (`late-ie` in the report and in `STAT|` lines).
- **OCR off on the console**: one screen scan holds interrupts off for 3.37 M cycles (11.4 ms,
  PCSX2), longer than one clock period, every 250 ms. Default on in PCSX2 (PRId 2e20: the test
  tools read `SCR|` lines), off on the console; `PS2OCR=1` turns it on.
- **EE SIO under NT**: a full TX FIFO drops the character instead of waiting (the firmware prints
  with interrupts off; at 38400 baud a 100-character line would take 26 ms: assumption, the SIO
  speed after the takeover is not measured). Count: `sio drop` in the report.
- **PS2NT.CFG options for the firmware**: the launcher closed bridge slot 7 after reading
  PS2NT.CFG, so the firmware never saw `PADMAP`/`PADMOUSE`/`PADSPEED` (they never worked). Slot 7
  now stays open. Options are read from the environment (NVRAM file) first, then PS2NT.CFG
  (`fw_opt`).
- **Bridge**: a call without a reply is given up after 20 s (before: an SIO line every 20 s and the
  engine stayed busy for ever: no keyboard, no disk). A block request then ends with an I/O error.
  Correction (console Mode B run 2, 2026-12-25 late): the old give-up left `sif.busy` set after a
  synchronous call (`call()`), so every later call failed at once (keyboard dead after the 4 MB
  scratch file took more than 20 s on a real stick). Now (`bridge.c` `give_up`, `stale_poll`) the
  given-up call stays "stale": nothing new is sent (the IOP writes the late reply into its server
  buffer and into `xbuf`), its late end packet is taken and dropped (`ARC: bridge: late reply of
  op N came M ms after the give-up, dropped; bridge free again`), then the engine works again.
  After 120 s without the late reply the SIF is forced free (`no late reply ... (IOP lost?)`).
  Watchdog report line: `bridge KIND op N Mms qQ gaveup G late L stale Sms | ntb Tms`.
  Time base (console run 5): the 20 s and 120 s limits were 32-bit Count products and wrapped (20 s
  became 5.44 s). All intervals that can pass 14.5 s now use `fw_now64()` (arc.c, Count extended
  to 64 bits); see ../iop/README.md "32-bit time-outs".

### Options (PS2NT.CFG or NVRAM file)

| option | default | what |
|---|---|---|
| `PS2WD=0/1` | 1 | watchdog (EE timer 1) and its checks |
| `PS2HEART=0/1` | 0 | heartbeat bars on the NT picture (off by default since 2026-12-26; the watchdog and the START+SELECT report do not need them) |
| `PS2STATS=N` | 0 (off) | one `STAT|` line every N s of clock ticks, on SIO and (new) in the IOP log |
| `PS2FAST=0/1` | 1 | r59emu fast path for the frequent emulation traps (`emu/r59fast.S`); 0: all traps take the full path (comparison, emergency switch) |
| `PS2OCR=0/1` | 1 in PCSX2, 0 on the console | frame buffer text recognition (`SCR|` lines) |
| `PS2SIO=0/1` | 1 in PCSX2, 0 on the console | EE SIO output under NT (off: counted in `sio drop`) |
| `PS2STRESS=bits` | 0 | fault injection for PCSX2 tests (`PS2NT_STRESS_*` in common/ps2nt.h); never on the console. 16 = each SIF reply taken 1 ms after it is first seen (console latency); 32 = every 200th clock routine 12 ms long, interrupts on |
| `PS2FPFILTER=0` | on | read by ps2disk.sys: no correction of the floating-point words (docs/clean-port.md section 6) |

### Watchdog

EE timer 1 (free on the console, cp0probe2 25d): BUSCLK/256, compare 57600 (100 ms), started by
the NT vector install. `nt_intr` takes its INTC bit (10) first, acknowledges it (INTC_STAT first,
then EQUF) and never gives it to NT; the bit is in the INTC mask through `wd_intc_own()`.
`wd_check()` runs at every firmware entry from NT: each interrupt at 0x200, each `teq` request,
each vendor vector call (full checks at most every 100 ms). Time base: CP0 Count extended to 64
bits. Events:

| event | condition |
|---|---|
| clock | no clock tick given to NT for 2 s (after the first tick) |
| carrier | APC/DPC bits or deferred sources pending for 2 s with no carrier entry for 2 s |
| bridge | a bridge call without its reply for 5 s (given up at 20 s) |
| mask | INTC_MASK or D_STAT CIM differs from the value computed from the software state |
| keys | NT polls the keyboard (VV_KBDREAD in the last 500 ms) but no ntbridge reply for 3 s (they carry the keys) |
| manual | pad START + SELECT held 0.3 s, or Ctrl + Scroll Lock (USB keyboard) |

On an event: one report (at most one per 10 s, at most 20 automatic reports per boot; each event
once until it clears), then the repairs:
clock: EQUF set without its INTC bit -> EQUF cleared (the next compare makes an edge again);
mask differs -> masks written again from the software state; carrier: IP7 not pending ->
carrier armed again; clock or carrier with IP7 pending and Status.IM7 off while NT's IRQL table
has IM7 on -> IM7 set again; IM7 off and the IRQL blocks it -> named only. When a report is
rate-limited the repair still runs and a `WD| event ... no report` line is written.

The timer 1 tick also: uploads the frame buffer when no upload came for 100 ms (the clock tick
drives the upload, so the picture and the report stay visible with a dead clock); polls the pad
area for START + SELECT; takes received SIF packets (DMA channel 5 runs again, so padman's data
keeps coming); and, when NT has made no bridge call for 200 ms, runs the bridge engine
(`br_tick`): completes
keyboard/mouse calls and block calls whose buffers are reachable without a TLB exception, sends
the queued log text, and polls the keyboard every 500 ms (Ctrl + Scroll Lock works with NT
stopped). Requests carry, in `ntb_req.pad[0..2]`, the origin (firmware / NT running / watchdog
tick), the NT clock tick count and the timer 1 tick count for the IOP watch (iop/README.md).

### State report

18 lines at most, 79 columns, on the TV (overlay), on SIO and in the IOP log (`WD| ` prefix,
queued and sent by the next keyboard poll or watchdog tick). On the TV: a blue box over the lower
part of the NT picture (rows 144-432), first line yellow on red. The box is drawn once by the GS
console code into GS pages 177-316 and copied over the picture by every upload (one sprite).
Before the video driver (text console) the lines go to the console. After the HAL took the
display back (bug check) there are no automatic reports and no overlay. START + SELECT / Ctrl +
Scroll Lock again hides it (the next press makes a new report).

    PS2NT WATCHDOG #n at T s from SRC: EVENTS     SRC: int (0x200), teq, vvN (vendor call N), t1 (pad)
    action: what was repaired or found (registers below are from before the repair)
    Status Cause EPC IRQL soft pend               int/t1: the interrupted context; vvN/teq: firmware entry
    INTC stat mask want | en def isv              want = mask from en/def/isv + timer 1
    D_STAT want def isv | D5 D6 (CHCR)
    T0 mode cnt cmp | T1 mode cnt | ackheal       ackheal = HAL acknowledge repairs (clock_heals)
    Count Cmp | clk N last ms | car last ms       clock ticks given to NT, carrier entries
    ints nt spur def car                          0x200 entries, given to NT, spurious, deferred, carrier
    im7off fix teq | late-ie N at EPC | heals     fix: carrier entries forced with IM7 off (nt.c)
    SIF sent recv other tmo busy | logq lost      logq: log text bytes not sent yet
    bridge KIND op N age tok T qN gave up | ntb reply ms ago      engine state, op, age, SIF token
    done sync D+R blk kbd mouse | turns K/M       D done, R running; turns: calls put before a queued block
    emu raise | sys tlb | sio drop                r59emu, exceptions to NT, SIO characters dropped
    longest call vvN us | calls >10ms | kbd blk   firmware calls with interrupts off
    t1 uploads | pad                              timer 1 ticks, picture uploads, pad buttons
    3 lines: the last 9 entries, newest first:
      I EPC CAUSEIP:IRQL>LEVEL AGEms    interrupt (Cause IP byte, IRQL, level given to NT, 0 = none)
      T EPC CODE:BITS AGEms             teq request (code 0x3c0 + register, virtual bits 1 APC 2 DPC)
    START+SELECT (pad) or Ctrl+Scroll Lock: hide / new report

### Heartbeat

Four bars at the top left of the NT picture (x 48-176, y 28-50, 4 pixels high, 16 segments of
8 pixels); the lit segment moves with:

| bar | colour | moves with | normal speed |
|---|---|---|---|
| 1 | green | clock ticks given to NT (10 per segment) | one segment per 100 ms |
| 2 | cyan | frame buffer uploads | one segment per 30 ms |
| 3 | yellow | NT keyboard polls (VV_KBDREAD, 3 per segment) | one segment per 60 ms |
| 4 | magenta | firmware timer 1 ticks | one segment per 100 ms |

Two photos a few seconds apart show which bar stopped. Green stopped, magenta moving: the NT
clock path is dead (the uploads then come from timer 1, 10 per second). Yellow stopped, green
moving: NT runs but its keyboard poll DPC does not. All stopped: interrupts off for good, or the
CPU is stuck at IRQL 8 or in the firmware. The bars are off by default: `PS2HEART=1` in PS2NT.CFG
shows them (do this before a run where a freeze is expected).

## Stage 6 additions (nthid, pendrive mode, log file; ../iop/README.md "nthid in the bridge")

- Launcher: loads `nthid.irx` (ours, `../iop/nthid`) instead of ps2sdk ps2kbd + ps2mouse (the diag
  build embeds the debug nthid); argument `bootdir=DIR` replaces the argv[0] directory (PCSX2
  `-gameargs`); IOP reset as the ps2sdk samples (`SifIopReset` + `SifIopSync` + `SifInitRpc`, then
  `SifLoadFileInit` and the sbv patches); waits for PS2NT.CFG; opens the log file (`NTB_LOGFILE`, PS2NT.CFG `LOG=`, `LOGMAX=`) and sends
  its own lines there (8 KB backlog before the file is open, `NTB_LOG_FILEONLY`), flushes it
  before the takeover.
- Vendor vector: 19 entries (`VV_TOTAL`); `VV_COUNT` stays 17 = what the HAL and the drivers
  require (the HAL binary is unchanged). New: 17 `VV_MOUSEREADW` (struct `ps2nt_mouse` with
  `wheel`; 15 still writes 16 bytes), 18 `VV_KBDCTL(op, arg)` (`PS2NT_KBDCTL_LEDS`: NT LED bits,
  converted to HID order; `PS2NT_KBDCTL_TYPEMATIC`: delay << 16 | rate). Both only set a pending
  request; the next keyboard poll sends `NTB_KBD` with `NTB_KBD_SETLED` / `NTB_KBD_TYPEMATIC`.
- Mouse: the RPC reply's wheel word (stage 5 ignored it) is summed and given by `VV_MOUSEREADW`;
  `MOU|` lines (PS2MOUSELOG=1) have a fourth field: the wheel.
- Block FLUSH (NT SYNCHRONIZE CACHE through ps2disk) on a bridge unit is now an asynchronous
  `NTB_SYNC` of its slot (it was answered at once). Counter `flushes` in `ARC: bridge:`.
- Log text: the GS console text goes as `CON| ` lines into the log queue (not for `fw_diag`,
  which sends its own `DIAG|` line); `br_log` queues and sends at once when no call runs;
  synchronous calls send the queued text first (loader phase); the queue is protected against the
  timer interrupt (interrupts off for the copy). `br_stats` lines also go to the log.
- Diagnostics build: after the read speed lines, a write and read test in a 4 MB scratch file
  `<launcher dir>ps2nt-speed.tmp` (made new by the bridge, `NTB_O_SCRATCH`; never inside the NT
  disk image), first as the disk image goes (raw sectors when the bridge can), then file I/O
  (`NTB_O_NORAW`, only when the first pass was raw); data checked; key bytes that arrive during
  the test are counted; the file is removed (`NTB_CLOSE_REMOVE`).
- Freeze found in PCSX2 (2026-12-25):
  a manual watchdog report (`@wdreport`, as pad START+SELECT) is drawn inside the clock EOI
  vendor call (vv6) with interrupts off for a long time. The next clock compare came in while
  NT was still at IRQL 7: the clock (INTC bit 9) was deferred. NT then returned to IRQL 2 by its
  interrupt exit, which restores the Status saved at entry; IM7 was off in it (a DPC request was
  blocked at IRQL 2 and the carrier had cleared IM7). No carrier entry followed, so the deferred
  clock never came back: report #2 "no clock tick for 2 s", `INTC ... en 0200 def 0200`, `IP7
  pending, IM7 off at IRQL 2`, the watchdog had no repair for it, NT stayed frozen (keys and
  shut down did nothing). The same can happen on the console whenever an ISR at the clock level
  runs longer than one tick (10 ms). Fix (`fw/nt.c` `recheck`): on every timer 1 tick (100 ms,
  firmware-owned, never deferred) deferred sources whose level is above the current IRQL go back
  into the masks. Lines `ARC: NT: deferred INTC x DMAC y given back at IRQL n by the timer 1 tick`
  (first 10, SIO and log file); counter `rechk` at the end of the `STAT|` line.

## Console run 3 (2026-12-25 evening): keyboard starved by the mouse reads; idle-loop IM7 deadlock

Seen on the console (manual watchdog report, GUI-mode setup "Registration" page): NT and the
clock run, the keyboard does not; `kbd 87` keyboard polls in 247 s (NT asks every 20 ms);
the engine holds a mouse call (`bridge kind 4`, age 2 ms); `SIF sent 15404 recv 15402` (1 =
CHANGE_SADDR, which has no reply, + the mouse call in flight); D5 stopped with CIS5 set = that
mouse reply, waiting for the next poll (normal between polls); `logq 2089` never sent; the IOP
watch saw no ntbridge call for 5 s (mouse calls go to the mouse RPC server, not to ntbridge).

Cause: the NT poll DPC (ps2kbd, 20 ms) calls the mouse read first and VV_KBDREAD right after.
The mouse service completed the previous call and started a new mouse call at once; the
keyboard poll then found the engine busy and did nothing (one call at a time). In PCSX2 the
mouse reply is back before the keyboard read; on the console it is not (~0.2 ms SIF round
trip). Keys then came only with block replies (every ntbridge reply carries them): when the
disk was idle, the keyboard was dead, and the queued log text (STAT lines) never went out.
The mouse class is connected only in GUI mode, so text-mode setup was not affected. Stage 6
keeps this structure: nthid's mouse goes through a separate RPC server id (0x500C001, served by
ntbridge) whose reply has no keys, so the fix is still needed.

Turns in the bridge engine after the merge (`fw/bridge.c`, comment at the top):
- a queued block request starts first when the engine is idle; but a keyboard poll or a mouse
  read that was refused (engine busy or a block queued) and has waited 100 ms (`TURN_MS`) goes
  first, once (counters `turns K/M` in the report, `(k/m before a queued block)` in `ARC: bridge:`);
- no mouse read right after a mouse read while a keyboard poll is due (10 ms) or keyboard work
  waits: log text, LEDs, typematic (stage 6), pad flags: mouse and keyboard alternate;
- keyboard poll (LEDs/typematic, else log text, else pad flags, else keys only): engine idle,
  nothing queued, 10 ms since the last poll.
So a block request waits at most one keyboard or mouse round trip; keyboard work and mouse
reads wait at most 100 ms behind block requests; with NT's 20 ms DPC each of mouse and keyboard
gets a call every 40 ms. Keys also come with every block reply.

The watchdog timer tick takes received SIF packets every 100 ms (D5 runs again; before only
when NT was idle for 200 ms). Watchdog event `keyboard polled, no reply 3 s`. Report: engine
state name, op, age, SIF token, ntbridge reply age, done and running counts per kind, turns. The
`STAT|` line ends with `fix N | br kbd S/D mouse S/D blk S/D` (started/done calls).
Test: `PS2STRESS=16` takes each SIF reply only 1 ms after it is first seen (console latency).

EE SIO output under NT is off by default on the console (`PS2SIO=1` turns it on; on in PCSX2).
One VV_SIOWRITE (the HAL's counter dump) took 120 ms with interrupts off on the console
(`sio drop 43660`: the FIFO was full most of the time).

Second defect found while reproducing it (PCSX2, then the console report fits it): **the idle
loop runs with Status.IM7 off**. KiIdleLoop takes its Status value once at boot
(KiSystemBegin 0x122b3c `mfc0 s8` right after `KeLowerIrql(2)`); a carrier entry in those few
instructions finds nothing deliverable at IRQL 2 and clears IM7 in the live Status, so s8 has
no IM7 and every idle pass writes it again. A source deferred while NT is idle (the clock tick
taken at IRQL 7 inside a long clock routine: the HAL's counter dump took 120 ms on the console)
then waits for a carrier entry that never comes: the NT clock stops for good (seen in PCSX2:
`Status a0010c03 ... IRQL 2 ... def 0200`, IP7 pending, EPC KiIdleLoop+0x2c). Fix (`fw/nt.c`
`nt_intr`): IP7 pending with IM7 off while NT's IRQL table has IM7 on counts as a carrier entry
at any 0x200 entry (timer 1 makes one every 100 ms); counter `fix` in the report and the `STAT|`
line. The watchdog also sets IM7 again in that state. Test: `PS2STRESS=32` makes every 200th
clock routine 12 ms long with interrupts on. Result: old build clock dead at the first
idle deferral (t 174 s); new: 18 recoveries, GUI-mode setup goes on. On the console: `fix 13`.

Relation to the stage 6 `recheck` (same file): both stay. `recheck` runs on each timer 1 tick
and gives back deferred sources that the IRQL allows, also when no carrier is pending. The IM7
rule makes the carrier run at any entry (timer 1 included) when IM7 was left off: it also gives
back deferred sources, and delivers APC/DPC requests. On a timer 1 entry `recheck` runs first
(its log line names the sources), then the carrier.

Results (PCSX2):
`PS2STRESS=16` desktop session to NT t 504 s: 50 typed lines exact, wheel works, kbd 7347 and
mouse 6777 calls; the old stage 6 rule under the same stress: kbd 552 and mouse 6503 calls to
t 270 s. `PS2STRESS=32`: clock kept to t 439 s (`rechk 189 fix 191`); with `recheck` only (no IM7
rule) the clock also survives (t 450 s).

## Stage 7: frame buffer modes, new fault counters (2026-12-25)

- Frame buffer: two shadow frame buffer heights, 448 (1:1) and 480 (drawn into the 448-row
  display frame buffer by the upload sprite: UV 640x480 -> XYZ 640x448). `VV_FBINFO` reports the
  current height and `flags = PS2NT_FBF_MODES`; `VV_FBCTL PS2NT_FB_MODE` (arg 448 or 480; other
  values -1) waits for the upload DMA and rebuilds the chain. TEX1 = LCM 1, MMAG 1 (bilinear)
  for 480 rows; `PS2FBFILTER=0` (environment, NVRAM file or PS2NT.CFG) = point sampling. Each
  firmware start sets 448 again. GS memory: display 0-139, Z 140, texture 141-180, CLUT 181,
  report overlay 182-321 (`wd.c` OVL_FBP). The GS output mode is not changed. The global `fb_h`
  (current rows) is read by `iop/tools/live.py` over PINE.
- `STAT| low address faults N (+n), newest: EPC/BadVAddr ...`: TLB load/store exceptions given to
  NT with BadVAddr below 0x10000 (NULL pointer use, user or kernel), counted in `nt_exc_to_nt`
  (ntvec.S, ring of 8), printed with the next STAT line (host log on the console). First use:
  the desk.cpl access violation at 73094fd4 (../drivers/README.md "Stage 7").
- `STAT| not emulated (to NT) N (+n), newest: EPC/instruction/ExcCode ...`: RI/CpU traps that
  r59emu gives to NT (NOTMINE), ring of 8 in `r59emu_stats` (`nm_pc`, `nm_insn`, `nm_cause`).
  On the console this names an instruction that the R5900 does not have and r59emu does not
  emulate.
- `NT| (user) break 7 (divide by zero) at EPC` / `break 6 (overflow)`: compiler checks that
  raise an exception in NT (first 20, SIO and host log).
## Kernel builds: install layout from the HAL (2026-12-25, night)

- `struct ps2nt_install` (common/ps2nt.h): the HAL, which selected the kernel build and checked its patch words, gives the address
  and size of KiGeneralException, the offset of its `mfc0 t7,Cause` (`cause_off`) and the exit sites (`exits[3]`). nt_install
  checks only that word.
- The PCSX2-only user APC stub (`apc_stub_redirect`) runs only when EPC is one of the three
  exit-to-user sites the HAL passes (KiAlternateExit, KiSystemServiceExit, KiInterruptExit teq
  0x3cc); another teq 0x3cc site gets one line `ARC: nt: teq 0x3cc at ... is not an exit site`.
  Off on the console (PRId 0x2e43).
- ARC GetEnvironmentVariable: a `PS2*` name that is not in the environment is looked up in
  PS2NT.CFG (as fw_opt does): `PS2FPFILTER` of ps2disk.

## Video output modes, frame buffer upload, hardware pointer (2026-12-26)

Files: `common/gsvideo.c/.h` (modes, geometry, GS memory map; launcher and firmware),
`launcher/main.c` (`video_select`), `fw/video.c` (firmware side, calibration screen),
`fw/ntdev.c` (upload engine, hardware pointer), `fw/nt.c` (vblank interrupt), `common/gscons.c`
(console layout per mode).

### PS2NT.CFG options

| option | values | default | meaning |
|---|---|---|---|
| `VIDEO` | `480i`, `480p`, `448p`, `720p` | `480i` | GS output. 480i = NTSC interlaced, field mode, 640x448 (as before). 480p = progressive 640x480. 448p = 480p signal, 448 rows in the middle (DISPLAY 16 rows lower, 448 high; the rest is BGCOLOR black). 720p = 1280x720 progressive, 60 Hz; the 640x480 desktop 1:1 in the middle (section "720p output") |
| `VIDEO_CONFIRM` | 0-60 s | 0 | 0: the `VIDEO=` mode is used as it is (since the video16 work). N: a mode other than 480i must be confirmed on the launcher screen within N s (any pad button or key); no answer: back to 480i |
| `VIDEO_X`, `VIDEO_Y` | -160..160, -120..120 | 0 | moves the whole picture (DISPLAY DX by X x VCK per pixel, DY by Y lines; 480i: Y is made even) |
| `VIDEO_W`, `VIDEO_H` | 320-704, 240-rows (720p: 320-1280, 240-720) | full (720p: 640x480) | size of the NT picture; the upload sprite scales the NT frame buffer into it (centred). A 704-wide desktop: 640 = full (section "704x480 desktop"). The text console stays 640x400 1:1 |
| `VIDEO_DESKTOP` | `448`, `480` | auto | rows of the NT desktop (ps2vid DefaultSettings). Auto: 448 for 448p, 480 for 480i and 480p (480i: the old desktop, 640x480 scaled to 448 rows). `VIDEO_DESKTOP=448` in 480i = 640x448 1:1 |
| `VIDEO_UPLOAD` | `full`, `tiles` | `full` | full: the whole frame buffer each period; tiles: only changed 64x16 tiles (CPU compare) |
| `VIDEO_VSYNC` | 1, 0 | 1 | uploads on the GS vblank (INTC VBON); 0 = every 3rd clock tick (old) |
| `VIDEO_RATE` | 60, 30, 20, 15 | 60 | uploads per second at most |
| `VIDEO_HWPOINTER` | 0, 1 | 0 | hardware mouse pointer (GS sprite) through ps2vid's pointer IOCTLs |
| `PS2FBSCAN` | 0, 1 | 0 | tiles: frame buffer read through kseg0 + DHIN (0) or kseg1 (1) |
| `PS2FBFILTER` | 1, 0 | 1 | bilinear filter when the picture is scaled |

### Who sets which GS register

- Sync registers (SMODE1, SMODE2, SRFSH, SYNCH1, SYNCH2, SYNCV): only the Sony kernel, through
  `SetGsCrt` in the launcher (libgraph `graph_set_mode`: GS reset, IMR, `SetGsCrt`). 480i:
  `SetGsCrt(1, 2, 0)` (NTSC, field), as before. 480p and 448p: `SetGsCrt(0, 0x50, 1)`. gsKit uses
  the same call for 480p. Reason: these values are the kernel's
  own tables for the console's BIOS; we do not copy them. After the takeover the firmware never
  writes them, so the signal never changes while the firmware or NT runs. PCSX2 does not let the
  EE read them back (reads after `SetGsCrt` return a constant, seen), so the values are not
  listed here.
- Picture registers (PMODE, DISPFB1/2, DISPLAY1/2, BGCOLOR): `gsvideo_apply`, from the launcher
  (after `SetGsCrt`) and from the firmware (`cons_init`: firmware start, `PS2NT_FB_CONSOLE` = the
  HAL takes the display back, calibration screen). Values and sources:

| register | 480i | 480p | 448p | source |
|---|---|---|---|---|
| DISPLAY DX | 652 | 312 | 312 | libgraph `graph_mode[]` NTSC x 652; 480P x 232 for 720 pixels in 1440 VCK, + 80 to centre 640 pixels (1280 VCK) |
| DISPLAY DY | 50 | 35 | 51 | NTSC y 26: libgraph field mode `(26 - 1) * 2`; 480P y 35; 448p: 35 + 16 |
| MAGH | 3 | 1 | 1 | 2560 / 640 = 4 VCK per pixel; 1280 / 640 = 2 |
| MAGV | 0 | 0 | 0 | |
| DW | 2559 | 1279 | 1279 | 640 x VCK per pixel - 1 |
| DH | 447 | 479 | 447 | rows - 1 |
| DISPFB | FBP 0, FBW 10, PSMCT32, DBX 0, DBY 0 | same | same | libgraph `graph_set_framebuffer_filtered(0, 640, PSM_32, 0, 0)` (it used DBY 1 for circuit 2; now 0) |
| PMODE | 0x8046 | same | same | libgraph `graph_enable_output` without flicker filter: EN2, CRTMD 1, AMOD 1, ALP 0x80 |
| BGCOLOR | 0 | 0 | 0 | |

  The 480i values were compared with a photo of a test card on the console
  (x 652 y 50 magh 3 dw 2560 dh 448). The 480p DX/DY are not measured on the console: the
  calibration screen and `VIDEO_X/Y` correct them.
- GS memory: the page table is in the section "704x480 desktop". A 704-wide desktop changes DX, DW
  and FBW (same section).

### Safe fallback (a wrong mode can give a black screen)

1. The launcher starts in 480i, as before, and prints its lines there.
2. After PS2NT.CFG is read, a mode other than 480i is set only when no pad button and no key is
   held: the launcher prints "VIDEO=480p. No picture? Hold any gamepad button while the console
   starts: 480i.", opens the pad (ntbridge `NTB_PAD`, area `PAD_PHYS`, also used by the firmware
   afterwards), waits up to 2 s for pad data and then looks 1 s more. A held button or key =
   480i (`BI_V_FORCED`, line "a pad button or key is held: 480i (rescue)" on the 480i screen and
   in the log file; firmware `DIAG| video: 480i (PS2NT.CFG asks 480p, button held: forced)`).
3. No confirmation screen and no wait (the test monitor showed 448p and
   480p, so the question only cost 10 s per boot). `VIDEO_CONFIRM=N` brings the old question back:
   frame with corner marks and "Press any button ... to keep this mode", countdown N s; a new pad
   button press or a key = keep (`BI_V_CONFIRMED`); nothing = 480i again (`BI_V_FALLBACK`).
4. Unknown `VIDEO=` value: 480i (`BI_V_BADNAME`). No `VIDEO=` line: 480i.
The firmware reports the result as `DIAG| video: ...` (TV, log file).

### Frame buffer per mode

| VIDEO | display buffer | NT 640x480 | NT 640x448 | auto desktop |
|---|---|---|---|---|
| 480i | 448 rows | scaled to 448 (bilinear) | 1:1 | 480 (as before the video work) |
| 448p | 448 rows | scaled to 448 (bilinear) | 1:1 | 448 |
| 480p | 480 rows | 1:1 | 1:1, rows 16-463 | 480 |

With `VIDEO_W/H` the NT picture is scaled into the smaller area. The text console (gscons) uses
rows `(rows - 400) / 2` .. +400 (24 or 40). The heartbeat bars sit at the NT picture's top left
+ (48, 28); the report overlay at the bottom of the picture area. `PS2NT_FB_MODE` rebuilds the
chain; the black border around a smaller picture is drawn with each upload (4 untextured
sprites, no flicker).

### Upload engine

- Period: `VIDEO_VSYNC=1` makes INTC source 2 (VBON) firmware-owned while the frame buffer mode is
  on (like timer 1: `fb_intc_own` in `nt_intc_want`, taken in `nt_intr` at any IRQL that has
  IM2, never given to NT). Each vblank starts an upload when the DMA is idle (else `skipped`).
  `VIDEO_RATE` caps it. No vblank for 200 ms while NT clock ticks come: back to the clock tick
  (log line). `fb_kick(100)` from timer 1 stays.
- full: one DMA chain: frame buffer (REF of 19,200 qwords) -> PSMT8 texture, CLUT, border, sprite,
  heartbeat/overlay; the CPU only starts the DMA.
- tiles: `fb_scan` compares the frame buffer (read through kseg0, each 64-byte line then
  invalidated with DHIN 0x1a so no frame buffer line stays in the D cache; NT writes it
  uncached) with the shadow copy at FB_PHYS+0x50000 (kseg0), line by line, 10 lines per pixel
  row unrolled (no short loops: BPE=0). A changed line is copied into the shadow and written back
  (DHWBIN 0x18). sync.l around every CACHE op. Dirty tiles (64x16) per tile row -> runs; a run =
  one IMAGE transfer with 16 REF tags (one per pixel row), whole rows merged; more than 200 dirty
  tiles = one whole transfer. The data come from the shadow: NT can change the frame buffer while
  the DMA runs, the shadow cannot. No dirty tile: only the tail (CLUT, sprite, bars) goes. Idle
  for 30 periods: every 2nd vblank until the next change. Shadow invalid (FB_ON, FB_MODE,
  FB_CLEAR): full copy and full upload.
- Statistics: `fb_stat` (uploads, skipped, vblanks, full/partial/idle, tiles, scan cycles, DMA
  start cycles, picture rectangle, pointer); line `ARC: fb: N uploads ...` every 1024 uploads and
  at `PS2NT_FB_CONSOLE`.
- PCSX2 test hook `fb_test` (only with PRId 0x2e20): `iop/tools/live.py @fbcheck` writes 1, the
  next vblank holds NT (interrupts off) and uploads on each vblank, sets 3 after 3 uploads, waits
  for 0 (at most 1.2 s), so the GS output can be compared with a frame buffer that does not change.

### Hardware pointer (`VIDEO_HWPOINTER=1`, off by default)

`VV_FBINFO` flag `PS2NT_FBF_HWPTR`; ops `PS2NT_FB_PTRSHAPE` (5: 32x32 AND and XOR masks) and
`PS2NT_FB_PTRPOS` (6: x | y << 16, `PS2NT_PTR_HIDE`). The shape becomes a 32x32 PSMCT32 texture
(alpha 0x80 black/white, 0x40 invert, 0 transparent) sent with the next upload; the pointer is
drawn after the picture in two passes: alpha test EQUAL 0x80, then EQUAL 0x40 with blending
(Cs - Cd) x FIX 0x80 = invert. XYOFFSET 1024 during the passes (pointer partly off the picture).
Scaled pictures scale the pointer position and size. A pointer move sets the tiles rate back to
every vblank. The frame buffer has no pointer then, so a moving pointer makes no dirty tile.
The CPU writes the texture through kseg0 (cached); `ptr_flush` writes each 64-byte line back
(DHWBIN) before the shape is marked for upload, as the DMA reads memory, not the D cache.
Each new shape (the first 12) goes to the log once as `PTR|` lines: `.` screen, `#` black, `o`
white, `^` inverted screen; `N lines cached` = lines whose memory copy was old before the
write-back (fb_stat `ptr_cached` keeps the total).

### Diagnostics build (`ps2arc-diag.elf`)

- `fb bench`: Count cycles of the compare of 640x480 (kseg0+DHIN and kseg1), of compare+copy of
  all lines, of the DMA of the whole texture and of a 4-tile partial chain. Line in the log file.
- Video calibration screen after the speed tests (up to 120 s without input): white frame and
  corner squares at the NT picture area, the five PS2NT.CFG lines with the current values.
  Pad: d-pad moves (X/Y, live through DISPLAY), L1/R1 width -/+8, L2/R2 height -/+2, triangle
  = start values, START = done. Keyboard: arrows, Home/End, PgUp/PgDn, R, Enter or Esc. The final
  values also go to the log file (`DIAG| video calibration: VIDEO=... VIDEO_X=...`).

### Order in the launcher

Mode B wait screen (480i; PS2NT.CFG with the VIDEO lines is on the stick,
so it cannot come later), then log file and bridge slots, then `video_select`: pad open + up to
2 s for pad data, held button/key check, mode switch, confirmation screen. In Mode B all IOP
modules (nthid, sio2man, padman, ntbridge) are loaded before the wait, so the pad and the USB
keyboard are there when the question comes. In Mode A (IOP not reset) the keyboard can still be
enumerating; a held key is then not seen, but the mode still needs the confirmation.
Held key, seen in PCSX2 (Mode B, Ctrl held from the start): NOT taken as
"held": the launcher drops the key bytes that come with the replies of its other bridge calls
(wait screen, slot opens), and a modifier key gives one make code only (nthid repeats only
non-modifier keys). A held letter key keeps sending make codes (typematic) and is seen. The
gamepad check reads the pad area directly and is not affected. Fix for later: keep the key
state from every `br_call` reply in the launcher.

## Input polls with the mouse state (2026-12-26)

Before: one bridge call per NT poll (ps2kbd DPC every 20 ms), a reply collected only at the next
firmware call from NT, keyboard and mouse calls alternating: 21.6-23.9 pointer packets per
emulated second in PCSX2, 14-22 mouse calls per second on the console.

Now (`fw/bridge.c`, ntbridge protocol 3, `../iop/ntbridge/ntbridge.h`):
- every input poll (`NTB_KBD`, and `NTB_LOG`/`NTB_PAD` when the poll carries those) sets
  `NTB_RQ_MOUSE`; the reply data is `struct ntb_mouse` (nthid motion, wheel, buttons), given to
  `mouse_usb_report`. No separate ps2mouse calls, no keyboard/mouse alternation.
- `br_input_tick` runs on the GS vblank (`nt_intr`, 60 Hz while the frame buffer upload owns
  VBON) and on timer 1 (10 Hz, `br_tick` while NT is not idle): it collects a finished input poll
  (and a block call whose buffer is mapped, as `br_tick` does), then starts the queued block
  request (buffer mapped) or the next input poll. Never during a VV call (those run with
  interrupts off), so the engine is not entered twice.
- an input poll is due 8 ms (`INPUT_MS`) after the last one.
- fairness: a queued block request goes first, except when an input poll was refused and its last
  poll is older than `TURN_MS` (now 50 ms, was 100): that poll goes first, once. A new block
  request that finds an input poll running waits for it up to `PS2BRSPIN` ms (default 2) and then
  starts at once (before: queued until ps2disk's next timer poll).
- `PS2BRINPUT=0` in the NVRAM file (read by `br_configure` before PS2NT.CFG is
  loaded, as `PS2BRSPIN`; a PS2NT.CFG line is not seen): the old behaviour (separate mouse reads, NT-driven only).
  An ntbridge older than protocol 3 gives the same.
- ps2kbd polls every 10 ms (`POLL_MS`, was 20); `SampleRate` = 100.
- statistics: `ARC: bridge: input: ...` (replies with mouse state, with motion, interrupt-path polls
  and collections, block requests that waited for an input poll); `ARC: mouse: ... USB reports
  with motion`.

Measured in PCSX2 (live.py `@rate 20`: about 350 host
moves per emulated second; packets = `MOU|` lines per emulated second, from the vblank count):

| build | idle desktop | during xcopy of system32 | idle, PS2STRESS=16 | xcopy, PS2STRESS=16 |
|---|---|---|---|---|
| merged, before this change (ps2kbd 20 ms) | 23.7, 23.8 | 45.3, 31.6 | 13.6 | 20.4, 20.1 |
| new firmware, ps2kbd 20 ms | 45.2 | 44.8, 45.5 | - | - |
| new firmware, ps2kbd 10 ms (final) | 54.3, 55.4 | 55.0, 55.2 | 54.4, 54.3 | 52.4, 53.6 |

With the final build NT makes 100 input polls per second (`br kbd` 3000 per 30 s STAT window);
about 55 of them find motion. My reading: the limit is now the USB mouse report rate in PCSX2
(nthid: interrupt endpoint, 10 ms interval). Disk throughput during the copy did not change:
3,927 block calls in 26.4 s before, 3,930 in 26.8 s after (about 147 per second).
Old firmware + this ntbridge: the flag is never sent, replies as before (code path; the merged
firmware with protocol 2 behaviour = `PS2BRINPUT=0`).

## Pointer fix, heartbeat off by default, GS black at the end (2026-12-26)

- Hardware pointer glitch on the console (logon screen only): one row of the arrow showed the
  background, with 3 inverted (pink on teal) pixels right of the arrow. Cause: `ptr_tex` was
  written through the D cache and never written back; the DMA sends memory to the GS. A line
  that was still dirty in the cache at the next upload reached the GS with the old shape's
  pixels. The photo matches one 64-byte line exactly: row 8, pixels 0-15, holding the I-beam's
  row 8 (transparent 0-11, inverted 12-14, transparent 15) inside the arrow. At the logon
  dialog the pointer changes between the I-beam (password box) and the arrow while the system
  is idle, so the line can stay in the cache. Fix: `ptr_flush` (see "Hardware pointer"). PCSX2
  does not show the fault: without EE cache emulation memory is always current, and with
  `EnableEECache=true` NT stops at smss (`c000021a`, status `c0000034`) before the logon screen.
- `PS2HEART` default 0 (bars off). `PS2HEART=1` shows them. The watchdog and the START+SELECT
  report do not change.
- `ntdev_gs_black`: uploads off, then GS memory pages 0-509 black (one sprite). Called by
  `ntdev_quiesce` (ARC Restart/Reboot: NT restart) and by `fw_halt_black` (ARC Halt, PowerDown,
  EnterInteractiveMode, and the HAL's `HalReturnToFirmware` halt) when the NT picture is on;
  `fw_halt_black` then starts the text console again, so the halt message is on a black screen.
  A halt for an error (panic, HAL fault, load failure) and a halt while the loader's text is on
  the screen keep the picture. NT's "It is now safe to turn off your computer"
  does not call the firmware, and the console's reset button does not reach it either: there the
  GS keeps the last picture.

## Stage 8: network adapter for NT (fw/net.c)

Vendor vector entries 19-23 (`VV_NETINFO`, `VV_NETSEND`, `VV_NETRECV`, `VV_NETCTL`,
`VV_NETSTATS`, `VV_TOTAL` 24; thunks `vv_19`..`vv_23` in start.S, C side `arc_vv_19..23` in nt.c
-> `net_vv_*` in net.c). Table in ../drivers/README.md "Stage 8".

- Bridge ops (../iop/ntbridge/ntbridge.h, protocol 4): `NTB_NETINFO` 14 (MAC, link, ntnet and
  smap counters, IOP free memory), `NTB_NETIO` 15 (transmit records out, receive records back in
  the same call), `NTB_NETCTL` 16 (filter, multicast list, reset). Records: ../iop/ntnet/ntnet.h.
  `net_init` calls NETINFO only when the ping reported protocol 4 or more; with an older
  ntbridge the log says `ARC: net: no network for NT (ntbridge protocol 3: older IOP module)`.
- Queues here: transmit 16 KB, receive 16 KB (the firmware image + bss must stay below the stack
  at 0x81fe0000; the receive queue was 32 KB until the sound merge, which needed the room; the
  console logs showed windows of 4-8 KB only).
- Engine (bridge.c kind `K_NET`, one call at a time like the others): a NETIO call starts when
  NT sends a frame and the engine is free (`eng_free()`: no call runs and no given-up call waits
  for its late reply), when the miniport polls (`VV_NETRECV`, every 10 ms) and the last call is
  8 ms old, when an input poll is due (protocol 5), or at once while the IOP reported more frames. A call refused because a block
  request was queued gets a turn before it after TURN_MS (50 ms, as keyboard and mouse; counter
  `turns`); the vblank/timer 1 path does not start the queued block request while that turn is
  due. NETINFO every 2 s when idle (statistics, link). Times use the 64-bit time base
  (`fw_now64`).
- Protocol 5 (2026-12-26, net-tune): every receive call (`NTB_NETIO`) also carries the input
  poll (`NTB_RQ_MOUSE`: the mouse state follows the receive area in the reply, keys come in
  every reply), and a due input poll is sent as a receive call when one is due
  (`net_input_turn`, also from the vblank / timer 1 path). One call per 10 ms serves the
  keyboard, the mouse and the network, so a network call can no longer take the place of an
  input poll. A refused input poll goes before a queued block request after `INPUT_TURN_MS`
  (20 ms; was the 50 ms `TURN_MS`). A new block request also waits (up to `PS2BRSPIN` ms) for a
  running receive call that carries an input poll. Receive polls every 8 ms (`POLL_MS`, as
  `INPUT_MS`). See "Input polls and the network" below.
- A finished net call is collected by the next bridge call of NT or by the vblank/timer 1 path
  (`br_input_tick`, also `br_tick` when NT is idle): `net_done` only touches net.c's queues,
  which the vendor vector calls change with interrupts off. The interrupt path can also start a
  receive call (as an input poll); it never runs inside a vendor vector call.
- Receive window per call: 4 KB when quiet, doubled while replies are more than half full, up to
  14 KB (the reply is one SIF DMA of the asked size, so a small window keeps idle polls short).
- While frames come (`active`: the last reply had frames or the IOP has more), `VV_NETRECV` waits
  up to `PS2NETSPIN` ms (default 2) for the call it started, servicing the bridge (interrupts
  off, as the block path's 2 ms spin), so the miniport indicates them in the same tick.
- A call the bridge gives up (no reply) is noticed (`lost_check`): its transmit frames stay
  queued and go again; counter `calls_lost`.
- Lines: `ARC: net: adapter MAC, link, speed, IOP free` at boot; `ARC: net: no network for NT
  (...)` in Mode A / NET=0; with every STAT line (`PS2STATS=30`):
  `STAT| net tx N full N rx N short N | calls N err N lost N turns N spins N max N us win N |
  iop rx N drop full N filter N alloc N tx N closed N | smap drop rx N nobuf N tx N | now: calls
  N max N us, spin replies N avg N max N us`. Totals since NT started the network, IOP numbers
  since the IOP modules loaded; the part after `now:` is for this STAT window only.
  `max` = start to collection of a call (the reply waits until the next bridge call of NT or the
  next vblank: up to one 10 ms tick, so about 10 ms is normal); `spin replies` = calls whose
  reply came while `VV_NETRECV` waited for it (the real round trip). `closed` = frames that came
  before NT set a receive filter (not taken; also counted by smap as `nobuf`); `alloc` = frames
  over 2048 bytes; `filter` = frames NT did not ask for; `smap drop rx` = smap's own drops (bad
  frames, overruns).
- `STAT| inp polls N (net N) gap max N ms, >15 ms N | reads N stale N age avg N max N ms |
  waited for blk N net N queue N` (every STAT window, with the USB mouse state in input polls):
  input polls that came back (of them receive calls), the longest time between two, how many
  gaps were over 15 ms; NT mouse reads (ps2kbd DPC, 100/s) and how many found no new poll
  since the read before (`stale`: the pointer does not move in that 10 ms); age of the mouse
  data at the read; why due polls had to wait (a block call or a network call running, a block
  request queued).
- Diagnostics (ps2arc-diag.elf): one line `network: MAC ..., link ..., IOP free ...`; then a DHCP
  discover (offer shown: address, mask, router, DNS, server) and an ARP request (sender 0.0.0.0)
  for the gateway (`PS2NETGW=a.b.c.d` in PS2NT.CFG, else the router of the offer); the result
  line `NET: frames flow; link ...; frames out N in N; ...`. On the TV and in the log file.
- CD-ROM 2 (PS2 Tools): `CDROM2=` in PS2NT.CFG -> bridge slot 5 (launcher) -> firmware unit 3,
  ARC path `scsi(0)cdrom(3)fdisk(0)` (cfg.c, ntdev.c) -> ps2disk target 3 (no ps2disk change: it
  already scans 4 targets). NT gives it the next CD-ROM letter (F: on the stage 5 disk: C: system
  partition, D: NT, E: setup CD).

Interrupt-driven later (not built): the IOP would send an unsolicited sifcmd packet when the
receive ring goes non-empty; on the EE that ends in DMA channel 5 (SIF0) completing, which today
is polled. Needed: (1) the firmware's interrupt entry for the DMAC channel 5 completion given to
NT as a device interrupt (PS2NT_VEC_DMAC + 5, with an IRQL, like the clock), with the SIF layer
taking the packet in that interrupt instead of in polls; (2) the HAL's HalGetInterruptVector for
that vector; (3) the miniport registering it (NdisMRegisterInterrupt, ISR + HandleInterrupt) and
indicating from HandleInterrupt. Receive latency would drop from up to 10 ms to the SIF round
trip.

## Input polls and the network (net-tune, 2026-12-26)

Console log of the first network run (net1, 2026-12-26): the pointer lagged right after the
logon, then was normal. In the logon windows the bridge made only 15-21 keyboard/mouse polls per
second (`br kbd` +460..647 per 30 s), against 32-97 per second in the same phase of a boot
without the network. 1000 ms / `TURN_MS` 50 = 20: the cap of the turn rule.

Cause: one bridge call at a time, and nothing starts a waiting call when the running one ends;
calls start only from NT's firmware calls and from the vblank / timer 1 path. With the disk busy
(logon: profile, shell) a block request is queued most of the time; a free gap went to the
network call (the miniport's 10 ms poll finds the engine free first) and the input poll then
found a block request queued, so it had to wait for its 50 ms turn. Without the network the
input poll got those gaps. No vendor vector call over 10 ms in the log (`long 2`, both at boot):
no interrupts-off stall. The `max` of about 10 ms in `STAT| net` is the time until a reply is
collected (next NT call or vblank), not the IOP time.

Fix (protocol 5): the input poll rides on the receive call (see the network engine list above),
input polls get their turn before a queued block request after 20 ms, a block request also waits
for a running receive call that carries an input poll.

PCSX2, network-installed Workstation pendrive image, Mode B, `PS2STATS=10` (per 10 s of NT time;
NT reads the mouse 1000 times; `stale` = reads with no new poll since the read before):

| phase | before (protocol 4) | after (protocol 5) | NET=0 |
|---|---|---|---|
| logon disk burst (3 windows) | polls 398, 257, 397; stale 617, 745, 623; age avg 21-26 ms, max 84 ms | polls 806-826, 846-858, 950-1000; stale 239-242, 180-205, 107-140; age avg 9-11 ms, max 30-49 ms | polls 870, 928, 883; stale 214, 157, 183 |
| desktop, network idle | polls 587-640; stale 383-436 | polls 985-1005; stale 101-118 | polls 999-1001; stale 98-102 |
| ftp download (TCP) | polls 604-619; stale 400-419 | polls 1169-1212; stale 136-152 | - |

Download speed did not change: 578-580 frames received per 10 s before, 576-584 after (one 4 MB
ftp transfer: 31.6 KB/s wall clock, PCSX2 speed). The logon disk work ended one window earlier
with the fix (block calls 647 in one window against 534). In PCSX2 10 % of the reads are stale
even without the network (the poll reply comes back after the read that follows its start).

## Bridge turns: disk, input, network, sound (`fw/bridge.c`, 2026-12-26)

One bridge call runs at a time. Its users: block requests (disk, CD-ROM), network calls
(`fw/net.c`), sound calls (`fw/snd.c`, `../drivers/ps2snd/README.md`) and keyboard polls.

With the input push (default, ntbridge protocol 6, see "Input push" below) keys and mouse do not
use the call channel at all: the IOP writes them into EE memory by SIF DMA, so a long block call
does not delay them. Keyboard polls are left only for LEDs, typematic, pad flags and log text, and
once a second as a sign of life. Then the rules are:

- When the engine is free and no block request is queued, any call starts at once.
- A queued block request goes first, except when a call that it pushed back has waited long
  enough: a network call or a normal sound call after 50 ms (`TURN_MS`), a keyboard poll after
  20 ms (`INPUT_TURN_MS`). Each of them gets one turn, then the block request goes.
- An urgent sound call (the IOP sound ring is below half) does not wait for a queued block
  request. If the engine is busy, it holds back the next block request for up to 20 ms
  (`SND_HOLD_MS`), so that NT's next 10 ms sound tick finds the engine free. A keyboard poll may
  still run during the hold.
- Spins with interrupts off: an urgent sound call waits up to 2 ms (`PS2BRSPIN`) for a running
  keyboard poll or network call (NT's network and sound timers tick together, so without this
  wait the receive call of the same tick refused the sound call at every tick: 564 underruns in a
  PCSX2 test); a new block request waits up to 2 ms for a running keyboard poll; `VV_NETRECV`
  waits up to 2 ms (`PS2NETSPIN`) for its own receive call. Nothing spins for a block call.

So a block request is delayed by at most one network or sound turn per 50 ms and 20 ms per urgent
sound hold; sound is delayed by at most one running call, a block call included: the sound queued on the
IOP (up to `PS2SNDMS` ms, at most 48 KB) must outlast it, else the sound has a gap (PCSX2 with
`PS2BLKDELAY=100-600,3`: underruns after 136-740 ms without a sound call); input is not delayed
by any call.

Without the push (`PS2BRPUSH=0`, or an older ntbridge: the protocol 5 polls) the input poll is a
call too, and these rules are added: an input poll (also a network receive call, which carries the
mouse state) is due every 8 ms; a refused one goes before a queued block request after 20 ms; the
2 ms spin of a new block request also waits for a running receive call that carries the input
poll; input polls run during a sound hold. Input is then delayed by a sound
call by about 1 ms and by a block call for as long as that call runs (tens of ms, up to ~600 ms
on a slow USB stick: the reason for the push).

## 720p output (2026-12-26)

`VIDEO=720p` in PS2NT.CFG: 1280x720 progressive, 60 Hz. Same safety net as 480p: the launcher
starts in 480i, a held pad button or key keeps 480i, the confirmation screen waits
`VIDEO_CONFIRM` seconds (10) for a button or key, no answer = back to 480i. Only the ELFs
change: the NT drivers and the HAL see the same 640x480 8 bpp frame buffer as before.

### Mode values (from the sources, not measured)

| item | value | source |
|---|---|---|
| SetGsCrt | `(0, 0x52, 1)`: not interlaced, mode 0x52, frame | libgraph `graph_set_mode(GRAPH_MODE_NONINTERLACED, GRAPH_MODE_HDTV_720P, GRAPH_MODE_FRAME, ...)`: `graph_mode[5].mode` = 0x52 (read from `libgraph.a` and from the launcher code); gsKit `GS_MODE_DTV_720P` = 0x52 |
| DISPLAY DX, DY | 306, 24 | gsKit `gsKit_init_screen` for 0x52 (StartX 306, StartY 24; read from the code of `libgskit.a`). PCSX2 takes 302, 24 as the start of the visible area (`VideoModeOffsets`); libgraph's table has 420, 40 |
| MAGH, DW, DH | 0, 1279, 719 | gsKit: DW 1280 VCK for 1280 pixels = 1 VCK per pixel; libgraph: width 1280 |
| DISPFB | FBP 0, FBW 20, PSMCT16 | this design (below) |
| PMODE | 0x8046 | as the other modes (gsKit writes the same value) |

`VIDEO_X` moves the picture by 1 pixel (1 VCK), `VIDEO_Y` by 1 line. 1080i (mode 0x51) is not
done: it needs a field-mode frame buffer of 1920 wide, gsKit writes SMODE2 by hand after
`SetGsCrt` for it, and a 640x480 desktop would need a horizontal MAGH of 3 or a 1920-wide buffer
(no room in 4 MB with the overlay). 720p gives the same "bigger desktop" path with less risk.

### Screen layout in 720p

- Display frame buffer 1280x720 PSMCT16 (5 bits per colour). The GS writes the 32-bit colours of
  the CLUT and of the console into it (top 5 bits of each colour: white 0xff shows as 0xf8).
- NT desktop: 640x480 1:1 in the middle (picture area 320,120 - 960,600), black around it. A
  640x448 desktop (`VIDEO_DESKTOP=448`) is 1:1 at 320,136. `VIDEO_W`/`VIDEO_H` scale it
  (centred): e.g. `VIDEO_W=960 VIDEO_H=720` = 1.5 times, full height, 4:3. A picture area taller
  than 480 rows scales the rows by `VIDEO_H / 480`. There is no integer scale above 1 that fits
  (2 times = 1280x960). Bilinear filter when scaled (`PS2FBFILTER=0`: point sampling).
- Text console (firmware, OS loader, text-mode setup, blue screen): 640x400 1:1 in the middle
  (text at 320,160 - 960,560), the same pixels as in 480p, so it is as sharp as in 480p but
  smaller on the screen. Not pixel-doubled: 2 times 400 rows does not fit in 720, and 1.5 times
  makes uneven glyphs.
- Report overlay (watchdog, START+SELECT): 640 wide, centred on the NT picture, at its bottom.
- Heartbeat bars and the hardware pointer: at the NT picture, as in the other modes.
- Launcher confirmation screen and diag calibration screen: white frame and the four corner
  squares (red, green, blue, yellow) at the edges of the whole 1280x720 picture, a cyan line
  around the NT picture area, the text in the middle.

### Upload timing in 720p (not measured)

The upload starts on the GS vblank, as in the other modes. The 720p vertical blank is short
(30 lines of 22.2 us = about 0.67 ms), but the 640x480 picture starts at line 120 of the
picture, about 2.7 ms after the blank. One upload (texture DMA 0.38 ms on the console in 480p,
the same 307,200 bytes here, plus the sprites: 640x480 textured and about 614,000 black border
pixels) should end before the scan reaches line 120, so no tear is expected. With
`VIDEO_H=720` (picture from line 0) a tear at the top is possible. Only the console can show it.

### Calibration screen in 720p (`ps2arc-diag.elf`)

- d-pad / arrows: `VIDEO_X`/`VIDEO_Y` (whole picture, 1 pixel / 1 line per step). Make the white
  frame and the corner squares visible; if the monitor cuts the edges, `VIDEO_X/Y` cannot make
  the picture smaller (the GS output stays 1280x720), only move it.
- L1/R1 (Home/End): `VIDEO_W` -/+16; L2/R2 (PgDn/PgUp): `VIDEO_H` -/+12 (same 4:3 steps). This
  is the NT picture area (cyan line), not the output size. Triangle / R: start values.
- The last values go to the log file: `DIAG| video calibration: VIDEO=720p VIDEO_X=... `.

### GS memory (4 MB = 512 pages of 8 KB)

Layout per mode (page numbers in `gsvgeo.gsm_*`, printed as `ARC: video: GS pages: ...`):

| area | 480i / 480p / 448p | 720p |
|---|---|---|
| display frame buffer | 0-149: PSMCT32 640x480 (1,228,800 B) | 0-239: PSMCT16 1280x720 (1,966,080 B; pixels 1,843,200 B) |
| Z buffer (masked, never read or written) | 150 | 240 |
| NT picture texture, PSMT8 640x480 | 151-190 (327,680 B) | 241-280 |
| CLUT, 256 x 32 bit | 191 (8 KB; 1 KB used) | 281 |
| report overlay, PSMCT32 640x480 | 192-341 (1,228,800 B) | 282-431 |
| pointer texture, PSMCT32 32x32 | 342 (8 KB; 4 KB used) | 432 |
| used / free | 343 pages (2,809,856 B) / 169 pages (1,384,448 B) | 433 pages (3,547,136 B) / 79 pages (647,168 B) |

Why PSMCT16 for 720p: a PSMCT32 1280x720 buffer takes 460 pages (64x32 pixels per page, 23
page rows); with the texture, CLUT and pointer that is 502 pages, and the 150-page overlay does
not fit. Every later desktop size also needs the room. Cost: 5 bits per colour on the screen.

Planning for bigger desktops / 16-bit colour in 720p (pages of the texture that holds the NT
frame buffer; fixed parts: display 240 + CLUT 1 + pointer 1 = 242; overlay 150 as now; Z can
share any page):

| NT desktop | texture format | texture pages | total with overlay 150 | fits in 512? |
|---|---|---|---|---|
| 640x480 8 bpp (now) | PSMT8 (128x64 per page) | 40 | 432 (+Z 433) | yes, 79 free |
| 640x480 16 bpp | PSMCT16 (64x64) | 80 | 472 | yes |
| 800x600 8 bpp | PSMT8, 896 wide | 70 | 462 | yes |
| 800x600 16 bpp | PSMCT16, 832 wide | 130 | 522 | no: overlay as PSMCT16 (80 pages) -> 452 |
| 1280x720 8 bpp | PSMT8 | 120 | 512 | just (no free page); overlay as PSMCT16 -> 442 |
| 1280x720 16 bpp | PSMCT16 | 240 | 632 | no texture: NT draws in the GS PSMCT16 order (A1 B5 G5 R5) and the upload goes straight into the display buffer -> 242 + overlay |

Notes for those steps: 1280x720 fills the whole output (no black border), so `VIDEO_X/Y` and the
monitor's overscan matter again; 800x600 fits 1:1 inside 720 rows. The NT frame buffer in EE
memory (`FB_PHYS`, 1 MB reserved, tiles shadow at +0x50000) must grow for 800x600x16 (960,000 B)
and 1280x720 (921,600 B at 8 bpp, 1,843,200 B at 16 bpp). Upload time: the whole 640x480x8
texture DMA took 0.38 ms on the console (307,200 B); 1,843,200 B is about 2.3 ms per frame.
A 32-bit display buffer in 720p (better colours) leaves room only for 640x480 8 bpp without the
overlay.

### PCSX2 notes

- The software renderer (`Renderer = 13`, all `data-patched-*` modes) shows a frame buffer wider
  than 1024 pixels wrongly: `GSRendererSW::GetOutput` copies the display into a buffer with a
  fixed row pitch of 1024 x 4 bytes, so pixels 1024-1279 of each row overwrite the next row.
  The picture is then torn (corner squares at x - 1024, lines repeated). The GS memory is right.
  For 720p runs use the OpenGL renderer (`Renderer = 12`; under Xvfb it is Mesa llvmpipe), e.g.
  a copy of `data-patched-gui` with that line changed. `@fbcheck` (iop/tools/live.py) takes the
  picture position from `fb_stat` and compares the top 5 bits of each colour when the GS picture
  is wider than 640.
- The PCSX2 screenshot key (Pause) also reaches the guest as a USB key: a `@gsshot` during the
  confirmation screen answers it.

## Input push (2026-12-26)

Console: at logon and during heavy disk work (unzip) the
pointer and the keys stopped. `STAT| inp`: 765-1986 polls per 30 s instead of ~3000, age avg
47-78 ms, max 509-603 ms, `waited for blk` 2068-3858. Cause: the disk is a file on the USB stick;
one block call holds the only RPC channel for tens of ms, sometimes ~600 ms, and an input poll
can only run between two calls. PCSX2 did not show it (its USB disk answers at once).

### Design

The IOP pushes the input; the firmware does not ask for it.
- ntbridge protocol 6, op `NTB_INPUT` (17): the firmware gives the IOP the physical address of
  `inp_area` (a `struct ntb_inp`, 448 bytes, 64-byte aligned, in firmware .bss) and a token.
- A thread of ntbridge.irx (`pusher`, priority 0x26: under usbd's threads 0x1e/0x24, over the
  RPC server 0x28) wakes every 4 ms (`NTB_INP_US`), takes the key bytes and the mouse motion from
  nthid, and when something changed (or 20 ms passed: heartbeat, `NTB_INP_BEAT_US`) writes the
  whole area by `sceSifSetDma` with attribute 0. The block call can take as long as it wants: the
  RPC server thread sleeps in usbmass, the pusher runs.
- Area contents: `seq` (first word), magic, token, `key_head` (key bytes so far; ring of 256
  bytes, byte n at `keys[n % 256]`), mouse sums `mx my mwheel` (the firmware takes the difference
  to the last push it took: no acknowledgement is needed), buttons, keyboard flags, IOP counters,
  the key ring, `seq_end` (last word).
- Firmware (`inp_take` in fw/bridge.c): reads the area only through kseg1 (the DMA writes memory,
  not the D cache: same lesson as ptr_tex; the area is written back and invalidated once before
  the IOP gets its address, then never touched through kseg0). It reads `seq_end`, then the
  header and the new key bytes, then `seq`; equal = a whole push (the DMA writes in address
  order). Else it tries again (up to 4 times) or waits for the next call (`torn` counter). New key
  bytes go into the old key queue (kq), new motion into mouse.c (`mouse_usb_report`). If the
  firmware falls more than 256 key bytes behind, the oldest are lost (`keys lost` counter).
- `inp_take` runs in every keyboard read (`br_kbd_byte`: ARC console, setup text mode, NT's
  keyboard VV call), every mouse read (`VV_MOUSEREAD`), the vblank and timer 1 path
  (`br_input_tick`) and the watchdog tick (`br_tick`). It calls `sif_service` first: that starts
  the receive channel (DMA 5) again when an RPC reply packet stopped it.
- What stays on RPC: LEDs, typematic, pad flags (analog mode) and the log text, sent with a
  keyboard poll when there is such work (8 ms rule) and else at least every second (`KEEP_MS`),
  so the IOP still sees calls (its "EE: no call for 5 s" watch). These polls carry no mouse state
  and get no key bytes while the push is on (the IOP gives none). The gamepad was already pushed
  by padman (`PAD_PHYS`).
- Fallback: an IOP that reports protocol < 6, or `PS2BRPUSH=0` in PS2NT.CFG / the NVRAM file:
  the polls of protocol 5 as before. Before a restart the firmware switches the push off
  (`br_push_off`); the token makes a late push of an older firmware run harmless.

### How pushes and RPC replies share SIF0

- On the IOP all SIF0 (IOP to EE) transfers go through sifman's one DMA queue (`sceSifSetDma`
  turns interrupts off inside; we also call it with interrupts off, as padman does). A push and
  an RPC reply of the server thread are queued one after the other; they never mix.
- On the EE, DMA 5 runs in chain mode with TIE: it stops only after a tag with the IRQ bit. RPC
  end packets have it; pushes (attribute 0: CNT tag, no IRQ) do not, like padman's transfers. So
  a push lands while the channel runs and does not stop it.
- After a reply packet the channel stays stopped until the firmware's next `sif_service`. A push
  queued in that time waits in the IOP queue; the pusher sees it still busy (`sceSifDmaStat` >= 0),
  counts `busy`, does not touch the source buffer and sends the newest state when it has left.
  With `inp_take` in every NT call and every vblank that wait is a few ms (PCSX2: wait max 8-16 ms).
- A big reply (64 KB of a block read) delays a push by its transfer time (a few ms on the
  console, `spin replies` avg ~250 us for net replies of up to 30 KB).

### Test option and measurements

`PS2BLKDELAY=MIN[-MAX][,N]` (PS2NT.CFG or NVRAM file; op `NTB_TESTDELAY` 18): every Nth block
call (READ, WRITE, SYNC) that NT makes waits MIN..MAX ms (random) on the IOP before the device
access, like a slow USB stick. Firmware line `bridge: TEST: block calls from NT wait ...`, IOP
line `ntbridge: test delay of block calls from NT: ...`.

PCSX2 (patched), installed Workstation images, `PS2BLKDELAY=100-600,3`, `PS2STATS=10` (10 s
windows), same ELF, push on or `PS2BRPUSH=0`:

| phase | polls (PS2BRPUSH=0) | push |
|---|---|---|
| logon and desktop start, per 10 s window | polls 30-94, stale 912-971 of 1000 reads, age avg 180-224 ms, max 579-623 ms, waited for blk 1804-1940 | age avg 5-6 ms, max 19-20 ms, gap between pushes max 29-33 ms, 0 reads older than 40 ms |
| mouse moved for 20 s during the logon disk work (`@rate`) | 2.8 / 3.1 mouse packets to NT per emulated second | 54.4 / 54.3 packets per emulated second |
| idle desktop, no delay (q1) | (protocol 5 numbers: age avg 9, max 13-20 ms) | age avg 6 ms, max 19-20 ms |

PCSX2 runs about 0.2x real time under load here, so the HID reports in emulated time come fast;
packets per emulated second are limited by NT's 10 ms poll (100/s at most).

### Counters on the console (`STAT| inp push ...`, every PS2STATS seconds)

`STAT| inp push seen N gap max N ms, >40 ms N | reads N age avg N max N ms, >40 ms N | torn N keys
lost N | IOP pushes N gap max N ms, busy N wait max N ms, fail N | HID reports N motion N gap max
N ms, 30-1000 ms N`
- `seen`, `gap max`, `>40 ms`: new pushes the firmware took, the longest time between two, how
  many gaps were over 40 ms (heartbeat 20 ms + NT poll 10 ms). Bridge or EE side stalls show here.
- `reads`, `age`: NT's mouse reads (100/s) and the time since the newest push at each read; `>40
  ms`: reads with older data. This is what the user feels.
- `torn`: reads that met a push while it landed (harmless, read again); `keys lost`: key bytes
  overwritten in the 256-byte ring before the firmware took them (should be 0).
- `IOP pushes`, `gap max`: pushes sent and the longest time between two (IOP clock). Over ~24 ms
  = the pusher thread did not run (IOP busy: usbmass, usbd, interrupts off) or waited for SIF.
- `busy`, `wait max`: the last push was still in the SIF queue (EE channel stopped after a reply);
  how long such a push waited. `fail`: sifman refused the transfer (queue full).
- `HID reports`, `motion`: interrupt reports of all HID interfaces, mouse reports with motion.
  `gap max`, `30-1000 ms`: the longest gap under 1 s between two motion reports, and the number of
  gaps of 30-1000 ms. A mouse that moves all the time reports every 8-10 ms, so with the mouse
  kept moving (circles) during an unzip: large HID gaps with small push gaps and small ages =
  USB itself stalls (usbd / hub / usbmass bulk traffic); small HID gaps with large ages = the
  bridge or the EE stalls. A slow hand movement also makes gaps, so read it while moving.
- `ARC: bridge: input: ... push: N pushes (IOP N, busy N, fail N), N key bytes` at restart/halt.

### USB level (not changed)

nthid gets the HID reports through usbd's callback thread (priority 0x24), the same thread that
runs usbmass's transfer callbacks. The OHCI serves interrupt endpoints in the periodic part of each
1 ms frame, before bulk traffic gets the rest, so the hardware should keep polling the HID
receiver during usbmass bulk transfers; whether the hub (both devices behind one hub on root
port 1) and usbd's callback thread keep up is now visible in the HID counters above. Not measured
on the console yet.

NT side: ps2kbd.sys polls every 10 ms (`POLL_MS`); with the push the data NT gets is 0-20 ms old,
so the 10 ms poll is not the limit. No change to ps2kbd.sys, the HAL or any NT file.

## 16-bit colour (2026-12-27)

NT can now run the desktop at 65536 colours (16 bits per pixel) next to 256 colours, chosen in
Control Panel > Display > Settings > Color Palette, with Test, at run time (no restart). Only
640x480 (and 640x448 for a 448-row desktop). 

### Pixel format: no conversion on upload

- NT 16 bpp pixel = the GS PSMCT16 texel: red bits 0-4, green 5-9, blue 10-14, bit 15 not used.
  ps2vid reports this in VIDEO_MODE_INFORMATION: RedMask 0x001f, GreenMask 0x03e0, BlueMask
  0x7c00, 5 bits each, no PALETTE_DRIVEN flag (`PS2NT_FB16_*` in common/ps2nt.h).
- Evidence that NT's GDI takes this "red low" layout (no DDK sample uses it: they all use red high,
  0x7c00 or 0xf800): framebuf.dll passes the masks unchanged to `EngCreatePalette(PAL_BITFIELDS,
  ..., flRed, flGreen, flBlue)` (DDK `src/video/displays/framebuf` SCREEN.C bInitPDEV, PALETTE.C
  bInitDefaultPalette), and in PCSX2 GDI drew the Display page's test bitmap with red =
  0x001f, green = 0x03e0, blue = 0x7c00, yellow 0x03ff, magenta 0x7c1f, cyan 0x7fe0 (read from
  the frame buffer with `live.py @pixel`), and the GS output matched the frame buffer with 0
  mismatching pixels (`@fbcheck`). So the upload is a plain image transfer: no CPU work per pixel.
- The GS makes 8-bit colours of a PSMCT16 texel as c << 3 (white 31 -> 0xf8). The upload sprite
  uses TFX MODULATE with RGBAQ 0x84: c * 8 * 132 / 128 = c * 8.25, so 31 -> 255, 16 -> 132
  (exact: 131.6); the error is under 1 step everywhere. `PS2FB16RANGE=0` = plain DECAL (0xf8).

### Firmware interface (old and new drivers both work)

- `VV_FBINFO`: new flag `PS2NT_FBF_FORMATS` (8); width/height/stride/bpp report the current
  mode (stride 1280 at 16 bpp). The struct did not change (an old driver passes the old size).
- `VV_FBCTL PS2NT_FB_FORMAT` (7): arg = `PS2NT_FBFMT(640, 448 or 480, 8 or 16)`; -1 = refused.
  The old op `PS2NT_FB_MODE` (rows) still works and means 640 x rows x 8 bpp.
- `PS2NT_FB_CLEAR` clears the largest mode (614,400 bytes); 16 bpp: arg is a pixel value.
- Old ps2vid + new ELF: the old driver knows only `PS2NT_FB_MODE`: 256 colours as before (seen).
  New ps2vid + old ELF: no `PS2NT_FBF_FORMATS` flag: the driver offers only the two 8 bpp modes
  and rewrites DefaultSettings to 8 bpp if they said 16, so win32k never asks for a mode that is
  not there (seen).

### Memory, GS pages, upload cost

- Shadow frame buffer: FB_PHYS 0x01e00000, 1 MB reserved (FirmwarePermanent) as before. 640x480
  at 16 bpp = 614,400 bytes (0x96000), so it fits; the pad area at the end (PAD_PHYS, 128 bytes)
  is untouched. NT maps 614,400 bytes (was 307,200).
- `VIDEO_UPLOAD=tiles` works only at 8 bpp (its shadow copy at +0x50000 and partial chain at
  +0xa0000 hold 640x480x8); at 16 bpp the firmware uploads the whole frame (full), which is the
  default and the cheaper one on the console anyway.
- The GIF IMAGE packet counts qwords in 15 bits (NLOOP up to 32767). 640x480x16 = 38,400 qwords,
  so the 16 bpp upload is two IMAGE packets of 240 rows (first try with one packet: garbage on the
  screen, PCSX2).
- GS memory (8 KB pages): the texture area grew from 40 to 80 pages (PSMCT16 640x480: 10 x 8
  pages of 64x64; PSMT8 still uses 40).

| area | 480i / 480p / 448p | 720p |
|---|---|---|
| display frame buffer | 0-149 (PSMCT32 640x480) | 0-239 (PSMCT16 1280x720) |
| Z (masked) | 150 | 240 |
| NT picture texture (PSMT8 40 pages or PSMCT16 80 pages) | 151-230 | 241-320 |
| CLUT | 231 | 321 |
| report overlay (PSMCT32 640x480) | 232-381 | 322-471 |
| pointer texture | 382 | 472 |
| used / free | 383 / 129 | 473 / 39 |

- Upload cost: 16 bpp moves 614,400 bytes per frame, twice the 8 bpp texture. The console measured
  0.38 ms for the 8 bpp DMA (`fb bench`), so about 0.76 ms per frame at 16 bpp is expected (4.6 %
  of a 60 Hz frame; the DMA runs by itself, the CPU only starts it). The diag ELF's `fb bench`
  line now also prints `16 bpp N (N us)`: the real number from the console.
- Hardware pointer: unchanged. framebuf.dll asks for the same monochrome 32x32 pointer at every
  colour depth (DDK POINTER.C); the pointer texture is PSMCT32 and independent of the desktop
  format (seen: arrow and I-beam drawn by the GS in 16 bpp, 0 mismatching pixels).
- Heartbeat bars, report overlay, text console, text-mode setup (640x448 8 bpp, chosen by setupdd
  through the monitor identifier) and the blue screen (`PS2NT_FB_CONSOLE`) are unchanged. The
  PCSX2-only OCR of the frame buffer (`SCR|` lines) works at 640x8 bpp only (text-mode setup).
- Firmware size: `_persist_end` 0x81fdbbc0 (17,472 bytes under the 0x81fe0000 stack limit; the
  merge base c82c28b was 0x81fdb4c0, 19,264 bytes): this work costs about 1.8 KB.

### 32 bpp: not done

640x480 at 32 bpp = 1,228,800 bytes: more than the 1 MB reserved at FB_PHYS, so NT would lose
another 256 KB+ of its 32 MB; the upload would be 4x the 8 bpp one (~1.5 ms per frame); in
720p the GS has no room (display 240 + texture 150 + overlay 150 pages > 512). The gain over
16 bpp is small (the GS output is 8 bits per colour either way; 16 bpp loses only
the 3 low bits).

## 704x480 desktop (2026-12-27)

NT can run the desktop at 704x480, in 256 or 65536 colours, next to 640x480. It needs no scaling: the 480p signal stays the same, only the
part of each line that the GS fills with pixels gets wider.

### Where the width comes from

The user picks the size in Control Panel > Display > Settings > Desktop Area. Nothing in PS2NT.CFG
selects it, so there is no new option:

1. `VV_FBINFO` has the new flag `PS2NT_FBF_W704` (16): `PS2NT_FB_FORMAT` takes 704x480 at 8 and 16
   bpp. ps2vid adds the modes 4 (704x480x8) and 5 (704x480x16) only when it sees the flag.
2. NT sets a mode (Test, OK, logon): ps2vid calls `PS2NT_FB_FORMAT(704, 480, bpp)`.
3. The firmware holds the upload, waits for the DMA, computes the geometry again with the new
   desktop width (`video_width`), and when the output width changes it writes DISPLAY and DISPFB, sets
   FRAME and SCISSOR and clears the display buffer to black (`cons_init`). Then it builds the upload
   chain for the new texture size. The sync registers (SetGsCrt) are never touched.
4. `PS2NT_FB_CONSOLE` (blue screen, HAL text, end of NT) goes back to the 640-wide output. The
   launcher, the firmware text, the OS loader and text-mode setup always use 640.

An option to turn 704 off is not needed: 640x480 stays mode 0, Test goes back by itself, and a pad
button held at start gives 480i, where the 704 desktop is scaled into 640 pixels.

| VIDEO | 704x480 desktop on the screen |
|---|---|
| 480p | 704x480, 1:1 |
| 448p | 704 wide 1:1, the 480 rows scaled to 448 |
| 480i (also after the rescue button) | scaled to 640x448 |
| 720p | scaled to the picture area (640x480); `VIDEO_W=704` = 1:1 |

`VIDEO_X`/`VIDEO_Y` move both widths by the same amount: both pictures have the same centre.
`VIDEO_W` is the visible width in pixels: 0 or 640 = full (704 pixels for a 704 desktop), any other
value scales the desktop into that many pixels (a 640 desktop is never wider than 640).

### DISPLAY values

| item | 640 wide | 704 wide | source of the 704 value |
|---|---|---|---|
| SetGsCrt | 0x50 | the same | not called again |
| DX | 312 | 248 | gsKit `gsKit_init_screen`, mode 0x50: StartX 232 + (1440 - 2 x 704) / 2 |
| DY | 35 | 35 | gsKit StartY 35, height 480 |
| MAGH | 1 | 1 | gsKit: 1440 / 704 - 1 = 1 (2 VCK per pixel) |
| DW | 1279 | 1407 | gsKit: 2 x 704 - 1 |
| DH | 479 | 479 | |
| DISPFB FBW | 10 | 11 | 704 / 64 |

Checked in two places: the machine code of `gsKit_init_screen` in the SDK copy (StartX 232, StartY 35,
DW 1440, DH 480 for mode 0x50, then the centring above), and the mode table of OPL (`renderman.c`:
`GS_MODE_DTV_480P, 704, 480`, 2 VCK per pixel, drawn with gsKit). This is the "EDTV 704x480p" mode that
was seen on the test monitor. OPL adds its own X/Y offset setting to these values.

### GS memory (8 KB pages)

One layout for all the modes with a 640 or 704 wide output, so a change of width moves nothing else
(this replaces the tables in "720p output" and "16-bit colour"):

| area | 480i / 480p / 448p | 720p |
|---|---|---|
| display frame buffer | 0-164 (PSMCT32 704x480) | 0-239 |
| Z (masked) | 165 | 240 |
| NT picture texture | 166-253 (88 pages) | 241-328 |
| CLUT | 254 | 329 |
| report overlay | 255-404 | 330-479 |
| pointer texture | 405 | 480 |
| used / free | 406 / 106 | 481 / 31 |

Texture sizes: PSMT8 needs an even buffer width: 704x480x8 = TBW 12 (768 pixels), 48 pages.
PSMCT16 704x480 = TBW 11, 88 pages.

### Calibration screen (`ps2arc-diag.elf`)

In 480p and 448p the screen starts with the 704-wide output: the white frame and the four corner
squares are at the edges of the 704x480 picture. The square button or the W key changes between 704 and
640. All the other keys work as before; the values go to the log line `DIAG| video calibration`.
`VIDEO_W` jumps over 640 at 704 wide, because 640 means full width.

### Report overlay after a mode change (old bug, fixed here)

NT resets the display at each mode change of the Display page (`PS2NT_FB_CONSOLE`). The watchdog took
that as "the HAL owns the screen" for the rest of the session: no report overlay, no heartbeat bars and
no automatic report until the next start. Now `PS2NT_FB_ON` ends that state (`wd_fb_on`).

### EE memory and the upload

- The frame of 704x480x16 has 675,840 bytes and fits in the 1 MB at FB_PHYS (the pad area at the end
  is not touched). It covers the tiles shadow (+0x50000) and the partial chain (+0xa0000), so
  `VIDEO_UPLOAD=tiles` works only for 640 wide, 8 bpp; every other mode uploads the full frame. Back
  at 640x8 the shadow is filled again before its first use.
- `PS2NT_FB_CLEAR` clears the frame of the current mode only (before: always 614,400 bytes).
- 8 bpp: 21,120 qwords, one GIF IMAGE packet. 16 bpp: 42,240 qwords, two packets of 240 rows.
- NT writes the frame buffer uncached and the chain is written through kseg1: no cache write-back
  is needed for the new sizes.
- Texture upload time, `fb bench` of the diag ELF. PCSX2: 640x480x8 130 us, 640x480x16 260 us,
  704x480x8 143 us, 704x480x16 286 us (1.1 times 640). The console measured 403 us and 618 us for
  640; about 440 us and 680 us are expected for 704 (not measured).
- Firmware size: `_persist_end` 0x81fdc1c0 (15,936 bytes under the 0x81fe0000 stack limit; before
  this work 0x81fdbb80, 17,536 bytes): 1.6 KB more.

## Emulation fast path and hot PCs in the log (2026-12-28)

- `nt_v180` (ntvec.S): ExcCode 10 goes to `r59fast_ri` (../emu/r59fast.S, ../emu/README.md "Fast path"). Any other
  ExcCode while `r59fast_area` + `R59FAST_ARMED` is not 0 is a fault of an access of the fast path and goes back to it
  (`r59fast_fault`, k1 not touched); this costs all other exceptions two instructions and a branch.
  CpU (code 11) goes to the full path. The interrupt vector 0x200 does not change (the fast path runs with EXL = 1).
- `PS2FAST=0`: `nt_install` changes the jump to `r59emu_vector` (the path before this work).
  SIO line: `ARC: NT vectors installed (...), emulator fast path on`.
- `exc_emulated()` and the `STAT|` class counters add the counters of both paths, so the numbers in
  `STAT| t` mean the same as before: emulated instructions.

New `STAT|` lines, each PS2STATS window, SIO and log file (about 450 bytes per window):

    STAT| trap fast 2660190 full 52761 (after a fault 2033)
    STAT| top k 97536: 800b030c/c0880000 6731 800ad4b4/c08c0000 6096 ...
    STAT| top u 2618752: 77f52150/c0820004 1307600 77f52208/c0820004 1304289 ...

- `trap`: how many RI/CpU traps the fast path and the full path did (`full` has 1 of 127 of all: the sample);
  `after a fault`: accesses of the fast path that had a TLB fault. Traps, not instructions: one trap
  can do up to 33 LDC1/SDC1.
- `top k` kernel, `top u` user: all traps of the window in the PC table, then the 8 hottest:
  PC / instruction word, traps. In a delay slot the PC is the branch and the word is the slot. The numbers are a
  sample (127 per recorded trap). The table starts empty after each window (`PS2STATS` on).
- The `ARC: LB module` lines and the kernel image `NT| load NAME at BASE size SIZE` lines go to the log file too
  (about 2 KB per NT start). `iop/tools/trapmap.py ps2nt-log.txt --disk IMG [--dir FOLDER] [--windows] [--func]`
  prints names: module + offset, function if there are symbols, instruction, class. User DLLs are found by the preferred base
  of the files on the disk image; `--dir` adds a folder of more images (e.g. the files of IExplore.cab).
  Two programs with the same base (all EXEs: 0x400000) cannot be told apart.
- `PS2FAST=0` counts every trap, not a sample.

Size: `_persist_end` 0x81fdd4c0 (was 0x81fdc1c0; limit 0x81fe0000): the fast path has 3.7 KB of code and tables,
the PC table is 0.5 KB smaller than before (128 entries with the instruction word, was 256 without).

## Setup disk for a stock CD (`OEMDISK=`, 2026-12-28, ../docs/clean-port.md)

- `OEMDISK=` in PS2NT.CFG (default `ps2nt-oem.img`, `0` = none) -> bridge slot 6 (launcher, read-only) -> firmware unit 4, ARC path
  `scsi(0)disk(4)fdisk(0)`, flag `PS2NT_BLKF_FLOPPY` (ps2disk answers as a SCSI floppy drive).
- The configuration tree has names that no stock TXTSETUP.SIF knows: system `SONY-PS2`, keyboard `PS2-USB-KEYBOARD`,
  pointer `PS2-USB-POINTER`.
- `up_kernel()` (fw/arc.c): SETUPLDR in memory loads `ntoskrnl.exe` in place of `ntkrnlmp.exe`.
- Scripted keys: `<UP>` and `<DOWN>` now also work on the ARC console. `PS2OCR=2`: the firmware reads
  the setup screen text only while scripted keys are left (`tools/release/auto.keys`); 480 rows are read
  (448 before).
- `_persist_end` 0x81fdc500 (limit 0x81fe0000, 15.1 KB left).
