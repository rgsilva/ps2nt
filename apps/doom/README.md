# DOOM for Windows NT 4.0 MIPS (ps2nt)

A native Win32 GUI program (MIPS R4000 code, PE machine 0x166) that runs DOOM on our NT-on-PS2.
Built on Linux with `tools/ntpe` (GCC + ntlink, user mode: `tools/ntpe/README.md`, "User mode").
Sound effects (waveOut); no music, no network game.

## Source

- `src/`: doomgeneric by ozkl (https://github.com/ozkl/doomgeneric), upstream commit
  `e257a09527062bfb986b6e5e0780839b6cbd5b71` (2026-10-11), the files of its `Makefile` list
  (`SRC_DOOM`) and all headers, without the other platforms' files. Licence: GPL version 2
  (`src/LICENSE`). doomgeneric is a port of Chocolate Doom (id Software's DOOM source, GPL).
  Changes to upstream files (marked `ps2nt` in the code):
  - `src/i_system.c`: `I_Error` shows a Win32 message box (`DG_ErrorBox`); `I_Quit` ends the
    process (upstream returns, so "Quit" in the menu did nothing).
  - `src/m_config.c`: the default config directory is "" (current directory = the EXE's
    folder): `default.cfg` and `doomsav*.dsg` next to the EXE (upstream: `.default.cfg`, `.savegame/`).
  - `src/i_video.c` is not built: `win32/doomnt.c` replaces it.
  - `src/i_sound.c`/`.h`: our sound module (`nt_sound_module`, `win32/doomsnd.c`) in the module list.
  - `src/i_timer.c`: `I_WaitVBL` waits again when a sound plays (the quit sound; upstream: no wait).
- `win32/doomnt.c`: our Win32 layer: window, palette, blit, keyboard, timer, log file, `WinMain`.
- `win32/doomsnd.c`: sound effects; `../common/ntsnd.c`: the waveOut stream shared by the four games.
- `README.TXT`: the user's readme in `doom.zip` (DOS line ends are made by `make zip`).
- `test/`: PCSX2 test runs (below).

## Build

```
make -C ntsdk              # once: libntu.a (user-mode runtime)
make -C apps/doom          # apps/doom/build/doom.exe (+ doom.map)
make -C apps/doom scan     # trapping instructions in doom.exe, soft-float call sites
make -C apps/doom zip      # apps/doom/build/doom.zip (needs apps/doom/wad/doom1.wad)
```

Compiler flags: those of `ntcc --subsystem windows` plus `-D__NTMIPS__ -DNORMALUNIX -w`.
Stack reserve 2 MB. The WAD is not in git (`apps/doom/wad/` is ignored): the shareware
`doom1.wad` v1.9, 4,196,020 bytes, md5 `f0cefca49926d00903cf57551d901abe`.

## Design

- **Video.** DOOM draws 320x200 bytes into `I_VideoBuffer` (zone memory). `I_FinishUpdate`
  remaps them to system palette slots (`ntpal_copy`, below) and blits (`ntpal_present`) with
  `StretchDIBits` (2x, 640x400) or `SetDIBitsToDevice` (1x) and `DIB_PAL_COLORS`: the DIB colour
  table is the identity list 0..255. `GdiFlush` after the blit.
- **Palette** (`apps/common/ntpal.h`, shared with Quake; fixed 2026-12-26). An identity palette:
  the logical palette has the system palette's layout (slot 0 black and 255 white = the two static
  entries, slots 1-254 `PC_NOCOLLAPSE`), and full screen uses `SetSystemPaletteUse(SYSPAL_NOSTATIC)`
  while DOOM is the active program, so logical entry k is system entry k. The mapping DOOM index
  -> slot is made once from the first palette (exact black -> 0, exact white -> 255, duplicates
  share a slot, every other colour its own slot) and never changes. `I_SetPalette` (gamma table
  applied) only writes the slot colours, then `UnrealizeObject` + `RealizePalette`. `-stats`
  prints how many system entries differed from ours after a realize (`slot mismatches`, 0 so far).
  All 254 slot colours are kept different from each other and from the static black and white
  (the first of a group of equal colours stays, the others get the smallest free offset, 0-6 per
  channel): with an equal colour GDI maps that logical entry onto
  the other system entry, the translation is no longer the identity and GDI takes its slow
  DIB_PAL_COLORS path. With unique colours the blit is the identity copy: `-timedemo demo1`
  2x 2698 realtics = 65.2 fps (first build 4280 = 41.1), 1x 1939 = 90.7 fps (was 2144 = 82.0).
  `SYSPAL_STATIC` again when DOOM loses the focus, at exit and before an error box; that also
  realizes the default palette, broadcasts `WM_SYSCOLORCHANGE` + `WM_PALETTECHANGED` and repaints
  all windows (without it the desktop kept DOOM's colours, seen in PCSX2). `-window`/`-static`
  keep the same fixed logical layout, but GDI maps it onto the 236 free entries.
- **Bug fixed: wrong colours during palette flashes** (seen on the console: green/white dots on
  dark pixels when an item is picked up). Before, the logical palette held DOOM's 256 colours in
  DOOM's order and GDI chose the system slots at each realize. The normal palette has an exact
  black and white (they go to the static entries), the flash palettes (tinted) have none, so at
  each flash GDI moved most DOOM colours by one or two slots. The frame buffer pixels written
  before the change (the console uploads the frame 60 times a second while the 2x blit is still
  running) then showed the neighbouring entry's colour; the darkest entry of each DOOM colour ramp
  is next to the brightest entry of the next ramp, so dark pixels turned bright green or white.
  Reproduced in PCSX2 with `test/paltest.c` (`-m old -noredraw`: the old picture under the new
  palette; `test/palcheck.py` compares the pictures with PLAYPAL): 254 of 256 blocks wrong with
  the old method, 0 with the fixed one. The fixed mapping makes the timing irrelevant: an old
  pixel shows the new colour of its own DOOM index. With the slot colours made unique the check
  shows only the nudged entries (black (0,0,1), white (255,255,254)) in the normal palette.
- **65536 colours (a display without a palette)**, fixed 2026-12-27 for all four games. A true-colour
  frame buffer keeps the colours of the last blit; `RealizePalette` does not touch it. So
  `ntpal.h` works another way there (`ntpal_direct`, chosen by `RC_PALETTE` at the start and again
  when the game becomes active): the pixels are the game's own indices, the 256 colours go with
  each blit (`DIB_RGB_COLORS`), and a palette change marks the picture on the screen as old.
  `ntpal_flush` (called by the message pump, by the game's sleep and before the next palette
  change) blits that picture again with the new colours. A blit in between makes the flush
  unnecessary, so DOOM's and Quake's flashes cost nothing extra.
  The bug before: screens drawn while the palette was black or dark (Wolfenstein's PG-13 and title
  screens, Duke's 3D Realms logo and loading screen) kept those first colours. They were blue, not
  black, because the "all slot colours different" rule changed only the blue value: 254 equal
  black entries became blue 1 to 254. With 256 colours the same rule turned a black palette into
  blues for a moment at each fade; the offsets are now spread over the three channels (6 at most).
  Tests (PCSX2, pictures looked at): the old builds show the console's blue pictures in 65536
  colours; the new ones are right in all four games (start screens, fades, menus, play, green and
  red DOOM palettes, Quake flashes, desktop after quit). `-timedemo demo1` 2x: 65536 colours
  39.4 -> 41.6 fps (blit 17.8 -> 15.9 ms in Duke), 256 colours 65.2 -> 65.0 fps.
- **Tried and dropped before: an identity translation per palette** (remap recomputed at each
  palette): no speed gain then (`-timedemo demo1` 2x: 4377 realtics vs 4280), because DOOM's
  duplicate colours and its black/white kept GDI off the identity path (see above). With `PC_RESERVED` entries (for AnimatePalette) the
  screen stayed black: GDI does not map DIB_PAL_COLORS pixels onto reserved entries.
- **Blit options** (tests): `-blit double` = our own 2x copy + `SetDIBitsToDevice` 640x400 instead
  of `StretchDIBits`; `-blit none` = no GDI call at all (the screen does not change; measures
  DOOM alone with `-timedemo`).
- **Window.** Default: a borderless top-most window over the whole screen (black), the picture
  640x400 in the middle. `-window`: a normal window (client 640x400 or 320x200). `-stretch`:
  640x480. `-scale 1`: 320x200. The pointer is hidden over the full screen window. The full screen
  window minimizes itself when another program becomes active (it is top-most), and is destroyed
  before an error box (else the box opens behind it, seen in PCSX2).
- **Keyboard.** `WM_KEYDOWN`/`WM_KEYUP` and the `WM_SYS*` forms (for Alt) go into a key queue
  read by doomgeneric's `I_GetEvent`; virtual keys map to DOOM key codes (`vk_to_doom`).
  Alt alone does not open the window menu (`SC_KEYMENU` dropped); Alt+F4 still closes.
  All held keys are released when the window loses the focus. No mouse.
- **Sound.** `win32/doomsnd.c` is a Chocolate Doom `sound_module_t`: all effects of the WAD are read at
  the start (55 lumps, about 500 KB), the mixer adds up to 16 channels in integers (8-bit mono
  samples x left/right volume, Chocolate Doom's formulas for volume and separation). The stream has
  the rate of the effects, 11025 Hz, so nothing is resampled on the EE. DOOM's menu "Sound Volume"
  works. Options: `-nosound`, `-sndlead MS` (queue length, default 165). Music (MUS through an OPL or
  MIDI synthesizer) is not played. Stream, latency, locking: `../common/ntsnd.h`.
- **Time.** `GetTickCount` (10 ms steps with our HAL clock) for the 35 Hz tics; `Sleep` to wait.
- **Files.** At start the current directory becomes the EXE's folder: the WAD, `default.cfg`,
  savegames and `doom.log` (stdout + stderr, unbuffered; `-nolog` turns it off) live there.
- **No floating point at run time.** `-msoft-float`; `make scan` shows 0 trapping instructions
  in doom.exe and the soft-float calls only in `G_CheckDemoStatus` (the `-timedemo` result),
  `M_SetVariable` (config file floats) and `V_DrawMouseSpeedBox` (not reached without a mouse).
  `FixedDiv` uses `__divdi3` (32-bit `divu` only).

## Tests (PCSX2)

`PUTDIR=GAMES PUT="FILE..." iop/tools/nt.sh NAME apps/doom/test/STEPS` boots a copy of the installed disk of
`make check-install` in the patched PCSX2 with the FILEs in `D:\GAMES`, and runs the live.py steps.
Run folder: `iop/build/NAME` (ignored): pictures in `live/`, the log in `live/live.log`; `GET=doom/doom.log` reads files back. Steps files: `hello.steps` (toolchain samples),
`doom.steps` (DOOM title, demo loop, new game), `package.steps` (unzip doom.zip with unzip.exe,
play, quit, desktop colours; files: doom.zip and an unzip.exe for NT MIPS),
`timedemo*.steps` (`-timedemo demo1` in several video modes), `paltest.steps` (palette-change test
`paltest.exe`, old and fixed method; check the pictures with `palcheck.py doom1.wad SHOT best ...`),
`doomfix.steps` (package flow + both timedemos), `wow.steps` (DOS: command.com,
edit.com), `wow16.steps` (Win16: winhelp.exe, sysedit.exe).
Example: `TMO=5400 PUTDIR=GAMES PUT="apps/doom/build/doom.exe apps/doom/wad/doom1.wad" iop/tools/nt.sh doom apps/doom/test/doom.steps`.
