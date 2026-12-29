# ntpatch: the R5900 words of the Windows NT kernel

The HAL writes them into the loaded stock kernel (hal/README.md "Kernel builds"). No tool here writes a Microsoft file.
What the words do: `docs/kernel-patches.md`. The CD and the derivation: `docs/kernel-builds.md`.

| file | what |
|---|---|
| `ntoskrnl-0013fb59.patches` | the table of the Workstation CD kernel (link date 1996-08-03, 1,260,864 bytes, CheckSum 0x0013fb59): lines `image`, `kernel` and one line per word (group, VA, file offset, old word, new word, symbol + offset, instruction). Groups A-E go into the HAL; F and G are not used |
| `kcatalog.py` | the supported CD (SHA-256) and its kernel; finds the user's CD image; takes the kernel and its .DBG file from it into `nt/wks/` (ignored by git) |
| `mkhaltab.py` | writes `hal/build/kbuilds.h` from the data files |
| `ntderive.py` | makes the table of another kernel build from this one, with the two .DBG files |
| `kcompare.py` | compares two builds: site scans behind the groups, function sizes, one function word by word, strings |
| `kbuild.py` | shared code (image + .DBG, relocations, gp symbols, CP0 scans) |

    python3 tools/ntpatch/kcatalog.py list
    python3 tools/ntpatch/kcatalog.py iso               # path of the user's CD image (NTCD= or NTWKS40A.ISO), checked
    python3 tools/ntpatch/kcatalog.py ident FILE        # -> wks
    python3 tools/ntpatch/kcatalog.py stock wks         # path of the kernel (taken from the CD image if missing)
    python3 tools/ntpatch/ntderive.py --exe NEW.EXE --dbg NEW.DBG

How `ntderive.py` works: anchor = the nearest code symbol before the site, same name in the new .DBG, same offset. A window of
6 words before and after (inside the function) is compared word by word: relocated fields cleared, relocation types equal,
every other bit equal. If the window does not match at the same offset, the new function is searched (one hit accepted). The
new word is computed again by a rule per group (header of the tool). Sites that do not match are refused and listed; a file
`ntoskrnl-CHECKSUM.manual` resolves them after hand analysis (`map REFVA NEWVA ; reason`, `new GROUP NEWVA WHERE ; reason`); a `map` line is
still checked with gp-relative words compared by the data symbol they name. At the end every `mfc0/mtc0 Cause` of the new
build outside KiGeneralException and KiInvalidUserAddress must be in group D.
Self check: deriving the Workstation table from itself gives 97 exact words.
