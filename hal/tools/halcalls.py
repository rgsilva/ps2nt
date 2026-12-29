#!/usr/bin/env python3
"""Summary of the HAL calls of a run: the last HALCALLS block (counters of all exports),
the HALSTATS lines and the order of first calls.

  halcalls.py LOG
"""
import re, sys


def main():
    lines = open(sys.argv[1], errors="replace").read().splitlines()
    blocks, cur = [], None
    for ln in lines:
        if ln.startswith("HALCALLS: begin"):
            cur = {"why": ln.split("(", 1)[-1].rstrip(")"), "calls": {}, "stats": []}
        elif ln.startswith("HALCALLS: end") and cur is not None:
            blocks.append(cur)
            cur = None
        elif cur is not None and ln.startswith("HALCALLS:"):
            for name, n in re.findall(r"(\w+)=(\d+)", ln):
                cur["calls"][name] = int(n)
        elif cur is not None and ln.startswith("HALSTATS:"):
            cur["stats"].append(ln)
    first = [ln.split("first call ", 1)[1] for ln in lines if ln.startswith("HAL: first call ")]
    if not blocks:
        sys.exit("halcalls: no HALCALLS block")
    b = blocks[-1]
    print("HAL calls made by the kernel and the drivers (last dump: %s)" % b["why"])
    print("%-32s %8s" % ("export", "calls"))
    for name, n in sorted(b["calls"].items(), key=lambda x: (-x[1], x[0])):
        print("%-32s %8d" % (name, n))
    print()
    print("firmware interrupt and emulator counters:")
    for s in b["stats"]:
        print("  " + s)
    print()
    print("order of first calls:")
    for k, f in enumerate(first, 1):
        print("  %2d %s" % (k, f))


if __name__ == "__main__":
    main()
