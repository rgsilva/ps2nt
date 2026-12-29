# Windows NT drivers for the PS2

Five NT 4.0 MIPS drivers, built with `tools/ntpe/ntcc`, that talk to the resident ps2arc firmware
through the SPB vendor vector (`firmware/common/ps2nt.h`): disk and CD-ROM (`ps2disk`), video (`ps2vid`),
keyboard and mouse (`ps2kbd`), network (`ps2net`), sound (`ps2snd`, its own README). They are on the setup disk
`ps2nt-oem.img` (`tools/mkoem`) and are installed under these names.

## Files

| path | what |
|---|---|
| `common/ps2fw.h`, `common/ps2fw.c` | firmware lookup (SPB 0x80001028, VV_COUNT, VV_VERSION magic), typed calls, `Ps2Print` (EE SIO) |
| `ps2disk/ps2disk.c` | SCSI miniport (under scsiport.sys) |
| `ps2vid/ps2vid.c` | video miniport (under videoprt.sys) |
| `ps2kbd/ps2kbd.c` | keyboard port driver (under kbdclass.sys) |
| `ps2net/`, `ps2snd/` | network miniport; wave output and mixer |
| `*/Makefile`, `Makefile` | builds |
| `tools/check.sh` | `make check`: text-mode setup to the partition screen, automatic driver pages |
| `tools/bugtest.sh` | `make check-stop`: pending requests + bug check display |

## Build and run

    make            # all drivers
    make check      # PASS = all markers of tools/check.sh seen, no bug check
    make check-stop # block requests that wait, <BUGCHECK> key: the HAL takes the display back from ps2vid

Compiler flags as the HAL (`-ffixed-s0..s7,fp`, see hal/README.md). Imports: ntoskrnl.exe,
SCSIPORT.SYS (ps2disk), VIDEOPRT.SYS (ps2vid), all resolved against the stock export tables
(`tools/ntpe/impcheck.py`: 0 unresolved). Structure layouts and prototypes in `ntsdk/inc/{ntdrv,scsi,video,kbd}.h`
are checked against the DDK headers (`_Static_assert` on the offsets, some also seen in stock binaries).

## How setup gets our drivers

`docs/clean-port.md`. The firmware's names of the adapters (`PS2-DISK`, `PS2-GS`, `PS2-USB-KEYBOARD`, `PS2-USB-POINTER`) are not
in the TXTSETUP.SIF of the CD, so setup asks for each driver and takes it from the setup disk (`TXTSETUP.OEM`). SETUPLDR
loads the stock `i8042prt.sys` and `kbdclass.sys` by fixed names; ps2kbd is loaded as a second "adapter" of the
mass storage list and makes `KeyboardPort0`.

## M-A: boot disk (ps2disk)

SCSI miniport, one bus, firmware unit N = target N, LUN 0; initiator id 7; no interrupt
(HwInterrupt NULL and level/vector 0: scsiport uses its spin-lock SynchronizeExecution and queues
its completion DPC itself [seen SCSIPORT.SYS 0x1605c-0x16084, SpStartIoSynchronized KeInsertQueueDpc
0x12ad8]); `Master` FALSE and `DmaChannel` unset, so scsiport asks no DMA adapter and takes the
SRB extensions from pool [seen 0x15dc0-0x15dd4, SpGetCommonBuffer 0x16c10]; `MapBuffers` TRUE
(DataBuffer is a system address); 64 KB per transfer.

Commands: TEST UNIT READY, REZERO, SEEK(6/10), START STOP, PREVENT ALLOW, RESERVE, RELEASE,
VERIFY(6/10, range check), SYNCHRONIZE CACHE (firmware flush, waits for its end like a read; stock NT
does not send it, a program can with IOCTL_SCSI_PASS_THROUGH), REQUEST SENSE, INQUIRY (EVPD
refused), READ CAPACITY, MODE SENSE(6/10) (header only, write-protect bit), READ(6/10),
WRITE(6/10). Others: CHECK CONDITION, ILLEGAL REQUEST, ASC 0x20. Autosense: sense data into
SenseInfoBuffer with SRB_STATUS_AUTOSENSE_VALID; else kept for REQUEST SENSE. Absent target or
LUN != 0: SRB_STATUS_SELECTION_TIMEOUT.

ARC name and boot device: IopCreateArcNames [seen NTOSKRNL 0x11fc08-0x1201e4] opens
`\Device\Harddisk%d\Partition0` for each disk, reads sector 0 (HalExamineMBR, then a 512-byte
read), sums its 128 words, and matches a loader ArcDiskInformation entry by MBR signature
(+0x1b8) and `CheckSum + sum == 0`; with one disk and one entry it matches without the check.
Then it links `\ArcName\<entry ArcName>partition(N)` to the partitions. SETUPLDR builds the
entry from the same sector 0 through the ARC disk device, and ps2disk reads the same disk,
so the entry `scsi(0)disk(0)rdisk(0)` matches and `scsi(0)disk(0)rdisk(0)partition(1)` resolves.
Seen: no 0x7B; IoReadPartitionTable 3 calls; setup lists "4 MB Disk 0 at Id 0 on bus 0 on ps2disk".

### Block interface (firmware vendor vector)

| entry | call | meaning |
|---|---|---|
| 8 `VV_BLKINFO` | `int (uint32_t unit, struct ps2nt_blkinfo *)` | 0 and the unit data (type disk 0 / CD-ROM 5, flags read-only / removable, sector size, sector count 64-bit, name) or -1: no unit |
| 9 `VV_BLKIO` | `int (struct ps2nt_blkreq *)` | starts a request: op read/write/flush, unit, 64-bit LBA, count, buffer; returns `PS2NT_BLK_DONE` (status in the request) or `PS2NT_BLK_PENDING` |
| 10 `VV_BLKPOLL` | `int (struct ps2nt_blkreq *)` | the same for a pending request |

Rules: the buffer is a kernel virtual address (kseg0 or mapped), resident and locked while the
request runs (SCSI data buffers are); one request per unit at a time; the request block stays
untouched by the caller until done; statuses OK, BADREQ, RANGE, IO, RO, NOTREADY map to SCSI
sense (ILLEGAL REQUEST / LBA out of range, DATA PROTECT, NOT READY, MEDIUM ERROR). The firmware
call runs with interrupts off. A backend that cannot finish at once (the IOP bridge) returns PENDING; the miniport then keeps the SRB and polls
with `RequestTimerCall` every 1 ms (no further requests until it completes). A later interrupt
path (SIF DMA on DMAC channel 5 via the HAL) can complete earlier without changing the call
interface. Tested with `PS2BRSPIN=0` (nvram.txt): every request pending,
setup reaches the hardware list (`make check-stop`).

## M-B: video (ps2vid + firmware frame buffer upload)

What setupdd needs (`SpvidInitialize`, `FrameBuffer*`, `pFrameBufferDetermineModeToUse`, `pSpvid*`
[seen SETUPDD.SYS 0x3caa4-0x3e048]): opens `\Device\Video0`; IOCTLs QUERY_NUM_AVAIL_MODES
(0x230404), QUERY_AVAIL_MODES (0x230400), SET_CURRENT_MODE (0x23040c), MAP_VIDEO_MEMORY (0x230458),
UNMAP_VIDEO_MEMORY (0x23045c), SET_COLOR_REGISTERS (0x23041c, 16 entries, only for palette-driven
modes). A mode without VIDEO_MODE_GRAPHICS selects the VGA text path (720x400). Graphics mode
choice: the monitor identifier of the ARC tree, "WxH" (setupdd parses it from the 4th character
on) -> a mode with exactly W x H, 8 bits per pixel, 60 Hz, then any frequency; else the monitor
configuration data; else the first mode if it is graphics, >= 8 bpp, >= 640x480. So **640x448
is accepted** through the monitor identifier `640x448` (the firmware already gives it); 16/32 bpp
at 640x448 would not be (8 bpp is required in the identifier path). Text: font VGAOEM.FON 8x12,
cells from pixel (0,0): 80 x 37 characters, no centring. setupdd writes the pixels itself
(bytes for 8 bpp). FRAMEBUF.DLL (DDK sample source `SCREEN.C`): any width/height, 1 plane,
8/16/24/32 bpp; the mode must match the registry DefaultSettings exactly (GUI stage).

ps2vid: one mode 640x448, 8 bpp, palette driven (COLOR | GRAPHICS | PALETTE_DRIVEN |
MANAGED_PALETTE), stride 640, 8 bits per DAC colour, 60 Hz. SET_CURRENT_MODE clears the frame
buffer (unless NO_ZERO_MEMORY) and turns the upload on; MAP_VIDEO_MEMORY = VideoPortMapMemory of
the reserved physical range (kernel requests: MmMapIoSpace non-cached [seen VIDEOPRT.SYS
0x138d0-0x138e8]; HalTranslateBusAddress Internal bus 0: identity, unchanged);
SET_COLOR_REGISTERS -> firmware CLUT; RESET_DEVICE and HwResetHw -> firmware text console.

Frame buffer memory: physical 0x01e00000-0x01efffff (1 MB reserved, 280 KB used), a
FirmwarePermanent memory descriptor; NT gets 26 MB instead of 27 MB (banner "[26 MB Memory]").

Upload (firmware `fw/ntdev.c`): on every 3rd clock interrupt (10 ms tick; 33 Hz), from the 0x200
interrupt path, one DMA chain on channel 2 (GIF PATH3): IMAGE transfer of the frame buffer as a
PSMT8 texture (GS page 141), IMAGE of the 256-entry CLUT (PSMCT32, CSM1 order, page 176), a
textured sprite 640x448 into the display frame buffer (FBP 0). No CPU conversion; the 8 bpp
palette is done by the GS. Cost measured in PCSX2 (Count = EE clock): **28 EE cycles** of CPU
per upload (start of the DMA), 3072+ uploads, 0 skipped (DMA still busy); first DMA timed at
36,114 cycles (PCSX2 DMA timing is not real). At 294.912 MHz: 28 cycles = 0.1 us per upload, 3 us
per second. Bus estimate for the console: 17,920 + 64 + 10 qwords per upload = 287 KB, about
18,000 bus cycles at 147.456 MHz (0.12 ms) if the GIF takes one qword per cycle, plus the sprite
(286,720 textured pixels, 0.04-0.25 ms depending on the GS fill rate); 9.5 MB/s at 33 Hz. A CPU
conversion to 32 bpp instead would cost about 1.1 M cycles (3.9 ms) per frame (estimate, not
built).

Display ownership: videoprt calls HalAcquireDisplayOwnership(pVideoPortResetDisplay) at the
IRP_MJ_CREATE of `\Device\Video0` [seen VIDEOPRT.SYS 0x12a74]. HalDisplayString on a display it
does not own now calls that reset routine (-> ps2vid HwResetHw -> firmware console), then the
firmware `PS2NT_FB_CONSOLE` (upload off, DMA waited, GS console re-initialised), then clears the
screen. Before the miniport: unchanged. After a bug check: seen in `tools/bugtest.sh`.

### Frame buffer interface (firmware vendor vector)

| entry | call | meaning |
|---|---|---|
| 11 `VV_FBINFO` | `int (struct ps2nt_fbinfo *)` | physical address, reserved size, width, height, stride, bpp, upload period |
| 12 `VV_FBCTL` | `int (op, arg)` | `PS2NT_FB_CONSOLE` (upload off, text console), `PS2NT_FB_ON` (arg: period in ticks, 0 = keep), `PS2NT_FB_UPLOAD` (one now), `PS2NT_FB_CLEAR` (fill with index arg) |
| 13 `VV_FBCLUT` | `void (first, count, const uint32_t *rgb)` | palette entries 0x00BBGGRR |

TV picture (NTSC 640x448 interlaced, the console's mode): setup's title row is pixel rows 0-11
and its status row 432-443; a TV with normal overscan can cut both partly (the firmware console
starts at row 24 for this reason). Options if it is cut: a 640x416 mode (monitor identifier
"640x416", sprite drawn at y = 16; setup then has 34 rows) or GS DISPLAY offsets. A 640x480
mode is not needed (setupdd accepts 640x448). 1-pixel horizontal lines of the 12-pixel font
flicker on interlace.

## M-C: keyboard (ps2kbd)

setupdd opens `\Device\KeyboardClass0` and reads KEYBOARD_INPUT_DATA (120-byte reads, APC
completion) and converts set-1 make codes itself (`spkbdApcProcedure`, `spkbdScanCodeToChar` with
the KBDUS.DLL layout); it sends IOCTL_KEYBOARD_SET_INDICATORS (0xb0008) [seen SETUPDD.SYS
0x24c74-0x2565c]. kbdclass finds its ports in `HARDWARE\DEVICEMAP\KeyboardPort`, opens
`\Device\KeyboardPortN` (IoGetDeviceObjectPointer), sends IOCTL_INTERNAL_KEYBOARD_CONNECT
(CONNECT_DATA in Type3InputBuffer), ENABLE at the class open, and passes user IOCTLs on as
IRP_MJ_INTERNAL_DEVICE_CONTROL (DDK kbdclass source).

ps2kbd: `\Device\KeyboardPort0` (FILE_DEVICE_8042_PORT), DEVICEMAP value as i8042prt writes it;
CONNECT, DISABLE/ENABLE count, QUERY_ATTRIBUTES (enhanced 101-key, set 1), QUERY/SET_INDICATORS,
QUERY/SET_TYPEMATIC, QUERY_INDICATOR_TRANSLATION (Caps/Num/Scroll); DISCONNECT not
implemented (as i8042prt). A periodic timer (10 ms; 20 ms before 2026-12-26) DPC reads up to 32 bytes from the firmware
while the class is connected and enabled, turns 0xe0 prefixes and break bits into KEY_E0 /
KEY_BREAK, and calls the class service callback at DISPATCH_LEVEL.

### Keyboard interface (firmware vendor vector)

| entry | call | meaning |
|---|---|---|
| 14 `VV_KBDREAD` | `int (void)` | next set-1 scan code byte (make/break, 0xe0 prefix), -1 = none; `PS2NT_KBD_BUGCHECK` (0x100) = test request |

Source: the USB keyboard (nthid.irx through the bridge) and the firmware script (PS2KEYS, firmware README "Stage 3
additions"): characters and `<KEY>` names become make+break scan codes; gates `{text}` (in the frame buffer mode the
firmware recognises the text with the VGAOEM.FON glyphs), `~` and `<WAIT n>`.

## Must be re-checked on the real console

- GS upload: chain DMA on channel 2 with REF tags into main RAM, PSMT8 BITBLT, CLUT in CSM1 order
  with CLD=1, sprite UV/XY exact pixel mapping (software renderer only so far). Colours of the
  setup palette (blue 0x0000aa, grey 0xaaaaaa, white).
- Coherence: NT writes the frame buffer through non-cached mappings (kernel). If a cached mapping
  appears (user-mode FRAMEBUF mapping later), the upload needs a D cache writeback first. `sync.l`
  before each DMA start.
- DMA channel 2 shared by the upload (at interrupt level, EXL = 1) and the firmware text console
  (interrupts off, waits for the channel); FB_CONSOLE waits for the last upload.
- TV overscan and interlace flicker of the 640x448 setup screen (rows 0 and 36).
- Block service: memcpy into mapped (kseg2) SCSI buffers inside the firmware with interrupts off;
  TLB refills there go through NT's refill vector; a TLB invalid would enter NT's handler with a
  firmware EPC (must not happen with locked buffers).
- Interrupts-off window of one OCR screen scan (only while the automatic driver pages of setup are answered:
  3,383,059 EE cycles in PCSX2 = 11.5 ms at 294.912 MHz, longer than one 10 ms clock tick; the tick is late, not lost).
- User mode now runs: smss.exe and ntdll.dll (setup boot), with the short-loop erratum and FP
  emulation questions of user code (docs/kernel-analysis.md Q11.1).
- 10 ms keyboard and mouse poll from a timer DPC (latency, CPU use with a real source).

## Stage 4 (IOP bridge, ../iop/README.md)

- ps2disk target 1 is a CD-ROM when the firmware unit says so (`PS2NT_BLK_CDROM`, read-only,
  removable): INQUIRY type 5 (already generic), READ CAPACITY with 2048, MODE SENSE(6/10) with a
  block descriptor (2048) and page 1 (read error recovery: cdrom.sys asks for it in
  `CreateCdRomDeviceObject`, DDK `CDROM.C`; a failure there sends it to the 10-byte and READ CD
  paths), MODE SELECT(6/10) accepted and ignored, READ TOC format 0 (track 1 data, lead-out
  0xAA) and format 1 (last session) in LBA or MSF (`Format` in CDB byte 9 bits 7:6, as in the
  DDK `SCSI.H`). Seen: setup finds `\device\cdrom0`, cdfs mounts it, the copy reads 49 MB.
- Unit 0 is the bridge disk image (512 MB in the tests): "512 MB Disk 0 at Id 0 on bus 0 on
  ps2disk". Requests complete inside VV_BLKIO in the PCSX2 runs (4339 of 4339 within the 2 ms
  spin; ../iop/README.md).
## Stage 5 (mouse, display registry; ../iop/README.md "Mouse")

- `ps2kbd/` is now the keyboard and mouse port driver (`ps2kbd.c` + `ps2mou.c`, one
  image): `\Device\PointerPort0` (FILE_DEVICE_8042_PORT, DEVICEMAP
  `PointerPort` value as i8042prt writes it), IOCTL_INTERNAL_MOUSE_CONNECT / DISABLE / ENABLE
  (DISCONNECT not implemented, as i8042prt), IOCTL_MOUSE_QUERY_ATTRIBUTES (MOUSE_I8042_HARDWARE,
  3 buttons, 1000 / POLL_MS reports/s, queue 100 records). The keyboard timer DPC (POLL_MS, 10 ms) also calls
  `VV_MOUSEREAD` while mouclass is connected and enabled; one MOUSE_INPUT_DATA per call
  (relative LastX/LastY, button transitions as ButtonFlags, RawButtons = state) to the class
  service at DISPATCH_LEVEL. Contract from the DDK samples (i8042prt, sermouse, mouclass) and
  NTDDMOU.H / KBDMOU.H (`ntsdk/inc/mou.h`, offsets checked with static asserts).
- `ps2vid` writes `HardwareInformation.ChipType/DacType/AdapterString/MemorySize` and
  `DefaultSettings.BitsPerPel/XResolution/YResolution/VRefresh/Flags/XPanning/YPanning`
  (VideoPortSetRegistryParameters, `ntsdk/inc/video.h`) at FindAdapter: without
  DefaultSettings the first logon said "Invalid Display Settings" and desk.cpl failed at once
  (seen). With them Control Panel > Display opens.

## Stage 6 (nthid: wheel, LEDs, typematic; ../iop/README.md "nthid in the bridge")

`ps2kbd.sys`:
- Mouse: `VV_MOUSEREADW` when the firmware has it (`Ps2FwHas`: vendor vector length), else
  `VV_MOUSEREAD`. A wheel value gives `MOUSE_WHEEL` with `ButtonData = wheel * 120` (+ = away from
  the user, the direction of the DDK i8042prt for a wheel mouse); attributes report
  `WHEELMOUSE_I8042_HARDWARE`. Seen in PCSX2: Notepad scrolls 3 lines per notch (NT 4.0 win32k and
  the edit control take WM_MOUSEWHEEL).
- `IOCTL_KEYBOARD_SET_INDICATORS` -> `VV_KBDCTL(PS2NT_KBDCTL_LEDS, LedFlags)` (USB keyboard LEDs).
- `IOCTL_KEYBOARD_SET_TYPEMATIC`: range check as the stock i8042prt (rate 2-30, delay 250-1000,
  else STATUS_INVALID_PARAMETER; NT sends 0/0 once at boot), then
  `VV_KBDCTL(PS2NT_KBDCTL_TYPEMATIC, Delay << 16 | Rate)`: nthid repeats with NT's values (seen:
  500 ms, 33 ms after logon). NT does not repeat keys itself (a PC keyboard repeats; i8042prt only
  programs it), so repeated make codes from nthid are the right input.
- `drivers/common/ps2fw.h`: `Ps2FwHas(i)`. ps2disk and ps2vid are unchanged.
## Stage 7: display modes, the desk.cpl Display page (2026-12-25)

Problem (console and PCSX2): the Display page of GUI-mode setup and Control Panel > Display showed
"An error occurred while Windows was working with the Control Panel file ...\desk.cpl" (twice),
empty Color Palette / Font Size / Refresh Frequency lists and "9999 X 9999 pixels".

### Root cause (seen in the MIPS binaries of the CD, symbols from /SUPPORT/DEBUG/MIPS/SYMBOLS)

1. win32k/framebuf.dll accept our mode: 640x448, 8 bpp, 1 plane, graphics (FRAMEBUF.DLL rules,
   DDK `screen.c` getAvailableModes); win32k sets it at every boot (`PS2VID: mode 0 set:
   640x448`). So the mode reaches desk.cpl (assumption: EnumDisplaySettingsW gives the same
   framebuf mode list; not traced in win32k).
2. desk.cpl `CDEVMODELST::BuildList` (0x73097a58) puts every mode from EnumDisplaySettingsW in a
   list, then `CList::Process` (0x73097748) deletes duplicates and **every mode with
   dmPelsHeight < 480**: `lw t8,176(v1)` (dmPelsHeight) / `sltiu at,t8,480` at 0x7309784c-0x73097850,
   no registry override. So the list is empty: BuildList returns 0 (product of the index counts
   = 0, 0x73097b68), `CDISPLAYDLG::InitEverything` returns 0 (0x73097d84). The page shows the
   placeholders (9999 X 9999).
3. `CDISPLAYDLG::InitDlg` then frees the device name and stores NULL in this+0x7c
   (0x7309af04-0x7309af14). Later `InitMessage` (0x73099f74) and `SaveParamsToReg` (0x73096c20)
   build `CREGVIDOBJ(this->0x7c)`, which calls `SubStrEnd(L"\\.\", NULL)`: `lhu t6,0(s6)` at
   0x73094fd4 reads address 0. Seen in PCSX2 with the new firmware counter: `STAT| low address
   faults 1 (+1), newest: 73094fd4/0` when the first box came, a second one at the same EPC
   for the second box.
4. shell32 `CPL_CallEntry` (0x77ad59ac) calls CPlApplet inside an exception handler; the handler
   code (0x77ad5a24, only reached by an exception) shows string 9298 = "An error occurred while
   Windows was working with the Control Panel file %1". So the box is an access violation in
   desk.cpl, caused by the empty mode list.

So desk.cpl needs a mode with 480 rows or more. Nothing in the registry entries (HardwareInformation,
DefaultSettings, InstalledDisplayDrivers, VgaCompatible) or in the mode flags caused it.

### Fix: two modes in ps2vid, one scaled by the GS

| mode | frame buffer | GS output | used by |
|---|---|---|---|
| 0 | 640x480, 8 bpp, stride 640 (307,200 bytes) | the upload sprite draws the 480 rows into the 448 visible rows (vertical scale 480 -> 448, bilinear, `PS2FBFILTER=0` = point sampling) | GUI (win32k, desk.cpl lists "640 by 480 pixels, 256 Colors, 60 Hertz") |
| 1 | 640x448 (1:1, as before) | unchanged | text-mode setup (monitor identifier "640x448" = exact match), not listed by desk.cpl |

- Firmware: `VV_FBINFO` flags `PS2NT_FBF_MODES`; `VV_FBCTL PS2NT_FB_MODE` (arg = rows 448 or 480)
  rebuilds the upload chain (texture height, TRXREG, QWC, sprite UV; XYZ stays 640x448). GS memory:
  texture pages 141-180 (40 PSMT8 pages for 480 rows), CLUT page 181, report overlay 182-321.
  `PS2NT_FB_CLEAR` clears 480 rows. The output mode of the GS (NTSC 640x448 interlaced) does not
  change. Log line `ARC: fb: mode 640x480, scaled to 448 rows (bilinear)`.
- ps2vid: QUERY_NUM_AVAIL_MODES = 2, QUERY_AVAIL_MODES both, SET_CURRENT_MODE takes the index
  (calls PS2NT_FB_MODE), QUERY_CURRENT_MODE the set mode; MAP_VIDEO_MEMORY maps 307,200 bytes for
  every mode. With an older firmware (no flag): one mode as before.
- Registry: DefaultSettings.* are written at FindAdapter only when they are missing, name no mode
  of ours, or the value `Ps2Vid.Settings` (DWORD 2) is missing (written by an older ps2vid:
  640x448). Then they become 640x480 and `Ps2Vid.Settings = 2`. Otherwise they are kept (the
  user's choice).
- `VideoPortGetRegistryParameters` added to `ntsdk/inc/video.h`.

### Seen in PCSX2

- GUI-mode setup: "Detected Display: ps2vid compatible display adapter", Settings
  page: 256 Colors, 640 by 480 pixels, Small Fonts, 60 Hertz; Test shows the test bitmap at
  640x480 (GS picture: all 480 rows in the 448-row output), "Did you see the test bitmap
  properly?" Yes, "To save the settings you have just tested ... press OK", OK: setup goes on.
  Driven with the keyboard only (Return, Alt+E = Test, Alt+Y, Return, Return) and with the mouse.
- Control Panel > Display after logon: same Settings page, List All Modes = "640 by 480 pixels,
  256 Colors, 60 Hertz", Display Type = "ps2vid compatible display adapter", chip "PS2
  Graphics Synthesizer", DAC "GS CLUT", 1 MB, "PS2 GS frame buffer (ps2vid)"; OK closes it, no
  box, no low-address fault.
- Text-mode setup uses the first mode, 640x480 (docs/clean-port.md section 4).
- Bug check take-back after the driver (`make check-stop`): PASS.

### Must be re-checked on the console

- The scaled sprite (480 texture rows into 448 output rows) and TEX1 bilinear on a PSMT8 + CLUT
  texture on the real GS (PCSX2 software renderer only); the look on a monitor
  (interlace, the blur of 1-pixel lines; `PS2FBFILTER=0` for point sampling).
- GS memory layout change (CLUT 181, overlay 182-321): watchdog report overlay on the TV.
- The upload of 307,200 bytes (+7%) per frame.

## Video modes, desktop rows, hardware pointer

Firmware side: ../firmware/README.md "Video output modes, frame buffer upload, hardware pointer".

- Mode list unchanged: mode 0 = 640x480, mode 1 = 640x448, 8 bpp. The firmware shows each 1:1 or
  scaled, by `VIDEO` (480i/448p: 448 rows 1:1, 480 scaled; 480p: both 1:1, 448 centred).
- Desktop rows: `VV_FBINFO` flag `PS2NT_FBF_PREF448` (firmware: `VIDEO_DESKTOP`, else auto =
  448 for 448p, 480 for 480i and 480p; `VIDEO_DESKTOP=448` gives 640x448 1:1 in 480i). `Ps2Vid.Settings` is now 3. At each
  FindAdapter the driver writes DefaultSettings.* = 640 x preferred rows when they name another
  mode or an older driver wrote them. desk.cpl lists only 640x480 (it drops modes under 480
  rows); the rows follow PS2NT.CFG at each boot.
- Seen in PCSX2 (480i, `VIDEO_DESKTOP=448`: 640x448 desktop with 640x480 in the list):
  win32k sets mode 1 (`PS2VID: mode 1 set: 640x448`), logon and desktop at 448 rows (Explorer
  places the icons for 448 rows), Control Panel > Display opens with no error box, its Settings
  page shows "640 by 480 pixels" (the only entry of its list), Test switches to mode 0 (test
  bitmap, scaled to 448 rows) and back to mode 1, then "Did you see the test bitmap properly?".
  Yes, then OK: desk.cpl changes the mode at once to 640x480 (`PS2VID: mode 0 set`, scaled in
  480i), no restart, no error box. At the next boot the driver writes 448
  again.
  Tall dialogs (Display Properties) reach the taskbar at 448 rows: their OK/Cancel row is partly
  under it (Enter/Esc work). `VIDEO_DESKTOP=480` gives the old 640x480 desktop.
- Hardware pointer (`VIDEO_HWPOINTER=1` in PS2NT.CFG; else no change): the stock FRAMEBUF.DLL
  uses a miniport pointer when IOCTL_VIDEO_QUERY_POINTER_CAPABILITIES answers (DDK framebuf
  POINTER.C: bInitPointer, bSetHardwarePointerShape, vMoveHardwarePointer). ps2vid answers
  (with `PS2NT_FBF_HWPTR`): mono 32x32, `VIDEO_MODE_ASYNC_POINTER` (GDI may move the pointer
  while it draws); SET_POINTER_ATTR -> `PS2NT_FB_PTRSHAPE` (AND/XOR masks copied to a stack
  array, as SetClut does) + position; SET_POINTER_POSITION -> `PS2NT_FB_PTRPOS`;
  DISABLE_POINTER -> hide; ENABLE_POINTER -> ok. Colour pointers are declined (framebuf then
  returns SPS_DECLINE and GDI draws that pointer into the frame buffer as before).
  `ntsdk/inc/video.h` got the pointer IOCTL codes and structures (from NTDDVDEO.H).
- A display driver of our own (instead of FRAMEBUF.DLL) is not needed for the pointer.

## 16-bit colour

Firmware side: ../firmware/README.md "16-bit colour".

- Modes (firmware with `PS2NT_FBF_FORMATS`): 0 = 640x480x8, 1 = 640x448x8 (text-mode setup:
  setupdd picks it through the monitor identifier "640x448" and 8 bpp, so the order of modes 0
  and 1 must stay), 2 = 640x480x16, 3 = 640x448x16. 16 bpp: RedMask 0x001f, GreenMask 0x03e0,
  BlueMask 0x7c00 (the GS PSMCT16 layout), 5 bits each, stride 1280, flags COLOR | GRAPHICS (no
  palette). desk.cpl lists "256 Colors" and "65536 Colors" for 640 by 480 (it drops the 448-row
  modes as before).
- SET_CURRENT_MODE: `PS2NT_FB_FORMAT` (width, rows, bpp); an older firmware: `PS2NT_FB_MODE`
  (rows) and only the 8 bpp modes are offered. MAP_VIDEO_MEMORY maps the largest mode (614,400
  bytes).
- DefaultSettings (`Ps2Vid.Settings` = 4): the colour depth in the driver's key is kept when
  this firmware offers it, else 8 bpp; the rows follow the firmware's choice as before.
- FINDING: Control Panel > Display (OK) writes DefaultSettings.* as DWORDs into the hardware
  profile key `ControlSet001\Hardware Profiles\0001\System\CurrentControlSet\Services\
  ps2vid\Device0` (HKEY_CURRENT_CONFIG), and win32k takes that one first; the driver's
  `VideoPortSetRegistryParameters` values (REG_BINARY, in `Services\ps2vid\Device0`) are only
  the fallback (seen: profile BitsPerPel 0x10, driver key 8, desktop came up in
  16 bpp). So the driver's rewrite does not cover a mode chosen in the panel. When the profile
  names a mode the driver does not offer (new driver + old ps2arc.elf with 65536 colours saved;
  old driver after RESTORE without the .REG), NT starts in the first mode (640x480x8) and opens
  the Display page after the logon (seen in PCSX2): usable, one extra window. RESTORE.BAT avoids
  it with RESTORE.REG. This also means the old "rows follow PS2NT.CFG at each boot" rule (448p)
  holds only until the user presses OK in the Display page.
- Run-time switch: desk.cpl's Test and OK change the mode at once (`PS2VID: mode 2 set:
  640x480, 16 bpp`, then mode 0 again after the test, then mode 2 after OK): no restart, seen
  in PCSX2. The setting stays after a restart.
- Hardware pointer: framebuf.dll uses the same monochrome pointer IOCTLs at 16 bpp.
- Installed systems get a new driver with `A:\UPDATE` of the setup disk; `A:\RESTORE` puts the old one back.

## 704x480

Firmware side: ../firmware/README.md "704x480 desktop".

- Modes 4 = 704x480x8 and 5 = 704x480x16 (stride 704 and 1408), only when the firmware sets
  `PS2NT_FBF_W704`. Modes 0-3 did not change: text-mode setup still takes mode 1, and mode 0
  (640x480x8) is still the mode that NT falls back to.
- desk.cpl lists 640 by 480 and 704 by 480, each with 256 and 65536 colours; Desktop Area is the
  slider. MAP_VIDEO_MEMORY maps 675,840 bytes.
- The test picture of desk.cpl has a pattern for 640x480: at 704 the last 64 pixels are a yellow
  field, and its text says "640 by 480". The arrows go to the real edges.
- A saved 704 mode that the driver does not offer (old ps2arc.elf, or the old driver): NT starts in
  mode 0 and opens the Display page after the logon, as with 65536 colours.
- `RESTORE.REG` now also puts XResolution 640 and YResolution 480 into the hardware profile key.

## Stage 8: network adapter (ps2net, NDIS 4.0 miniport)

`ps2net/ps2net.c` -> `ps2net/build/ps2net.sys` (12 KB), imports NDIS.SYS (14 names,
`ntsdk/lib/ndis.def` from the CD's NDIS.SYS export table, timestamp 0x31ec498e) and ntoskrnl (memcpy, memset, MmMapLockedPages). It is
installed from the setup disk (`A:\NET\PS2NET`) through Control Panel > Network > Have Disk.

### Setup script (`tools/mkoem/net/oemsetup.inf`)

The Network control panel of NT 4.0 uses the old INF script language, not the INF format of NT 5. Our script has only what it asks for:

- `Identify`, `ReturnOptions`: "NetAdapter", the name of the disk, the option `PS2NET` and its text. The control panel copies the script to
  `system32\oemnadN.inf` and uses this copy later (Remove).
- `InstallOption` looks at `!NTN_InstallMode` and calls `AddAdapter` or `RemoveItem`. Configure, bind and update: nothing to do
  (`STATUS_NO_EFFECT`).
- `utility.inf` of the installed Windows NT makes and removes the service and the registry keys. When a step fails, the script takes back what
  was made and shows one message.
- One adapter only: a second "Add" gives a message.
- `OperationsSupport` = 132 (tried in PCSX2: 128 = shown on the page Adapters, 4 = Remove, 2 = Properties, 1 = Update). So Properties and Update
  are grey; `A:\UPDATE` updates the driver, with a backup.
- `read-syms` is not allowed in a section that `install` runs (NT shows "Badly formed Setup Script Command").

`tools/mkoem/samelines.py` compares our setup files with Microsoft ones.

### Interface to the firmware (vendor vector, `firmware/common/ps2nt.h`)

| entry | call | meaning |
|---|---|---|
| 19 `VV_NETINFO` | `int (struct ps2nt_netinfo *)` | 0 + MAC, link (down 0 / up 1 / unknown 2), speed, queue sizes, name; -1 = no adapter (Mode A, NET=0, no adapter, older ntbridge) |
| 20 `VV_NETSEND` | `int (const void *frame, uint32_t len)` | frame copied to the firmware transmit queue: 0 queued, 1 queue full, -1 bad length |
| 21 `VV_NETRECV` | `int (void *buf, uint32_t max)` | next received frame (length), 0 = none; runs the bridge |
| 22 `VV_NETCTL` | `int (uint32_t op, uint32_t arg)` | FILTER (NDIS packet filter bits), MCAST (`struct ps2nt_netmcast *`), POLL, RESET (received frames dropped) |
| 23 `VV_NETSTATS` | `int (struct ps2nt_netstats *)` | firmware, IOP (ntnet) and smap counters |

`VV_TOTAL` 24. The driver checks `Ps2FwHas(VV_NETSTATS)` first: an older firmware = "adapter
not found", no crash.

### Miniport

- Registration: NDIS 4.0 characteristics (Major 4, Minor 0, 72 bytes). NDIS.SYS of the CD accepts
  3.0 (>= 60 bytes), 4.0 (>= 72) and 4.1 (>= 96) [seen NDIS.SYS NdisIMRegisterLayeredMiniport
  0x29024-0x290a0]. Seen: `PS2NET: NdisMRegisterMiniport (NDIS 4.0, 72 bytes) = 00000000`.
- Handlers: Initialize, Halt, Send, TransferData, QueryInformation, SetInformation, Reset,
  CheckForHang (FALSE). No ISR / HandleInterrupt / Enable / DisableInterrupt: NDIS's wake-up
  timer (ndisMDpcTimer, every 2 s) calls a non-NULL DisableInterrupt handler through
  `KeSynchronizeExecution(Miniport->Interrupt->InterruptObject, ...)`; without a registered
  interrupt that pointer is NULL: STOP 0xA at NDIS.SYS+0x169ac (seen in PCSX2 with dummy
  handlers; [seen NDIS.SYS 0x2698c-0x269b0]).
- Receive: `NdisMSetPeriodicTimer` 10 ms. NDIS runs the timer function with the miniport spin
  lock held [seen NDIS.SYS ndisMTimerDpc 0x29838-0x29994], so receive indications are allowed
  there. Up to 64 frames per tick through `EthFilterDprIndicateReceive(Miniport->EthDB, ...)`
  (what the NDIS.H macro `NdisMEthIndicateReceive` expands to; EthDB at miniport block +0xd8
  [seen SONIC.SYS 0x10ea8]), the whole frame as lookahead, then
  `EthFilterDprIndicateReceiveComplete`. TransferData copies from the same frame buffer.
- Send: the NDIS_PACKET buffer chain (MDLs, `MmGetSystemAddressForMdl` rule) is copied into one
  frame and given to the firmware; completes at once (NDIS_STATUS_SUCCESS). Queue full =
  NDIS_STATUS_RESOURCES and `NdisMSendResourcesAvailable` from the next timer tick.
- MAC options: COPY_LOOKAHEAD_DATA, RECEIVE_SERIALIZED, TRANSFERS_NOT_PEND, NO_LOOPBACK (NDIS
  loops back in software, as for the NE2000 sample).
- Media state: connected unless the firmware saw the link go down (PCSX2 and a fresh boot report
  "unknown" until smap's first link change). A change gives NDIS_STATUS_MEDIA_(DIS)CONNECT.
- OIDs: the NE2000 sample's list plus MEDIA_CONNECT_STATUS, MAXIMUM_SEND_PACKETS,
  VENDOR_DRIVER_VERSION, 802_3_MAC_OPTIONS. Filters: directed, multicast (32 addresses),
  all multicast, broadcast, promiscuous.
- Header `ntsdk/inc/ndis.h`: own declarations; `ntsdk/tools/ndischeck.py` compiles it and the DDK
  NDIS.H with the o32 compiler and compares 138 sizes, offsets and constants: 0 different
  (`make -C drivers/ps2net check-ndis`).

## Setup from a stock CD (2026-12-28, ../docs/clean-port.md)

ps2disk has unit 4: a unit with `PS2NT_BLKF_FLOPPY` answers MODE SENSE with the flexible disk page (1.44 MB), so
`disk.sys` skips it and `sfloppy.sys` makes `\Device\Floppy0` (drive A:, read-only) of it.

### FP filter in ps2disk

`ps2disk/fpfilter.c` + `fptable.h`: after a hard-disk read, 54 known sectors of 16 Windows NT files get the corrected
floating-point words; before a write of such a sector the stock words come back. `docs/clean-port.md` section 6. `PS2FPFILTER=0`
turns it off. New table: `python3 tools/fpscan/fpscan.py expand ISO DIR`, then `tools/fpscan/mkfilter.py DIR`; test:
`tools/fpscan/test/test_filter.py DIR [--scan IMAGE...]`. A write with such a sector goes to the firmware in parts (`NextWrite`).
The data cache: scsiport calls KeFlushIoBuffers on the read buffer after the driver has completed the request
(`SpProcessCompletedRequest` 0x13bd4-0x13bf0 of the Workstation scsiport.sys, `MapBuffers`), so the changed words reach the memory
before the pages are used as code.
