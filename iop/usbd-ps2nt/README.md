# usbd-ps2nt: the ps2sdk usbd with hub fixes

`make` fetches the ps2sdk usbd source at b12f8af (2026-05-16, the build of the IRX files the
launcher embeds) into `build/upstream` (git, sparse), applies `usbd-ps2nt.patch` and builds
`build/usbd.irx` with the ps2dev Docker toolchain (same flags as the ps2sdk build: -Os -G0,
no gp). `make PATCHED=0` builds the plain upstream source (26,225 bytes; the SDK's binary has
26,241). `make test` runs `test/hubsim.c`: hub.c and hub_resets.c against a simulated 4-port hub.
The launcher embeds this usbd (`firmware/Makefile` `USBD=ps2nt`, default); `make -C firmware
USBD=stock` takes the SDK's usbd.irx. The TV shows `IOP module usbd (ps2nt)` or `usbd (stock)`,
and usbd prints `USB Driver (Version 1.6.0, ps2nt hub fixes 1)`.

Defects fixed (upstream hub.c, hub_resets.c, device.c, usbd_main.c):
1. `fetchPortElemByNumber` returned the device object of port N+1 for port N (loop `port > 0`,
   ports attached from 1) and NULL for the last port. A change on port N reset port N+1 and left
   port N "connected, not enabled" with the global reset lock `m_delayResets` set; a change on the
   last port made an endless GET_STATUS loop (the change was never cleared). No device behind a
   hub could be enumerated. This is the console's picture: stick on port 4 of a 4-port hub,
   `4:conn,not enabled`.
2. No first port scan: usbd acted only on change reports. After power-on it now reads every port
   once, after bPwrOn2PwrGood (m_scanMask, injected in getHubStatusChange when no port reset of
   that hub is running), so a device connected before usbd started is enumerated too.
3. Errors of the hub state machine (status change, port status, hub status, port reset request,
   port power) returned silently and the hub was never polled again; now a line `usbd: hub N:
   ... error X` and a retry after 100 ms (1 s after 10 in a row, stop after 50). A failed port
   reset request frees the reset lock and rescans the port.
4. A port reset was dropped when the hub's control request was busy (reset lock stuck): now
   retried after 10 ms.
5. The status change request read (ports + 7) / 8 bytes: port 8 of an 8-port hub was lost.
6. Devices with more than 512 bytes of descriptors were ignored silently: limit 1 KB, and a line.
7. Lines for hub and enumeration events (`usbd: root port N: device connected`, `usbd: hub N:
   4 ports ...`, `usbd: hub N port P: device connected`, `... reset`, `... reset done, full
   speed`, descriptor and SET_ADDRESS errors). They reach the log file and the wait screen
   through nttty.irx.

hubsim results: plain upstream 6 of 6 scenarios fail (device on the last port with and without
a pending change, device on port 1, two devices, a failed reset request, a device plugged in
later); patched 6 of 6 pass. Not simulated: the OHCI, real transfer errors, low-speed devices
behind the hub, hubs behind hubs, hub removal while a retry timer runs (the timer is cancelled
in hubDrvDisconnect).
