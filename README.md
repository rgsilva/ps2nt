# ps2nt

ps2nt runs the stock Windows NT 4.0 Workstation for MIPS on a retail PlayStation 2. The console's CPU (R5900) is not an R4000 and the
machine has no ARC firmware, so ps2nt brings its own firmware, an emulation layer for the missing instructions, a HAL and drivers.
Windows NT is installed from the unmodified Microsoft CD image, and no Microsoft file is changed on the CD or on the installed disk.

It is a hobby project. It was tested on one console.

![Windows NT 4.0 System Properties on the PlayStation 2: MIPS-R4000, SONY-PS2, 32,768 KB RAM](docs/desktop.png)

*Captured from the video output of the console.*

![How the pieces talk](docs/architecture.svg)

## Status

"Console" means: seen on a real PlayStation 2. "Emulator" means: seen in our patched PCSX2.

| What | Console | Emulator |
|---|---|---|
| Installation from the unmodified CD image with the setup disk `ps2nt-oem.img` (the way of this release) | yes | yes, to the desktop |
| Installation from zero with an earlier build (it needed a modified CD image) | yes, from a USB stick | yes |
| Desktop, logon, restart, shut down | yes | yes |
| USB keyboard and mouse (also one wireless receiver for both), USB hub, receiver unplugged and plugged in again | yes | no hub and no hot-plug in PCSX2 |
| Gamepad as a mouse | yes | yes |
| Video 480i, 480p, 448p; 640x480 and 704x480 desktop; 256 and 65536 colours | yes | yes |
| Video 720p | no picture on the one display chain that was tried | yes |
| Network: built-in adapter of the slim console, DHCP, TCP/IP | yes, also Internet Explorer | yes (no ping reply, no DNS reply on the test computer) |
| Sound: WAV output, volume control | yes | yes |
| Correction of floating-point code while Windows NT reads its files | yes | yes |
| Driver update with `A:\UPDATE` | yes | yes |
| DOOM, Quake, Duke Nukem 3D, Wolfenstein 3D (our builds, sound effects) | yes | yes |
| Microsoft Word 6.0a for Windows NT MIPS | yes | yes, on an earlier build |
| Microsoft Excel 5.0 for Windows NT MIPS | not tried | yes, on an earlier build |

What does not exist: 2D or 3D acceleration, 32-bit colour, MIDI and recording, music in the games, power-off by software, the
console's clock (Windows NT starts at a fixed date), DVD drive, internal hard disk, memory card. Service packs, Windows NT Server and
other languages were not tried with this release.

Measured on the console: the USB 1.1 stick reads about 860 to 890 KB/s and writes about 750 KB/s. Quake `timedemo demo1`: 31 frames per
second (320x200 shown as 640x400, a build without sound). An emulated LL/SC pair costs about 600 CPU cycles, a double-precision add about 750 (full path; frequent
instructions have a faster one).

## What you need

- **A PlayStation 2 that can start homebrew** (for example with uLaunchELF). Tested: one slim NTSC console, model SCPH-90006. Other models are unknown.
- **A USB stick**, FAT32, 2 GB or more. Everything is on it: firmware, disk image, CD image.
- **A USB keyboard and a USB mouse.** The console has two ports and the stick takes one: use a receiver for both, or a hub. The gamepad also
  works as a mouse.
- **Your own Windows NT 4.0 Workstation CD image** with the MIPS files, and your own product key. It is not included and we do not say
  where to get it. ps2nt knows one CD: volume label `NTWKS40A`, 601,303,040 bytes, file name on the stick `NTWKS40A.ISO`, SHA-256
  `99f3ae39b3eff0d4ff617af97f4639969fd628ef92366cde9fd7a9f4032a527d`.
- Optional: a network cable; a component cable and a 480p display for the progressive video modes.

## Quick start from a release

Copy the folder `PS2NT` to the root of the stick. Unpack one of the two disk files, and add your CD image:

```
PS2NT/
  ps2arc.elf         the program that you start: launcher, firmware, IOP modules
  ps2nt-oem.img      setup disk with the HAL and all drivers; drive A: in Windows NT
  PS2NT.CFG          settings (text file)
  nvram.txt          start settings; the firmware chooses the drivers in Windows NT setup
  nvram-manual.txt   the same, but you choose the drivers (rename it to nvram.txt)
  disk0-512mb.zip    empty hard disk of 512 MB: unpack it, you get disk0.img
  disk0-1gb.zip      the same with 1 GB: take one of the two
  licenses/          licences of the parts
  disk0.img          (you unpack it)
  NTWKS40A.ISO       (you add it)
```

Start `mass:/PS2NT/ps2arc.elf` on the console. Windows NT setup begins. [USING.md](USING.md) has the installation step by step, all
settings, drivers after the installation, and troubleshooting.

## How it works

1. **Launcher.** `ps2arc.elf` starts as a normal PS2 program. It loads modules into the I/O processor (IOP): USB, file system, network, sound,
   and `ntbridge`, a server for all of them. Then it takes the main CPU (EE) away from Sony's kernel.
2. **Firmware.** The second part of `ps2arc.elf` stays in memory. To the Windows NT loaders it is the ARC firmware of a MIPS computer.
   Its exception vectors give Windows NT the interrupts of an R4000, and [r59emu](emu/README.md) emulates what the R5900 does not have: LL/SC,
   64-bit multiply and divide, all double-precision floating point.
3. **HAL.** `halps2.dll` changes about 50 instruction words of the loaded kernel in memory, mostly for software interrupts, which the
   R5900 does not have. The kernel file stays as it is.
4. **Drivers.** Disk, video, keyboard and mouse, network, sound. They are thin: they call the firmware, and the firmware calls the IOP.
   The disk driver also corrects floating-point instructions that the R5900 runs with another result, while Windows NT reads its files.
5. **Video.** The graphics chip has no frame buffer that the CPU can use. Windows NT draws into normal memory and the firmware sends the
   picture to the chip 60 times per second.

Deeper documents: [docs/README.md](docs/README.md). The main ones are
[how the installation from the stock CD works](docs/clean-port.md), [the kernel patches](docs/kernel-patches.md) and
[floating-point differences](docs/fp-differences.md). Each source folder has a README that is an engineering record:
[firmware](firmware/README.md), [emu](emu/README.md), [hal](hal/README.md), [drivers](drivers/README.md), [iop](iop/README.md).

## Building

Linux, Docker, a MIPS cross compiler from the distribution, Python. No Windows NT file, DDK or SDK is needed:

```
tools/get-ps2dev.sh     # once: PS2 SDK from the ps2dev Docker image
make release            # out/release/PS2NT/
make test               # host tests
```

[BUILDING.md](BUILDING.md) has the packages, the make targets, the patched PCSX2 for the checks, and the games.

## Games

`apps/` has four games as Windows NT MIPS programs: [DOOM](apps/doom/README.md), [Quake](apps/quake/README.md),
[Duke Nukem 3D](apps/duke3d/README.md) and [Wolfenstein 3D](apps/wolf3d/README.md). They are source code only: no game data and no built
game is in the repository or in a release. [BUILDING.md](BUILDING.md#7-games) says how to build them and which shareware file each one needs.
[apps/office](apps/office/README.md) has notes about Excel 5.0 and Word 6.0a.

## Credits

- [ps2sdk](https://github.com/ps2dev/ps2sdk) and the ps2dev toolchain: libraries, IOP modules, compilers
- [PCSX2](https://github.com/PCSX2/pcsx2): the emulator; our patches are in `patches/pcsx2`
- Berkeley SoftFloat 3e by John R. Hauser: double-precision arithmetic
- [doomgeneric](https://github.com/ozkl/doomgeneric), [quakegeneric](https://github.com/erysdren/quakegeneric),
  [Wolf4SDL](https://github.com/KS-Presto/Wolf4SDL), [Chocolate Duke3D](https://github.com/fabiensanglard/chocolate_duke3D): the games
- Ken Silverman: the BUILD engine of Duke Nukem 3D
- id Software and 3D Realms, who published the source code of these games

## Licence

Our own code: [MIT](LICENSE). The games, SoftFloat, the PCSX2 patches and the ps2sdk parts have their own licences: see
[THIRD-PARTY.md](THIRD-PARTY.md).

## Disclaimer

ps2nt is not affiliated with, or approved by, Microsoft or Sony. Windows and Windows NT are trademarks of Microsoft; PlayStation is a
trademark of Sony. The repository and the releases contain no Microsoft or Sony files, no BIOS, no CD image and no product key. The headers in `ntsdk/`
are our own and describe public interfaces of Windows NT. Tables have the single instruction words that ps2nt changes in memory
([THIRD-PARTY.md](THIRD-PARTY.md#microsoft-files)). You need your own licensed copy of Windows NT 4.0 Workstation. Use ps2nt at your own risk.
