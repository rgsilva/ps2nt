# Wolfenstein 3D for Windows NT 4.0 MIPS (ps2nt)

A native Win32 GUI program (MIPS code, PE machine 0x166) that runs Wolfenstein 3D (shareware
episode 1) on our NT-on-PS2. Built on Linux with `tools/ntpe` (GCC + ntlink, user mode, see
`tools/ntpe/README.md` "User mode"). Integer only (`--float soft`): no FPU instruction in the EXE.
Digitized sounds and PC speaker sounds (waveOut); no AdLib sounds, no music.

## Source

- `src/`: Wolf4SDL (https://github.com/KS-Presto/Wolf4SDL), upstream commit
  `dc8b250af35fb0ace68db5eb879490b50068c20e` (2024-05-20). This version of Wolf4SDL is plain C
  (C99, SDL 2): our GCC has no C++ compiler (`cc1plus` is not installed), so the C version is the
  right base. Taken: all `.c`/`.h`/`.inc` of the top folder, `license-gpl.txt`, `license-id.txt`,
  `README.TXT` (as `README-Wolf4SDL.TXT`), `Changes.txt`. Not taken: the OPL emulators
  (`mame/`, `dosbox/`), the other platforms, project files.
- Licence: the Wolfenstein 3D source is "at your choice" under id's original licence
  (`license-id.txt`) or the GPL version 2 (`license-gpl.txt`); we use the GPL (it is the only
  free one, and we take neither OPL emulator). The zip has `COPYING.TXT` = `license-gpl.txt`.
- Changes to upstream files (marked `ps2nt` in the code):
  - `src/version.h`: shareware v1.4 (`UPLOAD` on, `GOODTIMES` off).
  - `src/id_vl.c`: default 320x200; the SDL "screen" surface is 8-bit (the 2x scaling and the
    palette are done by our blit, no 32-bit copy).
  - `src/wl_main.c`: `main` is `wolf_main` (our `WinMain` calls it).
  - `src/wl_draw.c`: `CalcRotate` (which of 8 sprite views to draw) in integer math instead of a
    double division per visible sprite. The result can differ by one degree from the double
    version near a view boundary (only which sprite view is drawn, not game logic).
  - `src/id_sd.c` is not built: `win32/sdsnd.c` replaces it.
  - `src/wl_main.c`: the music byte of CONFIG.WL1 (there is no music mode) tells a file of this build
    (1) from one of the first builds without sound (0): with 0 both sound modes start switched on.
  - `src/wl_menu.c`: the AdLib entries of the sound menu are grey.
- `win32/`: our layer.
  - `SDL.h` (+ empty `SDL_mixer.h`, `SDL_syswm.h`): the part of the SDL 2 API that Wolf4SDL uses;
    `sdlnt.c` implements it on Win32 GDI, with `WinMain`.
  - `sdsnd.c`: the sound manager (`id_sd.h` interface) on `../common/ntsnd.c` (section "Sound").
  - `dmath.c`: double `sin cos tan atan atan2` (soft float; msvcrt's math cannot be called).
  - `wdiag.c`: the `-diag` lines. `wolfnt.h`: included first in every file (`stat`, math).
- `test/`: PCSX2 runs (below). `README.TXT`: the user's readme in the zip.

## Sound

`win32/sdsnd.c`, integer only, 22050 Hz 16-bit stereo (stream, latency, locking: `../common/ntsnd.h`):
- Digitized sounds (22 in the shareware VSWAP.WL1: guards, dogs, doors, weapons, ...): 8-bit 7042 Hz,
  mixed straight from the page file with linear interpolation; 8 channels as upstream (0 the
  player's weapon, 1 bosses, 2-7 the others, the oldest is replaced), left/right volume by position.
- Every other effect (pickups, menu, no-way, ...) exists only as AdLib and PC speaker data. They play as
  the PC speaker version: a square wave made from the 140 Hz value list, one at a time with the
  game's priorities. This is what the DOS game does with "PC Speaker" + "Sound Blaster".
- Not played: AdLib effects and the AdLib music (no OPL emulator in the tree).
- Options: `-nosound`, `-sndlead MS`. The game has no volume control; the sound menu (F4) switches
  the two kinds on and off.

## Data

Not in git (`data/` is ignored): the shareware Wolfenstein 3D v1.4 files, lower-case names:

| file | bytes | md5 |
|---|---|---|
| audiohed.wl1 | 1156 | 58aa1b9892d5adfa725fab343d9446f8 |
| audiot.wl1 | 132613 | 4b6109e957b584e4ad7f376961f3887e |
| gamemaps.wl1 | 27425 | 30fecd7cce6bc70402651ec922d2da3d |
| maphead.wl1 | 402 | 7b6dd4e55c33c33a41d1600be5df3228 |
| vgadict.wl1 | 1024 | 76a6128f3c0dd9b77939ce8313992746 |
| vgagraph.wl1 | 326568 | 74decb641b1a4faed173e10ab744bff0 |
| vgahead.wl1 | 471 | 61bf1616e78367853c91f2c04e2c1cb7 |
| vswap.wl1 | 742912 | 6efa079414b817c97db779cecfb081c9 |
| vendor.doc | 3936 | 1a7e37f0c0a8f009c1461381fe1757d5 (the shareware terms, from 1wolf14.zip) |

Source: `1wolf14.zip` (Apogee shareware package, 728,992 bytes, md5
`b9cbb08d192d1e4bf00c5982ff4f3cbf`) from https://www.dosgames.com/files/1wolf14.zip; inside it
`WOLF.1` is a zip with the `*.WL1` files. Checked: the zip md5 and every file's size, md5 and
sha1 equal Debian's game-data-packager list (`data/wolf3d.yaml`, "v1.4 shareware"); the CRC-32s
in both zip archives are right. No second independent list of checksums was found.

## Build

```
make -C ntsdk              # once: libntu.a
make -C apps/wolf3d        # apps/wolf3d/build/wolf3d.exe (+ wolf3d.map)
make -C apps/wolf3d scan   # trapping instructions, soft-float call sites
make -C apps/wolf3d zip    # apps/wolf3d/build/wolf3d.zip (needs data/)
make -C apps/wolf3d tree   # build/tree/WOLF3D for iop/tools/nt.sh
```

Flags: `ntcc --subsystem windows -D__NTMIPS__ -D_WIN32` (msvcrt code paths), `-std=gnu99`,
`-include win32/wolfnt.h`. Stack 1 MB reserved, 128 KB committed.

## Design (win32/sdlnt.c)

- **Video.** Wolf4SDL draws 8-bit pixels into its `screenBuffer` surface; `VH_UpdateScreen` copies
  it to `screen` (8-bit here) and calls `SDL_UpdateTexture`/`SDL_RenderPresent`: there we remap
  the frame to system palette slots and blit with `StretchDIBits` (2x, 640x400, default) or
  `SetDIBitsToDevice` (1x, `-scale 1`), `DIB_PAL_COLORS` with the identity colour table, then
  `GdiFlush`. Full screen: a borderless top-most window, the picture in the middle, pointer
  hidden. `-window`: a normal window. `-stretch`: the whole screen.
- **Palette** (`apps/common/ntpal.h`, as DOOM and Quake): identity palette, `SYSPAL_NOSTATIC` while
  active. Wolfenstein's palette has 250 distinct colours: all get their own slot 1-254. Fades and
  the red/white flashes (`VL_SetPalette`) only rewrite slot colours. A palette equal to the one on
  the screen is not set again (Wolf4SDL sets the same colours on two surfaces). With 65536 colours:
  see "65536 colours" in `../doom/README.md`; `SDL_Delay` between two fade steps shows the step.
- **Keyboard.** `WM_KEYDOWN`/`WM_KEYUP` (+ `WM_SYS*`) -> SDL scan codes (USB usage ids) into an event
  queue; `WM_CHAR` -> `SDL_TEXTINPUT` (savegame names). Auto-repeat is passed on like SDL 2 does. A
  key-up waits 60 ms and is dropped when the same key goes down again within that time (PCSX2
  sends a held key as up/down pairs; `-stats` counts the bounces). All keys are released when the
  window loses the focus.
- **Mouse** (full screen; `-nomouse` off, `-window -mouse` in a window): pointer captured, clipped
  and set back to the middle after each read (`SDL_GetRelativeMouseState`).
- **Time.** `SDL_GetTicks` from `QueryPerformanceCounter` (our HAL: 294,912 counts per ms);
  Wolf's 70 Hz tic clock is `SDL_GetTicks() * 7 / 100`. `SDL_Delay` = `Sleep`.
- **Files.** The current directory becomes the EXE's folder: data, `config.wl1`, `savegam?.wl1`,
  `wolf3d.log` (stdout, unbuffered; `-nolog`). An unhandled exception writes code, address and
  registers into the log; errors (`Quit` with a message) show a message box after the desktop
  palette is back.
- **No floating point at run time.** `-msoft-float`; `make scan`: 0 trapping instructions, no COP1
  instruction; soft-float calls only at start (`BuildTables`, `CalcProjection`, `NewViewSize`:
  the sine/tangent tables, as the original) and in rare events (`Died`: death camera angle,
  `A_StartDeathCam`, boss projectiles `T_SchabbThrow`/`T_GiftThrow`/`T_FakeFire`,
  `LevelCompleted`: the ratio percentages). 64-bit division (`__divdi3`, 32-bit `divu` only) only
  in `FixedDiv` (not used by the shareware game) and our timer code.

## Tests (PCSX2)

`TREE=apps/wolf3d/build/tree/WOLF3D iop/tools/nt.sh NAME apps/wolf3d/test/STEPS` copies the game to `D:\WOLF3D`
(`apps/doom/README.md` "Tests"). Steps files:
`wolf1.steps`/`wolf2.steps` (first runs: sign-on, title, menus), `wolfpkg.steps` (the zip through
`unzip.exe`, demo loop, new game, minutes of play, STAT dumps, quit, desktop, fps runs),
`wolfspeed.steps` (`--tedlevel 0`: walk, back, run, turn with `-diag`; then `-scale 1`,
`-blit none`), `wolffinal.steps` (short check of the published zip).

Results (pictures looked at):
- Sign-on screen (memory boxes, "Press a key"), PG-13 screen (blue), title, credits, high
  scores (with the palette fade), the demo (E1M1 with the "Demo" banner, score and health change),
  the menus (the shareware menu starts at "Read This!"; "Read This!" pages, Change View, the
  quit question), new game, play (doors, firing: ammo 8 -> 5, the player killed once: red death
  flash, the game goes on with 2 lives), the status bar with B.J.'s face. Colours right everywhere.
- The published zip: `unzip wolf3d.zip -d d:\wolf3d` with the NT MIPS `unzip.exe` made the 12
  files; the game started from `D:\WOLF3D`. F10 + Y quits; the desktop has its own colours again.
- `-stats`: 0 slot mismatches after every palette change (up to 120 changes per 10 s in fades).

Game speed against the original's constants (`-diag`, `wolfspeed1`, `wolfpkg1`; emulated time):

| what | measured | expected (source) |
|---|---|---|
| game tics per second (gamestate.TimeCount) | 70-71 per 1000-1016 ms (QPC and GetTickCount agree to 10 ms) | 70 (`TickBase`) |
| demo frames | 18 per second, 72 tics | 17.5 (4 tics per frame while a demo plays) |
| walk, move per tic | 5250/65536 tile = 5.61 tiles/s | `BASEMOVE*MOVESCALE` = 35*150 = 5250 |
| walk backwards | 3500 | 35*`BACKMOVESCALE` 100 = 3500 |
| run (Shift) | 10500 | `RUNMOVE*MOVESCALE` = 70*150 |
| run backwards | 7000 | 70*100 |
| turn (one full second held) | 122 degrees/s (82 -> 204) | 35 per tic / `ANGLESCALE` 20 * 70 = 122.5 |

("step" in the DIAG line is the largest move in one tic during that second: walls in E1M1's start
room stop the player after 2 tiles, so a whole second of walking is not possible there; a frame
with 2 tics can show twice the value, e.g. 14000 for 7000.)

## Speed (PCSX2, emulated time)

- Playing (2x): 69-70 fps, which is the game's limit (it draws at most once per 70 Hz tic).
  Standing at the start of E1M1: 2x idle (time in `Sleep`) 11-16 %, 1x about 44 %.
- Blit: 2x (`StretchDIBits` 640x400) 6.9-7.1 ms per frame, 1x 2.0 ms.
- Demo playback: 17.5 fps, as the original.
- Trap counters while playing (STAT, per second): LL/SC about 7,200 (kernel and ntdll), ldc1/sdc1
  about 3,900, DMULT/DDIV about 150, system calls about 800, user-mode emulated instructions about
  520; double arithmetic 0, cvt 0, single 0. The 20 most trapping PCs: 16 in the kernel, 4 in
  ntdll (critical sections), none in wolf3d.exe.
- Memory: free RAM 4.4 MB while playing (NT had about 4.6 MB free before; Wolf3D needs little).
