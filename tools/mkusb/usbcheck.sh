#!/bin/sh
# Reads a pendrive image of Mode B with mtools (no mount): the /PS2NT files, the log file, the
# NVRAM file and the NT disk image inside it. Works on a real pendrive dump too
# (dd if=/dev/sdX of=usb.img): MBR, GPT or no partition table (OFF=bytes sets the offset). FAT only.
#   usbcheck.sh USB.img
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
IMG=$1
# byte offset of the file system: no partition table (FAT boot sector in sector 0), MBR or GPT
OFF=${OFF:-$(python3 -I -c '
import struct, sys
f = open(sys.argv[1], "rb")
s0 = f.read(512)
if s0[82:87] == b"FAT32" or s0[54:58] == b"FAT1" or s0[3:11] == b"EXFAT   ":
    print(0)
elif s0[450] == 0xEE:
    f.seek(1024)
    print(struct.unpack_from("<Q", f.read(128), 32)[0] * 512)
else:
    print(struct.unpack_from("<I", s0, 454)[0] * 512)
' "$IMG")}
M="$IMG@@$OFF"
fail=0
mdir -i "$M" ::/PS2NT | grep -i 'elf\|cfg\|iso\|img\|txt\|old\|tmp' | sed 's/^/files: /'
if mtype -i "$M" ::/PS2NT/ps2nt-log.txt > "$IMG.log.txt" 2> /dev/null; then
	echo "log: ps2nt-log.txt: $(wc -c < "$IMG.log.txt") bytes, $(wc -l < "$IMG.log.txt") lines; first line: $(head -n 1 "$IMG.log.txt")"
	for k in "ps2arc launcher" "ntbridge: slot 0" "DIAG| " "CON| " "STAT| " "WD| " "nthid: " "restart"; do
		echo "log: lines with \"$k\": $(grep -a -c -F "$k" "$IMG.log.txt" || true)"
	done
	if grep -a -q '[^[:print:][:space:]]' "$IMG.log.txt"; then echo "log: NOT plain text"; fail=1; fi
	head -n 1 "$IMG.log.txt" | grep -q '^PS2NT log, boot ' || { echo "log: no header line"; fail=1; }
	tail -n 12 "$IMG.log.txt" | sed 's/^/log| /'
	echo "log: copy in $IMG.log.txt"
else
	echo "log: no ps2nt-log.txt"
	fail=1
fi
if mtype -i "$M" ::/PS2NT/nvram.txt > "$IMG.nvram.txt" 2> /dev/null; then
	echo "nvram: $(wc -c < "$IMG.nvram.txt") bytes"
	grep -a '^OSLOADER=\|^SYSTEMPARTITION=\|^OSLOADPARTITION=' "$IMG.nvram.txt" | sed 's/^/nvram: /'
else
	echo "nvram: no nvram.txt"
	fail=1
fi
for f in disk0.img NTWKS40A.ISO; do
	echo "fragments: $f: $(mshowfat -i "$M" "::/PS2NT/$f" | tr -cd '<' | wc -c)"
done
D=$IMG.disk0.tmp
rm -f "$D"
if mcopy -n -i "$M" ::/PS2NT/disk0.img "$D" 2> /dev/null; then
	echo "disk: disk0.img $(stat -c %s "$D") bytes"
	if NTOFF=$(python3 -I "$HERE/../mkdisk/ntpart.py" "$D" 2> /dev/null); then
		mdir -i "$D@@$NTOFF" ::/ 2>&1 | tail -n 2 | sed 's/^/disk: NT partition: /'
		mdir -i "$D@@$NTOFF" ::/WINNT/system32/drivers 2>&1 | grep -i 'ps2' | sed 's/^/disk: drivers: /'
	else
		echo "disk: no NT partition yet"
	fi
	rm -f "$D"
else
	echo "disk: cannot read disk0.img"
	fail=1
fi
exit $fail
