# Licences

The code that was written for ps2nt is under the [MIT licence](LICENSE). This file lists everything in the repository, and in the
built files, that is under another licence or that came from somewhere else.

## In the repository

| Path | What | Licence | Text |
|---|---|---|---|
| `emu/softfloat/` | part of Berkeley SoftFloat 3e, with small changes | BSD, 3 clauses | [`emu/softfloat/COPYING.txt`](emu/softfloat/COPYING.txt) |
| `iop/usbd-ps2nt/usbd-ps2nt.patch` | changes of the ps2sdk module `usbd` | Academic Free License 2.0 (as ps2sdk) | [`licenses/AFL-2.0.txt`](licenses/AFL-2.0.txt) |
| `patches/pcsx2/` | changes of PCSX2 2.9.12 | GPL, version 3 or later (as PCSX2) | `COPYING.GPLv3` in the PCSX2 source |
| `apps/doom/` | doomgeneric / Chocolate Doom (id Software's DOOM), changed, with our Windows layer | GPL, version 2 | [`apps/doom/src/LICENSE`](apps/doom/src/LICENSE) |
| `apps/quake/` | quakegeneric / id Software's WinQuake, changed, with our Windows layer | GPL, version 2 | [`apps/quake/src/LICENSE`](apps/quake/src/LICENSE) |
| `apps/wolf3d/` | Wolf4SDL (id Software's Wolfenstein 3D), changed, with our Windows layer | GPL, version 2 (upstream also offers id Software's own licence; ps2nt takes the GPL) | [`apps/wolf3d/src/license-gpl.txt`](apps/wolf3d/src/license-gpl.txt) |
| `apps/duke3d/Game/`, `apps/duke3d/win32/` | Chocolate Duke3D (3D Realms' Duke Nukem 3D), changed, with our Windows layer | GPL, version 2 | [`apps/duke3d/COPYING`](apps/duke3d/COPYING) |
| `apps/duke3d/Engine/` | Ken Silverman's BUILD engine, as changed by Chocolate Duke3D and by us | BUILD licence: free of charge only, distribution over the Internet only, no commercial use | [`apps/duke3d/BUILDLIC.TXT`](apps/duke3d/BUILDLIC.TXT) |
| `apps/duke3d/Engine/src/windows/inttypes.h`, `stdint.h` | C99 headers by Alexander Chemeris | BSD, 3 clauses | in the files |

"Build Engine & Tools" Copyright (c) 1993-1997 Ken Silverman. Ken Silverman's official web site: "http://www.advsys.net/ken".

Some files in the folders of the games have other copyright holders; their notices are in the files.

The games are linked with our runtime (`ntsdk/`) and our common code (`apps/common/`). Both are MIT, which can be combined with the GPL.
`ntsdk/urt/mathf.c` follows the Cephes library (S. L. Moshier) for its polynomials, `ntsdk/urt/int64.c` follows algorithms of the book
"Hacker's Delight".

The commit of each upstream project is in the README of each game and in `iop/usbd-ps2nt/README.md`.

### Microsoft files

There is no Microsoft program, library, font, setup script or header file in the repository, and none in a release. These parts have to do
with Microsoft files:

- `tools/ntpatch/ntoskrnl-0013fb59.patches`, `docs/kernel-patches.md` and `drivers/ps2disk/fptable.h` have the single instruction words that
  ps2nt changes in memory, with addresses and hashes.
- `ntsdk/` has our own headers. They describe public interfaces of Windows NT: names, structures, constants, and the names and ordinals that
  the libraries export. A line that is only such a declaration can be the same as in a Microsoft header.
- The setup files of `tools/mkoem` are our own text. Section names, commands and registry names are the ones that Windows NT asks for, and
  `net/oemsetup.inf` calls `utility.inf` and `subroutn.inf` of the installed Windows NT. `tools/mkoem/samelines.py` compares a file with a
  Microsoft one.
- `probes/cp0probe2` and `probes/cp0probe3` test some kernel functions. `make` takes them from your own CD image; the result is ignored by git.
- Documents quote single instructions, addresses and messages.

There is no Sony file in the repository.

## In the built files

**`ps2arc.elf`** (and `ps2arc-diag.elf`) is our code together with:

| Part | From | Licence |
|---|---|---|
| IOP modules `iomanX`, `bdm`, `bdmfs_fatfs`, `usbmass_bd`, `sio2man`, `padman`, `ps2dev9`, `netman`, `smap`, `libsd` (freesd) | ps2sdk | Academic Free License 2.0. `bdmfs_fatfs` has the FatFs library by ChaN in it, with its own free licence |
| IOP module `usbd` | ps2sdk with our patch | Academic Free License 2.0 |
| IOP module `audsrv` | ps2sdk | **GNU Library General Public License, version 2** |
| EE libraries (kernel, graph, patches, start-up code) | ps2sdk | Academic Free License 2.0 |
| C library and compiler support code | newlib and libgcc of the ps2dev toolchain | newlib: several BSD-type licences; libgcc: GPL with the runtime library exception |
| SoftFloat | `emu/softfloat/` | BSD, 3 clauses |

ps2sdk: Copyright 2001-2004, ps2dev, <http://www.ps2dev.org>. The source is at <https://github.com/ps2dev/ps2sdk>, commit
`b12f8af37bd42ec13b1bafb7ab6e7bdcfb4b683b`. The modules are taken unchanged from the Docker image `ps2dev/ps2dev:v2.0.0`, except `usbd`.

**`ps2nt-oem.img`** has only our drivers, our HAL and the setup files of `tools/mkoem`.

**The games** (`doom.exe`, `quake.exe`, `wolf3d.exe`, `duke3d.exe`) are under the licences of their folders and also have SoftFloat in
them. They are not part of a ps2nt release.

## If you pass on built files

**A ps2nt release** (`make release`) must carry the notices. The folder `PS2NT/licenses/` has them: this file, the MIT licence, the
Academic Free License 2.0, the GNU Library General Public License 2 and the SoftFloat licence. Keep the folder with the files. For
`audsrv` the receiver must also be able to get the source and to put a changed version in: the source is at the address above, and
`make -C firmware` builds `ps2arc.elf` with the `audsrv.irx` that is in the SDK folder.

**A game**: add the licence text of its folder and say where the source is. `doom.zip` and `quake.zip` do not have the GPL text in them;
`wolf3d.zip` and `duke3d.zip` do. For Duke Nukem 3D read both licences first: the BUILD licence has limits that the GPL does not have
(no commercial use, Internet only). The shareware data has its own terms, in the package it comes from.
