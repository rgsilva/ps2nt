#!/usr/bin/env python3
"""Run a PS2 ELF in PCSX2 (software renderer, interpreter) and save screenshots.

  shots.py ELF OUTDIR [--until TEXT] [--every SECS] [--total SECS] [--bin stock|patched|PATH]
  shots.py bios OUTDIR --until TEXT ...     boots the BIOS (OSDSYS) instead of an ELF

Uses data-visual (mkconfigs.sh). Takes a screenshot
(F8) every --every seconds once --until was seen; PNGs go to OUTDIR as shot-NNN.png.
"""
import argparse, hashlib, os, shutil, subprocess, sys, time
sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import runelf
import visual


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("elf"); ap.add_argument("outdir")
    ap.add_argument("--until", default="CP0PROBE END")
    ap.add_argument("--every", type=float, default=4)
    ap.add_argument("--total", type=float, default=200)
    ap.add_argument("--timeout", type=float, default=240)
    ap.add_argument("--bin", default=os.environ.get("PS2NT_PCSX2_BIN", "patched"))
    a = ap.parse_args()
    datadir = os.path.join(HERE, "data-visual")
    if not os.path.isdir(datadir):
        sys.exit("no data-visual; run mkconfigs.sh")
    snaps = os.path.join(datadir, "PCSX2", "snaps")
    os.makedirs(snaps, exist_ok=True)
    for f in os.listdir(snaps):
        os.remove(os.path.join(snaps, f))
    os.makedirs(a.outdir, exist_ok=True)
    binary = os.path.abspath(runelf.BINARIES.get(a.bin, a.bin))
    boot = ["-bios"] if a.elf == "bios" else ["-elf", os.path.abspath(a.elf)]
    log = os.path.join(a.outdir, "run.log")
    if os.path.exists(log): os.remove(log)
    xvfb, display = runelf.start_xvfb()
    env = dict(os.environ, DISPLAY=display, LIBGL_ALWAYS_SOFTWARE="1", QT_QPA_PLATFORM="xcb")
    proc = subprocess.Popen([binary, "-datapath", datadir, "-batch", "-nogui", "-logfile", log] + boot, env=env,
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        kb = visual.Keyboard(display)
        t0, pos, seen, tseen, last, n = time.time(), 0, False, 0, 0, 0
        hashes = set()
        while time.time() - t0 < a.timeout and proc.poll() is None:
            if os.path.exists(log):
                with open(log, errors="replace") as f:
                    f.seek(pos); chunk = f.read(); pos = f.tell()
                if not seen and a.until in chunk:
                    seen, tseen = True, time.time(); print("until seen after %.0fs" % (tseen - t0), flush=True)
            if seen and time.time() - last >= a.every:
                last = time.time()
                if time.time() - tseen > a.total:
                    break
                others = kb.focus_display()
                if others is None:
                    continue
                for nm in others:
                    kb.dismiss(nm); kb.focus_display()
                before = set(os.listdir(snaps))
                kb.press(visual.SCREENSHOT_KEY)
                for _ in range(40):
                    new = [x for x in os.listdir(snaps) if x not in before and x.endswith(".png")]
                    if new: break
                    time.sleep(0.1)
                if new:
                    p = os.path.join(snaps, new[0]); sz = -1
                    while os.path.getsize(p) != sz:
                        sz = os.path.getsize(p); time.sleep(0.2)
                    h = hashlib.md5(open(p, "rb").read()).hexdigest()
                    if h not in hashes or os.environ.get("KEEP"):
                        hashes.add(h); n += 1
                        shutil.move(p, os.path.join(a.outdir, "shot-%03d.png" % n))
                        print("shot", n, flush=True)
                    else:
                        os.remove(p)
            time.sleep(0.3)
    finally:
        runelf.stop(proc); runelf.stop(xvfb, 2)


main()
