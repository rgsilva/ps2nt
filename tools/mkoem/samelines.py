#!/usr/bin/env python3
"""How many lines of one of our setup files are also in a Microsoft file.

  samelines.py [-v] OURS STOCK...     e.g. samelines.py -v net/oemsetup.inf OEMNADSN.INF

STOCK: a path, or the name of a file in \\MIPS of the user's CD image (NTCD=, tools/ntpatch/kcatalog.py).
Spaces, upper and lower case, empty lines and comment lines do not count. "in order": longest common
sequence of lines; "anywhere": lines of OURS that are somewhere in STOCK. -v prints these lines.
"""
import os
import sys

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools", "ntpatch"))
import kcatalog  # noqa: E402


def lines(fn):
    t = open(fn, "rb").read().decode("latin1")
    out = [" ".join(x.split()).lower() for x in t.splitlines()]
    return [x for x in out if x and x[0] not in ";#"]


def in_order(a, b):
    row = [0] * (len(b) + 1)
    for x in a:
        diag = 0
        for j, y in enumerate(b):
            diag, row[j + 1] = row[j + 1], diag + 1 if x == y else max(row[j + 1], row[j])
    return row[-1]


def main():
    a = sys.argv[1:]
    verbose = "-v" in a
    a = [x for x in a if x != "-v"]
    if len(a) < 2:
        sys.exit(__doc__)
    ours = lines(a[0])
    for s in a[1:]:
        fn = s if os.path.exists(s) else kcatalog.iso_file("/MIPS/" + s.upper(), os.path.join(ROOT, "nt", "wks", "inf", s.upper()))
        stock = lines(fn)
        same = [x for x in ours if x in set(stock)]
        print("%s: %d lines, %s: %d lines, equal in order: %d, anywhere: %d" % (
            a[0], len(ours), s, len(stock), in_order(ours, stock), len(same)))
        if verbose:
            for x in sorted(set(same)):
                print("  %3d x  %s" % (same.count(x), x))


if __name__ == "__main__":
    main()
