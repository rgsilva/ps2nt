#!/bin/sh
# make check: text-mode setup from the CD-ROM unit of the bridge, driver pages BY HAND on the USB keyboard (as
# the nvram.txt of the release), up to the partition screen.
#   check.sh mass    make check-mass: the files on a pendrive image, automatic driver pages
#   check.sh diag    make check-mass-diag: ps2arc-diag.elf from the pendrive: units, read and write speed,
#                    keys while the disk is busy
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
IOP=$ROOT/iop
. "$IOP/tools/check.inc.sh"
case ${1:-hand} in
hand)
	NAME=check-iop
	NEW=1 AUTO=0 RMDISK=1 UNTIL="Unpartitioned space" TMO=${TMO:-2400} "$IOP/tools/nt.sh" $NAME setup-hand.steps || bad "run"
	;;
mass)
	NAME=check-mass
	NEW=1 MASS=1 RMDISK=1 UNTIL="Unpartitioned space" TMO=${TMO:-2400} "$IOP/tools/nt.sh" $NAME setup-auto.steps || bad "run"
	;;
diag)
	NAME=check-mass-diag
	NEW=1 MASS=1 ELF=diag RMDISK=1 UNTIL="ARC: STOP: halt" TMO=${TMO:-1200} "$IOP/tools/nt.sh" $NAME diag.steps || bad "run"
	;;
*) echo "usage: check.sh [mass|diag]" >&2; exit 2 ;;
esac
LOG=$IOP/build/$NAME/live/live.log
mark "ARC: sif: bound to server" "DIAG| bridge: bound to ntbridge" "unit 0: scsi(0)disk(0)rdisk(0), disk 512 MB" \
	"unit 1: scsi(0)cdrom(1)fdisk(0), CD-ROM"
if [ $NAME != check-iop ]; then
	mark "directory \"mass:/PS2NT/\" (bootdir= argument)" "IOP reset done" "BDM: usb0p1 mounted to fatfs" \
		"log file mass:/PS2NT/ps2nt-log.txt: boot" "ntbridge: slot 0: 1 fragment(s) on usb0"
fi
if [ $NAME = check-mass-diag ]; then
	mark "raw sectors): write" "(file I/O): write" "diagnostics done"
	if grep -a "DIAG| speed mass:.*): write" "$LOG" | grep -a -q -v "data ok"; then bad "speed test data"; fi
	grep -a "DIAG| speed mass:" "$LOG" | grep -a -q " [1-9][0-9]* key bytes" || bad "no key bytes during the disk test"
	grep -a "DIAG| speed" "$LOG" | sed 's/^\[[^]]*\] //' | sort -u | sed "s/^/$NAME: /"
else
	mark "SCR|    Welcome to Setup." "PS2DISK: target 1: bridge CD-ROM, type 5" "ntbridge: first keyboard bytes from nthid" \
		"512 MB Disk 0 at Id 0 on bus 0 on ps2disk" "Unpartitioned space"
fi
finish
