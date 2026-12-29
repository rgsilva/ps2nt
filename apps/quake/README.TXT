QUAKE for Windows NT 4.0 MIPS (ps2nt: NT on the PlayStation 2)
================================================================

Quake 1 with the software renderer (WinQuake source, GPL, through quakegeneric),
built as a native Win32 MIPS program. Shareware episode 1 (ID1\PAK0.PAK).
Sound effects; no music, no network game (single player and demos only).

INSTALL
  unzip quake.zip -d D:\QUAKE
  D:\QUAKE\QUAKE
  (unzip.exe for NT MIPS is in ../utils/ on the same web server.)
  QUAKE.EXE and the ID1 folder must stay together. The config (ID1\CONFIG.CFG),
  savegames (ID1\S*.SAV) and QUAKE.LOG are written there.

KEYS (Quake defaults)
  Arrows        move / turn          Ctrl or left mouse button   fire
  Alt + arrows  strafe               Space                       jump
  Right mouse button  walk forward
  Shift         run                  Page Up / Page Down / End   look up / down / centre
  1 - 8         weapons              Esc                         menu
  Key under Esc console (any layout)  F2 save, F3 load, F6 quick save, F9 quick load
  Mouse         turn and look (mouse look is on in full screen)
  To quit: Esc, Quit, then Y (Alt+F4 opens the same question), or "quit" in the console.

OPTIONS (after QUAKE on the command line)
  -scale 1        320x200 picture, no 2x stretch (faster)
  -stretch        stretch the picture to the whole screen
  -window         in a window (the mouse is not used; -mouse uses it)
  -width W -height H   Quake's own resolution (320x200 default; e.g. 320x240,
                  400x300 with -scale 1). Bigger is slower.
  -mem N          memory for Quake in MB (default 10)
  -nomouse        no mouse          -nomlook   mouse turns only, no up/down look
  -nosound        no sound
  -sndlead N      sound queue in milliseconds (default 165). Bigger: fewer
                  gaps, but the sound comes later
  -stats          frames per second every 10 s into QUAKE.LOG
  -nolog          no QUAKE.LOG
  -diag           once a second a DIAG| line in QUAKE.LOG (speed, keys, ...)
  Console: "timedemo demo1" measures the speed; "map e1m1" starts a level;
  "viewsize 100" or smaller makes the 3D view smaller and faster.

SOUND
  The sound driver must be installed (A:\SOUND\PS2SND). Without it,
  or with SOUND=0 in PS2NT.CFG, Quake plays silently. Volume: Esc, Options,
  "Sound Volume". The CD music is not played ("CD Music Volume" does nothing).

NEW IN THIS VERSION (2026-12-28)
  Sound effects.

NEW IN THE 3RD BUILD (2026-12-27)
  Display code shared with DOOM, Wolfenstein 3D and Duke Nukem 3D changed
  for 65536-colour desktops; Quake looks the same and is a little faster there.

NEW IN THE 2ND BUILD (2026-12-26)
  Walking was far too slow on the PS2: the PS2 CPU reads the square root
  operand from another register field than other MIPS CPUs; all square
  roots in the first build were wrong. Fixed. quake-old.zip is the first build.

WHAT TO SEND BACK (if something is wrong, or to check the fix)
  1. QUAKE -diag -stats
     New game, walk forward from the start for 10 s, then also with Shift,
     quit (Esc, Quit, Y). Send QUAKE.LOG: all lines starting with FPT| and
     about 20 DIAG| lines from the time you walked. Expected while walking:
     "|hv| 200" (with Shift 320), "onground 1", "moved" near 200 (320).
  2. Timedemo: QUAKE -stats +timedemo demo1  (the result line, e.g.
     "969 frames 31.1 seconds 31.2 fps").
  3. fptest.exe (next to quake.zip on the web server), in a console:
     fptest 30 > fptest.txt     then send fptest.txt (last line PASS/FAIL).

NOTES
  The PS2 CPU has a single-precision FPU that is not IEEE (no infinity/NaN,
  results rounded toward zero). Quake is built for it: all its math is single
  precision. Details: apps/quake/README.md in the ps2nt source.
  Licence: Quake source GPL version 2 (id Software). PAK0.PAK is the Quake
  shareware data, see SLICNSE.TXT.
