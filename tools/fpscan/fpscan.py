#!/usr/bin/env python3
"""fpscan: R4000 floating-point words that the R5900 runs without a trap but with another result.

  fpscan.py expand ISO DIR          /MIPS and the MIPS symbols of a NT CD -> DIR/x (expanded
                                    files, original names in DIR/manifest.tsv) and DIR/sym
  fpscan.py scan DIR [-o JSON]      every MIPS PE file under DIR/x; code inside .pdata ranges only
  fpscan.py report JSON... -o MD    summary tables (docs/fpscan/)
  fpscan.py sites JSON CLASS        one line per site of a class (all files)

Classes: fpclass.py (docs/fp-differences.md).
"""
import argparse, bisect, collections, json, os, struct, subprocess, sys

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(ROOT, "tools", "ntpe"))
sys.path.insert(0, os.path.join(ROOT, "tools", "ntscan"))
import cab, fpclass  # noqa: E402
import pefmt  # noqa: E402
from image import parse_coff_symbols  # noqa: E402
from mipsdec import decode  # noqa: E402


# ---------------------------------------------------------------- expand

def expand(iso, out):
    raw = os.path.join(out, "cd")
    subprocess.run(["7z", "x", "-y", "-bd", "-o" + raw, iso, "mips/*", "MIPS/*",
                    "support/debug/mips/symbols/*", "SUPPORT/DEBUG/MIPS/SYMBOLS/*", "-r"],
                   check=True, stdout=subprocess.DEVNULL)
    man = []
    for dp, _, fs in os.walk(raw):
        for f in fs:
            p = os.path.join(dp, f)
            rel = os.path.relpath(p, raw)
            top = rel.split(os.sep)[0].lower()
            d = open(p, "rb").read()
            name = f
            if cab.is_cab(d):
                name = cab.info(d)[0]
                d = cab.unpack(d)
            if top == "mips":
                sub = os.path.dirname(rel)[len("mips"):].strip(os.sep)
                dst = os.path.join(out, "x", sub, name.lower())
            elif d[:2] == b"DI":
                dst = os.path.join(out, "sym", os.path.basename(os.path.dirname(rel)).lower(), name.lower())
            else:
                continue
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            open(dst, "wb").write(d)
            man.append((rel.replace(os.sep, "/"), os.path.relpath(dst, out), "cab" if name != f else "plain"))
    man.sort()
    with open(os.path.join(out, "manifest.tsv"), "w") as o:
        for r in man:
            o.write("\t".join(r) + "\n")
    print("expand: %d files, manifest %s" % (len(man), os.path.join(out, "manifest.tsv")))


# ---------------------------------------------------------------- names

def dbg_symbols(path, timestamp, base):
    """Code symbols (va -> name) of a .DBG file with COFF symbols, if its time stamp matches."""
    d = open(path, "rb").read()
    sig, _, _, _, ts = struct.unpack_from("<HHHHI", d, 0)
    if sig != 0x4944:
        return None, "not a DBG"
    nsec, expsz, dirsz = struct.unpack_from("<III", d, 24)
    if ts != timestamp:
        return None, "DBG time stamp differs"
    p = 48 + 40 * nsec + expsz
    out = {}
    for k in range(dirsz // 28):
        typ, _, _, ptr = struct.unpack_from("<IIII", d, p + 28 * k + 12)
        if typ == 1:
            nsyms, lva = struct.unpack_from("<II", d, ptr)
            for y in parse_coff_symbols(d, ptr + lva, nsyms):
                if y.sect > 0 and y.sclass in (2, 3, 6) and not y.name.startswith((".", "$")):
                    a = y.addr + base
                    if a not in out or y.sclass == 2:
                        out[a] = y.name
    return out, "DBG %d symbols" % len(out) if out else "DBG without COFF symbols"


class Names:
    def __init__(self, syms, exports):
        self.n = dict(exports)
        self.n.update(syms)
        self.keys = sorted(self.n)

    def at(self, a):
        i = bisect.bisect_right(self.keys, a) - 1
        if i < 0:
            return "?"
        k = self.keys[i]
        return self.n[k] if k == a else "%s+0x%x" % (self.n[k], a - k)


# ---------------------------------------------------------------- scan

def gap_chunks(pe, img, regions):
    """Code outside .pdata (leaf routines without an entry, such as win32k!xSqrt): runs of words
    that all decode as valid R4000 instructions and end with `jr` + delay slot."""
    base = pe.base
    cov = sorted((b, e) for b, e, _ in regions)
    out = []
    for s in pe.sections:
        if not (s.flags & pefmt.SCN_CODE) or not s.data:
            continue
        lo, hi = base + s.rva, base + s.rva + (min(s.vsize, s.rawsize) if s.vsize else s.rawsize)
        p = lo
        spans = []
        for b, e in cov:
            if e <= lo or b >= hi:
                continue
            if b > p:
                spans.append((p, b))
            p = max(p, e)
        if p < hi:
            spans.append((p, hi))
        for g0, g1 in spans:
            start = g0
            a = g0
            while a + 4 <= g1:
                w = struct.unpack_from("<I", img, a - base)[0]
                if a == start and w == 0:
                    start = a = a + 4
                    continue
                d = decode(w, a)
                if "UNKNOWN" in d.tags or "MIPS4" in d.tags:
                    start = a = a + 4
                    continue
                if (w & 0xFC1FFFFF) == 0x00000008 and a + 8 <= g1:
                    sw = struct.unpack_from("<I", img, a + 4 - base)[0]
                    sd = decode(sw, a + 4)
                    if "UNKNOWN" in sd.tags or "MIPS4" in sd.tags or sd.delay:
                        start = a = a + 8
                        continue
                    out.append((start, a + 8))
                    start = a = a + 8
                    continue
                a += 4
    return out


def scan_file(path, symdir):
    return scan_pe(open(path, "rb").read(), os.path.basename(path), symdir)


def scan_pe(d, sname, symdir=None):
    """Scan result of one PE file (bytes), or None when it is not a MIPS PE file."""
    if d[:2] != b"MZ":
        return None
    try:
        pe = pefmt.PE(d)
    except (ValueError, struct.error):
        return None
    if pe.Machine != pefmt.MACHINE_R4000:
        return None
    base = pe.base
    exports = {}
    ex = None
    try:
        ex = pe.exports()
    except (ValueError, struct.error):
        pass
    if ex:
        for e in ex["entries"]:
            if e["name"] and not e["forwarder"]:
                exports[base + e["rva"]] = e["name"]
    syms, symnote = {}, "no DBG"
    stem = os.path.splitext(sname)[0].lower()
    if symdir and os.path.isdir(symdir):
        for sub in os.listdir(symdir):
            p = os.path.join(symdir, sub, stem + ".dbg")
            if os.path.exists(p):
                s, symnote = dbg_symbols(p, pe.TimeDateStamp, base)
                if s:
                    syms = s
                    break
    names = Names(syms, exports)
    img = pe.image()
    pd = []
    try:
        pd = [(b, e) for b, e, _, _, _ in pe.pdata() if b and e > b]
    except (ValueError, struct.error):
        pass
    pd.sort()
    counts = collections.Counter()
    gcounts = collections.Counter()
    sites = collections.defaultdict(list)
    relocs, rtargets = set(), set()
    try:
        for r in pe.relocs():
            relocs.add(base + r[0])
            if r[1] == pefmt.REL_HIGHLOW:
                rtargets.add(struct.unpack_from("<I", img, r[0])[0])
    except (ValueError, struct.error, TypeError, IndexError):
        pass
    regions = []
    seen = set()
    for b, e in pd:
        if b not in seen and b - base >= 0 and e - base <= len(img):
            seen.add(b)
            regions.append((b, e, "pdata"))
    jals = set()
    for b, e, _ in regions:
        for i, w in enumerate(struct.unpack_from("<%dI" % ((e - b) // 4), img, b - base)):
            if w >> 26 == 3:
                jals.add(((b + 4 * i + 4) & 0xF0000000) | ((w & 0x3FFFFFF) << 2))
    entries = jals | rtargets | set(exports)
    gaps = gap_chunks(pe, img, regions)
    for g0, g1 in gaps:
        regions.append((g0, g1, "gap" if g0 in entries else "gap?"))
    nfunc = words = gapw = 0
    for b, e, src in sorted(regions):
        n = (e - b) // 4
        ws = struct.unpack_from("<%dI" % n, img, b - base)
        if src == "pdata":
            nfunc += 1
            words += n
        else:
            gapw += n
        rm = None
        add64 = set(fpclass.add64_sites(ws, b, entries))
        for i, w in enumerate(ws):
            k = "ADD64" if i in add64 else fpclass.classify(w)
            if not k:
                continue
            if src != "pdata":
                gcounts[k] += 1
            if k == "D_OPS" and not (((w >> 21) & 31) in (17, 21) and (w & 63) in (36, 37)):
                counts[k] += 1
                continue
            if rm is None:
                rm = fpclass.rm_track(ws, b, entries)
            a = b + 4 * i
            if k == "D_OPS":
                counts[k] += 1
                if rm[a] in ("entry", "restored", "RN"):
                    continue
                k = "D_CVT_RM"
            counts[k] += 1
            if k in ("CVTSW", "S_ARITH", "S_BIT", "S_CMPN", "S_CMPT", "S_TRAP", "FCSR_RD", "C1_MOVE", "C1_LS",
                     "C1_LSD", "C1_BR"):
                continue
            sec = pe.section_of(a - base)
            foff = sec.rawptr + (a - base - sec.rva)
            sites[k].append(dict(va=a, off=foff, w=w, func=names.at(b), at=names.at(a), rm=rm[a],
                                 reloc=a in relocs, src=src, fstart=b, fend=e))
    total_code = sum(len(s.data) // 4 for s in pe.sections if s.flags & pefmt.SCN_CODE)
    return dict(file=sname, size=len(d), timestamp=pe.TimeDateStamp, checksum=pe.opt["CheckSum"], base=base,
                pdata=len(pd), funcs=nfunc, words=words, gap_words=gapw, gap_chunks=len(gaps), code_words=total_code, names=symnote,
                exports=len(exports), counts=dict(counts), gap_counts=dict(gcounts), sites=dict(sites))


def scan_tree(top):
    symdir = os.path.join(top, "sym")
    man = {}
    mp = os.path.join(top, "manifest.tsv")
    if os.path.exists(mp):
        for line in open(mp):
            cdp, xp, kind = line.rstrip("\n").split("\t")
            man[xp] = (cdp, kind)
    out = []
    xr = os.path.join(top, "x")
    for dp, _, fs in sorted(os.walk(xr)):
        for f in sorted(fs):
            p = os.path.join(dp, f)
            r = scan_file(p, symdir)
            if r:
                rel = os.path.relpath(p, top)
                r["path"] = os.path.relpath(p, xr)
                r["cd"], r["packed"] = man.get(rel, (None, None))
                out.append(r)
    return out


# ---------------------------------------------------------------- report

def report(jsons, out):
    L = ["# fpscan results", "",
         "Made by `tools/fpscan/fpscan.py` (do not edit). Counts are words inside .pdata function",
         "ranges, plus leaf code outside .pdata (`gap_chunks`), of every MIPS PE file in /MIPS of the",
         "CD (expanded). Classes and meaning: docs/fp-differences.md.", ""]
    for jp in jsons:
        J = json.load(open(jp))
        files = J["files"]
        L += ["## %s" % J["medium"], ""]
        tot = collections.Counter()
        for f in files:
            tot.update(f["counts"])
        L += ["%d MIPS PE files, %d functions (.pdata), %d words in them, %d words of leaf code outside .pdata (code sections: %d words)." % (
            len(files), sum(f["funcs"] for f in files), sum(f["words"] for f in files), sum(f["gap_words"] for f in files),
            sum(f["code_words"] for f in files)), ""]
        L += ["| class | words | files | traps | meaning |", "|---|---:|---:|---|---|"]
        for k in fpclass.ORDER + ["D_CVT_RM"]:
            if k not in tot:
                continue
            nf = sum(1 for f in files if f["counts"].get(k))
            t, tr = fpclass.CLASSES.get(k, ("D-format convert after a ctc1 that sets RM (emulated with RN)", True))
            L.append("| %s | %d | %d | %s | %s |" % (k, tot[k], nf, "yes" if tr else "no", t))
        L += ["", "### Files with single-precision arithmetic, sqrt.s, cvt.w.s or ctc1", "",
              "| file | S arith | S cmp (native/trap) | sqrt.s R4000 form | cvt.w.s | cvt.s.w | ctc1 $31 | D ops | names |",
              "|---|---:|---:|---:|---:|---:|---:|---:|---|"]
        key = lambda f: -(f["counts"].get("S_ARITH", 0) + f["counts"].get("CVTWS", 0) * 10 +
                          f["counts"].get("SQRT_R4K", 0) * 100)
        for f in sorted(files, key=key):
            c = f["counts"]
            if not (c.get("S_ARITH") or c.get("SQRT_R4K") or c.get("CVTWS") or c.get("FCSR_WR")
                    or c.get("S_CMPN") or c.get("CVTSW")):
                continue
            L.append("| %s | %d | %d/%d | %d | %d | %d | %d | %d | %s |" % (
                f["path"], c.get("S_ARITH", 0), c.get("S_CMPN", 0), c.get("S_CMPT", 0), c.get("SQRT_R4K", 0),
                c.get("CVTWS", 0), c.get("CVTSW", 0), c.get("FCSR_WR", 0), c.get("D_OPS", 0),
                "DBG" if f["names"].startswith("DBG") and "symbols" in f["names"] and "without" not in f["names"]
                else "exports"))
        for k in ("SQRT_R4K", "CVTWS", "D_CVT_RM", "ODD64", "ADD64", "MULT_RD", "S_R59", "R59_OP", "SQRT_EE"):
            rows = [(f["path"], s) for f in files for s in f["sites"].get(k, [])]
            if not rows:
                continue
            L += ["", "### Sites: %s (%d)" % (k, len(rows)), "", "| file | address | word | where | RM in force |",
                  "|---|---|---|---|---|"]
            for p, s in rows:
                L.append("| %s | %08x | %08x | %s | %s |" % (p, s["va"], s["w"], s["at"], s["rm"]))
        L.append("")
    open(out, "w").write("\n".join(L) + "\n")


def main():
    ap = argparse.ArgumentParser()
    sp = ap.add_subparsers(dest="cmd", required=True)
    a = sp.add_parser("expand")
    a.add_argument("iso")
    a.add_argument("dir")
    a = sp.add_parser("scan")
    a.add_argument("dir")
    a.add_argument("-o", "--out")
    a.add_argument("-m", "--medium", default="")
    a = sp.add_parser("report")
    a.add_argument("json", nargs="+")
    a.add_argument("-o", "--out", required=True)
    a = sp.add_parser("sites")
    a.add_argument("json")
    a.add_argument("cls")
    o = ap.parse_args()
    if o.cmd == "expand":
        expand(o.iso, o.dir)
    elif o.cmd == "scan":
        files = scan_tree(o.dir)
        J = dict(medium=o.medium or o.dir, files=files)
        if o.out:
            json.dump(J, open(o.out, "w"), indent=0)
        tot = collections.Counter()
        for f in files:
            tot.update(f["counts"])
        print("scan: %d MIPS PE files, %d functions" % (len(files), sum(f["funcs"] for f in files)))
        for k in fpclass.ORDER + ["D_CVT_RM"]:
            if tot[k]:
                print("  %-9s %7d words in %d files" % (k, tot[k], sum(1 for f in files if f["counts"].get(k))))
    elif o.cmd == "report":
        report(o.json, o.out)
    elif o.cmd == "sites":
        J = json.load(open(o.json))
        for f in J["files"]:
            for s in f["sites"].get(o.cls, []):
                print("%-14s %08x off %06x %08x %-40s rm=%s%s" % (f["path"], s["va"], s["off"], s["w"], s["at"],
                                                                 s["rm"], " RELOC" if s["reloc"] else ""))


if __name__ == "__main__":
    main()
