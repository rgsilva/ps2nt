PS2 sound (ps2snd) - wave output for Windows NT 4.0 on the PlayStation 2

What it does: Windows NT plays WAV sound through the sound chip of the PS2
(SPU2), on the TV or on the A/V output of the console. Sound Recorder, Media
Player, the Sounds control panel and the system sounds work. No MIDI, no
recording.

Files: OEMSETUP.INF (setup file), PS2SND.SYS (the driver), PS2MIX.DLL (the
volume control).

Needs: the ps2arc.elf of the same build (or newer). SOUND=0 in
PS2NT.CFG turns the sound off (Windows then has no sound device).

Install (log on as Administrator):
1. Start > Settings > Control Panel > Multimedia, page Devices.
2. Add..., select "Unlisted or Updated Driver", OK.
3. Type A:\SOUND\PS2SND, OK.
4. Select "PS2 sound (SPU2 wave output)", OK. This also installs the second
   entry, "PS2 sound (volume control)".
5. Windows says that the driver was added and asks to restart: Restart Now.
   (The driver already runs; programs that were open see the sound device
   only after the restart.)
6. After the restart and the logon you hear the logon sound.

Update an older PS2 sound driver: the same steps. Do not remove the old driver
first. At step 4 Windows says "The required ps2snd.sys driver is already on
the system": click New (not Current). Then Restart Now.

Volume: Control Panel > Multimedia, page Audio, the Playback "Volume" slider.
"Show volume control on the taskbar" gives the loudspeaker next to the clock:
click = volume and Mute, double-click = the Volume Control window.
There is one volume for left and right. Windows keeps it after a restart.

Test: Control Panel > Sounds, select an event with a sound (for example
"Default sound"), click the Play button (arrow). Or Start > Programs >
Accessories > Multimedia > Sound Recorder, File > Open
\WINNT\Media\tada.wav, Play.

Remove: Control Panel > Multimedia > Devices, Audio Devices, "Audio for PS2
sound", Remove.
