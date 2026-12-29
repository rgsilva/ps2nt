DUKE NUKEM 3D for Windows NT 4.0 MIPS (ps2nt: NT on the PlayStation 2)
=====================================================================

Duke Nukem 3D (3D Realms source, GPL; Build engine by Ken Silverman) through
the Chocolate Duke3D port, built as a native Win32 MIPS program. Shareware
1.3D episode 1 "L.A. Meltdown" (DUKE3D.GRP).
Software renderer, 320x200 shown 2x. Sound effects and speech; no music, no
network game.

INSTALL
  unzip duke3d.zip -d D:\DUKE3D
  D:\DUKE3D\DUKE3D
  (unzip.exe for NT MIPS is in ../utils/ on the same web server.)
  DUKE3D.EXE and DUKE3D.GRP must stay together. The config (DUKE3D.CFG),
  savegames (GAME*.SAV) and DUKE3D.LOG are written there.

KEYS (Duke Nukem 3D defaults)
  Up / Down     move                 Left / Right   turn
  Ctrl          fire                 Space          open, use
  Shift         run                  Caps Lock      always run on/off
                (always run is on at the start, as in Chocolate Duke3D)
  A             jump                 Z              crouch
  Alt + arrows  strafe               , and .        strafe left / right
  Page Up/Down  look up / down       Home / End     aim up / down
  1 - 0         weapons              Enter          use the inventory item
  [ and ]       choose inventory     Tab            map
  - and =       smaller / bigger view (a smaller view is faster)
  Esc           menu                 F2 save  F3 load  F4 sound
  F6            quick save           F9            quick load
  F10           quit (asks Y/N)      Mouse (full screen): turn, left button fires
  Alt+F4 quits at once.

OPTIONS (after DUKE3D on the command line)
  -scale 1        320x200 picture, no 2x stretch (faster)
  -stretch        stretch the picture to the whole screen
  -window         in a window (the mouse is not used; -mouse uses it)
  -res W H        draw at W x H (e.g. -res 640 400; much slower)
  -nomouse        no mouse
  -nosound        no sound (nothing is loaded for it)
  -sndlead N      sound queue in milliseconds (default 165). Bigger: fewer
                  gaps, but the sound comes later
  -stats          frames per second every 10 s into DUKE3D.LOG
  -diag           once a second a DIAG| line in DUKE3D.LOG (game clock,
                  position, speed, ammo)
  -nolog          no DUKE3D.LOG
  Duke's own options also work, e.g. /l1 /s2 (start level 1 at skill 2).

SOUND
  The sound driver must be installed (A:\SOUND\PS2SND). Without it,
  or with SOUND=0 in PS2NT.CFG, the game plays silently. F4 opens the sound
  menu (volume, Duke talk, ambience, flip stereo). The MIDI music is not played,
  and there is no echo effect in caves and tunnels.

NEW IN THIS VERSION (2026-12-28)
  Sound effects and speech.

NEW IN THE 2ND BUILD (2026-12-27)
  With a 65536-colour desktop the 3D Realms logo and the "Entering" screen
  had wrong colours (blue on black, or too dark). Fixed. In 256 colours a
  short blue flash in fades is gone too. 256 colours is still faster.

WHAT TO SEND BACK (if something is wrong)
  DUKE3D -stats -diag, start a new game, walk forward a few seconds, fire the
  pistol, quit with F10, Y and Enter (the shareware order screens). Send
  DUKE3D.LOG. Expected in the DIAG| lines: "clock 120" (120 clock ticks a
  second), "tics 30" (30 game tics a second), while walking "step 172"
  (always-run is on at first; "step 86" with it off), while turning "turn 60"
  (30 with always-run off).

NOTES
  NT has only about 4.5 MB of free memory before the game starts; Duke uses
  about 7 MB for its pictures, so the first minutes of a level load from the
  disk (and page) more than later.
  Licences: Duke Nukem 3D source GPL version 2 (COPYING.TXT; 3D Realms).
  Build engine: BUILDLIC.TXT (Ken Silverman; free, no commercial use).
  "Build Engine & Tools" Copyright (c) 1993-1997 Ken Silverman
  Ken Silverman's official web site: "http://www.advsys.net/ken"
  See the included license file "BUILDLIC.TXT" for license info.
  Chocolate Duke3D by Fabien Sanglard and others. DUKE3D.GRP is the Duke
  Nukem 3D shareware data (3D Realms; free to copy, see LICENSE.TXT).
  No demo loop: this source (1.5) refuses the three DEMO?.DMO files of the
  shareware package ("version 0"), so they are left out.
