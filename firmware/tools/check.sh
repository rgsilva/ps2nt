#!/bin/sh
# make check: the firmware alone, no Windows NT file is used (an empty disk image, no CD-ROM):
#   1. r59emu.elf (probes/r59emu): the self test of the instruction emulator on the EE
#   2. ps2arc-diag.elf: takeover, SIF, bridge, units, network and sound diagnostics, disk speed, keyboard
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
IOP=$ROOT/iop
. "$IOP/tools/check.inc.sh"
NAME=check-firmware
RUN=$IOP/build/$NAME
rm -rf "$RUN"
mkdir -p "$RUN"
"$ROOT/tools/pcsx2/mkconfigs.sh" > /dev/null
python3 "$ROOT/tools/pcsx2/runelf.py" "$ROOT/probes/r59emu/r59emu.elf" --mode patched --until "R59EMU END" --timeout 300 \
	--log "$RUN/r59emu.log" -q || true
sed 's/^\[ *[0-9.]*\] *//' "$RUN/r59emu.log" | grep '^R59EMU' | awk '!s[$0]++' > "$RUN/r59emu.txt" || true
tail -n 3 "$RUN/r59emu.txt" | sed "s/^/$NAME: /"
grep -q 'R59EMU END' "$RUN/r59emu.txt" || bad "r59emu.elf: no R59EMU END"
if grep -q 'fail=[1-9]\|panic' "$RUN/r59emu.txt"; then bad "r59emu.elf: see r59emu.txt"; fi

"$ROOT/tools/mkdisk/mkdisk.sh" -o "$RUN" -f > /dev/null
printf 'DISK=disk0.img\nNVRAM=nvram.txt\nOEMDISK=0\n' > "$RUN/PS2NT.CFG"
cp "$ROOT/firmware/ps2arc-diag.elf" "$RUN/ps2arc.elf"
cp "$ROOT/firmware/build-diag/ps2arc-fw.elf" "$RUN/"
python3 "$IOP/tools/live.py" "$RUN/ps2arc.elf" --mode patched-gui --steps "$IOP/tools/steps/diag.steps" --out "$RUN/live" \
	--until "ARC: STOP: halt" --timeout "${TMO:-900}" > "$RUN/live.out" 2>&1 || true
mark "ntbridge: ntbridge" "ARC: ps2arc firmware" "ARC: sif: bound to server" "DIAG| bridge: bound to ntbridge" \
	"DIAG| unit 0: scsi(0)disk(0)rdisk(0), disk 512 MB" "data ok" "diagnostics done" \
	"system halted (diagnostics build: NT not started)"
# x y z Return = 8 bytes; the release of Escape can come late
grep -a -q 'DIAG: [89] key bytes' "$RUN/live/live.log" || bad "key bytes"
rm -f "$RUN/disk0.img"
finish
