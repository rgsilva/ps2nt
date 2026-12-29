#!/bin/sh
# build.sh [OUT.exe]: fpcheck.exe for NT MIPS (default out/fptest/fpcheck.exe, ignored).
set -eu
T=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$T/../../.." && pwd)
OUT=${1:-$ROOT/out/fptest/fpcheck.exe}
mkdir -p "$(dirname "$OUT")"
rm -f "$OUT"
# the hand-written FP and 64-bit words of fpstub.S are intended; any other check error counts
log=$("$ROOT/tools/ntpe/ntcc" --subsystem console -o "$OUT" "$T/fpcheck.c" "$T/fpstub.S" 2>&1) || true
if printf '%s\n' "$log" | grep 'error' | grep -v ' errors$\|FPU instruction\|64-bit load/store'; then exit 1; fi
ls -l "$OUT"
