#!/usr/bin/env python3
"""Run a PS2 ELF headless in PCSX2 and stream the EE console log.

  runelf.py ELF --mode interp|rec|... [--bin stock|patched|PATH] [--until TEXT] [--timeout SECS] [--log PATH]

--mode selects the data directory tools/pcsx2/data-<mode> (made by mkconfigs.sh).
--bin selects the PCSX2 binary: patched (the build of build-patched.sh, default), patched-devel
(BUILD_TYPE=Devel build-patched.sh), stock (an unpatched v2.9.12: $PCSX2_STOCK or pcsx2-qt in PATH), or a
path. Env PS2NT_PCSX2_BIN sets the default.
Stops when a log line contains --until, or at --timeout. Exit code 0 if --until was seen.
With trace logs on in the mode's ini ([EmuCore/TraceLog] Enabled = true), PCSX2 writes its log to
<datadir>/PCSX2/logs/emulog.txt instead of -logfile; it is followed there and copied to --log at the end.
"""
import argparse
import os
import re
import shutil
import signal
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
BINARIES = {
    "stock": os.environ.get("PCSX2_STOCK") or shutil.which("pcsx2-qt") or "pcsx2-qt",
    "patched": os.path.join(HERE, "..", "pcsx2-src", "build", "bin", "pcsx2-qt"),
    "patched-devel": os.path.join(HERE, "..", "pcsx2-src", "build-devel", "bin", "pcsx2-qt"),
}


def start_xvfb():
    for n in range(120, 220):
        if os.path.exists(f"/tmp/.X{n}-lock"):
            continue
        p = subprocess.Popen(["Xvfb", f":{n}", "-screen", "0", "640x480x24", "-nolisten", "tcp"],
                             stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        for _ in range(50):
            if os.path.exists(f"/tmp/.X11-unix/X{n}"):
                return p, f":{n}"
            if p.poll() is not None:
                break
            time.sleep(0.1)
        p.kill()
    raise RuntimeError("could not start Xvfb")


def stop(proc, grace=10.0):
    if proc.poll() is not None:
        return
    proc.send_signal(signal.SIGTERM)
    try:
        proc.wait(grace)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.wait()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("elf")
    ap.add_argument("--mode", default="interp")
    ap.add_argument("--bin", default=os.environ.get("PS2NT_PCSX2_BIN", "patched"))
    ap.add_argument("--until", default=None)
    ap.add_argument("--timeout", type=float, default=60)
    ap.add_argument("--log", default=None)
    ap.add_argument("-q", "--quiet", action="store_true")
    a = ap.parse_args()

    datadir = os.path.join(HERE, f"data-{a.mode}")
    if not os.path.isdir(datadir):
        sys.exit(f"no {datadir}; run {HERE}/mkconfigs.sh")
    binary = os.path.abspath(BINARIES.get(a.bin, a.bin))
    if not os.access(binary, os.X_OK):
        sys.exit(f"no PCSX2 binary {binary}")
    log = os.path.abspath(a.log or f"/tmp/runelf-{os.getpid()}.log")
    if os.path.exists(log):
        os.remove(log)
    final_log = log
    ini = open(os.path.join(datadir, "PCSX2", "inis", "PCSX2.ini"), errors="replace").read()
    if re.search(r"(?ms)^\[EmuCore/TraceLog\][^\[]*^Enabled\s*=\s*true", ini):
        log = os.path.join(datadir, "PCSX2", "logs", "emulog.txt")
        if os.path.exists(log):
            os.remove(log)
    xvfb, display = start_xvfb()
    env = dict(os.environ, DISPLAY=display, LIBGL_ALWAYS_SOFTWARE="1", QT_QPA_PLATFORM="xcb")
    proc = subprocess.Popen([binary, "-datapath", datadir, "-batch", "-nogui", "-logfile", log,
                             "-elf", os.path.abspath(a.elf)],
                            env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    t0, pos, seen = time.time(), 0, False
    try:
        while True:
            if os.path.exists(log):
                with open(log, "r", errors="replace") as f:
                    f.seek(pos)
                    chunk = f.read()
                    pos = f.tell()
                for line in chunk.splitlines():
                    text = re.sub(r"^\[\s*[\d.]+\]\s*", "", line)
                    if not a.quiet:
                        print(text, flush=True)
                    if a.until and a.until in text:
                        seen = True
            if seen or proc.poll() is not None or time.time() - t0 > a.timeout:
                break
            time.sleep(0.2)
    finally:
        stop(proc)
        stop(xvfb, 2)
        if log != final_log and os.path.exists(log):
            shutil.copyfile(log, final_log)
    if not seen:
        print(f"runelf: {'PCSX2 exited' if proc.poll() is not None and time.time() - t0 <= a.timeout else 'timeout'}"
              f" after {time.time() - t0:.1f}s (log {final_log})", flush=True)
    return 0 if seen else 1


if __name__ == "__main__":
    sys.exit(main())
