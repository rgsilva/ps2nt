#!/bin/sh
# make check-stop: every block request PENDING at once (PS2BRSPIN=0: the miniport's timer path), text-mode
# setup to the hardware list, then <BUGCHECK> (ps2kbd calls KeBugCheckEx): the HAL must take the display
# back from ps2vid and show the text of the bug check.
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
IOP=$ROOT/iop
. "$IOP/tools/check.inc.sh"
NAME=check-stop
NEW=1 RMDISK=1 STOPOK=1 NV='PS2BRSPIN=0\nPS2KEYS7=<WAIT 2><BUGCHECK>' TMO=${TMO:-2400} \
	"$IOP/tools/nt.sh" $NAME bugcheck.steps || true
mark "block request spins 0 ms" "ARC: scripted key <BUGCHECK>" "ARC: fb: off after" "CON| *** STOP: 0x000000E2 (0x50533200" \
	"CON| Callee-Sp Return-Ra"
finish
