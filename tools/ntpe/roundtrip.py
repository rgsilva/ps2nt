#!/usr/bin/env python3
"""Rebuild the tables of stock NT MIPS images with the ntpe writers and compare bytes.

Usage: roundtrip.py IMAGE [IMAGE ...]
Checks: export directory, base relocation blocks, import descriptors/lookup tables/hint-name
entries/DLL names, IAT, .pdata, PE + section headers, checksum.
Exit status 1 if a check that must match does not.
"""
import sys, os, struct

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pefmt  # noqa: E402
from pefmt import PE  # noqa: E402


def first_diff(a, b):
    for i, (x, y) in enumerate(zip(a, b)):
        if x != y:
            return i
    return min(len(a), len(b)) if len(a) != len(b) else -1


def check(name, got, want, res):
    d = first_diff(got, want)
    ok = d < 0
    res.append((name, ok, len(want), "" if ok else "first diff at +0x%x (got %d bytes, want %d)" %
                (d, len(got), len(want))))
    return ok


def rt_exports(pe, res):
    ex = pe.exports()
    if not ex:
        return
    ents = [dict(ordinal=e["ordinal"], rva=e["rva"], name=e["name"], forwarder=e["forwarder"])
            for e in ex["entries"] if e["rva"]]
    got = pefmt.build_exports(ex["rva"], ex["Name"], ents, base=ex["Base"],
                              timestamp=ex["TimeDateStamp"], characteristics=ex["Characteristics"],
                              version=(ex["MajorVersion"], ex["MinorVersion"]))
    check("export directory", got, pe.read(ex["rva"], ex["size"]), res)


def rt_relocs(pe, res):
    rva, size = pe.dir(5)
    if not rva:
        return
    got = pefmt.build_relocs(pe.relocs())
    check("base relocations", got, pe.read(rva, size), res)


def rt_imports(pe, res):
    """Encode every import element with the ntpe writers, place it at the address the stock file
    uses for it, and compare the whole import region (descriptors to the last DLL name) and the IAT.
    The element order is the MS linker's; the encoding is ours."""
    imps = pe.imports()
    if not imps:
        return
    rva, _ = pe.dir(1)
    pieces = []  # (rva, bytes)
    desc = bytearray()
    for d in imps:
        desc += struct.pack("<5I", d["OriginalFirstThunk"], d["TimeDateStamp"], d["ForwarderChain"],
                            d["NameRva"], d["FirstThunk"])
    desc += b"\0" * 20
    pieces.append((rva, bytes(desc)))
    iat = []
    for d in imps:
        thunks = [s["thunk"] if s["name"] is None else s["thunk"] for s in d["symbols"]]
        tbl = b"".join(struct.pack("<I", t) for t in thunks) + b"\0" * 4
        if d["OriginalFirstThunk"]:
            pieces.append((d["OriginalFirstThunk"], tbl))
        iat.append((d["FirstThunk"], tbl))
        for s in d["symbols"]:
            if s["name"] is not None:
                pieces.append((s["thunk"], pefmt.hint_name(s["hint"], s["name"])))
        nm = d["Name"].encode("latin1") + b"\0"
        if len(nm) & 1:
            nm += b"\0"
        pieces.append((d["NameRva"], nm))
    pieces.sort()
    lo = pieces[0][0]
    hi = max(r + len(b) for r, b in pieces)
    region = bytearray(hi - lo)
    covered = bytearray(hi - lo)
    for r, b in pieces:
        region[r - lo:r - lo + len(b)] = b
        covered[r - lo:r - lo + len(b)] = b"\1" * len(b)
    want = bytearray(pe.read(lo, hi - lo))
    gaps = sum(1 for k in range(len(covered)) if not covered[k] and want[k])
    check("import region (%d DLLs)" % len(imps), bytes(region), bytes(want), res)
    res.append(("import region gaps nonzero", gaps == 0, gaps, ""))
    got = b"".join(b for _, b in sorted(iat))
    lo = min(r for r, _ in iat)
    check("IAT", got, pe.read(lo, len(got)), res)


def rt_pdata(pe, res):
    rva, size = pe.dir(3)
    if not rva:
        return
    got = pefmt.build_pdata(pe.pdata())
    check(".pdata (sorted)", got, pe.read(rva, size), res)


def rt_headers(pe, res):
    secs = [pefmt.PESection(s.name, s.vsize, s.rva, s.rawsize, s.rawptr, s.flags, b"", s.relptr,
                            s.lineptr, s.nrel, s.nline) for s in pe.sections]
    h = pefmt.build_headers(pe.Machine, pe.Characteristics, pe.TimeDateStamp, pe.opt, pe.dirs, secs,
                            pe.e_lfanew)
    a = pe.e_lfanew
    end = pe.opt_off + pe.SizeOfOptionalHeader + 40 * len(secs)
    want = bytearray(pe.raw[a:end])
    # symbol table pointer/count are stale COFF leftovers in the stock files
    struct.pack_into("<II", want, 12, 0, 0)
    check("PE + section headers", h[a:end], bytes(want), res)
    ck = pefmt.pe_checksum(pe.raw, pe.opt_off + pefmt.CHECKSUM_OFF)
    res.append(("checksum", ck == pe.opt["CheckSum"], 4, "computed 0x%x, file 0x%x" %
                (ck, pe.opt["CheckSum"])))
    ock = pefmt.osloader_checksum(pe)
    res.append(("checksum (osloader method)", ock == pe.opt["CheckSum"], 4, "computed 0x%x" % ock))


def main(paths):
    bad = 0
    for p in paths:
        pe = PE(p)
        res = []
        for f in (rt_headers, rt_exports, rt_relocs, rt_imports, rt_pdata):
            f(pe, res)
        print(os.path.basename(p))
        for name, ok, n, msg in res:
            print("  %-28s %-5s %6d bytes %s" % (name, "OK" if ok else "DIFF", n, msg))
            bad += not ok
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
