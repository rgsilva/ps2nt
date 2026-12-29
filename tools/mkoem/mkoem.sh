#!/bin/sh
# Setup disk for a stock Windows NT 4.0 MIPS CD: a 1.44 MB FAT12 floppy image with our HAL, all our
# drivers and TXTSETUP.OEM (docs/clean-port.md). It holds only our files. In the installed Windows NT it is
# drive A::
#   \TXTSETUP.OEM, \PS2NT.TAG, \HALPS2.DLL, \PS2DISK.SYS, \PS2VID.SYS, \PS2KBD.SYS    text-mode setup
#   \NET\PS2NET, \SOUND\PS2SND     Control Panel > Network, Multimedia (Have Disk)
#   \PS2VID.INF                    Display Type > Change > Have Disk
#   \UPDATE.BAT, \RESTORE.BAT      replace the installed files by the ones of this disk, and back
#   \README.TXT
#   mkoem.sh [-o OUT.img]     default out/ps2nt-oem.img; PS2NT.CFG: OEMDISK=
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
OUT=$ROOT/out/ps2nt-oem.img
while getopts o: opt; do
	case $opt in
	o) OUT=$OPTARG ;;
	*) exit 2 ;;
	esac
done
crlf() { sed 's/$/\r/' "$1" > "$2"; }
D=$ROOT/drivers
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
mkdir -p "$T/NET/PS2NET" "$T/SOUND/PS2SND"
put() { # FILE NAME
	[ -f "$1" ] || { echo "mkoem: missing $1 (make -C drivers)" >&2; exit 1; }
	cp "$1" "$T/$2"
}
put "$ROOT/hal/build/halps2.dll" HALPS2.DLL
put "$D/ps2disk/build/ps2disk.sys" PS2DISK.SYS
put "$D/ps2vid/build/ps2vid.sys" PS2VID.SYS
put "$D/ps2kbd/build/ps2kbd.sys" PS2KBD.SYS
put "$D/ps2net/build/ps2net.sys" NET/PS2NET/PS2NET.SYS
put "$D/ps2snd/build/ps2snd.sys" SOUND/PS2SND/PS2SND.SYS
put "$D/ps2snd/build/ps2mix.dll" SOUND/PS2SND/PS2MIX.DLL
crlf "$HERE/TXTSETUP.OEM" "$T/TXTSETUP.OEM"
crlf "$HERE/README.TXT" "$T/README.TXT"
crlf "$HERE/ps2vid.inf" "$T/PS2VID.INF"
crlf "$HERE/restore.reg" "$T/RESTORE.REG"
crlf "$HERE/net/oemsetup.inf" "$T/NET/PS2NET/OEMSETUP.INF"
crlf "$HERE/net/README.TXT" "$T/NET/PS2NET/README.TXT"
crlf "$HERE/sound/oemsetup.inf" "$T/SOUND/PS2SND/OEMSETUP.INF"
crlf "$HERE/sound/README.TXT" "$T/SOUND/PS2SND/README.TXT"
for f in update restore; do
	sed -e "/@LIST@/{r $HERE/list.bat" -e 'd;}' "$HERE/$f.bat" | sed 's/$/\r/' > "$T/$(echo $f | tr a-z A-Z).BAT"
done
# setup looks for the tag file of a removable disk in its root folder
for d in . NET/PS2NET SOUND/PS2SND; do printf 'PS2 NT setup disk\r\n' > "$T/$d/PS2NT.TAG"; done
mkdir -p "$(dirname "$OUT")"
rm -f "$OUT"
mformat -C -f 1440 -v PS2NTOEM -N 50533255 -i "$OUT" ::
mcopy -s -i "$OUT" "$T"/* ::
echo "mkoem: $OUT: $(stat -c %s "$OUT") bytes, $(mdir -/ -b -a -i "$OUT" :: | grep -vc '/$') files, $(mdir -i "$OUT" :: | grep -i 'bytes free' | tr -s ' ')"
