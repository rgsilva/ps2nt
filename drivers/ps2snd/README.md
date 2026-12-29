# Sound for NT: ps2snd (wave output through audsrv on the IOP)

Goal: the stock NT 4.0 programs (Sound control panel, Sound Recorder, Media Player,
`sndPlaySound`) play WAV files through the SPU2 of the PS2. PCM playback only (waveOut). No
MIDI, no synthesizer, no recording. Volume: one value for both channels, set with the volume
slider of the Multimedia control panel or the taskbar volume control (section "Volume control").

This file is the design (written before the code) and the record of what was built and tested.

## 1. NT side: stock mmdrv.dll + our kernel driver

NT 4.0 audio: `winmm.dll` loads the user-mode drivers named in
`HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Drivers32`. A user-mode wave driver talks
to a kernel driver through `\\.\WaveOutN` with the `IOCTL_WAVE_*` codes of `ntddwave.h` and
`WriteFileEx` for the data.

Seen on the CD and on an installed disk:
- `/MIPS` has the user-mode wave DLLs `MMDRV.DLL`, `SNDBLST.DLL`, `MVAUDIO.DLL`, `SNDSYS32.DLL`
  and the kernel drivers `MIPSSND.SYS` (MIPS Jazz audio), `SNDBLST.SYS`, `MVAUDIO.SYS`,
  `SNDSYS.SYS`.
- Every NT 4.0 MIPS installation already has `system32\mmdrv.dll`, and `Drivers32` already has
  `wave = mmdrv.dll`, `midi = mmdrv.dll`, `aux = mmdrv.dll` (setup writes them; on a Jazz the
  kernel side is MIPSSND.SYS, not installed on our PS2 disks).
- `mmdrv.dll` is the generic user-mode driver (its source is the DDK sample `src/mmedia/mmdrv`):
  it counts devices by opening `\\.\WaveOut0`, `\\.\WaveOut1`, ... until one fails, and does
  everything else with the standard IOCTLs. It sends the data as `WriteFileEx` calls of at most
  8 KB, at most 40 KB outstanding per open device. It has no configuration and does not install
  a kernel driver.
- `sndblst.dll` and the other DLLs drive only their own kernel drivers (private registry
  parameters, config dialogs).

Decision: **no user-mode code for the sound data** (the volume control needs a small DLL, added
later: section "Volume control"). Our kernel driver `ps2snd.sys` creates `\Device\WaveOut0`
(and `\DosDevices\WaveOut0`) and answers the standard wave IOCTLs. The stock `mmdrv.dll` that
is already registered finds it. The DDK `soundlib` is not used (it is Microsoft's code; our
driver is small and written for this device). No user-mode code is
needed for it.

`ps2snd.sys` (tools/ntpe, like ps2net.sys):
- `\Device\WaveOut0`, FILE_DEVICE_SOUND, buffered I/O (the I/O manager copies each write of
  mmdrv, at most 8 KB, into non-paged pool: the data can be read at DISPATCH_LEVEL).
- Opens: any number for read (capabilities, format query, volume); one for write (the playing
  client), a second write open gets STATUS_DEVICE_BUSY (mmdrv: MMSYSERR_ALLOCATED).
- IOCTLs: GET_CAPABILITIES (WAVEOUTCAPSW: the 12 standard formats 1M08..4S16, WAVECAPS_VOLUME),
  QUERY_FORMAT / SET_FORMAT (PCM, 8 or 16 bit, 1 or 2 channels, 11025, 22050, 32000, 44100,
  48000 Hz), SET_STATE (PLAY, STOP = pause, RESET), GET_STATE, GET_POSITION (bytes and samples
  played since open or reset), SET_VOLUME / GET_VOLUME, and two private ones for ps2mix.dll
  (`ps2mix.h`). Others: STATUS_NOT_SUPPORTED.
- IRP_MJ_WRITE: the IRP is queued (cancel routine set). A 10 ms periodic timer DPC (as ps2net)
  hands the queued data to the firmware (VV_SNDWRITE) as long as the IOP has room. A write IRP
  completes when all its whole sample frames are on the IOP (copied, not yet played); a rest that
  is smaller than one frame is dropped (the firmware takes whole frames only). Each write keeps the
  format of the moment it was queued. The IOP ring is small
  (below), so this is like a DMA buffer: mmdrv's WOM_DONE comes at most one IOP ring early.
- RESET: queued IRPs are cancelled, the IOP ring is dropped, the position goes to 0. Close
  (IRP_MJ_CLEANUP of the write handle): queued IRPs cancelled; if paused or IRPs were still
  queued, the IOP ring is dropped too; else the IOP plays the rest (the end of a sound is not
  cut).
- No sound in the firmware (SOUND=0, Mode without audsrv, older firmware): DriverEntry returns
  success without a device (no "service failed" box at logon); mmdrv finds no device.

## 2. Transport

```
mmdrv.dll -> \\.\WaveOut0 -> ps2snd.sys (IRP queue, 10 ms timer DPC)
   -> vendor vector 26-28 (firmware fw/snd.c: no PCM queue of its own, the data goes straight
      into the bridge buffer)
   -> bridge kind K_SND, ops NTB_SNDINFO 20 / NTB_SNDIO 21 (fw/bridge.c, one call at a time)
   -> SIF RPC -> ntbridge.irx (iop/ntbridge/snd.c: 64 KB ring filled to 48 KB, feeder thread)
   -> audsrv.irx (found at run time: audsrv_wait_audio / audsrv_play_audio, IOP exports)
   -> libsd.irx (ps2sdk freesd) -> SPU2 core 1, AutoDMA (block transfer)
```

audsrv from an IRX: audsrv exports its functions to other IOP modules (library "audsrv",
version 1.4, the same table as `audsrv.h` `I_audsrv_*`). ntbridge finds the table with
`QueryLibraryEntryTable` (as it finds ntnet), so ntbridge loads and works without audsrv. The
EE RPC interface of audsrv is not used: its INIT over RPC also binds an EE callback server and
waits for it for ever.

What audsrv needs (source: ps2sdk `iop/sound/audsrv`, binary of the ps2sdk the launcher
embeds): imports `libsd` (sceSdInit, block transfer, SetParam, ...), `cdvdman` (CD audio part;
in the ROM modules after an IOP reset), sifcmd, thbase, thsemap, sysmem, intrman, loadcore.
`libsd.irx` of ps2sdk is freesd (`freesd.irx` is a link to it). `audsrv_init()` calls
`sceSdInit(SD_INIT_COLD)` (full SPU2 init), starts the core 1 AutoDMA loop on a 4 KB double
buffer and a play thread (priority 39) that converts audsrv's own ring (about 107 ms) to 48 kHz.

Facts of audsrv that the design works around:
- Its ring never reports an underrun: when it runs dry it plays old ring data again. So our
  feeder always gives it data: our PCM, else silence (counted).
- `audsrv_set_format` puts the read point 5 blocks into its ring: about 53 ms of old ring data
  play first. So the format is changed only after a full audsrv ring of silence was fed
  (then the old data is silence).
- 8-bit formats: 0 bytes in its ring would play as full negative level. So audsrv always gets
  16-bit data: our feeder converts 8 to 16 bit.
- 11025 Hz 16-bit stereo: its step (470 bytes) does not match its block size (468): a small
  glitch every 107 ms. So 11025 Hz is doubled to 22050 Hz by our feeder (audsrv itself
  repeats samples too; the sound is the same).
- audsrv formats used: 16 bit, 1 or 2 channels, 22050 / 32000 / 44100 / 48000 Hz.

IOP feeder (thread in ntbridge, priority 38): `audsrv_wait_audio(chunk)` (chunk = 2 audsrv
blocks, about 21 ms), then the chunk from our ring (converted) or silence. States:
- IDLE: audsrv stopped (`audsrv_stop_audio`), its whole ring holds silence.
- RUN: feeding. When our ring is empty: silence; after one full audsrv ring of silence plus
  1 s: back to IDLE (no IOP time spent while nothing plays).
- PAUSE: `audsrv_stop_audio` (audsrv keeps its queued data and goes on from there).
- Format change: data of another format is refused (0 bytes taken) until our ring is empty and
  one audsrv ring of silence was fed; then IDLE, `audsrv_set_format`, RUN.
- RESET: our ring is dropped; volume 0 until one audsrv ring of silence played (the old data
  in audsrv's ring is played silently), then the volume is set back.
- Underrun = our ring ran empty while the last write said NT has more data queued
  (`NTB_SND_MORE`). The natural end of a sound is not an underrun.

Flow control without an interrupt: the firmware knows the free bytes of the IOP ring from the
last reply and adds the bytes the IOP plays since (time x byte rate x 0.95). A data call starts
when that estimate is at least min(8 KB, bytes NT has waiting). A call carries up to 16 KB.
Each reply carries the ring state, the played-byte counter and the counters. Status-only calls
(no data) at most every 50 ms while a stream is active, for the position.

Budget (bridge shared with disk, input, network):

| stream | bytes/s | data calls/s (8 KB) | bridge time (estimate: 1 ms per 8 KB call) |
|---|---|---|---|
| 44.1 kHz 16-bit stereo | 176,400 | 22 | about 2 % |
| 22.05 kHz 16-bit stereo | 88,200 | 11 | about 1 % |
| 22.05 kHz 8-bit mono | 22,050 | 3 | below 0.5 % |

Buffering at 44.1 kHz stereo: IOP ring 48 KB = 278 ms, audsrv ring 107 ms: 385 ms. The longest
bridge waits seen so far: a 64 KB block call on a USB 1.1 stick (about 60-70 ms on the console,
estimate), the 50 ms turn rule, 10 ms network calls. Input polls wait at most one sound call
(about 1 ms). Latency is what the program queues: mmdrv keeps at most 40 KB in the driver.

## 3. Launcher and configuration

- `SOUND=0` in PS2NT.CFG: no sound modules (one log line says so). Default: on, in Mode A
  (ps2link) and Mode B (pendrive).
- Loaded after PS2NT.CFG is read and after the network modules: `libsd.irx`, `audsrv.irx`
  (embedded in the ELF, from the ps2sdk of the build). Each step is logged with its module id
  and result. Before loading, ntbridge reports which libraries are already registered (a
  `libsd` or `audsrv` already there is not loaded again).
- Then `NTB_SNDINFO` with INIT: ntbridge finds libsd and audsrv, reads the SPU2 and IOP DMA
  registers (snapshot before), calls `audsrv_init`, `audsrv_set_format`, `audsrv_set_volume`,
  reads the registers again, starts the feeder. Every return code is logged. IOP free memory
  before and after is logged.

## 4. Install

Setup disk (drive A:), folder `\SOUND\PS2SND` (`OEMSETUP.INF`, `PS2SND.SYS`, `README.TXT`). Control Panel >
Multimedia > Devices > Add > "Unlisted or Updated Driver" > `A:\SOUND\PS2SND`.

Why this way: `mmsys.cpl` (Multimedia control panel) reads `[Installable.Drivers]` of
OEMSETUP.INF, copies the files, and when the driver file is a `.sys` it creates the kernel
driver service itself (see "As built": the first INF named mmdrv.dll and did not work). Seen in the MIPS `mmsys.cpl` code (0x72f37a7c-0x72f37c94): `CreateServiceA(...,
SERVICE_KERNEL_DRIVER, SERVICE_DEMAND_START, SERVICE_ERROR_NORMAL, path, "Base", ...)`, a
`Parameters` key, `StartServiceA`, and when the start works `ChangeServiceConfigA(...,
SERVICE_SYSTEM_START, ...)`. So the driver starts at once and at every boot, with stock parts
only. A .REG file + copy script would need regedit and a reboot and is not the NT way for
sound drivers.

HAL, kernel and the installed drivers do not change. The firmware ELFs change (new vendor
vector entries, bridge ops, sound modules).

## Volume control (mixer driver, 2026-12-27)

On the console the Volume slider of Multimedia > Audio and "Show volume control on the taskbar"
were grey. Cause, from the MIPS code of the Workstation CD:
- `mmsys.cpl` (0x72f2cfbc) calls `mixerGetID(wave device, &id, MIXER_OBJECTF_WAVEOUT)`; when that
  fails it disables the slider and the check box (0x72f2c31c with 0). It does not use
  `waveOutSetVolume`. `sndvol32.exe` uses only the mixer calls too.
- `winmm.dll` gets its mixer devices only from the `Drivers32` values `mixer`, `mixer1` ...
  `mixer9` (0x77fc98f8) and only from DLLs that export `mxdMessage` (0x77fcae6c).
- The stock `mmdrv.dll` exports `DriverProc`, `auxMessage`, `midMessage`, `modMessage`,
  `widMessage`, `wodMessage`: no `mxdMessage`. So a kernel mixer device (`\Device\MMMix0`) or aux
  device of ps2snd.sys would not help. The stock DLLs with `mxdMessage` (SNDBLST, MVAUDIO,
  SNDSYS32) are tied to the service names and registry parameters of their own cards.

So there is one small DLL of our own, `ps2mix.dll` (`ps2mix.c`, built with `ntcc --subsystem
windows --dll`; interface header `ntsdk/uinc/mmddk.h`):
- One mixer, one destination line "Volume Control" (speakers, one channel, target = our wave
  device: this is how winmm finds the mixer of the wave device), no source lines, two controls:
  volume (0-65535) and mute. mmsys.cpl takes the volume of the destination line when there is no
  source line (0x72f2c6d0), so the slider, the taskbar control and `waveOutSetVolume` all move the
  same value.
- The state is in ps2snd.sys (`IOCTL_PS2SND_GET_MIX`, `IOCTL_PS2SND_SET_MIX`). The driver gives it
  to the firmware (`PS2NT_SND_VOLUME`, 0 while mute) -> IOP -> `audsrv_set_volume` -> SPU2 core 1
  BVOL, and writes it into its service key (`HKLM\SYSTEM\CurrentControlSet\Services\ps2snd`,
  `Volume` = left | right << 16, `Mute`); DriverEntry reads it back.
- Programs with an open mixer get MM_MIXM_CONTROL_CHANGE from a thread in the DLL that runs only
  while such a program is open: at once for a change of the same process, within 250 ms for a
  change made by another one.
- With an older ps2snd.sys the DLL offers no mixer (the slider stays grey, sound works).

Install: OEMSETUP.INF has two entries; `ps2snd` names `ps2mix` as its related driver, so that one
"Add" installs both (`Drivers32`: `wave1 = ps2snd.sys`, `mixer = ps2mix.dll`). Update of an
installed driver: the same steps; mmsys.cpl asks "Driver Exists": New (the default button is
Current), then Restart Now. The old ps2snd.sys is unloaded and the new one started at once.

Tests (patched PCSX2, Mode A, Workstation in 65536 colours; pictures looked at):

| test | result |
|---|---|
| Audio page with the first version of the driver (no ps2mix.dll) | slider and check box grey, as on the console |
| update through Multimedia with New, Restart Now | files, registry as above; after the restart the slider and the check box work, loudspeaker on the taskbar |
| slider moved in Multimedia | sndvol32 shows the same value |
| taskbar popup moved | sndvol32 shows the same value |
| Mute all | mark in sndvol32; the taskbar loudspeaker (another process) gets the red sign |
| volume kept | set to 0xa0a0, PCSX2 killed without a shutdown: registry value there, the next boot prints `volume a0a0 a0a0 mute 0` |
| the level at the SPU2 (core 1 BVOL read from PCSX2's register state while "The Microsoft Sound" plays) | after the restart 0x2828 (= 0xa0a0 / 4), slider at maximum 0x3fff, two steps lower 0x2666, muted 0 (audsrv sets BVOL to 0 itself while nothing plays) |
| `PS2NT_SND_VOLUME` changes the output (test build of the diagnostics ELF that sets the volume before each tone; Devel PCSX2, WAV of the SPU2 core 1 input after BVOL) | peak 8192 at 0xffff, 4096 at 0x8000, 2048 at 0x4000 |

## Interface numbers

- Bridge ops: `NTB_SNDINFO` 20, `NTB_SNDIO` 21 (no NTB_VERSION change: the firmware finds sound
  by the answer of NTB_SNDINFO; an older ntbridge answers NTB_EBADOP).
- Vendor vector: 26 `VV_SNDINFO`, 27 `VV_SNDWRITE`, 28 `VV_SNDCTL`; `VV_TOTAL` 29.
- Bridge call kind: `K_SND` (after `K_NET`).
- Bridge slots: none.

## As built (2026-12-26)

Files:
- `iop/ntbridge/snd.c`, `snd.h`, `ntbsnd.h` (protocol); 4 lines in `ntbridge.c` (dispatch), 2 ops
  in `ntbridge.h`, sysmem imports.
- `firmware/fw/snd.c` (VV 26-28, flow control, `STAT| snd`, diagnostics tones); bridge kind
  `K_SND` in `fw/bridge.c` (start, completion, turn, collection in the vblank/timer 1 path); VV
  table to 29 entries (`fw/start.S`, `fw/nt.c`); launcher `snd_load()` + embedded `libsd.irx`,
  `audsrv.irx`.
- `drivers/ps2snd/ps2snd.c` (9 KB driver), `ntsdk/inc/sound.h`, `ntsdk/tools/soundcheck.py`
  (191 checks against NTDDK.H, NTDDSND.H, NTDDWAVE.H, MMSYSTEM.H, MMDDK.H: 0 different;
  `make -C drivers/ps2snd check-sound`).
- `drivers/ps2snd/ps2mix.c`, `ps2mix.def`, `ps2mix.h`, `ntsdk/uinc/mmddk.h` (volume control).
- `tools/mkoem/sound/` (OEMSETUP.INF, README.TXT) -> `\SOUND\PS2SND` on the setup disk.
- `tools/sndcheck/sndcheck.py`: segments, levels and frequencies of a WAV (PCSX2 SPU2 dumps).

Changes from the design found by the tests:
- The I/O manager does not set `FILE_OBJECT.WriteAccess` for device opens (only
  `IoCheckShareAccess` does): the write open is found by `DesiredAccess & FILE_WRITE_DATA` of
  the IRP_MJ_CREATE security context.
- OEMSETUP.INF must name `ps2snd.sys` as the driver file (`ps2snd = 1:ps2snd.sys, "wave", ...`).
  mmsys.cpl tests the extension of the driver file (`_splitpath` + `_stricmp(ext, ".sys")`,
  0x72f3b718) and only then does the kernel driver install (CreateService, StartService,
  system start). With `1:mmdrv.dll` it only asked "use the current mmdrv.dll?", wrote
  `Drivers32 wave = mmdrv.dll` (and dropped `midi`/`aux`) and made no service.
- Urgent sound calls (IOP ring below half of the fill): before a queued block request; a
  running input poll is waited for (up to PS2BRSPIN, 2 ms, as a block request does); when the
  engine is busy, the next block request is held back up to 20 ms (`SND_HOLD_MS`) so that the
  next 10 ms sound tick finds the engine free (`holds` in `STAT| snd`). Before this, the
  underrun lines showed "last data ... 700 ms ago": disk calls and the 8 ms input polls kept the
  engine busy at nearly every sound tick, the turn rule served only flags.
- The IOP ring is filled to at most `PS2SNDMS` ms of sound (default 750) or 48 KB: a program
  that writes ahead does not get seconds of delay at 11 kHz.
- While paused the driver still calls the firmware every tick (VV_SNDCTL POLL), so the pause
  request reaches the IOP (it waited for other sound traffic before: the IOP played on and
  counted an underrun). RESET clears the "more data" flag on the IOP.
- Write completion with `IO_SOUND_INCREMENT` (the waiting mmdrv thread gets a boost, as the DDK
  sound drivers do).
- IOP ring 64 KB, filled to 48 KB: the estimate of the free room can be one audsrv chunk
  (~21 ms) high; the 16 KB margin takes it (the first run with a 48 KB ring lost 20 KB in the
  44.1 kHz tone).

Numbers:
- IOP memory (PCSX2): Mode A 1,253 KB free before the sound modules, 1,072 KB after (180 KB:
  libsd ~16 KB, audsrv ~19 KB + its buffers, our ring 64 + 4 KB, feeder thread). Mode B (IOP
  reset, no network adapter in this mode) 959 -> 780 KB (178 KB). With the network modules
  (881 KB free on the console) about 700 KB stay free.
- Firmware image + bss end 0x81fdd980 (normal, 9,856 bytes below the stack), 0x81fdbec0 (diag,
  16,704 bytes). The sound code takes about 9 KB of it; with the other open branches it still fits.
- Bridge: sound calls take 1.0-1.1 ms in PCSX2 (`max` in the diag), up to 10-13 ms when they
  wait for the SIF behind other traffic in NT.

## Tests (patched PCSX2)

Proof levels: (1) the SPU2 of PCSX2 gets the samples: PCSX2 Devel build, `[SPU2/Debug]
Log_WAVE_Output` = WAV of the core 1 input (audsrv's AutoDMA stream) and output; (2) every PCM
byte that NT plays reaches audsrv unchanged: `PS2SNDCAP=file` writes what the feeder gives to
audsrv (test aid, host: paths); (3) rates and counters in the log.

| run | result |
|---|---|
| diag ELF, Mode A (Devel build) | 5 tones: rates 100.2 / 100.9 / 99.7 / 100.3 / 99.9 % of the expected byte rate, 0 underruns, 0 lost. SPU2 WAV: 440 Hz left only, 660 Hz right only, 880 Hz both, 330 Hz, 1000 Hz (sndcheck.py) |
| diag ELF, Mode B (pendrive, IOP reset, Devel build) | the same, rates 100.2 / 100.9 / 99.7 / 100.3 / 99.4 %; SPU2 WAV the same tones |
| install on a copy of an installed disk (Mode A) | Multimedia > Devices > Add > Unlisted > `A:\SOUND\PS2SND` > "PS2 sound (SPU2 wave output)" > OK: `PS2SND: \Device\WaveOut0` at once (StartService), "added ... restart" question; after the restart the driver starts at boot, Audio page "Preferred device: PS2 SPU2 wave out", Devices page "Audio for PS2 sound (SPU2 wave output)" |
| playback after the restart (`run2`) | logon sound at logon, Sound Recorder (`sndrec32 /play /close TADA.WAV`), Sounds control panel Play (Default Beep = ding.wav), Media Player (chord.wav, position to the end): capture = the WAV samples, bit for bit |
| soak 1 (`run2`): `dir /s` loop + sndrec32 loop over all `\WINNT\MEDIA\*.WAV` + pointer moves | 42 files (10,158,048 bytes) in the capture, every byte equal to the files in play order; 19 underrun events in ~5 min (see below); no watchdog event, `late-ie 0`, bridge `kbd 23527/23526 blk 4053/4053`, no given-up call |
| final soak (`final`, final binaries): logon sound; Media Player play, pause, play, stop, play; then the same `dir /s` + sndrec32 loop + pointer moves for 6 min of NT time (t 171 -> 513 s) | 21,314,518 bytes in the capture = 79 whole files + 5 pieces (the stopped Media Player play, a cut beep, the last file when the run ended), every byte equal to the files. `STAT| snd`: sent 10.5 MB, 2,974 calls, err 0, lost 0, underruns 1 (at the Media Player pause/stop, before the soak; 0 in the soak), audsrv err 0; `wd 0/0`, `late-ie 0`, bridge `kbd 46581/46580 blk 5174/5174`, no given-up call. Media Player restarts at the reported position after Stop (its data from there again: position is about 60 ms behind) |
| SOUND=0 with the driver installed (`off`) | "sound for NT: off (SOUND=0 ...)", `PS2SND: no sound in the firmware ...: no device`, no "service failed" box, Audio page "No Playback Devices" |
| no driver installed (first boots of `inst` with the new ELFs) | desktop, Multimedia "No Playback Devices"; nothing else changed |

Underruns in soak 1 (before the urgent-call fix; 19 events; the final soak has 0): the IOP ring
ran empty while the driver had said "more data follows".
They come in groups inside single files and are spaced like Sound Recorder's buffers (0.25 s
at 11 kHz); Sound Recorder refills from its window thread, which competed with the CPU-bound
`dir /s` loop (12 M emulated kernel instructions per minute, mostly LL/SC traps). The driver
completes each write as soon as it is on the IOP, so the program already gets the most time it
can. The real cause was found afterwards with the "last data N ms ago" lines: the bridge was
busy at nearly every sound tick (see "Changes from the design": urgent calls).

PCSX2 artifact found (not on the console): mmsys.cpl makes system calls that PCSX2's
`sysPrintOut` HLE takes with an unmapped pointer: SIGSEGV in `SYSCALL`
(R5900OpcodeImpl.cpp:1186). `patches/pcsx2/0006-ee-syscall-hle-unmapped.patch` skips that HLE
(and Deci2Call, SifSetDma logging) for unmapped pointers. The Devel build cannot run NT
(it asserts on the SetGsCrt "unknown video mode" artifact), so the WAV dumps exist only for the
diagnostics ELF; for NT the capture file (PS2SNDCAP) is the proof.

Not tested: 44.1 kHz 16-bit programs in NT (the media
files are 8-bit 11/22 kHz and 16-bit 22 kHz), two programs at once (the second gets "busy").

## Results with network and input push (2026-12-26)

The bridge turn rules for block, network, sound and input: `../../firmware/README.md` "Bridge turns".
PCSX2, network installed, Mode B:
- mmsys.cpl's restart question has "Don't Restart
  Now" as the default button: Return does not restart (steps files use Alt+R).
- Capture (`PS2SNDCAP=host:...`) against the WAV files of the disk (`tools/sndcheck/capcmp.py`):
  every byte equal in all runs (8.7 MB and 7.6 MB of PCM).
- Without a disk delay: 0 underruns (logon sound, Sound Recorder, Media Player, ftp download,
  `dir /s` and Sound Recorder loops).
- With `PS2BLKDELAY=100-600,3` (every 3rd block call waits 100-600 ms on the IOP: much worse than
  the console's stick): 75 underruns in about 15 minutes of NT time, each one after a gap of
  136-740 ms without a sound call (`last data ... ms ago`). A sound call cannot pass a block call
  that waits on the IOP: the RPC server thread is inside that call. Bigger IOP buffering (ring
  and `PS2SNDMS`) would cover longer stalls; not done.
- `mplay32 /play /close FILE` cuts the end of a sound (up to the IOP ring): the write IRPs complete
  when the data is on the IOP, Media Player closes at its last WOM_DONE and the reset drops what
  the IOP has not played. Media Player used normally (window open) plays to the end.
