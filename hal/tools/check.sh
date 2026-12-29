#!/bin/sh
# make check: SETUPLDR and the stock kernel of the user's CD with our HAL, up to the Welcome screen of
# text-mode setup: kernel patched in memory, HAL banner, phase 1 self test of the emulator.
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
IOP=$ROOT/iop
. "$IOP/tools/check.inc.sh"
NAME=check-hal
NEW=1 RMDISK=1 UNTIL="SCR|    Welcome to Setup." TMO=${TMO:-1200} "$IOP/tools/nt.sh" $NAME - || bad "run"
mark "ARC: SETUPLDR has the name ntkrnlmp.exe 3 times: it loads ntoskrnl.exe" "words patched in memory" \
	"HAL: halps2 processor 0" "HAL: phase 0 done" "CON| Microsoft (R) Windows NT (TM) Version 4.0 (Build 1381)" \
	"CON| 1 System Processor" "HAL: boot driver atdisk.sys: PC hardware only, not started"
grep -a -q 'HALTEST: .*PASS' "$IOP/build/$NAME/live/live.log" || bad "no HALTEST PASS line"
grep -a 'HAL: kernel\|HALTEST' "$IOP/build/$NAME/log.txt" | sed "s/^/$NAME: /"
finish
