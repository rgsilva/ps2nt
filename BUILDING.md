# Building ps2nt

1. [What you need](#1-what-you-need)
2. [Build a release](#2-build-a-release)
3. [Make targets](#3-make-targets)
4. [The Windows NT CD image](#4-the-windows-nt-cd-image)
5. [The patched PCSX2](#5-the-patched-pcsx2)
6. [Checks and single runs](#6-checks-and-single-runs)
7. [Games](#7-games)
8. [Repository layout](#8-repository-layout)

Everything here was done on Ubuntu 24.04 (x86-64, 8 threads). Other systems were not tried.

## 1. What you need

| For | You need |
|---|---|
| `make`, `make release`, `make test`, the games | the packages below, Docker, the PS2 SDK. **No** Windows NT file, no DDK, no SDK of Microsoft, no PCSX2, no BIOS |
| the checks in the emulator | also: the patched PCSX2 ([section 5](#5-the-patched-pcsx2)), a BIOS dump of your own console, your Windows NT CD image ([section 4](#4-the-windows-nt-cd-image)) and a few packages |

**Packages for the build:**

```
sudo apt install make git ca-certificates python3 patch gcc libc6-dev \
    gcc-mipsel-linux-gnu binutils-mipsel-linux-gnu mtools dosfstools
```

Versions that were used: gcc-mipsel-linux-gnu 12.4.0, binutils 2.42, mtools 4.0.43, dosfstools 4.2, Python 3.12, gcc 13.3. Python needs no
extra package. The list was checked in an empty Ubuntu 24.04 container with everything that does not need Docker: HAL, drivers, setup
disk, release folder, `make test` and the four games.

**Docker** for the PS2 side. Your user must be able to run `docker` without `sudo`.

**The PS2 SDK (ps2dev):**

```
tools/get-ps2dev.sh
```

There are two compilers. The NT side (HAL, drivers, programs) uses the `mipsel-linux-gnu-gcc` of the distribution and our own linker,
[`tools/ntpe`](tools/ntpe/README.md), which makes Windows NT MIPS files from the GCC objects. The PS2 side (`firmware/`, `emu/`, `iop/`,
`probes/`) uses the ps2dev toolchain:

- The compilers run in the Docker image `ps2dev/ps2dev:v2.0.0` (GCC 15.2). The Makefiles call them through the links
  `tools/mips64r5900el-ps2-elf-*`, which point to the script `tools/ps2dev-docker`. It mounts the project folder at the same path in the container.
- `tools/get-ps2dev.sh` pulls the image and copies `/usr/local/ps2dev` (about 700 MB) from it to `tools/ps2dev`: headers, libraries, IOP modules. It is ignored by git.
- `PS2DEV=/path` takes another copy, `PS2DEV_IMAGE=` another image. Use the version above: the IOP modules in `ps2arc.elf` come from it, and
  our USB patch is made for its ps2sdk commit.

The first build needs the network once more: `iop/usbd-ps2nt` gets the source of the USB module from the ps2sdk repository on GitHub (one fixed commit) and applies
our patch.

## 2. Build a release

```
git clone <address of this repository> ps2nt
cd ps2nt
tools/get-ps2dev.sh
make release
make test
```

`make release` makes `out/release/PS2NT/`, the folder for the USB stick ([README.md](README.md#quick-start-from-a-release)). On the test computer it took a little more than one
minute in a new clone, `make test` 15 seconds. To use the result, add your CD image and go on with [USING.md](USING.md).

## 3. Make targets

In the project folder:

| Target | What | Needs, besides the build packages |
|---|---|---|
| `make`, `make all` | IOP modules, `firmware/ps2arc.elf`, `firmware/ps2arc-diag.elf`, HAL, drivers, setup disk `out/ps2nt-oem.img` | |
| `make build` | the same without the diagnostics ELF | |
| `make release` | `out/release/PS2NT/` | |
| `make test` | host tests: instruction emulator, Windows NT linker, floating-point tables, USB input, USB hub simulation | with the CD image: 7 more tests (needs `isoinfo`, `cabextract`). Without it they are skipped |
| `make cd` | finds the CD image and compares its SHA-256 | CD image |
| `make check` | `make test` and the short runs in PCSX2, about 30 minutes | CD image, PCSX2, BIOS |
| `make check-install` | the whole installation, the installed system, the network; more than 1 hour | the same and your product key |
| `make clean` | | |

In the folders:

| Target | What | Needs |
|---|---|---|
| `make -C firmware` | `ps2arc.elf`. Variables: `ARCTRACE=0`, `PAUSE=N`, `KEYS=`, `USBD=stock` (head of `firmware/Makefile`) | |
| `make -C firmware diag` | `ps2arc-diag.elf`: hardware diagnostics, does not start Windows NT | |
| `make -C firmware check` | self test of the instruction emulator on the emulated EE, then the diagnostics ELF; 3 minutes | PCSX2, BIOS. **No CD image** |
| `make -C hal` | `hal/build/halps2.dll` | |
| `make -C hal check` | setup from the CD to the page "Welcome to Setup"; 1.5 minutes | CD image, PCSX2, BIOS |
| `make -C drivers` | the drivers | |
| `make -C drivers check` | automatic driver pages, to the partition page; 3 minutes | CD image, PCSX2, BIOS |
| `make -C drivers check-stop` | blue screen, disk requests that wait | the same |
| `make -C iop` | the IOP modules | |
| `make -C iop check` | driver pages by hand on the USB keyboard, to the partition page | CD image, PCSX2, BIOS |
| `make -C iop check-mass`, `check-mass-diag` | setup and the diagnostics ELF from an image of a USB stick | the same |
| `make -C iop check-install` | as `make check-install` | the same and your product key |
| `make -C iop/nthid test`, `make -C iop/usbd-ps2nt test`, `make -C emu/tests` | single host tests | |
| `make -C ntsdk`, `make -C ntsdk urttest` | runtime for our Windows NT programs; its host test | |
| `make -C apps/NAME`, `... zip`, `... scan` | a game: [section 7](#7-games) | `zip`: the game data |

## 4. The Windows NT CD image

The checks need your own CD image of Windows NT Workstation 4.0. It is not in the repository.

- Put it into the project folder with the name `NTWKS40A.ISO` (or `.iso`), or set `NTCD=/path/to/image`. It is ignored by git and never changed.
- `make cd` compares the SHA-256 with `99f3ae39b3eff0d4ff617af97f4639969fd628ef92366cde9fd7a9f4032a527d`. Another image gives a warning. The kernel
  patches and the floating-point table are made for the files of this CD ([docs/kernel-builds.md](docs/kernel-builds.md)).
- Only for special tools: `7zip` (`tools/fpscan/fpscan.py expand`, the generator of the floating-point table), `gdisk` (stick images with a GPT).
- The scripts take single files from the image when they need them and keep them in `nt/` (ignored by git).
- For `make check-install` write your product key into `nt/cdkey-wks.txt`: one line, the three fields with `-OEM-` or `-` between them, as
  `11111-OEM-1111111-11111`.

`make release` never uses the image.

## 5. The patched PCSX2

A normal PCSX2 cannot run ps2nt. It does not raise many exceptions of the real CPU: a missing instruction gives no exception, an invalid or write-protected page gives none, and the
address space number of the TLB is ignored. ps2nt needs exactly these exceptions. The seven patches in
`patches/pcsx2/` bring the EE **interpreter** to the behaviour that we measured on the console with the programs in `probes/`: missing instructions, TLB, timer interrupt,
floating point. The recompiler is not changed and cannot be used, so the emulation is slow. [tools/pcsx2/README.md](tools/pcsx2/README.md) describes each patch.

```
APT=1 tools/pcsx2/build-patched.sh          # the first time: also installs the packages for PCSX2 (sudo without a password)
tools/pcsx2/build-patched.sh                # later
ln -s /path/to/your/bios tools/pcsx2/bios   # folder with the BIOS files of your own console
sudo apt install xvfb libx11-6 libxtst6 cabextract genisoimage fdisk
```

- The script clones PCSX2 at the tag v2.9.12 into `tools/pcsx2-src`, applies the patches, builds the libraries that PCSX2 needs (Qt and others, about 40 minutes) into
  `tools/pcsx2-work`, and then PCSX2 itself (about 6 minutes). Both folders are ignored by git. `PCSX2_SRC=` and `PCSX2_WORK=` put them elsewhere.
- PCSX2 needs a BIOS. Dump it from your own console. It is not included and only linked, never copied.
- The scripts make their PCSX2 settings (`tools/pcsx2/data-*`) by themselves, with `tools/pcsx2/mkconfigs.sh`.

The complete script was not run again from zero for this document. What was checked: the patches apply to a new clone of the tag, and the result is the source
tree of the PCSX2 that the checks use.

The emulator and the console are not equal. PCSX2 has no USB hub, no cache faults, other timing, and its speed says nothing about the console. The real console is
the reference.

## 6. Checks and single runs

All runs of Windows NT go through one script, `iop/tools/nt.sh`:

```
NEW=1 iop/tools/nt.sh first setup-only.steps     # new disk, first part of setup, automatic driver pages
```

It makes a folder `iop/build/first/` with the files of a release, starts PCSX2 on an invisible display (Xvfb), and gives it to
`iop/tools/live.py`. This program reads the log and, over a socket of PCSX2, the picture of Windows NT. It finds texts in the picture, and it sends keys and mouse moves. What it does
is in a *steps file*, for example:

```
key SCR|    Welcome to Setup. => +1 Return      # wait for this log line, wait 1 s, press ENTER
@wait Click the kind of Setup you prefer        # wait until the text is on the screen
@click Yes
@type notepad\n
@shot desk-02-notepad                           # picture live/desk-02-notepad.png
```

The steps files are in `iop/tools/steps/`; the head of `live.py` lists all commands. Results of a run in `iop/build/NAME/`:

| File | What |
|---|---|
| `live.out` | the steps and when they were done |
| `log.txt`, `live/live.log` | log of ps2nt; the same with all lines of PCSX2 |
| `live/*.png` | pictures. `live/latest.png` is a new one every minute |
| `ctl` | write steps into this file while the run goes on, to control it by hand |

`make check-install` keeps the installed disk in `iop/build/base/`. Later runs start from a copy of it:

```
iop/tools/nt.sh try1 -                                  # start the installed system, no steps; control it with iop/build/try1/ctl
CFG='VIDEO=480p' iop/tools/nt.sh try2 installed.steps   # another line for PS2NT.CFG
MASS=1 iop/tools/nt.sh try3 -                           # from an image of a USB stick
```

The head of `nt.sh` lists all variables: disk size, network, files to copy into and out of Windows NT, time limits.

One ELF without Windows NT:

```
make -C probes/r59emu
tools/pcsx2/mkconfigs.sh
python3 tools/pcsx2/runelf.py probes/r59emu/r59emu.elf --mode patched --until "R59EMU END" --log $PWD/r59emu.log
```

A check that says PASS has seen its log lines. Look at the pictures too: the scripts cannot see everything.

## 7. Games

The games are normal Windows NT MIPS programs. They need only the packages for the NT side, no Docker and no PS2 SDK.

```
make -C ntsdk            # runtime, once
make -C apps/doom        # apps/doom/build/doom.exe
make -C apps/doom zip    # apps/doom/build/doom.zip with the game data
```

The game data is not in the repository. Take the shareware packages of the publishers. The names on the PC must be as in the table (upper and lower case
matter). The README of each game says in which package the file is.

| Game | Folder for the data | File | Bytes | MD5 |
|---|---|---|---|---|
| DOOM, shareware 1.9 | `apps/doom/wad/` | `doom1.wad` | 4,196,020 | `f0cefca49926d00903cf57551d901abe` |
| Quake, shareware 1.06 | `apps/quake/id1/` | `pak0.pak` | 18,689,235 | `5906e5998fc3d896ddaf5e6a62e03abb` |
| | | `slicnse.txt` (optional) | 10,036 | `5450cdeca31e270a64fc64e1b52a25a6` |
| Duke Nukem 3D, shareware 1.3D | `apps/duke3d/data/` | `DUKE3D.GRP` | 11,035,779 | `c03558e3a78d1c5356dc69b6134c5b55` |
| | | `LICENSE.TXT` (optional) | 9,108 | `583bf2a6cb3d404a21c2205041c45481` |
| Wolfenstein 3D, shareware 1.4 | `apps/wolf3d/data/` | `audiohed.wl1` | 1,156 | `58aa1b9892d5adfa725fab343d9446f8` |
| | | `audiot.wl1` | 132,613 | `4b6109e957b584e4ad7f376961f3887e` |
| | | `gamemaps.wl1` | 27,425 | `30fecd7cce6bc70402651ec922d2da3d` |
| | | `maphead.wl1` | 402 | `7b6dd4e55c33c33a41d1600be5df3228` |
| | | `vgadict.wl1` | 1,024 | `76a6128f3c0dd9b77939ce8313992746` |
| | | `vgagraph.wl1` | 326,568 | `74decb641b1a4faed173e10ab744bff0` |
| | | `vgahead.wl1` | 471 | `61bf1616e78367853c91f2c04e2c1cb7` |
| | | `vswap.wl1` | 742,912 | `6efa079414b817c97db779cecfb081c9` |
| | | `vendor.doc` (optional) | 3,936 | `1a7e37f0c0a8f009c1461381fe1757d5` |

The Makefiles do not compare the checksums. Built programs: `doom.exe`, `quake.exe`, `duke3d.exe`, `wolf3d.exe` in `apps/NAME/build/`.

Unpack the ZIP file into a folder on D: of Windows NT, for example over the network or from a second CD image (`CDROM2=`). The `README.TXT` in it has the keys and
options. In the emulator, `PUTDIR=GAMES PUT="apps/doom/build/doom.exe apps/doom/wad/doom1.wad" iop/tools/nt.sh doom apps/doom/test/doom.steps` copies the files to
`D:\GAMES` and starts the game.

Licences: GPL version 2, for Duke Nukem 3D also the BUILD licence. Read [THIRD-PARTY.md](THIRD-PARTY.md#if-you-pass-on-built-files) before you pass on a built game.

## 8. Repository layout

| Folder | What |
|---|---|
| `firmware/` | `ps2arc.elf`: launcher and resident ARC firmware |
| `emu/` | r59emu, the emulator for the instructions that the R5900 does not have; host tests |
| `hal/` | the HAL, `halps2.dll` |
| `drivers/` | Windows NT drivers: `ps2disk`, `ps2vid`, `ps2kbd`, `ps2net`, `ps2snd` |
| `iop/` | IOP modules; `iop/tools`: runs and checks in PCSX2 |
| `ntsdk/` | our headers, import definitions and runtimes for Windows NT 4.0 MIPS |
| `apps/` | games, notes about Excel and Word |
| `probes/` | programs that measure the hardware, with the results of the console |
| `patches/` | the patches for PCSX2 |
| `tools/` | Windows NT linker, kernel table, floating-point scanner, setup disk, disk and stick images, release, PCSX2 |
| `docs/` | deeper documents, [index](docs/README.md) |
| `licenses/` | licence texts of parts that others wrote |

Not in git: `NTWKS40A.ISO`, `nt/`, `ddk/`, `sdk/` (Microsoft files of your own; `ddk/` and `sdk/` only for tests that compare our headers with the original ones), `tools/ps2dev`,
`tools/pcsx2-src`, `tools/pcsx2-work`, `tools/pcsx2/bios`, the game data, `build/` and `out/` folders.
