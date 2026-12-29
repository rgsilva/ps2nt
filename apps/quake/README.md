# Quake for Windows NT 4.0 MIPS (ps2nt)

A native Win32 GUI program (MIPS code, PE machine 0x166) that runs Quake 1 with the software
renderer on our NT-on-PS2. Built on Linux with `tools/ntpe` (GCC + ntlink, user mode, see
`tools/ntpe/README.md` "User mode") with **native R5900 single float** (`ntcc --float single`).
Sound effects and ambient sounds (waveOut); no music, no network game (loopback only: single player and demos).

## Source

- `src/`: quakegeneric by erysdren (https://github.com/erysdren/quakegeneric), upstream commit
  `13052102577c629650cf07a46151a4b6e1b19c3c` (2025-01-27): id Software's WinQuake source (GPL
  version 2, `src/LICENSE`) with a thin platform interface, pure C (no x86 assembly). Taken:
  all `.c`/`.h` of `source/` except its platform files (`quakegeneric*.c`, `sys_null.c`,
  `vid_null.c`, `in_null.c`). Kept stubs: `cd_null.c`, `net_none.c` +
  `net_loop.c` (loopback).
  Changes to upstream files (all mechanical):
  - every `double` became `float` (55 places: time in `host.c`, `cl.time`, `sv.time`, net
    times, `Sys_FloatTime`, a few renderer temporaries). Quake already sends time as float in its
    network protocol and demos, and WinQuake ran its renderer with the x87 set to 24-bit
    precision, so single precision is what the game was made for.
  - `quakedef.h`: under `__NTMIPS__`, `sqrt sin cos tan atan atan2 floor ceil fabs pow` map to the
    runtime's float functions (`sqrtf`, ...).
  `snd_dma.c`, `snd_mix.c`, `snd_mem.c` come from id Software's WinQuake
  (https://github.com/id-Software/Quake, `bf4ac424ce754894ac8f1dae6a3981954bc9852d`, GPL-2). Changed: the
  DirectSound and DMA buffer code is out; the channel mixer runs in the sound thread.
- `win32/qsnd.c`: the `SNDDMA_*` layer on `../common/ntsnd.c` (waveOut stream shared by the four games).
- `win32/qnt.c`: our Win32 layer: `WinMain`, `Sys_*` (files, time, errors, log), `VID_*` (window,
  palette, blit), `IN_*` (keyboard, mouse).
- `test/`: FP context test (`fptest.c`, `fpasm.S`), PCSX2 runs (`*.steps`).
- `README.TXT`: the user's readme in `quake.zip` (DOS line ends made by `make zip`).

## Build

```
make -C ntsdk              # once: libntu.a and libntuf.a (user-mode runtimes)
make -C apps/quake         # apps/quake/build/quake.exe (+ quake.map)
make -C apps/quake scan    # instruction census: trapping FP forms, soft-float call sites
make -C apps/quake fptest  # apps/quake/build/fptest.exe
make -C apps/quake zip     # apps/quake/build/quake.zip (needs apps/quake/id1/pak0.pak)
```

Game data is not in git (`apps/quake/id1/` is ignored): the shareware `pak0.pak` of Quake 1.06,
18,689,235 bytes, md5 `5906e5998fc3d896ddaf5e6a62e03abb`. Source: `quake106.zip` from
ftp.gwdg.de (`pub/misc/ftp.idsoftware.com/idstuff/quake/`); `resource.1` in it is an LHA archive
(7-Zip opens it): `ID1/PAK0.PAK` and `SLICNSE.TXT` (the shareware licence, copied into the zip).

## Floating point (the main design choice)

The R5900 FPU does single precision only, and not IEEE: no infinity, NaN or denormals (results
clamp to +-max or flush to zero), add/mul round toward zero. Everything else of COP1 traps (RI)
and our firmware emulates it (r59emu, about 750 cycles per instruction): every double-format op,
`ldc1`/`sdc1`, `dmtc1`/`dmfc1`, `round/ceil/floor.w.s`, `cvt.d.s`, and the C.cond.S forms other
than F/EQ/LT/LE.

- **Build: `ntcc --float single`** = `-mhard-float -msingle-float -fsingle-precision-constant
  -fno-math-errno` instead of `-msoft-float`, runtime `ntsdk/lib/libntuf.a` (the same runtime
  built for this ABI: with `-msingle-float` GCC passes float arguments in `$f12`, `$f13`, ...,
  so the soft-double helpers that take or return a float, `__extendsfdf2`/`__truncdfsf2`, must
  be built the same way). `double` stays soft (SoftFloat calls, no trap).
- **What GCC 12 emits** (checked with `make scan`, `tools/ntpe/inscan.py`): float -> int is
  `trunc.w.s`, which binutils assembles for `-march=r5900` as the CVT.W.S encoding (0x46006024,
  function 0x24: native, truncates like C wants); int -> float `cvt.s.w` (native); compares only
  `c.eq.s`, `c.lt.s`, `c.le.s` (GCC knows the R5900 has no NaN, so it never needs the unordered
  forms); unsigned conversions are inline sequences; no `madd.s` (GCC does not fuse for the
  R5900); no double instruction, no `ldc1`/`sdc1`.
- **Scan of quake.exe** (`make scan`): 0 trapping instructions; native single-float code;
  soft-float calls only for `printf("%f")` arguments
  (`__extendsfdf2`: console messages, `timedemo` result, `Cvar_SetValue`, QuakeC `ftos`/`vtos`,
  error messages) and `atof` in the entity parser at map load (`ED_ParseEpair`). msvcrt's
  `sprintf` then formats the double with its own FP code (emulated; rare).
- **Math library**: `ntsdk/urt/mathf.c` (only in libntuf.a): `sinf cosf sincosf tanf atanf
  atan2f sqrtf floorf ceilf fmodf logf expf powf`, Cephes-style polynomials, `sqrtf` = one SQRT.S in
  the EE encoding (below).
  Host test against glibc's double functions: max relative error 1.2e-7 (sin/cos), 1.7e-7 (tan),
  2.2e-7 (atan2), 8e-8 (log/exp), 5e-7 (pow); floor/ceil exact. GCC turns `sinf(a)` + `cosf(a)`
  into `sincosf`, so it is there. msvcrt's math is never called (doubles in FP registers).
- **FP state across threads, system calls and callbacks** (`test/fptest.c`): three threads keep
  patterns in all 32 FP registers over long integer spins (preemption) and check them; the main
  thread keeps f20-f31 over `Sleep` and over a message loop that receives inter-thread
  `SendMessage` (kernel callbacks into a WndProc that does float math); every result is compared
  bit for bit with a reference. PCSX2: PASS (3 x ~12,000 loops, 333 calls, 445 callbacks,
  0 bad registers, 0 bad results). FCR0 = 0x2e00 (R5900), FCR31 at start 0x01000001.
- **Non-IEEE behaviour as seen in PCSX2** (fptest prints it): `1/0` = 0x7fffffff (+max),
  `0/0` = +max, `sqrt(-4)` = 2 (sqrt of |x|), `1e38*10` = +max, `1e-38*1e-5` = 0 (no denormal), `1/3` =
  0x3eaaaaaa (IEEE 0x3eaaaaab: truncation), `0.1+0.2` = 0x3e999999, the bit pattern of IEEE
  infinity behaves as a big number (`inf > 1e38` true, `0*inf` = 0), the NaN pattern equals
  itself. These are PCSX2's emulation of the EE FPU; the console is expected to match
  (not checked yet: run `fptest` on the console).
  In Quake nothing needed a change for this so far: the renderer has no inf/NaN logic; the only
  NaN test (`IS_NAN` in `SV_CheckVelocity`, "Got a NaN velocity") looks at bit patterns and did
  not fire in the tests; no visual fault was seen in the pictures (demos, start map, e1m1).
- **SQRT.S bug (fixed 2026-12-26, found from the console report "walking is very slow")**: the
  R5900's SQRT.S takes its operand from the **ft** field (`fd = sqrt(ft)`), MIPS's `sqrt.s` from fs.
  GNU as (with `-march=r5900`) encodes `sqrt.s fd, fs` in the MIPS form (ft = 0), so every inline
  `sqrt.s` GCC emitted computed the square root of `$f0`, whatever it held. Proven in PCSX2 (which
  reads ft like the EE manual says): the `-diag` speed `sqrt(vx*vx+vy*vy)` printed sqrt(t) with
  `Sys_FloatTime`'s result still in `$f0`; and the self-test probe (f0 = 9, ft = 16) gives 4. In the
  game the speeds were wrong (`SV_UserFriction` uses sqrt for the speed it brakes; with a too small
  speed the braking sets the velocity to 0, leaving about one frame of acceleration): the `-diag`
  run of the broken build shows velocity 0-35 units/s while wishspeed was 100-200, and the player
  covered about 21 units/s (walk should be 200, run 320), with or without Shift. Fix: `ntcc --float single` now adds
  `-fno-builtin-sqrtf -fno-builtin-sqrt` (GCC calls `sqrtf`), the runtime's `sqrtf` is one SQRT.S
  in the EE encoding (`0x460c0004`: `$f0 = sqrt($f12)`), and `ntcheck --fpu` / `inscan.py` report a
  MIPS-form `sqrt.s` (fs != 0) and any `rsqrt.s` as errors. After the fix (PCSX2, `-diag`): walk
  200 units/s, run 320, on ground. fptest after the fix (PCSX2): PASS; `sqrt(-4)` = 2 (the EE takes |x|).
- **Key bounce (PCSX2)**: a held key arrived as 15-25 key-up/key-down pairs a second (X
  auto-repeat into PCSX2's USB keyboard); Quake's `CL_KeyState` then gives only part of the move.
  `qnt.c` holds key-ups back 60 ms and drops an up that is followed by a down of the same key in
  that time. On the console it is unknown whether keys bounce (`-diag` counts it: `bounce N`).
- **`double` -> `float` in the source**: all of Quake's own doubles (time) became float, see
  "Source". Time precision: after 1 hour of play `realtime` steps are 0.24 ms, after 24 hours
  7.8 ms (a frame is 14 ms at 72 fps). Restart Quake after a day.

## Design (win32/qnt.c)

- **Video.** Quake draws 8-bit pixels into `vid.buffer` (default 320x200; `-width`/`-height`
  up to 640x480, width a multiple of 8). `VID_Update` remaps the frame to system palette slots and
  blits it with `StretchDIBits` (2x, 640x400, the default) or `SetDIBitsToDevice` (1x,
  `-scale 1`, or when 2x does not fit the screen), `DIB_PAL_COLORS` with the identity colour
  table, then `GdiFlush`. Full screen: a borderless top-most window over the whole screen, the
  picture in the middle, pointer hidden. `-window`: a normal window. `-stretch`: whole screen.
  `vid.aspect` = shown pixel width / height, so 2x and 1x keep square pixels.
- **Palette** (`apps/common/ntpal.h`, the same code as DOOM): an identity palette with
  `SYSPAL_NOSTATIC` while Quake is active, Quake index -> slot fixed at the first palette (Quake has
  244 distinct colours, all in slots 1-254). Damage/bonus/underwater flashes (`VID_ShiftPalette`)
  only rewrite slot colours, so no pixel ever shows another index's colour (the DOOM console bug).
  `-stats` counts system entries that differ from ours after a realize: always 0 in the tests.
  With 65536 colours: see "65536 colours" in `../doom/README.md`.
  All 254 slot colours are kept different from each other and from the static black/white (small
  offsets where needed): then GDI's translation is the identity and it takes its fast copy
  path (2x blit 5.7 ms instead of 14.4 ms in PCSX2). The desktop palette comes back when Quake
  loses the focus or ends.
- **Keyboard.** `WM_KEYDOWN`/`WM_KEYUP` (+ `WM_SYS*` for Alt) into a queue, `Key_Event` in
  `Sys_SendKeyEvents`. Virtual keys map to Quake keys; the key under Esc (scan code 0x29) is
  always the console key, whatever the keyboard layout (on a Brazilian ABNT2 layout that key is
  not VK_OEM_3). Not tested: PCSX2 cannot send it (see Tests). `-keylog` prints each key on the
  Quake screen.
- **Mouse** (full screen, `-nomouse` turns it off; `-window -mouse` for a window): the pointer is
  hidden, captured and clipped to the window, and set back to the middle after each read
  (`GetCursorPos`/`SetCursorPos` per frame). Buttons = MOUSE1-3, wheel = MWHEELUP/DOWN. `+mlook`
  is on by default (`-nomlook`).
- **Diagnostics (`-diag`).** At start (also with `-stats`) "FPT|" lines: bit patterns of fixed
  float operations (rounding, division, sqrt, conversions, the SQRT.S operand-field probe), so the
  console's FPU is on record; the PCSX2 and IEEE values are in `test/fpt-reference.txt` (PCSX2
  truncates: 20 of 45 results differ from IEEE by 1-8 ulp). With `-diag`, once a second a "DIAG|" line: frame times, player
  origin, velocity, horizontal speed, distance moved per second, on-ground flag, ground/air frames,
  wishspeed, the forwardmove the server got and the client sent, hull-check back-offs, allsolid/
  startsolid traces, trapped moves, key messages (down, repeat, up, given to Quake, bounces).
- **Time.** `Sys_FloatTime` from `QueryPerformanceCounter` (our HAL: 294.912 MHz count), as float
  seconds since start. The main loop calls `Host_Frame` and sleeps 1 ms when no frame was due
  (Quake caps at 72 fps).
- **Memory.** Hunk `-mem N` MB (default 10) or `-heapsize KB`, from `malloc`: pages are only
  used when touched. All 8 shareware maps one after the other (`maps.steps`): hunk used (low +
  high) at most 3.4 MB, the rest holds the model cache; free RAM 1.2-9.8 MB while playing (NT has
  4.6 MB free before Quake starts), no paging storm seen. Surface cache 600 KB at 320x200. Stack: 4 MB reserved, 2 MB committed (see
  `tools/ntpe/README.md`: GCC has no stack probes, Quake has 32-128 KB frames).
- **Files**: the current directory becomes the EXE's folder: `id1\pak0.pak`, `id1\config.cfg`,
  savegames, `quake.log` (console output, unbuffered; `-nolog`). Errors: `Sys_Error` writes the
  log, gives the desktop palette back, destroys the window, shows a message box. An unhandled
  exception writes code, address, ra and sp into the log first.
- **Sound**: WinQuake's channel logic (`snd_dma.c`: 8 dynamic channels, ambient water and wind, static
  sounds, left/right volume from the position) with its mixer (`snd_mix.c`) in the sound thread of
  `../common/ntsnd.c` instead of the frame loop: the queue does not depend on the frame rate. 11025 Hz
  16-bit stereo (the rate of the shareware sounds: no resampling); `-sndspeed 22050` or `44100`
  changes it. The sound thread is integer only and takes no part in the model cache: it reads the
  data pointer of a sound directly, the game thread keeps playing sounds at the front of the cache
  list and loads them again if they were dropped. Channel changes are made between `SNDDMA_Lock` and
  `SNDDMA_Unlock`; files are read before the lock. Options: `-nosound`, `-sndlead MS`. The volume
  slider of the Options menu works (cvar `volume`).
- **Network**: `net_loop.c` (local game) + `net_none.c`; no TCP/IPX driver. `cd_null.c`: no music.

## Tests (PCSX2)

`TREE=apps/quake/build/tree/QUAKE iop/tools/nt.sh NAME apps/quake/test/STEPS` (`apps/doom/README.md` "Tests"): TREE is copied with its
subfolders to `D:\` (`QUAKE.EXE` and `ID1\PAK0.PAK`). Steps files:
`quake1.steps` (start, demo loop, menu, new game, walk, fire), `quaketd.steps` (`timedemo demo1`
in four video modes, quit through the menu), `quit.steps` (quit with and without pointer
hiding/mouse capture), `maps.steps` (every shareware map through the console),
`package.steps` (the published zip with unzip.exe, `-diag`, play, walk, quit, desktop colours,
then fptest), `speed.steps` (Quake and DOOM timedemos at 2x/1x + palette check), `walk.steps`
(`-diag` walking and running speed), `fptest.steps`.
`fptest.exe`: copy it with `PUT=` and run `fptest 30 > fptest.txt` in a console.
Keys: PCSX2 binds the USB keyboard's grave key to the host key "Agrave", so live.py cannot send
the console key; the tests bind F11 to `toggleconsole` (`+bind F11 toggleconsole`).

## Speed (PCSX2, emulated time)

`timedemo demo1` (969 frames, e1m3), final build:

| mode | seconds | fps |
|---|---|---|
| no blit (`-blit none`: Quake alone) | 23.7 | 40.8 |
| 1x, 320x200 (`-scale 1`) | 25.6 | 37.9 |
| 2x, 320x200 (default) | 29.2 | 33.2 |
| 1x, 320x240 (`-width 320 -height 240 -scale 1`) | 29.6 | 32.8 |

Per frame: Quake alone 24.5 ms, 1x blit (remap + `SetDIBitsToDevice`) 2.0 ms, 2x blit
(`StretchDIBits` 640x400) 5.7 ms. Before the slot colours were made unique (GDI off its identity
path) the 2x blit took 14.4 ms (37.8 s, 25.6 fps) and 1x 4.5 ms. DOOM alone is 8.8 ms per frame:
Quake is about 2.8 times DOOM's work. Playing (start map, e1m1-e1m8, `-stats`, 2x): 21-31 fps
with the old blit, 29 fps on the start map with the final one.
Trap counters while the 2x timedemo runs (STAT, per second): kernel about 5,500 (LL/SC 3,500,
ldc1/sdc1 2,100, DMULT/DDIV 200), user about 280 (ntdll critical sections of msvcrt's file I/O),
double arithmetic 0, cvt/trunc 0, single 0; no quake.exe PC among the trapping PCs. That is about
3 M cycles/s on the console (about 1 % of the EE).
