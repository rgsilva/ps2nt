# nthid.irx: USB HID keyboards and mice for ps2nt (IOP)

Our own USB HID driver for the IOP. It replaces ps2sdk's `ps2kbd.irx` + `ps2mouse.irx`.
Reason: a Logitech wireless keyboard and mouse use ONE receiver (one USB device,
several HID interfaces). With the ps2sdk modules the keyboard works and the mouse does not.

Runs on the console and in PCSX2 (../README.md "nthid in the bridge"):
the launcher loads nthid instead of ps2kbd + ps2mouse, ntbridge finds it at run time, serves the
mouse RPC (id 0x500C001), passes LEDs and typematic from NT, and writes nthid's log lines into
the log file (`nthid_set_log_hook`, export 11). Export 12 `nthid_get_counters`: reports of all
interfaces, mouse reports with motion, gaps of 30-1000 ms between two motion reports and the
longest such gap (this or the last second); ntbridge puts them into its input push. Seen in PCSX2 through NT: keys, typematic
repeats, mouse, wheel (Notepad scrolls 3 lines per notch), LED calls from NT.

## Files

| file | content |
|---|---|
| `nthid.c` | IOP module: usbd LDD, setup sequence, interrupt IN reads, typematic thread, log thread, API |
| `hid.c`, `hid.h` | no IOP code (also built on the host): config descriptor walk, report descriptor parser, report decoder, key engine (HID usage -> set 1 scan codes, typematic), text dumps |
| `nthid.h` | public API, export indices, import macros (`I_nthid_*`) |
| `exports.tab`, `imports.lst`, `irx_imports.h` | IRX tables |
| `test/hidtest.c`, `test/fixtures.h`, `test/mkfixtures.py` | host unit test and its descriptor sets |
| `probe/hidprobe.c`, `probe/glue.S` | console probe (EE, started by ps2link) |
| `probe/hidmon/` | probe helper IRX: calls the nthid API (static import, as ntbridge will) for the EE over RPC |
| `tools/pcsx2test.py` | PCSX2 run of the probe with host key and mouse input (XTEST) and checks |

Build and test:

    make                        build/nthid.irx (release: few log lines)
    make B=build-debug DEBUG=1  build-debug/nthid.irx (descriptor dumps, first raw reports)
    make test                   host unit test (gcc, ASan/UBSan)
    make probe                  probe/hidprobe.elf (embeds usbd.irx, the debug nthid, hidmon)
    make pcsx2test              PCSX2 (mode "hid", stock binary), about 2 minutes

`make pcsx2test` needs the data dir `tools/pcsx2/data-hid` (new mode `hid` at the end of
`tools/pcsx2/mkconfigs.sh`: USB port 1 HID keyboard, port 2 HID mouse, no PINE, no pad).
Logs and TV pictures go to `logs/` (gitignored).

## What usbd allows (ps2sdk source, master eea1c68, `iop/usb/usbd/src`)

- One driver per DEVICE. `device.c` `connectNewDevice()`: for each registered LDD in order it
  calls `probe(devId)`; the first one that returns non-zero gets `dev->m_devDriver` and
  `connect()`, then the loop returns. `device_driver.c` `probeDeviceTree()` (at
  `sceUsbdRegisterLdd`) only probes devices that have no driver yet. So one LDD must serve all
  interfaces of a composite device. nthid does this: it walks the whole configuration
  descriptor and opens every HID interrupt IN endpoint of the device.
- The hypothesis is confirmed: `ps2kbd.c` `ps2kbd_probe()` and `ps2mouse.c` `ps2mouse_probe()`
  look only at the FIRST interface (`intf = conf + conf->bLength`) and need 3/1/1 resp. 3/1/2.
  The receiver's interface 0 is the keyboard, so ps2kbd takes the device; ps2mouse never gets
  it (and would refuse it anyway: its first interface is not a mouse).
- Hubs: usbd's hub driver is an LDD that usbd registers itself at start (`hub.c`
  `initHubDriver()` -> `doRegisterDriver(&usbHubDriver)`), so hubs are always claimed first and
  each device behind a hub goes through the same `connectNewDevice()`. Defaults (usbd load
  arguments): 32 devices, 8 hubs, 8 ports per hub, 512 bytes of descriptors per device (a device
  with more is ignored: "descriptors too large").
- Report descriptors: usbd reads them only with the load argument `reportd=1`
  (`usbConfig.m_curDescNum`, default 0). nthid reads them itself (GET_DESCRIPTOR 0x22 on the
  control pipe), so usbd's arguments do not matter.
- Disconnect: usbd calls `disconnect()`, then removes the endpoints; `endpoint.c`
  `killEndpoint()` frees pending requests WITHOUT calling their callbacks. nthid puts the device
  slot, the interface and a generation number in each callback argument and ignores old ones.
- Transfer buffers must not span more than 2 pages of 4 KB (`usbdTransferPipeImpl`).

## Design

- Probe: takes a device if it has a HID interface (alternate setting 0) with an interrupt IN
  endpoint and no mass storage interface. Hubs and pendrives stay with usbd's hub driver and
  `usbmass_bd`. Up to 8 devices, 4 HID interfaces per device.
- Setup per device (one control transfer at a time, in usbd callbacks): strings (manufacturer,
  product), SET_CONFIGURATION, then per HID interface: GET_DESCRIPTOR(report), parse,
  SET_PROTOCOL, SET_IDLE(0), open the interrupt IN pipe, read `wMaxPacketSize` bytes per transfer.
- Modes (load argument `mode=`, or `nthid_set_mode()` at run time):
  - `auto` (default): boot interfaces (subclass 1, protocol 1 or 2) get SET_PROTOCOL(0) and
    are decoded as boot reports. If such an interface sends a report that has a known report ID
    and exactly that report's size (mouse: 5 bytes or more; keyboard: not 8 bytes), nthid
    decodes that interface by its report descriptor from then on; later reports that do not fit
    a report ID are still decoded as boot reports. This covers a receiver that ignores
    SET_PROTOCOL(0) (report ID 2 mouse data) and one that obeys it.
  - `boot`: boot where offered, never switch.
  - `report`: SET_PROTOCOL(1) on boot interfaces, everything by the report descriptor.
  - Interfaces without boot protocol: always by the report descriptor. If SET_PROTOCOL stalls:
    report descriptor (boot format if the descriptor could not be parsed).
- Report descriptor parser: short and long items, push/pop, report IDs, usage pages Generic
  Desktop (X, Y, Wheel, System Control 0x81-0x83), Button, Keyboard/Keypad (bitmaps and
  arrays, also NKRO bitmaps), Consumer (bitmaps and arrays, also arrays with a usage list),
  LED output reports. Signed and 12/16-bit fields. Absolute X/Y (tablets) are ignored.
- Keys: each interface keeps a bitmap of 256 "virtual usages" (0x00-0xe7 keyboard page,
  0xe8-0xf9 consumer keys, 0xfa-0xfc power/sleep/wake). A report replaces only the domains it
  carries (a consumer report does not release keyboard keys). A reference count per usage merges
  several keyboards (one make, one break). ErrorRollOver reports are ignored. Output: set 1
  make/break with 0xe0 prefixes, Pause as e1 1d 45 e1 9d c5 (make only), the same table as
  ntbridge for usages 0x00-0x67, plus F13-F24, keypad comma (0x7e), International1-5
  (ABNT2 "/?" key = 0x73), multimedia keys (e0 20 mute, e0 30 / e0 2e volume, e0 22 play, ...)
  and e0 5e/5f/63 power/sleep/wake. Order inside one report: releases (keys, then modifiers),
  then presses (modifiers, then keys).
- Typematic: the last key pressed repeats after 500 ms every 50 ms (20/s) while it is held, as a
  PC keyboard does (modifiers too, not Pause). A thread wakes every 10 ms only while a key is
  held. Load argument `typematic=DELAY,PERIOD` (ms), `nthid_kbd_config()` at run time, delay 0 =
  off. Queue: 512 bytes; overflow is counted (`kbd_lost`).
- Mouse: dx, dy, wheel are summed over all mice; buttons = OR of all mice (bit 0 left, 1 right,
  2 middle, 3/4 back/forward).
- LEDs: `nthid_kbd_setleds()` sends SET_REPORT(output) to every keyboard interface: 1 byte in
  boot mode, the descriptor's LED report (with its report ID) in report mode.
- Detach: held keys get their break codes, buttons are released.
- Log: lines go into a ring and a low-priority thread prints them (one printf per line, so the
  usbd callback thread does not wait on ps2link). Release: attach/detach/interface/error lines
  only. Debug (`DEBUG=1`): device and config descriptors decoded, report descriptor hex and
  items, the parsed layout, the first `raw=N` (default 200) reports per interface with the
  decoded event, the scan codes made, LED results.

## API (`nthid.h`, library "nthid" version 1.1)

| index | function |
|---|---|
| 4 | `int nthid_kbd_read(unsigned char *buf, int max)`: set 1 bytes of all keyboards, typematic included |
| 5 | `int nthid_mouse_read(int *dx, int *dy, int *wheel, unsigned int *buttons)`: motion since the last call, buttons now; returns 1 if anything changed |
| 6 | `void nthid_kbd_setleds(unsigned int leds)`: bit 0 Num, 1 Caps, 2 Scroll (same bits as ntbridge `NTB_KBD`) |
| 7 | `void nthid_kbd_config(unsigned int delay_ms, unsigned int period_ms)` |
| 8 | `int nthid_get_info(struct nthid_info *)`: devices, interfaces, modes, counters |
| 9 | `void nthid_set_mode(int mode)` |
| 10 | `int nthid_get_name(unsigned int dev, char *buf, int max)` |
| 11 | `void nthid_set_log_hook(void (*fn)(const char *line))`: the log thread also gives each line to `fn` (ntbridge: log file) |

All functions can be called from any IOP thread (short sections with interrupts off). Static
import: `I_nthid_*` in `imports.lst`. Run-time lookup: `QueryLibraryEntryTable` with name
"nthid", version 0x0101, then call entry `NTHID_X_*` (checked by the probe: `HM_DYNAMIC`).

## Results

Unit test (`make test`): 207 checks, 0 failed. Descriptor sets: Logitech Unifying (046d:c52b,
3 interfaces, mouse report ID 2 with 12-bit X/Y), Bolt (046d:c548, 16-bit X/Y), Nano (046d:c534,
HID++ inside interface 1), plain boot keyboard, keyboard + media interface (Microsoft Wired 600
class), NKRO bitmap keyboard, plain wheel mouse, 5-button mouse with report ID: ALL FROM MEMORY
(marked so in `test/fixtures.h`), to be replaced by the real dumps from hidprobe. The PCSX2
keyboard and mouse descriptors are exact (from the PCSX2 source). Covered: walk (alt settings,
mass storage, short buffers), parser (fields, report sizes, LED reports, usage lists), decoding
(boot, report IDs, 12/16-bit signed motion, consumer/system keys, NKRO, rollover), the receiver
case in auto mode (boot report, then report-ID report -> switch, boot report after the switch,
consumer report), key engine (E0 keys, Pause, PrintScreen, ABNT2 "/?", typematic timing, two
keyboards, domains, detach, queue overflow), text formatter.

PCSX2 (`make pcsx2test`, stock v2.9.12, HID keyboard + HID mouse, XTEST input): 29 steps,
0 failed. Phase 1 (boot protocol) and phase 2 (report protocol, via `nthid_set_mode`):
letters, Shift, E0 keys (arrows, Home, End, Insert, Delete, PageUp/Down, KP /),
Ctrl+Alt+Delete, F1/Esc/Enter, typematic (X held 1.5 s: 21 makes), mouse motion in all
directions, left/right/middle buttons, drag, Shift held while moving and clicking, LED
SET_REPORT (all on, then back) in both modes, API run-time lookup. Release build: same key and
mouse results (the LED check needs the debug log line). TV summary checked on the screenshot.
Not testable in PCSX2: composite devices, report IDs, hubs, hot plug (correction, stage 6:
the wheel IS testable: PCSX2's hidmouse takes the host wheel through its Pointer binding, X buttons
4/5, `live.py @wheel`), KP Enter and Caps/Num/Scroll Lock (PCSX2's hidkbd sends no report for
them), Right Ctrl (arrives as left Ctrl).

## hidprobe on the console

Plug the Logitech receiver (and any other keyboard/mouse/hub) in before or during the run.
Start ps2link fresh (power cycle after a ps2arc run), then from the probe folder:

    cd iop/nthid/probe && ps2client -h CONSOLE_IP -t 120 execee host:hidprobe.elf 2>&1 | tee run1.txt

(The probe writes nothing. Optional arguments after
the ELF name: `secs=N`, `mode=boot|report|auto` for the whole run, `typematic=D,P`, `raw=N`.)

During the 60 s: first 30 s (TV "phase 1 (auto)"): type some letters, arrows, hold a key 2 s,
press Caps Lock, move the mouse in circles, left/right/middle click, turn the wheel. After the
TV shows "PHASE 2 (report protocol)": the same again. Then send `logs/console/run1.txt` and a
photo of the TV.

Expected host log (IOP lines start with `nthid:`, EE lines with `HIDPROBE`, `KEYS`, `MOUSE`):

    HIDPROBE hidprobe <date>
    HIDPROBE load usbd.irx (26241 bytes): id N, result 0
    nthid <date> (debug): mode auto, typematic 500 ms / 50 ms
    HIDPROBE load nthid.irx (debug) ...: id N, result 0
    hidmon: RPC server 4e54484d
    HIDPROBE ready: ...
    nthid: d1: attached: usbd id 1, port 1, 046d:c52b, 3 HID interface(s) of 3
    nthid: d1 device: USB 2.00, class 00/00/00, ep0 8 bytes, id 046d:c52b, ...
    nthid: d1 config: ... / interface 0 ... / HID ... / endpoint 81 IN interrupt ...
    nthid: d1: "Logitech USB Receiver"
    nthid: d1 if0 report descriptor, 59 bytes: / rdesc hex ... / rdesc: items ... / layout ...
    nthid: d1 if0: boot keyboard (03/01/01), boot protocol, endpoint 81 8 bytes every 8 ms; descriptor keyboard
    nthid: d1 if1: boot mouse (03/01/02), boot protocol, endpoint 82 ...; descriptor mouse consumer system ..., report IDs
    nthid: d1 if2: HID (03/00/00), not decoded, endpoint 83 ...; descriptor vendor, report IDs
    nthid: d1: ready
    HIDPROBE device d1  046d:c52b  port 1  "Logitech USB Receiver"
    HIDPROBE   d1  if0 046d:c52b 03/01/01 kbd  boot ...
    HIDPROBE LED test: LEDs 7 (all on for 1 s)       (keyboards with LEDs light up)
    nthid: d1 if1 raw 1 (4 or 8 bytes): ...          (first 200 reports per interface)
    nthid: d1 if1   -> mouse dx 3 dy -1 wheel 0 pan 0 buttons 0
    nthid: d1 if1: report ID 2 with 8 bytes on a boot interface: decoding by the report descriptor now   (if the receiver ignores boot protocol)
    KEYS 1e 9e  = A A-up
    MOUSE dx 14 dy -6 wheel 0 buttons 0  (total 14, -6)
    HIDPROBE PHASE 2: report protocol now. ...
    nthid: d1 if0: now report protocol / nthid: d1 if1: now report protocol
    HIDPROBE summary: ... / HIDPROBE device ... / HIDPROBE API totals: ...
    HIDPROBE END

What to look at: MOUSE lines with motion when the mouse moves (the goal); the `if1` raw report
format in phase 1 (boot: 3-4 bytes; report: `02 ...` 8 bytes); `*` after the mode in the table
= switched by auto; any `failed`, `error` or `lost` line. The config and `rdesc hex` lines are
the real dumps for `test/mkfixtures.py`. TV: device/interface table (mode, report count,
errors), the last 14 events, at the end the summary.
