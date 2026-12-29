#!/usr/bin/env python3
"""Find short backward loops: loop length (target..delay slot) <= N words (default 6), no other branch inside.

These are the loops that the R5900 "short loop" erratum (GNU as -mfix-r5900) is about.
Usage: shortloops.py [-n N] IMAGE [DBG]; prints a summary and every site.
"""
import os, sys, argparse, collections
sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "ntscan"))
from image import Image, FuncMap  # noqa: E402
import mipsdec  # noqa: E402


def is_branch(d):
    return d.delay


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("-n", type=int, default=6)
    ap.add_argument("-v", action="store_true")
    ap.add_argument("image")
    ap.add_argument("dbg", nargs="?")
    a = ap.parse_args()
    img = Image(a.image, a.dbg)
    fm = FuncMap(img)
    tot = collections.Counter()
    for s in img.code_sections():
        for p in range(s.va, s.end - 7, 4):
            d = mipsdec.decode(img.read32(p), p)
            if not d.delay or d.target is None or d.target > p or not fm.find(p):
                continue
            n = (p - d.target) // 4 + 2
            if n > a.n:
                continue
            inner = [mipsdec.decode(img.read32(q), q) for q in range(d.target, p, 4)]
            if any(x.delay for x in inner):
                continue
            ds = mipsdec.decode(img.read32(p + 4), p + 4)
            kind = "nop-slot" if ds.mnem == "nop" else ("likely" if d.mnem.endswith("l") else "filled-slot")
            tot[(n, kind)] += 1
            if a.v:
                print("%08x %-40s len %d %-11s %s ; slot: %s" % (p, fm.name_at(p), n, kind, d.text(), ds.text()))
    print("loops of <= %d words (length, delay-slot kind): count" % a.n)
    for k in sorted(tot):
        print("  len %d %-11s %d" % (k[0], k[1], tot[k]))


if __name__ == "__main__":
    main()
