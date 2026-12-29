#!/bin/sh
# One ps2arc / Windows NT run in the patched PCSX2 with the files of the release (tools/release):
#   nt.sh NAME STEPS       run folder iop/build/NAME; STEPS: live.py steps file (iop/tools/steps/) or -
# Which disk:
#   NEW=1          new installation from the user's CD image (NTCD=, tools/ntpatch/kcatalog.py iso);
#                  AUTO=0: driver pages by hand; DISKMB=N: size of the disk image (default 512)
#   (default)      a copy of DISK (default iop/build/base/disk0.img, made by make check-install) with NVRAM
#                  (default nvram.txt next to DISK)
#   KEEP=1         the files of the last run of NAME again
# How:
#   (default)      host: files, USB keyboard and mouse
#   MASS=1         the same files on a pendrive image, USB keyboard (MOUSE=1: mouse instead)
#   NET=1          as MASS=1 with the network adapter; tools/nethost.py runs on this machine
#   ELF=diag       ps2arc-diag.elf, or ELF=PATH
#   CFG=, NV=      lines for PS2NT.CFG, nvram.txt ("\n" between them)
#   PUT="FILE..."  files copied to D:\TEST (PUTDIR=NAME: to D:\NAME); TREE="DIR..." folders copied to D:\; CD2=ISO: second CD-ROM (F:)
#   GET="FILE..."  files of D:\ copied to the folder get/ after the run
#   UNTIL=TEXT     the run ends at this log line; TMO, STEPTMO: seconds for the run, for one step
#   EVERY=S        a picture every S seconds; BIN, MODE: PCSX2 binary and data directory
#   OEM=IMG        setup disk (default out/ps2nt-oem.img, made new when a driver changed)
#   RMDISK=1       delete the disk images after the run
# Steps files can have @CDKEY@ (test key: nt/cdkey-wks.txt, ignored by git) and @HOSTIP@.
# Result: live.out, live/live.log (all), log.txt (without firmware call trace), live/*.png.
# Interactive: append steps to iop/build/NAME/ctl.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
NAME=$1
STEPS=$2
RUN=$ROOT/iop/build/$NAME
export MTOOLS_SKIP_CHECK=1
CD=$(python3 "$ROOT/tools/ntpatch/kcatalog.py" iso)
mkdir -p "$RUN"
rm -rf "$RUN/live" "$RUN/get" "$RUN/log.txt"
: > "$RUN/ctl"

if [ "${KEEP:-0}" != 1 ]; then
	rm -f "$RUN"/*.img "$RUN/ps2nt-log.txt" "$RUN/ps2nt-log.old"
	if [ "${NEW:-0}" = 1 ]; then
		"$ROOT/tools/mkdisk/mkdisk.sh" -o "$RUN" -s "${DISKMB:-512}" -f $([ "${AUTO:-1}" = 1 ] || echo -m) > /dev/null
		echo 'PS2OCR=1' >> "$RUN/nvram.txt" # SCR| lines to the end, for the steps
	else
		DISK=${DISK:-$ROOT/iop/build/base/disk0.img}
		[ -f "$DISK" ] || { echo "nt.sh: no installed disk $DISK: make check-install, or DISK=" >&2; exit 1; }
		"$ROOT/tools/mkdisk/mkdisk.sh" -n -o "$RUN" > /dev/null
		cp --sparse=always "$DISK" "$RUN/disk0.img"
		grep -v '^PS2' "${NVRAM:-$(dirname "$DISK")/nvram.txt}" | tr -d '\r' > "$RUN/nvram.txt"
	fi
	echo 'PS2MOUSELOG=1' >> "$RUN/nvram.txt" # MOU| lines: live.py moves the pointer by them
	[ -z "${NV:-}" ] || printf '%b\n' "$NV" >> "$RUN/nvram.txt"
	printf 'PS2STATS=30\n%b\n' "${CFG:-}" >> "$RUN/PS2NT.CFG"
	if [ -n "${CD2:-}" ]; then
		ln -sfn "$(readlink -f "$CD2")" "$RUN/cd2.iso"
		echo 'CDROM2=cd2.iso' >> "$RUN/PS2NT.CFG"
	fi
	if [ -z "${OEM:-}" ]; then
		OEM=$ROOT/out/ps2nt-oem.img
		"$ROOT/tools/mkoem/mkoem.sh" -o "$OEM" > /dev/null
	fi
	cp "$OEM" "$RUN/ps2nt-oem.img"
	if [ -n "${PUT:-}${TREE:-}" ]; then
		I=$RUN/disk0.img@@$(python3 -I "$ROOT/tools/mkdisk/ntpart.py" "$RUN/disk0.img")
		mmd -i "$I" "::/${PUTDIR:=TEST}" 2> /dev/null || true
		for f in ${PUT:-}; do mcopy -o -i "$I" "$f" "::/$PUTDIR/"; done
		for f in ${TREE:-}; do mcopy -s -o -i "$I" "$f" ::/; done
	fi
fi
ln -sfn "$(readlink -f "$CD")" "$RUN/NTWKS40A.ISO"
case ${ELF:=$ROOT/firmware/ps2arc.elf} in
diag) ELF=$ROOT/firmware/ps2arc-diag.elf; SYM=$ROOT/firmware/build-diag/ps2arc-fw.elf ;;
*) SYM=${SYM:-$(dirname "$ELF")/build/ps2arc-fw.elf} ;;
esac
cp "$ELF" "$RUN/ps2arc.elf"
cp "$SYM" "$RUN/ps2arc-fw.elf"

if [ "$STEPS" = - ]; then
	: > "$RUN/steps"
else
	[ -f "$STEPS" ] || STEPS=$HERE/steps/$STEPS
	# "@include FILE": steps of iop/tools/steps
	awk -v d="$HERE/steps/" '
		function put(f, l) { while ((getline l < f) > 0) if (l ~ /^@include /) put(d substr(l, 10)); else print l; close(f) }
		/^@include / { put(d substr($0, 10)); next } { print }' "$STEPS" > "$RUN/steps"
fi
if grep -q '@CDKEY@' "$RUN/steps"; then
	K=$ROOT/nt/cdkey-wks.txt
	[ -s "$K" ] || { echo "nt.sh: no $K: write the CD key of your Windows NT Workstation into it" \
		"(one line, the three fields of the setup page: 11111-OEM-1111111-11111)" >&2; exit 1; }
	sed -i "s/@CDKEY@/$(tr -d '\r\n ' < "$K" | sed 's/-OEM-/\\\\t/; s/-/\\\\t/')/" "$RUN/steps"
fi
sed -i "s/@HOSTIP@/$(hostname -I | cut -d' ' -f1)/; s/@HOSTPORT@/$((${NETPORT:-18079} + 2))/" "$RUN/steps"

ARGS=
[ "${NET:-0}" = 1 ] && MASS=1
if [ "${MASS:-0}" = 1 ]; then
	MODE=${MODE:-patched-$([ "${NET:-0}" = 1 ] && echo net || echo mass)$([ "${MOUSE:-0}" = 1 ] && echo -mouse || true)}
	ARGS="bootdir=mass:/PS2NT/${GAMEARGS:+ $GAMEARGS}"
	IMG=$RUN/ps2nt-usb.img
	# shellcheck disable=SC2086
	[ "${KEEP:-0}" = 1 ] || "$ROOT/tools/mkusb/mkusb.sh" -q -d "$RUN" -o "$IMG" ${MKUSB:-}
	rm -f "$RUN/disk0.img"
else
	MODE=${MODE:-patched-gui}
fi
"$ROOT/tools/pcsx2/mkconfigs.sh" > /dev/null
if [ -n "$ARGS" ]; then
	INI=$ROOT/tools/pcsx2/data-$MODE/PCSX2/inis/PCSX2.ini
	sed -i '/^Msd_ImagePathMsd/d' "$INI"
	sed -i "s#^\[USB1\]#[USB1]\nMsd_ImagePathMsd = $IMG#" "$INI"
fi
H=
if [ "${NET:-0}" = 1 ]; then
	python3 "$HERE/nethost.py" --dir "$RUN" --port "${NETPORT:-18079}" > "$RUN/nethost.out" 2>&1 &
	H=$!
	trap 'kill $H 2> /dev/null || true' EXIT
fi
SUM0=$(sha256sum < "$CD")
t0=$(date +%s)
rc=0
python3 -u "${LIVE:-$HERE/live.py}" "$RUN/ps2arc.elf" --mode "$MODE" --bin "${BIN:-patched}" --steps "$RUN/steps" --out "$RUN/live" \
	--every "${EVERY:-60}" --step-timeout "${STEPTMO:-1800}" --timeout "${TMO:-7200}" ${UNTIL:+--until "$UNTIL"} \
	${ARGS:+--gameargs "$ARGS"} --control "$RUN/ctl" --drop "${DROP:-COP0_TLBWR}" > "$RUN/live.out" 2>&1 || rc=$?
echo "$NAME: $(($(date +%s) - t0)) s: $(tail -n 1 "$RUN/live.out")"
LOG=$RUN/live/live.log
sed -e 's/^\[ *[0-9.]*\] //' "$LOG" | sed -n '/^ps2arc launcher/,$p' |
	grep -a -v '^ARC> \|^COP0_TLB\|^$\|^HALCALLS: \(begin (clock)\|end\|Hal\)\|^HALSTATS\|^Mode \|^Set GS CRTC\|^ARC: fb: [0-9]' > "$RUN/log.txt" || true
D=$RUN/disk0.img
if [ -n "$ARGS" ]; then
	"$ROOT/tools/mkusb/usbcheck.sh" "$IMG" > "$RUN/usb.txt" 2>&1 || { echo "$NAME: pendrive image: see usb.txt"; rc=1; }
	SUM2=$(mcopy -i "$IMG@@1M" ::/PS2NT/NTWKS40A.ISO - 2> /dev/null | sha256sum)
	[ -n "${MKUSB:-}" ] || [ "$SUM0" = "$SUM2" ] || { echo "$NAME: THE CD IMAGE ON THE PENDRIVE CHANGED"; rc=1; }
fi
if [ -n "${GET:-}" ]; then
	mkdir -p "$RUN/get"
	[ -z "$ARGS" ] || mcopy -n -i "$IMG@@1M" ::/PS2NT/disk0.img "$D"
	I=$D@@$(python3 -I "$ROOT/tools/mkdisk/ntpart.py" "$D")
	for f in $GET; do mcopy -s -n -o -i "$I" "::/$f" "$RUN/get/" || rc=1; done
fi
[ "$SUM0" = "$(sha256sum < "$CD")" ] || { echo "$NAME: THE CD IMAGE CHANGED"; rc=1; }
if grep -a -m1 'CON| \*\*\* STOP' "$LOG" | sed "s/^/$NAME: bug check: /" | grep .; then [ "${STOPOK:-0}" = 1 ] || rc=1; fi
[ "${RMDISK:-0}" != 1 ] || rm -f "$D" "$RUN/ps2nt-usb.img"
exit $rc
