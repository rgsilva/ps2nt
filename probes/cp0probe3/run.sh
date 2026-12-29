#!/bin/sh
# Runs cp0probe3 in PCSX2 in each mode and keeps the logs.
#   ./run.sh                  mode: interp
#   ./run.sh interp interp-cache ...
#   ELF=cp0probe3-risky.elf TAG=-risky ./run.sh interp    another build, logs named <mode>-risky
# Modes are the data directories made by ../../tools/pcsx2/mkconfigs.sh.
# Results: logs/<mode><TAG>.log (full PCSX2 log), logs/<mode><TAG>.txt (probe lines only).
set -eu
cd "$(dirname "$0")"
TOOLS=$(cd ../../tools && pwd)
ELF=${ELF:-cp0probe3.elf}
TAG=${TAG:-}
[ -d "$TOOLS/pcsx2/data-interp" ] || { echo "no $TOOLS/pcsx2/data-interp; run $TOOLS/pcsx2/mkconfigs.sh"; exit 1; }
[ -f "$ELF" ] || { if [ "$ELF" = cp0probe3-risky.elf ]; then make risky; else make EE_BIN="$ELF"; fi; }
mkdir -p logs
[ $# -gt 0 ] || set -- interp
for mode in "$@"; do
	log=logs/$mode$TAG
	echo "== $mode ($ELF)"
	python3 -I "$TOOLS/pcsx2/runelf.py" "$ELF" --mode "$mode" --bin "${BIN:-stock}" --until "CP0PROBE3 END" \
		--timeout "${TIMEOUT:-900}" --log "$PWD/$log.log" -q || echo "($mode: no END marker)"
	# probe lines are "<case><letter> ..." and CP0PROBE3 markers; printf repeats them, keep the first copy
	sed 's/^\[ *[0-9.]*\] *//' "$log.log" | grep -E '^(CP0PROBE|[0-9]+[a-z] )' | awk '!seen[$0]++' > "$log.txt"
	echo "$(wc -l < "$log.txt") lines; last: $(tail -1 "$log.txt")"
done
