#!/bin/sh
# Builds PCSX2 v2.9.12 with the ps2nt EE interpreter patches (patches/pcsx2/*.patch).
#   tools/pcsx2/build-patched.sh            clone (if needed), patch, build deps (if needed), build
#   APT=1 tools/pcsx2/build-patched.sh      also install the apt build dependencies (sudo)
#   BUILD_TYPE=Devel tools/pcsx2/build-patched.sh   Devel build in build-devel/ (trace logs, interpreter breakpoints)
# Paths (defaults):
#   PCSX2_SRC  = tools/pcsx2-src            source tree (git clone of tag v2.9.12)
#   PCSX2_WORK = tools/pcsx2-work           dependency bundle (deps/) and its build files
# Result: $PCSX2_SRC/build/bin/pcsx2-qt (Devel: $PCSX2_SRC/build-devel/bin/pcsx2-qt)
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
TAG=v2.9.12
SRC=${PCSX2_SRC:-$ROOT/tools/pcsx2-src}
WORK=${PCSX2_WORK:-$ROOT/tools/pcsx2-work}
PATCHES=$ROOT/patches/pcsx2
JOBS=${JOBS:-$(nproc)}
BUILD_TYPE=${BUILD_TYPE:-Release}
case $BUILD_TYPE in Release) BUILD=$SRC/build ;; *) BUILD=$SRC/build-$(echo "$BUILD_TYPE" | tr A-Z a-z) ;; esac

if [ "${APT:-0}" = 1 ]; then
	sudo -n apt-get install -y \
		build-essential clang lld llvm cmake ninja-build curl git nasm patchelf pkg-config extra-cmake-modules \
		libasound2-dev libaio-dev libcurl4-openssl-dev libdbus-1-dev libdecor-0-dev libegl-dev libevdev-dev \
		libfontconfig-dev libfreetype-dev libgtk-3-dev libgudev-1.0-dev libharfbuzz-dev libinput-dev \
		libopengl-dev libopus-dev libpcap-dev libpipewire-0.3-dev libpulse-dev libssl-dev libudev-dev \
		libva-dev libvpl2 libvpl-dev libwayland-dev libx11-dev libx11-xcb-dev libx264-dev libxcb1-dev \
		libxcb-composite0-dev libxcb-cursor-dev libxcb-damage0-dev libxcb-glx0-dev libxcb-icccm4-dev \
		libxcb-image0-dev libxcb-keysyms1-dev libxcb-present-dev libxcb-randr0-dev libxcb-render0-dev \
		libxcb-render-util0-dev libxcb-shape0-dev libxcb-shm0-dev libxcb-sync-dev libxcb-util-dev \
		libxcb-xfixes0-dev libxcb-xinput-dev libxcb-xkb-dev libxext-dev libxkbcommon-x11-dev libxrandr-dev \
		zlib1g-dev
fi

# 1. source at the tag
if [ ! -d "$SRC/.git" ]; then
	git clone --branch "$TAG" --depth 1 https://github.com/PCSX2/pcsx2.git "$SRC"
fi
want=$(git -C "$SRC" rev-parse "$TAG^{commit}")
have=$(git -C "$SRC" rev-parse HEAD)
[ "$want" = "$have" ] || { echo "$SRC: HEAD is $have, not $TAG ($want)" >&2; exit 1; }

# 2. patches: apply on a clean tree; a tree that already has exactly these patches is kept
if git -C "$SRC" diff --quiet; then
	for p in "$PATCHES"/*.patch; do
		echo "apply $(basename "$p")"
		git -C "$SRC" apply "$p"
	done
else
	mkdir -p "$WORK"
	idx=$(mktemp "$WORK/index.XXXXXX")
	GIT_INDEX_FILE=$idx git -C "$SRC" read-tree HEAD
	for p in "$PATCHES"/*.patch; do GIT_INDEX_FILE=$idx git -C "$SRC" apply --cached "$p"; done
	tree=$(GIT_INDEX_FILE=$idx git -C "$SRC" write-tree)
	rm -f "$idx"
	if git -C "$SRC" diff --quiet "$tree"; then
		echo "$SRC: patches already applied"
	else
		echo "$SRC: tree has other changes; clean it (git -C $SRC checkout -- .) and run again" >&2
		exit 1
	fi
fi

# 3. dependency bundle (Qt, SDL, ffmpeg, ... as in the PCSX2 CI), built once
mkdir -p "$WORK"
if [ ! -f "$WORK/deps/lib/cmake/Qt6/Qt6Config.cmake" ]; then
	(cd "$WORK" && BUILD_FFMPEG=1 "$SRC/.github/workflows/scripts/linux/build-dependencies-qt.sh" "$WORK/deps")
fi

# 4. PCSX2 (Qt frontend)
cmake -S "$SRC" -B "$BUILD" -G Ninja \
	-DCMAKE_BUILD_TYPE="$BUILD_TYPE" \
	-DCMAKE_PREFIX_PATH="$WORK/deps" \
	-DCMAKE_C_COMPILER=clang \
	-DCMAKE_CXX_COMPILER=clang++ \
	-DCMAKE_EXE_LINKER_FLAGS_INIT="-fuse-ld=lld" \
	-DCMAKE_MODULE_LINKER_FLAGS_INIT="-fuse-ld=lld" \
	-DENABLE_SETCAP=OFF \
	-DDISABLE_ADVANCE_SIMD=TRUE \
	-DUSE_LINKED_FFMPEG=ON \
	-DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON
ninja -C "$BUILD" -j "$JOBS" pcsx2-qt
echo "built $BUILD/bin/pcsx2-qt"
