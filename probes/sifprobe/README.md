# sifprobe

Tests the firmware's own SIF layer (`../../firmware/fw/sif.c`, compiled in unchanged) on a
console while the Sony EE kernel is still installed, so the results come back over ps2link.
Reason: on the console the firmware's SIF fails after the takeover (TV of ps2arc-diag run 2:
`2 packets sent, 0 received`, no bind); in PCSX2 the same code binds on try 1.

## What it does

1. Loads its own `ntbridge.irx` (built with `DEBUG=1`: the IOP prints the IOP sifcmd buffer
   0x19600 and the DMA 10 / DMA 9 registers on each change, first 400 changes) and binds it
   with ps2sdk (`SifBindRpc`, PING): this is the reference that SIF works under Sony.
2. Prints the register state under Sony (`S SIF ...` lines).
3. For each variant: kernel mode, interrupts off (IE, EIE), then with `sif.c`:
   `sif_init` (CHANGE_SADDR to its own buffer), `sif_bind` (1.5 s), a raw PING call;
   register dumps before, after CHANGE_SADDR, after the bind. Then restore: CHANGE_SADDR back
   to the ps2sdk buffer (`_sif_cmd_data.pktbuf`), D6 MADR/TADR as found (the Sony kernel's
   SifSetDma continues its chain from there), D5 re-armed if stopped, masks as found,
   interrupts on. Then a ps2sdk PING with a 2 s timeout proves the restore.
4. Result lines go to the screen first (scr_printf), then to printf. If the restore fails,
   `RESTORE FAILED` is shown on the screen only and the probe stops.

Variants (`SIF_OPT_*` in `fw/sif.h`; 0 = the firmware default). Each variant binds, PINGs and
makes an RPC call with 448 bytes of data (NTB_LOG: more than 7 qwords, so the second REF of the
Sony form is used; the IOP prints `SIFPROBE V<n> raw LOG call ...`).

| V | variant |
|---|---|
| 0 | default: Sony form (IOP tag + up to 7 data qwords copied, one REF; the rest in place) |
| 1 | INTC and D_STAT masks cleared as takeover.S does |
| 2 | D6 CHCR with DIR = 1 (0x185) |
| 3 | D5 stopped and re-armed at init (CHCR 0, QWC 0, MADR 0, then 0x184) |
| 4 | D6 normal mode, IOP tag + data in one buffer, one DMA each, CHCR 0x181 (as Linux) |
| (5) | old split form, IOP tag by a REF of its own: only with `make EXTRA=-DPROBE_SPLIT` |

Safety: no flash, memory card or file writes; every wait is bounded (D6 1 s, bind 1.5 s,
call 1 s, restore check 2 s). No exception vectors are replaced: the raw part only touches DMA
registers and its own buffers (no TLB, no CP0 other than Status). An unexpected exception
would end in the Sony kernel's handler; the screen then shows the last `V<n> ... running`.

## Output

    SIFPROBE sifprobe <date>
    SIFPROBE ps2sdk bind ok, ping 0; IOP buffer 00019600, ps2sdk receive buffer 2013xxxx
    S SIF D5 CHCR ...               registers under Sony
    V<n> SIF ...                    dumps inside variant n (before, after CHANGE_SADDR, after bind)
    V<n> sio: ARC: sif: ...         lines of sif.c itself (timeouts, ignored packets, bind)
    V<n> WORKS: init 0 bind 0 ping 1 log 0 (1 tries, 47 us) <name>
    V<n> entry ...; V<n> restore: saddr 0, D5 ...
    SIFPROBE working variants: V0 V1 ...
    SIFPROBE END
    ntbridge: cmdbuf ... / ntbridge: d10 ... d9 ...    IOP side (packets seen at 0x19600)

`ping 1` = protocol version from ntbridge, `log 0` = NTB_OK. `bind -1` = no reply in 1.5 s.
The restore drains late replies (0.1 s, 1 s if a call is still open) and sends CHANGE_SADDR in
the default form.

## Build and run

    make                 # sifprobe.elf (also builds iop/ntbridge/build-debug/ntbridge.irx)
    ./run.sh             # PCSX2: patched, interp (stock), interp-cache (stock + EE cache)

Console (ps2link): from this folder,
`docker run --rm --network host -v $PWD:$PWD -w $PWD ps2dev/ps2dev:v2.0.0 ps2client -h CONSOLE_IP -t 0 execee host:sifprobe.elf`.
Start it on a freshly started ps2link (power cycle after a ps2arc run: the takeover
leaves no ps2link). It needs no other file. Keep the whole host log; photo the TV if it stops.

## Results in PCSX2 (2026-12-25)

patched, interp and interp-cache (EE cache emulation on): all 7 variants WORK, bind 45-56 us,
restore works (`logs/<mode>.txt`). The first version without the D6 MADR/TADR restore hung
at the first printf after V0 (the Sony kernel restarted its chain at our TADR).

## Console run 1 (2026-12-25, first version; log `logs/console/run1.txt` + TV photo)

- ps2sdk bind under Sony: ok.
- V0 (split form, then the default), V1, V2: `bind -1` (no reply). The IOP watch shows our
  packets arriving garbled: at 0x19600 every qword holds the packet's second qword
  (`00132600 0 0 0` x3 for CHANGE_SADDR, `0 00132540 1 50320001` x3 for the bind) and DMA 10
  MADR reads 0x40 after it (the IOP wrote to IOP address 0-0x3f). On the console D6 CHCR reads
  0x85 under Sony (DIR bit set by the hardware).
- V3 (Sony copy form): bound on try 1 in 80 us.
- Then the probe hung after V3's restore: the restore CHANGE_SADDR was sent in the split form,
  which the IOP did not accept, so the IOP kept sending to the probe's buffer and the next
  ps2sdk printf waited for ever. In V0-V2 the same restore did not matter because the IOP
  never took the probe's address.
Consequence: the Sony form is now the default of `fw/sif.c` (firmware and probe), the split
form is only an option, and the restore uses the default.

PCSX2 after the change (patched, interp, interp-cache): V0-V4 WORK, including the 448-byte call.
