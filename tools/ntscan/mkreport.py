#!/usr/bin/env python3
"""mkreport.py [DIR]: runs ntscan on the NT MIPS binaries of DIR (default nt/wks: .EXE, .DLL and their .DBG,
from the user's CD) and writes the per-address lists and a report to out/ntscan/ (ignored: Microsoft code)."""
import collections, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from image import Image
from scan import Scan, CLASS_KEYS, CLASS_DESC, fkey
from ntscan import full_text, status_desc, hit_line
from mipsdec import CP0

ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
NT = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.join(ROOT, "nt", "wks")
SYM = NT
DOCS = os.path.join(ROOT, "out", "ntscan")
BINS = [("NTOSKRNL.EXE", "NTOSKRNL.DBG"), ("NTKRNLMP.EXE", "NTKRNLMP.DBG"), ("HALFXS.DLL", "halfxs.dbg"),
        ("HALACR.DLL", "halacr.dbg"), ("HALR94A.DLL", "halr94a.dbg"), ("osloader.exe", None),
        ("SETUPLDR.", None), ("ARCINST.EXE", None)]
BINS = [(b, g if g and os.path.exists(os.path.join(SYM, g)) else None) for b, g in BINS if os.path.exists(os.path.join(NT, b))]
DETAIL = [b for b, _ in BINS if b in ("NTOSKRNL.EXE", "HALFXS.DLL")]


def table(headers, rows):
    out = ["| " + " | ".join(headers) + " |", "|" + "|".join("---" for _ in headers) + "|"]
    for r in rows:
        out.append("| " + " | ".join(str(x) for x in r) + " |")
    return out


def fn(h):
    return h.fname if h.infunc else "(outside) " + h.fname.split("+")[0]


def per_func(sc, tag, pred=None, limit=None):
    c = collections.OrderedDict()
    for h in sc.hits:
        if tag in h.tags and (pred is None or pred(h)):
            k = fkey(h)
            e = c.setdefault(k, [fn(h), h.fstart, collections.Counter()])
            e[2][h.detail if tag in ("C1ARITH", "CACHE") and h.detail else h.mnem] += 1
    rows = [(e[0], sum(e[2].values()), ", ".join("%s %d" % (m, n) for m, n in e[2].most_common())) for e in c.values()]
    rows.sort(key=lambda r: (-r[1], r[0]))
    return rows


def addr_list(hs):
    return ["| %08x | %s | %s | %s |" % (h.addr, h.text, fn(h) + ("+0x%x" % (h.addr - h.fstart) if h.infunc and h.addr != h.fstart else ""),
                                         "yes" if h.delay else "") for h in hs]


def detail(sc, name, md):
    md.append("### %s: detail\n" % name)
    # class 1
    ll = [h for h in sc.hits if "LLSC" in h.tags]
    md.append("#### Class 1: LL/SC/LLD/SCD (%d instructions)\n" % len(ll))
    cm = collections.Counter(h.mnem for h in ll)
    md.append("By opcode: " + (", ".join("%s %d" % kv for kv in sorted(cm.items())) or "none") + ". In a delay slot: %d. Outside known functions: %d.\n" % (
        sum(1 for h in ll if h.delay), sum(1 for h in ll if not h.infunc)))
    rows = per_func(sc, "LLSC")
    md += table(["function", "count", "opcodes"], rows) + [""]
    # class 2
    dm = [h for h in sc.hits if "DMULDIV" in h.tags]
    md.append("#### Class 2: DMULT/DMULTU/DDIV/DDIVU (%d instructions)\n" % len(dm))
    if dm:
        md += ["| address | instruction | function | delay slot |", "|---|---|---|---|"] + addr_list(dm) + [""]
    # class 3 summary
    i64 = [h for h in sc.hits if "INT64" in h.tags]
    md.append("#### Class 3: other 64-bit integer ops (%d instructions, summary only)\n" % len(i64))
    cm = collections.Counter(h.mnem for h in i64)
    md.append("By opcode: " + ", ".join("%s %d" % kv for kv in cm.most_common()) + ".\n")
    md.append("Top functions:\n")
    md += table(["function", "count", "opcodes"], [(r[0], r[1], r[2]) for r in per_func(sc, "INT64")[:15]]) + [""]
    # class 4
    md.append("#### Class 4: COP1\n")
    for tag, title in (("C1MOVE", "4a moves/control"), ("C1LS", "4b loads/stores"), ("C1ARITH", "4c arithmetic/compare/convert"),
                       ("C1BR", "4d branches")):
        hs = [h for h in sc.hits if tag in h.tags]
        md.append("**%s**: %d instructions, %d functions, outside known functions: %d, in delay slot: %d.\n" % (
            title, len(hs), len({h.fstart for h in hs if h.infunc}), sum(1 for h in hs if not h.infunc), sum(1 for h in hs if h.delay)))
        if hs:
            md += table(["function", "count", "opcodes"], per_func(sc, tag)) + [""]
    # class 5
    ch = [h for h in sc.hits if "CACHE" in h.tags]
    md.append("#### Class 5: CACHE (%d instructions)\n" % len(ch))
    if ch:
        cc = collections.Counter(h.detail for h in ch)
        md += table(["cache / operation (op field)", "count"], sorted(cc.items())) + [""]
        md += ["| address | instruction | function | op decoded | delay slot |", "|---|---|---|---|---|"]
        for h in ch:
            md.append("| %08x | %s | %s | %s | %s |" % (h.addr, h.text, fn(h) + ("+0x%x" % (h.addr - h.fstart) if h.infunc and h.addr != h.fstart else ""), h.detail, "yes" if h.delay else ""))
        md.append("")
    # class 6
    md.append("#### Class 6: COP0\n")
    ct = sc.cp0_table()
    md.append("Register use, all MFC0/MTC0/DMFC0/DMTC0:\n")
    md += table(["register", "reads (mfc0)", "writes (mtc0)", "dmfc0", "dmtc0"],
                [(r, ct.get((r, "mfc0"), 0), ct.get((r, "mtc0"), 0), ct.get((r, "dmfc0"), 0), ct.get((r, "dmtc0"), 0))
                 for r in CP0 if any(ct.get((r, m)) for m in ("mfc0", "mtc0", "dmfc0", "dmtc0"))]) + [""]
    tl = [h for h in sc.hits if "C0TLB" in h.tags]
    md.append("TLB/ERET instructions (%d): " % len(tl) + ", ".join("%s %d" % kv for kv in sorted(collections.Counter(h.mnem for h in tl).items())) + ".\n")
    md += table(["function", "count", "opcodes"], per_func(sc, "C0TLB")) + [""]
    for title, hs in sc.cp0_lists().items():
        if title == "Status writes":
            continue
        md.append("**%s** (%d)\n" % (title, len(hs)))
        if hs:
            md += ["| address | instruction | function | delay slot |", "|---|---|---|---|"] + addr_list(hs) + [""]
    sw = sc.status_writes()
    md.append("**Status writes** (%d, in %d functions). Per function:\n" % (len(sw), len({h.fstart for h, *_ in sw if h.infunc})))
    pf = collections.OrderedDict()
    for h, rt, k, v, br in sw:
        e = pf.setdefault(fkey(h), [fn(h), 0, 0, 0])
        e[1] += 1
        if k == "c":
            e[2] += 1
            if v & (1 << 29):
                e[3] += 1
    md += table(["function", "writes", "constant", "constant with CU1"], sorted(pf.values(), key=lambda r: (-r[1], r[0]))) + [""]
    # class 7
    md.append("#### Class 7: source of each Status write\n")
    nconst = sum(1 for x in sw if x[2] == "c")
    md.append("Constant: %d (CU1 set in %d). Computed: %d. Look-back is up to 12 instructions inside the function, straight-line, branches are not followed.\n" % (
        nconst, sum(1 for x in sw if x[2] == "c" and x[3] & (1 << 29)), len(sw) - nconst))
    cv = collections.Counter(x[3] for x in sw if x[2] == "c")
    if cv:
        md.append("Constant values:\n")
        md += table(["value", "count", "CU1 (bit 29)", "functions"], [
            ("0x%08x" % v, n, "set" if v & (1 << 29) else "clear",
             ", ".join(sorted({fn(h) for h, rt, k, vv, br in sw if k == "c" and vv == v})[:8])) for v, n in sorted(cv.items())]) + [""]
    cs = collections.Counter(tuple(sorted(x[3])) for x in sw if x[2] != "c")
    md.append("Computed values, by visible sources:\n")
    md += table(["sources", "count"], [(", ".join(k) or "(none)", n) for k, n in cs.most_common()]) + [""]
    md.append("Every Status write with its source:\n")
    md += ["```"]
    for h, rt, k, v, br in sw:
        md.append("%08x %-28s %s%s" % (h.addr, fn(h) + ("+0x%x" % (h.addr - h.fstart) if h.infunc and h.addr != h.fstart else ""),
                                       status_desc(k, v), " (branch in window)" if br else ""))
    md += ["```", ""]
    # class 8
    md.append("#### Class 8: PRId reads, next 12 instructions\n")
    for h in sc.cp0_lists()["PRId reads"]:
        md.append("`%08x` in %s%s\n" % (h.addr, fn(h), " (in delay slot)" if h.delay else ""))
        md += ["```"] + sc.prid_disasm(h) + ["```", ""]
    if not sc.cp0_lists()["PRId reads"]:
        md += ["None.", ""]
    # class 9
    md.append("#### Class 9: branch-likely, traps, SYNC, MOVN/MOVZ, MIPS IV, unknown\n")
    rows = []
    for k in ("BRL", "TRAP", "SYNC", "MOVNZ", "MIPS4", "COP2", "UNKNOWN"):
        hs = [h for h in sc.hits if k in h.tags]
        inf = [h for h in hs if h.infunc]
        rows.append((CLASS_DESC[k], len(hs), len(inf), len({h.fstart for h in inf}), len(hs) - len(inf)))
    md += table(["class", "count", "in known functions", "functions", "outside"], rows) + [""]
    for k in ("BRL", "TRAP", "MOVNZ", "MIPS4", "COP2"):
        hs = [h for h in sc.hits if k in h.tags]
        md.append("%s by opcode: " % k + ", ".join("%s %d" % kv for kv in collections.Counter(h.mnem for h in hs).most_common()) + ".\n")
    uk = [h for h in sc.hits if "UNKNOWN" in h.tags and h.infunc]
    md.append("Unknown opcodes inside known functions (%d):\n" % len(uk))
    if uk:
        md += ["| address | word | function | note |", "|---|---|---|---|"]
        for h in uk:
            md.append("| %08x | %08x | %s | %s |" % (h.addr, h.w, fn(h) + "+0x%x" % (h.addr - h.fstart), h.detail))
        md.append("")
    mv = [h for h in sc.hits if ("MOVNZ" in h.tags or "SYNC" in h.tags or "MIPS4" in h.tags or "COP2" in h.tags) and h.infunc]
    md.append("MOVN/MOVZ/SYNC/MIPS IV/COP2 inside known functions (%d):\n" % len(mv))
    if mv:
        md += ["| address | instruction | function |", "|---|---|---|"] + ["| %08x | %s | %s+0x%x |" % (h.addr, h.text, h.fname, h.addr - h.fstart) for h in mv] + [""]
    # class 11
    md.append("#### Class 11: exception vector references\n")
    vr = sc.vector_refs()
    md.append("Code that loads 0x80000000, 0xA0000000 or 0xBFC00000 with LUI and then uses it with an offset of 0x80, 0x100, 0x180, 0x200 (or a memory access at offset 0): %d sites.\n" % len(vr))
    nz = [v for v in vr if any(not u[0].endswith("+0") for u in v[3])]
    md.append("With a vector offset other than 0: %d sites, in these functions: %s.\n" % (len(nz), ", ".join(sorted({v[1] for v in nz})) or "none"))
    md += ["```"]
    for a0, f, infn, uses in vr:
        md.append("%08x %s%s: %s" % (a0, f, "" if infn else " (outside)", ", ".join("%s@%08x(%s)" % (u[0], u[2], u[1]) for u in uses)))
    md += ["```", ""]
    md.append("#### Appendix: related symbols (names matching Tlb Exception Vector Interlocked Float Fpu Emulat Cache Sweep Flush Prid Processor)\n")
    md += ["```"] + ["%08x %-44s %-6s %-10s %s" % x for x in sc.symbols_appendix()] + ["```", ""]


def main():
    os.makedirs(DOCS, exist_ok=True)
    os.makedirs(os.path.join(DOCS, "ntscan"), exist_ok=True)
    md = ["# ntscan report: R5900-problem instructions in the NT 4.0 MIPS binaries\n"]
    md.append("Generated by `tools/ntscan/mkreport.py` (scanner: `tools/ntscan/ntscan.py`). Per-address lists: `<binary>.txt`.\n")
    md.append("""## Method

- Every 4-byte word of every code section (.text, INIT, PAGE; raw COFF: .text) is decoded by its own decoder (`mipsdec.py`) as MIPS III plus the few MIPS IV encodings. Words with reserved bits set are treated as unknown, so most data words do not decode as code.
- Function ranges: the `.pdata` exception directory (5-dword entries) plus function symbols with a size (COFF aux record) that `.pdata` does not cover (assembly leaf routines). Raw COFF files have no `.pdata`; their ranges come from sized function symbols only.
- A hit "outside known functions" is not inside any of those ranges. In NTOSKRNL.EXE these are almost all literal pools, jump tables and import thunks inside `.text`. Their class is shown in the tables as `outside`.
- Symbol names come from the separate DBG files (COFF symbols; values are RVAs, the image base is added). The kernel and HAL DBG timestamps match the images.
- "Functions" in the tables counts distinct known functions only.
- In delay slot: the previous word is a branch or jump.
""")
    scans = {}
    for name, dbg in BINS:
        path = os.path.join(NT, name)
        sc = Scan(Image(path, os.path.join(SYM, dbg) if dbg else None))
        scans[name] = sc
        txt = name.rstrip(".") + ".txt"
        open(os.path.join(DOCS, txt), "w").write(full_text(sc, name))
    md.append("## Summary tables\n")
    for name, dbg in BINS:
        sc = scans[name]
        im = sc.img
        nf_pd = sum(1 for r in sc.fm.ranges if r[2] == "pdata")
        nf_sy = sum(1 for r in sc.fm.ranges if r[2] == "sym")
        md.append("### %s\n" % name)
        md.append("%s image, %d code words, %d function ranges (%d from .pdata, %d from sized symbols), %d symbols%s. Detail file: `%s.txt`.\n" % (
            "PE" if im.kind == "pe" else "raw COFF", sc.total_words, len(sc.fm.ranges), nf_pd, nf_sy, len(im.syms),
            "" if not dbg else ", symbols from " + dbg, name.rstrip(".")))
        rows = sc.summary()
        tot = len(sc.hits)
        outs = sum(1 for h in sc.hits if not h.infunc)
        md.append("Tagged words: %d, of which %d (%.0f%%) are outside any known function. Instruction classes 1, 2, 4, 5, 6 (the ones that matter for patching): %d hits, %d outside any known function.\n" % (
            tot, outs, 100.0 * outs / max(tot, 1),
            sum(1 for h in sc.hits if set(h.tags) & {"LLSC", "DMULDIV", "C1MOVE", "C1LS", "C1ARITH", "C1BR", "CACHE", "C0MOVE", "C0TLB"}),
            sum(1 for h in sc.hits if not h.infunc and set(h.tags) & {"LLSC", "DMULDIV", "C1MOVE", "C1LS", "C1ARITH", "C1BR", "CACHE", "C0MOVE", "C0TLB"})))
        md += table(["class", "count", "functions", "outside known functions", "in delay slot"],
                    [(CLASS_DESC[k], n, nf, o, d) for k, n, nf, o, d in rows]) + [""]
    vp = os.path.join(DOCS, "validation.txt")
    md.append("## Decoder validation\n")
    md.append("""The decoder was compared word by word with `mips64r5900el-ps2-elf-objdump -D -b binary -m mips:4000 -EL -M no-aliases` (Docker image ps2dev/ps2dev:v2.0.0) on every code word of all 8 binaries (`tools/ntscan/validate.py`). `-m mips:isa3` is refused by this objdump; `mips:4000` (R4000, MIPS III) works. Compared: mnemonic for every word, plus the COP0 register number of MFC0/MTC0/DMFC0/DMTC0 and the op field of CACHE. Operands of other instructions are not compared. All-zero words are skipped.

Result: no mismatch on any instruction the R4000 knows. The remaining differences are only these cases:
- MIPS IV encodings (MOVZ, MOVCI, COP1X, MADD/MSUB.fmt, PREFX): objdump `mips:4000` prints `.word`; the decoder names them and tags them MIPS4/MOVNZ.
- COP2 words: objdump `.word`, decoder `cop2`.
- JALX (opcode 29), generic `c0`/`c1` words: objdump decodes them as MIPS16 or generic coprocessor; the decoder calls them unknown. They are data (strings, tables) in every case checked.
- Almost all of these are outside known functions. The few inside known functions are literal strings placed inside a function range (for example MiReorderTree+0x298 in NTOSKRNL, INIT-section literals in the HALs).

The same words were also run through `-m mips:5900` (the R5900 view). It prints `.word` for LL, SC, LLD, SCD, LDC1, SDC1, DMULT/DDIV family, COP1 double (`.d`) operations, DMFC0/DMTC0, DMFC1/DMTC1 and others, which agrees with the classes reported here. Full output: `validation.txt` (validate.py).

NTOSKRNL.EXE block of that file:

```
""")
    if os.path.exists(vp):
        blk = open(vp).read().split("\n\n")[0]
        md.append(blk)
    md.append("```\n")
    md.append("## Detail\n")
    for name in DETAIL:
        detail(scans[name], name, md)
    open(os.path.join(DOCS, "report.md"), "w").write("\n".join(md) + "\n")
    print("wrote", os.path.join(DOCS, "report.md"))


if __name__ == "__main__":
    main()
