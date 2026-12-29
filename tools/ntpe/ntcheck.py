#!/usr/bin/env python3
"""Check an NT MIPS image built by ntlink against the format, NT unwind and R5900 rules.

Usage: ntcheck.py IMAGE [--stock] [--fpu]   (--stock: report only, never fail; for stock binaries)
  --fpu: user code built with ntcc --float single: the R5900's native single-float COP1
  instructions are allowed; COP1 forms that trap (double, ldc1/sdc1, ...) stay errors
Checks:
  headers: machine, flags, alignments, file offset == RVA, SizeOfImage, checksum
  relocations: each HIGHADJ is on a lui, LOW on a 16-bit immediate, HIGHLOW in an initialized
    section, JMPADDR on j/jal; each j/jal in code has a JMPADDR (absolute jumps must move)
  code: forbidden instructions (FPU, LL/SC, 64-bit, MMI, LQ/SQ, k0/k1/gp), R5900 short loops
  .pdata: sorted, no overlap, inside code sections, prolog end inside the function,
    NT unwind rules (prologue shape, no sp change outside prologue/epilogue, no tail jumps)
"""
import sys, os, struct, argparse

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pefmt  # noqa: E402
from pefmt import PE, SCN_CODE  # noqa: E402
import mipsinsn as M  # noqa: E402
from inscan import classify  # noqa: E402


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("image")
    ap.add_argument("--stock", action="store_true")
    ap.add_argument("--fpu", action="store_true")
    ap.add_argument("-v", "--verbose", action="store_true")
    a = ap.parse_args()
    pe = PE(a.image)
    errs = []
    notes = []
    o = pe.opt
    if pe.Machine != 0x166:
        errs.append("machine 0x%x, not 0x166" % pe.Machine)
    if not pe.Characteristics & 2:
        errs.append("IMAGE_FILE_EXECUTABLE_IMAGE not set (osloader rejects the image)")
    if pe.Characteristics & 1:
        errs.append("relocations stripped")
    if o["SectionAlignment"] < 0x1000 and o["FileAlignment"] != o["SectionAlignment"]:
        errs.append("SectionAlignment < page needs FileAlignment == SectionAlignment")
    for s in pe.sections:
        if s.rawptr and s.rawptr != s.rva and o["SectionAlignment"] < 0x1000:
            errs.append("section %s: file offset 0x%x != rva 0x%x" % (s.name, s.rawptr, s.rva))
    last = max(pe.sections, key=lambda s: s.rva)
    if pefmt.align(last.rva + max(last.vsize, last.rawsize), o["SectionAlignment"]) != o["SizeOfImage"]:
        errs.append("SizeOfImage 0x%x does not match the last section" % o["SizeOfImage"])
    ck = pefmt.pe_checksum(pe.raw, pe.opt_off + pefmt.CHECKSUM_OFF)
    if ck != o["CheckSum"]:
        errs.append("checksum 0x%x, computed 0x%x" % (o["CheckSum"], ck))
    ock = pefmt.osloader_checksum(pe)
    if ock != o["CheckSum"]:
        errs.append("checksum as osloader computes it: 0x%x, file 0x%x" % (ock, o["CheckSum"]))

    iat_lo, iat_n = pe.dir(12)
    code = []  # (section, start_rva, words)
    for s in pe.sections:
        if s.flags & SCN_CODE:
            n = min(s.vsize, s.rawsize) if s.vsize else s.rawsize
            code.append((s, s.rva, list(struct.unpack_from("<%dI" % (n // 4), s.data, 0))))

    data_ranges = [(iat_lo, iat_lo + iat_n)]
    imps = pe.imports()
    if imps:
        lo = pe.dir(1)[0]
        hi = lo + 20 * (len(imps) + 1)
        for d in imps:
            n = len(d["symbols"]) + 1
            if d["OriginalFirstThunk"]:
                hi = max(hi, d["OriginalFirstThunk"] + 4 * n)
            hi = max(hi, d["NameRva"] + len(d["Name"]) + 1)
            for y in d["symbols"]:
                if y["name"] is not None:
                    hi = max(hi, y["thunk"] + 2 + len(y["name"]) + 1)
        data_ranges.append((lo, (hi + 3) & ~3))

    def in_iat(rva):
        return any(a <= rva < b for a, b in data_ranges)

    def word(rva):
        return pe.u32(rva & ~3)
    rel = pe.relocs()
    jmp_rel = set()
    for rva, t, p in rel:
        sec = pe.section_of(rva)
        if sec is None:
            errs.append("relocation at 0x%x outside the sections" % rva)
            continue
        if rva >= sec.rva + sec.rawsize:
            errs.append("relocation at 0x%x in the uninitialized tail of %s" % (rva, sec.name))
        w = word(rva)
        if t == pefmt.REL_HIGHADJ and M.op(w) != 0x0F:
            errs.append("HIGHADJ at 0x%x is not a lui (0x%08x)" % (rva, w))
        if t == pefmt.REL_LOW and M.op(w) in (0, 2, 3, 0x0F, 0x10, 0x1C):
            errs.append("LOW at 0x%x is not a 16-bit immediate (0x%08x)" % (rva, w))
        if t == pefmt.REL_JMPADDR:
            if M.op(w) not in (2, 3):
                errs.append("JMPADDR at 0x%x is not j/jal (0x%08x)" % (rva, w))
            jmp_rel.add(rva)
        if t in (pefmt.REL_HIGHLOW,) and rva & 3:
            notes.append("unaligned HIGHLOW at 0x%x" % rva)
        if t == pefmt.REL_HIGH:
            notes.append("HIGH relocation at 0x%x" % rva)

    pdata = pe.pdata()
    funcs = []
    for b, e, h, hd, pend in pdata:
        funcs.append((b - pe.base, e - pe.base, pend - pe.base))
    for k in range(1, len(funcs)):
        if funcs[k][0] < funcs[k - 1][1]:
            errs.append(".pdata not sorted or overlapping at 0x%x" % (funcs[k][0] + pe.base))
    nshort = 0
    for s, start, words in code:
        for i, w in enumerate(words):
            rva = start + 4 * i
            if in_iat(rva):
                continue
            if M.op(w) in (2, 3) and rva not in jmp_rel:
                errs.append("0x%08x: j/jal without a JMPADDR relocation" % (pe.base + rva))
            r = M.forbidden(w)
            if r and a.fpu and r == "FPU instruction":
                c = classify(w)
                r = None if c and c.startswith("native") else \
                    "FPU instruction wrong for the R5900 (%s)" % c
            if r:
                errs.append("0x%08x: %s (0x%08x)" % (pe.base + rva, r, w))
        clean = [0 if in_iat(start + 4 * i) else w for i, w in enumerate(words)]
        for pc, ln, kind in M.short_loops(clean, pe.base + start):
            nshort += 1
            errs.append("0x%08x: R5900 short loop (%d instructions, %s)" % (pc, ln, kind))
    for b, e, pend in funcs:
        s = pe.section_of(b)
        if s is None or not s.flags & SCN_CODE or e > s.rva + s.vsize:
            errs.append(".pdata entry 0x%x-0x%x not inside a code section" % (b + pe.base, e + pe.base))
            continue
        if not (b <= pend <= e):
            errs.append(".pdata entry 0x%x: prolog end 0x%x outside" % (b + pe.base, pend + pe.base))
        words = list(struct.unpack_from("<%dI" % ((e - b) // 4), pe.read(b, e - b)))
        got_end, frame, saved = M.prologue(words, b + pe.base)
        if got_end != pend + pe.base:
            notes.append(".pdata entry 0x%x: prolog end 0x%x, analysis 0x%x" % (
                b + pe.base, pend + pe.base, got_end))
        for p in M.check_function(words, b + pe.base, e + pe.base, "func_%08x" % (b + pe.base)):
            errs.append(p)
    print("%s: %d code words, %d relocations, %d .pdata entries, %d errors" % (
        a.image, sum(len(w) for _, _, w in code), len(rel), len(funcs), len(errs)))
    for m in errs[:200] if not a.verbose else errs:
        print("  error: " + m)
    if len(errs) > 200 and not a.verbose:
        print("  ... %d more" % (len(errs) - 200))
    for m in notes[:50]:
        print("  note: " + m)
    return 0 if a.stock or not errs else 1


if __name__ == "__main__":
    sys.exit(main())
