#!/bin/sh
# Pendrive image (ps2arc started from uLaunchELF as mass:/PS2NT/ps2arc.elf): an image file with an
# MBR (one partition, type 0x0c FAT32 LBA, from sector 2048, as Windows and Linux make them) and a
# FAT32 file system with the folder /PS2NT. The files come from DIR: ps2arc.elf, PS2NT.CFG,
# NTWKS40A.ISO, disk0.img (full size: FAT32 has no sparse files), nvram.txt, ps2nt-oem.img and, if
# they are there, ps2arc-diag.elf and cd2.iso. mtools only: no mount, no root. The files are copied
# one after the other into a new file system, so each one is one contiguous fragment (ntbridge
# reads and writes the images as raw sectors of their fragments).
#
#   mkusb.sh -d DIR [-o IMG] [-s SIZE_MB] [-c CLUSTER_KB] [-l dos|gpt|none]
#            [-f fat32|fat16|exfat] [-F HOLES] [-G GAP_MB] [-q]
#     -o  image file (default DIR/ps2nt-usb.img)
#     -s  image size in MB (default: the files + 128 MB, at least 512)
#     -c  cluster size in KB (default 4: what Windows takes for FAT32 up to 8 GB; exFAT 32; 0 = 512 bytes)
#     -l  partition table: dos (MBR, default), gpt (sgdisk, one "Microsoft basic data" partition
#         from sector 2048, as macOS/Windows/Linux tools make it), none (file system in sector 0,
#         "superfloppy")
#     -f  file system (default fat32); exfat with mkexfat.py (no mkfs.exfat here)
#     -F  FAT only: HOLES free 1 MB holes before the disk image is copied: the image gets about
#         HOLES + 1 fragments
#     -G  the files start after GAP_MB MB (FAT: a filler file copied first and removed after;
#         exFAT: free clusters)
#     -q  short output
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
DIR=
IMG=
SIZE=
CL=4
QUIET=0
LABEL=dos
FS=fat32
HOLES=0
GAP=0
while getopts d:o:s:c:l:f:F:G:q opt; do
	case $opt in
	d) DIR=$OPTARG ;;
	o) IMG=$OPTARG ;;
	s) SIZE=$OPTARG ;;
	c) CL=$OPTARG ;;
	l) LABEL=$OPTARG ;;
	f) FS=$OPTARG ;;
	F) HOLES=$OPTARG ;;
	G) GAP=$OPTARG ;;
	q) QUIET=1 ;;
	*) exit 2 ;;
	esac
done
[ -n "$DIR" ] || { echo "usage: mkusb.sh -d DIR [-o IMG] [-s SIZE_MB] [-c CLUSTER_KB] [-q]" >&2; exit 2; }
IMG=${IMG:-$DIR/ps2nt-usb.img}
for t in sfdisk mkfs.fat mmd mcopy mshowfat; do
	command -v $t > /dev/null || [ -x /usr/sbin/$t ] || { echo "mkusb: $t not installed (dosfstools, mtools, fdisk)" >&2; exit 1; }
done
PATH=$PATH:/usr/sbin
FILES="ps2arc.elf"
[ -f "$DIR/ps2arc-diag.elf" ] && FILES="$FILES ps2arc-diag.elf"
FILES="$FILES PS2NT.CFG NTWKS40A.ISO disk0.img nvram.txt ps2nt-oem.img"
[ -f "$DIR/cd2.iso" ] && FILES="$FILES cd2.iso"
need=0
for f in $FILES; do
	[ -f "$DIR/$f" ] || { echo "mkusb: missing $DIR/$f" >&2; exit 1; }
	need=$((need + $(stat -L -c %s "$DIR/$f")))
done
if [ -z "$SIZE" ]; then
	SIZE=$(((need >> 20) + 128 + GAP + HOLES * 2))
	[ "$SIZE" -ge 512 ] || SIZE=512
fi
[ "$FS" = exfat ] && [ "$CL" = 4 ] && CL=32
case $CL in 0 | 1 | 2 | 4 | 8 | 16 | 32 | 64 | 128) ;; *) echo "mkusb: cluster size $CL KB: use 1 to 128 (0: 512 bytes)" >&2; exit 2 ;; esac
SPC=$((CL * 2))
[ "$CL" = 0 ] && SPC=1
rm -f "$IMG"
truncate -s "${SIZE}M" "$IMG"
START=2048
case $FS in fat32) TYPE=c ;; fat16) TYPE=e ;; exfat) TYPE=7 ;; *) echo "mkusb: -f $FS?" >&2; exit 2 ;; esac
case $LABEL in
dos) printf 'label: dos\nstart=2048, type=%s\n' $TYPE | sfdisk -q "$IMG" > /dev/null ;;
gpt) sgdisk -o -n 1:2048:0 -t 1:0700 -c 1:PS2NT "$IMG" > /dev/null 2>&1 ;;
none) START=0 ;;
*) echo "mkusb: -l $LABEL?" >&2; exit 2 ;;
esac
END=$((SIZE * 2048))
[ "$LABEL" = gpt ] && END=$((END - 34))
PART=$((END - START))
if [ "$FS" = exfat ]; then
	# shellcheck disable=SC2086
	python3 -I "$HERE/mkexfat.py" "$IMG" $START $PART --cluster-kb "$CL" --gap-mb "$GAP" \
		$(for f in $FILES; do printf '%s ' "$DIR/$f"; done)
	echo "mkusb: $IMG: $SIZE MB, $LABEL + exFAT (cluster $CL KB) from sector $START"
	exit 0
fi
mkfs.fat -F "${FS#fat}" -s $SPC -S 512 -h $START --offset $START -n PS2NT -i 50533255 "$IMG" $((PART / 2)) > /dev/null
M="$IMG@@$((START * 512))"
mmd -i "$M" ::/PS2NT
g=0
while [ $g -lt "$GAP" ]; do
	# filler files of at most 2 GB (FAT files end below 4 GB)
	n=$((GAP - g > 2048 ? 2048 : GAP - g))
	truncate -s "${n}M" "$IMG.gap"
	mcopy -i "$M" "$IMG.gap" "::/PS2NT/gap$g.tmp"
	rm -f "$IMG.gap"
	g=$((g + n))
done
i=0
if [ "$HOLES" -gt 0 ]; then
	truncate -s 1M "$IMG.hole"
	while [ $i -lt $((HOLES * 2)) ]; do
		mcopy -i "$M" "$IMG.hole" "::/PS2NT/h$i.tmp"
		i=$((i + 1))
	done
	rm -f "$IMG.hole"
	i=0
	while [ $i -lt $((HOLES * 2)) ]; do
		mdel -i "$M" "::/PS2NT/h$i.tmp"
		i=$((i + 2))
	done
	# FSINFO next free cluster "unknown": mtools then fills the holes from the start
	[ "$FS" = fat32 ] && printf '\377\377\377\377' | dd of="$IMG" bs=1 seek=$(((START + 1) * 512 + 492)) conv=notrunc status=none
fi
ORDER=$FILES
[ "$HOLES" -gt 0 ] && ORDER="disk0.img $(echo "$FILES" | sed 's/ disk0.img//')" # the disk image gets the holes
for f in $ORDER; do
	mcopy -i "$M" "$DIR/$f" "::/PS2NT/$f"
done
i=1
while [ $i -lt $((HOLES * 2)) ]; do
	mdel -i "$M" "::/PS2NT/h$i.tmp"
	i=$((i + 2))
done
g=0
while [ $g -lt "$GAP" ]; do
	mdel -i "$M" "::/PS2NT/gap$g.tmp"
	g=$((g + (GAP - g > 2048 ? 2048 : GAP - g)))
done
echo "mkusb: $IMG: $SIZE MB, $LABEL + $FS (cluster $CL KB) from sector $START"
[ $QUIET = 1 ] && exit 0
mdir -i "$M" ::/PS2NT | sed 's/^/mkusb:   /'
for f in disk0.img NTWKS40A.ISO; do
	n=$(mshowfat -i "$M" "::/PS2NT/$f" | tr -cd '<' | wc -c)
	echo "mkusb: $f: $n fragment(s)"
done
