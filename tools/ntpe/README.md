# ntpe: NT 4.0 MIPS PE images (HAL, drivers, Win32 programs) from GCC on Linux

GCC builds o32 ELF objects; `ntlink.py` (Python 3, standard library only) links them into an NT 4.0
MIPS PE image: layout, symbol resolution, relocation, base relocations, imports, exports,
`.pdata`, checksum. `ntcheck.py` then checks the image against the format, NT unwind and R5900 rules.

Evidence marks: **[seen ADDR]** = read in the stock binary at that address (NTOSKRNL.EXE link-time
VAs unless an image is named; osloader.exe VAs are 0x806xxxxx). **[memory]** = public knowledge,
not verified here. **[test]** = shown by `tests/run_tests.py`.

## Build a DLL or SYS (one command)

```
tools/ntpe/ntcc -o hal.dll --dll --def ntsdk/samples/hal/hal.def --entry HalInitSystem hal.c halasm.S
tools/ntpe/ntcc -o null.sys --entry DriverEntry null.c
make -C ntsdk            # runtime library + both samples into ntsdk/build/
tools/ntpe/tests/run_tests.py
```

`ntcc` compiles `.c`/`.S` with `mipsel-linux-gnu-gcc`, links with `ntlink.py` against
`ntsdk/lib/ntoskrnl.def` and `ntsdk/lib/hal.def` (not the image's own DLL) and
`ntsdk/lib/libntrt.a`, then runs `ntcheck.py`. Options: `--base`, `--map FILE`, `--lib X.def`,
`--nolibs`, `--keep DIR` (keep objects), `-I`, `-D`, `-O`, `--cflag F`, `-c` (compile only).
Default base: 0x10000 (driver), 0x80010000 (`--dll`), as the stock images.

Put code in `INIT` (freed after phase 1) or `PAGE` (pageable) with
`__attribute__((section("INIT")))` / `section("PAGE")`. Call an import by its plain name (ntlink
makes a thunk); reach a data import through its IAT slot (`NTIMPORT_DATA`, `NTDATA` in
`ntsdk/inc/ntdef.h`).

## Route: GCC + own ELF-to-PE linker

Chosen: (a), Ubuntu `gcc-mipsel-linux-gnu` 12.4 / binutils 2.42 + `ntlink.py`.

- Direct PE output (b) is not available: binutils 2.42 built with all targets
  (`binutils-multiarch`, installed for the check and removed again) has no `pe-mips`/`pei-mips`
  vector; an old binutils from source would be needed, and it would still not make NT's `.pdata`
  or check the unwind rules. clang 18 has a MIPS backend (o32, mips3 objects work) but no `r5900`
  CPU and no short-loop fix.
- The ps2dev GCC 15.2 (Docker) accepts `-mabi=32 -march=r5900` for freestanding code and gives
  o32 objects (checked); it is slower to call (Docker) and not needed. `NTCC_CC` selects another
  compiler.
- Own linker: every relocation rule is in one Python file and is tested two ways: against GNU ld
  (byte-identical sections) and by relocating with the osloader algorithm (identical images).

Compiler flags (`ntcc`) and why:

| flag | reason |
|---|---|
| `-march=r5900 -mabi=32 -msoft-float` | o32 32-bit code for the R5900; no FP registers at all |
| `-mno-abicalls -fno-pic -G0 -mno-gpopt -mno-*-sdata` | absolute code; no `gp` use (stock HALs and drivers: 0 gp-relative accesses, the kernel's gp is live) |
| `-fno-delayed-branch -Wa,-march=r5900 -Wa,-mfix-r5900` | GCC 12 fills delay slots itself and ignores `-mfix-r5900` (a 4-instruction loop with `addiu` in the slot was produced); with GCC's filling off, GAS fills slots and applies the short-loop fix |
| `-mno-branch-likely` | short-loop behaviour of branch-likely loops is not documented |
| `-mno-llsc -mno-imadd` | no LL/SC (R5900 has none), no MMI multiply-add |
| `-mdivide-breaks` | `break 7` on divide by zero, the code NT maps to STATUS_INTEGER_DIVIDE_BY_ZERO (docs/kernel-analysis.md Q11.8); default `teq` would give a trap exception |
| `-fno-schedule-insns2 -fno-shrink-wrap -fno-optimize-sibling-calls` | prologue at the function start in one block, no tail calls after the frame pop (NT unwind rules below) |
| `-ffreestanding -nostdinc -fno-common`, no unwind tables | kernel code, own headers |

The R5900 3-operand `mult rd,rs,rt` is emitted (R5900-only encoding; fine on the target).

## Tools

| file | does |
|---|---|
| `ntcc` | one-command build (above) |
| `ntlink.py` | the linker (ELF .o and .a in, PE out, `--map`) |
| `ntcheck.py` | checks an image (headers, checksum both ways, relocation sites, forbidden instructions, short loops, `.pdata` and unwind rules); `--stock` = report only |
| `pefmt.py` | PE reader and writers (headers, exports, imports, base relocations, `.pdata`, checksum, osloader checksum) |
| `elfobj.py`, `mipsinsn.py` | ELF reader; MIPS fields, prologue analysis, R5900 rules |
| `pedump.py` | dump headers, sections, directories, relocation statistics, exports, imports, `.pdata` |
| `roundtrip.py` | rebuild the tables of stock images with the writers and compare bytes |
| `relocsim.py` | osloader's relocation routine in Python; compare a relocated image with a second link |
| `ldcross.py` | link the same objects with GNU ld at the same addresses and compare every input section |
| `impcheck.py` | resolve imports against real export tables the way osloader does |
| `mkimpdef.py`, `implist.py`, `pcrscan.py` | make import definitions from export tables; import tables of several images; KPCR offsets used by images |
| `tests/run_tests.py` | all proofs (29 checks) |

## Format facts

Stock files read: HALFXS.DLL, HALACR.DLL, HALR94A.DLL, NTOSKRNL.EXE and
NULL.SYS, BEEP.SYS, I8042PRT.SYS, KBDCLASS.SYS,
MOUCLASS.SYS, NCR53C9X.SYS (SCSI miniport), JAZZG364.SYS (video miniport), SCSIPORT.SYS,
VIDEOPRT.SYS. `pedump.py` shows all fields.

### Headers [seen in all 13 files]

- MZ stub, `e_lfanew` 0x80. Our stub is our own 16-bit code with our own text.
- File header: Machine 0x166. Characteristics 0x0302 (EXECUTABLE, 32BIT_MACHINE, DEBUG_STRIPPED)
  for EXE/SYS, 0x2302 (+DLL) for the HALs. Relocations not stripped. PointerToSymbolTable 0 but
  NumberOfSymbols is a stale count (symbols are in the .DBG files); ntlink writes 0/0.
- Optional header: magic 0x10B, linker 3.10, OS/image/subsystem version 4.0, Win32VersionValue 0,
  Subsystem 1 (NATIVE), DllCharacteristics 0, stack 0x100000/0x1000, heap 0x100000/0x1000,
  LoaderFlags 0, 16 directories. ImageBase 0x10000 (kernel and drivers), 0x80010000 (HALs).
  SectionAlignment = FileAlignment = 0x20 (kernel 0x40); PointerToRawData == VirtualAddress for
  every section. SizeOfHeaders 0x240-0x2e0 (0x80 + 0xF8 + 40 per section, aligned to 0x20).
  SizeOfCode / SizeOfInitializedData = sums of raw sizes of CODE / IDATA sections; BaseOfData =
  first data section. ntlink writes the same values.
- Sections and flags:

| section | flags | content |
|---|---|---|
| `.text` | 0x68000020 CODE, NOT_PAGED, X, R | IAT first (directory 12), then a debug directory (type 4 MISC record) and code; read-only data is merged in |
| `.data` | 0xC8000040 IDATA, NOT_PAGED, R, W | data; bss stored as zero raw data (SizeOfUninitializedData 0) |
| `.pdata` | 0x48000040 IDATA, NOT_PAGED, R | RUNTIME_FUNCTION table (directory 3) |
| `PAGE`, `PAGELK` | 0x60000020 CODE, X, R | pageable code |
| `.edata` | 0x40000040 IDATA, R | export table (pageable) |
| `INIT` | 0xE2000020 CODE, DISCARDABLE, X, R, W | init code, import descriptors, lookup tables, hint/name entries, DLL names |
| `.rsrc` | 0x42000040 | version resource |
| `.reloc` | 0x42000040 IDATA, DISCARDABLE, R | base relocations (last section) |

  ntlink: `.text` (IAT, import thunks, code), `.rdata` (0x48000040, read-only data), `.data`,
  `.pdata`, `PAGE`, `.edata`, `INIT`, `.reloc`. No `.rsrc`, no debug directory.

- **Checksum: verified by both loaders.**
  - osloader `BlLoadImage` verifies it when Characteristics has 0x200 (DEBUG_STRIPPED)
    [seen 0x80604d88-0x80604d98]; it sums the headers, each section's min(VirtualSize,
    SizeOfRawData) bytes and the file tail [seen 0x80604c5c-0x80604e80]; a mismatch is ARC error 4
    [seen 0x80604e88]. Equal to the standard PE checksum when padding and gaps are zero (they are:
    ntlink zero-fills; the stock files match both ways [test]).
  - The kernel's `MmLoadSystemImage` calls `MmCheckSystemImage` -> `LdrVerifyMappedImageMatchesChecksum`
    (whole file, standard algorithm) [seen 0x41f94, 0x6cec0, 0x16b74]; mismatch =
    STATUS_IMAGE_CHECKSUM_MISMATCH and the load fails [seen 0x41fa4]. A zero CheckSum is not
    special there.
- Other load-time checks in `BlLoadImage`: MZ/PE signature (`RtlImageNtHeader`), Machine 0x166
  (or 0x162 requested and 0x166 in the file) [seen 0x80604aa8-0x80604ac4], EXECUTABLE flag
  [seen 0x80604acc]; a last section named `.debug` is not allocated [seen 0x80604b34]; the image
  is allocated at the ImageBase page if free [seen 0x80604ba4] and relocated when the load address
  differs [seen 0x80604eb4]. Version fields are not read there (MmLoadSystemImage was not read
  completely: only the calls listed here).
  Kernel `MiResolveImageReferences`: an import descriptor with TimeDateStamp -1 (bound) fails with
  0xC000007A [seen 0x62d9c-0x62db8]; imports from user DLLs (ntdll, kernel32, gdi32, user32, ...)
  are refused [seen 0x62e00-0x62f40]; an imported image without an export table gives 0xC0000263
  [seen 0x6307c]. `MiEnablePagingOfDriver` makes sections named `PAGE*` and `.eda*` pageable for
  drivers loaded by `MmLoadSystemImage` [seen 0x93908-0x93914]. `MiFindInitializationCode` frees,
  for every module in PsLoadedModuleList (HAL and boot drivers too), the whole pages of the
  section named `INIT` plus the DISCARDABLE sections after it [seen 0x127fa4-0x128100].

### Base relocations

Types used (`pedump.py`):

| image | blocks | HIGHADJ (4) | LOW (2) | HIGHLOW (3) | MIPS_JMPADDR (5) | HIGH (1) | ABSOLUTE pad |
|---|---|---|---|---|---|---|---|
| HALFXS.DLL | 9 | 470 | 470 | 248 | 348 | 0 | 8 |
| HALACR.DLL | 9 | 507 | 507 | 258 | 278 | 0 | 5 |
| HALR94A.DLL | 28 | 1131 | 1131 | 1259 | 1191 | 0 | 11 |
| NTOSKRNL.EXE | 277 | 2259 | 2259 | 13430 | 14380 | 0 | 137 |
| NULL.SYS | 1 | 13 | 13 | 24 | 1 | 0 | 0 |
| NCR53C9X.SYS | 5 | 200 | 200 | 131 | 70 | 0 | 3 |

- One block per 4 KB page, pages ascending, entries ascending by offset; a block with an odd
  number of 16-bit entries ends with one ABSOLUTE entry (type 0, offset 0).
- HIGHADJ: the entry (type 4, offset of the `lui`) is followed by one parameter entry = the low
  16 bits of the full target address. LOW (type 2) is on the `addiu`/load/store with the low half.
  HIGHADJ and LOW counts are equal in every stock image: the MS compiler gives each `lui` its own
  low part. HIGHLOW = 32-bit words (data, jump tables, `.pdata`). MIPS_JMPADDR = j/jal.
- Our writer gives the same bytes for all 13 stock tables [test].
- **The loader**: osloader.exe `LdrProcessRelocationBlock` 0x8060fcb0, jump table 0x80641d48,
  called from `LdrRelocateImage` 0x8060fbcc; the kernel has the same code at 0x863a4 [seen].
  Supported types: 0 skip; 1 HIGH `(hi<<16)+delta >> 16`; 2 LOW `lh + delta`; 3 HIGHLOW
  (lwl/lwr, unaligned allowed); 4 HIGHADJ `((hi<<16) + (short)param + delta + 0x8000) >> 16`,
  consumes the parameter; 5 JMPADDR `(((w & 0x3ffffff) << 2) + delta) >> 2` into the low 26 bits.
  Any other type returns NULL -> the "invalid" status (osloader passes 4, a load error)
  [seen 0x8060fce4-0x8060fcec, 0x80604ebc]. No relocation directory when relocation is needed ->
  the "conflict" status (osloader 4, kernel STATUS_CONFLICTING_ADDRESSES) [seen 0x8060fc14-0x8060fc2c,
  0x42244].
  `relocsim.py` is this routine in Python. JMPADDR keeps the 256 MB region of the PC, so an image
  must not cross a 256 MB boundary; moving between regions works [test: 0x10000 -> 0x8ff00000].

ntlink: R_MIPS_HI16 -> HIGHADJ (parameter = low half of the target), R_MIPS_LO16 -> LOW,
R_MIPS_32 -> HIGHLOW, R_MIPS_26 -> JMPADDR, R_MIPS_PC16 -> none; against absolute or undefined
weak symbols -> none. HI16/LO16 pairing follows the ELF REL rules (several HI16 before one LO16,
one HI16 with later unpaired LO16s: GCC shares a `lui`). Anything gp-relative or PIC is an error.

### Imports

- Directory 1 -> descriptors in INIT; IAT (directory 12) at the start of `.text`; lookup tables
  (OriginalFirstThunk), hint/name entries (hint word, name, pad to even) and DLL names in INIT,
  hint/names and the name grouped per DLL [seen all images; our encoding byte-identical [test]].
- **Both loaders bind through FirstThunk only**: they read the descriptor Name and FirstThunk and
  walk the IAT, which must hold the hint/name RVAs (or ordinal | 0x80000000) in the file
  [seen osloader 0x80605200-0x806052f4, 0x806056fc; kernel 0x62dcc-0x62de8, 0x6308c-0x630f0].
  OriginalFirstThunk is not read by either; ntlink writes it anyway.
- Binding (osloader `BlpBindImportName` 0x8060535c): ordinal -> index = ordinal - Base;
  name -> if `names[hint]` matches use it, else binary search with `strcmp` over the sorted name
  table; an address inside the export directory is a forwarder `DLL.Name` [seen 0x80605388-0x8060550c].
  So export names must be sorted; hints only speed it up (NCR53C9X has 2 stale hints into SCSIPORT).
- Every stock image imports by name, never by ordinal; NTOSKRNL.EXE imports 43 names from
  `HAL.dll` (`ntsdk/lib/ntoskrnl-imports.txt`); the HALs import 55-80 names from ntoskrnl.exe
  (`ntsdk/lib/hal-imports.txt`).
- Call sites: `__declspec(dllimport)` style `lui tX,hi(__imp_X); lw tX,lo(tX); jalr tX`
  [seen HALFXS 0x80012478, NTOSKRNL 0x21aec]; for calls without dllimport the MS linker makes a
  thunk `lui t0; lw t0,(t0); jr t0; nop` [seen HALFXS 0x8001637c KeChangeColorPage]. ntlink makes
  the same 4-word thunk for every function import referenced by name; `__imp_X` references go to
  the IAT slot directly.

### Exports

Directory (40 bytes), function table, name pointer table, ordinal table, DLL name, then the
names in sorted order; a forwarder string follows its name (SCSIPORT.SYS, VIDEOPRT.SYS forward to
NTOSKRNL) [seen]. Base 1; HALs: 69 functions = 69 names, name `HAL.dll`, ordinal = sorted position
+ 1, KdComPortInUse is the only data export; NTOSKRNL: 980/980 `ntoskrnl.exe`. The export
TimeDateStamp differs from the header's. Our writer: byte-identical for all 6 stock export
tables [test]. `ntsdk/lib/hal.def` and `ntoskrnl.def` are generated from these tables
(`mkimpdef.py`; DATA = RVA in a non-CODE section).

### .pdata and unwinding

- RUNTIME_FUNCTION = 5 words: BeginAddress, EndAddress, ExceptionHandler, HandlerData,
  PrologEndAddress, all absolute VAs (HIGHLOW relocated), sorted by BeginAddress.
- The MS compiler omits frameless leaf functions (e.g. HALFXS 0x80010818-0x80010894)
  [seen]. With no entry, `RtlDispatchException` takes `ra - 4` as the next PC
  [seen 0xe8540, 0xe86f8-0xe8704]: correct only while `ra` and `sp` are unchanged.
- `RtlVirtualUnwind` 0xd66e0 [seen]: if the instruction at PC is `jr ra`, it applies the
  delay-slot `addiu sp,sp,N` (or `addu sp,sp,rX`) and returns `ra`. Otherwise it scans backward
  from PrologEnd (or from PC inside the prologue) to BeginAddress and undoes `sw/sd rX,N(sp)`,
  `swc1/sdc1`, `addiu sp,sp,-N`, `addu`/`or` moves, and `lui/ori` + `subu sp,sp,rX` for big
  frames. PC in the epilogue before `jr ra` still works (memory still holds the saved values).
- So a hand-built image needs: an entry for every function that changes `sp` or saves registers
  (it can be on the stack when an exception or bug check walks it); the prologue at the start;
  no other `sp` change except `addiu sp,sp,+N` at `jr ra`; no saves after PrologEnd; no tail
  jump after the frame pop. ntlink makes an entry for every sized function (`.type`/`.size`;
  frameless functions get PrologEnd = Begin), computes PrologEnd, and refuses code that breaks
  these rules (`--allow-unwind-problems` to override). No exception handlers (GCC has no SEH):
  ExceptionHandler is always 0.

### gp

Stock HALs and all 9 drivers: no gp-relative access and no write to gp; NTOSKRNL: 6252
gp-relative accesses (gp = LoaderBlock GpBase, directory 8 GLOBALPTR) [seen, scan in ntcheck
`--stock`]. A HAL or driver runs with the kernel's gp and must not use or change it.

### Calling convention (as in the code)

- Arguments a0-a3, caller allocates 16 bytes of home space, callee may store a0-a3 there
  (`sw a0,frame+0(sp)`) [seen HALFXS 0x80015a98, NTOSKRNL 0xa9a58]; more arguments at 16(sp)
  [seen null.sys 0x1059c].
- Frames are multiples of 8 bytes: all 2687 `addiu sp,sp,-N` prologues of HALFXS, HALR94A,
  NTOSKRNL and SCSIPORT [seen, scan]; registers saved in those prologues: s0-s8, ra and the
  a0-a3 home slots (gp/sp only in kernel assembly) [seen]; 32-bit `sw` in compiled code.
- 64-bit integers and LARGE_INTEGER by value: aligned register pair a0/a1 or a2/a3, skipping a
  register [seen KeSetTimer 0xa9a58: DueTime in a2/a3, Dpc at 16(sp); HalTranslateBusAddress
  HALFXS 0x80013df4]. 64-bit results in v0 (low)/v1 (high) [seen __ull_div 0xd66d0].
- LARGE_INTEGER/PHYSICAL_ADDRESS (union) results: hidden pointer in a0, arguments shift by one
  [seen KeQueryPerformanceCounter call 0x21af8, IoMapTransfer HALFXS 0x8001461c].
- Varargs: same registers; DbgPrint stores a0-a3 in the home area [seen 0xad1e0-0xad1ec].
- This is the o32 ABI as GCC implements it, with `-msoft-float` (no FP arguments in kernel
  code). The 64-bit division helpers `__ll_div`, `__ull_div`, `__ll_rem`, `__ull_rem` exported by
  ntoskrnl have the libgcc interface; `ntsdk/lib/libntrt.a` maps `__divdi3` etc. to them.
- HAL interrupt routines in PCR->InterruptRoutine[] get the trap frame in s8 (HALFXS clock
  routine passes s8 to KeUpdateSystemTime [seen 0x80016124]): write them in assembly.

## Proofs (`tests/run_tests.py`, 29 checks, all pass)

1. Round trip: headers, export tables (6), base relocation tables (13), import regions and IATs
   (13), `.pdata` (13) rebuilt from parsed data are byte-identical to the stock files; both
   checksum methods match the stock CheckSum (13).
2. `relocsim.py` relocates each stock image by +0x10000 and back to the original.
3. Builds: `libntrt.a`, sample `hal.dll` (69 exports, imports DbgPrint, KeBugCheckEx,
   RtlMoveMemory, RtlZeroMemory, strlen, data import KeNumberTbEntries), sample `null.sys`,
   `tests/edge.sys` (HI16/LO16 sharing, local/global R_MIPS_26, absolute and weak symbols,
   jump table, function pointers, struct return, COMMON, 64-bit division from the archive).
   `ntcheck`: 0 errors.
4. Relocation proof: each image linked at 20-22 other bases (all 15 multiples of 4 KB below
   64 KB, 0x10000, 0x123000, 0x7fff000, negative deltas, another 256 MB region); the osloader
   algorithm applied to the first image gives each other image byte for byte (ImageBase,
   CheckSum and the `.reloc` contents excepted), and back.
   Sensitivity: removing one HIGHADJ, LOW, HIGHLOW or JMPADDR entry makes it fail.
5. GNU ld cross-check: every input section identical to a GNU ld link at the same addresses
   (3 images x 3 bases).
6. Imports of the samples resolve against the real NTOSKRNL.EXE; NTOSKRNL.EXE's 43 HAL imports
   resolve against our hal.dll, all by hint; hal.dll has the same export names, ordinals and DLL
   name as HALFXS.DLL.
7. Negative: `tests/bad.S` (short loop, LL, LD, DMULT, LWC1, k0, gp, sp change in the body, late
   save, tail jump) is refused by ntlink and flagged by ntcheck.

## Limits and open risks

- `.pdata`/unwind: the rules come from reading RtlVirtualUnwind and RtlDispatchException, not
  from a run. No exception has been unwound through GCC code on NT yet. Hand-written assembly
  must follow the same rules (ntlink checks only sized functions; code outside any function
  symbol is not checked for unwind shape).
- No SEH (`__try`): code that must probe user buffers needs another way.
- Struct returns: GCC o32 returns every struct/union in memory; MS does so for LARGE_INTEGER
  [seen]; small structs (<= 4 bytes) returned by an NT API were not checked (none in the HAL API).
- Saved registers are stored as 32 bits (`sw`), as the stock compiled code does; kernel assembly
  that keeps a 64-bit value in s0-s8 across a call into our code would lose the upper half
  (the stock HALs have the same property).
- `-fno-delayed-branch` costs code size (a nop in most delay slots); acceptable for a HAL.
- The R5900 short-loop rule is the binutils one; branch-likely loops are avoided and flagged.
  The kernel itself has 99 + 235 such loops (docs/kernel-analysis.md Q11.1): not fixed here.
- Prototypes in `ntsdk/inc` are from memory except where marked [seen]; a wrong prototype is a
  silent ABI error. KPCR names beyond the seen offsets are from memory.
- INIT/PAGE placement is the programmer's job: code in INIT must not run after phase 1; code in
  PAGE must run below DISPATCH_LEVEL (drivers loaded by MmLoadSystemImage).
- `ntsdk/build/` is not in `.gitignore` (build output, no NT files).

## User mode: Win32 EXEs

`ntcc --subsystem console|windows` builds a Win32 program for NT 4.0 MIPS:

```
tools/ntpe/ntcc --subsystem console -o hello.exe hello.c        # main(argc, argv)
tools/ntpe/ntcc --subsystem windows -o game.exe a.c b.c         # WinMain(...)
make -C ntsdk                  # libntu.a + samples build/hello.exe, build/msgbox.exe
make -C ntsdk urttest          # host test of the runtime helpers (42 million checks)
python3 tools/ntpe/inscan.py X.exe --map X.map   # trapping instructions, soft-float call sites
```

What `--subsystem` changes:

| part | kernel mode (default) | user mode |
|---|---|---|
| headers | `ntsdk/inc` | `ntsdk/uinc` (own Win32 subset `windows.h`, C library headers for msvcrt.dll) + GCC's `stdarg.h`/`stddef.h`/`stdint-gcc.h` |
| imports | ntoskrnl.def, hal.def | msvcrt, kernel32, user32, gdi32, winmm `.def` (from the installed Workstation DLLs by `mkimpdef.py`) |
| runtime | `libntrt.a` | `libntu.a` (`ntsdk/urt`): entry code, 64-bit integer and soft-float helpers, `snprintf`/`vsnprintf`, `strtod`/`atof`, `usleep` |
| entry | `--entry` | `mainCRTStartup` (console) / `WinMainCRTStartup` (windows) |
| compiler flags | as above | same, without `-ffreestanding` (GCC may inline memcpy/strlen), plus `-fno-shrink-wrap-separate` |
| layout | alignment 0x20, file offset = RVA | section alignment 0x1000, file alignment 0x200, bss not in the file (as NOTEPAD.EXE) |
| sections | .text .rdata .data .pdata PAGE .edata INIT .reloc | .text (IAT, thunks, code) .rdata (+ import descriptors and names) .data .pdata .edata .reloc; INIT/PAGE refused |
| base | 0x10000 / 0x80010000 | 0x400000 (EXE) / 0x10000000 (DLL) |
| header | Subsystem 1 | Subsystem 2 (windows) or 3 (console); OS/subsystem version 4.0, stack `--stack` (default 1 MB) |

Facts behind the choices (checked on the installed Workstation, `\WINNT\SYSTEM32`):

- Stock user images (NOTEPAD.EXE, CMD.EXE): Machine 0x166, Characteristics 0x0302, section
  alignment 0x1000, file alignment 0x200, base 0x1f80000 (notepad), Subsystem 2/3, version 4.0,
  relocations kept, `.pdata` present (57 entries in notepad), IMPORT and IAT in `.text`.
- **No gp in user mode**: notepad has 0 gp-relative accesses (`ntcheck.py --stock`). Each DLL would
  need its own gp, so NT MIPS user code does not use it. Our `-G0 -mno-gpopt` is right.
- **CRT DLLs on the installed system**: `MSVCRT.DLL` (702 exports, VC 4.2 era), `MSVCRT20.DLL`,
  `MSVCRT40.DLL`, `CRTDLL.DLL` (530 exports). We use MSVCRT.DLL (what notepad imports).
  `WINMM.DLL` exists (timeGetTime). FILE in msvcrt is the 32-byte `struct _iobuf`
  (`_fileno` reads offset 16 [seen]); `stdout` = `&_iob[1]` through the `__imp__iob` slot.
- **64-bit integer division**: ntdll and crtdll export `__ll_div` etc., but their code uses
  `ld`/`sd` and 64-bit divides (DDIV family = trapped on the R5900) [seen ntdll 0x469bc]. Our
  `urt/int64.c` does `__divdi3` and friends with 32-bit `divu` only (Hacker's Delight divlu).
- **Floating point: `-msoft-float` everywhere.** GCC then emits no COP1 instruction at all; float
  and double arithmetic call `urt/softfp.c`, which wraps Berkeley SoftFloat 3e (`emu/softfloat`,
  the same files as r59emu; BSD licence). Reasons: on the R5900 every double op, `ldc1`/`sdc1`,
  `dmtc1`/`dmfc1` and `trunc.w.s` trap and are emulated by the firmware (r59emu, about 750 cycles
  each, measured); single-float ops are native but not IEEE (no denormals, no inf/NaN, round
  toward zero), and every float-to-int conversion is a `trunc.w.s` trap. A soft-float call costs
  about 50-150 instructions, far less than a trap, and the result is exact IEEE. Programs whose hot
  paths use float (Quake) would want native single-float with an inline float-to-int instead of
  `trunc.w.s` (section "User mode: native single float").
  Interface rule: do not call msvcrt functions that take or return float/double in FP registers
  (`atof`, `strtod`, `sqrt`, `pow`, ...): with `-msoft-float` GCC passes them in integer registers.
  `uinc/stdlib.h` points `atof`/`strtod` to the runtime's own versions; `math.h` is nearly empty.
  `printf("%f", x)` works: o32 passes variadic doubles in integer registers or the stack for both
  hard and soft float.
- **Calling convention**: Win32 on MIPS is the plain o32 convention (no stdcall); callbacks
  (WndProc) are ordinary functions. Callee-saved registers are saved with 32-bit `sw` both by the
  MS compiler and by GCC.
- **.pdata**: not needed for a program that never raises an exception; needed for a correct
  exception walk (an access violation in our code, or one that passes through our frames from a
  callback). Without entries `RtlDispatchException` treats every frame as a leaf (`ra - 4`) and the
  walk goes wrong after the first non-leaf frame, so the system's last-chance handler in kernel32
  (BaseProcessStart) is not reached in order. ntlink writes `.pdata` for every function anyway
  (the stock EXEs have it too), so we keep it. No SEH handlers (GCC has no `__try`).
- **Unwind check refinement**: a store of a callee-saved register after the prologue is reported
  only if the function loads that register back from the same slot (a real shrink-wrapped save).
  A store such as `sw s6,16(sp)` (an outgoing stack argument) is not a save; GCC emits these in
  user code. `tests/bad.S` now restores its late save, so the negative test still fires.
- **Archive entry**: ntlink pulls the `--entry` symbol from archives (the entry code is in libntu.a).

Proofs (PCSX2, `iop/tools/nt.sh` with `apps/doom/test/hello.steps`):
`hello.exe one "two three"` prints its arguments, a 64-bit division, a float product and a double
through msvcrt's printf, and `echo %errorlevel%` shows its exit code 3; `msgbox.exe` shows a
MessageBox with the command line, then a window whose WndProc paints text on WM_PAINT and closes
on Esc. `impcheck.py` resolves all imports against the real DLLs by hint. The kernel-mode output
of ntlink is unchanged (hal.dll and null.sys byte-identical before/after; `tests/run_tests.py`
29/29).

## User mode: native single float, big frames

- **`ntcc --float single`** (user mode only): `-mhard-float -msingle-float
  -fsingle-precision-constant -fno-math-errno -fno-builtin-sqrtf -fno-builtin-sqrt` instead of
  `-msoft-float`, runtime
  `ntsdk/lib/libntuf.a` instead of `libntu.a`, and `ntcheck.py --fpu`. Float arithmetic,
  float<->int conversion (`trunc.w.s` = CVT.W.S encoding with `-march=r5900`) and compares
  (`c.eq/lt/le.s` only) are native R5900 instructions; `double` stays soft. ABI inside the EXE:
  float arguments in `$f12`, `$f13`, ... (not o32's `$f12`/`$f14`), so never pass floats to a
  DLL function (msvcrt's math is not used anyway). Default `--float soft` is unchanged (DOOM).
- **`ntcheck.py --fpu`**: native single-float COP1 instructions are allowed; COP1 forms that trap
  on the R5900 (double, `ldc1`/`sdc1`, `dmtc1`/`dmfc1`, `round/ceil/floor.w.s`, `cvt.d.s`,
  unordered C.cond.S) stay errors, and so do a `sqrt.s` in the MIPS form and any `rsqrt.s`.
- **SQRT.S operand field**: the R5900's SQRT.S is `fd = sqrt(ft)` (operand in the ft field); GNU as
  encodes `sqrt.s fd, fs` in the MIPS form (fs = operand, ft = 0), so on the EE (and in PCSX2) it
  returns the square root of `$f0`. GCC emits `sqrt.s` for `sqrtf`/`__builtin_sqrtf` with
  `-fno-math-errno`; hence `-fno-builtin-sqrtf` and the runtime's `sqrtf` = one hand-encoded SQRT.S
  (`0x460c0004`). Found through Quake's slow walking on the console (apps/quake/README.md).
  (`rsqrt.s` differs too: the R5900 form is `fd = fs / sqrt(ft)`; GCC does not emit it here.)
- **`inscan.py`** splits COP1 by function: native single ops by name, `c.f/eq/lt/le.s` native,
  other C.cond.S and missing single/W ops as traps.
- **ntlink `--stack-commit BYTES`** (`ntcc --stack-commit`): GCC emits no stack probes, so a frame
  over 4 KB can jump over the stack guard page into uncommitted memory (access violation). Quake
  has frames of 32-128 KB (`COM_LoadPackFile` 128 KB): it links with 2 MB committed. Default
  0x1000 as before.
- **Aliases**: GCC's identical code folding gives two function symbols at one address; ntlink
  writes one `.pdata` entry for them (was: "overlapping functions").
- **Split frames**: GCC allocates frames over 32 KB in two steps (`addiu sp,-32752`, saves,
  `addiu sp,-N`) or with `lui/ori` + `subu sp,sp,reg` (over 64 KB), and pops them the same way.
  The prologue scan (`mipsinsn.prologue`) takes these forms (only after a first step of at least
  32,000 bytes, so `tests/bad.S` still fails) and `swc1/sdc1 f20-f31` saves; the epilogue check
  accepts the two-step pops. NT's `RtlVirtualUnwind` executes the prologue backwards instruction by
  instruction, so these shapes unwind (not tested with a real exception).
- **longjmp** sets `sp` in the delay slot of its `jr ra`: allowed for a frameless function.
