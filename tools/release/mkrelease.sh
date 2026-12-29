#!/bin/sh
# out/release/PS2NT/: the files that the user copies to the folder PS2NT of the pendrive. Only our own files:
# the user adds the Windows NT CD image as NTWKS40A.ISO.
#   ps2arc.elf, ps2nt-oem.img, PS2NT.CFG
#   nvram.txt          the user answers the driver pages of setup
#   nvram-auto.txt     the firmware answers them (rename it to nvram.txt)
#   disk0.img          empty disk, DISK_MB (default 1024), sparse
#   licenses/          notices that a binary release must carry (THIRD-PARTY.md)
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
OUT=${1:-$ROOT/out/release}/PS2NT
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
rm -rf "$OUT"
mkdir -p "$OUT"
cp "$ROOT/firmware/ps2arc.elf" "$ROOT/out/ps2nt-oem.img" "$OUT/"
mkdir "$OUT/licenses"
for f in LICENSE:ps2nt.txt THIRD-PARTY.md:third-party.txt licenses/AFL-2.0.txt:AFL-2.0.txt licenses/LGPL-2.txt:LGPL-2.txt \
	emu/softfloat/COPYING.txt:SoftFloat.txt; do
	sed 's/\r*$/\r/' "$ROOT/${f%%:*}" > "$OUT/licenses/${f##*:}"
done
"$ROOT/tools/mkdisk/mkdisk.sh" -n -o "$T" > /dev/null
mv "$T/nvram.txt" "$OUT/nvram-auto.txt"
"$ROOT/tools/mkdisk/mkdisk.sh" -f -m -o "$OUT" -s "${DISK_MB:-1024}" > /dev/null
(cd "$OUT" && ls -l)
