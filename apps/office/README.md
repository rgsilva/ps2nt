# Office: Word 6.0 and Excel 5.0 for Windows NT (MIPS)

Microsoft's own MIPS builds of Excel 5.0 and Word 6.0a install and run on ps2nt (PCSX2, 2026-12-27; the CD
images: `WWNT600US01` 90 MB, `NTEXCEL50` 97 MB). Nothing from these CDs is in this project: use your own.
Put a CD image as `CDROM2=` into PS2NT.CFG (drive F:) and start its `SETUP.EXE`; folder on D: (C: is small).

## The CDs

| | Word 6.0 (`WWNT600US01`) | Excel 5.0 (`NTEXCEL50`) |
|---|---|---|
| Folders | `ALPHA`, `I386`, `MIPS`, `PPC` + root `SETUP.EXE/INI/LST` | the same |
| MIPS folder | 31 MB | 24 MB |
| Main program | `MIPS\WINWORD.EXE` 6,356,480 B, PE 0x166 (R4000), version 6.0.0.3405 | `MIPS\EXCEL.EXE` 7,342,080 B, PE 0x166, version 5.0.0.3319 |
| PE files in MIPS | 51 R4000 PE (4 EXE, 47 DLL/CNV/FLT), 8 Win16 NE (MS Graph 5 `GRAPH5.EXE`, `MACRODE.EXE`, `SDM.DLL`, ...) | 23 R4000 PE, 21 Win16 NE (MS Query, 16-bit ODBC), `EXTRACT.EXE` (DOS) |
| Setup | ACME setup 1.10: root `SETUP.EXE` is Win16 (runs under WOW), it copies `MIPS\ACMSETUP.EXE` + `SETUP.STF` + `WINWORD6.INF` to a temp folder and runs them (`[NT MIPS Files]` in `SETUP.INI`) | the same with `ACMSETUP.STF` + `EXCEL5.INF` |
| Product key | none: Name/Organization, then setup makes a Product ID | none |
| Upgrade check | YES: `COMPLINC.DLL` searches the disks for a qualifying product; if none: "All Searches Failed ... if you believe you are qualified ... choose Continue"; Continue works without any old file on the disk | none |
| Options | Typical / Complete-Custom / Laptop (Minimum) / Workstation (run from server) | the same; Complete 25,619 KB; without Data Access 20,025 KB |
| Default folder | `C:\WINWORD` | `C:\EXCEL` (C: is our small system partition: use D:) |

No R4000 binary of either product uses SQRT.S; Excel's double `=SQRT()` is emulated (r59emu).

## Finding: win32k!xSqrt uses SQRT.S in the R4000 form

Without the FP filter of ps2disk Excel shows only its menu bar: no toolbars, formula bar, sheet, status bar. Menus, dialogs and
cell math work. Cause: `GetTextMetrics` of TrueType fonts gives garbage for leading and widths
(`apps/office/test/fonttest.c`), because `xSqrt` in win32k.sys uses SQRT.S with the operand in fs; the R5900 takes it from
ft and does not trap (docs/fp-differences.md). ps2disk corrects this word when Windows NT reads the file
(docs/clean-port.md section 6), and Excel shows its full window.

## Finding: PCSX2 SYSCALL HLE breaks NT system calls (test platform only)

PCSX2's `SYSCALL()` runs HLE code for PS2 BIOS calls chosen by the low byte of v1, before the
exception. NT puts the service number in v0, v1 holds anything. Seen:
- Word setup "Upgrade Check - Searching Hard Disk": "The instruction at 0x77f52618 referenced
  memory at 0x00000000" = the `syscall` of `ntdll!NtQueryDirectoryFile`; the firmware recorded a TLB
  exception with EPC 0x77f52618, BadVAddr 0 (`STAT| low address faults`). Deci2Call HLE
  (`memRead32(a1)` with a1 = 0) is the only HLE path that reads address 0. Same place in 3 runs.
- PCSX2 host crash (SIGSEGV) in the sysPrintOut HLE during Excel (shared build, no patch 0006).
- With HLE off only for user mode: NT stopped at the logon splash (kernel `Zw*` calls also use
  `syscall`; a SetGsCrt HLE switched PCSX2's video mode, the NT clock stopped).
Fix for the tests: `patches/pcsx2/0007-ee-syscall-hle-off.patch`: with `PS2NT_SYSCALL_HLE=0` in
the environment, only system calls from kernel mode with the PC in kuseg (the launcher) get the
HLE (`iop/tools/live.py` sets it).
The console has no HLE: this crash does not happen there.

## Word 6.0a setup pages

| page | choice |
|---|---|
| Welcome | OK |
| Name and Organization (filled in if Excel is installed), confirm | OK, OK |
| Product ID (made by setup) | OK |
| Upgrade Check (then a disk search, about 15 s emulated) | Continue |
| Upgrade Check - Hard Disk Search Failed: Locate (default) / Continue | Continue |
| Upgrade Check - All Searches Failed: Continue / Exit Setup (default!) | Continue (Alt+C) |
| Folder, default `C:\WINWORD` | Change Directory: `D:\WINWORD`, create: Yes |
| Typical / Complete-Custom / Laptop (Minimum) | Complete/Custom |
| Complete/Custom list: Word 7,996 K, Graph + Equation + WordArt 4,669 K, Proofing Tools 3,361 K, Converters 6,326 K, Help 3,618 K, Wizards/Templates/Letters 3,456 K, Tools 1,417 K, Clip Art 1,040 K: 31,883 K on D: | Continue |
| (Typical only) ClipArt: "Do you want to install them?" | No (default) |
| Help for WordPerfect Users | No (default) |
| Program group "Microsoft Office" | Continue |
| "Setup was completed successfully" | OK |

## Finding: a table pasted from Excel has rows 4 times too high

Cells copied in Excel (100 % zoom) and pasted in Word with Ctrl+V come as RTF. `clipdump` shows
`\trrh1020` in Excel's own "Rich Text Format" data; the row is 12.75 pt = 255 twips (the BIFF ROW
record in the same clipboard has 0x00FF). The cell widths (`\cellx`) are right. In `EXCEL.EXE` the
number is `MulDiv(height, 1440, dpi)` (0x7f97e4..0x7f9808); Excel keeps row heights in quarter
pixels, and 0x4ee570 returns the height without `>> 2` when the sheet has no scale structure (print
or zoom). Only integer code is on this path, and the x86 `EXCEL.EXE` on the CD has the same logic
(0x3f762acd). So this is Excel, not the FP emulation. With a printer installed (HP LaserJet 4 on FILE:) the same
copy gives `\trrh262` and the pasted table is right: the fault shows only when NT has no printer.
Without a printer, in Word: select the table, Table > Cell Height and Width, Height of Rows: Auto (not tested). Or Edit > Paste
Special > Microsoft Excel 5.0 Worksheet Object (right size).

## Tests

The runs of 2026-12-27 were made on an installation of the older kind; not repeated on an installation from the stock CD. On such
an installation Excel 5.0 opened with its full window (the filter of ps2disk in place of a changed win32k.sys).
Steps files for `iop/tools/nt.sh` (`CD2=` = the CD image, drive F:): `excel-setup.steps`, `excel-use.steps`, `word-setup.steps`. Test
programs: `fonttest.c` (text metrics), `clipdump.c` (clipboard formats to files):
`tools/ntpe/ntcc --subsystem console -o OUT.exe apps/office/test/clipdump.c`.
Steps lessons: `@type` drops spaces at both ends (use `@key space`); a "Tip of the Day" box takes
the first keys after a start of Word.
