#!/bin/sh
# make check-install (about 1 hour): the whole way of a user in the patched PCSX2.
#   1. install    new disk, stock CD, setup disk, automatic driver pages, GUI-mode setup, first logon, Notepad,
#                 shut down (host: files, USB keyboard and mouse). The disk is kept: iop/build/base/
#   2. installed  a copy: fpcheck.exe, Calculator, A:\UPDATE, 704x480 in 480p, sound driver from A:
#   3. net        a copy on a pendrive image: network from A:, DHCP, download (PCSX2 answers no DNS query and no ping here)
#   check-install.sh [install|installed|net]...     default: all three
# Look at the pictures iop/build/check-*/live/*.png: the script cannot see all of it.
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
IOP=$ROOT/iop
. "$IOP/tools/check.inc.sh"
B=$IOP/build
[ $# -gt 0 ] || set -- install installed net
for step in "$@"; do
	NAME=check-$step
	LOG=$B/$NAME/live/live.log
	case $step in
	install)
		NEW=1 TMO=${TMO:-7200} "$IOP/tools/nt.sh" $NAME install.steps || bad "run"
		steps_done
		mark "words patched in memory" "This portion of Setup has completed successfully" "ARC: restart (Reboot), restart 2" \
			"PS2MOU: class connected" "STAT| fp filter: corrected"
		if [ $FAIL = 0 ]; then
			mkdir -p "$B/base"
			mv "$B/$NAME/disk0.img" "$B/base/disk0.img"
			cp "$B/$NAME/nvram.txt" "$B/base/nvram.txt"
		fi
		;;
	installed)
		"$ROOT/tools/fpscan/test/build.sh" "$B/fpcheck.exe" > /dev/null
		CFG='VIDEO=480p\nVIDEO_HWPOINTER=1' PUT=$B/fpcheck.exe GET=fp.txt RMDISK=1 "$IOP/tools/nt.sh" $NAME installed.steps || bad "run"
		steps_done
		if [ -s "$B/$NAME/get/fp.txt" ]; then
			tail -n 1 "$B/$NAME/get/fp.txt" | sed "s/^/$NAME: fpcheck: /"
			grep -q ' 0 wrong' "$B/$NAME/get/fp.txt" || bad "fpcheck: wrong results (get/fp.txt)"
		else
			bad "no output of fpcheck.exe"
		fi
		mark "ARC: fb: mode 704x480" "STAT| snd"
		;;
	net)
		NET=1 RMDISK=1 TMO=${TMO:-7200} "$IOP/tools/nt.sh" $NAME net-install.steps || bad "run"
		steps_done
		mark "ntbridge: network: ntnet found, all frames go to NT" "PS2NET: adapter " "PS2NET: packet filter"
		grep -q 'ftp: greeting .* sent' "$B/$NAME/nethost.out" || bad "no download (nethost.out)"
		if grep -a -q 'WD| PS2NT WATCHDOG' "$LOG"; then bad "watchdog event"; fi
		grep -a 'STAT| net' "$B/$NAME/log.txt" | tail -n 1 | sed "s/^/$NAME: /"
		;;
	*) echo "usage: check-install.sh [install|installed|net]..." >&2; exit 2 ;;
	esac
	finish
done
