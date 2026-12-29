PS2 network adapter for Windows NT 4.0 (ps2net.sys)

Files: OEMSETUP.INF (setup script), PS2NET.SYS (NDIS 4.0 miniport driver).
The driver talks to the network adapter through the ps2arc firmware and the IOP
modules ntnet.irx, netman.irx and smap.irx. It needs ps2arc started from the
pendrive and NET=0 not set in PS2NT.CFG.

Install (first time, Windows NT networking not installed yet):
 1. Log on as Administrator. Start > Settings > Control Panel > Network.
 2. "Windows NT Networking is not installed. Do you want to install it now?": Yes.
 3. Keep "Wired to the network". Next.
 4. Network Adapters page: "Select from list...", then "Have Disk...".
    Type the path of this folder: A:\NET\PS2NET . OK.
    Select "PS2 network adapter (ps2net)". OK. Next.
 5. Network Protocols: TCP/IP Protocol only. Next. Services: keep. Next. Next.
 6. Setup asks for the Windows NT files: type the MIPS folder of the Windows NT
    CD, the first CD-ROM drive, for example E:\MIPS. Continue.
 7. TCP/IP: "DHCP server on your network?": Yes for DHCP, or No and then type
    the IP address, subnet mask and default gateway in the TCP/IP properties.
 8. Bindings: Next. Workgroup: keep. Finish. Restart the computer: Yes.
 9. After the restart: Start > Programs > Command Prompt:
       ipconfig /all
       ping <your gateway>

Add the adapter later (networking already installed): Control Panel > Network >
Adapters > Add > Have Disk > the path of step 4.

Remove: Control Panel > Network > Adapters > Remove. Restart Windows NT before
you install the adapter again.

New driver version: A:\UPDATE in a Command Prompt, then restart.

Drive letters: with the disk of the PS2NT setup (C: system partition, D: Windows
NT) the Windows NT CD is E: and this disk is A:.

The adapter reports "media connected" unless the link goes down. The driver
polls the firmware every 10 ms; it has no interrupt.
