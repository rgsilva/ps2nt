#!/usr/bin/env python3
"""List ARC firmware vector calls: SYSTEM_BLOCK (0x80001000) ->FirmwareVector (+0x20) [index].

Usage: arcvec.py IMAGE [DBG]   (straight-line register tracking; prints each call site)
"""
import os, sys, collections
sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "ntscan"))
from image import Image, FuncMap  # noqa: E402

NAMES = ("Load Invoke Execute Halt PowerDown Restart Reboot EnterInteractiveMode Reserved1 GetPeer GetChild "
         "GetParent GetData AddChild DeleteComponent GetComponent SaveConfiguration GetSystemId Memory Reserved2 "
         "GetTime GetRelativeTime GetDirectoryEntry Open Close Read ReadStatus Write Seek Mount "
         "GetEnvironmentVariable SetEnvironmentVariable GetFileInformation SetFileInformation FlushAllCaches "
         "TestUnicodeCharacter GetDisplayStatus").split()


def main():
    img = Image(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else None)
    fm = FuncMap(img)
    cnt = collections.Counter()
    spb = collections.Counter()
    sites = collections.defaultdict(list)
    for s in img.code_sections():
        val = {}   # reg -> constant
        fvr = {}   # reg -> holds FirmwareVector pointer
        for p in range(s.va, s.end - 3, 4):
            w = img.read32(p)
            op, rs, rt = w >> 26, (w >> 21) & 31, (w >> 16) & 31
            imm = w & 0xFFFF
            si = imm - 0x10000 if imm & 0x8000 else imm
            dest = None
            if op == 15:
                val[rt] = imm << 16; fvr.pop(rt, None); continue
            if op == 13 and rs in val:
                val[rt] = val[rs] | imm; fvr.pop(rt, None); continue
            if op == 9 and rs in val:
                val[rt] = (val[rs] + si) & 0xFFFFFFFF; fvr.pop(rt, None); continue
            if op == 35:
                if rs in val and 0x80001000 <= (val[rs] + si) & 0xFFFFFFFF < 0x80001100:
                    off = ((val[rs] + si) & 0xFFFFFFFF) - 0x80001000
                    spb[off] += 1
                    val.pop(rt, None)
                    if off == 0x20:
                        fvr[rt] = p
                    else:
                        fvr.pop(rt, None)
                    continue
                if rs in fvr and p - fvr[rs] < 80:
                    k = si // 4
                    cnt[k] += 1
                    sites[k].append(p)
                    val.pop(rt, None); fvr.pop(rt, None)
                    continue
            if op == 0:
                dest = (w >> 11) & 31
            elif op in (8, 9, 10, 11, 12, 13, 14, 32, 33, 34, 35, 36, 37, 38, 39, 55, 24, 25):
                dest = rt
            elif op == 3:
                dest = 31
            if dest is not None:
                val.pop(dest, None); fvr.pop(dest, None)
    print("SYSTEM_BLOCK field reads (offset: count):", ", ".join("0x%x:%d" % kv for kv in sorted(spb.items())))
    for k in sorted(cnt):
        nm = NAMES[k] if 0 <= k < len(NAMES) else "?"
        fs = sorted({fm.name_at(p).split("+")[0] for p in sites[k]})
        print("  [%2d] %-24s x%-3d  %s" % (k, nm, cnt[k], ", ".join(fs[:6]) + (" ..." if len(fs) > 6 else "")))


if __name__ == "__main__":
    main()
