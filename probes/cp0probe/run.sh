#!/bin/sh
# Runs cp0probe in PCSX2 in each mode and keeps the logs.
#   ./run.sh                  modes: interp rec
#   ./run.sh interp rec-nofastmem ...
#   ELF=cp0probe-rec.elf TAG=-x ./run.sh rec    another build (made with SKIP=...), logs named <mode>-x
#   ./run.sh patched          the patched PCSX2 build (tools/pcsx2/build-patched.sh), EE interpreter
#   BIN=stock|patched|PATH    PCSX2 binary (default: patched for modes patched*, else the stock AppImage)
# Modes are the data directories made by ../../tools/pcsx2/mkconfigs.sh.
# Results: logs/<mode><TAG>.log (full PCSX2 log), logs/<mode><TAG>.txt (probe lines only).
set -eu
cd "$(dirname "$0")"
TOOLS=$(cd ../../tools && pwd)
ELF=${ELF:-cp0probe.elf}
TAG=${TAG:-}
[ -f "$ELF" ] || make EE_BIN="$ELF"
mkdir -p logs
[ $# -gt 0 ] || set -- interp rec
for mode in "$@"; do
	log=logs/$mode$TAG
	[ -d "$TOOLS/pcsx2/data-$mode" ] || "$TOOLS/pcsx2/mkconfigs.sh"
	case $mode in patched*) bin=${BIN:-patched} ;; *) bin=${BIN:-stock} ;; esac
	echo "== $mode ($ELF, $bin)"
	python3 -I "$TOOLS/pcsx2/runelf.py" "$ELF" --mode "$mode" --bin "$bin" --until "CP0PROBE END" \
		--timeout "${TIMEOUT:-90}" --log "$PWD/$log.log" -q || echo "($mode: no END marker)"
	# probe lines are "<case><letter> ..." and CP0PROBE markers; printf repeats them, keep the first copy
	sed 's/^\[ *[0-9.]*\] *//' "$log.log" | grep -E '^(CP0PROBE|[0-9]+[a-z] )' | awk '!seen[$0]++' > "$log.txt"
	echo "$(wc -l < "$log.txt") lines; last: $(tail -1 "$log.txt")"
done
