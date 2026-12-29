#!/usr/bin/env python3
"""Compare two cp0probe result files line by line (by sub-case id).

  compare.py A.txt B.txt        prints the sub-cases whose lines differ, and the ones missing in one file

Lines that only one side prints (1t TLB dump, CP0PROBE CASE markers, ps2link messages) are ignored.
"""
import re
import sys


def load(path):
    res = {}
    for line in open(path, errors="replace"):
        line = re.sub(r"^\[\s*[\d.]+\]\s*", "", line.rstrip("\n")).strip()
        m = re.match(r"^(\d+[a-z]) (.*)$", line)
        if m and m.group(1) != "1t":
            res.setdefault(m.group(1), m.group(2))
        elif line.startswith(("CP0PROBE BEGIN", "CP0PROBE END")):
            res.setdefault(line.split()[1], line)
    return res


def key(k):
    m = re.match(r"(\d+)([a-z])", k)
    return (int(m.group(1)), m.group(2)) if m else ((-1, "") if k == "BEGIN" else (99, ""))


def main():
    a, b = load(sys.argv[1]), load(sys.argv[2])
    same = 0
    for k in sorted(set(a) | set(b), key=key):
        if a.get(k) == b.get(k):
            same += 1
            continue
        print(f"{k}:")
        print(f"  A: {a.get(k, '(missing)')}")
        print(f"  B: {b.get(k, '(missing)')}")
    print(f"{same} identical, {len(set(a) | set(b)) - same} different")


if __name__ == "__main__":
    main()
