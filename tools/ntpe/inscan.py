#!/usr/bin/env python3
"""Instruction census of an NT MIPS image for the R5900: what traps, what is native.

Usage: inscan.py IMAGE [--map MAP] [--calls]
Counts in the code sections (IAT and import data skipped):
  - instructions the R5900 traps and our firmware emulates: every COP1 double/long format op,
    ldc1/sdc1, dmtc1/dmfc1, trunc.w.s (cvt.w.s rounds the same way and is native), single ops the
    R5900 lacks (round/ceil/floor.w.s, cvt.d.s, c.un/ueq/olt/... .s), LL/SC/LLD/SCD, DMULT/DDIV;
  - native single float by operation (--float single code);
  - 64-bit integer ops (native on the R5900), mult/div (native).
With --map (ntlink map): calls (jal) to the runtime's soft-float and 64-bit division helpers,
grouped by the calling function.
"""
import sys, os, struct, argparse, bisect

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pefmt import PE, SCN_CODE  # noqa: E402
import mipsinsn as M  # noqa: E402

HELPERS = ("__addsf3 __subsf3 __mulsf3 __divsf3 __negsf2 __adddf3 __subdf3 __muldf3 __divdf3 __negdf2 "
           "__extendsfdf2 __truncdfsf2 __fixsfsi __fixdfsi __fixsfdi __fixdfdi __fixunssfsi __fixunsdfsi "
           "__floatsisf __floatsidf __floatunsisf __floatunsidf __floatdisf __floatdidf __eqsf2 __nesf2 "
           "__ltsf2 __lesf2 __gtsf2 __gesf2 __eqdf2 __nedf2 __ltdf2 __ledf2 __gtdf2 __gedf2 __unordsf2 "
           "__unorddf2 __divdi3 __moddi3 __udivdi3 __umoddi3 __udivmoddi4 __muldi3 __ashldi3 __lshrdi3 "
           "__ashrdi3 strtod atof").split()


# S-format functions the R5900 has (EE core manual, FPU instruction set); cvt.w.s = what binutils
# emits for trunc.w.s with -march=r5900; others give RI and are emulated.
S_NATIVE = {0x00: "add", 0x01: "sub", 0x02: "mul", 0x03: "div", 0x04: "sqrt", 0x05: "abs", 0x06: "mov",
            0x07: "neg", 0x16: "rsqrt", 0x18: "adda", 0x19: "suba", 0x1A: "mula", 0x1C: "madd",
            0x1D: "msub", 0x1E: "madda", 0x1F: "msuba", 0x24: "cvt.w", 0x28: "max", 0x29: "min"}


def classify(w):
    o = M.op(w)
    if o == 0x11:
        rs = M.rs(w)
        if rs in (1, 5):
            return "trap: dmfc1/dmtc1"
        if rs in (0, 2, 4, 6):
            return "native: mfc1/mtc1/cfc1/ctc1"
        if rs == 8:
            return "native: bc1 (single compare branch)"
        if rs == 16:
            f = M.fn(w)
            if f == 0x0D:
                return "trap: trunc.w.s"
            if f == 0x04 and M.rs(w) == 16 and ((w >> 11) & 31) != 0:
                return "WRONG: sqrt.s in MIPS form (R5900 reads ft)"
            if f == 0x16:
                return "WRONG: rsqrt.s (R5900 form differs)"
            if f in (0x30, 0x32, 0x34, 0x36):
                return "native: c.f/eq/lt/le.s"
            if f >= 0x30:
                return "trap: c.cond.s (unordered/signalling forms)"
            if f in S_NATIVE:
                return "native: single FP op (%s)" % S_NATIVE[f]
            return "trap: single FP op fn 0x%02x" % f
        if rs in (17, 21):
            return "trap: double/long FP op"
        if rs == 20:
            if M.fn(w) == 0x20:
                return "native: cvt.s.w"
            return "trap: other W-format op"
        return "trap: other COP1"
    if o in (0x35, 0x3D):
        return "trap: ldc1/sdc1"
    if o in (0x31, 0x39):
        return "native: lwc1/swc1"
    if o == 0x13:
        return "trap: COP1X"
    if o in (0x30, 0x34, 0x38, 0x3C):
        return "trap: LL/SC"
    if o == 0 and M.fn(w) in (0x1C, 0x1D, 0x1E, 0x1F):
        return "trap: DMULT/DDIV"
    if o == 0 and M.fn(w) in (0x18, 0x19):
        return "native: mult/multu"
    if o == 0 and M.fn(w) in (0x1A, 0x1B):
        return "native: div/divu"
    if o in (0x37, 0x3F, 0x1A, 0x1B, 0x2C, 0x2D, 0x18, 0x19, 0x27) or \
            (o == 0 and M.fn(w) in (0x14, 0x16, 0x17, 0x2C, 0x2D, 0x2E, 0x2F, 0x38, 0x3A, 0x3B, 0x3C,
                                    0x3E, 0x3F)):
        return "native: 64-bit integer op"
    if o == 0x1C:
        return "native: MMI (R5900)"
    return None


def read_map(path):
    funcs, syms = [], {}
    sect = None
    for line in open(path):
        if line.startswith("symbols:"):
            sect = "s"
            continue
        if line.startswith("imports:"):
            sect = None
        if sect == "s":
            f = line.split()
            if len(f) == 4 and f[0].startswith("0x"):
                va = int(f[0], 16)
                syms[f[3]] = va
                if "f" in f[1]:
                    funcs.append((va, int(f[2]), f[3]))
    funcs.sort()
    return funcs, syms


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("image")
    ap.add_argument("--map")
    ap.add_argument("--calls", action="store_true", help="list every caller of the helpers")
    a = ap.parse_args()
    pe = PE(a.image)
    iat_lo, iat_n = pe.dir(12)
    skip = [(iat_lo, iat_lo + iat_n)]
    imps = pe.imports()
    if imps:  # import descriptors, lookup tables and names (stock images keep them in .text)
        lo = pe.dir(1)[0]
        hi = lo + 20 * (len(imps) + 1)
        for d in imps:
            n = len(d["symbols"]) + 1
            if d["OriginalFirstThunk"]:
                hi = max(hi, d["OriginalFirstThunk"] + 4 * n)
            hi = max(hi, d["NameRva"] + len(d["Name"]) + 1)
            for y in d["symbols"]:
                if y["name"] is not None:
                    lo2 = y["thunk"]
                    lo = min(lo, lo2, d["NameRva"], d["OriginalFirstThunk"] or lo)
                    hi = max(hi, lo2 + 2 + len(y["name"]) + 1)
        skip.append((lo, (hi + 3) & ~3))
    for rva, size in (pe.dir(6), pe.dir(0)):  # debug directory, exports
        if rva:
            skip.append((rva, rva + size))
    counts = {}
    calls = {}
    total = 0
    funcs, syms = read_map(a.map) if a.map else ([], {})
    helper_at = {va: n for n, va in syms.items() if n in HELPERS}
    starts = [f[0] for f in funcs]
    for s in pe.sections:
        if not s.flags & SCN_CODE:
            continue
        n = min(s.vsize, s.rawsize)
        words = struct.unpack_from("<%dI" % (n // 4), s.data, 0)
        for i, w in enumerate(words):
            rva = s.rva + 4 * i
            if any(lo <= rva < hi for lo, hi in skip):
                continue
            total += 1
            c = classify(w)
            if c:
                counts[c] = counts.get(c, 0) + 1
            if M.op(w) == 3 and helper_at:
                va = pe.base + rva
                tgt = ((va + 4) & 0xF0000000) | ((w & 0x03FFFFFF) << 2)
                h = helper_at.get(tgt)
                if h:
                    k = bisect.bisect_right(starts, va) - 1
                    caller = funcs[k][2] if k >= 0 else "?"
                    if caller in HELPERS:
                        continue
                    calls.setdefault(h, {}).setdefault(caller, 0)
                    calls[h][caller] += 1
    print("%s: %d code words" % (a.image, total))
    for c in sorted(counts):
        print("  %-40s %6d" % (c, counts[c]))
    traps = sum(v for k, v in counts.items() if k.startswith("trap"))
    print("  %-40s %6d" % ("TOTAL trapping instructions", traps))
    if a.map:
        print("calls to runtime helpers (soft float, 64-bit) from program code:")
        for h in sorted(calls):
            callers = calls[h]
            print("  %-14s %3d sites: %s" % (h, sum(callers.values()),
                                             ", ".join(sorted(callers)) if a.calls or len(callers) <= 8
                                             else ", ".join(sorted(callers)[:8]) + ", ..."))
    return 0


if __name__ == "__main__":
    sys.exit(main())
