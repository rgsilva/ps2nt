#!/bin/sh
# Runs an r59emu test ELF in stock PCSX2 and keeps the log.
#   ./run.sh                       r59emu-selftrap.elf, interpreter
#   ELF=r59emu.elf ./run.sh interp the hardware-trap ELF (fails in stock PCSX2: no RI there)
# Results: logs/<elf>-<mode>.log (full PCSX2 log), logs/<elf>-<mode>.txt (R59EMU lines only).
set -eu
cd "$(dirname "$0")"
TOOLS=$(cd ../../tools && pwd)
ELF=${ELF:-r59emu-selftrap.elf}
[ -d "$TOOLS/pcsx2/data-interp" ] || "$TOOLS/pcsx2/mkconfigs.sh"
[ -f "$ELF" ] || { [ "$ELF" = r59emu-selftrap.elf ] && make SELFTRAP=1 || make; }
mkdir -p logs
[ $# -gt 0 ] || set -- interp
for mode in "$@"; do
	log=logs/${ELF%.elf}-$mode
	echo "== $mode ($ELF)"
	python3 -I "$TOOLS/pcsx2/runelf.py" "$ELF" --mode "$mode" --bin "${BIN:-stock}" --until "R59EMU END" \
		--timeout "${TIMEOUT:-150}" --log "$PWD/$log.log" -q || echo "($mode: no END marker)"
	sed 's/^\[ *[0-9.]*\] *//' "$log.log" | grep -E '^R59EMU' | awk '!seen[$0]++' > "$log.txt"
	cat "$log.txt"
done
