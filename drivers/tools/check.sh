#!/bin/sh
# make check: text-mode setup from the user's CD and the setup disk; the firmware answers the driver pages
# (nvram.txt as in the release), up to the partition screen.
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
IOP=$ROOT/iop
. "$IOP/tools/check.inc.sh"
NAME=check-drivers
NEW=1 RMDISK=1 UNTIL="Unpartitioned space" TMO=${TMO:-1800} "$IOP/tools/nt.sh" $NAME setup-auto.steps || bad "run"
mark "PS2DISK: ScsiPortInitialize = 00000000" "PS2DISK: target 1: bridge CD-ROM, type 5" "PS2VID: VideoPortInitialize = 00000000" \
	"PS2VID: mode 0 set: 640x480" "PS2KBD: class connected" "PS2KBD: enabled" "SCR|    Welcome to Setup." \
	"PlayStation 2 disk and CD-ROM (ps2disk)" "Pointing Device: PlayStation 2 USB mouse or gamepad (ps2kbd)" \
	"Keyboard: PlayStation 2 USB keyboard (ps2kbd)" "512 MB Disk 0 at Id 0 on bus 0 on ps2disk" "Unpartitioned space"
finish
