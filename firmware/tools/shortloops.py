#!/usr/bin/env python3
"""Lists R5900 short-loop erratum candidates in an objdump -d listing: a backward conditional
branch whose loop is 6 instructions or fewer (delay slot included), no other branch inside,
delay slot not a nop. Exit 1 if any is found.

  shortloops.py LISTING.dis
"""
import re, sys

LINE = re.compile(r"^([0-9a-f]+):\t([0-9a-f]{8})\s+\t(\S+)\s*(.*)$")
COND = re.compile(r"^(beq|bne|beqz|bnez|blez|bgtz|bltz|bgez|bltzal|bgezal)(l)?$|^bc[01][ft]l?$")


def main():
    ins = []
    for line in open(sys.argv[1]):
        m = LINE.match(line)
        if m:
            ins.append((int(m.group(1), 16), int(m.group(2), 16), m.group(3), m.group(4)))
    idx = {a: i for i, (a, _, _, _) in enumerate(ins)}
    bad = 0
    for i, (a, w, op, args) in enumerate(ins):
        if not COND.match(op):
            continue
        t = re.search(r"\b([0-9a-f]+) <", args)
        if not t:
            continue
        tgt = int(t.group(1), 16)
        if tgt > a or tgt not in idx:
            continue
        n = (a - tgt) // 4 + 2
        if n > 6 or i + 1 >= len(ins) or ins[i + 1][1] == 0:
            continue
        inner = [x for x in ins[idx[tgt]:i] if x[2].startswith("b") or x[2].startswith("j")]
        if inner:
            continue
        bad += 1
        print("short loop: %08x %s %s (len %d, slot %s %s)" % (a, op, args, n, ins[i + 1][2], ins[i + 1][3]))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
