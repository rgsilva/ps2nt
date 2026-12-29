#!/usr/bin/env python3
"""ntpe test suite. Usage: tools/ntpe/tests/run_tests.py [-v]

Tests 1, 2, 7 and 8 need files of the user's Windows NT CD image (NTCD=); without it they are skipped.

1. roundtrip: rebuild the tables of the stock images and compare bytes.
2. relocsim on the stock images: relocate by +delta and back, must give the original.
3. build ntsdk (runtime, sample hal.dll, sample null.sys) and tests/edge*.
4. ntcheck on every built image.
5. relocation proof: link the same objects at many bases; osloader's algorithm applied to the
   first image must give each other image (except ImageBase, CheckSum, .reloc).
6. GNU ld cross-check: every input section byte-identical to a GNU ld link at the same address.
7. imports resolve against the real NTOSKRNL.EXE / HALFXS.DLL export tables.
8. the sample hal.dll exports the same names with the same ordinals as HALFXS.DLL.
"""
import glob, sys, os, subprocess, tempfile

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
NTPE = os.path.dirname(HERE)
ROOT = os.path.abspath(os.path.join(NTPE, "..", ".."))
sys.path.insert(0, NTPE)
import pefmt  # noqa: E402
import relocsim  # noqa: E402

sys.path.insert(0, os.path.join(ROOT, "tools", "ntpatch"))
import kcatalog  # noqa: E402

# stock images of the user's CD, kept in nt/wks (ignored by git)
NAMES = ("HALFXS.DLL", "HALACR.DLL", "HALR94A.DLL", "NTOSKRNL.EXE", "CDFS.SYS", "CDROM.SYS", "CLASS2.SYS", "DISK.SYS",
         "FASTFAT.SYS", "FLOPPY.SYS", "FRAMEBUF.DLL", "I8042PRT.SYS", "KBDCLASS.SYS", "NCR53C9X.SYS",
         "SCSIPORT.SYS", "SETUPDD.SYS", "SFLOPPY.SYS", "SPDDLANG.SYS", "VGA.SYS", "VIDEOPRT.SYS")
SDK = os.path.join(ROOT, "ntsdk")
LIBS = ["--lib", os.path.join(SDK, "lib/ntoskrnl.def"), "--lib", os.path.join(SDK, "lib/hal.def")]
VERBOSE = "-v" in sys.argv
results = []


def run(cmd, **kw):
    r = subprocess.run(cmd, capture_output=True, text=True, **kw)
    if VERBOSE or r.returncode:
        sys.stdout.write(r.stdout)
        sys.stdout.write(r.stderr)
    return r


def record(name, ok, detail=""):
    results.append((name, ok, detail))
    print("%-4s %s %s" % ("ok" if ok else "FAIL", name, detail))


def py(script, *args):
    return run([sys.executable, os.path.join(NTPE, script)] + list(args))


def main():
    wks = os.path.join(ROOT, "nt", "wks")
    have = kcatalog.iso_path() or all(os.path.exists(os.path.join(wks, n)) for n in NAMES)
    stock = [kcatalog.iso_file("/MIPS/" + n, os.path.join(wks, n)) for n in NAMES] if have else []
    if stock:
        r = py("roundtrip.py", *stock)
        n = r.stdout.count(" OK ")
        record("roundtrip of %d stock images" % len(stock), r.returncode == 0, "(%d tables equal)" % n)
    else:
        print("skip stock images: no Windows NT CD image (NTCD=)")

    bad = 0
    for p in stock:
        pe = pefmt.PE(p)
        m0 = relocsim.load_like_osloader(pe)
        b = pe.opt["ImageBase"]
        m1 = relocsim.relocate(pe, b + 0x10000, bytearray(m0))
        pe2 = pefmt.PE(bytes(pe.raw))
        pe2.opt["ImageBase"] = b + 0x10000
        m2 = relocsim.relocate(pe2, b, m1)
        if m2 != m0:
            bad += 1
    if stock:
        record("relocsim +0x10000 and back on stock images", bad == 0, "(%d images)" % len(stock))

    r = run(["make", "-C", SDK])
    record("build ntsdk (libntrt.a, hal.dll, null.sys)", r.returncode == 0)
    if r.returncode:
        return
    work = tempfile.mkdtemp(prefix="ntpe-test-")
    cc = os.path.join(NTPE, "ntcc")
    edge_objs = []
    for src in ("edge.S", "edgec.c"):
        o = os.path.join(work, src.split(".")[0] + ".o")
        extra = ["--cflag", "-fcommon"] if src.endswith(".c") else []
        r = run([cc, "-c", "-o", o] + extra + [os.path.join(HERE, src)])
        record("compile tests/%s" % src, r.returncode == 0)
        edge_objs.append(o)
    rt = os.path.join(SDK, "lib/libntrt.a")
    edge = os.path.join(work, "edge.sys")
    r = py("ntlink.py", "-o", edge, "--timestamp", "1", "--entry", "EdgeHiLo", *LIBS, *edge_objs, rt)
    record("link edge.sys (archive member pulled for __udivdi3)", r.returncode == 0)

    for img in (os.path.join(SDK, "build/hal.dll"), os.path.join(SDK, "build/null.sys"), edge):
        r = py("ntcheck.py", img)
        record("ntcheck %s" % os.path.basename(img), r.returncode == 0, r.stdout.splitlines()[0] if
               r.stdout else "")

    bo = os.path.join(work, "bad.o")
    bs = os.path.join(work, "bad.sys")
    r = run([cc, "-c", "-o", bo, os.path.join(HERE, "bad.S")])
    r1 = run([sys.executable, os.path.join(NTPE, "ntlink.py"), "-o", bs, "--entry", "BadEntry", bo])
    record("ntlink rejects code that breaks the NT unwind rules (tests/bad.S)", r1.returncode != 0)
    py("ntlink.py", "-o", bs, "--entry", "BadEntry", "--allow-unwind-problems", bo)
    r2 = subprocess.run([sys.executable, os.path.join(NTPE, "ntcheck.py"), bs], capture_output=True,
                        text=True)
    want = ["LL/LLD/SC/SCD", "64-bit load", "64-bit SPECIAL", "FPU", "writes k0", "writes gp",
            "short loop", "sp changed", "save of s0", "tail jump"]
    miss = [w for w in want if w not in r2.stdout]
    record("ntcheck flags each bad case in tests/bad.S", r2.returncode != 0 and not miss, " ".join(miss))

    hobj = sorted(glob.glob(os.path.join(SDK, "build/hal.obj/*.o")))
    nobj = sorted(glob.glob(os.path.join(SDK, "build/null.obj/*.o")))
    sets = [
        ("hal.dll", ["--dll", "--def", os.path.join(SDK, "samples/hal/hal.def"), "--entry",
                     "HalInitSystem", "--lib", os.path.join(SDK, "lib/ntoskrnl.def")], hobj + [rt],
         0x80010000),
        ("null.sys", ["--entry", "DriverEntry"] + LIBS, nobj + [rt], 0x10000),
        ("edge.sys", ["--entry", "EdgeHiLo"] + LIBS, edge_objs + [rt], 0x10000),
    ]
    deltas = [k * 0x1000 for k in range(1, 16)] + [0x10000, 0x123000, 0x7FFF000, -0x1000, -0x9000]
    for name, opts, objs, base in sets:
        ref = os.path.join(work, "ref-" + name)
        r = py("ntlink.py", "-o", ref, "--timestamp", "1", "--base", hex(base), *opts, *objs)
        if r.returncode:
            record("link %s" % name, False)
            continue
        nb = 0
        fails = []
        targets = [(base + d) & 0xffffffff for d in deltas]
        if base < 0x80000000:
            targets += [0x80123000, 0x8FF00000]  # other 256 MB region
        for t in targets:
            out = os.path.join(work, "%s-%08x" % (name, t))
            r = run([sys.executable, os.path.join(NTPE, "ntlink.py"), "-o", out, "--timestamp", "1",
                     "--base", hex(t)] + opts + objs)
            if r.returncode or not relocsim.compare(ref, out, verbose=False):
                fails.append(hex(t))
            if not r.returncode and not relocsim.compare(out, ref, verbose=False):
                fails.append(hex(t) + " back")
            nb += 1
        record("relocation proof %s: 0x%x -> %d other bases and back" % (name, base, nb), not fails,
               " ".join(fails))
        for b in (base, targets[3], targets[-1]):
            r = py("ldcross.py", "--base", hex(b), *opts, *objs)
            record("GNU ld cross-check %s at 0x%x" % (name, b), r.returncode == 0,
                   r.stdout.strip().splitlines()[-1] if r.stdout else "")

    # sensitivity: the relocation proof must fail when one entry of each type is missing
    ref = os.path.join(work, "ref-edge.sys")
    other = os.path.join(work, "edge.sys-%08x" % 0x133000)
    if os.path.exists(ref) and os.path.exists(other):
        pe = pefmt.PE(ref)
        rel = pe.relocs()
        caught = []
        for t in (pefmt.REL_HIGHADJ, pefmt.REL_LOW, pefmt.REL_HIGHLOW, pefmt.REL_JMPADDR):
            k_ = next(i for i, x in enumerate(rel) if x[1] == t)
            blob = pefmt.build_relocs(rel[:k_] + rel[k_ + 1:])
            raw = bytearray(pe.raw)
            rva, size = pe.dir(5)
            raw[rva:rva + size] = blob + b"\0" * (size - len(blob))
            o = pe.opt_off + pefmt.OPT_SIZE + 8 * 5 + 4
            raw[o:o + 4] = len(blob).to_bytes(4, "little")
            mut = os.path.join(work, "mut-%d.sys" % t)
            open(mut, "wb").write(raw)
            caught.append(not relocsim.compare(mut, other, verbose=False))
        record("relocation proof detects a missing HIGHADJ/LOW/HIGHLOW/JMPADDR entry", all(caught),
               str(caught))

    if stock:
        k = os.path.join(wks, "NTOSKRNL.EXE")
        h = os.path.join(wks, "HALFXS.DLL")
        for img in (os.path.join(SDK, "build/hal.dll"), os.path.join(SDK, "build/null.sys"), edge):
            r = py("impcheck.py", img, k, h)
            record("imports of %s resolve against NTOSKRNL.EXE/HALFXS.DLL" % os.path.basename(img),
                   r.returncode == 0, r.stdout.strip().splitlines()[-1])
        r = py("impcheck.py", k, os.path.join(SDK, "build/hal.dll"))
        record("NTOSKRNL.EXE's 43 HAL imports resolve against our hal.dll", r.returncode == 0,
               r.stdout.strip().splitlines()[-1])

        ours = pefmt.PE(os.path.join(SDK, "build/hal.dll")).exports()
        theirs = pefmt.PE(h).exports()
        a = [(e["ordinal"], e["name"]) for e in ours["entries"]]
        b = [(e["ordinal"], e["name"]) for e in theirs["entries"]]
        record("hal.dll exports == HALFXS.DLL exports (names, ordinals, DLL name)",
               a == b and ours["Name"] == theirs["Name"], "(%d exports)" % len(a))

    nbad = sum(1 for _, ok, _ in results if not ok)
    print("\n%d checks, %d failed" % (len(results), nbad))
    return 1 if nbad else 0


if __name__ == "__main__":
    sys.exit(main())
