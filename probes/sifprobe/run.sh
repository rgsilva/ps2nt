#!/bin/sh
# Runs sifprobe in PCSX2 and keeps the logs.
#   ./run.sh                 modes: patched interp interp-cache
#   ./run.sh interp          one mode (data dirs of ../../tools/pcsx2/mkconfigs.sh)
# Results: logs/<mode>.log (full PCSX2 log), logs/<mode>.txt (probe and ntbridge lines).
set -eu
cd "$(dirname "$0")"
TOOLS=$(cd ../../tools && pwd)
[ -f sifprobe.elf ] || make
mkdir -p logs
[ $# -gt 0 ] || set -- patched interp interp-cache
for mode in "$@"; do
	log=logs/$mode
	case $mode in patched*) bin=${BIN:-patched} ;; *) bin=${BIN:-stock} ;; esac
	echo "== $mode ($bin)"
	python3 -I "$TOOLS/pcsx2/runelf.py" sifprobe.elf --mode "$mode" --bin "$bin" --until "SIFPROBE END" \
		--timeout "${TIMEOUT:-120}" --log "$PWD/$log.log" -q || echo "($mode: no END marker)"
	sed 's/^\[ *[0-9.]*\] *//' "$log.log" | grep -E '^(SIFPROBE|V[0-9]|S |ntbridge)' | awk '!seen[$0]++' > "$log.txt"
	echo "$(wc -l < "$log.txt") lines; last: $(tail -1 "$log.txt")"
done
