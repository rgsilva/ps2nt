# fpscan results

Made by `tools/fpscan/fpscan.py report`. Counts are words inside .pdata function
ranges, plus leaf code outside .pdata (`gap_chunks`), of every MIPS PE file in /MIPS of the
CD (expanded). Classes and meaning: docs/fp-differences.md.

## Workstation CD (NTWKS40A)

909 MIPS PE files, 197540 functions (.pdata), 14487200 words in them, 721358 words of leaf code outside .pdata (code sections: 16477416 words).

| class | words | files | traps | meaning |
|---|---:|---:|---|---|
| SQRT_R4K | 9 | 5 | no | sqrt.s fd,fs with fs != 0 (R4000 form): R5900 takes sqrt of ft = $f0 |
| SQRT_F0 | 2 | 2 | no | sqrt.s fd,$f0: same result on both CPUs |
| CVTWS | 37 | 11 | no | cvt.w.s: R4000 rounds by FCSR.RM, R5900 truncates |
| CVTSW | 3293 | 38 | no | cvt.s.w: native (R5900 truncates above 2^24) |
| S_ARITH | 13736 | 58 | no | add/sub/mul/div.s: native, R5900 rounding toward zero, no Inf/NaN/denormals |
| S_BIT | 1479 | 28 | no | abs/mov/neg.s: native, same bits |
| S_CMPN | 538 | 31 | no | c.f/c.eq/c.olt/c.ole.s: native (R5900 C.F/EQ/LT/LE), no NaN on the R5900 |
| S_CMPT | 1753 | 38 | yes | other c.cond.s: traps, emulated IEEE |
| S_TRAP | 3818 | 53 | yes | round/trunc/ceil/floor.w.s, cvt.d.s, cvt.l.s, *.l.s: trap, emulated |
| D_OPS | 16211 | 160 | yes | D/L-format ops, cvt.d.w: trap, emulated (SoftFloat) |
| FCSR_RD | 549 | 32 | no | cfc1 $31: R5900 layout (RM reads 1, no enables, other flag bits) |
| FCSR_WR | 849 | 32 | no | ctc1 $31: R5900 keeps 0x0183c079; RM and enables are lost |
| C1_MOVE | 13271 | 76 | no | mfc1/mtc1 |
| C1_LS | 29324 | 60 | no | lwc1/swc1 |
| C1_LSD | 17413 | 188 | yes | ldc1/sdc1/dmfc1/dmtc1: trap, emulated |
| ODD64 | 6 | 2 | yes | dmfc1/dmtc1/ldc1/sdc1 with an odd register: R4000 (FR=0) uses the pair; r59emu refuses (RI) |
| ADD64 | 6 | 3 | no | addu/subu on a 64-bit double pattern that goes to dmtc1: the R5900 keeps only the sign-extended low word |
| C1_BR | 4458 | 155 | no | bc1f/bc1t(l) |
| D_CVT_RM | 37 | 14 | yes | D-format convert after a ctc1 that sets RM (emulated with RN) |

### Files with single-precision arithmetic, sqrt.s, cvt.w.s or ctc1

| file | S arith | S cmp (native/trap) | sqrt.s R4000 form | cvt.w.s | cvt.s.w | ctc1 $31 | D ops | names |
|---|---:|---:|---:|---:|---:|---:|---:|---|
| opengl32.dll | 8241 | 177/837 | 0 | 0 | 2115 | 0 | 715 | DBG |
| mga.dll | 939 | 12/25 | 0 | 0 | 14 | 0 | 12 | DBG |
| glu32.dll | 874 | 55/264 | 0 | 0 | 150 | 0 | 1482 | DBG |
| win32k.sys | 457 | 88/140 | 1 | 3 | 194 | 8 | 2 | DBG |
| pinball.exe | 580 | 22/139 | 0 | 0 | 70 | 21 | 624 | DBG |
| ss3dfo.scr | 459 | 7/12 | 0 | 0 | 50 | 36 | 997 | DBG |
| sspipes.scr | 414 | 1/31 | 0 | 0 | 116 | 17 | 279 | DBG |
| sstext3d.scr | 334 | 27/54 | 0 | 0 | 49 | 28 | 478 | DBG |
| msvcrt20.dll | 65 | 15/13 | 2 | 5 | 0 | 75 | 1132 | exports |
| INETSRV/msvcrt20.dll | 65 | 15/13 | 2 | 5 | 0 | 75 | 1132 | exports |
| INETSRV/ODBC/msvcrt20.dll | 65 | 15/13 | 2 | 5 | 0 | 75 | 1132 | exports |
| msvcrt.dll | 64 | 17/10 | 2 | 4 | 0 | 67 | 1098 | exports |
| ir32_32.dll | 119 | 1/17 | 0 | 8 | 43 | 22 | 241 | exports |
| mf3216.dll | 155 | 4/8 | 0 | 0 | 52 | 0 | 19 | DBG |
| ssmaze.scr | 151 | 4/21 | 0 | 0 | 42 | 17 | 506 | DBG |
| ssflwbox.scr | 146 | 0/7 | 0 | 0 | 40 | 13 | 138 | DBG |
| gdi32.dll | 131 | 13/10 | 0 | 1 | 66 | 2 | 0 | DBG |
| perfmon.exe | 67 | 2/57 | 0 | 0 | 26 | 0 | 21 | DBG |
| xfilexr.dll | 64 | 0/13 | 0 | 0 | 27 | 0 | 161 | DBG |
| imgthumb.ocx | 58 | 0/0 | 0 | 0 | 57 | 0 | 8 | exports |
| iexplore.exe | 44 | 0/3 | 0 | 0 | 46 | 10 | 119 | DBG |
| pscript.dll | 37 | 3/1 | 0 | 0 | 23 | 0 | 0 | DBG |
| rasdd.dll | 26 | 1/2 | 0 | 0 | 14 | 0 | 0 | DBG |
| imgedit.ocx | 23 | 2/10 | 0 | 0 | 4 | 0 | 2 | exports |
| ftsrch.dll | 22 | 0/0 | 0 | 0 | 2 | 9 | 378 | DBG |
| mfc40.dll | 2 | 6/2 | 0 | 2 | 6 | 20 | 90 | exports |
| mfc40u.dll | 2 | 6/2 | 0 | 2 | 6 | 20 | 90 | exports |
| oleaut32.dll | 11 | 2/3 | 0 | 1 | 10 | 33 | 382 | exports |
| t1instal.dll | 20 | 0/0 | 0 | 0 | 17 | 0 | 31 | DBG |
| wangimg.exe | 19 | 10/5 | 0 | 0 | 13 | 0 | 39 | DBG |
| crtdll.dll | 3 | 1/3 | 0 | 1 | 0 | 71 | 1032 | DBG |
| wordpad.exe | 11 | 0/2 | 0 | 0 | 7 | 0 | 4 | DBG |
| oigfs400.dll | 6 | 0/0 | 0 | 0 | 2 | 0 | 0 | DBG |
| pscrptui.dll | 6 | 0/1 | 0 | 0 | 2 | 0 | 0 | DBG |
| riched20.dll | 5 | 12/6 | 0 | 0 | 4 | 0 | 2 | DBG |
| glmf32.dll | 4 | 0/16 | 0 | 0 | 3 | 0 | 47 | DBG |
| winnt32.exe | 4 | 0/0 | 0 | 0 | 3 | 3 | 6 | DBG |
| comdlg32.dll | 3 | 0/0 | 0 | 0 | 0 | 0 | 0 | DBG |
| grpconv.exe | 3 | 0/0 | 0 | 0 | 0 | 0 | 0 | DBG |
| mmsys.cpl | 3 | 0/0 | 0 | 0 | 0 | 0 | 0 | DBG |
| mplay32.exe | 3 | 0/0 | 0 | 0 | 0 | 0 | 0 | DBG |
| syncui.dll | 3 | 0/0 | 0 | 0 | 0 | 0 | 0 | DBG |
| winhlp32.exe | 3 | 0/0 | 0 | 0 | 0 | 0 | 1 | DBG |
| wmsfr32.dll | 3 | 0/0 | 0 | 0 | 0 | 0 | 1 | DBG |
| INETSRV/convlog.exe | 3 | 0/0 | 0 | 0 | 2 | 0 | 1 | exports |
| INETSRV/infocomm.dll | 3 | 0/0 | 0 | 0 | 2 | 0 | 0 | exports |
| calc.exe | 2 | 3/1 | 0 | 0 | 0 | 57 | 1064 | DBG |
| mfc42.dll | 2 | 7/3 | 0 | 0 | 6 | 0 | 83 | exports |
| mfc42u.dll | 2 | 7/3 | 0 | 0 | 6 | 0 | 83 | exports |
| mlshext.dll | 2 | 0/0 | 0 | 0 | 0 | 0 | 0 | DBG |
| dsound.dll | 1 | 0/0 | 0 | 0 | 0 | 0 | 1 | DBG |
| imgscan.ocx | 1 | 1/1 | 0 | 0 | 0 | 0 | 2 | exports |
| ole32.dll | 1 | 0/0 | 0 | 0 | 0 | 0 | 0 | DBG |
| panmap.dll | 1 | 0/0 | 0 | 0 | 0 | 0 | 0 | DBG |
| plustab.dll | 1 | 0/0 | 0 | 0 | 0 | 0 | 0 | DBG |
| rasmon.exe | 1 | 0/0 | 0 | 0 | 2 | 0 | 1 | DBG |
| sccview.dll | 1 | 0/0 | 0 | 0 | 0 | 0 | 0 | DBG |
| shscrap.dll | 1 | 0/0 | 0 | 0 | 0 | 0 | 0 | DBG |
| digsig.dll | 0 | 0/0 | 0 | 0 | 0 | 2 | 15 | DBG |
| mapi32.dll | 0 | 2/2 | 0 | 0 | 0 | 0 | 4 | DBG |
| mswd6_32.wpc | 0 | 0/0 | 0 | 0 | 0 | 2 | 15 | exports |
| ntdll.dll | 0 | 0/0 | 0 | 0 | 0 | 39 | 483 | DBG |
| ntkrnlmp.exe | 0 | 0/0 | 0 | 0 | 0 | 14 | 15 | DBG |
| ntoskrnl.exe | 0 | 0/0 | 0 | 0 | 0 | 14 | 15 | DBG |
| ntvdm.exe | 0 | 0/0 | 0 | 0 | 0 | 31 | 489 | DBG |
| olepro32.dll | 0 | 0/0 | 0 | 0 | 0 | 6 | 37 | exports |
| ssbezier.scr | 0 | 0/0 | 0 | 0 | 0 | 11 | 116 | DBG |
| wangcmn.dll | 0 | 0/0 | 0 | 0 | 2 | 0 | 44 | DBG |
| INETSRV/ODBC/odbccr32.dll | 0 | 0/0 | 0 | 0 | 0 | 1 | 1 | exports |
| INETSRV/ODBC/sqlsrv32.dll | 0 | 0/0 | 0 | 0 | 0 | 11 | 111 | exports |
| SYSTEM32/ntdll.dll | 0 | 0/0 | 0 | 0 | 0 | 39 | 483 | DBG |

The single sites are not listed here: `fpscan.py sites JSON CLASS`. The corrected words are in `drivers/ps2disk/fptable.h`.
