#!/bin/sh
# out/release/PS2NT/: the files that the user copies to the folder PS2NT of the pendrive. Only our own files:
# the user adds the Windows NT CD image as NTWKS40A.ISO.
#   ps2arc.elf, ps2nt-oem.img, PS2NT.CFG
#   nvram.txt          the firmware answers the driver pages of setup
#   nvram-manual.txt   the user answers them (rename it to nvram.txt)
#   disk0-512mb.zip, disk0-1gb.zip   each with an empty disk0.img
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
"$ROOT/tools/mkdisk/mkdisk.sh" -n -m -o "$T" > /dev/null
mv "$T/nvram.txt" "$OUT/nvram-manual.txt"
"$ROOT/tools/mkdisk/mkdisk.sh" -n -o "$OUT" > /dev/null
for d in 512:512mb 1024:1gb; do
	"$ROOT/tools/mkdisk/mkdisk.sh" -f -o "$T" -s "${d%%:*}" > /dev/null
	python3 -I -c '
import sys, zipfile
with zipfile.ZipFile(sys.argv[1], "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    z.write(sys.argv[2], "disk0.img")' "$OUT/disk0-${d##*:}.zip" "$T/disk0.img"
done
(cd "$OUT" && ls -l)
