#!/usr/bin/env python3
"""test_filter: the FP filter of ps2disk (drivers/ps2disk/fpfilter.c) on the host.

  test_filter.py DIR... [--scan FILE...]

DIR = output of "fpscan.py expand". Every file under DIR/x goes through the filter sector by sector:
a file that fppatch.py corrects must come out corrected (and as the stock file again
after the write side); every other file must not change. --scan: any other data (disk images, ISO files): lists the sectors that the filter would change.
"""
import argparse, ctypes, os, random, struct, subprocess, sys, tempfile

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
sys.path.insert(0, os.path.join(HERE, ".."))
import mkfilter  # noqa: E402


class Stats(ctypes.Structure):
    _fields_ = [(n, ctypes.c_uint32) for n in ("Sectors", "Compared", "Corrected", "Stored", "Files")]


def build(tmp):
    so = os.path.join(tmp, "fp.so")
    subprocess.run(["gcc", "-O2", "-Wall", "-shared", "-fPIC", "-DFP_HOST_TEST", "-I", HERE, "-o", so,
                    os.path.join(ROOT, "drivers", "ps2disk", "fpfilter.c")], check=True)
    L = ctypes.CDLL(so)
    L.FpFilterRead.restype = None
    L.FpFilterFindWrite.restype = ctypes.c_uint32
    return L, Stats.in_dll(L, "FpStats")


def rd(L, d, off=0):
    """FpFilterRead on the whole sectors of d (off: misalignment of the buffer)"""
    n = len(d) // 512
    b = ctypes.create_string_buffer(len(d) + 16)
    base = ctypes.addressof(b)
    p = base + (-base & 7) + off
    ctypes.memmove(p, d, len(d))
    L.FpFilterRead(ctypes.c_void_p(p), n)
    return ctypes.string_at(p, len(d))


def wr(L, d, off=0):
    """the write side, as ps2disk does it"""
    n = len(d) // 512
    b = ctypes.create_string_buffer(len(d) + 16)
    base = ctypes.addressof(b)
    p = base + (-base & 7) + off
    ctypes.memmove(p, d, len(d))
    out, i, s = bytearray(d), 0, ctypes.create_string_buffer(520)
    while i < n:
        i += L.FpFilterFindWrite(ctypes.c_void_p(p + i * 512), n - i)
        if i < n:
            q = ctypes.addressof(s) + (-ctypes.addressof(s) & 7)
            ctypes.memmove(q, p + i * 512, 512)
            L.FpFilterRestore(ctypes.c_void_p(q))
            out[i * 512:i * 512 + 512] = ctypes.string_at(q, 512)
            i += 1
    if ctypes.string_at(p, len(d)) != d:
        raise AssertionError("the write side changed the caller's buffer")
    return bytes(out)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dirs", nargs="*")
    ap.add_argument("--scan", nargs="*", default=[])
    o = ap.parse_args()
    bad = 0

    def check(ok, what):
        nonlocal bad
        if not ok:
            bad += 1
            print("FAIL: " + what)

    with tempfile.TemporaryDirectory() as tmp:
        L, st = build(tmp)
        known = other = compared = sectors = 0
        for top in o.dirs:
            for dp, _, fs in os.walk(os.path.join(top, "x")):
                for f in sorted(fs):
                    p = os.path.join(dp, f)
                    d = open(p, "rb").read()
                    r = mkfilter.patch_file(p, os.path.join(top, "sym"))
                    want = r[1] if r else d
                    st.Files = 0
                    c0, s0 = st.Compared, st.Sectors
                    got = rd(L, d)
                    check(got == want, "%s: read" % p)
                    if not r:
                        other += 1
                        compared += st.Compared - c0
                        sectors += st.Sectors - s0
                        st.Files = 0xffffffff
                        check(rd(L, d) == d and wr(L, d) == d, "%s: changed" % p)
                        continue
                    known += 1
                    for off in (1, 2, 3):
                        st.Files = 0
                        check(rd(L, d, off) == want, "%s: read, buffer + %d" % (p, off))
                    st.Files = 0
                    check(rd(L, want) == want, "%s: corrected file read" % p)
                    check(wr(L, want) == d and wr(L, want, 1) == d, "%s: write" % p)
                    check(wr(L, d) == d, "%s: stock file written" % p)
                    # no sector 0 seen: nothing changes, whatever else is equal
                    st.Files = 0
                    check(rd(L, d[512:]) == d[512:], "%s: without sector 0" % p)
                    # one changed byte anywhere in a known sector: no match
                    rnd = random.Random(len(d))
                    for s in {i // 512 for i in range(0, len(d) & ~3, 4) if d[i:i + 4] != want[i:i + 4]}:
                        for _ in range(64):
                            x = bytearray(d[s * 512:s * 512 + 512])
                            x[rnd.randrange(512)] ^= 1 << rnd.randrange(8)
                            st.Files = 0xffffffff
                            check(rd(L, bytes(x)) == x, "%s: sector %d with one bit changed" % (p, s))
        if o.dirs:
            print("test_filter: %d known files, %d other files; other files: %d of %d sectors compared further" % (
                known, other, compared, sectors))
        for p in o.scan:
            c0, n, hits = st.Compared, 0, []
            with open(p, "rb") as f:
                while True:
                    d = f.read(1 << 22)
                    if not d:
                        break
                    d += bytes(-len(d) % 512)
                    st.Files = 0xffffffff
                    for kind, g in (("read", rd(L, d)), ("write", wr(L, d))):
                        if g != d:
                            hits += [(n + i // 512, kind) for i in range(0, len(d), 512) if d[i:i + 512] != g[i:i + 512]]
                    n += len(d) // 512
            print("scan: %s: %d sectors, %d compared, %d stock sectors, %d corrected sectors" % (
                p, n, (st.Compared - c0) // 2, sum(1 for h in hits if h[1] == "read"),
                sum(1 for h in hits if h[1] == "write")))
            for s, kind in sorted(hits):
                print("  %10d %s" % (s, kind))
    print("test_filter: " + ("FAIL (%d)" % bad if bad else "PASS"))
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
