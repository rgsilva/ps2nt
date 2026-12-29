# ntnet.irx: raw Ethernet frames for ps2nt

IOP module between the network adapter and the bridge. It registers as the netman network stack
(ps2sdk `netman.irx`, the frame multiplexer; `smap.irx` is the adapter driver). It does no IP:
every frame goes to NT (through ntbridge and the firmware) and NT's own TCP/IP stack does the rest.

    make        build/ntnet.irx (ps2dev Docker image, as ../ntbridge)

Module set in Mode B (pendrive), loaded by the launcher after ntbridge (firmware/launcher/main.c
`net_load`): `ps2dev9.irx` (DEV9 power and SPEED chip), `netman.irx`, `ntnet.irx`, `smap.irx`
(all from the ps2sdk the launcher embeds, commit b12f8af of 2026-05-16, except ntnet).
Not loaded in Mode A (started over ps2link: ps2link owns the adapter) or with `NET=0` in
PS2NT.CFG. The log shows one line for each case.

## Design

- Receive ring 64 KB, transmit ring 32 KB, one contiguous byte area each, records of
  `ntnet.h` (u16 length, u16 flags/state, data padded to 4 bytes). A record never crosses the
  end of a ring (a WRAP record fills the rest). smap's thread fills the receive ring
  (`AllocRxPacket` takes room for the rounded length, `EnQRxPacket` marks the record ready);
  the RPC thread of ntbridge empties it (`ntnet_xfer`). The transmit ring is the other way:
  `ntnet_xfer` copies records in and calls `NetManNetIFXmit`; smap takes them with
  `NextTxPacket` / `DeQTxPacket`.
- smap gives the stack only the length rounded up to 4 (`SMapStackEnQRxPacket` drops the true
  length in the netman build): a received frame can have up to 3 extra bytes at the end
  (`NTNET_RF_ROUNDED`). IP and ARP do not care (their headers carry the length).
- Receive filter in software (directed to our MAC, broadcast, multicast list, all multicast,
  promiscuous: the NDIS filter bits). No filter set (NT has not opened the adapter) = every
  frame is refused at allocation and counted as `rx_closed` (smap counts it as RxAllocFail);
  `ntnet: receive filter xx (N frames came while closed)` when NT sets the filter. Promiscuous and multicast also set EMAC3 RxMODE bits (PROMISC, PROMISC_MCAST);
  smap's own mode (own address, broadcast) stays.
- L2 demux hook: `for_nt()` decides per frame; today every frame goes to NT. A later disk
  protocol on the IOP would take its frames there.
- Link: `NTNET_LINK_UNKNOWN` until netman reports a link change. In PCSX2 smap reports "link up"
  after its auto-negotiation wait (about 17 s, then 10BaseT half duplex). Frames are sent and
  received in every state: nothing waits for the link bit.
- Statistics: frames and bytes per direction, drops (ring full, filter, allocation = frame over
  2048 bytes), frames while closed, smap's own counters (`NETMAN_NETIF_IOCTL_ETH_GET_STATUS`:
  dropped = bad frames and overruns, nobuf = RxAllocFail), IOP free memory. `NTNET_VERSION` 2:
  `rx_closed` and `smap_rx_nobuf` appended to `struct ntnet_stats`.

Library `ntnet` 1.1 (`ntnet.h` `NTNET_X_*`): `ntnet_info`, `ntnet_xfer`, `ntnet_filter`,
`ntnet_reset`, `ntnet_set_log_hook`. ntbridge finds it at run time (`../ntbridge/net.c`) and
serves the bridge ops `NTB_NETINFO` 14, `NTB_NETIO` 15, `NTB_NETCTL` 16 (`../ntbridge/ntbridge.h`).
Without ntnet the ops answer `NTB_EOPEN`.

Imports: intrman, loadcore, netman (RegisterNetworkStack, NetIFXmit, Ioctl), stdio, sysclib,
sysmem (free memory). No thread of its own.

## Results (PCSX2, DEV9 "Sockets" backend)

ps2arc-diag.elf from the pendrive image (../README.md "Network for NT"): MAC read through netman, DHCP discover answered after 20 ms (offer 192.0.2.100, router and DNS
192.0.2.1), ARP request for 192.0.2.1 answered after 10 ms, no drops. IOP free memory after all
modules (iomanX, usbd, bdm, bdmfs_fatfs, usbmass_bd, nthid, sio2man, padman, ntbridge, ps2dev9,
netman, ntnet, smap): 915 KB, largest block 855 KB.
With the patched usbd, nttty and the 64 KB log ring: 881 KB after
smap, largest block 814 KB (normal build); 817 / 748 KB with the debug IRX files of ps2arc-diag.elf.
