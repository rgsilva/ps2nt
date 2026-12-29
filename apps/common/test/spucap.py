#!/usr/bin/env python3
"""iop/tools/live.py with one more step, for sndlat.exe and any program that uses apps/common/ntsnd:

  @spucap    records the SPU2 core 1 input of our PCSX2 from now on; for each run of
             sndlat.exe prints the time from each trigger to the first loud sample at the SPU2 output,
             and the gaps in the tone

Used by LIVE=apps/common/test/spucap.py iop/tools/nt.sh NAME STEPS. Same arguments as live.py. It must be the parent of PCSX2 to read its memory (/proc/PID/mem).
The input buffer has two halves of 256 samples (5.3 ms at 48 kHz); a changed half is new data. The
guest time is the performance counter that sndlat writes into its page."""
import os, struct, subprocess, sys, threading, time

TOOLS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "iop", "tools")
sys.path.insert(0, TOOLS)
import live

HZ = 294912000.0
mem = ee = spu = None


def attach():
    global mem, ee, spu
    me = str(os.getpid())
    pid = None
    for p in os.listdir("/proc"):
        if p.isdigit():
            try:
                st = open("/proc/%s/stat" % p).read()
            except OSError:
                continue
            if "(pcsx2-qt)" in st and st.rsplit(")", 1)[1].split()[1] == me:
                pid = int(p)
    exe = "/proc/%d/exe" % pid
    sym = {l.split()[2]: int(l.split()[0], 16) for l in subprocess.check_output(["nm", exe], text=True).splitlines()
           if len(l.split()) == 3 and l.split()[2] in ("_ZL5eeMem", "eeMem", "_spu2mem", "_ZL8_spu2mem")}
    base = int(open("/proc/%d/maps" % pid).readline().split("-")[0], 16)
    mem = open("/proc/%d/mem" % pid, "rb", 0)
    ee = struct.unpack("<Q", rd(base + [v for k, v in sym.items() if "eeMem" in k][0], 8))[0]
    spu = base + [v for k, v in sym.items() if "spu2mem" in k][0] + 0x2400 * 2


def rd(a, n):
    mem.seek(a)
    return mem.read(n)


def session():
    page = None
    while page is None:
        d = rd(ee, 32 << 20)
        k = d.find(b"SNDLAT-PAGE-01")
        while k >= 0 and k & 4095:
            k = d.find(b"SNDLAT-PAGE-01", k + 1)
        page = k if k >= 0 else None
        if page is None:
            time.sleep(1)
    old = [None, None]
    out = []  # (guest time, phase, samples)
    t = last = 0
    while True:
        h = rd(ee + page, 32)
        if h[0] != ord("S"):
            return page
        hb, phase, n, done = struct.unpack("<4I", h[16:32])
        t += ((hb - last) & 0xffffffff) if last else 0
        last = hb
        b = rd(spu, 1024)
        for i in (0, 1):
            x = b[512 * i:512 * i + 512]
            if x != old[i]:
                if old[i] is not None:
                    out.append((t, phase, struct.unpack("<256h", x)))
                old[i] = x
        if done:
            trig = struct.unpack("<%dI" % n, rd(ee + page + 32, 4 * n))
            break
    # trigger times on the unwrapped axis
    tt = []
    ref = last
    for q in trig:
        tt.append(t - ((ref - q) & 0xffffffff))
    a = tt[-1]
    for i in range(len(trig) - 2, -1, -1):  # triggers are less than 14 s apart
        a -= (trig[i + 1] - trig[i]) & 0xffffffff
        tt[i] = a
    lat = {1: [], 2: [], 3: []}
    loud = [(tm, ph, next((k for k, v in enumerate(s) if abs(v) > 6000), None)) for tm, ph, s in out]
    loud = [x for x in loud if x[2] is not None]
    for q in tt:
        for tm, ph, k in loud:
            if tm >= q:
                # a half is written about one half (5.3 ms) before it is played
                lat[ph].append((tm - q) / HZ * 1000 + k / 48.0 + 5.3)
                break
    for ph in (1, 2, 3):
        v = sorted(lat[ph])
        if v:
            print("phase %d: %d triggers, trigger -> SPU2 output: avg %.0f min %.0f max %.0f ms  %s" % (
                ph, len(v), sum(v) / len(v), v[0], v[-1], " ".join("%.0f" % x for x in lat[ph])))
    # gaps: silent samples inside the tone of phase 1
    s = [v for tm, ph, x in out if ph == 1 for v in x]
    try:
        a = next(i for i, v in enumerate(s) if v)
        b = len(s) - next(i for i, v in enumerate(reversed(s)) if v)
    except StopIteration:
        print("phase 1: no tone")
        return page
    gaps, run = [], 0
    for v in s[a:b]:
        if v == 0:
            run += 1
        else:
            if run > 8:
                gaps.append(run / 48.0)
            run = 0
    print("phase 1: %.1f s of tone at the SPU2 input, gaps: %d %s" % ((b - a) / 48000.0, len(gaps),
          " ".join("%.0f ms" % g for g in gaps[:20])), flush=True)
    return page


def recorder():
    attach()
    while True:
        try:
            page = session()
            while rd(ee + page, 14) == b"SNDLAT-PAGE-01":
                time.sleep(0.5)
        except OSError:  # PCSX2 has ended
            return
        time.sleep(2)


old_step = live.Run.screen_step


def step(self, kind, arg):
    if kind == "@spucap":
        threading.Thread(target=recorder, daemon=True).start()
        return True
    return old_step(self, kind, arg)


live.Run.screen_step = step
sys.exit(live.main())
