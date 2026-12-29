#!/usr/bin/env python3
"""Resolve the imports of an image against real export tables, as osloader's BlpBindImportName
(0x8060535c) does: ordinal -> index (ordinal - Base); name -> hint entry if names[hint] matches,
else binary search with strcmp over the sorted name table; an address inside the export
directory is a forwarder "DLL.Name".

Usage: impcheck.py IMAGE EXPORTER [EXPORTER ...]
"""
import sys, os

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pefmt import PE  # noqa: E402


def bind(ex, sym):
    if sym["name"] is None:
        idx = sym["ordinal"] - ex["Base"]
        how = "ordinal"
    else:
        names = ex["names"]
        h = sym["hint"]
        if h < len(names) and names[h] == sym["name"]:
            idx = ex["name_ordinals"][h]
            how = "hint"
        else:
            lo, hi = 0, len(names) - 1
            idx = None
            key = sym["name"].encode("latin1")
            while lo <= hi:
                mid = (lo + hi) >> 1
                c = names[mid].encode("latin1")
                if key < c:
                    hi = mid - 1
                elif key > c:
                    lo = mid + 1
                else:
                    idx = ex["name_ordinals"][mid]
                    break
            how = "search"
            if idx is None:
                return None, "not exported"
    if idx >= ex["NumberOfFunctions"]:
        return None, "index out of range"
    rva = ex["functions"][idx]
    if ex["rva"] <= rva < ex["rva"] + ex["size"]:
        return rva, how + ", forwarder"
    return rva, how


def main(argv):
    if len(argv) < 2:
        sys.exit(__doc__)
    img = PE(argv[0])
    exps = {}
    for p in argv[1:]:
        e = PE(p).exports()
        exps[e["Name"].lower()] = (p, e)
    bad = 0
    total = 0
    for d in img.imports():
        key = d["Name"].lower()
        if key not in exps:
            print("%s: no exporter given" % d["Name"])
            bad += 1
            continue
        p, ex = exps[key]
        nh = 0
        for s in d["symbols"]:
            total += 1
            rva, how = bind(ex, s)
            if rva is None:
                bad += 1
                print("  %s!%s: %s" % (d["Name"], s["name"] or "#%d" % s["ordinal"], how))
            elif how != "hint":
                nh += 1
        print("%s: %d imports from %s resolved against %s (%d not by hint)" % (
            os.path.basename(argv[0]), len(d["symbols"]), d["Name"], os.path.basename(p), nh))
    print("impcheck: %d imports, %d unresolved" % (total, bad))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
