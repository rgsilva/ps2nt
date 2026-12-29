#!/usr/bin/env python3
"""Backward slice of the value written by every mtc0 to one CP0 register (default Status=12).

For each write, walks back up to N instructions (straight line, ignores branches but marks them)
and prints the instructions that define the written value. Groups writes by the normalized slice.
Usage: cp0flow.py [-r REG] [-n N] [-i IMAGE] [-d DBG] [--all]
"""
import os, sys, argparse, collections, re

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools", "ntscan"))
from image import Image, FuncMap  # noqa: E402
import mipsdec  # noqa: E402

R = mipsdec.R


def srcs_dest(w):
    """Return (dest, [src regs], kind) for integer instructions; kind: alu/load/const/mfc0/call/other."""
    op = w >> 26
    rs, rt, rd = (w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31
    fn = w & 63
    if op == 0:
        if w == 0:
            return None, [], "nop"
        if fn in (0, 2, 3, 56, 58, 59, 60, 62, 63):
            return rd, [rt], "alu"
        if fn in (4, 6, 7, 20, 22, 23):
            return rd, [rt, rs], "alu"
        if fn in (16, 18):
            return rd, [], "hilo"
        if fn == 9:
            return rd, [], "call"
        if fn in (32, 33, 34, 35, 36, 37, 38, 39, 42, 43, 44, 45, 46, 47, 10, 11):
            return rd, [rs, rt], "alu"
        return None, [], "other"
    if op in (8, 9, 10, 11, 12, 13, 14, 24, 25):
        return rt, [rs], "alu"
    if op == 15:
        return rt, [], "const"
    if op in (32, 33, 34, 35, 36, 37, 38, 39, 55, 26, 27, 48, 52):
        return rt, [], "load"
    if op == 3:
        return 31, [], "call"
    if op == 16 and rs in (0, 1):
        return rt, [], "mfc0"
    if op == 17 and rs in (0, 1, 2):
        return rt, [], "mfc1"
    return None, [], "other"


def is_branch(w):
    op = w >> 26
    if op in (1, 2, 3, 4, 5, 6, 7, 20, 21, 22, 23):
        return True
    if op == 0 and (w & 63) in (8, 9):
        return True
    if op in (16, 17) and ((w >> 21) & 31) == 8:
        return True
    return False


def slice_at(img, fm, addr, reg, maxn):
    f = fm.find(addr)
    start = f[0] if f else addr - 4 * maxn
    want = {reg}
    chain = []
    br = 0
    p = addr - 4
    n = 0
    while p >= start and n < maxn and want:
        w = img.read32(p)
        if is_branch(w):
            br += 1
        d, ss, kind = srcs_dest(w)
        if d is not None and d in want and d != 0:
            # an instruction in the delay slot right after a branch at p-4 is still straight line
            chain.append((p, w, kind))
            want.discard(d)
            if kind in ("alu",):
                for s in ss:
                    if s != 0:
                        want.add(s)
        p -= 4
        n += 1
    return chain, want, br, (f[2] if f else "?")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("-r", type=int, default=12)
    ap.add_argument("-n", type=int, default=40)
    ap.add_argument("-i", "--image", default=os.path.join(ROOT, "nt/wks/NTOSKRNL.EXE"))
    ap.add_argument("-d", "--dbg", default=None)
    ap.add_argument("--all", action="store_true", help="print every write, not only groups")
    a = ap.parse_args()
    dbg = a.dbg
    if dbg is None and a.image.endswith("NTOSKRNL.EXE"):
        dbg = os.path.join(ROOT, "nt/wks/NTOSKRNL.DBG")
    img = Image(a.image, dbg)
    fm = FuncMap(img)
    groups = collections.defaultdict(list)
    for s in img.code_sections():
        for p in range(s.va, s.end - 3, 4):
            w = img.read32(p)
            if w >> 26 == 16 and ((w >> 21) & 31) in (4, 5) and ((w >> 11) & 31) == a.r and not (w & 0x7FF):
                rt = (w >> 16) & 31
                chain, live, br, fn = slice_at(img, fm, p, rt, a.n)
                txt = []
                for q, ww, kind in reversed(chain):
                    t = mipsdec.decode(ww, q).text()
                    txt.append(t)
                key = " ; ".join(txt) + (" | live-in " + ",".join(R[x] for x in sorted(live)) if live else "") \
                    + " | mtc0 " + R[rt]
                groups[key].append((p, fn, br))
                if a.all:
                    print("%08x %-40s %s%s" % (p, fn, key, "  (branches in window: %d)" % br if br else ""))
    if a.all:
        return
    for k, v in sorted(groups.items(), key=lambda kv: -len(kv[1])):
        print("%4d  %s" % (len(v), k))
        print("      e.g. " + ", ".join("%08x %s" % (p, fn) for p, fn, _ in v[:4]))


if __name__ == "__main__":
    main()
