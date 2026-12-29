#!/usr/bin/env python3
"""fppatch: the correction of R4000 FP words that the R5900 runs with another result
(docs/fp-differences.md). Used by mkfilter.py (table of the read filter in ps2disk).

  fppatch.py [--passes sqrt,cvt,dcvt,odd,add64] FILE...     lists what is corrected; writes nothing

Passes (default all):
  sqrt  sqrt.s fd,fs (R4000 form, operand in fs) -> sqrt.s fd,ft=fs (R5900 form). Exact.
  cvt   cvt.w.s (R5900: always truncates) where the FCSR rounding mode in force is known:
        RN or the caller's mode (NT default RN) -> round.w.s; RP -> ceil.w.s; RM -> floor.w.s.
        These trap and r59emu converts with that rounding. RZ: left (native truncation is right).
  dcvt  cvt.w.d / cvt.l.d after a ctc1 that sets RZ, RP or RM -> trunc/ceil/floor.w/l.d.
        They trap in both forms; r59emu does not see the RM a native ctc1 wrote (it uses RN).
  odd   dmfc1/dmtc1 (ldc1/sdc1) with an odd FP register -> the even register. With FR = 0 the R4000
        moves the even/odd pair (msvcrt fmod/fmodf/cosh read the exponent this way); r59emu
        refuses an odd register, so NT raises an illegal instruction.
  add64 addu/subu on a 64-bit pattern (dmfc1, dsll32) whose result goes to dmtc1, all inside one
        basic block -> daddu/dsubu
        (exp() of msvcrt.dll adds the exponent this way).
Only words inside .pdata functions, or in leaf code outside .pdata whose start is a known entry
(call target, export, relocated address), are changed; words with a base relocation are refused.
The PE CheckSum is one of the corrected words.
"""
import argparse, os, struct, sys

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import fpclass, fpscan  # noqa: E402
import pefmt  # noqa: E402

PASSES = ("sqrt", "cvt", "dcvt", "odd", "add64")
DCVT = {"RZ": 1, "RP": 2, "RM": 3}  # .w.d: fn 12 + k (13 14 15); .l.d: fn 8 + k


def plan(d, name, passes=PASSES, symdir=None):
    """(changes, skipped) for one PE file: lists of dicts (site + new word, or reason)."""
    r = fpscan.scan_pe(d, name, symdir)
    if r is None:
        return None, None
    ch, sk = [], []
    for cls, sites in sorted(r["sites"].items()):
        for s in sites:
            new = None
            why = None
            if cls == "SQRT_R4K" and "sqrt" in passes:
                new = fpclass.sqrt_ee(s["w"])
            elif cls == "CVTWS" and "cvt" in passes:
                rm = s["rm"]
                if rm in ("RN", "entry"):
                    new = fpclass.round_w_s(s["w"])
                elif rm == "RP":
                    new = fpclass.ceil_w_s(s["w"])
                elif rm == "RM":
                    new = fpclass.floor_w_s(s["w"])
                elif rm != "RZ":
                    why = "rounding mode not known (%s)" % rm
            elif cls == "ODD64" and "odd" in passes:
                new = fpclass.even64(s["w"])
            elif cls == "ADD64" and "add64" in passes:
                new = fpclass.daddu(s["w"])
            elif cls == "D_CVT_RM" and "dcvt" in passes:
                k = DCVT.get(s["rm"])
                if k is None:
                    why = "rounding mode not known (%s)" % s["rm"]
                else:
                    new = (s["w"] & ~63) | ((12 if (s["w"] & 63) == 36 else 8) + k)
            else:
                continue
            if new is not None and s["src"] not in ("pdata", "gap"):
                why, new = "outside .pdata and not at a known entry", None
            if new is not None and s["reloc"]:
                why, new = "word has a base relocation", None
            if new is not None:
                ch.append(dict(s, cls=cls, new=new))
            elif why:
                sk.append(dict(s, cls=cls, why=why))
    return ch, sk


def apply(d, changes):
    b = bytearray(d)
    for c in changes:
        old = struct.unpack_from("<I", b, c["off"])[0]
        if old != c["w"]:
            raise ValueError("word at 0x%x is %08x, not %08x" % (c["off"], old, c["w"]))
        struct.pack_into("<I", b, c["off"], c["new"])
    pe = pefmt.PE(bytes(b))
    off = pe.opt_off + pefmt.CHECKSUM_OFF
    struct.pack_into("<I", b, off, pefmt.pe_checksum(b, off))
    pe = pefmt.PE(bytes(b))
    if pefmt.osloader_checksum(pe) != pe.opt["CheckSum"]:
        raise ValueError("checksum check failed")
    return bytes(b)


def line(name, c):
    t = "%s %08x off %06x %08x -> %08x %-8s %s rm=%s %s" % (name, c["va"], c["off"], c["w"], c["new"], c["cls"],
                                                           c["at"], c["rm"], c["src"])
    return t


def patch_bytes(d, name, passes, log, symdir=None):
    ch, sk = plan(d, name, passes, symdir)
    if ch is None:
        return None
    for c in sk:
        log.append("%s %08x %08x %s %s: not changed, %s" % (name, c["va"], c["w"], c["cls"], c["at"], c["why"]))
    if not ch:
        return None
    for c in ch:
        log.append(line(name, c))
    return apply(d, ch)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("files", nargs="+")
    ap.add_argument("--passes", default=",".join(PASSES))
    o = ap.parse_args()
    passes = tuple(x for x in o.passes.split(",") if x)
    if any(x not in PASSES for x in passes):
        ap.error("passes: %s" % ",".join(PASSES))
    for p in o.files:
        name = os.path.basename(p)
        ch, sk = plan(open(p, "rb").read(), name, passes)
        if ch is None:
            print("%s: not a MIPS PE file" % p)
            continue
        for c in ch:
            print(line(name, c))
        for c in sk:
            print("%s %08x %08x %s %s: not changed, %s" % (name, c["va"], c["w"], c["cls"], c["at"], c["why"]))
        print("%s: %d words" % (p, len(ch)))


if __name__ == "__main__":
    main()
