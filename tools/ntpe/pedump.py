#!/usr/bin/env python3
"""Dump an NT MIPS PE image: headers, sections, directories, relocation statistics,
exports, imports, .pdata.

Usage: pedump.py IMAGE [--exports] [--imports] [--relocs] [--pdata] [--all]
"""
import sys, os, argparse, collections

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pefmt import PE, DIR_NAMES, REL_TYPES, pe_checksum, CHECKSUM_OFF  # noqa: E402

SCN_BITS = [(0x20, "CODE"), (0x40, "IDATA"), (0x80, "UDATA"), (0x02000000, "DISCARD"),
            (0x04000000, "NOCACHE"), (0x08000000, "NOPAGE"), (0x10000000, "SHARED"),
            (0x20000000, "X"), (0x40000000, "R"), (0x80000000, "W")]
CHR_BITS = [(1, "RELOCS_STRIPPED"), (2, "EXECUTABLE"), (4, "LINE_NUMS_STRIPPED"),
            (8, "LOCAL_SYMS_STRIPPED"), (0x20, "LARGE_ADDRESS"), (0x100, "32BIT"),
            (0x200, "DEBUG_STRIPPED"), (0x1000, "SYSTEM"), (0x2000, "DLL")]


def bits(v, table):
    return "|".join(n for b, n in table if v & b) or "0"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("image")
    ap.add_argument("--exports", action="store_true")
    ap.add_argument("--imports", action="store_true")
    ap.add_argument("--relocs", action="store_true")
    ap.add_argument("--pdata", action="store_true")
    ap.add_argument("--all", action="store_true")
    a = ap.parse_args()
    if a.all:
        a.exports = a.imports = a.relocs = a.pdata = True
    pe = PE(a.image)
    o = pe.opt
    print("%s: %d bytes" % (a.image, len(pe.raw)))
    print("file header: machine 0x%x sections %d timestamp 0x%08x symptr 0x%x nsyms %d optsize 0x%x "
          "characteristics 0x%04x (%s)" % (pe.Machine, pe.NumberOfSections, pe.TimeDateStamp,
                                         pe.PointerToSymbolTable, pe.NumberOfSymbols,
                                         pe.SizeOfOptionalHeader, pe.Characteristics,
                                         bits(pe.Characteristics, CHR_BITS)))
    for k, v in o.items():
        print("  %-28s 0x%x" % (k, v))
    ck = pe_checksum(pe.raw, pe.opt_off + CHECKSUM_OFF)
    print("  computed checksum            0x%x (%s)" % (ck, "match" if ck == o["CheckSum"] else "MISMATCH"))
    print("directories:")
    for i, (r, s) in enumerate(pe.dirs):
        if r or s:
            sec = pe.section_of(r)
            print("  %2d %-12s rva 0x%06x size 0x%05x in %s" % (i, DIR_NAMES[i], r, s,
                                                             sec.name if sec else "headers"))
    print("sections:")
    for s in pe.sections:
        print("  %-8s rva 0x%06x vsize 0x%06x raw 0x%06x/0x%06x flags 0x%08x %s" % (
            s.name, s.rva, s.vsize, s.rawptr, s.rawsize, s.flags, bits(s.flags, SCN_BITS)))
    rel = pe.relocs()
    blocks = pe.reloc_blocks()
    c = collections.Counter(t for _, t, _ in rel)
    pad = sum(1 for _, t, _ in pe.relocs(with_padding=True) if t == 0)
    print("relocations: %d blocks, %s, ABSOLUTE padding %d" % (
        len(blocks), ", ".join("%s %d" % (REL_TYPES[t], n) for t, n in sorted(c.items())), pad))
    if a.relocs:
        for rva, t, p in rel:
            print("  0x%06x %-12s %s" % (rva, REL_TYPES[t], "" if p is None else "param 0x%04x" % p))
    ex = pe.exports()
    if ex:
        print("exports: %s base %d functions %d names %d timestamp 0x%x" % (
            ex["Name"], ex["Base"], ex["NumberOfFunctions"], ex["NumberOfNames"], ex["TimeDateStamp"]))
        if a.exports:
            for e in ex["entries"]:
                print("  @%-4d rva 0x%06x %s%s" % (e["ordinal"], e["rva"], e["name"] or "(no name)",
                                                  " -> " + e["forwarder"] if e["forwarder"] else ""))
    for dll in pe.imports():
        n_ord = sum(1 for s in dll["symbols"] if s["name"] is None)
        print("imports from %s: %d symbols (%d by ordinal) OFT 0x%x IAT 0x%x" % (
            dll["Name"], len(dll["symbols"]), n_ord, dll["OriginalFirstThunk"], dll["FirstThunk"]))
        if a.imports:
            for s in dll["symbols"]:
                if s["name"] is None:
                    print("  ordinal %d" % s["ordinal"])
                else:
                    print("  hint %4d %s" % (s["hint"], s["name"]))
    pd = pe.pdata()
    if pd:
        print("pdata: %d entries" % len(pd))
        if a.pdata:
            for e in pd:
                print("  begin 0x%08x end 0x%08x handler 0x%x data 0x%x prolog_end 0x%08x" % e)


if __name__ == "__main__":
    main()
