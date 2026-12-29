# ps2nt

ps2nt runs Windows NT 4.0 Workstation for MIPS on a PlayStation 2.

The CPU of the console (R5900) is not the CPU that Windows NT expects (R4000). The console also has no ARC firmware. ps2nt supplies
the missing parts: a firmware, an emulator for the missing instructions, a HAL and drivers. You install Windows NT from the original
Microsoft CD image. ps2nt does not change the files on the CD image or on the installed disk.

This is a hobby project. It was tested on one console (slim, model SCPH-90006).

![Windows NT 4.0 System Properties on the PlayStation 2: MIPS-R4000, SONY-PS2, 32,768 KB RAM](docs/desktop.png)

*Picture from the video output of the console.*

## Status

| Function | Works |
|---|---|
| Installation from the original CD image [1] | ✅ |
| Desktop, logon, restart, shut down | ✅ |
| USB keyboard and mouse, USB hub, gamepad as a mouse | ✅ |
| Network | ✅ |
| Sound | ✅ |
| Video, up to 480p [2] | ✅ |
| DOOM and other games (see [apps](#games)) | ✅ |
| Microsoft Word 6.0a, Internet Explorer 3 [3] | ✅ |
| 2D and 3D acceleration | ❌ |
| MIDI, and music in the games | ❌ |
| Clock of the console (Windows NT starts with a fixed date) | ❌ |
| DVD drive | ❌ |
| Internal hard disk | ❌ |
| Memory cards | ❌ |

A ✅ means that the function was seen on the real console. These items were seen only in the emulator (a patched PCSX2):

1. The installation where the firmware selects the drivers (`nvram-auto.txt`). On the console, the drivers were selected by hand,
   which is the default ([USING.md, section 3.1](USING.md#31-first-part-you-select-the-drivers-default)).
2. The 720p mode. The one display that was tried showed no picture. The button that forces 480i at the start is also in this group.
3. Microsoft Excel 5.0.

## Use

See [USING.md](USING.md).

## Build

See [BUILDING.md](BUILDING.md).

## How it works

See [docs/README.md](docs/README.md).

## Games

The folder `apps/` contains the source code of four games as Windows NT MIPS programs: [DOOM](apps/doom/README.md),
[Quake](apps/quake/README.md), [Duke Nukem 3D](apps/duke3d/README.md) and [Wolfenstein 3D](apps/wolf3d/README.md). The repository and
the releases contain no game data and no game programs. [BUILDING.md](BUILDING.md#7-games) tells you how to build the games and
which shareware file each game needs.

## Credits

- [ps2sdk](https://github.com/ps2dev/ps2sdk) and the ps2dev toolchain: libraries, IOP modules, compilers
- [PCSX2](https://github.com/PCSX2/pcsx2): the emulator. Our patches are in `patches/pcsx2`
- Berkeley SoftFloat 3e by John R. Hauser: double-precision arithmetic
- [doomgeneric](https://github.com/ozkl/doomgeneric), [quakegeneric](https://github.com/erysdren/quakegeneric),
  [Wolf4SDL](https://github.com/KS-Presto/Wolf4SDL), [Chocolate Duke3D](https://github.com/fabiensanglard/chocolate_duke3D): the games
- Ken Silverman: the BUILD engine of Duke Nukem 3D
- id Software and 3D Realms: they published the source code of these games

## Licence

Our code: [MIT](LICENSE). The games, SoftFloat, the PCSX2 patches and the ps2sdk parts have their own licences. See
[THIRD-PARTY.md](THIRD-PARTY.md).

## Disclaimer

Microsoft and Sony have no connection with ps2nt and did not approve it. Windows and Windows NT are trademarks of Microsoft.
PlayStation is a trademark of Sony.

The repository and the releases contain no Microsoft or Sony files, no BIOS, no CD image and no product key. The headers in `ntsdk/`
are our own text. They describe public interfaces of Windows NT. Some tables contain the single instruction words that ps2nt changes
in memory ([THIRD-PARTY.md](THIRD-PARTY.md#microsoft-files)).

You must have your own licensed copy of Windows NT 4.0 Workstation. You use ps2nt at your own risk.
