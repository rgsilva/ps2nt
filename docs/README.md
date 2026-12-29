# Documents

For users: [README](../README.md), [USING](../USING.md), [BUILDING](../BUILDING.md), [licences](../THIRD-PARTY.md).

| Document | What |
|---|---|
| [clean-port.md](clean-port.md) | how Windows NT is installed from the unmodified CD: kernel, HAL, driver pages, stock drivers, floating-point filter, setup disk |
| [kernel-builds.md](kernel-builds.md) | the supported CD, its kernel, when the HAL writes the patch words, what another kernel needs |
| [kernel-patches.md](kernel-patches.md) | each changed instruction word of the kernel and the reason for it |
| [kernel-analysis.md](kernel-analysis.md) | how the kernel uses the CPU: vectors, status register, interrupts, TLB, floating point, 64-bit code |
| [fp-differences.md](fp-differences.md) | floating-point instructions that the R5900 runs without a trap but with another result, and what is corrected |
| [fpscan/fpscan-report.md](fpscan/fpscan-report.md) | counts of these instructions in all MIPS files of the CD |
| [ntscan-report.md](ntscan-report.md) | counts of all instructions that are a problem for the R5900, in kernel, HAL, loaders and drivers |
| [architecture.svg](architecture.svg) | the diagram of the main README; `architecture-diagram.py` makes it |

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
