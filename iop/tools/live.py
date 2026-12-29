#!/usr/bin/env python3
"""Runs ps2arc in the patched PCSX2 with a window (Xvfb): screenshots, host key presses and mouse
input (XTEST, into PCSX2's USB HID keyboard and mouse) driven by the log and by the screen.

  live.py ELF --mode MODE --steps STEPS [--out DIR] [--until TEXT] [--timeout SECS]
          [--pine SLOT] [--every SECS] [--control FILE]

Log steps (wait for a log TEXT first; matched after the PCSX2 time stamp), done in order:
  key TEXT => KEY KEY ...    keys are X keysym names (Return, Next, F8, Up, a, ...); "*N" repeats,
                             "+S" waits S seconds before the next key
  shot TEXT => NAME          screenshot (the mode's screenshot hotkey is Pause) to DIR/NAME.png
  wait TEXT                  only waits for TEXT
  repeat TEXT => KEYS until STOP   sends KEYS for each line with TEXT, until a line with STOP
Screen steps (need --pine: the frame buffer is read from EE memory), done in order after the
previous step, without a log trigger:
  @wait TEXT [| TEXT2 ...]   waits until one of the texts (MS Sans Serif 8) is on the screen
  @gone TEXT                 waits until the text is not on the screen
  @maybe S TEXT => KEYS      if TEXT appears within S seconds, sends KEYS; else goes on
  @click TEXT                moves the pointer to the centre of TEXT and clicks (left button)
  @dclick TEXT / @rclick TEXT   double click / right click
  @point X Y                 moves the pointer to the frame buffer pixel X, Y
  @clickat X Y               moves the pointer to X, Y and clicks
  @key KEYS                  as "key" (also chords: ctrl+Escape, alt+F4, ctrl+alt+Delete)
  @type TEXT                 types TEXT (US layout; \\n = Return, \\t = Tab)
  @shot NAME                 exact frame buffer picture DIR/NAME.png (640x448, 640x480 or 704x480: the NT mode)
  @gsshot NAME               PCSX2 screenshot of the GS output (what the TV shows) to DIR/NAME.png
  @sleep S                   waits S seconds
  @hold KEY S                holds a host key for S seconds (gamepad keys in mode patched-pad)
  @wheel N                   turns the mouse wheel N notches (+ = away from the user, X button 4)
  @find TEXT                 prints where TEXT is (or "not found")
  @pixel X Y[, X Y ...]      prints frame buffer pixels: raw value (16 bpp) or palette index, and RGB
  @cursor                    prints the pointer position found in the frame buffer
  @log TEXT                  waits for a log line with TEXT
  @ocr NAME X Y W H CHARS    reads text in the box, prints "live: ocr NAME = ..." (CHARS: glyph set)
  @stats                     full firmware statistics dump ("STAT| " lines): writes the firmware
                             word stats_request over PINE
  @wdreport                  firmware watchdog report by hand (as pad START+SELECT): writes 2 to
                             stats_request over PINE; the same step again hides the report
  @fbcheck NAME              GS output (PCSX2 screenshot) == frame buffer through the CLUT, pixel
                             for pixel (1:1 picture only; heartbeat bars left out; 720p: top 5 bits
                             of each colour); skipped when the frame buffer changes during the
                             check; totals at the end
  @wiggle N [MS]             N pointer moves in a square (8 counts each), MS ms apart (default 30)
  @move DX DY N              N relative pointer moves of (DX, DY) counts, 50 ms apart
  @rate S                    moves the pointer for S seconds (one move per 10 ms) and prints the
                             MOU| packets per second (PS2MOUSELOG=1) and the fb upload counters
  @end                       ends the run with success
--every S: one frame buffer picture every S seconds (DIR/auto-NNNN.png and DIR/latest.png).
--gameargs ARGS: PCSX2 -gameargs (argv[1..] of the ELF; pendrive mode: bootdir=mass:/PS2NT/).
--bin B: PCSX2 binary (patched, patched-devel for the SPU2 WAV dumps of the *-snd modes, or a path).
--drop REGEX: PCSX2 log lines matching REGEX stay out of DIR/live.log (the log goes through a FIFO;
e.g. COP0_TLBWR: programs with heavy TLB use write gigabytes of these lines).
--control FILE: lines appended to FILE are run as screen steps (interactive use); "@skip" drops
the step the steps file waits on, "@quit" ends the run.
The log goes to DIR/live.log, PCSX2's stderr to DIR/pcsx2.err.
"""
import argparse, os, re, signal, subprocess, sys, time, ctypes
sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools", "pcsx2"))
sys.path.insert(0, HERE)
import visual  # noqa: E402
import runelf  # noqa: E402
import guilib  # noqa: E402

SHOT_KEY = "Pause"
SHIFTED = {'~': '`', '!': '1', '@': '2', '#': '3', '$': '4', '%': '5', '^': '6', '&': '7', '*': '8',
           '(': '9', ')': '0', '_': 'minus', '+': 'equal', '{': 'bracketleft', '}': 'bracketright',
           '|': 'backslash', ':': 'semicolon', '"': 'apostrophe', '<': 'comma', '>': 'period', '?': 'slash'}
PLAIN = {' ': 'space', '`': 'grave', '-': 'minus', '=': 'equal', '[': 'bracketleft', ']': 'bracketright',
         '\\': 'backslash', ';': 'semicolon', "'": 'apostrophe', ',': 'comma', '.': 'period', '/': 'slash',
         '\n': 'Return', '\t': 'Tab'}
MODS = {"ctrl": "Control_L", "alt": "Alt_L", "shift": "Shift_L"}


def shot(kb, snaps, out):
    kb.focus_display()
    before = set(os.listdir(snaps))
    kb.press(SHOT_KEY)
    for _ in range(80):
        new = [x for x in os.listdir(snaps) if x not in before and x.endswith(".png")]
        if new:
            p = os.path.join(snaps, new[0])
            sz = -1
            while os.path.getsize(p) != sz:
                sz = os.path.getsize(p)
                time.sleep(0.2)
            w, h, rows = visual.read_png(p)
            if h <= 256:
                rows = [r for r in rows for _ in (0, 1)]
                h *= 2
            visual.write_png(out, w, h, rows)
            os.remove(p)
            return True
        time.sleep(0.1)
    return False


def log_filter(fifo, path, drop):
    """copies the PCSX2 log from FIFO to PATH without the lines that match DROP (and the empty
    time-stamp-only line after each, written by a format with its own new line)"""
    import threading
    empty = re.compile(r"^\[\s*[0-9.]+\]\s*$")

    def run():
        with open(fifo, "rb") as src, open(path, "wb", buffering=0) as dst:
            skip = False
            for ln in src:
                if skip and empty.match(ln.decode("latin-1")):
                    skip = False
                    continue
                skip = bool(drop.search(ln.decode("latin-1")))
                if not skip:
                    dst.write(ln)
    threading.Thread(target=run, daemon=True).start()


def parse(path):
    steps = []
    for ln in open(path):
        ln = ln.rstrip("\n")
        if not ln.strip() or ln.lstrip().startswith("#"):
            continue
        if ln.startswith("@"):
            kind, _, rest = ln[1:].partition(" ")
            steps.append(("@" + kind, rest.strip(), ""))
            continue
        kind, rest = ln.split(" ", 1)
        if "=>" in rest:
            text, arg = rest.split("=>", 1)
        else:
            text, arg = rest, ""
        steps.append((kind, text.strip(), arg.strip()))
    return steps


class Mouse:
    """Relative pointer input on the X display. PCSX2 grabs the pointer for its USB mouse
    (relative mode): each XTEST motion event becomes one HID report delta."""

    def __init__(self, kb):
        self.kb = kb
        x = kb.xtst
        x.XTestFakeRelativeMotionEvent.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_ulong]
        x.XTestFakeButtonEvent.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_int, ctypes.c_ulong]

    def move(self, dx, dy):
        self.kb.xtst.XTestFakeRelativeMotionEvent(self.kb.dpy, int(dx), int(dy), 0)
        self.kb.x11.XFlush(self.kb.dpy)

    def button(self, n, down):
        self.kb.xtst.XTestFakeButtonEvent(self.kb.dpy, n, 1 if down else 0, 0)
        self.kb.x11.XFlush(self.kb.dpy)


class Run:
    def __init__(self, a, kb, logpath, out):
        self.a, self.kb, self.out = a, kb, out
        self.logpath, self.pos, self.buf = logpath, 0, ""
        self.t0 = time.time()
        self.lines = []          # log lines not yet looked at by screen steps
        self.pending = []        # log lines not yet looked at by log steps
        self.mou = []            # MOU| packets seen
        self.pine = guilib.Pine(a.pine) if a.pine else None
        self.clut_va = None
        self.fbh_va = None
        self.mouse = Mouse(kb)
        self.font = None
        self.nshot = 0
        self.last_every = 0

    def say(self, s):
        print("live: %6.0f s: %s" % (time.time() - self.t0, s), flush=True)

    def poll_log(self):
        if not os.path.exists(self.logpath):
            return []
        with open(self.logpath, errors="replace") as f:
            f.seek(self.pos)
            self.buf += f.read()
            self.pos = f.tell()
        lines = self.buf.split("\n")
        self.buf = lines.pop()
        out = [re.sub(r"^\[\s*[\d.]+\]\s*", "", ln) for ln in lines]
        for t in out:
            m = re.match(r"MOU\| (-?\d+) (-?\d+) ([0-9a-f]+)", t)
            if m:
                self.mou.append((int(m.group(1)), int(m.group(2)), int(m.group(3), 16)))
            m = re.search(r"ARC: clut (0x[0-9a-f]+)", t)
            if m:
                self.clut_va = int(m.group(1), 16)
        self.lines += out
        self.pending += out
        return out

    def fw_symbol(self, name):
        nm = os.path.join(ROOT, "tools", "mips64r5900el-ps2-elf-nm")
        fw = os.path.join(os.path.dirname(os.path.abspath(self.a.elf)), "ps2arc-fw.elf")
        if not os.path.exists(fw):
            fw = os.path.join(ROOT, "firmware", "build", "ps2arc-fw.elf")
        o = subprocess.run([nm, fw], capture_output=True, text=True).stdout
        m = re.search(r"^([0-9a-f]+) . %s$" % name, o, re.M)
        return int(m.group(1), 16)

    def frame(self):
        if self.clut_va is None:
            self.clut_va = self.fw_symbol("clut_mem")
        if self.fbh_va is None:
            self.fbh_va, self.fbw_va, self.fbbpp_va = [], 0, 0
            for n in ("fb_h", "fb_w", "fb_bpp"):
                try:
                    self.fbh_va.append(self.fw_symbol(n))
                except AttributeError:
                    self.fbh_va.append(0)
            self.fbh_va, self.fbw_va, self.fbbpp_va = self.fbh_va
        for _ in range(5):
            try:
                return guilib.grab(self.pine, self.clut_va, self.fbh_va, self.fbw_va, self.fbbpp_va)
            except (OSError, IOError) as e:
                self.say("pine: %s" % e)
                time.sleep(2)
        raise IOError("PINE does not answer")

    FBSTAT = ("uploads skipped vblanks ticks_used full partial idle tiles scans scan_sum scan_max scan_last "
              "qw_sum start_sum start_max dma_first dst_x dst_y dst_w dst_h ptr_on ptr_moves ptr_shapes ptr_x ptr_y").split()

    def fbstat(self):
        va = self.fw_symbol("fb_stat")
        n = 4 * len(self.FBSTAT)
        raw = self.pine.read(va, (n + 15) & ~15)[:n]
        return dict(zip(self.FBSTAT, __import__("struct").unpack("<%dI" % len(self.FBSTAT), raw)))

    def fbcheck(self, name):
        """GS output == frame buffer through the CLUT (1:1 pictures)"""
        if not hasattr(self, "fbc"):
            self.fbc = [0, 0, 0]
        import struct
        tva = self.fw_symbol("fb_test")
        self.pine._call(struct.pack("<BII", 6, tva, 1), 0)
        t = time.time()
        while self.pine.read32(tva) not in (3, 4) and time.time() - t < 20:
            time.sleep(0.05)
        held = self.pine.read32(tva) == 3
        a = self.frame()
        st = self.fbstat()
        path = os.path.join(self.out, name + ".png")
        ok = shot(self.kb, self.snaps, path)
        b = self.frame()
        if self.pine.read32(tva) != 3:
            held = False
        self.pine._call(struct.pack("<BII", 6, tva, 0), 0)
        if not held:
            self.say("fbcheck %s: NT was not held for the whole check" % name)
        if not ok:
            self.say("fbcheck %s: GS picture FAILED" % name)
            return True
        if a.pix != b.pix or a.clut != b.clut or a.raw != b.raw:
            self.fbc[1] += 1
            self.say("fbcheck %s: frame buffer changed during the check: skipped" % name)
            return True
        fbw, fbh = a.w, a.h
        if st["dst_w"] != fbw or st["dst_h"] != fbh:
            self.say("fbcheck %s: picture is scaled (%dx%d of %dx%d): not checked" % (name, st["dst_w"], st["dst_h"], fbw, fbh))
            return True
        w, h, rows = visual.read_png(path)
        x0, y0 = st["dst_x"], st["dst_y"]
        # VIDEO_Y moves the GS picture by whole lines (DISPLAY DY); PCSX2's screenshot shows it
        cfg = os.path.join(os.path.dirname(os.path.abspath(self.a.elf)), "PS2NT.CFG")
        if os.path.exists(cfg):
            m = re.search(r"^VIDEO_Y=(-?\d+)", open(cfg, errors="replace").read(), re.M)
            if m and h <= 480:
                y0 += int(m.group(1))
        # 720p (1280 wide): PSMCT16 display buffer, 5 bits per colour
        m = 0xf8 if w > 704 else 0xff
        bad, first = 0, None
        hb = (x0 + 48, y0 + 28, x0 + 48 + 128, y0 + 28 + 24)
        px, py = st["ptr_x"] - (1 << 32 if st["ptr_x"] >= 1 << 31 else 0), st["ptr_y"] - (1 << 32 if st["ptr_y"] >= 1 << 31 else 0)
        pr = (x0 + px, y0 + py, x0 + px + 32, y0 + py + 32) if st["ptr_on"] else (0, 0, 0, 0)
        diff = []
        for y in range(fbh):
            gy = y + y0
            if gy >= h:
                break
            line = rows[gy]
            src = a.rgb_row(y)
            for x in range(min(fbw, w - x0)):
                gx = x + x0
                if hb[0] <= gx < hb[2] and hb[1] <= gy < hb[3]:
                    continue
                if pr[0] <= gx < pr[2] and pr[1] <= gy < pr[3]:
                    continue
                c = src[x]
                if tuple(v & m for v in line[gx][:3]) != (c[0] & m, c[1] & m, c[2] & m):
                    bad += 1
                    if first is None:
                        first = (x, y)
                    if len(diff) < 20000:
                        diff.append((gx, gy))
        self.fbc[0] += 1
        self.fbc[2] += bad
        if bad:
            from PIL import Image
            im = Image.new("RGB", (w, h))
            for x, y in diff:
                im.putpixel((x, y), (255, 0, 0))
            im.save(os.path.join(self.out, name + "-diff.png"))
        self.say("fbcheck %s: GS %dx%d, picture %dx%d %d bpp at %d,%d: %d mismatching pixels%s; uploads %d (full %d partial %d "
                 "idle %d), scan avg %d cycles%s" % (name, w, h, fbw, fbh, 16 if a.raw is not None else 8, x0, y0, bad, " (first at %d,%d)" % first if first else "",
                                                     st["uploads"], st["full"], st["partial"], st["idle"],
                                                     st["scan_sum"] // max(1, st["scans"]),
                                                     "; hardware pointer at %d,%d (%d moves, %d shapes)" % (
                                                         px, py, st["ptr_moves"], st["ptr_shapes"]) if st["ptr_on"] else ""))
        return True

    def get_font(self):
        if self.font is None:
            self.font = guilib.nt_font(ROOT)
        return self.font

    def find(self, f, text):
        for t in text.split("|"):
            t = t.strip()
            bold = t.startswith("*")
            h = guilib.find_text(f, self.get_font(), t.lstrip("*"), bold=bold)
            if h:
                return h[0]
        return None

    def tick(self):
        """log polling and periodic pictures while a step waits"""
        self.poll_log()
        if self.a.every and self.pine and time.time() - self.last_every >= self.a.every:
            self.last_every = time.time()
            try:
                f = self.frame()
                f.save(os.path.join(self.out, "auto-%04d.png" % self.nshot))
                f.save(os.path.join(self.out, "latest.png"))
                self.nshot += 1
            except Exception as e:  # noqa: BLE001
                self.say("auto picture failed: %s" % e)
        time.sleep(0.3)

    def wait_mou(self, n0, timeout=60):
        t = time.time()
        while len(self.mou) <= n0 and time.time() - t < timeout:
            self.tick()
        return len(self.mou) > n0

    def hw_cursor(self):
        """position of the hardware pointer (VIDEO_HWPOINTER=1; not in the frame buffer), or None"""
        try:
            st = self.fbstat()
        except Exception:  # noqa: BLE001
            return None
        if not st["ptr_on"] or st["ptr_x"] == 0x8000 and st["ptr_y"] == 0x8000:
            return None
        s = lambda v: v - (1 << 32) if v >= 1 << 31 else v  # noqa: E731
        return (s(st["ptr_x"]), s(st["ptr_y"]))

    def cursor(self, f):
        c = guilib.find_cursor(f)
        return c if c is not None else self.hw_cursor()

    def point(self, x, y):
        for it in range(40):
            f = self.frame()
            c = self.cursor(f)
            if c is None:
                n0 = len(self.mou)
                for _ in range(8):
                    self.mouse.move(-120, -120)
                    time.sleep(0.05)
                self.wait_mou(n0)
                time.sleep(1)
                continue
            dx, dy = x - c[0], y - c[1]
            if dx == 0 and dy == 0:
                return True
            # NT 4 acceleration (MouseSpeed 1, threshold 6): counts above 6 move twice as far
            sx = dx if abs(dx) <= 6 else max(-60, min(60, int(dx / 2)))
            sy = dy if abs(dy) <= 6 else max(-60, min(60, int(dy / 2)))
            n0 = len(self.mou)
            self.mouse.move(sx, sy)
            if not self.wait_mou(n0):
                self.say("no MOU| packet after a move")
            time.sleep(0.5)
        self.say("point %d %d: not reached" % (x, y))
        return False

    def click(self, n=1, button=1):
        for _ in range(n):
            for down in (True, False):
                n0 = len(self.mou)
                self.mouse.button(button, down)
                self.wait_mou(n0)
            time.sleep(0.05)

    def keys(self, arg):
        self.kb.focus_display()
        for k in arg.split():
            if k.startswith("+"):
                time.sleep(float(k[1:]))
                continue
            n = 1
            if "*" in k:
                k, n = k.split("*")
                n = int(n)
            for _ in range(n):
                self.chord(k)
                time.sleep(0.3)

    def chord(self, k):
        parts = k.split("+") if "+" in k and len(k) > 1 else [k]
        mods = [MODS.get(p, p) for p in parts[:-1]]
        kc = self.kb.x11.XKeysymToKeycode
        sk = self.kb.x11.XStringToKeysym
        for m in mods:
            self.kb.xtst.XTestFakeKeyEvent(self.kb.dpy, kc(self.kb.dpy, sk(m.encode())), 1, 0)
            self.kb.x11.XFlush(self.kb.dpy)
            time.sleep(0.15)
        self.kb.press(parts[-1], self.a.hold)
        for m in reversed(mods):
            time.sleep(0.15)
            self.kb.xtst.XTestFakeKeyEvent(self.kb.dpy, kc(self.kb.dpy, sk(m.encode())), 0, 0)
            self.kb.x11.XFlush(self.kb.dpy)

    def type(self, text):
        self.kb.focus_display()
        text = text.replace("\\n", "\n").replace("\\t", "\t")
        for ch in text:
            if ch in SHIFTED:
                self.chord("shift+" + SHIFTED[ch])
            elif ch.isalpha() and ch.isupper():
                self.chord("shift+" + ch.lower())
            elif ch in PLAIN:
                self.chord(PLAIN[ch])
            else:
                self.chord(ch)
            time.sleep(0.2)

    def screen_step(self, kind, arg):
        """True when done, False to try again later, None when the run should stop."""
        if kind == "@wait":
            h = self.find(self.frame(), arg)
            if h:
                self.say("seen %r at %d,%d" % (arg, h[0], h[1]))
            return bool(h)
        if kind == "@maybe":
            secs, rest = arg.split(None, 1)
            text, keys = [x.strip() for x in rest.split("=>", 1)]
            if not hasattr(self, "maybe_t0"):
                self.maybe_t0 = time.time()
            if self.find(self.frame(), text):
                del self.maybe_t0
                self.say("maybe: seen %r" % text)
                self.keys(keys)
                return True
            if time.time() - self.maybe_t0 > float(secs):
                del self.maybe_t0
                self.say("maybe: %r not seen" % text)
                return True
            return False
        if kind == "@gone":
            return not self.find(self.frame(), arg)
        if kind in ("@click", "@dclick", "@rclick"):
            h = self.find(self.frame(), arg)
            if not h:
                return False
            self.point(h[0] + h[2] // 2, h[1] + h[3] // 2)
            self.click(2 if kind == "@dclick" else 1, 3 if kind == "@rclick" else 1)
            self.say("%s %r at %d,%d" % (kind[1:], arg, h[0], h[1]))
            return True
        if kind == "@clickat":
            x, y = arg.split()
            self.point(int(x), int(y))
            self.click()
            self.say("clicked at %s,%s" % (x, y))
            return True
        if kind == "@point":
            x, y = arg.split()
            return self.point(int(x), int(y)) or True
        if kind == "@key":
            self.keys(arg)
            self.say("keys %s" % arg)
            return True
        if kind == "@type":
            self.type(arg)
            self.say("typed %r" % arg)
            return True
        if kind == "@shot":
            self.frame().save(os.path.join(self.out, arg + ".png"))
            self.say("picture %s" % arg)
            return True
        if kind == "@gsshot":
            ok = shot(self.kb, self.snaps, os.path.join(self.out, arg + ".png"))
            self.say("GS picture %s: %s" % (arg, "ok" if ok else "FAILED"))
            return True
        if kind == "@pixel":
            f = self.frame()
            for xy in arg.split(","):
                x, y = (int(v) for v in xy.split())
                raw = f.raw[y * f.w + x] if f.raw is not None else f.at(x, y)
                self.say("pixel %d,%d: %s %s -> rgb %s" % (x, y, "16 bpp" if f.raw is not None else "index",
                                                            "%04x" % raw if f.raw is not None else raw, f.rgb(x, y)))
            return True
        if kind == "@hold":
            k, sec = arg.split()
            self.kb.focus_display()
            self.kb.press(k, float(sec))
            self.say("held %s for %s s" % (k, sec))
            return True
        if kind == "@wheel":
            n = int(arg)
            self.kb.focus_display()
            for _ in range(abs(n)):
                self.mouse.button(4 if n > 0 else 5, True)
                time.sleep(0.05)
                self.mouse.button(4 if n > 0 else 5, False)
                time.sleep(0.15)
            self.say("wheel %d" % n)
            return True
        if kind == "@find":
            h = self.find(self.frame(), arg)
            self.say("find %r: %s" % (arg, "%d,%d" % h[:2] if h else "not found"))
            return True
        if kind == "@cursor":
            self.say("cursor at %s" % (self.cursor(self.frame()),))
            return True
        if kind == "@sleep":
            t = time.time()
            while time.time() - t < float(arg):
                self.tick()
            return True
        if kind == "@log":
            for i, t in enumerate(self.lines):
                if arg in t:
                    del self.lines[:i + 1]
                    return True
            self.lines = self.lines[-200:]
            return False
        if kind == "@ocr":
            p = arg.split(None, 5)
            txt = guilib.ocr(self.frame(), self.get_font(), tuple(int(v) for v in p[1:5]), p[5])
            self.say("ocr %s = %r" % (p[0], txt))
            return True
        if kind == "@stats":
            va = self.fw_symbol("stats_request")
            self.pine._call(__import__("struct").pack("<BII", 6, va, 1), 0)
            self.say("statistics requested")
            return True
        if kind == "@wdreport":
            va = self.fw_symbol("stats_request")
            self.pine._call(__import__("struct").pack("<BII", 6, va, 2), 0)
            self.say("watchdog report requested")
            return True
        if kind == "@fbcheck":
            return self.fbcheck(arg)
        if kind == "@wiggle":
            p = arg.split()
            n, ms = int(p[0]), float(p[1]) if len(p) > 1 else 30.0
            d = [(8, 0), (0, 8), (-8, 0), (0, -8)]
            for i in range(n):
                self.mouse.move(*d[(i // 4) % 4])
                time.sleep(ms / 1000)
                if i % 20 == 0:
                    self.poll_log()
            self.say("wiggle %d moves" % n)
            return True
        if kind == "@move":
            dx, dy, n = (int(v) for v in arg.split())
            for _ in range(n):
                self.mouse.move(dx, dy)
                time.sleep(0.05)
            self.poll_log()
            self.say("moved %d x (%d, %d)" % (n, dx, dy))
            return True
        if kind == "@rate":
            secs = float(arg)
            self.poll_log()
            n0, f0, t0 = len(self.mou), self.fbstat(), time.time()
            k = 0
            while time.time() - t0 < secs:
                self.mouse.move(4 if (k // 50) % 2 == 0 else -4, 0)
                k += 1
                time.sleep(0.01)
                if k % 10 == 0:
                    self.poll_log()
            time.sleep(1)
            self.poll_log()
            f1, dt = self.fbstat(), time.time() - t0
            emu = (f1["vblanks"] - f0["vblanks"]) / 59.94 if f1["vblanks"] > f0["vblanks"] else 0
            self.say("rate: %d moves sent in %.1f s; %d MOU| packets to NT; emulated time %.1f s (%d vblanks): "
                     "%.1f packets per emulated second; uploads %d (full %d partial %d idle %d) = %.1f per emulated s"
                     % (k, dt, len(self.mou) - n0, emu, f1["vblanks"] - f0["vblanks"],
                        (len(self.mou) - n0) / emu if emu else 0, f1["uploads"] - f0["uploads"],
                        f1["full"] - f0["full"], f1["partial"] - f0["partial"], f1["idle"] - f0["idle"],
                        (f1["uploads"] - f0["uploads"]) / emu if emu else 0))
            return True
        if kind == "@end":
            if getattr(self, "fbc", None):
                self.say("fbcheck totals: %d checks, %d skipped (frame buffer changing), %d mismatching pixels"
                         % (self.fbc[0], self.fbc[1], self.fbc[2]))
            return None
        self.say("unknown step %s" % kind)
        return True


def main():
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(143))
    ap = argparse.ArgumentParser()
    ap.add_argument("elf")
    ap.add_argument("--mode", default="patched-gui")
    ap.add_argument("--steps", required=True)
    ap.add_argument("--out", default=None)
    ap.add_argument("--until", default=None)
    ap.add_argument("--timeout", type=float, default=3600)
    ap.add_argument("--hold", type=float, default=0.15)
    ap.add_argument("--pine", type=int, default=None, help="PINE slot (default: the one of the data directory; 0: none)")
    ap.add_argument("--every", type=float, default=0)
    ap.add_argument("--control", default=None)
    ap.add_argument("--step-timeout", type=float, default=0, help="seconds per screen step (0: none)")
    ap.add_argument("--attach", default=None, help="X display of a running live.py PCSX2 (DIR/live.log of --out is read)")
    ap.add_argument("--gameargs", default=None, help="PCSX2 -gameargs (arguments for the ELF)")
    ap.add_argument("--bin", default="patched", help="PCSX2 binary: patched, patched-devel (SPU2 WAV dumps) or a path")
    ap.add_argument("--drop", default=None, help="regular expression: PCSX2 log lines to leave out of live.log "
                    "(the log goes through a FIFO), e.g. COP0_TLBWR (heavy TLB use writes gigabytes)")
    a = ap.parse_args()
    out = os.path.abspath(a.out or os.path.join(os.path.dirname(os.path.abspath(a.elf)), "live"))
    os.makedirs(out, exist_ok=True)
    datadir = os.path.join(ROOT, "tools", "pcsx2", "data-" + a.mode)
    if a.pine is None:
        ini = open(os.path.join(datadir, "PCSX2", "inis", "PCSX2.ini"), errors="replace").read()
        m = re.search(r"^PINESlot = (\d+)", ini, re.M)
        a.pine = int(m.group(1)) if m else 0
    snaps = os.path.join(datadir, "PCSX2", "snaps")
    os.makedirs(snaps, exist_ok=True)
    for f in os.listdir(snaps):
        os.remove(os.path.join(snaps, f))
    log = os.path.join(out, "live.log")
    steps = parse(a.steps)
    if a.attach:
        class Running:
            def poll(self):
                return None
        xvfb, display, proc = None, a.attach, Running()
    else:
        if os.path.exists(log):
            os.remove(log)
        binary = os.path.abspath(runelf.BINARIES.get(a.bin, a.bin))
        xvfb, display = runelf.start_xvfb()
        env = dict(os.environ, DISPLAY=display, LIBGL_ALWAYS_SOFTWARE="1", QT_QPA_PLATFORM="xcb")
        # patches/pcsx2/0007: no BIOS call emulation for the system calls of Windows NT
        env.setdefault("PS2NT_SYSCALL_HLE", "0")
        logarg = log
        if a.drop:
            logarg = os.path.join(out, "pcsx2.fifo")
            if os.path.exists(logarg):
                os.remove(logarg)
            os.mkfifo(logarg)
            log_filter(logarg, log, re.compile(a.drop))
        cmd = [binary, "-datapath", datadir, "-batch", "-nogui", "-logfile", logarg]
        if a.gameargs:
            cmd += ["-gameargs", a.gameargs]
        proc = subprocess.Popen(cmd + ["-elf", os.path.abspath(a.elf)], env=env,
                                stdout=subprocess.DEVNULL, stderr=open(os.path.join(out, "pcsx2.err"), "w"))
    rc = 1
    ctl_pos = 0
    if a.control:
        open(a.control, "a").close()
        ctl_pos = os.path.getsize(a.control)
    try:
        kb = visual.Keyboard(display)
        r = Run(a, kb, log, out)
        r.snaps = snaps
        if a.attach and os.path.exists(log):
            r.pos = os.path.getsize(log)
        t0 = r.t0
        step_t = time.time()
        while time.time() - t0 < a.timeout and proc.poll() is None:
            r.poll_log()
            lines, r.pending = r.pending, []
            for text in lines:
                if a.until and a.until in text:
                    rc = 0
                if steps and steps[0][0] == "repeat":
                    keys, stop = steps[0][2].split(" until ", 1)
                    if stop.strip() in text:
                        steps.pop(0)
                    elif steps[0][1] in text:
                        r.keys(keys)
                        r.say("repeat %s" % keys)
                        continue
                while steps and not steps[0][0].startswith("@") and steps[0][1] in text and steps[0][0] != "repeat":
                    kind, trig, arg = steps.pop(0)
                    r.say("%s %r" % (kind, trig))
                    if kind == "shot":
                        time.sleep(1.0)
                        ok = shot(kb, snaps, os.path.join(out, arg + ".png"))
                        r.say("shot %s: %s" % (arg, "ok" if ok else "FAILED"))
                    elif kind == "key":
                        r.keys(arg)
                        r.say("keys sent: %s" % arg)
                    step_t = time.time()
                    r.lines = []
            if steps and steps[0][0].startswith("@"):
                kind, arg, _ = steps[0]
                res = r.screen_step(kind, arg)
                if res is None:
                    rc = 0
                    break
                if res:
                    steps.pop(0)
                    step_t = time.time()
                elif a.step_timeout and time.time() - step_t > a.step_timeout:
                    r.say("step %s %r timed out" % (kind, arg))
                    try:
                        r.frame().save(os.path.join(out, "timeout.png"))
                    except Exception:  # noqa: BLE001
                        pass
                    break
            if a.control and os.path.getsize(a.control) > ctl_pos:
                with open(a.control) as f:
                    f.seek(ctl_pos)
                    new = f.read()
                    ctl_pos = f.tell()
                for ln in new.splitlines():
                    ln = ln.strip()
                    if not ln.startswith("@"):
                        continue
                    if ln == "@skip":  # drops the waiting step of the steps file
                        if steps:
                            r.say("skipped step %s %r" % (steps[0][0], steps[0][1]))
                            steps.pop(0)
                            step_t = time.time()
                        continue
                    if ln == "@quit":
                        rc = 0
                        steps = []
                        a.timeout = 0
                        break
                    kind, _, arg = ln.partition(" ")
                    try:
                        for _ in range(600):
                            if r.screen_step(kind, arg.strip()) is not False:
                                break
                            r.tick()
                    except Exception as e:  # noqa: BLE001
                        r.say("control step failed: %s" % e)
            if rc == 0:
                break
            r.tick()
    finally:
        if xvfb:
            runelf.stop(proc)
            runelf.stop(xvfb, 2)
    print("live: %s after %.0f s, %d steps left (log %s)" % ("done" if rc == 0 else "stopped", time.time() - t0,
                                                            len(steps), log), flush=True)
    return rc


if __name__ == "__main__":
    sys.exit(main())
