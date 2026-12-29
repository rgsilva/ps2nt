#!/usr/bin/env python3
"""Splits a PS2SNDCAP capture (the PCM that ntbridge gave to audsrv) into pieces of the given WAV
files, converted as iop/ntbridge/snd.c does (8 -> 16 bit, 11025 Hz doubled), and reports the
bytes that match no file.

  capcmp.py CAPTURE WAV...
"""
import struct, sys
from collections import Counter


def conv(path):
    d = open(path, "rb").read()
    p, fmt, data = 12, None, None
    while p + 8 <= len(d):
        tag, n = d[p:p + 4], struct.unpack_from("<I", d, p + 4)[0]
        if tag == b"fmt ":
            fmt = struct.unpack_from("<HHIIHH", d, p + 8)
        elif tag == b"data":
            data = d[p + 8:p + 8 + n]
            break
        p += 8 + n + (n & 1)
    _, ch, rate, _, _, bits = fmt
    mul = 2 if rate == 11025 else 1
    out = bytearray()
    if bits == 8:
        for i in range(0, len(data) - ch + 1, ch):
            fr = b"".join(struct.pack("<h", ((data[i + k] - 128) << 8)) for k in range(ch))
            out += fr * mul
    else:
        fs = 2 * ch
        if mul == 1:
            out = bytearray(data[:len(data) // fs * fs])
        else:
            for i in range(0, len(data) - fs + 1, fs):
                out += data[i:i + fs] * mul
    return bytes(out), "%d Hz %d-bit %s" % (rate, bits, "stereo" if ch == 2 else "mono")


cap = open(sys.argv[1], "rb").read()
refs = [(f.rsplit("/", 1)[-1],) + conv(f) for f in sys.argv[2:]]


def best_at(pos):
    best = (0, None)
    for name, pcm, desc in refs:
        lo, hi = 0, min(len(pcm), len(cap) - pos)
        while lo < hi:
            mid = (lo + hi + 1) // 2
            if cap[pos:pos + mid] == pcm[:mid]:
                lo = mid
            else:
                hi = mid - 1
        if lo > best[0]:
            best = (lo, (name, len(pcm), desc))
    return best


pos, bad, pieces = 0, 0, []
while pos < len(cap):
    cands = [best_at(p) + (p,) for p in range(pos, max(-1, pos - 17), -2)]
    n, info, p = max(cands, key=lambda c: c[0])
    if n < 64:
        bad += 1
        pos += 2
        continue
    n &= ~1
    pieces.append((info[0], n, info[1]))
    pos = p + n
full = sum(1 for p in pieces if p[1] == p[2])
print("capture %d bytes: %d pieces (%d whole files, %d partial), %d unmatched 2-byte steps" %
      (len(cap), len(pieces), full, len(pieces) - full, bad))
for name, n, total in pieces:
    if n != total:
        print("  partial: %s %d of %d bytes" % (name, n, total))
for name, c in sorted(Counter(p[0] for p in pieces if p[1] == p[2]).items()):
    print("  whole: %s x%d" % (name, c))
