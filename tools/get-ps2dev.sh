#!/bin/sh
# Copies the PS2 toolchain and SDK (/usr/local/ps2dev, about 700 MB) out of the Docker image into tools/ps2dev
# (ignored by git). The compilers run in the container (tools/ps2dev-docker); the copy gives the headers,
# libraries and IOP modules (*.irx).
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=$HERE/ps2dev
[ -e "$OUT" ] && { echo "$OUT is there"; exit 0; }
IMAGE=${PS2DEV_IMAGE:-ps2dev/ps2dev:v2.0.0}
docker pull "$IMAGE"
id=$(docker create "$IMAGE" sh)
trap 'docker rm "$id" > /dev/null' EXIT
docker cp "$id:/usr/local/ps2dev" "$OUT.tmp"
mv "$OUT.tmp" "$OUT"
echo "$OUT: ready"
