# nttty.irx

Loaded first after the IOP reset (Mode B). Replaces export 4 (`printf`) in the stdio export table,
so every module loaded later (iomanX, usbd, bdm, bdmfs_fatfs, usbmass_bd, nthid, ntbridge) prints
through it: the text goes to the old `printf` (IOP tty) and into an 8 KB ring. ntbridge reads the
ring (`nttty_read`, export 4) every 200 ms and on `NTB_DIAG`: `IOP| ...` lines in the log file and
the `usbmass_bd`/`BDM`/`USB`/`hub` lines for the launcher's wait screen. ntbridge prints its own
text with `nttty_rawputs` (export 6, tty only). Modules loaded before nttty keep the old `printf`
(loadcore links an import to the export table entry at load time).

    make            build/nttty.irx (ps2dev Docker image)
