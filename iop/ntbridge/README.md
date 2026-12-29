# ntbridge.irx

IOP side of the ps2nt bridge: one SIF RPC server (id 0x4e544252) with file slots (ROM ioman for
`host:`, iomanX for `mass:` and other iomanX devices; images on a BDM device as raw sectors of
their fragments), the USB keyboard and mouse of `../nthid` (found at run time; keyboard bytes in
every reply, mouse through a second RPC server with the ps2mouse.irx id 0x500C001), the gamepad
through padman (found at run time) and the log file (16 KB ring, writer thread). Protocol:
`ntbridge.h`. Design, wire format and results: `../README.md`.

    make            build/ntbridge.irx (ps2dev Docker image, mipsel-none-elf-gcc, iopfixup)
    make B=build-debug DEBUG=1   plus a thread that prints the IOP sifcmd buffer (0x19600) and the
                    DMA 10 (SIF1) and DMA 9 (SIF0) registers on each change (first 400, printf
                    only, not in the log file); used by ps2arc-diag.elf and probes/sifprobe

Imports: ioman (open, close, read, write, lseek, remove), sifcmd (RPC server), stdio, sysclib,
thbase, thsemap, intrman, loadcore (QueryLibraryEntryTable for iomanx, bdm, nthid, padman).
Loaded by the launcher (`../../firmware/launcher/irx.S`) after nthid.irx (and after iomanX, bdm,
bdmfs_fatfs, usbmass_bd in Mode B). Buffer: 64 KB + 64 bytes. Threads: RPC server (priority 0x28,
8 KB stack), EE watch (0x50), log writer (0x60). Text formatting is its own (`fmt`): the IOP
sysclib `vsprintf` import gave garbage.

`../README.md` "Pendrive wait": `NTB_DIAG` (USB devices through usbd exports 6, 9, 11, 13,
hub ports by GET_STATUS, root ports from the OHCI registers, bdm block devices, `mass0:`..`mass3:`
volumes, sector 0 of each device when nothing is mounted, the new lines of usbd/bdm/usbmass_bd
from `../nttty`); lines of the other IOP modules go to the log file as `IOP| ...`; long calls are
reported (`op N slot S busy for N s`, `took M ms`). Module argument (test): `slowopen=MS` (every
`NTB_O_SCRATCH` open waits MS first; launcher argument `ntbargs=slowopen=MS`).

Protocol version 3 (2026-12-26): request flag `NTB_RQ_MOUSE` in `ntb_req.pad[3]`. With it,
a reply of `NTB_KBD`, `NTB_LOG` or `NTB_PAD` carries `struct ntb_mouse` as its reply data (the
nthid mouse state: motion and wheel since the last read, buttons), read as the ps2mouse server
reads it. So one bridge call serves keyboard and mouse. Version rules (`ntbridge.h`): the EE side
uses a feature only when `NTB_PING` reports a version that has it; the IOP ignores unknown request
bits. Old firmware + this IRX: the flag is never set, replies are as before, the ps2mouse server
stays. New firmware + an older IRX (version 2): the firmware uses the separate mouse reads.
`ntb_stats.mouse_polls` (was `pad`) counts the polls with the flag.

Protocol version 4 (network, stage 8, `net.c`): the ops `NTB_NETINFO` 14, `NTB_NETIO` 15,
`NTB_NETCTL` 16 on `../ntnet/ntnet.irx`, found at run time (library "ntnet" 1.1); its log lines go
to the log file. Without ntnet (Mode A, NET=0) the ops answer `NTB_EOPEN`. The firmware calls them
only when `NTB_PING` reports 4 or more; with an older IRX it says "no network for NT". See
`../ntnet/README.md`.

Protocol version 5 (2026-12-26): `NTB_RQ_MOUSE` is also valid on `NTB_NETIO`. The
`struct ntb_mouse` then follows the receive area: reply data + `off_lo` (the firmware asks
`off_lo` + 32 bytes; `off_lo` a multiple of 16). So one receive call is also an input poll. The
firmware uses it only when the ping reports 5 or more.
