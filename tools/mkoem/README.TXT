PS2 NT SETUP DISK (ps2nt-oem.img, drive A: of Windows NT)
=========================================================

This disk has the HAL and all drivers for Windows NT 4.0 on the
PlayStation 2. Setup from the Microsoft CD reads it (TXTSETUP.OEM).
Keep ps2nt-oem.img in the folder PS2NT after the setup: drive A: is then your
driver disk. It is read-only.

NETWORK (after the setup)
  Control Panel > Network > Yes > Next. Select from list, Have Disk:
  A:\NET\PS2NET . The Windows NT files are on the CD: E:\MIPS
  All steps: A:\NET\PS2NET\README.TXT

SOUND
  Control Panel > Multimedia > Devices > Add > Unlisted or Updated Driver:
  A:\SOUND\PS2SND . Then restart.
  All steps: A:\SOUND\PS2SND\README.TXT

NEW DRIVER VERSIONS
  1. Shut down Windows NT. Copy the new ps2nt-oem.img (and the ps2arc.elf that
     came with it) into the folder PS2NT of the pendrive.
  2. Start Windows NT. In a Command Prompt type  A:\UPDATE
     It replaces only our files that are installed and different: disk, video,
     keyboard and mouse, network, sound, HAL. It compares every copy.
  3. Read the text. Then restart Windows NT.
  Back to the old files:  A:\RESTORE , then restart.
  Before an update make a copy of your disk image on the PC: that is the sure
  way back if Windows NT does not start any more.

FLOATING-POINT CORRECTION
  Some floating-point instructions of Windows NT give another result on the
  processor of the PS2. The disk driver ps2disk corrects them while Windows NT
  reads its files. No Microsoft file on the disk is changed. PS2FPFILTER=0 in
  PS2NT.CFG turns this off.

VIDEO DRIVER THROUGH THE CONTROL PANEL
  A:\UPDATE does this too. By hand: Display > Settings > Display Type >
  Change > Have Disk > A:\
