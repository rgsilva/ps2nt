# Using ps2nt

- [What you need](#what-you-need)

1. [Prepare the stick](#1-prepare-the-stick)
2. [Start](#2-start)
3. [Install Windows NT](#3-install-windows-nt)
4. [After the installation](#4-after-the-installation): display, sound, network, gamepad
5. [Update ps2nt](#5-update-ps2nt)
6. [Settings: PS2NT.CFG](#6-settings-ps2ntcfg)
7. [Settings: nvram.txt](#7-settings-nvramtxt)
8. [Video modes](#8-video-modes)
9. [Log file and state report](#9-log-file-and-state-report)
10. [Troubleshooting](#10-troubleshooting)
11. [Known limits](#11-known-limits)

On the real console, Windows NT was installed with the drivers selected by hand (section 3.1). That system was then updated to
this release with `A:\UPDATE`. The installation where the firmware selects the drivers (section 3.2) was done only in the emulator
(a patched PCSX2).

## What you need

- **A PlayStation 2 that can start homebrew programs**, for example with uLaunchELF. Tested: one slim NTSC console, model SCPH-90006.
  Other models are unknown.
- **A USB stick**, FAT32, 2 GB or more. All files are on the stick: firmware, disk image, CD image.
- **A USB keyboard and a USB mouse.** The console has two USB ports and the stick uses one. Use one receiver for keyboard and mouse, or
  use a hub. The gamepad also works as a mouse.
- **Your own Windows NT 4.0 Workstation CD image** with the MIPS files, and your own product key. The release does not contain it.
  ps2nt accepts one CD: volume label `NTWKS40A`, 601,303,040 bytes, SHA-256
  `99f3ae39b3eff0d4ff617af97f4639969fd628ef92366cde9fd7a9f4032a527d`. Its file name on the stick must be `NTWKS40A.ISO`.
- Optional: a network cable. For the progressive video modes: a component cable and a display that accepts 480p.

The release is a ZIP file with the folder `PS2NT`:

```
PS2NT/
  ps2arc.elf         the program that you start: launcher, firmware, IOP modules
  ps2nt-oem.img      setup disk with the HAL and all drivers. It is drive A: in Windows NT
  PS2NT.CFG          settings (text file)
  nvram.txt          start settings. You select the drivers in Windows NT setup
  nvram-auto.txt     start settings. The firmware selects the drivers (rename the file to nvram.txt)
  disk0.img          empty hard disk of 1 GB
  licenses/          licences of the parts
```

## 1. Prepare the stick

1. Format a USB stick of 2 GB or more with **FAT32**. (exFAT and FAT16 also work in the emulator; NTFS does not work. The partition table can be MBR or
   GPT, or there can be none.)
2. Copy the folder `PS2NT` of the release to the root of the stick.
3. `disk0.img` is the empty hard disk. It has 1 GB on the stick, although the ZIP file is small. (`tools/mkdisk/mkdisk.sh -s MB` makes a
   disk of another size.)
4. Copy your Windows NT Workstation CD image into the folder `PS2NT` with the name `NTWKS40A.ISO`. Do not change the image. You can check it:
   SHA-256 `99f3ae39b3eff0d4ff617af97f4639969fd628ef92366cde9fd7a9f4032a527d`, 601,303,040 bytes.

Copy to a freshly formatted stick. ps2nt reads the two images as raw sectors when each of them is in at most 32 pieces on the stick. A more
fragmented image works, but slowly.

| File | What | Needed |
|---|---|---|
| `ps2arc.elf` | the program that you start | always |
| `PS2NT.CFG` | settings, [section 6](#6-settings-ps2ntcfg) | always |
| `disk0.img` | the hard disk of Windows NT | always |
| `nvram.txt` | what to start; ps2nt and Windows NT write it, [section 7](#7-settings-nvramtxt) | always |
| `ps2nt-oem.img` | setup disk: HAL, drivers, update program. Drive A: in Windows NT, read-only | for the installation, for new drivers, for updates |
| `NTWKS40A.ISO` | your CD image, drive E: in Windows NT, read-only | for the installation; later Windows NT asks for it when you add a component |
| `nvram-auto.txt` | `nvram.txt` for the installation where the firmware selects the drivers | no |
| `ps2nt-log.txt`, `ps2nt-log.old` | log of this start and of the start before, made by ps2nt | no |

One `nvram.txt` belongs to one `disk0.img`. For a new installation take a new copy of both.

## 2. Start

1. Connect the stick, the keyboard and the mouse. A hub is allowed, also for the stick. A wireless receiver for keyboard and mouse
   counts as one device. The gamepad goes into port 1.
2. Start `mass:/PS2NT/ps2arc.elf`, for example with uLaunchELF.
3. The launcher resets the I/O processor and looks for `PS2NT.CFG` for up to 30 seconds. This normally takes a few seconds. Then the firmware
   starts what `nvram.txt` names: Windows NT setup at first, the installed Windows NT later.

You always start `ps2arc.elf`, also after the installation. When Windows NT restarts, the firmware starts again by itself.

## 3. Install Windows NT

The installation has two parts, with a restart between them. In the logs of two installations with earlier builds on
the console, the first part took 4.5 and 7 minutes; the second part took 5.5 minutes in one of them.

### 3.1 First part, you select the drivers (default)

The `nvram.txt` of the release starts setup and does nothing more. The disk that setup asks for "in drive A:" is `ps2nt-oem.img`; it is there
already. "Other" is always the marked line.

| Page | Keys |
|---|---|
| "Setup could not determine the type of computer" | ENTER (Other), ENTER (disk is in the drive), ENTER (Sony PlayStation 2) |
| "Setup could not determine the type of one or more mass storage devices" | **S**, ENTER (Other), ENTER, ENTER (PlayStation 2 disk and CD-ROM) |
| the same page again, with one driver in the list | **S**, ENTER (Other), ENTER, DOWN, ENTER (PlayStation 2 USB keyboard and mouse) |
| the same page, with two drivers in the list | ENTER |
| "Setup could not determine the type of video adapter" | ENTER (Other), ENTER, ENTER (PlayStation 2 frame buffer) |
| "Welcome to Setup" | ENTER |
| storage devices | ENTER |
| licence | PAGE DOWN to the end, F8 |
| hardware list: pointing device | UP, ENTER, ENTER (Other), ENTER, ENTER (PlayStation 2 USB mouse or gamepad) |
| hardware list: keyboard | UP, UP, UP, ENTER, ENTER (Other), ENTER, ENTER (PlayStation 2 USB keyboard) |
| hardware list | ENTER |

**Why is the keyboard on the page for storage devices?** The setup loader of Windows NT has no page for keyboard drivers. It always loads
`i8042prt.sys`, the driver of a PC keyboard controller, and the PlayStation 2 has no such controller. But it loads any driver that you
choose on the storage page. So the setup disk offers the keyboard driver there too. Without it the first part of setup has no
keyboard. The keyboard in the hardware list is a second choice: it is for the installed system.

### 3.2 First part, the firmware selects the drivers

Rename `nvram-auto.txt` to `nvram.txt` before the first start. This file has the key presses for the driver pages. The firmware reads the
text on the screen and presses the keys. This way was done only in the emulator.

1. **Do not press a key** before the page "Welcome to Setup". The pages for the computer type, two storage drivers and the video adapter
   come and go by themselves.
2. "Welcome to Setup": ENTER.
3. List of storage devices: ENTER.
4. Licence: PAGE DOWN to the end, then F8.
5. List "The above list matches my computer": **wait**. The firmware fills in the pointing device and the keyboard, which takes about one
   minute. When both lines name a PlayStation 2 driver, press ENTER.
6. Go on with [3.3 Partition](#33-partition).

### 3.3 Partition

1. The list shows C:, 16 MB. This is the small partition that a MIPS computer starts from. **Leave it as it is.** DOWN to "Unpartitioned space", ENTER.
2. File system: FAT, ENTER.
3. Folder: `\WINNT`, ENTER.
4. Setup offers a long test of the disk. ESC skips it.
5. Setup copies the files. At the end: ENTER for the restart.

### 3.4 Second part

Windows NT starts in graphics mode, with mouse and keyboard.

1. Next. Setup type: Typical. Next.
2. Your name.
3. Product key: use the key of your own copy of Windows NT.
4. Computer name. Password of the Administrator.
5. Emergency repair disk: No (drive A: cannot be written).
6. Components: Next.
7. Network: "Do not connect this computer to a network at this time". The network driver comes later ([4.3](#43-network)).
8. Time zone: Close.
9. "The system found the following video adapter": OK. On the display page 640 by 480 is set: Test, OK, wait for the test picture, Yes, OK, OK.
10. Restart. Windows NT starts. Log on with Ctrl + Alt + Delete as Administrator.

### 3.5 Drives

| Drive | What |
|---|---|
| A: | `ps2nt-oem.img`, the setup disk |
| C: | system partition, 16 MB: boot loader and HAL. Do not install programs there |
| D: | Windows NT and your programs |
| E: | the CD image (`CDROM=`) |
| F: | a second CD image, if there is a line `CDROM2=` |

### 3.6 Turn off

Start > Shut Down. Wait for "It is now safe to turn off your computer", then switch the console off by hand. Make a copy of `disk0.img` and
`nvram.txt` on a PC from time to time: that is the sure way back.

## 4. After the installation

### 4.1 Display

Control Panel > Display > Settings. Desktop area 640 by 480 or 704 by 480, 256 or 65536 colours. Choose, click **Test**, then Yes, then OK. No restart is
needed.

- 704 by 480 is shown 1:1 only with `VIDEO=480p`. In the other modes it is scaled.
- The test picture is made for 640 by 480. At 704 by 480 it has a yellow field on the right. That is normal.
- The games run faster with 256 colours.

### 4.2 Sound

1. Log on as Administrator. Control Panel > Multimedia > Devices > Add.
2. "Unlisted or Updated Driver", OK.
3. Type `A:\SOUND\PS2SND`, OK.
4. Two entries come. Choose **"PS2 sound (SPU2 wave output)"**. It installs the second one, the volume control, too.
5. **Click** "Restart Now" with the mouse. ENTER would choose "Don't Restart Now".

After the restart you hear the logon sound. The volume is in Multimedia > Audio, or in the taskbar if you turn it on there. There is WAV output only: no MIDI
and no recording.

If the driver is installed already, Windows NT says "The required ps2snd.sys driver is already on the system". Click **New**, not Current.

### 4.3 Network

`ps2arc.elf` must have been started from the stick, and `NET=0` must not be in `PS2NT.CFG`.

1. Control Panel > Network. "Windows NT Networking is not installed. Do you want to install it now?": Yes.
2. "Wired to the network": Next.
3. **Select from list**, then **Have Disk**. Type `A:\NET\PS2NET`. Choose "PS2 network adapter (ps2net)". OK, Next.
4. Protocols: TCP/IP only. Next. Services: Next, Next.
5. Setup asks for the Windows NT files. Type `E:\MIPS`.
6. DHCP: Yes, or No and then your addresses.
7. Next until the end. Workgroup: keep it. Restart.

Test it in a Command Prompt with `ipconfig /all` and `ping` to your router.

The adapter has no settings: Properties is grey on the page Adapters. To install it again: Remove, restart Windows NT, then Add > Have Disk.

### 4.4 Gamepad

A gamepad in port 1 is a mouse next to the USB mouse:

| Control | Action |
|---|---|
| left stick, d-pad | move the pointer (the d-pad gets faster while you hold it) |
| cross, circle, square | left, right, middle mouse button |
| R1, held | move slowly |
| START + SELECT, held | state report, [section 9](#9-log-file-and-state-report) |

`PADMAP=`, `PADSPEED=` and `PADMOUSE=0` change this.

## 5. Update ps2nt

1. Shut down Windows NT. Make a copy of `disk0.img` on the PC.
2. Copy the new `ps2arc.elf` and the new `ps2nt-oem.img` into the folder `PS2NT`. **Do not copy** `PS2NT.CFG`, `nvram.txt` and the empty
   disk: they are for a new installation.
3. Start Windows NT and log on as Administrator. In a Command Prompt type `A:\UPDATE`. It replaces the installed files of ps2nt that are different: disk, video,
   keyboard and mouse, network, sound, HAL. Read the text it prints.
4. Restart Windows NT.

`A:\UPDATE` keeps the first version of each file. `A:\RESTORE` and a restart bring it back.

## 6. Settings: PS2NT.CFG

A text file with lines `NAME=value`. No spaces around `=`. The names are case-sensitive. A line that starts with `#` is off. The file can have at
most 2,047 bytes. File names without `:` are in the folder of `PS2NT.CFG`.

### Files

| Line | Default | Meaning |
|---|---|---|
| `DISK=` | none; release: `disk0.img` | disk image of Windows NT, read and written |
| `CDROM=` | none; release: `NTWKS40A.ISO` | CD image, drive E: |
| `CDROM2=` | none | second CD image, drive F: |
| `OEMDISK=` | `ps2nt-oem.img` | setup disk, drive A:. `0` = no setup disk |
| `NVRAM=` | none; release: `nvram.txt` | start settings, written by the firmware. Without this line nothing is kept, and each start begins Windows NT setup from the CD |
| `LOG=` | `ps2nt-log.txt` | log file. `0` = no log file |
| `LOGMAX=` | `4096` | size in KB at which a new log file is begun |

### Network and sound

| Line | Default | Meaning |
|---|---|---|
| `NET=0` | on | the network adapter is not used |
| `SOUND=0` | on | no sound |
| `PS2SNDMS=` | `750` | how many milliseconds of sound are sent ahead (100 or more, at most 48 KB) |
| `PS2NETSPIN=` | `2` | how many milliseconds a receive call waits for the reply of the I/O processor |

### Video

[Section 8](#8-video-modes) explains the modes.

| Line | Default | Meaning |
|---|---|---|
| `VIDEO=` | `480i` (the `PS2NT.CFG` of the release sets `480p`) | `480i`, `480p`, `448p`, `720p` |
| `VIDEO_X=`, `VIDEO_Y=` | `0` | move the picture right (-160 to 160 pixels) and down (-120 to 120 lines) |
| `VIDEO_W=`, `VIDEO_H=` | full size | size of the picture in pixels and lines; the picture is scaled. Smallest: 320 and 240 |
| `VIDEO_DESKTOP=` | automatic | `448` or `480`: height of the desktop as long as you have not chosen a mode on the display page. Automatic: 448 for `448p`, else 480 |
| `VIDEO_HWPOINTER=1` | `0` | the graphics chip draws the mouse pointer: smoother |
| `VIDEO_CONFIRM=` | `0` | seconds, at most 60. A mode other than 480i must be confirmed with a button or key in this time, else 480i comes back. `0` = no question |
| `VIDEO_RATE=` | `60` | pictures per second at most: `60`, `30`, `20`, `15` |
| `VIDEO_VSYNC=0` | `1` | send the picture on the clock tick, not at the start of a new picture |
| `VIDEO_UPLOAD=tiles` | `full` | send only the changed parts (640 wide, 256 colours only). On the console this takes more CPU time than `full` |
| `PS2FBFILTER=0` | `1` | no smoothing when the picture is scaled |

### Gamepad

| Line | Default | Meaning |
|---|---|---|
| `PADMOUSE=0` | `1` | the gamepad is not a mouse (the state report with START + SELECT is then off, too) |
| `PADMAP=` | `cross=button1,circle=button2,square=button3,up=move-up,down=move-down,left=move-left,right=move-right,lstick=stick,r1=slow` | pairs `button=action`. Buttons: `select l3 r3 start up right down left r2 l1 r1 triangle circle cross square lstick rstick`. Actions: `button1 button2 button3 move-up move-down move-left move-right stick slow none`. A `PADMAP=` line replaces the whole default |
| `PADSPEED=` | `60,480,1200` | d-pad: first speed, top speed (pixels per second), time between them (ms) |

### Diagnostics

| Line | Default | Meaning |
|---|---|---|
| `DIAG=1` | off | diagnostics instead of Windows NT: units, speed of the stick, network, five test tones, picture calibration, keyboard. It makes a 4 MB file on the stick and deletes it |
| `PS2STATS=` | `0` | seconds between two groups of statistics lines in the log; `30` is a good value |
| `PS2HEART=1` | `0` | four small moving bars at the top left. They show which part still runs when the picture is frozen |
| `PS2WD=0` | `1` | no watchdog |

### Emergency switches

Use them only to find out where a fault is. The defaults are right.

| Line | Default | Meaning |
|---|---|---|
| `PS2FPFILTER=0` | `1` | the disk driver does not correct floating-point instructions ([docs/clean-port.md](docs/clean-port.md), section 6) |
| `PS2FAST=0` | `1` | all missing instructions take the slow, complete way through the emulation |
| `PS2BRPUSH=0` | `1` | the firmware asks for keyboard and mouse data; default: the I/O processor sends it |
| `PS2BPE=1` | `0` | branch prediction of the CPU on. Windows NT fails with it on the console |
| `PS2FBSCAN=1` | `0` | only with `VIDEO_UPLOAD=tiles`: reads the frame buffer without the cache |
| `PS2FB16RANGE=0` | `1` | 65536 colours: the brightest value is not stretched to full white |

### Test aids

They are for the development: `PS2OCR=` (`1`: text on the setup screen goes to the log, `2`: only while scripted keys are left; default off on the
console), `PS2SIO=1` (text output on the CPU's serial port), `PS2STRESS=` (faults on purpose, never on the console), `PS2BLKDELAY=MIN-MAX,N` (slow disk
on purpose), `PS2SNDCAP=FILE` (copy of the sound data), `PS2NETECHO=ADDRESS:PORT` and `PS2NETGW=ADDRESS` (network test of the diagnostics).

Each `PS2...` line of this section, except `PS2SNDCAP`, can also be in `nvram.txt`. That one wins.

## 7. Settings: nvram.txt

This file is the memory of the ARC firmware, as lines `NAME=value`. Windows NT setup changes it and the firmware writes it again after each
change. Normally you do not edit it.

| Line | Meaning |
|---|---|
| `OSLOADER`, `SYSTEMPARTITION`, `OSLOADPARTITION`, `OSLOADFILENAME`, `OSLOADOPTIONS` | what the firmware starts: the setup loader of the CD in the file of the release, the boot loader on the disk after the first part of setup |
| `CONSOLEIN`, `CONSOLEOUT` | keyboard and screen of the firmware |
| `AUTOLOAD`, `COUNTDOWN`, `FWSEARCHPATH` | usual ARC variables. The firmware always starts at once |
| `PS2KEYS`, `PS2KEYS2` ... `PS2KEYS9` | keys that the firmware presses while setup runs. They are used until the first gap in the numbers |
| `PS2OSKEYS`, `PS2OSKEYS2` ... `PS2OSKEYS9` | the same while the installed Windows NT starts |
| `PS2OCR=2` | the firmware reads the screen while these keys are not all sent; the key lines wait for texts |

In a key line `{text}` waits until the text is on the screen, `<WAIT n>` waits n seconds, `<ENTER>`, `<UP>`, `<DOWN>`, `<F8>` and so on are keys, `\r`
is ENTER ([firmware/README.md](firmware/README.md), "Scripted input").

Only in this file, for tests: `PS2BRSPIN=` (ms that a disk request waits before Windows NT goes on, default 2), `PS2BRINPUT=0` (an older way to
read the mouse), `PS2MOUSELOG=1` (pointer moves in the log), `PS2WATCH=` (address of a memory word to watch), `PS2APCSTUB=` (only for PCSX2),
`PS2DIAG=1` (as `DIAG=1`).

## 8. Video modes

| `VIDEO=` | Signal | Seen on the console | Remarks |
|---|---|---|---|
| `480i` (no `VIDEO=` line) | the normal NTSC TV signal, interlaced, 448 lines | yes | The 480 lines of the desktop are scaled to 448, so small text flickers a little |
| `480p` (set in the release) | progressive, 640x480 or 704x480 | yes | 1:1 picture. Needs a component cable or adapter and a display for it. A display can cut a line at the edges |
| `448p` | the 480p signal with 448 lines in the middle | yes | for displays that cut the edges of 480p |
| `720p` | 1280x720 | no | the desktop is in the middle, not bigger. The one adapter that was tried shows no 720p at all, so the mode is not verified |

**No picture?** The `PS2NT.CFG` of the release sets `VIDEO=480p`. A TV with a composite cable shows no picture in this mode. Hold any button of the gamepad (or a letter key) while `ps2arc.elf` starts. It then stays in 480i. Or delete the
`VIDEO=` line on a PC. (The rescue button was tested in the emulator only.)

**Move the picture or make it fit.** Set the `VIDEO=` mode and add `DIAG=1`. After the tests a calibration screen comes with a white frame and four coloured corners.
Without input it ends after 120 seconds.

| | Gamepad | Keyboard |
|---|---|---|
| move | d-pad | arrows |
| width | L1, R1 | Home, End |
| height | L2, R2 | Page Up, Page Down |
| desktop 640 or 704 wide | square | W |
| first values | triangle | R |
| done | START | Enter |

The screen shows the lines `VIDEO_X=`, `VIDEO_Y=`, `VIDEO_W=`, `VIDEO_H=`; they are also in the log file. Copy them into `PS2NT.CFG` and remove
`DIAG=1`. `ps2arc-diag.elf` (`make -C firmware diag`) is the same without the line `DIAG=1`.

## 9. Log file and state report

`ps2nt-log.txt` is the log of this start, `ps2nt-log.old` the one before. Only these two are kept: copy them before the next start if you want
to report a fault.

| Beginning of the line | What |
|---|---|
| `USB\|`, `IOP\|`, `nthid:` | USB devices and modules of the I/O processor |
| `bridge slot`, `ntbridge:` | files on the stick, disk and network requests |
| `DIAG\|` | what the firmware found at the start |
| `CON\|` | text on the screen of the firmware and the Windows NT loaders, also a blue screen |
| `NT\|` | files that Windows NT loads |
| `STAT\|` | statistics, with `PS2STATS=30` one group every 30 seconds |
| `WD\|` | state report |

The `STAT|` lines:

| Line | What | Normal |
|---|---|---|
| `STAT\| t` | time, emulated instructions by kind, interrupts, page faults | |
| `STAT\| trap`, `STAT\| top` | how many instructions were emulated on the fast and the full path; the addresses with the most | |
| `STAT\| not emulated` | an instruction that nobody knows | the line does not come |
| `STAT\| inp` | keyboard and mouse: age of the data | average about 5 ms, `keys lost 0` |
| `STAT\| net` | network frames and errors | `err 0`, `lost 0` |
| `STAT\| snd` | sound data | `underruns` near 0 |
| `STAT\| fp filter` | corrected sectors | `on` at the start |

**State report.** Hold START + SELECT on the gamepad, or press Ctrl + Scroll Lock. A blue box with registers and counters comes over the lower part of the picture and
goes to the log. The same keys take it away. The watchdog makes this report by itself when the clock or the I/O processor stops answering. If Windows NT
is frozen, make the report, take a photo and keep the log file.

## 10. Troubleshooting

| What you see | Cause and what to do |
|---|---|
| "PS2NT.CFG NOT FOUND after 30 s" | The stick is not readable, or there is no folder `PS2NT` with `PS2NT.CFG`. The screen lists the USB devices. Check the file system (FAT32). Try the stick directly in the console, and another stick |
| "DISK disk0.img unusable: NT is not started." | `disk0.img` is missing, empty or damaged. Unpack the ZIP again or take your copy |
| "ARC: cannot load scsi(0)cdrom(1)fdisk(0)\mips\setupldr: error 13" | There is no CD unit: the CD image is missing, or its name is not the one in the line `CDROM=`. Check that the PC does not hide a second ending such as `.iso`. The log has a line `bridge slot 1: ... cannot open` |
| the same with error 14 | The image is there but has no file `\MIPS\SETUPLDR`: it is another CD |
| "cannot load ... osloader.exe" | `nvram.txt` and `disk0.img` are not from the same installation |
| Setup from the CD starts again and again | There is no line `NVRAM=nvram.txt`, or you copied a new `nvram.txt` over the one of the installation |
| "HAL: unknown kernel build" | Another version of Windows NT (service pack, Server, other CD). Only the CD of [section 1](#1-prepare-the-stick) is supported |
| "Setup did not find a keyboard" | The keyboard driver was not chosen on the storage page. Start again; see the second **S** in [3.1](#31-first-part-you-select-the-drivers-default) |
| The automatic driver pages stop | A key was pressed too early, or the text on the screen is another one. Start again without a key press, or use the `nvram.txt` of the release |
| Black screen or "no signal" after a change of `VIDEO=` | The display does not take the mode. Rescue button: [section 8](#8-video-modes) |
| The edges of the picture are cut | `VIDEO=448p`, or calibration: [section 8](#8-video-modes) |
| Everything on the disk is slow | USB 1.1: about 0.9 MB/s at best. Look in the log for `has N fragments`: then copy the images to a freshly formatted stick. Two sticks behind one hub are slow too |
| The sound has short gaps | The stick is busy. A sound request must wait for a running disk request. Copying many files is the worst case |
| A sound ends too early | Media Player with the options `/play /close` closes the device before the end. Without `/close` it plays to the end |
| No sound after the driver installation | Restart Windows NT once. Check that `SOUND=0` is not in `PS2NT.CFG` |
| "At least one service or driver failed during system startup" | Normal when the network driver is installed and the network is off (`NET=0`, no adapter) |
| Windows NT opens the Display page after the logon | The saved mode does not exist any more, for example with an older `ps2arc.elf`. Choose a mode, Test, OK |
| Date and time are wrong | The firmware does not read the console's clock. Each start begins at the same date. Set it in Windows NT if a program needs it |
| Windows NT hangs | State report: [section 9](#9-log-file-and-state-report). Without a reaction: switch off, then keep both log files |

Hubs: one 4-port hub with the stick and a wireless receiver behind it was tested on the console and works. ps2nt has a USB driver with corrections
for this; the usual one of the PS2 SDK finds no device behind a hub, so other PS2 programs can fail there.

## 11. Known limits

- One console was tested, a slim NTSC model (SCPH-90006). PAL video modes do not exist in ps2nt.
- One CD only: Windows NT Workstation 4.0, build 1381, without a service pack.
- 32 MB of memory. The firmware and the picture take 2 MB of it.
- **Floating point.** Double precision is emulated with the IEEE rules, always rounded to nearest. The R5900 runs some single-precision instructions with another result. ps2nt
  corrects the known places in the files of the Windows NT CD; 13 of these files are on an installed system. It does not correct
  - programs that are not on this CD. Excel, for example, has 99 conversions that round in a different way;
  - files that Windows NT stores compressed (NTFS compression) or that run from a CD;
  - single-precision arithmetic itself: it rounds toward zero and has no infinity and no NaN.

  Details: [docs/fp-differences.md](docs/fp-differences.md).
- The CPU has no LL/SC. Each critical section and each interlocked operation of Windows NT is an emulated instruction, so programs with many of them
  are slow.
- No software power-off, no clock, no hot removal of the stick: Windows NT runs from it.
- The network works only when ps2arc is started from the stick. The driver looks for frames every 10 ms.
