# Silent floating-point differences between the R4000 and the R5900

Stock NT 4.0 MIPS code is R4000 code. Most of its floating point is double precision. The R5900
has no double precision: every D-format instruction, LDC1/SDC1 and DMFC1/DMTC1 gives Reserved
Instruction, and r59emu (`emu/`) emulates it with SoftFloat (IEEE, correct). This document is about
the other group: **words that the R5900 runs without a trap, but with another result**. r59emu
never sees them. One trapping case was found on the way and is handled the same way: 64-bit FP
moves with an odd register, which r59emu refused until 2026-12-27.

Checked in PCSX2 (`tools/fpscan/test/`). "Evidence" says where each hardware fact comes from.

Tools: `tools/fpscan/` (scanner, correction passes; see the tool headers), results
`docs/fpscan/fpscan-report.md`. The correction is the read filter in ps2disk (`docs/clean-port.md` section 6):
no file is changed.

## The table

Encodings: COP1 = opcode 0x11 (word `0x44000000 | fmt << 21 | ft << 16 | fs << 11 | fd << 6 | fn`).
fmt S = 16, D = 17, W = 20, L = 21. "Traps" = what the R5900 does with Status.CU1 = 1 (NT's mode).

| Instruction (mask / match) | R4000 meaning | R5900 behaviour | Traps | Evidence | Severity for NT |
|---|---|---|---|---|---|
| SQRT.S, `ffe0003f / 46000004`, ft = 0, fs != 0 | fd = sqrt(fs) | fd = sqrt(**ft**) = sqrt($f0); fs is ignored. sqrt of a negative = sqrt(\|x\|) | no | EE Core Instruction Set manual (SQRT.S fd, ft); PCSX2 `FPU.cpp` SQRT_S reads `_Ft_`; binutils `objdump -m mips:5900` decodes 0x460c0004 as `sqrt.s $f0,$f12`; Quake on the console (slow walking) and in PCSX2 (FPT probe); win32k `xSqrt` (Excel, fonttest) in PCSX2 | **High**: wrong value every time. win32k text metrics, msvcrt `sqrtf`/`asinf` |
| SQRT.S with fs = ft = 0 | sqrt($f0) | the same | no | same | none |
| CVT.W.S, `ffff003f / 46000024` | fd = (int) fs, rounded by FCSR.RM (NT default RN) | always toward zero (2.7 -> 2, -2.7 -> -2) for any RM; out of range clamps to 0x7fffffff / 0x80000000 (PCSX2; not measured) | no | console cp0probe3 34b (cvt.w.s 2.5, -2.5, 2.7, -2.7 = 2, -2, 2, -2 with RM 0..3); PCSX2 CVT_W (C cast) | **Medium**: only where the code expects RN (or RP/RM). Where the code first sets RZ (MIPS I truncation sequence) the result is right |
| CVT.W.D / CVT.L.D after a CTC1 that sets RZ, RP or RM | convert with that RM | traps; r59emu converts with **RN**: it keeps its own FCSR per CPU (`st->fcr31`), and CTC1 does not trap, so the RM that the code wrote never reaches it | yes | `emu/README.md` "Gap"; console 34a: the R5900 FCR31 keeps no RM bits | **Medium**: `fmod` (7.5 mod 2 = -0.5), `(unsigned)` conversions in OLE, MFC, calc, IE |
| DMFC1/DMTC1 (and LDC1/SDC1) with an **odd** FP register | with FR = 0 the R4000 moves the even/odd pair (bit 0 of the register number is not used): `dmfc1 t9,$f3` reads $f2:$f3 | Reserved Instruction (all 64-bit COP1 moves trap); r59emu refuses an odd register (NOTMINE), so NT raises **illegal instruction** | yes | msvcrt `fmodf`, `fmod`, `cosh` and calc read/write doubles this way and work on R4000 machines; the code after each one uses the whole 64-bit value (`dsra32` of the exponent); found in PCSX2: fpcheck `fmodf` gave "not emulated (to NT) 77714388/44391800" and an application error. Since 2026-12-27 r59emu emulates them (pair = register & ~1) | **High** where used: the program dies (msvcrt `fmodf` on every call; `fmod` and `cosh` on some paths) |
| ADDU on a 64-bit double pattern (`dmfc1 t0; ...; addu t0,t0,t2; dmtc1 t0`) | operands that are not sign-extended 32-bit values: undefined in the MIPS III manual. **Guess**: the R4000 gives the full 64-bit sum (else `exp(1)` of the stock msvcrt.dll and Calculator's `cosh` would be broken on every R4000; the older `exp` in msvcrt20 and crtdll adds only the high word: `mfc1 $f1; addu; mtc1`) | sign-extends the 32-bit sum: the high word of the double is lost | no | EE manual; PCSX2: `exp(1)` = ffffffff_8b145769 (right: 4005bf0a_8b145769), `cosh(1)` = NaN. Not measured on the console | **High** where used: `exp`, `cosh` of msvcrt.dll, calc, ss3dfo |
| ADD/SUB/MUL/DIV.S, fn 0-3 | IEEE single, RN | rounds toward zero; no Inf/NaN (results clamp to +-0x7fffffff, exponent 255 is a number); denormals are zero; x/0 = +-max | no | console 34b (1 + 0.75 ulp truncated), 34c (1/0 = 7fffffff, max*max = 7fffffff, min*min = 0); PCSX2 FPU.cpp; Quake FPT table `apps/quake/test/fpt-reference.txt` | **Low**: last-bit differences; only overflow/NaN cases change much (stock code rarely makes them) |
| ABS/MOV/NEG.S, fn 5-7 | IEEE (ABS/NEG signal on a signaling NaN) | bit operations | no | PCSX2 | none |
| C.F/C.EQ/C.OLT/C.OLE.S, fn 48/50/52/54 | ordered compares | R5900 C.F, C.EQ, C.LT, C.LE; the same results (the R5900 has no NaN) | no | EE manual; binutils mips:5900 decodes fn 52 as `c.lt.s` | none (NaN inputs only) |
| other C.cond.S (fn 49, 51, 53, 55-63, e.g. C.LT.S = 60, C.LE.S = 62) | compare (some signal on NaN) | **assumed** Reserved Instruction; r59emu emulates (IEEE, reads the R5900 registers) | yes (not measured) | binutils mips:5900 has no decode for fn 60; console r59emu run: other S-format holes (ROUND/CEIL/FLOOR.W.S, TRUNC.W.S) give RI. **Not measured on the console for C.cond.S** | none if they trap; if one did not trap, the C bit would not change (a wrong branch) |
| ROUND/TRUNC/CEIL/FLOOR.W.S, CVT.D.S, CVT.L.S | convert | Reserved Instruction (measured for all four .W.S and CVT.D.S) | yes | console cp0probe 11, r59emu console run (`fpu-s` group) | none (emulated) |
| CVT.S.W (fmt W, fn 32) | int -> single, RN | native; rounding of values above 2^24 not measured (PCSX2: host RN) | no | console 34c: 16777217 -> 0x4b800000 (RN and RZ agree there) | Low |
| CFC1 $31 | R4000 FCSR | R5900 FCR31: bits 0 and 24 read 1 (RM reads "RZ"), writable 0x0183c079: flags U/O/Z/V at bits 3-6 (the R4000 places), no inexact flag, no enables, cause bits at 14-17 (U, O, D, I: other places than the R4000) | no | console 34a, 34c, 34d | Low: code that reads RM back gets RZ; code that tests flags after an **emulated** op saw nothing until r59emu got `hwflags` (see below) |
| CTC1 $31 | sets RM, enables, flags | RM and enable bits are dropped; flags kept; no FP exception ever | no | console 34a, 34d, 34e | Medium: the source of the D_CVT_RM rows |
| CFC1 $0 (FIR) | 0x0500... | 0x2e40 (console), 0x2e00 (PCSX2) | no | console 34a | none (0 sites in NT) |
| RSQRT.S, ADDA/SUBA/MULA/MADD/MSUB(A).S, MAX/MIN.S | reserved (RI) | R5900 instructions | no | EE manual, PCSX2 table | none: 0 sites in NT |
| MULT/MULTU with rd != 0 | rd must be 0 | R5900 also writes LO to rd | no | EE manual (3-operand MULT) | none: 0 sites in NT |
| opcodes 0x1c (MMI), 0x1e (LQ), 0x1f (SQ), 0x33 (PREF), 0x13 (COP1X) | reserved / MIPS IV | R5900 instructions | no | EE manual | none: 0 sites in NT functions |

Other R5900 differences are not silent for NT or are already handled: LL/SC/LLD/SCD, DMULT/DDIV
(RI, emulated), all COP0/TLB/CACHE/SYNC differences (HAL and kernel patch groups), the short-loop
erratum (Config.BPE = 0), 64-bit integer ops in user mode (`R59EMU_OPT_USER64`).

## Scan results

`python3 tools/fpscan/fpscan.py expand ISO DIR`, `scan DIR -o JSON`, `report JSON... -o MD`.
The scanner walks every MIPS PE file of /MIPS (cabinets expanded). Code = the .pdata function
ranges, plus leaf code outside .pdata: MIPS NT leaf routines often have no .pdata entry (win32k
`xSqrt` is `jr ra; sqrt.s` with none). Outside .pdata a run of words counts as code only if every
word is a valid R4000 instruction and it ends in `jr`; a site there is patched only if the run
starts at a known entry (call target, export or relocated address). Names come from the CD's
`\SUPPORT\DEBUG\MIPS\SYMBOLS` .DBG files (COFF symbols) or the exports. The rounding mode in force
at each convert comes from a data flow over the function's branches (`fpclass.rm_track`).

| | Workstation CD |
|---|---:|
| MIPS PE files | 909 |
| functions (.pdata) | 197,540 |
| SQRT.S, R4000 form | 9 in 5 files |
| CVT.W.S | 37 in 11 files: 14 under RN, 4 under the caller's mode, 19 under RZ |
| D convert after a CTC1 RZ (none after RP/RM) | 37 in 14 files |
| single arithmetic (ADD/SUB/MUL/DIV.S) | 13,736 in 58 files |
| single compares native / trapped | 538 / 1,753 |
| D-format ops (trapped) | 16,211 in 160 files |
| CTC1 $31 | 849 in 32 files |
| DMFC1/DMTC1 with an odd register | 6 in 2 files (msvcrt, calc) |
| ADDU on a double pattern that goes to DMTC1 (all in `exp`) | 6 in 3 files (msvcrt, calc, ss3dfo) |
| D-format ops with an odd register | 0 |
| MULT rd != 0, R5900-only opcodes | 0 |

Single-precision arithmetic is concentrated in: `opengl32.dll` (8,241 words: the software
renderer), `mga.dll` (Matrox display driver, not used on the PS2), `glu32.dll`, `win32k.sys` (457),
`pinball.exe` (580), the OpenGL screen savers (`ss3dfo`, `sspipes`, `sstext3d`, `ssmaze`,
`ssflwbox`), `msvcrt*.dll` (float math functions), `mf3216.dll`, `gdi32.dll` (131), `perfmon.exe`,
`ir32_32.dll` (Indeo codec). `ntoskrnl.exe` has no single arithmetic, no SQRT.S/CVT.W.S (only FP
context save/restore and 9 CTC1): **the kernel is not changed**. The HALs on the CD are replaced by
ours. Every other system DLL (kernel32, user32, ntdll, advapi32, winsrv, csrss...) has no single
arithmetic; ntdll has double math functions (trapped and emulated).

Office CDs (Excel 5.0, Word 6.0 for NT MIPS, not part of NT; scanned the same way, not corrected):
no R4000-form SQRT.S; Excel has 1 CVT.W.S (ANALYS32.XLL, under RZ: right) and 99 D converts after a
CTC1 RZ (EXCEL.EXE 4, ANALYS32.XLL 95: the Analysis ToolPak); Word has 24 (WINWORD.EXE 4,
converters 20). Single arithmetic: 7 words (Excel), 139 (Word). These D converts round to nearest.

## What is corrected

`tools/fpscan/fppatch.py`, five passes. Each rewrite gives the R4000 result (rule in the
right column), and the new word is one instruction of the same size: no code moves.

| Pass | Rewrite | Why it is exact |
|---|---|---|
| sqrt | SQRT.S fd, fs (ft = 0) -> fs moved into ft, fs = 0 | the R5900 reads ft |
| cvt | CVT.W.S where the mode in force is RN or the caller's (NT default RN) -> ROUND.W.S; RP -> CEIL.W.S; RM -> FLOOR.W.S; RZ -> no change | the new forms trap (measured) and r59emu rounds as named; RZ = the R5900's truncation |
| dcvt | CVT.W.D / CVT.L.D where the code set RZ, RP or RM -> TRUNC/CEIL/FLOOR.W/L.D | both forms trap; the new one does not depend on the FCSR that r59emu cannot see |
| odd | DMFC1/DMTC1 (LDC1/SDC1) with an odd register -> the even register | the R4000 does not use bit 0 of the register number in these moves (FR = 0); r59emu emulates the even form |
| add64 | ADDU/SUBU whose operand comes from DMFC1 or DSLL32 and whose result goes to DMTC1, all inside one basic block (no call, branch or branch target between them) -> DADDU/DSUBU | the result is the mathematically right double (checked: exp, cosh); see the "guess" in the table |

A site is refused if the mode is not known, if the word has a base relocation, or if it is in
code outside .pdata that does not start at a known entry (none of these happened).
The PE CheckSum is corrected too (checked with the osloader algorithm).

Corrected words (76 words in 17 files, without the checksums):

| File | sqrt | cvt | dcvt | odd | add64 | Functions |
|---|---:|---:|---:|---:|---:|---|
| win32k.sys | 1 | 1 | | | | xSqrt, bFToLRound (world transforms, wide lines, font widths) |
| gdi32.dll | | 1 | | | | bFToLRound (bCvtPts1) |
| msvcrt.dll | 2 | 4 | 2 | 3 | 2 | sqrtf, asinf; cosf, sinf, tanf, expf; fmod, fmodf; cosh, fmod, fmodf; exp |
| msvcrt20.dll (+ 2 copies in INETSRV) | 2 | 4 | 1 | | | same, without the odd moves |
| crtdll.dll | | | 1 | | | fmod |
| oleaut32.dll | | | 7 | | | the helper after VarUI4FromStr (used by VarUI4FromR8, ...) and other `(unsigned)double` places |
| olepro32.dll | | | 4 | | | unsigned conversions |
| mfc40.dll, mfc40u.dll | | | 4 each | | | unsigned conversions (no symbols) |
| ir32_32.dll | | | 2 | | | Indeo codec |
| calc.exe | | | 2 | 3 | 2 | fmod, fmodf, cosh, exp (static CRT) |
| ss3dfo.scr | | | | | 2 | exp (static CRT; 3D Flying Objects) |
| iexplore.exe | | | 2 | | | Mod |
| winnt32.exe | | | 2 | | | StatGaugeProc (setup only) |
| INETSRV\ODBC\sqlsrv32.dll | | | 4 | | | SQLDescribeParam |

## Not corrected, and why

- **CVT.W.S under RZ (19 sites on the Workstation CD)**: already right on the R5900.
- **Single-precision arithmetic rounding**: there is no one-word form that rounds to nearest. The
  differences are in the last bit. Where it could show: OpenGL (the screen savers, any GL app:
  coordinates and colours with errors of 1 in 2^24, not visible), Pinball physics (single floats in
  its own code: drift is possible in theory over long play, nothing seen), win32k/gdi32 font and
  transform code (results are rounded to integer pixels after a few operations; a value at exactly
  x.5 can move by one pixel). Overflow, Inf and NaN handling differs much more, but stock NT code
  does not make Inf/NaN in normal use.
- **CVT.W.S under RZ that is followed by a flag test** (`(unsigned)float`, ir32_32 and mfc40/mfc40u,
  12 sites in all): the native CVT.W.S sets no flag on overflow (PCSX2; not measured), so a float in
  [2^31, 2^32) gives 0x7fffffff. TRUNC.W.S would be right with the new r59emu, but a trap in the
  Indeo codec costs time and such values are not expected there: left.
- **RM for emulated D arithmetic** (ADD.D etc. after a CTC1 that sets RZ/RP/RM): r59emu uses RN;
  last-bit differences only (the converts are handled by the dcvt pass).

## Changes in r59emu (firmware, 2026-12-27)

Both are in `emu/r59fpu.c`, host tests in `emu/tests` (2,565,442 checks, 0 failures). The words
corrected by the filter do not need them; other programs do.

1. **FCSR flags after an emulated op.** The MS compiler's `(unsigned)double` sequence is: CTC1 RZ,
   CVT.W.D (now TRUNC.W.D), CFC1, `andi 0x78`; if a flag is set, subtract 2^31 and convert again.
   The test is in 40 places on the Workstation CD, 98 in Excel 5.0 (94 of them
   in the Analysis ToolPak). r59emu kept the flags only in its own `st->fcr31`, so a value in
   [2^31, 2^32) gave 0x7fffffff (oleaut32 `VarUI4FromR8(3000000000)`). Now, in hardware-register
   mode, r59emu ORs U/O/Z/V into the hardware FCR31 (bits 3-6: writable on the console, the same
   meaning on both CPUs). The inexact flag and the cause bits have no place there. `pow` in
   msvcrt, ntdll, calc... reads two cause bits (0x4000, 0x2000) after a scaling step for tiny
   results: it does not see them (at most a missing ERANGE).
2. **Odd register in DMFC1/DMTC1/LDC1/SDC1**: r59emu uses the pair (register & ~1), as the R4000
   does with FR = 0. The six words of the CD are corrected too.

### A "strict FP" mode (recommendation only)

Idea: run user threads with Status.CU1 = 0, so every COP1 instruction traps and r59emu does all
user FP with SoftFloat (IEEE single too, the R4000 FCSR with RM and flags, CTC1/CFC1 included).

- The R5900 allows it: measured on the console, ADD.S with CU1 = 0 gives Coprocessor Unusable
  (CE = 1) and ADD.D gives RI; r59emu accepts both and its memory mode has host tests for all of
  COP1 (MFC1, LWC1, BC1x as a trapped branch with its delay slot...). Which code MFC1, LWC1, BC1T,
  CFC1 give with CU1 = 0 is not measured (the core accepts both).
- What NT expects (`docs/kernel-analysis.md` Q3, Q8): no lazy FP switch; CU1 is set in every
  kernel and user PSR; a CpU is an illegal instruction for NT. The FP registers are saved and
  restored by the kernel (SwapContext, exception and callback paths, LDC1/SDC1, already emulated);
  FCR31 is saved in `TrapFrame->Fsr` and set to 0 at thread start (KiThreadStartup: so a thread
  starts in RN, which is what the cvt pass assumes). Clearing CU1 in the user PSR is 4 kernel
  words (`lui at,0x0001` instead of `0x2001`, Q3).
- Design that fits NT: keep the hardware FP registers as the storage (the r59emu stub sets CU1 for
  itself while it emulates; the user's saved Status keeps CU1 = 0), so NT's own save/restore keeps
  the registers per thread as today. The R4000 FCSR (RM, enables, flags) needs a per-thread home
  that native code cannot touch: optional kernel patch group F (23 words, in the data files, off by
  default) already moves NT's FCR31 save/restore to a virtual register (PCR+0xff4); r59emu would
  use that word instead of `st->fcr31`, and a trapped user CTC1/CFC1 would read and write it.
- Cost: every user FP instruction becomes a trap of about 750 cycles (ADD.D measured 746 cycles on
  the console). Estimate (not measured): Quake, all single precision, would drop from about 31 fps to
  far below 1 fps; the OpenGL screen savers likewise. Excel (mostly double, already trapped) would
  change little.
- Verdict: not worth it as the default for stock NT. The silent cases that matter are the few
  patched words; arithmetic rounding is last-bit only. Useful only as a per-process switch (an
  image flag or a registry list), for example to compare a program's results with the R4000.
- The smaller part of the same design is done: r59emu writes the flags into the hardware FCR31.
