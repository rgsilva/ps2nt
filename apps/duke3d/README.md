# Duke Nukem 3D for Windows NT 4.0 MIPS (ps2nt)

A native Win32 GUI program (MIPS code, PE machine 0x166) that runs Duke Nukem 3D (shareware 1.3D,
episode 1) with the Build engine's software renderer on our NT-on-PS2. Built on Linux with
`tools/ntpe` (GCC + ntlink, user mode). Integer only (`--float soft`): no FPU instruction in the
EXE. Sound effects and speech (waveOut); no music, no network game.

## Source

- Chocolate Duke3D (https://github.com/fabiensanglard/chocolate_duke3D), upstream commit
  `1cfa1909aa1f5a5ab159301044ca499673bc2283` (2019-03-08): the 3D Realms Duke Nukem 3D 1.5 source
  (GPL version 2, 2003) with Ken Silverman's Build engine (BUILD licence), all x86 assembly
  replaced by C (`Engine/src/draw.c`, `fixedPoint_math.h`), SDL 1.2 for video/input, pure C.
- Why this base and not JonoF's jfduke3d/jfbuild: Chocolate Duke3D is one small C tree with the
  classic 8-bit software renderer only and a single platform file (`display.c`); jfbuild has a
  GL renderer, a separate audio library and more platform layers to cut out (some C++ in the
  tools). Our GCC has no C++ compiler.
- Taken: `Engine/src/*.c *.h` (+ `windows/`), `Game/src/*.c *.h` and three headers of
  `Game/src/audiolib/` (`fx_man.h`, `music.h`, `sndcards.h`, `usrhooks.h`). Not taken:
  `display.c` (SDL driver: replaced by `win32/dukent.c`), `mmulti.c`, `multi.c`,
  `mmulti_*.h` and `enet/` (network), the audio library sources and `midi/`,
  `dummy_audiolib.c` (incomplete; replaced by `win32/dukesnd.c`), `DbgHelp.h` (a Microsoft header that
  nothing includes), the IDE projects.
- Licences: `COPYING` (GPL version 2, the text from gnu.org: the upstream repository has no
  licence file) for the game code; `BUILDLIC.TXT` (Ken Silverman's BUILD licence, the text from
  jfbuild) for the engine: free, internet distribution only, no commercial use, notice kept in
  every engine file (added to `fixedPoint_math.c` and `platform.h`, which lacked it). The zip has
  both, plus the shareware `LICENSE.TXT`.
- Changes to upstream files (marked `ps2nt`/`__NTMIPS__`):
  - `Engine/src/platform.h`: includes our `ntmips_compat.h` (msvcrt through `ntsdk/uinc`,
    `PLATFORM_WIN32` code paths, `USER_DUMMY_NETWORK`, little endian, `stat` and `_findfirst`
    declarations). It is also force-included first in every file (`-include`).
  - `Engine/src/display.h`: `_argc`/`_argv` are `extern` (defined in `dukent.c`).
  - `Engine/src/fixedPoint_math.h/.c`: `divscale*` and `scale` use our 64/32 division (below).
  - `Game/src/dukewin.h`: a broken non-MSVC typedef skipped.
  - `Game/src/game.c`: `main` is `duke_main`; the GRP is `duke3d.grp` in the EXE's folder.
  - `Game/src/config.c`: the sound device is ours when there is one and `-nosound` is not given, else
    `NumSoundCards` (the game then loads no sound); the music device is always `NumSoundCards`.
  - `Game/src/sounds.c`: `stopsound` does not call the voice callback a second time (upstream's
    SDL library did not call it).
  - `Game/src/premap.c`: the wait for the skill sound at a new game pumps messages.
  - `Game/src/rts.c`: `malloc` instead of `alloca` (a variable `sp` change breaks NT's unwind rules;
    ntlink refuses it).
- `win32/`: our layer: `dukent.c` (Win32 GDI driver for the engine: video, palette, keyboard,
  mouse, timer, `WinMain`; the mode list logic and the 2D map-mode drawing come from `display.c`),
  `dukesnd.c` (the Apogee Sound System interface: effects), `ddiag.c` (`-diag`),
  `SDL.h` (the four SDL calls left in `menues.c`/`global.c`), `malloc.h`.
- `Game/src/premap.c` is compiled with `-O0` like upstream does ("starting a new game crashes if
  premap.o was built with -O1/-O2/-O3"), plus `-fomit-frame-pointer` (GCC's `-O0` frame pointer
  epilogue breaks NT's unwind rules). Everything with `-fcommon` (the code defines variables in
  headers) and `-U__linux__` (the Linux GCC defines it; upstream uses it for `fstat` and `dirent`).

## Data

Not in git (`data/` is ignored): from `3dduke13.zip` (shareware 1.3D, 5,924,374 bytes, md5
`04e4ca70b8a2d59ed56c451c5c1d5d39`, from https://www.dosgames.com/files/3dduke13.zip), whose
`DN3DSW13.SHR` (md5 `e061c3794afbf168698946b26e161d75`) is a zip with:

| file | bytes | md5 |
|---|---|---|
| DUKE3D.GRP | 11,035,779 | c03558e3a78d1c5356dc69b6134c5b55 (sha1 a58bdbfaf28416528a0d9a4452f896f46774a806, CRC-32 0x983AD923) |
| LICENSE.TXT | 9108 | 583bf2a6cb3d404a21c2205041c45481 |

The package's `DEMO1-3.DMO` are not used: this source refuses them ("demo version 0").

Checked against: Debian game-data-packager `data/duke3d.yaml` (zip, SHR, GRP, licence: size, md5,
sha1), JFDuke3D `src/grpscan.c` ("Shareware Version", CRC-32 0x983AD923, 11035779 bytes) and
Chocolate Duke3D itself (`CRC_BASE_GRP_SHAREWARE_13`; the log says "GRP identified as: SHAREWARE
1.3D").

## Build

```
make -C ntsdk              # once: libntu.a
make -C apps/duke3d        # apps/duke3d/build/duke3d.exe (+ duke3d.map)
make -C apps/duke3d scan   # trapping instructions, soft-float call sites
make -C apps/duke3d zip    # apps/duke3d/build/duke3d.zip (needs data/)
make -C apps/duke3d tree   # build/tree/DUKE3D for iop/tools/nt.sh
make -C apps/duke3d divbench   # build/divbench.exe: division speed test
```

Flags: `ntcc --subsystem windows -D__NTMIPS__ -include Engine/src/ntmips_compat.h -std=gnu99
-fno-strict-overflow -fcommon -U__linux__ -U__unix__`. Stack 2 MB reserved, 256 KB committed.

## Design (win32/dukent.c)

- **Video.** The engine draws 320x200 bytes into our frame buffer (`frameplace`); `_nextpage`
  remaps them to system palette slots and blits with `StretchDIBits` (2x, 640x400, default) or
  `SetDIBitsToDevice` (1x), `DIB_PAL_COLORS`, identity colour table, `GdiFlush`. The resolution
  in DUKE3D.CFG is ignored at start (always 320x200 unless `-res W H`); the video menu can still
  change it (320x200, 640x400, 640x480). Full screen / `-window` / `-stretch` / `-scale 1` as DOOM.
- **Palette** (`apps/common/ntpal.h`, `ntpal_set_auto`): identity palette with
  `SYSPAL_NOSTATIC`, as DOOM and Quake, but Duke has several base palettes (game 246 distinct
  colours; water, slime, night vision, the title screens up to 255). The mapping game index ->
  slot is made again when a new palette is not a tint of the mapped one (two indices that share a
  slot get different colours), and at every change while the mapping is lossy (over 254 distinct
  colours: black/white on the static entries, some colours on the nearest slot). Fades (`palto`)
  and the damage/pickup tints keep the mapping, so the DOOM console bug (pixels of the old frame
  shown with a moved mapping) cannot happen in play; at a base palette switch (title screens,
  entering water) one frame can show wrong colours. `-stats` counts the new mappings.
  With 65536 colours: see "65536 colours" in `../doom/README.md`; each step of a fade (`palto`
  called again and again without a new frame) blits the picture on the screen again.
  The 6-bit colours become 8-bit as `c * 255 / 63` (integer; upstream used float).
- **Keyboard.** The Win32 scan code is the PC set 1 code the DOS game read from the keyboard port:
  `WM_KEYDOWN`/`WM_KEYUP` (+ `WM_SYS*`) go straight to the game's `keyhandler` (extended keys with
  the 0xE0 prefix; Pause as 0x59 like upstream). No auto-repeat (SDL 1.2 did not send it). Key-ups
  wait 60 ms against PCSX2's up/down bounces, as in Wolf3D and Quake.
- **Mouse** (full screen, `-nomouse` off): pointer captured and centred, deltas summed in the event
  pump, `readmousexy` as upstream (x4). Buttons: left fire, right/middle as upstream, wheel = 4/5.
- **Timer.** Ken's timer: `totalclock` += (QueryPerformanceCounter ticks * 120 / frequency) in
  `sampletimer`, which the game calls from its loops, busy waiting in the intro and menus. QPC is a
  system call, so `sampletimer` reads it only when `GetTickCount` (shared memory, 10 ms steps) has
  moved: `totalclock` advances in 10 ms steps (the DOS timer interrupt gave 8.3 ms steps), the count
  itself stays exact. `getticks` = ms from QPC.
- **Event pump.** The game polls in tight loops (intro, menus: `KB_KeyWaiting`); `_handle_events`
  pumps messages at most once per `GetTickCount` step (10 ms; `GetTickCount` reads shared memory,
  `PeekMessage` is a system call). `_nextpage` always pumps.
- **Files.** The current directory becomes the EXE's folder: `duke3d.grp`,
  `duke3d.cfg`, savegames, `duke3d.log` (stdout, unbuffered, flushed to disk with each `-stats`
  line; `-nolog`). `Error()` with a message: log, desktop palette back, message box.
- **Sound.** `win32/dukesnd.c` implements `fx_man.h` on `../common/ntsnd.c` (stream, latency, locking:
  `ntsnd.h`): 16 voices with priorities, VOC and WAV data (8 and 16 bit mono), VOC repeat blocks,
  loops, pitch in cents, the pan and distance table of the Apogee Sound System. Upstream's
  `multivoc.c` was not taken: its mixer works in double (each operation would be a soft-float
  call). 22050 Hz 16-bit stereo, linear interpolation, integers only. The voice callback runs in the
  game thread (message pump and timer), not in the sound thread. No reverb. `music.h`: empty
  functions, the MIDI music is not played. The game's sound menu (volume, sound, talk, ambience, flip
  stereo) works; the music lines are off. Options: `-nosound`, `-sndlead MS`.
- **Network.** `network.c` with `USER_DUMMY_NETWORK` + `dummy_multi.c`: single player only.

## 64-bit arithmetic and floating point

Build uses 32x32->64 multiplies (`mulscale`, `dmulscale`, `tmulscale`) and 64/32 divisions
(`divscale`, `scale`) everywhere in the renderer. In `-mabi=32` code GCC makes the multiplies
with `mult`/`multu` and the hi:lo registers (native), never `dmult`. The divisions were calls to
GCC's `__divdi3` (our runtime: 32-bit `divu` only, Hacker's Delight); now `divscale`/`scale` use
`nt_div64_32`: one 32-bit `div` when the 64-bit dividend fits in 32 bits, else `nt_sdiv64_32`
(two `divu` steps, no 64-bit sign juggling, no call into the generic routine). Host test: 41
million random cases equal to the 64-bit C division where the quotient fits 32 bits (the only case
the x86 `idiv` of the original allowed). Speed: `test/divbench.c` (below).
`make scan`: 0 trapping instructions; `__divdi3` left only in our timer code. Soft-float calls
(no FPU instruction anywhere): `krecip` and `slopevlin`/`setupslopevlin`/`wallmost`/`drawsprite`/
`grouscan` (Ken's reciprocal trick reads the bits of an int->float conversion: `__floatsisf`,
exact like the x87), `slopevlin` adds a float per 8-pixel span of sloped floors (`__addsf3`),
`CONTROL_GetInput` (mouse/joystick scaling), `drawsmallweapon`, the config file parser (`atof`).

## Memory

NT had 4.4-19 MB free before the game started (it varies with what NT trimmed); Duke allocates its
art cache at the size of all ART files (6.8 MB, `malloc`, pages used when a picture is first
drawn) and loads the level. While playing E1L1 7.8-8.3 MB stayed free in PCSX2, no paging storm
seen (PCSX2's disk is fast; on the console a level start can take longer). Sounds go into the same art
cache; most of a level's sounds are read at the level start.

## Tests (PCSX2)

`TREE=apps/duke3d/build/tree/DUKE3D iop/tools/nt.sh NAME apps/duke3d/test/STEPS` (`apps/doom/README.md` "Tests"; or the zip and an
unzip.exe for NT MIPS with `PUTDIR=GAMES PUT=...`). Steps: `duke1.steps`, `duke2.steps` (first runs, soak),
`dukepkg.steps` (the zip through `unzip.exe`, play, STAT dumps, quit, fps runs, `divbench`),
`dukespeed.steps` (`/v1 /l1 /s2 -diag`: run, turn, pistol; then fps with 2x, `-scale 1`,
`-blit none`), `dukefinal.steps` (the published zip; walking with auto-run off).

Results (pictures looked at):
- Title screen (its own palette), main menu with the spinning nukes, episode menu (L.A. Meltdown,
  the two others greyed), skill menu, E1L1 (the rooftop at night, the burning building, the
  status bar), walking, turning, firing (ammo 48 -> 47 ... 5, reloads), picking up ammo, the 2D map
  (Tab), the shareware order screens after F10 + Y, then the desktop with its own colours.
- Palette: 26-27 new mappings during the title and menus (their base palettes), none in play;
  0 slot mismatches after every change (pickup and damage tints included).
- No demo loop: the shareware `DEMO?.DMO` files are refused by this source ("demo version 0");
  the game goes from the title to the menu.
- The zip: `unzip duke3d.zip -d d:\duke3d` made the 6 files, the game ran from `D:\DUKE3D`.

Game speed against the original (`-diag`; emulated time):

| what | measured | expected |
|---|---|---|
| clock (`totalclock`) | 120-123 per 1000-1036 ms | 120 per second (TICRATE) |
| game tics (`lockclock`/4) | 30-31 per 1000-1036 ms | 30 per second |
| run (auto-run is on by default), largest move per tic | 171-173 units | 172.5: steady state of v = (v + 2560*4*64) * 53200/65536 (`RUNNINGSPEED` of USER.CON is the friction), position += v >> 14 |
| turn while running, per tic | 60 | avel 30 << 1 |
| pistol, Ctrl held | 45 shots in 10.1 s = 4.45/s (final build); 47 in 10.1 s in an earlier run (1-s windows) | 200 shots in 45.1 s with reloads = 4.43/s (Chocolate Duke3D's DOS measurement) |
| walk (auto-run off: DUKE3D.CFG `RunMode = 0`), largest move per tic | 85-87 units | 86.3 (same formula, input 1280 instead of 2560) |
| turn while walking, per tic | 30 | avel 15 << 1 |

(Auto-run could not be switched off with Caps Lock through PCSX2's keyboard; the test writes a
DUKE3D.CFG instead.)

## Speed (PCSX2, emulated time)

Standing at the start of E1L1 (`/v1 /l1 /s2`): `-blit none` 71.9 fps (Duke alone 13.9 ms per
frame), `-scale 1` 61.8 fps (blit 2.3 ms), 2x 49 fps (blit 6.7 ms). Playing E1L1 at 2x: 45-50 fps,
up to 80 in small rooms. DOOM alone is 8.8 ms per frame, Quake 24.5 ms: Duke is in between.

`test/divbench.c` (1,000,000 divisions, PCSX2): dividend fits 32 bits: `__divdi3` 993 ms,
`nt_div64_32` 193 ms; 64-bit dividend: 990 ms and 688 ms; results identical.

Trap counters while playing (STAT, per second): LL/SC about 6,800 (kernel and ntdll), ldc1/sdc1
about 2,800, DMULT/DDIV about 160, system calls about 870, user-mode emulated instructions about
700; double arithmetic 0, cvt 0, single 0. The 20 most trapping PCs: 16 kernel, 4 ntdll; none in
duke3d.exe. During a level start (10-20 s) user mode emulates about 25,000 instructions per second:
ntdll critical sections of msvcrt's `_read`/`_lseek` (the GRP is read in small pieces).
Before the `GetTickCount` gate in `sampletimer`/`_handle_events`, the intro and menu wait loops made
about 43,000 system calls per second (QueryPerformanceCounter, PeekMessage).
