#!/usr/bin/env python3
"""ntscan: list instructions in a MIPS PE/COFF image that are a problem on the R5900.

usage: ntscan.py IMAGE [--dbg FILE.DBG] [--json] [--class LLSC,DMULDIV,...] [--summary] [--appendix]
Classes: LLSC DMULDIV INT64 C1MOVE C1LS C1ARITH C1BR CACHE C0MOVE C0TLB C0OTHER BRL TRAP SYNC MOVNZ MIPS4 COP2 UNKNOWN
"""
import argparse, json, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from image import Image, FuncMap
from scan import Scan, CLASS_INFO, CLASS_KEYS, CLASS_DESC, fkey
from mipsdec import CP0


def hit_line(h):
    where = "%s" % h.fname if h.infunc else "%s (outside known functions)" % h.fname
    if h.infunc and h.fstart is not None and h.addr != h.fstart:
        where += "+0x%x" % (h.addr - h.fstart)
    extra = ""
    if h.detail and h.detail != h.mnem:
        extra = "  ; " + h.detail
    return "%08x  %08x  %-34s %s%s%s" % (h.addr, h.w, h.text, where, "  [in delay slot]" if h.delay else "", extra)


def summary_table(sc):
    lines = ["%-62s %8s %10s %9s %9s" % ("class", "count", "functions", "outside", "in delay")]
    for k, n, nf, out, dl in sc.summary():
        lines.append("%-62s %8d %10d %9d %9d" % (CLASS_DESC[k], n, nf, out, dl))
    return lines


def header(sc, path):
    im = sc.img
    ranges = sc.fm.ranges
    return ["file: %s" % path, "kind: %s, image base 0x%x, sections: %s" % (
        im.kind, im.base, ", ".join("%s@0x%x+0x%x" % (s.name, s.va, len(s.data)) for s in im.sections if s.flags & 0x20)),
        "function ranges: %d from %s; code words scanned: %d; symbols: %d%s" % (
            len(ranges), sc.fm.source, sc.total_words, len(im.syms),
            "" if not hasattr(im, "dbg_match") else " (DBG timestamp %s)" % ("matches" if im.dbg_match else "DOES NOT MATCH"))]


def full_text(sc, path, classes=None, appendix=True):
    out = header(sc, path) + [""]
    out += summary_table(sc) + [""]
    for k in CLASS_KEYS:
        if classes and k not in classes:
            continue
        hs = [h for h in sc.hits if k in h.tags]
        out.append("== %s: %d" % (CLASS_DESC[k], len(hs)))
        out += [hit_line(h) for h in hs]
        out.append("")
    if not classes or "C0MOVE" in classes:
        out.append("== COP0 register use (mnemonic, register: count)")
        for (r, m), n in sorted(sc.cp0_table().items()):
            out.append("  %-6s %-10s %d" % (m, r, n))
        out.append("")
    if not classes or "C0MOVE" in classes:
        out.append("== Status writes: value source")
        for h, rt, kind, val, br in sc.status_writes():
            out.append("%s" % hit_line(h))
            out.append("    -> %s%s" % (status_desc(kind, val), "  (branch inside look-back window)" if br else ""))
        out.append("")
        out.append("== PRId reads: next 12 instructions")
        for h in sc.cp0_lists()["PRId reads"]:
            out.append(hit_line(h))
            out += ["    " + x for x in sc.prid_disasm(h)]
        out.append("")
    out.append("== Exception vector references (lui 0x8000/0xA000/0xBFC0 + vector offset)")
    for a0, fn, infn, uses in sc.vector_refs():
        out.append("%08x  %s%s: %s" % (a0, fn, "" if infn else " (outside)", ", ".join("%s @%08x %s" % (u[0], u[2], u[1]) for u in uses)))
    out.append("")
    if appendix:
        out.append("== Related symbols")
        for a, n, s, t, e in sc.symbols_appendix():
            out.append("%08x  %-40s %-8s %-10s %s" % (a, n, s, t, e))
    return "\n".join(out) + "\n"


def status_desc(kind, val):
    if kind == "c":
        return "constant 0x%08x, CU1 (bit 29) %s" % (val, "SET" if val & (1 << 29) else "clear")
    return "computed (sources: %s)" % ", ".join(sorted(val))


def to_json(sc, path, classes=None):
    hits = []
    for h in sc.hits:
        if classes and not (set(h.tags) & classes):
            continue
        hits.append({"addr": h.addr, "word": h.w, "text": h.text, "classes": list(h.tags), "detail": h.detail,
                     "cp0": CP0[h.cp0] if h.cp0 is not None else None, "in_delay_slot": h.delay,
                     "function": h.fname, "function_start": h.fstart, "in_known_function": h.infunc})
    return {"file": path, "kind": sc.img.kind, "base": sc.img.base, "function_source": sc.fm.source,
            "function_count": len(sc.fm.ranges), "code_words": sc.total_words,
            "summary": [dict(zip(("class", "count", "functions", "outside_functions", "in_delay_slot"), r)) for r in sc.summary()],
            "hits": hits,
            "status_writes": [{"addr": h.addr, "function": h.fname, "kind": "const" if k == "c" else "computed",
                               "value": v if k == "c" else sorted(v), "cu1": bool(k == "c" and v & (1 << 29)),
                               "branch_in_window": br} for h, rt, k, v, br in sc.status_writes()],
            "prid_reads": [{"addr": h.addr, "function": h.fname, "next": sc.prid_disasm(h)} for h in sc.cp0_lists()["PRId reads"]],
            "vector_refs": [{"addr": a, "function": f, "in_known_function": i, "uses": [list(u) for u in us]} for a, f, i, us in sc.vector_refs()],
            "related_symbols": [{"addr": a, "name": n, "section": s, "type": t, "binding": e} for a, n, s, t, e in sc.symbols_appendix()]}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("image")
    ap.add_argument("--dbg", help="separate DBG symbol file")
    ap.add_argument("--json", action="store_true", help="JSON output")
    ap.add_argument("--class", dest="cls", help="comma list of classes to show")
    ap.add_argument("--summary", action="store_true", help="summary table only")
    ap.add_argument("--no-appendix", action="store_true")
    a = ap.parse_args()
    classes = set(a.cls.upper().split(",")) if a.cls else None
    if classes and not classes <= set(CLASS_KEYS):
        ap.error("unknown class: %s" % ", ".join(sorted(classes - set(CLASS_KEYS))))
    sc = Scan(Image(a.image, a.dbg))
    if a.json:
        json.dump(to_json(sc, a.image, classes), sys.stdout, indent=1)
        print()
    elif a.summary:
        print("\n".join(header(sc, a.image) + [""] + summary_table(sc)))
    else:
        sys.stdout.write(full_text(sc, a.image, classes, not a.no_appendix))


if __name__ == "__main__":
    main()
