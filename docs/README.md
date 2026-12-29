# Documents

For users: [README](../README.md), [USING](../USING.md), [BUILDING](../BUILDING.md), [licences](../THIRD-PARTY.md).

## How it works

1. **Launcher.** `ps2arc.elf` starts as a normal PS2 program. It loads modules into the I/O processor (IOP): USB, file system,
   network, sound, and `ntbridge`. `ntbridge` is a server for all of them. Then the launcher takes the main CPU (EE) away from the
   kernel of the console.
2. **Firmware.** The second part of `ps2arc.elf` stays in memory. The Windows NT loaders see it as the ARC firmware of a MIPS
   computer. Its exception vectors give Windows NT the interrupts of an R4000. [r59emu](../emu/README.md) emulates the instructions
   that the R5900 does not have: LL/SC, 64-bit multiply and divide, and all double-precision floating point.
3. **HAL.** `halps2.dll` changes approximately 50 instruction words of the loaded kernel in memory. Most of them are for software
   interrupts, which the R5900 does not have. The kernel file does not change.
4. **Drivers.** Disk, video, keyboard and mouse, network, sound. The drivers are thin: they call the firmware, and the firmware calls
   the IOP. The R5900 gives a different result for some floating-point instructions. The disk driver corrects these instructions
   while Windows NT reads its files.
5. **Video.** The graphics chip has no frame buffer that the CPU can write to. Windows NT draws into normal memory. The firmware
   sends the picture to the graphics chip 60 times each second.

## Measured on the console

- The USB 1.1 stick reads 860 to 890 KB/s and writes approximately 750 KB/s.
- An emulated LL/SC pair uses approximately 600 CPU cycles. A double-precision add uses approximately 750. These numbers are for
  the full path. Frequent instructions use a faster path.
- The transfer of one frame to the graphics chip takes 0.4 ms with 256 colours and 0.6 ms with 65536 colours.
- The correction of floating-point instructions in the disk driver takes approximately 40 microseconds for each 64 KB that are read.
- Quake `timedemo demo1`: 31 frames each second (320x200 shown as 640x400, with a build without sound).

## Documents

| Document | What |
|---|---|
| [clean-port.md](clean-port.md) | how Windows NT is installed from the unmodified CD: kernel, HAL, driver pages, stock drivers, floating-point filter, setup disk |
| [kernel-builds.md](kernel-builds.md) | the supported CD, its kernel, when the HAL writes the patch words, what another kernel needs |
| [kernel-patches.md](kernel-patches.md) | each changed instruction word of the kernel and the reason for it |
| [kernel-analysis.md](kernel-analysis.md) | how the kernel uses the CPU: vectors, status register, interrupts, TLB, floating point, 64-bit code |
| [fp-differences.md](fp-differences.md) | floating-point instructions that the R5900 runs without a trap but with another result, and what is corrected |
| [fpscan/fpscan-report.md](fpscan/fpscan-report.md) | counts of these instructions in all MIPS files of the CD |
| [ntscan-report.md](ntscan-report.md) | counts of all instructions that are a problem for the R5900, in kernel, HAL, loaders and drivers |

Engineering records next to the code:

| Document | What |
|---|---|
| [firmware](../firmware/README.md) | launcher and firmware: ARC interface, interrupts, video, input, network, watchdog |
| [emu](../emu/README.md) | emulation of the missing instructions |
| [hal](../hal/README.md) | HAL functions, interrupt levels, kernel patch in memory |
| [drivers](../drivers/README.md), [sound](../drivers/ps2snd/README.md) | Windows NT drivers |
| [iop](../iop/README.md), [ntbridge](../iop/ntbridge/README.md), [nthid](../iop/nthid/README.md), [ntnet](../iop/ntnet/README.md), [nttty](../iop/nttty/README.md), [usbd](../iop/usbd-ps2nt/README.md) | IOP modules, protocol between the two CPUs, USB, log file |
| [ntpe](../tools/ntpe/README.md), [ntsdk](../ntsdk/README.md) | linker, headers and runtimes for Windows NT MIPS programs |
| [ntpatch](../tools/ntpatch/README.md) | the kernel table and its tools |
| [pcsx2](../tools/pcsx2/README.md) | the patched PCSX2 |
| [cp0probe](../probes/cp0probe/RESULTS.md), [cp0probe2](../probes/cp0probe2/RESULTS.md), [cp0probe3](../probes/cp0probe3/RESULTS.md), [r59emu](../probes/r59emu/README.md), [sifprobe](../probes/sifprobe/README.md) | measurements on the console |

These records were written during the work. They use more jargon than the documents for users, and some sections describe an older state; the newest section on
a subject counts.
