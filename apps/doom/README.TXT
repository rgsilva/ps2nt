DOOM for Windows NT 4.0 MIPS (ps2nt)
====================================

This is DOOM (doomgeneric, a port of Chocolate Doom, GPL version 2)
built for Windows NT 4.0 on the MIPS processor, for ps2nt (Windows NT
on the PlayStation 2). Sound effects; no music, no network play.

FILES
  DOOM.EXE     the game (Win32, MIPS)
  DOOM1.WAD    shareware DOOM episode 1 (v1.9; free to give away)
  README.TXT   this file

START
  Put the files in one folder, for example D:\GAMES.
  Start DOOM.EXE from Explorer, or from a Command Prompt:
      cd \games
      doom
  DOOM keeps its settings (default.cfg), save games (doomsav*.dsg)
  and a log (doom.log) in the same folder.

KEYS
  Arrows          move and turn
  Ctrl            fire
  Space           open doors, use switches
  Shift (hold)    run
  Alt (hold)      strafe (arrows left/right move sideways)
  , and .         strafe left / right
  1 to 7          select weapon
  Tab             map
  Esc             menu (Enter selects, Esc goes back)
  F2 / F3         save / load game
  F4              sound volume
  F11             brightness (gamma)
  Pause           pause
  Y               answer yes (for example to quit)

OPTIONS (add them after "doom" on the command line)
  -window         play in a normal window, not on the full screen
  -scale 1        picture 320x200 (faster); default -scale 2 = 640x400
  -stretch        full screen 640x480 (correct 4:3 shape; slower)
  -static         keep the 20 Windows colours (full screen only)
  -nosound        no sound
  -sndlead N      sound queue in milliseconds (default 165). Bigger:
                  fewer gaps, but the sound comes later
  -stats          write the frame rate every 10 seconds to doom.log
  -nolog          no doom.log
  -warp 1 3       start in episode 1, map 3
  -skill 1..5     skill for -warp
  -timedemo demo1 speed test; shows the result at the end

The full screen mode uses all 256 colours of the display while DOOM is
the active program. The normal desktop colours come back when you
switch to another program or quit DOOM. A 65536-colour desktop works
too, but the game is slower there.

SOUND
  The sound driver must be installed (A:\SOUND\PS2SND).
  Without it, or with SOUND=0 in PS2NT.CFG, DOOM plays silently.
  The music is not played (Music Volume in the menu does nothing).

SOURCE
  The source code (GPL version 2) is in the ps2nt project, folder
  apps/doom. DOOM is (C) 1993-1996 id Software, Inc.
