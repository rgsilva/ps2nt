# ntscan report: R5900-problem instructions in the NT 4.0 MIPS binaries

Numbers of 2026-12-24 from the Server CD (kernel of 1996-10-04). `tools/ntscan/mkreport.py DIR` makes this report with the per-address lists of
your own files in `out/ntscan/` (ignored by git); `tools/ntscan/ntscan.py FILE` scans one file. Only counts are kept here.

## Method

- Every 4-byte word of every code section (.text, INIT, PAGE; raw COFF: .text) is decoded by its own decoder (`mipsdec.py`) as MIPS III plus the few MIPS IV encodings. Words with reserved bits set are treated as unknown, so most data words do not decode as code.
- Function ranges: the `.pdata` exception directory (5-dword entries) plus function symbols with a size (COFF aux record) that `.pdata` does not cover (assembly leaf routines). Raw COFF files have no `.pdata`; their ranges come from sized function symbols only.
- A hit "outside known functions" is not inside any of those ranges. In NTOSKRNL.EXE these are almost all literal pools, jump tables and import thunks inside `.text`. Their class is shown in the tables as `outside`.
- Symbol names come from the separate DBG files (COFF symbols; values are RVAs, the image base is added). The kernel and HAL DBG timestamps match the images.
- "Functions" in the tables counts distinct known functions only.
- In delay slot: the previous word is a branch or jump.

## Summary tables

### NTOSKRNL.EXE

PE image, 265029 code words, 3314 function ranges (2819 from .pdata, 495 from sized symbols), 13151 symbols, symbols from NTOSKRNL.DBG.

Tagged words: 23796, of which 6727 (28%) are outside any known function. Instruction classes 1, 2, 4, 5, 6 (the ones that matter for patching): 1468 hits, 0 outside any known function.

| class | count | functions | outside known functions | in delay slot |
|---|---|---|---|---|
| 1  LL/SC/LLD/SCD | 439 | 108 | 0 | 145 |
| 2  DMULT/DMULTU/DDIV/DDIVU | 5 | 5 | 0 | 0 |
| 3  other 64-bit integer ops | 7259 | 463 | 868 | 617 |
| 4a COP1 moves/control (MFC1 MTC1 CFC1 CTC1 DMFC1 DMTC1) | 33 | 16 | 0 | 0 |
| 4b COP1 loads/stores (LWC1 SWC1 LDC1 SDC1) | 184 | 24 | 0 | 14 |
| 4c COP1 arith/compare/convert | 16 | 3 | 0 | 3 |
| 4d COP1 branches (BC1x) | 0 | 0 | 0 | 0 |
| 5  CACHE | 0 | 0 | 0 | 0 |
| 6  COP0 MFC0/MTC0/DMFC0/DMTC0 | 762 | 128 | 0 | 9 |
| 6  TLBR/TLBWI/TLBWR/TLBP/ERET | 29 | 15 | 0 | 0 |
| 6  other COP0 (BC0x) | 0 | 0 | 0 | 0 |
| 9  branch-likely | 9238 | 1700 | 55 | 3 |
| 9  TRAP family | 1047 | 2 | 1042 | 1 |
| 9  SYNC | 1 | 0 | 1 | 0 |
| 9  MOVN/MOVZ | 11 | 1 | 10 | 0 |
| 9  other MIPS IV (PREF, COP1X, MOVCI, COP1 recip/rsqrt/movcc) | 213 | 1 | 212 | 1 |
| 9  COP2 / LWC2 etc. | 12 | 0 | 12 | 2 |
| 9  unknown/reserved encodings | 4552 | 2 | 4527 | 26 |

### NTKRNLMP.EXE

PE image, 268043 code words, 3333 function ranges (2841 from .pdata, 492 from sized symbols), 13214 symbols, symbols from NTKRNLMP.DBG.

Tagged words: 23568, of which 6796 (29%) are outside any known function. Instruction classes 1, 2, 4, 5, 6 (the ones that matter for patching): 1130 hits, 0 outside any known function.

| class | count | functions | outside known functions | in delay slot |
|---|---|---|---|---|
| 1  LL/SC/LLD/SCD | 464 | 126 | 0 | 154 |
| 2  DMULT/DMULTU/DDIV/DDIVU | 5 | 5 | 0 | 0 |
| 3  other 64-bit integer ops | 7291 | 463 | 909 | 621 |
| 4a COP1 moves/control (MFC1 MTC1 CFC1 CTC1 DMFC1 DMTC1) | 33 | 16 | 0 | 0 |
| 4b COP1 loads/stores (LWC1 SWC1 LDC1 SDC1) | 184 | 24 | 0 | 14 |
| 4c COP1 arith/compare/convert | 16 | 3 | 0 | 3 |
| 4d COP1 branches (BC1x) | 0 | 0 | 0 | 0 |
| 5  CACHE | 0 | 0 | 0 | 0 |
| 6  COP0 MFC0/MTC0/DMFC0/DMTC0 | 391 | 72 | 0 | 16 |
| 6  TLBR/TLBWI/TLBWR/TLBP/ERET | 37 | 17 | 0 | 0 |
| 6  other COP0 (BC0x) | 0 | 0 | 0 | 0 |
| 9  branch-likely | 9277 | 1720 | 63 | 3 |
| 9  TRAP family | 1000 | 2 | 990 | 1 |
| 9  SYNC | 1 | 0 | 1 | 0 |
| 9  MOVN/MOVZ | 12 | 0 | 12 | 0 |
| 9  other MIPS IV (PREF, COP1X, MOVCI, COP1 recip/rsqrt/movcc) | 213 | 0 | 213 | 1 |
| 9  COP2 / LWC2 etc. | 12 | 0 | 12 | 2 |
| 9  unknown/reserved encodings | 4637 | 2 | 4596 | 30 |

### HALFXS.DLL

PE image, 7694 code words, 127 function ranges (79 from .pdata, 48 from sized symbols), 581 symbols, symbols from halfxs.dbg.

Tagged words: 868, of which 169 (19%) are outside any known function. Instruction classes 1, 2, 4, 5, 6 (the ones that matter for patching): 91 hits, 0 outside any known function.

| class | count | functions | outside known functions | in delay slot |
|---|---|---|---|---|
| 1  LL/SC/LLD/SCD | 0 | 0 | 0 | 0 |
| 2  DMULT/DMULTU/DDIV/DDIVU | 0 | 0 | 0 | 0 |
| 3  other 64-bit integer ops | 244 | 8 | 35 | 8 |
| 4a COP1 moves/control (MFC1 MTC1 CFC1 CTC1 DMFC1 DMTC1) | 1 | 1 | 0 | 0 |
| 4b COP1 loads/stores (LWC1 SWC1 LDC1 SDC1) | 8 | 1 | 0 | 4 |
| 4c COP1 arith/compare/convert | 0 | 0 | 0 | 0 |
| 4d COP1 branches (BC1x) | 0 | 0 | 0 | 0 |
| 5  CACHE | 14 | 8 | 0 | 0 |
| 6  COP0 MFC0/MTC0/DMFC0/DMTC0 | 63 | 12 | 0 | 0 |
| 6  TLBR/TLBWI/TLBWR/TLBP/ERET | 5 | 5 | 0 | 0 |
| 6  other COP0 (BC0x) | 0 | 0 | 0 | 0 |
| 9  branch-likely | 190 | 52 | 1 | 0 |
| 9  TRAP family | 34 | 1 | 21 | 0 |
| 9  SYNC | 1 | 1 | 0 | 0 |
| 9  MOVN/MOVZ | 5 | 0 | 5 | 0 |
| 9  other MIPS IV (PREF, COP1X, MOVCI, COP1 recip/rsqrt/movcc) | 12 | 1 | 2 | 3 |
| 9  COP2 / LWC2 etc. | 6 | 1 | 1 | 1 |
| 9  unknown/reserved encodings | 285 | 1 | 104 | 2 |

### HALACR.DLL

PE image, 7838 code words, 129 function ranges (82 from .pdata, 47 from sized symbols), 552 symbols, symbols from halacr.dbg.

Tagged words: 795, of which 156 (20%) are outside any known function. Instruction classes 1, 2, 4, 5, 6 (the ones that matter for patching): 90 hits, 0 outside any known function.

| class | count | functions | outside known functions | in delay slot |
|---|---|---|---|---|
| 1  LL/SC/LLD/SCD | 0 | 0 | 0 | 0 |
| 2  DMULT/DMULTU/DDIV/DDIVU | 0 | 0 | 0 | 0 |
| 3  other 64-bit integer ops | 229 | 7 | 35 | 5 |
| 4a COP1 moves/control (MFC1 MTC1 CFC1 CTC1 DMFC1 DMTC1) | 1 | 1 | 0 | 0 |
| 4b COP1 loads/stores (LWC1 SWC1 LDC1 SDC1) | 8 | 1 | 0 | 4 |
| 4c COP1 arith/compare/convert | 0 | 0 | 0 | 0 |
| 4d COP1 branches (BC1x) | 0 | 0 | 0 | 0 |
| 5  CACHE | 14 | 8 | 0 | 0 |
| 6  COP0 MFC0/MTC0/DMFC0/DMTC0 | 62 | 11 | 0 | 0 |
| 6  TLBR/TLBWI/TLBWR/TLBP/ERET | 5 | 5 | 0 | 0 |
| 6  other COP0 (BC0x) | 0 | 0 | 0 | 0 |
| 9  branch-likely | 184 | 49 | 0 | 0 |
| 9  TRAP family | 38 | 1 | 21 | 0 |
| 9  SYNC | 1 | 1 | 0 | 0 |
| 9  MOVN/MOVZ | 5 | 0 | 5 | 0 |
| 9  other MIPS IV (PREF, COP1X, MOVCI, COP1 recip/rsqrt/movcc) | 5 | 1 | 2 | 1 |
| 9  COP2 / LWC2 etc. | 6 | 1 | 0 | 1 |
| 9  unknown/reserved encodings | 237 | 1 | 93 | 3 |

### HALR94A.DLL

PE image, 24199 code words, 417 function ranges (315 from .pdata, 102 from sized symbols), 1815 symbols, symbols from halr94a.dbg.

Tagged words: 1909, of which 788 (41%) are outside any known function. Instruction classes 1, 2, 4, 5, 6 (the ones that matter for patching): 158 hits, 0 outside any known function.

| class | count | functions | outside known functions | in delay slot |
|---|---|---|---|---|
| 1  LL/SC/LLD/SCD | 0 | 0 | 0 | 0 |
| 2  DMULT/DMULTU/DDIV/DDIVU | 2 | 2 | 0 | 0 |
| 3  other 64-bit integer ops | 684 | 24 | 325 | 37 |
| 4a COP1 moves/control (MFC1 MTC1 CFC1 CTC1 DMFC1 DMTC1) | 1 | 1 | 0 | 0 |
| 4b COP1 loads/stores (LWC1 SWC1 LDC1 SDC1) | 34 | 5 | 0 | 2 |
| 4c COP1 arith/compare/convert | 0 | 0 | 0 | 0 |
| 4d COP1 branches (BC1x) | 0 | 0 | 0 | 0 |
| 5  CACHE | 12 | 7 | 0 | 0 |
| 6  COP0 MFC0/MTC0/DMFC0/DMTC0 | 96 | 13 | 0 | 0 |
| 6  TLBR/TLBWI/TLBWR/TLBP/ERET | 13 | 6 | 0 | 0 |
| 6  other COP0 (BC0x) | 0 | 0 | 0 | 0 |
| 9  branch-likely | 579 | 159 | 21 | 1 |
| 9  TRAP family | 49 | 1 | 46 | 0 |
| 9  SYNC | 4 | 3 | 0 | 0 |
| 9  MOVN/MOVZ | 9 | 1 | 8 | 1 |
| 9  other MIPS IV (PREF, COP1X, MOVCI, COP1 recip/rsqrt/movcc) | 16 | 1 | 15 | 3 |
| 9  COP2 / LWC2 etc. | 7 | 1 | 4 | 0 |
| 9  unknown/reserved encodings | 403 | 1 | 369 | 8 |

### osloader.exe

raw COFF image, 29312 code words, 354 function ranges (0 from .pdata, 354 from sized symbols), 1741 symbols.

Tagged words: 2250, of which 6 (0%) are outside any known function. Instruction classes 1, 2, 4, 5, 6 (the ones that matter for patching): 17 hits, 0 outside any known function.

| class | count | functions | outside known functions | in delay slot |
|---|---|---|---|---|
| 1  LL/SC/LLD/SCD | 0 | 0 | 0 | 0 |
| 2  DMULT/DMULTU/DDIV/DDIVU | 12 | 6 | 0 | 0 |
| 3  other 64-bit integer ops | 602 | 44 | 6 | 61 |
| 4a COP1 moves/control (MFC1 MTC1 CFC1 CTC1 DMFC1 DMTC1) | 1 | 1 | 0 | 0 |
| 4b COP1 loads/stores (LWC1 SWC1 LDC1 SDC1) | 2 | 1 | 0 | 0 |
| 4c COP1 arith/compare/convert | 1 | 1 | 0 | 0 |
| 4d COP1 branches (BC1x) | 0 | 0 | 0 | 0 |
| 5  CACHE | 0 | 0 | 0 | 0 |
| 6  COP0 MFC0/MTC0/DMFC0/DMTC0 | 1 | 1 | 0 | 0 |
| 6  TLBR/TLBWI/TLBWR/TLBP/ERET | 0 | 0 | 0 | 0 |
| 6  other COP0 (BC0x) | 0 | 0 | 0 | 0 |
| 9  branch-likely | 1295 | 238 | 0 | 0 |
| 9  TRAP family | 61 | 11 | 0 | 0 |
| 9  SYNC | 0 | 0 | 0 | 0 |
| 9  MOVN/MOVZ | 1 | 1 | 0 | 1 |
| 9  other MIPS IV (PREF, COP1X, MOVCI, COP1 recip/rsqrt/movcc) | 9 | 5 | 0 | 0 |
| 9  COP2 / LWC2 etc. | 0 | 0 | 0 | 0 |
| 9  unknown/reserved encodings | 265 | 23 | 0 | 3 |

### SETUPLDR.

raw COFF image, 28032 code words, 340 function ranges (0 from .pdata, 340 from sized symbols), 1648 symbols.

Tagged words: 2693, of which 3 (0%) are outside any known function. Instruction classes 1, 2, 4, 5, 6 (the ones that matter for patching): 16 hits, 0 outside any known function.

| class | count | functions | outside known functions | in delay slot |
|---|---|---|---|---|
| 1  LL/SC/LLD/SCD | 0 | 0 | 0 | 0 |
| 2  DMULT/DMULTU/DDIV/DDIVU | 11 | 5 | 0 | 0 |
| 3  other 64-bit integer ops | 858 | 62 | 1 | 69 |
| 4a COP1 moves/control (MFC1 MTC1 CFC1 CTC1 DMFC1 DMTC1) | 1 | 1 | 0 | 0 |
| 4b COP1 loads/stores (LWC1 SWC1 LDC1 SDC1) | 2 | 1 | 0 | 0 |
| 4c COP1 arith/compare/convert | 1 | 1 | 0 | 0 |
| 4d COP1 branches (BC1x) | 0 | 0 | 0 | 0 |
| 5  CACHE | 0 | 0 | 0 | 0 |
| 6  COP0 MFC0/MTC0/DMFC0/DMTC0 | 1 | 1 | 0 | 0 |
| 6  TLBR/TLBWI/TLBWR/TLBP/ERET | 0 | 0 | 0 | 0 |
| 6  other COP0 (BC0x) | 0 | 0 | 0 | 0 |
| 9  branch-likely | 1177 | 227 | 0 | 2 |
| 9  TRAP family | 45 | 11 | 1 | 0 |
| 9  SYNC | 0 | 0 | 0 | 0 |
| 9  MOVN/MOVZ | 0 | 0 | 0 | 0 |
| 9  other MIPS IV (PREF, COP1X, MOVCI, COP1 recip/rsqrt/movcc) | 9 | 7 | 0 | 1 |
| 9  COP2 / LWC2 etc. | 7 | 5 | 0 | 0 |
| 9  unknown/reserved encodings | 581 | 41 | 1 | 5 |

### ARCINST.EXE

raw COFF image, 11008 code words, 210 function ranges (0 from .pdata, 210 from sized symbols), 944 symbols.

Tagged words: 911, of which 0 (0%) are outside any known function. Instruction classes 1, 2, 4, 5, 6 (the ones that matter for patching): 19 hits, 0 outside any known function.

| class | count | functions | outside known functions | in delay slot |
|---|---|---|---|---|
| 1  LL/SC/LLD/SCD | 0 | 0 | 0 | 0 |
| 2  DMULT/DMULTU/DDIV/DDIVU | 17 | 10 | 0 | 0 |
| 3  other 64-bit integer ops | 493 | 37 | 0 | 47 |
| 4a COP1 moves/control (MFC1 MTC1 CFC1 CTC1 DMFC1 DMTC1) | 0 | 0 | 0 | 0 |
| 4b COP1 loads/stores (LWC1 SWC1 LDC1 SDC1) | 2 | 1 | 0 | 0 |
| 4c COP1 arith/compare/convert | 0 | 0 | 0 | 0 |
| 4d COP1 branches (BC1x) | 0 | 0 | 0 | 0 |
| 5  CACHE | 0 | 0 | 0 | 0 |
| 6  COP0 MFC0/MTC0/DMFC0/DMTC0 | 0 | 0 | 0 | 0 |
| 6  TLBR/TLBWI/TLBWR/TLBP/ERET | 0 | 0 | 0 | 0 |
| 6  other COP0 (BC0x) | 0 | 0 | 0 | 0 |
| 9  branch-likely | 399 | 119 | 0 | 0 |
| 9  TRAP family | 0 | 0 | 0 | 0 |
| 9  SYNC | 0 | 0 | 0 | 0 |
| 9  MOVN/MOVZ | 0 | 0 | 0 | 0 |
| 9  other MIPS IV (PREF, COP1X, MOVCI, COP1 recip/rsqrt/movcc) | 0 | 0 | 0 | 0 |
| 9  COP2 / LWC2 etc. | 0 | 0 | 0 | 0 |
| 9  unknown/reserved encodings | 0 | 0 | 0 | 0 |

## Decoder validation

The decoder was compared word by word with `mips64r5900el-ps2-elf-objdump -D -b binary -m mips:4000 -EL -M no-aliases` (Docker image ps2dev/ps2dev:v2.0.0) on every code word of all 8 binaries (`tools/ntscan/validate.py`). `-m mips:isa3` is refused by this objdump; `mips:4000` (R4000, MIPS III) works. Compared: mnemonic for every word, plus the COP0 register number of MFC0/MTC0/DMFC0/DMTC0 and the op field of CACHE. Operands of other instructions are not compared. All-zero words are skipped.

Result: no mismatch on any instruction the R4000 knows. The remaining differences are only these cases:
- MIPS IV encodings (MOVZ, MOVCI, COP1X, MADD/MSUB.fmt, PREFX): objdump `mips:4000` prints `.word`; the decoder names them and tags them MIPS4/MOVNZ.
- COP2 words: objdump `.word`, decoder `cop2`.
- JALX (opcode 29), generic `c0`/`c1` words: objdump decodes them as MIPS16 or generic coprocessor; the decoder calls them unknown. They are data (strings, tables) in every case checked.
- Almost all of these are outside known functions. The few inside known functions are literal strings placed inside a function range (for example MiReorderTree+0x298 in NTOSKRNL, INIT-section literals in the HALs).

The same words were also run through `-m mips:5900` (the R5900 view). It prints `.word` for LL, SC, LLD, SCD, LDC1, SDC1, DMULT/DDIV family, COP1 double (`.d`) operations, DMFC0/DMTC0, DMFC1/DMTC1 and others, which agrees with the classes reported here.
