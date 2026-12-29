#!/bin/sh
# Makes the files of a new PS2 NT installation in DIR:
#   disk0.img   sparse disk image, SIZE MB (default 512): MBR, partition 1 = FAT16 ARC system partition
#               of 16 MB (label PS2SYS); text-mode setup makes the Windows NT partition in the rest
#   nvram.txt   firmware environment: starts text-mode setup from the CD, the firmware answers the
#               driver pages (tools/release/auto.keys); -m: the user answers them
#   PS2NT.CFG   tools/release/PS2NT.CFG
#   mkdisk.sh -o DIR [-s SIZE_MB] [-m] [-f] [-n]    -f: replace an existing disk image; -n: no disk image
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
REL=$HERE/../release
DIR=
SIZE=512
FORCE=0
MANUAL=0
NODISK=0
while getopts o:s:mfn opt; do
	case $opt in
	o) DIR=$OPTARG ;;
	s) SIZE=$OPTARG ;;
	m) MANUAL=1 ;;
	f) FORCE=1 ;;
	n) NODISK=1 ;;
	*) exit 2 ;;
	esac
done
[ -n "$DIR" ] || { echo "usage: mkdisk.sh -o DIR [-s SIZE_MB] [-m] [-f] [-n]" >&2; exit 2; }
PATH=$PATH:/usr/sbin
mkdir -p "$DIR"
IMG=$DIR/disk0.img
if [ $NODISK = 1 ]; then
	:
elif [ -e "$IMG" ] && [ $FORCE = 0 ]; then
	echo "mkdisk: $IMG exists (use -f to replace it)"
else
	T=$DIR/.sys.part
	rm -f "$T"
	# 16 MB minus the 32 sectors before the partition
	mkfs.fat -C -F 16 -n PS2SYS -i 50533253 "$T" $((16 * 1024 - 16)) > /dev/null
	python3 -I "$HERE/mkdisk.py" "$IMG" "$SIZE" "$T"
	rm -f "$T"
fi
# CR LF: for Windows editors; the firmware reads both
if [ $MANUAL = 1 ]; then cat "$REL/nvram-manual.txt"; else cat "$REL/nvram-manual.txt" "$REL/auto.keys"; fi | sed 's/$/\r/' > "$DIR/nvram.txt"
sed 's/$/\r/' "$REL/PS2NT.CFG" > "$DIR/PS2NT.CFG"
echo "mkdisk: $DIR: nvram.txt ($([ $MANUAL = 1 ] && echo "driver pages by hand" || echo "automatic driver pages")), PS2NT.CFG"
