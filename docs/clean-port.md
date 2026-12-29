# How Windows NT 4.0 is installed from the unmodified Microsoft CD

The user puts the Microsoft CD image on the stick as it is, plus one small file of ours, `ps2nt-oem.img`. No Microsoft file is
changed on the CD image or on the installed disk, and we ship none.

Proven: from the empty disk to the desktop in the patched PCSX2 (`make check-install`). Real console: see the status table in the
[README](../README.md#status).
This document is the design with the evidence for each part.

Marks: **[seen ADDR]** = read in the disassembly of the stock file (SETUPLDR has its symbols inside;
setupdd.sys, sfloppy.sys, atdisk.sys, pcmcia.sys with the .DBG files of the CD, link addresses).
**[run]** = seen in a run. **[guess]** = not checked.

## 1. Summary of the design

| part | how it gets in | what the user sees (driver pages by hand) | changed Microsoft bytes |
|---|---|---|---|
| kernel | stock `ntoskrnl.exe` of the CD; our HAL writes the patch words in memory at each boot | nothing | none on CD or disk |
| HAL | setup's own page "computer type": Other, device support disk | "Sony PlayStation 2" | none |
| ps2disk (disk, CD-ROM, floppy) | setup's page "mass storage devices": S, Other | "PlayStation 2 disk and CD-ROM (ps2disk)" | none |
| ps2vid | setup's page "video adapter": Other | "PlayStation 2 frame buffer (ps2vid)" | none |
| ps2kbd (keyboard, mouse) | mass storage page (for the text-mode part) and the hardware list | "PlayStation 2 USB keyboard (ps2kbd)", "... USB mouse or gamepad (ps2kbd)" | none |
| atdisk.sys | loaded by the stock setup, stopped by our HAL | nothing | none |
| FP words | ps2disk corrects them after a disk read, puts the stock words back before a write (section 6) | nothing | none |
| ps2net, ps2snd | Control Panel, from drive A: | "PS2 network adapter", "PS2 sound" | none |

Our package is one file: `ps2nt-oem.img`, a 1.44 MB floppy disk image with `TXTSETUP.OEM`, the HAL and
all drivers (`tools/mkoem`). The firmware shows it as a floppy drive
(`OEMDISK=` in PS2NT.CFG, default `ps2nt-oem.img`).

This is the way that Microsoft made for computers and adapters that the CD does not know.

## 2. Kernel at text-mode setup

**Mechanism (chosen).** The firmware loads SETUPLDR itself and changes the
file name `ntkrnlmp.exe` to `ntoskrnl.exe` in the loaded copy in memory (`up_kernel()` in
`firmware/fw/arc.c`; same length). SETUPLDR then loads the uniprocessor kernel from the user's CD. The
HAL patches it in memory (hal/README.md "Kernel builds"), as it does with the installed kernel.

**Evidence.**
- SETUPLDR has the name three times: error text (0x806014d8), load path (0x80601518, used at
  0x80602054-0x80602090 with `BlLoadImage`) and the key for the medium check (0x80601528, `SlGetDisk` at
  0x80602038). The third one must stay: `ntoskrnl.exe` has no boot medium number in
  `[SourceDisksFiles.mips]`, and SETUPLDR stops with "The entry "ntoskrnl.exe" in the [SourceDisksFiles]
  section of the INF file is corrupt or missing".
- The firmware cannot do this in its ARC file calls: SETUPLDR opens only the whole CD-ROM device and
  reads the ISO 9660 directories itself, so no file name reaches the firmware.
- Which kernel goes to the disk: `SpInstallingMp` [seen setupdd 0x24620] looks only at the end of the
  computer id: `_mp` = `ntkrnlmp.exe`, else `ntoskrnl.exe` (`SpAddHalKrnlDetToCopyList` 0x18f90). Our id is
  `ps2_up`. The installed `\WINNT\system32\ntoskrnl.exe` is the stock file [run].

**Alternatives.**
- (a) A patch table for `NTKRNLMP.EXE`. It would remove the change in SETUPLDR's memory, but it costs hand analysis (18 sites that
  `ntderive.py` cannot match), more LL/SC traps (spin locks) and the risk of interprocessor code with our HAL, for a
  kernel that runs only during text-mode setup. Not done.
- (b) Change the directory entry of `NTKRNLMP.EXE` when the firmware reads that CD sector. Works too, more
  code. Only needed if a CD with another SETUPLDR appears (the firmware prints
  `UNKNOWN LOADER, not changed`; the HAL then stops with "unknown kernel build").

## 3. HAL

**Mechanism.** The firmware calls the machine `SONY-PS2`. No line of `[Map.Computer]` fits, so SETUPLDR asks for the computer type by itself; F5
is not needed. "Other" is already selected. SETUPLDR reads `TXTSETUP.OEM` from the floppy drive and
loads `halps2.dll` from there. setupdd takes over the choice, copies the file as
`\os\winnt40\hal.dll` to the system partition.

**Evidence.**
- `SlDetectHal` [0x806086fc], `SlGetSetupValues` [0x80600d24-0x80600de8]: no match sets `PromptOemHal`.
  F5 and F6 do the same by hand in a window of about 3 seconds (`SlCheckOemKeypress` 0x80602ee0).
- `SlpFindFloppy` [0x80604e4c] searches the ARC tree for a FloppyDiskPeripheral (type 26);
  `FoundFloppyDiskCallback` [0x80604eac] wants a DiskController (type 13) as its parent. The firmware has
  `scsi(0)disk(4)fdisk(0)`. SETUPLDR reads the FAT12 file system itself.
- setupdd keeps an OEM choice made in SETUPLDR (`SpDetectComputer` 0x2262c, `SpDetectVideo` 0x226c0:
  third-party flag) and copies the files from `\device\floppy0` (`SpStartSetup` 0x34ea0,
  `SpCopyThirdPartyDrivers` 0x1947c; types port/driver to `system32\drivers`, hal to the system partition).
- `\device\floppy0`: made by the stock `sfloppy.sys`, which setup loads anyway (`[ScsiClass.Load]`).
  ps2disk answers for the OEM disk as a removable disk with the flexible disk mode page (5): `disk.sys`
  leaves such a unit alone and `sfloppy.sys` takes it (`FindScsiFlops` 0x10be8, `IsFloppyDevice` 0x11414;
  DDK `DISK.C` line 938). setupdd finds the tag file at once and does not ask for the disk again
  during the copy [run].
- `floppy.sys` (the PC controller driver) does not see our unit and ends cleanly.

## 4. Boot drivers and hardware list

- **ps2disk**: the firmware's adapter name `PS2-DISK` is not in `[Map.SCSI]`: `SlDetectScsi`
  [0x80608770] sets `PromptOemScsi`, SETUPLDR shows "Setup could not determine the type of one or more mass
  storage devices". S, Other. Installed as service `ps2disk`, start 0.
- **ps2kbd in text mode**: SETUPLDR has the names `i8042prt.sys` and `kbdclass.sys` fixed inside
  [0x80602918-0x80602988] and has no keyboard page. So ps2kbd is offered a second time in the `[scsi]`
  list: SETUPLDR loads any driver from there, and it creates `KeyboardPort0` before kbdclass looks for it.
  One menu entry can load only one driver (`SlpOemDiskette` stops after the first file, 0x80604208).
- **ps2kbd installed**: the firmware's names `PS2-USB-KEYBOARD` and `PS2-USB-POINTER` are not in
  `[Map.Keyboard]` and `[Map.Mouse]`, so the hardware list says "Unknown" for both and setup does not go
  on before the choice is made. `[Config.ps2kbd]` sets the group "Keyboard Port" and start 1, because
  setup writes the group and start of the list that was used last (`SpThirdPartyRegistry` 0x14b48).
- **ps2vid**: `PS2-GS` is not in `[Map.Display]`: SETUPLDR asks. `[Config.ps2vid]` gives
  `Device0\InstalledDisplayDrivers = framebuf` (the stock `framebuf.dll`, always copied). GUI-mode setup
  says "ps2vid compatible display adapter". The stock `Jazzg364` service stays in the registry
  but its file is not on the disk (`jazzg364.sys` is copied only for the stock display choice).
- Text-mode setup takes the 640x480 mode of ps2vid (the first one). In 480i the picture is scaled to 448 lines.

**Automatic or by hand.** By hand it is about 30 keys, always "ENTER" on a preselected line, except S
twice, one DOWN and the UP keys of the hardware list. The release's `nvram.txt` has the same keys for the
firmware's scripted keyboard (`tools/release/auto.keys`): the firmware answers all driver pages, and the user
only sees Welcome, licence, hardware list (filled), partition [run]. With `nvram-manual.txt` in its place the user presses the keys.
Setup's own automatic way
(`WINNT.SIF`, `OemPreinstall`, `$OEM$\TEXTMODE`, seen in SETUPLDR 0x80601df8 and setupdd 0x346d0) needs
files on the CD: not usable with an unmodified CD.

## 5. Stock drivers that touch missing hardware

All drivers that SETUPLDR loads with the stock TXTSETUP.SIF [run]: setupdd, spddlang, **pcmcia**,
scsiport, (ps2disk, ps2kbd), **atdisk**, ntfs, (ps2vid), videoprt, floppy, cdrom, class2, disk, sfloppy,
**i8042prt**, kbdclass, fastfat, cdfs. First boot of the installed system adds scsiscan, cdaudio, fs_rec,
null, ksecdd, beep, mouclass, vga, msfs, npfs, ndis, parport, scsiprnt, serial.

| driver | what it does here | made harmless by |
|---|---|---|
| atdisk | ignores the failed `HalTranslateBusAddress` and writes 0xAA to address 2 (`AtControllerPresent` 0x14eb8): STOP 0x1E (0xC0000005, atdisk+0x4ed4) [run] | the HAL replaces its entry point in the loader's list before the drivers start; the new one returns STATUS_NO_SUCH_DEVICE (`HalpStopPcDrivers`, hal/init.c) |
| pcmcia | asks the HAL for ISA ports 0x3e0-0x3e4 and 0x240-0x2f0, gets "no", touches nothing [run] | nothing needed; stopped in the same way so that it always counts as failed: with "pcmcia loaded" setupdd would give atdisk and pcmcia a boot start in the installed system (`SpInitialize0a` 0x33f1c, `SpDriverLoadList` 0x137c4, `SpConfigurePcmcia` 0x15a38) |
| i8042prt | the firmware gives no resources, so it takes its MIPS default, physical addresses 0 and 1 (DDK `mips/I8042CFG.H`), **the memory of the TLB refill vector**, and starts to talk to "the controller" | `HalTranslateBusAddress` now refuses page 0; the driver then ends with "registers not mapped" (DDK `I8042DEP.C` line 632) |
| floppy, vga, serial, parport, others | no hardware in the registry or no translation: end cleanly | nothing |

The kernel uses the entry point of the loader's table (`IopInitializeBootDrivers`, `lw a2,28(s4)` at
0x128234 of the Workstation kernel) and sets the "failed" flag that setupdd reads (0x128284).

## 6. FP words without changed files 

Some FP words of the stock files give another result on the R5900 (docs/fp-differences.md). They must be right
in memory while the files stay stock. **ps2disk corrects them in the sector that it just read from the
hard disk, and puts the stock words back into a sector before a write.** The disk always holds the stock bytes.

Files: `drivers/ps2disk/fpfilter.c` (code), `fptable.h` (generated table, in git: hashes and the single changed
words, no Microsoft code), `tools/fpscan/mkfilter.py` (generator: `fpscan.py expand` of the CD, then the passes of
`fppatch.py`), `tools/fpscan/test/test_filter.py` (host test of the same C code).

**The table.** 16 files, 54 sectors, 85 words: every file of the CD with such a word. Of these, 43 sectors with 69 words are in the
13 files that setup installs. One word per file is the PE checksum (the kernel and smss check it).
A change is always inside one sector: a word is 4 bytes and aligned, and FAT and
NTFS put a file on whole 512-byte sectors. The generator stops if a changed sector is the last, partly filled one.

**How a sector is recognised.** Four tests, the cheap one first:
1. Two words of the sector (index 34 and 109; no entry changes them) give a key; a table of 256 bytes says if an
   entry has this key. This is the end for all other data: 410 of the 284,905 sectors of all other files of the CD went further.
2. Every changed word of the entry has the stock value.
3. Two 32-bit hashes of the whole sector fit. They cover all 512 bytes, so one other bit anywhere is no match (tested).
4. Sector 0 of the same file was read since the start (stock or corrected). NT reads it first, always, to load
   an image. Reason: a service pack could hold another version of win32k.sys with one equal sector. Without this
   rule its code would change and its checksum not, and the kernel would refuse the file (`MmLoadSystemImage`
   calls `MmCheckSystemImage` at 0x41c9c). With the rule another version stays stock in all its sectors.

Other data can only be hit if it is the same 512 bytes. Then it is a copy of the file (or an ISO image with the
file in it), and the same rule for reads and writes is right for it.

**Writes.** A sector that is exactly the corrected form of an entry is stored as the stock sector. ps2disk sends it alone
from its own buffer and never changes the caller's buffer (a cache page that others read at the same time); the
rest of the request goes out in one or two more parts. So a copy, a move by a defragmenter or a restore
gives stock files, which are corrected again when they are read. NT sees one rule: *the hard disk never shows a stock
sector of the table*. A program that compares a CD file with its copy on the hard disk sees the changed words.

**Option and log.** `PS2FPFILTER=0` (PS2NT.CFG or NVRAM file) turns it off, read once with `HalGetEnvironmentVariable`.
Lines in ps2nt-log.txt: `STAT| fp filter: on, 54 sectors in the table` and `STAT| fp filter: corrected 34, stored as stock 0,
compared 34 of 73986 sectors, files 128e, cpu 2449 k cycles`, at most one per 256 disk requests. For this the firmware
copies a driver's `STAT|` line to the log file (`VV_SIOWRITE`).
With the filter on, the disk's SCSI revision is `FP1`: visible in `HKLM\HARDWARE\DEVICEMAP\Scsi`.

**Cost.** Measured in PCSX2 (Count register, which has no cache model): 33 cycles per sector, 14 us for 64 KB. On the console two
cache misses per sector come on top: about 130 cycles, 60 us for 64 KB [guess], against about 75 ms that the stick
needs for 64 KB: 0.1 %. The log line has the real number (`cpu`).

**Not covered** (these files stay stock, they still run, with the old wrong results):
- Compressed data (NTFS "compact", ZIP, cabinets, a backup set): the filter cannot see the sectors. Setup stores all 13 files
  uncompressed. A stock file that is written compressed (from a CD into a compressed folder) stays stock and runs with
  the old results. When Windows NT compresses a file that it has read from the hard disk, the corrected words go into the
  compressed data: it should run right, but its bytes are not the stock ones [read from the code, not tested].
- Files that run from a CD: only the hard disk has the filter. Setup's own programs run from the hard disk.
- Other versions of the files (service packs, other CDs, newer Internet Explorer), programs that are not on the CD (the Office
  CD's own files, docs/fp-differences.md).
- The firmware's own reads (osloader): none of the files is loaded by it.

**Alternatives** that were not taken: a kernel hook at section creation (`MmCreateSection`): exact per file, but new
patch sites in two kernels. A one-time pass over the disk at boot: simple, but it changes Microsoft files.

## 7. Package and user flow

- Files on the stick (`PS2NT/`): `ps2arc.elf`, `PS2NT.CFG`, the Microsoft ISO as `NTWKS40A.ISO`, an empty
  disk image `disk0.img`, `nvram.txt`, and `ps2nt-oem.img` (1,474,560 bytes).
- `ps2nt-oem.img` stays after the installation. NT shows the image as drive A: (read-only): it is the source of
  the drivers and the way to update them. The installed system also starts without it [run].

**What is on the disk** (`tools/mkoem/mkoem.sh`):

| on A: | for |
|---|---|
| `TXTSETUP.OEM`, `HALPS2.DLL`, `PS2DISK.SYS`, `PS2VID.SYS`, `PS2KBD.SYS`, `PS2NT.TAG` | text-mode setup |
| `NET\PS2NET` | Control Panel > Network > Have Disk (the Windows NT files come from `E:\MIPS`) |
| `SOUND\PS2SND` | Multimedia > Devices > Add > Unlisted or Updated Driver |
| `UPDATE.BAT`, `RESTORE.BAT` | update of all installed files of ours from a newer ps2nt-oem.img, and back |
| `PS2VID.INF` | Display > Settings > Display Type > Change > Have Disk |
| `PS2NT.TAG` (also in both folders) | the network setup looks for the tag file of a removable disk in the root folder. Without it setup asks for the disk again and again [run] |

**UPDATE.BAT** updates ps2disk, video, keyboard and mouse, ps2net, ps2snd, ps2mix and the HAL (`C:\os\winnt40\hal.dll`: hidden, system,
read-only; osloader reads it with this name). Rules: only a file that is installed and different; backup NAME.bak at the first
update, compared; the new file is copied as NAME.new, compared, then two renames. A failure leaves the old file in place.

**Have Disk for the display** works with `PS2VID.INF` (format of DISPLAY.INF; NT 4.0 does not use OEMSETUP.INF for displays). It copies
ps2vid.sys and writes the service `ps2vid` again. After the restart NT says once "A new graphics driver has been
installed" and opens the Display page.

Checks: `make check`, `make check-install` (iop/tools/).
