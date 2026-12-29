#!/usr/bin/env python3
"""Compare mipsdec against the ps2dev objdump (-m mips:4000, and mips:5900 for the R5900 view)."""
import os, re, struct, subprocess, sys, tempfile, collections
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from image import Image, FuncMap
import mipsdec

C0N = ["c0_index", "c0_random", "c0_entrylo0", "c0_entrylo1", "c0_context", "c0_pagemask", "c0_wired", "$7",
       "c0_badvaddr", "c0_count", "c0_entryhi", "c0_compare", "c0_sr", "c0_cause", "c0_epc", "c0_prid",
       "c0_config", "c0_lladdr", "c0_watchlo", "c0_watchhi", "c0_xcontext", "$21", "$22", "$23", "$24", "$25",
       "c0_ecc", "c0_cacheerr", "c0_taglo", "c0_taghi", "c0_errorepc", "$31"]
LINE = re.compile(r"^\s*([0-9a-f]+):\t([0-9a-f]{8})\s+\t(\S+)(?:\s+(.*))?$")


def objdump(blob, va, mach, tmp):
    p = os.path.join(tmp, "b.bin")
    open(p, "wb").write(blob)
    cmd = ["docker", "run", "--rm", "-v", tmp + ":/w", "ps2dev/ps2dev:v2.0.0", "mips64r5900el-ps2-elf-objdump",
           "-D", "-b", "binary", "-m", mach, "-EL", "-M", "no-aliases", "--adjust-vma=0x%x" % va, "/w/b.bin"]
    out = subprocess.run(cmd, capture_output=True, text=True, check=True).stdout
    res = {}
    for ln in out.splitlines():
        m = LINE.match(ln)
        if m:
            res[int(m.group(1), 16)] = (int(m.group(2), 16), m.group(3), (m.group(4) or "").split("#")[0].strip())
    return res


def main():
    path = sys.argv[1]
    img = Image(path, sys.argv[2] if len(sys.argv) > 2 else None)
    fm = FuncMap(img)
    tmp = tempfile.mkdtemp(prefix="ntscan_val_", dir=os.environ.get("NTSCAN_TMP"))
    os.chmod(tmp, 0o777)
    rep = []
    for mach in ("mips:4000", "mips:5900"):
        diffs = collections.Counter()
        samples = {}
        total = 0
        for s in img.code_sections():
            blob = s.data[: len(s.data) & ~3]
            od = objdump(blob, s.va, mach, tmp)
            for off in range(0, len(blob), 4):
                a = s.va + off
                w = struct.unpack_from("<I", blob, off)[0]
                d = mipsdec.decode(w, a)
                total += 1
                if w == 0:
                    continue
                if a not in od:
                    diffs[("missing-from-objdump", d.mnem)] += 1
                    continue
                ow, om, oo = od[a]
                mine = d.mnem
                key = None
                if mach == "mips:4000":
                    if mine == ".word":
                        if not (om == ".word" or om.startswith("c2") or om.startswith("cop")):
                            key = (mine, om)
                    elif mine == om:
                        if d.cp0 is not None and mine in ("mfc0", "mtc0", "dmfc0", "dmtc0"):
                            if oo.split(",")[1:2] != [C0N[d.cp0]]:
                                key = (mine + " reg", oo)
                        if mine == "cache" and oo.split(",")[0] != "0x%x" % ((w >> 16) & 31):
                            key = ("cache op", oo)
                    elif mine == "nop" and om in ("nop", "sll"):
                        pass
                    elif (mine, om) in (("ori", "dli"), ("subu", "negu"), ("dsubu", "dnegu"), ("dsub", "dneg"), ("subu", "neg"), ("sub", "neg")):
                        pass
                    elif mine == "movci" and om.startswith("mov"):
                        pass
                    elif mine == "cop2" and om.startswith("c2"):
                        pass
                    else:
                        key = (mine, om)
                else:
                    if om == ".word" or om.startswith("c1"):
                        key = ("R5900-undecodable", mine)
                if key:
                    if fm.find(a):
                        diffs[key + ("in-func",)] += 1
                    key = key + ("outside",) if not fm.find(a) else key + ("in-func",)
                    if key[-1] == "outside":
                        diffs[key] += 1
                    samples.setdefault(key, a)
        rep.append((mach, total, diffs, samples))
    out = []
    for mach, total, diffs, samples in rep:
        out.append("%s: %s, %s: %d words, %d mismatch kinds, %d word-hits" % (
            os.path.basename(path), mach, "decoder vs objdump" if mach == "mips:4000" else "words the R5900 objdump cannot decode",
            total, len(diffs), sum(diffs.values())))
        for k, n in sorted(diffs.items(), key=lambda x: (x[0][2], -x[1]))[:90]:
            out.append("  %6d %-8s mine=%s objdump=%s  first at 0x%x" % (n, k[2], k[0], k[1], samples.get(k, 0)))
    print("\n".join(out))


if __name__ == "__main__":
    main()
