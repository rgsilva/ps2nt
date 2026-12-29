#!/usr/bin/env python3
"""Reads a PCSX2 SPU2 WAV dump (spu2x-Core1d-Input.wav or -External.wav: 48 kHz 16-bit stereo; a
header left unfinished by a killed PCSX2 is accepted) and lists the sound segments: start, length,
level and main frequency of each channel.

  sndcheck.py WAV [--win MS] [--min DBFS] [--split S] [--compare REF.wav]

--split S: also one line per S seconds inside each segment.

--compare: also finds REF (a PCM WAV) in the dump by cross-correlation of its first channel
resampled to 48 kHz and prints the match (start, correlation 0..1).
"""
import argparse, math, struct, sys


def read_wav(path):
    d = open(path, "rb").read()
    if d[:4] != b"RIFF" or d[8:12] != b"WAVE":
        sys.exit("%s: not a WAV file" % path)
    p, fmt, data = 12, None, None
    while p + 8 <= len(d):
        tag, n = d[p:p + 4], struct.unpack_from("<I", d, p + 4)[0]
        if tag == b"fmt ":
            fmt = struct.unpack_from("<HHIIHH", d, p + 8)
        elif tag == b"data":
            data = d[p + 8:] if n == 0 or p + 8 + n > len(d) else d[p + 8:p + 8 + n]
            break
        p += 8 + n + (n & 1)
    tagf, ch, rate, _, _, bits = fmt
    if tagf != 1 or bits not in (8, 16):
        sys.exit("%s: not 8/16-bit PCM" % path)
    fs = ch * bits // 8
    data = data[:len(data) // fs * fs]
    if bits == 16:
        v = struct.unpack("<%dh" % (len(data) // 2), data)
    else:
        v = [(b - 128) * 256 for b in data]
    return rate, ch, [list(v[c::ch]) for c in range(ch)]


def freq(x, rate):
    """main frequency by zero crossings with hysteresis"""
    up, n, first, last, s = None, 0, None, None, 0
    th = max(64, max(abs(a) for a in x) // 8)
    for i, a in enumerate(x):
        if a > th and s <= 0:
            s = 1
            if first is None:
                first = i
            last = i
            n += 1
        elif a < -th:
            s = -1
    return (n - 1) * rate / (last - first) if n > 2 and last > first else 0.0


def db(rms):
    return 20 * math.log10(rms / 32768) if rms > 0 else -200.0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("wav")
    ap.add_argument("--win", type=int, default=50)
    ap.add_argument("--min", type=float, default=-50.0)
    ap.add_argument("--split", type=float, default=0)
    ap.add_argument("--compare")
    a = ap.parse_args()
    rate, ch, chans = read_wav(a.wav)
    n = len(chans[0])
    w = rate * a.win // 1000
    print("%s: %d Hz, %d channels, %.2f s" % (a.wav, rate, ch, n / rate))
    segs, cur = [], None
    for i in range(0, n - w + 1, w):
        lv = [math.sqrt(sum(s * s for s in c[i:i + w]) / w) for c in chans]
        on = any(db(x) > a.min for x in lv)
        if on and cur is None:
            cur = [i, i + w]
        elif on:
            cur[1] = i + w
        elif cur is not None:
            segs.append(cur)
            cur = None
    if cur:
        segs.append(cur)
    for s, e in segs:
        parts = []
        for c, x in zip("LR", chans):
            y = x[s:e]
            rms = math.sqrt(sum(v * v for v in y) / len(y))
            parts.append("%s %6.1f dBFS %7.1f Hz" % (c, db(rms), freq(y, rate) if db(rms) > a.min else 0))
        print("  %7.3f s .. %7.3f s (%5.3f s): %s" % (s / rate, e / rate, (e - s) / rate, " | ".join(parts)))
        k = int(a.split * rate)
        for p in range(s, e - k // 2, k) if k else ():
            q = min(e, p + k)
            sub = []
            for c, x in zip("LR", chans):
                y = x[p:q]
                rms = math.sqrt(sum(v * v for v in y) / len(y))
                sub.append("%s %6.1f dBFS %7.1f Hz" % (c, db(rms), freq(y, rate) if db(rms) > a.min else 0))
            print("      %7.3f s .. %7.3f s: %s" % (p / rate, q / rate, " | ".join(sub)))
    print("segments: %d" % len(segs))
    if a.compare:
        rr, rc, rch = read_wav(a.compare)
        ref = rch[0]
        step = rr / rate
        refr = [ref[int(i * step)] for i in range(int(len(ref) / step))]
        m = min(len(refr), rate)  # first second
        r = refr[:m]
        rn = math.sqrt(sum(v * v for v in r)) or 1
        x = chans[0]
        best = (0, 0)
        coarse = 48
        for i in range(0, n - m, coarse):
            seg = x[i:i + m:4]
            c = sum(p * q for p, q in zip(seg, r[::4]))
            if c > best[0]:
                best = (c, i)
        lo = max(0, best[1] - coarse)
        best = (0, 0)
        for i in range(lo, min(n - m, lo + 2 * coarse)):
            seg = x[i:i + m]
            c = sum(p * q for p, q in zip(seg, r))
            if c > best[0]:
                best = (c, i, math.sqrt(sum(v * v for v in seg)) or 1)
        if len(best) == 3:
            print("compare %s: best match at %.3f s, correlation %.3f" % (a.compare, best[1] / rate,
                                                                        best[0] / (rn * best[2])))
        else:
            print("compare %s: no match" % a.compare)


if __name__ == "__main__":
    main()
