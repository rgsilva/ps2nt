#!/usr/bin/env python3
"""Checks paltest screenshots: each of the 256 blocks must show its PLAYPAL colour.

Usage: palcheck.py WAD SHOT.png PAL [SHOT.png PAL ...]   (PAL "best": the best fitting one)
The picture is 640x400 (2x of 320x200) in the middle of the screen; block i is 20x12 source
pixels at column i % 16, row i // 16. Prints the wrong blocks per shot (every pixel of the block
is checked; the block is wrong when any pixel differs)."""
import struct, sys
from PIL import Image


def playpal(wad):
    d = open(wad, "rb").read()
    n, ofs = struct.unpack_from("<ii", d, 4)
    for i in range(n):
        pos, size, name = struct.unpack_from("<ii8s", d, ofs + 16 * i)
        if name.rstrip(b"\0") == b"PLAYPAL":
            return [d[pos + 768 * k: pos + 768 * (k + 1)] for k in range(14)]
    raise SystemExit("no PLAYPAL")


def check(img, pal):
    im = Image.open(img).convert("RGB")
    w, h = im.size
    x0, y0 = (w - 640) // 2, (h - 400) // 2
    px = im.load()
    bad = []
    for i in range(256):
        want = tuple(pal[3 * i: 3 * i + 3])
        bx, by = x0 + (i % 16) * 40, y0 + (i // 16) * 24
        wrong = 0
        seen = None
        for y in range(by + 1, by + 23, 3):
            for x in range(bx + 1, bx + 39, 3):
                if px[x, y] != want:
                    wrong += 1
                    seen = px[x, y]
        if wrong:
            bad.append((i, want, seen, wrong))
    return bad


def main():
    pals = playpal(sys.argv[1])
    a = sys.argv[2:]
    total = 0
    for img, p in zip(a[::2], a[1::2]):
        if p == "best":  # the palette that fits the shot best
            p, bad = min(((str(k), check(img, pals[k])) for k in range(14)), key=lambda t: len(t[1]))
        else:
            bad = check(img, pals[int(p)])
        total += len(bad)
        print("%s pal %s: %d wrong blocks %s" % (img, p, len(bad),
              " ".join("%d:%s->%s" % (i, w, s) for i, w, s, n in bad[:6])))
    print("total wrong blocks: %d" % total)


if __name__ == "__main__":
    main()
