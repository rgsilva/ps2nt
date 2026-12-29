# ntsdk: own headers and import definitions for NT 4.0 MIPS kernel-mode code and Win32 programs

Written for ps2nt from public knowledge of the NT 4.0 DDK interfaces and from the stock binaries;
no Microsoft header text. Build with `tools/ntpe/ntcc` (see `tools/ntpe/README.md`).
Marks in the files: **[seen ADDR]** = verified in the disassembly at that address,
**[memory]** = not verified.

## Contents

| path | content |
|---|---|
| `inc/ntdef.h` | basic types, LARGE_INTEGER (union, 8-byte aligned: register pair / hidden return pointer as the MS compiler does), strings, lists, import macros (`NTIMPORT_DATA`, `NTDATA`) |
| `inc/ntstatus.h` | NTSTATUS and ARC status codes |
| `inc/ntmips.h` | KPCR at 0xFFFFF000 (offsets checked by `_Static_assert`, each marked seen/memory), IRQL levels |
| `inc/arc.h` | LOADER_PARAMETER_BLOCK (MIPS part at 0x5c-0x90 seen), configuration tree, memory descriptors, FIRMWARE_REENTRY |
| `inc/nthal.h` | prototypes of all 69 HAL.dll exports (ordinal and "K" = imported by NTOSKRNL.EXE in comments) and of the 80 ntoskrnl.exe exports the stock HALs import; data imports through `__imp_` slots |
| `inc/ntdrv.h` | driver objects: DRIVER_OBJECT, DEVICE_OBJECT head, IRP head and Tail.Overlay, IO_STACK_LOCATION, IO_STATUS_BLOCK, KDPC/KTIMER storage, DPC/timer calls, RtlWriteRegistryValue, CTL_CODE (checked against the DDK header NTDDK.H) |
| `inc/scsi.h` | SCSI miniport interface: PORT_CONFIGURATION_INFORMATION, SCSI_REQUEST_BLOCK, HW_INITIALIZATION_DATA, ScsiPort calls, SCSI-2 op codes, INQUIRY/SENSE data (checked against SRB.H, SCSI.H) |
| `inc/video.h` | video miniport interface and display IOCTL data (checked against VIDEO.H, NTDDVDEO.H, DDERROR.H) |
| `inc/kbd.h` | keyboard port/class interface (checked against KBDMOU.H, NTDDKBD.H) |
| `inc/ndis.h` | NDIS 3.0/4.0 miniport interface (stage 8, drivers/ps2net): types, characteristics, packets, timers, OIDs, status codes, the NDIS.SYS exports used; checked against the DDK NDIS.H by `tools/ndischeck.py` (138 sizes, offsets and constants compiled from both headers) |
| `lib/ndis.def` | import definitions from NDIS.SYS of the NT 4.0 MIPS CD (256 names, `mkimpdef.py`) |
| `tools/ndischeck.py` | the NDIS header check (needs `ddk/`) |
| `lib/scsiport.def`, `lib/videoprt.def` | import definitions from SCSIPORT.SYS (45 names) and VIDEOPRT.SYS (53) by `mkimpdef.py`; use with `ntcc --lib` |
| `inc/ntio.h` | minimal driver interface: DRIVER_OBJECT/IRP/IO_STACK_LOCATION offsets seen in NULL.SYS, IoCreateDevice, IofCompleteRequest |
| `lib/ntoskrnl.def`, `lib/hal.def` | import definitions generated from the export tables of NTOSKRNL.EXE (980 names) and HALFXS.DLL (69) by `tools/ntpe/mkimpdef.py`: name, ordinal, hint, DATA |
| `lib/ntoskrnl-imports.txt` | the 43 names NTOSKRNL.EXE imports from HAL.dll |
| `lib/hal-imports.txt` | the ntoskrnl.exe names imported by HALFXS, HALACR, HALR94A (80 in the union) |
| `rt/ntrt.S` -> `lib/libntrt.a` | `__divdi3`, `__udivdi3`, `__moddi3`, `__umoddi3` forwarded to ntoskrnl's `__ll_div`, `__ull_div`, `__ll_rem`, `__ull_rem` (same o32 interface, seen) |
| `samples/hal/` | skeleton `hal.dll`: all 69 exports with the HALFXS names and ordinals (`hal.def`), stubs; INIT and PAGE code; one assembly file |
| `samples/null/` | `null.sys` in the style of NULL.SYS (`\Device\PsNull`) |
| `Makefile` | `make` builds `lib/libntrt.a`, `build/hal.dll`, `build/null.sys` (+ maps, objects) |

Regenerate the import definitions:

```
python3 tools/ntpe/mkimpdef.py nt/wks/NTOSKRNL.EXE -o ntsdk/lib/ntoskrnl.def
python3 tools/ntpe/mkimpdef.py nt/wks/HALFXS.DLL -o ntsdk/lib/hal.def
python3 tools/ntpe/implist.py nt/wks/HALFXS.DLL nt/wks/HALACR.DLL nt/wks/HALR94A.DLL > ntsdk/lib/hal-imports.txt
python3 tools/ntpe/implist.py nt/wks/NTOSKRNL.EXE > ntsdk/lib/ntoskrnl-imports.txt
```

## Notes for HAL code

- Never use or change `gp` (the kernel's), `k0`/`k1`, FP registers, 64-bit or MMI instructions;
  `ntcheck.py` refuses them.
- The kernel reads the HAL's IRQL tables (PCR->IrqlMask 0x4e0, IrqlTable 0x500) and calls
  PCR->InterruptRoutine[irql] with the trap frame in s8 (docs/kernel-analysis.md Q4).
- HalInitSystem and HalInitializeProcessor may live in INIT (the stock HALs do); INIT is freed
  after phase 1.
- The kernel calls HalSweepIcache twice in KiSystemBegin and HalInitializeProcessor first in
  KiInitializeKernel (docs/kernel-patches.md, "Handled by firmware / HAL").

## User mode (Win32 programs)

Build with `tools/ntpe/ntcc --subsystem console|windows` (details and the reasons for each choice:
`tools/ntpe/README.md`, "User mode").

| path | content |
|---|---|
| `uinc/windows.h` | Win32 subset (types, messages, window, GDI palette and DIB calls, kernel32, winmm); own text, values as in the Win32 API |
| `uinc/mmddk.h` | installable driver and mixer driver interface (Unicode structures) for user-mode multimedia drivers (drivers/ps2snd/ps2mix.c); checked by `tools/soundcheck.py` |
| `uinc/mmsystem.h` | waveOut functions and structures of winmm; checked by `tools/soundcheck.py` |
| `uinc/stdio.h`, `stdlib.h`, `string.h`, ... | C library declarations for MSVCRT.DLL (POSIX names mapped to msvcrt's `_` names); `stdout` etc. through `__imp__iob` |
| `lib/msvcrt.def`, `kernel32.def`, `user32.def`, `gdi32.def`, `winmm.def` | import definitions from the DLLs of the installed NT 4.0 Workstation (`mkimpdef.py`) |
| `urt/crt0con.c`, `urt/crt0win.c` | process entry: `mainCRTStartup` (`__getmainargs`, `main`, `exit`), `WinMainCRTStartup` (command line, `WinMain`, `exit`) |
| `urt/int64.c` | `__divdi3`, `__udivdi3`, `__moddi3`, `__umoddi3`, shifts, `__muldi3`, `__clzsi2`: 32-bit instructions only |
| `urt/softfp.c` | libgcc soft-float entry points on SoftFloat 3e (`../emu/softfloat`) |
| `urt/libc.c` | `snprintf`/`vsnprintf` (always terminated), `strtod`/`atof` (soft float), `usleep` |
| `urt/setjmp.S`, `uinc/setjmp.h` | own `setjmp`/`longjmp` (s0-s8, sp, ra; f20-f31 in the `--float single` build); msvcrt's are not used |
| `lib/libntu.a` | the runtime above + SoftFloat (built by `make`) |
| `urt/mathf.c` | single-precision math for `--float single`: `sinf cosf sincosf tanf atanf atan2f sqrtf floorf ceilf fmodf logf expf powf` (declared in `uinc/math.h` when `__mips_hard_float`); `sqrtf` is one SQRT.S in the R5900 encoding (operand in ft) |
| `lib/libntuf.a` | the same runtime built with `ntcc --float single` (float arguments in FP registers) + `mathf.c` (built by `make`) |
| `samples/hello/` | console test: arguments, stdio, 64-bit division, float and double, exit code |
| `samples/msgbox/` | GUI test: MessageBox, a window class, WndProc, message loop |
| `tests/urthost.c` | `make urttest`: the runtime helpers against the host's arithmetic |

Regenerate the user-mode import definitions from an installed system (copy the DLLs out of the
disk image with mtools first, partition offset from `tools/mkdisk/ntpart.py`):

```
for f in kernel32 user32 gdi32 msvcrt winmm; do python3 tools/ntpe/mkimpdef.py DIR/$f.dll -o ntsdk/lib/$f.def; done
```
