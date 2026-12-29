WOLFENSTEIN 3D for Windows NT 4.0 MIPS (ps2nt: NT on the PlayStation 2)
=====================================================================

Wolfenstein 3D (id Software source, GPL, through the Wolf4SDL port) built as
a native Win32 MIPS program. Shareware episode 1 "Escape from Wolfenstein"
(the *.WL1 files of Wolfenstein 3D 1.4 shareware). Sound effects; no music.

INSTALL
  unzip wolf3d.zip -d D:\WOLF3D
  D:\WOLF3D\WOLF3D
  (unzip.exe for NT MIPS is in ../utils/ on the same web server.)
  WOLF3D.EXE and the *.WL1 files must stay together. The config (CONFIG.WL1),
  savegames (SAVEGAM?.WL1) and WOLF3D.LOG are written there.

KEYS (Wolfenstein 3D defaults)
  Arrows        move / turn          Ctrl or left mouse button   fire
  Alt + arrows  strafe               Space                       open doors, use
  Shift         run                  1 - 4                       weapons
  Esc           menu                 Enter                       select in menus
  F1 help  F2 save  F3 load  F4 sound  F5 view size  F6 controls  F7 end game
  F8 quick save  F9 quick load  F10 quit (asks Y/N)  Pause  pause
  Mouse (full screen): left/right turns, forward/back moves.
  The game starts at "Read This!" in the menu: Up to "New Game".

OPTIONS (after WOLF3D on the command line)
  -scale 1        320x200 picture, no 2x stretch (faster)
  -stretch        stretch the picture to the whole screen
  -window         in a window (the mouse is not used; -mouse uses it)
  -nomouse        no mouse
  -nosound        no sound
  -sndlead N      sound queue in milliseconds (default 165). Bigger: fewer
                  gaps, but the sound comes later
  -stats          frames per second every 10 s into WOLF3D.LOG
  -diag           once a second a DIAG| line in WOLF3D.LOG (game tics,
                  position, distance moved per second)
  -nolog          no WOLF3D.LOG
  Wolf4SDL options also work, e.g. --res 640 400 (draws at 640x400, shown 1x),
  --tedlevel N --normal (start level N at once), --nowait (skip the title).

SOUND
  The sound driver must be installed (A:\SOUND\PS2SND). Without it,
  or with SOUND=0 in PS2NT.CFG, the game plays silently.
  Voices, dogs, doors and weapons are the digitized sounds. All other effects
  (pickups, menu, "no way", ...) are the PC speaker beeps of the DOS game. The
  AdLib versions of the effects and the AdLib music are not played.
  F4 opens the sound menu: each kind can be switched off. The game has no
  volume setting: use the volume control of the taskbar.

NEW IN THIS VERSION (2026-12-28)
  Sound effects. The sound settings in an old CONFIG.WL1 (all off) are switched on
  once.

NEW IN THE 2ND BUILD (2026-12-27)
  With a 65536-colour desktop the PG-13 screen, the title picture and all fades
  had wrong colours (blue on black, or too dark). Fixed. In 256 colours a
  short blue flash in fades is gone too. 256 colours is still faster.

WHAT TO SEND BACK (if something is wrong)
  WOLF3D -stats -diag, play a little, quit with F10 and Y. Send WOLF3D.LOG.
  While walking forward the DIAG| lines should show "tics 70" (70 game tics
  a second) and "moved" about 5600 (5.6 tiles a second; with Shift about 11000
  but at most what the walls allow).

NOTES
  Licence: Wolfenstein 3D source GPL version 2 (COPYING.TXT; id Software,
  Wolf4SDL by Moritz "Ripper" Kroll and others). The *.WL1 files are the
  Wolfenstein 3D shareware data (Apogee/id Software, free to copy; see
  VENDOR.DOC).
