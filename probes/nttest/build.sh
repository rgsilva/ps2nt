#!/bin/sh
# build.sh [DIR]: brktest.exe, wavelen.exe, flushtest.exe for NT MIPS (default out/nttest, ignored).
set -eu
T=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$T/../.." && pwd)
OUT=${1:-$ROOT/out/nttest}
mkdir -p "$OUT"
for f in "$T"/*.c; do
	"$ROOT/tools/ntpe/ntcc" --subsystem console -o "$OUT/$(basename "$f" .c).exe" "$f"
done
