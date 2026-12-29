# The Windows NT CD and its kernel

One CD is supported: **Windows NT 4.0 Workstation**, the CD with the volume label `NTWKS40A`. ps2nt does not contain it. The
user's image is used as it is and is never changed.

VA = link-time address (ImageBase 0x10000). RVA = VA - 0x10000 = file offset for every section with code.
**[seen]** = read in the files or the disassembly with the tools of `tools/ntpatch` and `tools/ntdis`.

## 1. The CD

| item | value |
|---|---|
| image size | 601,303,040 bytes |
| SHA-256 | `99f3ae39b3eff0d4ff617af97f4639969fd628ef92366cde9fd7a9f4032a527d` |
| SHA-1 | `81cf49db8ffd6cc76b00d7f69f04e939e6ca20a3` |
| root tag file | `/CDROM_W.40`; volume label `NTWKS40A`; no Joliet; file names without `;1` |
| folders | `/ALPHA`, `/I386`, `/MIPS` (2,749 files), `/PPC`, `/SUPPORT` (with `DEBUG/MIPS/SYMBOLS`), `/DRVLIB`, `/LANGPACK` |
| uniprocessor kernel `/MIPS/NTOSKRNL.EXE` | link date 1996-08-03 02:43:05 UTC (0x3202bcb9), CheckSum 0x0013fb59, SizeOfImage 0x133d40, 1,260,864 bytes, SHA-1 fa67c47b11fa7615add81919c4097d5efa5909b5, version 4.0.1381.1 |
| its symbols | `/SUPPORT/DEBUG/MIPS/SYMBOLS/EXE/NTOSKRNL.DBG` (1,272,468 bytes) |
| multiprocessor kernel `/MIPS/NTKRNLMP.EXE` | link date 1996-08-03 02:43:38, not used (docs/clean-port.md section 2) |

`tools/ntpatch/kcatalog.py iso` finds the image (`NTCD=`, or `NTWKS40A.ISO` in the project folder) and compares its
SHA-256. Another image gives a warning; if its kernel is another build, the HAL stops with "unknown kernel build".

GUI-mode setup of this CD asks for: Setup Options (Typical), name, CD key (three fields), computer name, administrator
password, emergency repair disk, components, network, time zone, display.

## 2. The patch table

The words that the HAL writes into the loaded kernel (groups A-E, 52 words) are explained in `docs/kernel-patches.md`. The data file
is `tools/ntpatch/ntoskrnl-0013fb59.patches`: per word the VA, file offset, old word, new word, symbol + offset.

The first table was made by hand for the kernel of the Server CD (link date 1996-10-04). `tools/ntpatch/ntderive.py` derived the
Workstation table from it with the two .DBG files: 91 of 97 words matched exactly (same symbol + offset, window of 6 words before and
after equal), 6 were resolved by hand (each window held one gp-relative load with another offset; both name the same
data symbol). Site scans (`kcompare.py scan`) [seen]:

| scan | sites | result |
|---|---|---|
| `mfc0/mtc0 Cause` | 39 | group D covers 36; 3 excluded (KiGeneralException +0x0/+0xb4, KiInvalidUserAddress) |
| CP0 17/18/19 moves (groups B, C) | 4 | all covered |
| user/context PSR constants (group A) | 4 | all covered |
| EntryLo writers (group E) | 26 | see `docs/kernel-patches.md` |
| FCR31 `cfc1/ctc1` (group F, not used) | 25 | |
| Status writes that clear IE | 147 | 13 with no nop after them: the firmware's late-interrupt entry handles them |

The kernel has no zero-based access to PCR offsets above 0x5f4 (PCR tail 0xff0-0xffc is free).

**Another kernel build** (another CD, a service pack): `ntderive.py --exe NEW.EXE --dbg NEW.DBG` writes a new data file from the
Workstation table and lists what it cannot match; add the build to `BUILDS` in `kcatalog.py`; the FP filter table of ps2disk needs
`tools/fpscan/mkfilter.py` for the files of that CD. No other place in the tree depends on the build. Service packs were not tried.

## 3. When the words are written

Where the sites are [seen]: A, C, D, E in `.text`; B in INIT. No site is in a pageable section, and the kernel runs in KSEG0 (no TLB).
INIT memory is freed by MmZeroPageThread, so INIT words must be written early or not at all.

Boot path up to the first HAL call [seen] (KiSystemStartup 0xa0220 -> KiInitializeSystem):

| step | VA | patch sites that run |
|---|---|---|
| Status = 0x20000000 (interrupts off) | 0x121ed0 | - |
| Context, PageMask, TagLo, WatchLo, WatchHi, Wired | 0x121f0c-0x121f20 | B (2 words) |
| KiFlushFixedTb, KiFlushRandomTb | 0x121f60, 0x121f68 | none |
| KeFillFixedEntryTb (PCR pages, twice) | 0x121fa8, 0x121fe4 | E KeFillFixedEntryTb+0x14/+0x18 |
| first HAL call: HalSweepIcache, HalSweepDcache | 0x122070, 0x122078 | - |
| KeFillFixedEntryTb (third call) | 0x1220a4 | E KeFillFixedEntryTb+0x14/+0x18 |
| vector copy loops (KiGeneralException -> 0x180) | 0x122290-0x122350 | C words are read as data |
| second HalSweepIcache / HalSweepDcache | 0x12236c, 0x122374 | - |
| KiInitializeKernel; its first call is HalInitializeProcessor | 0x122398; 0x1232ec | - |

- Before the first HAL call only two kinds of sites run: B (WatchLo/WatchHi = 0) and the group E words of
  KeFillFixedEntryTb. Both are harmless without the patch: writes to CP0 18/19 do not change Config on the console
  (`probes/cp0probe3`), and KiInitializeSystem gives KeFillFixedEntryTb PTEs without bits 30/31.
- So HalInitializeProcessor is early enough: no exception or interrupt can happen before it (docs/kernel-analysis.md Q1). It writes A, C, D and
  E and leaves B. The copy of KiGeneralException at 0x80000180 has the unpatched C words, but the firmware installs
  the vectors again from the patched image.

Load bases seen: 0x80022000 (SETUPLDR, text-mode setup), 0x80010000 (osloader, installed system).

## 4. TXTSETUP.SIF

SETUPLDR always loads `\mips\ntkrnlmp.exe` for text-mode setup; the firmware changes that name in SETUPLDR's memory
(docs/clean-port.md section 2). Which kernel goes to the disk depends on the end of the computer id (`_mp` or not): ours is `ps2_up`,
so setup installs the stock `ntoskrnl.exe`.
