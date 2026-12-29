#!/usr/bin/env python3
"""List the KPCR offsets that images access with `zero` as the base register
(PCR = 0xFFFFF000, so offset = 0x1000 + signed immediate).

Usage: pcrscan.py IMAGE [IMAGE ...]
Prints: offset, access kinds, and the first address per image.
"""
import sys, os, struct

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pefmt import PE, SCN_CODE  # noqa: E402
import mipsinsn as M  # noqa: E402

KIND = {0x20: "lb", 0x24: "lbu", 0x21: "lh", 0x25: "lhu", 0x23: "lw", 0x37: "ld", 0x28: "sb", 0x29: "sh",
        0x2B: "sw", 0x3F: "sd", 0x09: "addiu"}


def scan(path):
    pe = PE(path)
    out = {}
    for s in pe.sections:
        if not s.flags & SCN_CODE:
            continue
        n = min(s.vsize, s.rawsize) if s.vsize else s.rawsize
        for i in range(n // 4):
            w = struct.unpack_from("<I", s.data, 4 * i)[0]
            o = M.op(w)
            if o in KIND and M.rs(w) == 0 and -4096 <= M.simm(w) < 0:
                if o == 0x09:
                    continue
                off = 0x1000 + M.simm(w)
                e = out.setdefault(off, [set(), 0, pe.base + s.rva + 4 * i])
                e[0].add(KIND[o])
                e[1] += 1
    return out


def main(paths):
    res = [(os.path.basename(p), scan(p)) for p in paths]
    offs = sorted(set().union(*[r.keys() for _, r in res]))
    print("offset  " + "  ".join("%-34s" % n for n, _ in res))
    for off in offs:
        cols = []
        for _, r in res:
            if off in r:
                k, c, a = r[off]
                cols.append("%-34s" % ("%s x%d first 0x%08x" % ("/".join(sorted(k)), c, a)))
            else:
                cols.append("%-34s" % "-")
        print("0x%03x   %s" % (off, "  ".join(cols)))


if __name__ == "__main__":
    main(sys.argv[1:])
