# cp0probe

A PS2 EE test program. It measures how the R5900 handles the exception, TLB, interrupt,
FPU and CACHE cases that NT needs. The same ELF runs in PCSX2 and on a real console.

## What it does

For each case: enter kernel mode, disable interrupts (IE and EIE), save the exception
vectors 0x80000000-0x8000027f, the 48 TLB entries, Wired, EntryHi, PageMask, Context,
Compare and the INTC mask. Install own stubs at 0x000, 0x080, 0x100, 0x180, 0x200. Each
stub counts its entry (`hits`) and jumps to one handler that records vector, Cause, EPC,
BadVAddr, EntryHi, Context, Status, ErrorEPC. The handler then:

- writes a prepared TLB entry with TLBWI and retries the instruction (TLB cases), or
- returns to a resume label after the test instruction (all other cases), or
- for an interrupt (ExcCode 0): clears IE and EIE and returns to EPC.

After the case, everything is restored and the program goes back to user mode.

Output:

- Each result line goes to the EE SIO (0x1000f180) at once. PCSX2 writes it to its log.
- After each case, the same lines go to printf (ps2link shows them on the host).
- On screen: "case N..." before each case and "done" after it, then the full result text
  in pages of 23 lines under a "cp0probe page N/M" header, `PAGE_SECS` (15) seconds per
  page, forever. Text keeps a margin for TV overscan (columns 5-74, rows 2-25); long lines
  wrap with a 2-space indent. Pad 1: right/cross/start/R1 = next page, left/square/select/L1
  = previous page (needs rom0 XSIO2MAN/XPADMAN or SIO2MAN/PADMAN; without a pad it just pages). If the console hangs, the last
  "case N..." on screen tells which case.

Line format: `<case><letter> <what>: <exception> ; <values>`. Exception text:
`v180 c3 bd1 epc=ok` = vector 0x180, ExcCode 3, Cause.BD 1, EPC as expected.
`no exc` = no exception was taken. `hits 180:80 200:1` is printed when the vector
stubs were entered more often than the handler counted (nested entries).

## Build

Needs Docker image `ps2dev/ps2dev:v2.0.0` (wrappers in `../../tools`) and the SDK copy
in `tools/ps2dev` (`tools/get-ps2dev.sh`).

    cd probes/cp0probe
    make                                  # cp0probe.elf, all cases
    make CASES="1 4 5"                    # only some cases
    make SKIP="4c 9a" EE_BIN=x.elf        # skip sub-cases (line says "skipped")
    make CACHE_SKIP=0x2000                # skip CACHE op 0x0d (bit n = op n)

Build for a real console that may hang (skips 12c, 14a and all CACHE ops of case 13):

    make CACHE_SKIP=0xffffffff SKIP="12c 14a" EE_BIN=cp0probe-safe.elf

Screenshots of every page: `screens/` (made with `../../tools/pcsx2/shots.py ELF OUTDIR`,
PCSX2 interpreter + software renderer; raw 640x224 field, stretch x2 vertically to view).

Variants used for the PCSX2 recompiler (it dies on 4c and on the timer cases):

    make SKIP="4c 9a 9b 9c 9d" EE_BIN=cp0probe-rec-notimer.elf

## Run in PCSX2

    ../../tools/pcsx2/mkconfigs.sh        # once: data dirs tools/pcsx2/data-<mode>
    ./run.sh interp interp-cache          # full ELF
    ELF=cp0probe-rec-notimer.elf TAG=-notimer ./run.sh rec rec-nofastmem rec-nohacks
    TAG=-full TIMEOUT=30 ./run.sh rec     # full ELF in the recompiler (stops at 4c)
    ./run.sh patched                      # patched PCSX2 build (../../tools/pcsx2/README.md), EE interpreter
    python3 compare.py logs/patched.txt logs/console/full-console.txt   # differences per sub-case

Modes: `interp` (EE interpreter), `interp-cache` (interpreter + EE cache emulation),
`rec` (EE recompiler + fastmem), `rec-nofastmem`, `rec-nohacks` (recompiler, no
IntcStat/WaitLoop speed hacks, no game fixes). Logs: `logs/<mode><TAG>.log` (full
PCSX2 log) and `logs/<mode><TAG>.txt` (probe lines only).

## Run on a real console

Copy `cp0probe.elf` to a USB stick and start it with uLaunchELF, or use ps2link:
`ps2client execee host:cp0probe.elf` (printf output comes back to the host). Read the
pages on the TV, or take photos. If it hangs, note the last "case N..." on screen,
rebuild with `SKIP` (or `CASES`) without that sub-case and run again.
Cases with most risk on hardware: 13 (all 32 CACHE op codes), 14a (writes Status bits),
12c (drops to user mode).
