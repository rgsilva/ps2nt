# sound driver from the setup disk; ends before the restart
@include run.inc
@type control mmsys.cpl,,4\n
@sleep 25
@shot snd-01-devices
@key alt+a
@wait Unlisted or Updated Driver
@sleep 3
@key Return
@wait Insert the disk with the unlisted, updated,
@sleep 3
@type A:\SOUND\PS2SND\n
@wait PS2 sound (volume control)
@sleep 3
@shot snd-02-list
@key Return
@wait Restart Now
@sleep 3
@shot snd-03-restart
# "Don't Restart Now": the steps restart through the Start menu
@key Return
@sleep 5
@key Escape
@sleep 5
