#!/bin/sh
# Makes the PCSX2 data directories data-NAME (ignored by git), one per kind of run, from base.ini.
#   mkconfigs.sh [NAME...]     default: all that are not there yet; a NAME is made again
# PS2NT_BIOS   folder with the BIOS files of your own console (default tools/pcsx2/bios). It is linked,
#              never copied. BIOS files do not belong into this project.
# PINEBASE     first PINE slot (default 28100): two source trees on one machine need different ones
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
BIOS=${PS2NT_BIOS:-$HERE/bios}
PB=${PINEBASE:-28100}
[ -d "$BIOS" ] || { echo "mkconfigs: no BIOS folder $BIOS (set PS2NT_BIOS)" >&2; exit 1; }
BIOS=$(readlink -f "$BIOS")
WANT=" $* "
mk() { # name key=value...
	name=$1; shift
	d=$HERE/data-$name/PCSX2
	case $WANT in
	"  ") [ -e "$d/inis/PCSX2.ini" ] && return 0 ;;
	*" $name "*) ;;
	*) return 0 ;;
	esac
	mkdir -p "$d/inis" "$d/snaps" "$d/logs" "$d/cache" "$d/memcards"
	ln -sfn "$BIOS" "$d/bios"
	python3 -I - "$HERE/base.ini" "$d/inis/PCSX2.ini" "$@" <<'PY'
import configparser, sys
c = configparser.RawConfigParser(strict=False, delimiters=("=",), comment_prefixes=(";", "#"))
c.optionxform = str
c.read(sys.argv[1])
for kv in sys.argv[3:]:
    k, v = kv.split("=", 1)
    s, k = k.split(".", 1)
    if not c.has_section(s):
        c.add_section(s)
    c.set(s, k, v)
with open(sys.argv[2], "w") as f:
    c.write(f, space_around_delimiters=True)
PY
	echo "data-$name"
}
R=EmuCore/CPU/Recompiler
SHOT="EmuCore/GS.Renderer=13 EmuCore/GS.ScreenshotSize=2 EmuCore/GS.ScreenshotFormat=0"

# ---- probes ----
# shellcheck disable=SC2086
mk interp $R.EnableEE=false $R.EnableFastmem=false
mk interp-cache $R.EnableEE=false $R.EnableFastmem=false $R.EnableEECache=true
mk rec $R.EnableEE=true $R.EnableFastmem=true
mk rec-nofastmem $R.EnableEE=true $R.EnableFastmem=false
mk rec-nohacks $R.EnableEE=true $R.EnableFastmem=true EmuCore/Speedhacks.IntcStat=false EmuCore/Speedhacks.WaitLoop=false \
	EmuCore.EnableGameFixes=false
mk visual $R.EnableEE=false $R.EnableFastmem=false $SHOT Hotkeys.Screenshot=Keyboard/F8
# iop/nthid (hidprobe.elf, iop/nthid/tools/pcsx2test.py): port 1 = HID keyboard, port 2 = HID mouse
MOUSE="USB2.Type=hidmouse USB2.hidmouse_Pointer=Pointer-0 USB2.hidmouse_LeftButton=Pointer-0/LeftButton \
	USB2.hidmouse_RightButton=Pointer-0/RightButton USB2.hidmouse_MiddleButton=Pointer-0/MiddleButton"
mk hid $R.EnableEE=true $R.EnableFastmem=true $SHOT USB1.Type=hidkbd $MOUSE Pad1.Type=None Hotkeys.Screenshot=Keyboard/Pause

# ---- patched build (build-patched.sh): EE interpreter only, no EE cache, no fastmem ----
P="$R.EnableEE=false $R.EnableFastmem=false $R.EnableEECache=false"
mk patched $P
# PCSX2 trace logs work only in a Devel build (--bin patched-devel); it loads the ELF over host:
mk patched-trace $P EmuCore.HostFs=true EmuCore/TraceLog.Enabled=true EmuCore/TraceLog.EE.cop0=true \
	EmuCore/TraceLog.EE.bios=true
mk patched-sif $P EmuCore.HostFs=true EmuCore/TraceLog.Enabled=true EmuCore/TraceLog.MISC.sif=true
mk patched-hostfs $P EmuCore.HostFs=true

# ---- Windows NT (iop/tools/nt.sh): HostFs, software renderer, PINE (live.py reads the frame buffer), no pad,
# screenshot = Pause ----
N="$P EmuCore.HostFs=true $SHOT Hotkeys.Screenshot=Keyboard/Pause EmuCore.EnablePINE=true"
SND="SPU2/Debug.Global_Enable=true SPU2/Debug.Log_WAVE_Output=true"
# host: files; port 1 = HID keyboard, port 2 = HID mouse (relative pointer of the host window). patched-gui2:
# for a second run at the same time. -snd: WAV files of the SPU2 in PCSX2/logs (Devel build only)
mk patched-gui $N EmuCore.PINESlot=$((PB + 1)) USB1.Type=hidkbd $MOUSE Pad1.Type=None
mk patched-gui2 $N EmuCore.PINESlot=$((PB + 2)) USB1.Type=hidkbd $MOUSE Pad1.Type=None
mk patched-gui-snd $N EmuCore.PINESlot=$((PB + 3)) USB1.Type=hidkbd $MOUSE Pad1.Type=None $SND
# gamepad as the mouse: no USB devices, DualShock 2 on the keys of base.ini
mk patched-pad $N EmuCore.PINESlot=$((PB + 4)) USB1.Type=None USB2.Type=None Hotkeys.Screenshot=
# pendrive: port 1 = mass storage (nt.sh writes the image path), port 2 = HID keyboard or HID mouse
mk patched-mass $N EmuCore.PINESlot=$((PB + 5)) USB1.Type=Msd USB2.Type=hidkbd Pad1.Type=None
mk patched-mass-mouse $N EmuCore.PINESlot=$((PB + 6)) USB1.Type=Msd $MOUSE Pad1.Type=None
# pendrive + network adapter (DEV9 Ethernet, "Sockets" backend: no privileges; PCSX2's DHCP server gives
# 192.0.2.100, gateway and DNS 192.0.2.1; TCP/UDP through host sockets, no inbound connections; ICMP needs
# net.ipv4.ping_group_range on the host). patched-net2: for a second run at the same time (MODE=patched-net2 NETPORT=18179)
NET="DEV9/Eth.EthEnable=true DEV9/Eth.EthApi=Sockets DEV9/Eth.EthDevice=Auto DEV9/Eth.EthLogDHCP=true \
	DEV9/Eth.EthLogDNS=true DEV9/Eth.ModeDNS1=Internal"
mk patched-net $N EmuCore.PINESlot=$((PB + 7)) USB1.Type=Msd USB2.Type=hidkbd Pad1.Type=None $NET
mk patched-net2 $N EmuCore.PINESlot=$((PB + 9)) USB1.Type=Msd USB2.Type=hidkbd Pad1.Type=None $NET
mk patched-net-mouse $N EmuCore.PINESlot=$((PB + 8)) USB1.Type=Msd $MOUSE Pad1.Type=None $NET
