#!/usr/bin/env python3
"""hidprobe.elf in PCSX2 (mode hid of tools/pcsx2/mkconfigs.sh: USB HID keyboard + HID mouse) with
host input by XTEST, and checks of what the nthid API gave the EE (KEYS / MOUSE lines).

  pcsx2test.py [--bin stock|patched] [--out DIR]

Phase 1 (probe in auto mode = boot protocol): keys incl. E0 keys, Caps Lock (LED), typematic,
mouse motion and buttons, keys and mouse together. Phase 2 (report protocol): keys and mouse again.
Log: DIR/pcsx2.log, TV picture: DIR/tv-*.png. Exit code 0 = all checks pass.
"""
import argparse, ctypes, os, re, subprocess, sys, time
sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
NTHID = os.path.dirname(HERE)
ROOT = os.path.abspath(os.path.join(NTHID, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools", "pcsx2"))
sys.path.insert(0, os.path.join(ROOT, "iop", "tools"))
import visual  # noqa: E402
import runelf  # noqa: E402
import live  # noqa: E402

TS = re.compile(r"^\[ *[0-9.]+\] *")


class Log:
    def __init__(self, path):
        self.path, self.pos, self.buf, self.lines = path, 0, "", []

    def poll(self):
        if not os.path.exists(self.path):
            return
        with open(self.path, errors="replace") as f:
            f.seek(self.pos)
            data = f.read()
            self.pos = f.tell()
        self.buf += data
        *done, self.buf = self.buf.split("\n")
        self.lines += [TS.sub("", x) for x in done]

    def wait(self, text, timeout=60, start=0):
        t = time.time()
        while time.time() - t < timeout:
            self.poll()
            for i in range(start, len(self.lines)):
                if text in self.lines[i]:
                    return i
            time.sleep(0.1)
        return -1


def key_bytes(lines):
    out = []
    for ln in lines:
        m = re.match(r"KEYS((?: [0-9a-f]{2})+)  =", ln)
        if m:
            out += [int(x, 16) for x in m.group(1).split()]
    return out


def mouse(lines):
    dx = dy = 0
    btn = set()
    for ln in lines:
        m = re.match(r"MOUSE dx (-?\d+) dy (-?\d+) wheel (-?\d+) buttons ([0-9a-f]+)", ln)
        if m:
            dx += int(m.group(1))
            dy += int(m.group(2))
            btn.add(int(m.group(4), 16))
    return dx, dy, btn


class Test:
    def __init__(self, kb, log, out):
        self.kb, self.log, self.out = kb, log, out
        self.x = kb.xtst
        self.x.XTestFakeRelativeMotionEvent.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_ulong]
        self.x.XTestFakeButtonEvent.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_int, ctypes.c_ulong]
        self.fails = 0
        self.results = []

    def code(self, ks):
        c = self.kb.x11.XKeysymToKeycode(self.kb.dpy, self.kb.x11.XStringToKeysym(ks.encode()))
        if not c:
            raise ValueError("no keycode for " + ks)
        return c

    def key(self, ks, down):
        self.x.XTestFakeKeyEvent(self.kb.dpy, self.code(ks), 1 if down else 0, 0)
        self.kb.x11.XFlush(self.kb.dpy)

    def tap(self, *keys, hold=0.12):
        for k in keys[:-1]:
            self.key(k, True)
            time.sleep(0.1)
        self.key(keys[-1], True)
        time.sleep(hold)
        self.key(keys[-1], False)
        for k in reversed(keys[:-1]):
            time.sleep(0.1)
            self.key(k, False)

    def move(self, dx, dy, steps=4):
        for _ in range(steps):
            self.x.XTestFakeRelativeMotionEvent(self.kb.dpy, int(dx / steps), int(dy / steps), 0)
            self.kb.x11.XFlush(self.kb.dpy)
            time.sleep(0.05)

    def button(self, n, down):
        self.x.XTestFakeButtonEvent(self.kb.dpy, n, 1 if down else 0, 0)
        self.kb.x11.XFlush(self.kb.dpy)

    def click(self, n):
        self.button(n, True)
        time.sleep(0.15)
        self.button(n, False)

    def record(self, name, ok, detail):
        self.results.append((name, ok, detail))
        if not ok:
            self.fails += 1
        print("pcsx2test: %-34s %s  %s" % (name, "PASS" if ok else "FAIL", detail), flush=True)

    def step(self, name, action, check, settle=0.8):
        self.log.poll()
        i0 = len(self.log.lines)
        action()
        time.sleep(settle)
        self.log.poll()
        lines = self.log.lines[i0:]
        ok, detail = check(lines)
        self.results.append((name, ok, detail))
        if not ok:
            self.fails += 1
        print("pcsx2test: %-34s %s  %s" % (name, "PASS" if ok else "FAIL", detail), flush=True)


def led_check(log, start):
    """the probe's LED test after start: SET_REPORT ok for LEDs 7 and for the value after it"""
    log.poll()
    lines = log.lines[start:]
    on = any(re.search(r"nthid: d\d if\d: LEDs 7 sent \(SET_REPORT ok\)", ln) for ln in lines)
    back = [ln for ln in lines if re.search(r"nthid: d\d if\d: LEDs [0-6] sent \(SET_REPORT ok\)", ln)]
    fail = [ln for ln in lines if "SET_REPORT(LEDs) failed" in ln]
    return on and back and not fail, "LEDs 7: %s, back: %s%s" % ("ok" if on else "MISSING", "ok" if back else "MISSING",
                                                               ", " + fail[0] if fail else "")


def want_keys(*seq):
    def chk(lines):
        got = key_bytes(lines)
        return got == list(seq), " ".join("%02x" % b for b in got)
    return chk


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--bin", default="stock")
    ap.add_argument("--out", default=os.path.join(NTHID, "logs", "pcsx2test"))
    a = ap.parse_args()
    out = os.path.abspath(a.out)
    os.makedirs(out, exist_ok=True)
    elf = os.path.join(NTHID, "probe", "hidprobe.elf")
    datadir = os.path.join(ROOT, "tools", "pcsx2", "data-hid")
    if not os.path.isdir(datadir):
        sys.exit("no %s: run tools/pcsx2/mkconfigs.sh" % datadir)
    snaps = os.path.join(datadir, "PCSX2", "snaps")
    os.makedirs(snaps, exist_ok=True)
    for f in os.listdir(snaps):
        os.remove(os.path.join(snaps, f))
    logpath = os.path.join(out, "pcsx2.log")
    if os.path.exists(logpath):
        os.remove(logpath)
    binary = os.path.abspath(runelf.BINARIES.get(a.bin, a.bin))
    xvfb, display = runelf.start_xvfb()
    env = dict(os.environ, DISPLAY=display, LIBGL_ALWAYS_SOFTWARE="1", QT_QPA_PLATFORM="xcb")
    proc = subprocess.Popen([binary, "-datapath", datadir, "-batch", "-nogui", "-logfile", logpath, "-elf", elf],
                            env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    rc = 1
    try:
        log = Log(logpath)
        if log.wait("HIDPROBE ready", 90) < 0 or log.wait("nthid: d2: ready", 20) < 0:
            print("pcsx2test: probe not ready")
            return 1
        kb = visual.Keyboard(display)
        time.sleep(1)
        kb.focus_display()
        time.sleep(0.5)
        t = Test(kb, log, out)
        i_ready = len(log.lines)
        # phase 1: auto (boot protocol)
        t.step("A", lambda: t.tap("a"), want_keys(0x1e, 0x9e))
        t.step("Shift+B", lambda: t.tap("Shift_L", "b"), want_keys(0x2a, 0x30, 0xb0, 0xaa))
        t.step("Right (E0)", lambda: t.tap("Right"), want_keys(0xe0, 0x4d, 0xe0, 0xcd))
        t.step("Home", lambda: t.tap("Home"), want_keys(0xe0, 0x47, 0xe0, 0xc7))
        t.step("Delete", lambda: t.tap("Delete"), want_keys(0xe0, 0x53, 0xe0, 0xd3))
        t.step("Insert", lambda: t.tap("Insert"), want_keys(0xe0, 0x52, 0xe0, 0xd2))
        t.step("Page Up", lambda: t.tap("Prior"), want_keys(0xe0, 0x49, 0xe0, 0xc9))
        t.step("KP /", lambda: t.tap("KP_Divide"), want_keys(0xe0, 0x35, 0xe0, 0xb5))
        t.step("End / Down / Left / Up / PgDn", lambda: [t.tap(k) for k in ("End", "Down", "Left", "Up", "Next")],
               want_keys(0xe0, 0x4f, 0xe0, 0xcf, 0xe0, 0x50, 0xe0, 0xd0, 0xe0, 0x4b, 0xe0, 0xcb, 0xe0, 0x48, 0xe0, 0xc8,
                         0xe0, 0x51, 0xe0, 0xd1))
        # not in PCSX2 (no HID report from its hidkbd): KP_Enter, Caps_Lock; Control_R arrives as left Ctrl
        t.step("Ctrl+Alt+Delete", lambda: t.tap("Control_L", "Alt_L", "Delete"),
               want_keys(0x1d, 0x38, 0xe0, 0x53, 0xe0, 0xd3, 0xb8, 0x9d))
        t.step("F1 / Esc / Enter", lambda: (t.tap("F1"), t.tap("Escape"), t.tap("Return")),
               want_keys(0x3b, 0xbb, 0x01, 0x81, 0x1c, 0x9c))

        # Caps/Num/Scroll Lock give no HID report in PCSX2: the probe's own LED test is checked instead

        def typematic(lines):
            got = key_bytes(lines)
            n = got.count(0x2d)
            ok = got[:1] == [0x2d] and got[-1:] == [0xad] and set(got) == {0x2d, 0xad} and 16 <= n <= 23
            return ok, "%d makes of X in 1.5 s (1 + repeats; expected about 21), then break" % n
        t.step("typematic (X held 1.5 s)", lambda: t.tap("x", hold=1.5), typematic)

        def mchk(sx, sy, btns):
            def chk(lines):
                dx, dy, b = mouse(lines)
                got = key_bytes(lines)
                ok = (sx == 0 and dx == 0 or sx * dx > 0) and (sy == 0 and dy == 0 or sy * dy > 0) and btns <= b
                return ok and not got, "motion %d,%d buttons seen %s%s" % (dx, dy, sorted(b), " keys!" if got else "")
            return chk
        t.step("mouse right", lambda: t.move(60, 0), mchk(1, 0, set()))
        t.step("mouse down-left", lambda: t.move(-40, 40), mchk(-1, 1, set()))
        t.step("mouse up", lambda: t.move(0, -60), mchk(0, -1, set()))
        t.step("left click", lambda: t.click(1), mchk(0, 0, {1, 0}))
        t.step("right click", lambda: t.click(3), mchk(0, 0, {2, 0}))
        t.step("middle click", lambda: t.click(2), mchk(0, 0, {4, 0}))
        t.step("drag (left held + move)", lambda: (t.button(1, True), t.move(40, 20), t.button(1, False)),
               mchk(1, 1, {1, 0}))

        def both(lines):
            got = key_bytes(lines)
            dx, dy, b = mouse(lines)
            ok = got[:1] == [0x2a] and got[-1:] == [0xaa] and dx > 0 and 1 in b
            return ok, "keys %s, motion %d,%d, buttons %s" % (" ".join("%02x" % x for x in got), dx, dy, sorted(b))
        t.step("Shift held + move + click", lambda: (t.key("Shift_L", True), time.sleep(0.2), t.move(50, 0), t.click(1),
                                                    time.sleep(0.2), t.key("Shift_L", False)), both)
        t.record("LEDs on/off (boot protocol)", *led_check(log, i_ready))
        live.shot(kb, snaps, os.path.join(out, "tv-phase1.png"))
        # phase 2: report protocol
        if log.wait("HIDPROBE PHASE 2", 60) < 0:
            print("pcsx2test: no phase 2")
            return 1
        log.wait("nthid: d1 if0: now report protocol", 10)
        log.wait("nthid: d2 if0: now report protocol", 10)
        time.sleep(0.5)
        i_p2 = len(log.lines)
        t.step("report: A", lambda: t.tap("a"), want_keys(0x1e, 0x9e))
        t.step("report: Shift+Right", lambda: t.tap("Shift_L", "Right"), want_keys(0x2a, 0xe0, 0x4d, 0xe0, 0xcd, 0xaa))
        t.step("report: typematic", lambda: t.tap("x", hold=1.5), typematic)
        t.step("report: mouse right-down", lambda: t.move(60, 30), mchk(1, 1, set()))
        t.step("report: mouse left-up", lambda: t.move(-60, -30), mchk(-1, -1, set()))
        t.step("report: left + right click", lambda: (t.click(1), time.sleep(0.2), t.click(3)), mchk(0, 0, {1, 2, 0}))
        t.step("report: Shift + move + click", lambda: (t.key("Shift_L", True), time.sleep(0.2), t.move(50, 0),
                                                       t.click(1), time.sleep(0.2), t.key("Shift_L", False)), both)
        t.record("LEDs on/off (report protocol)", *led_check(log, i_p2))
        if log.wait("HIDPROBE END", 60) < 0:
            print("pcsx2test: no END")
            return 1
        time.sleep(1)
        live.shot(kb, snaps, os.path.join(out, "tv-end.png"))
        log.poll()
        errs = [ln for ln in log.lines if "nthid:" in ln and ("error" in ln or "failed" in ln or "lost" in ln)]
        for ln in errs[:10]:
            print("pcsx2test: nthid problem line: " + ln)
        summ = [ln for ln in log.lines if ln.startswith("HIDPROBE")][-8:]
        for ln in summ:
            print("pcsx2test: " + ln)
        print("pcsx2test: %d steps, %d failed%s" % (len(t.results), t.fails, ", nthid error lines" if errs else ""))
        rc = 0 if t.fails == 0 and not errs else 1
    finally:
        runelf.stop(proc)
        runelf.stop(xvfb, 2)
    return rc


if __name__ == "__main__":
    sys.exit(main())
