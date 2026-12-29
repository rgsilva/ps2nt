#!/usr/bin/env python3
"""Link ELF32 MIPS (o32, non-PIC, -G0) relocatable objects into an NT 4.0 MIPS PE image.

Usage:
  ntlink.py -o OUT [--dll] [--base ADDR] [--entry SYM] [--def EXPORTS.def]
            [--lib IMPORTS.def ...] [--map OUT.map] [--timestamp N]
            [--subsystem native|windows|console] FILE.o|FILE.a ...

Kernel mode (--subsystem native, the default):
Output sections: .text (IAT, import thunks, code), .rdata, .data (data + zeroed bss), .pdata,
PAGE, .edata, INIT (INIT code, import descriptors and names), .reloc.
Section and file alignment 0x20; file offsets equal RVAs (as in the stock NT MIPS images).

User mode (--subsystem windows|console): Win32 EXE or DLL as the stock user images:
.text (IAT, thunks, code), .rdata (read-only data, import descriptors and names),
.data (data; bss is the uninitialized tail, not in the file), .pdata, .edata, .reloc.
Section alignment 0x1000, file alignment 0x200, default base 0x400000 (EXE) / 0x10000000 (DLL).
"""
import sys, os, struct, argparse, time

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pefmt  # noqa: E402
from pefmt import (PESection, align, REL_HIGHADJ, REL_LOW, REL_HIGHLOW, REL_JMPADDR,  # noqa: E402
                   SCN_CODE, SCN_IDATA, SCN_DISCARDABLE, SCN_NOT_PAGED, SCN_EXEC, SCN_READ, SCN_WRITE)
import elfobj as E  # noqa: E402
import mipsinsn as M  # noqa: E402

ALIGN = 0x20
OUT_ORDER = [".text", ".rdata", ".data", ".pdata", "PAGE", ".edata", "INIT", ".reloc"]
OUT_FLAGS = {
    ".text": SCN_CODE | SCN_NOT_PAGED | SCN_EXEC | SCN_READ,
    ".rdata": SCN_IDATA | SCN_NOT_PAGED | SCN_READ,
    ".data": SCN_IDATA | SCN_NOT_PAGED | SCN_READ | SCN_WRITE,
    ".pdata": SCN_IDATA | SCN_NOT_PAGED | SCN_READ,
    "PAGE": SCN_CODE | SCN_EXEC | SCN_READ,
    ".edata": SCN_IDATA | SCN_READ,
    "INIT": SCN_CODE | SCN_DISCARDABLE | SCN_EXEC | SCN_READ | SCN_WRITE,
    ".reloc": SCN_IDATA | SCN_DISCARDABLE | SCN_READ,
}
USER_ORDER = [".text", ".rdata", ".data", ".pdata", ".edata", ".reloc"]
USER_FLAGS = {
    ".text": SCN_CODE | SCN_EXEC | SCN_READ,
    ".rdata": SCN_IDATA | SCN_READ,
    ".data": SCN_IDATA | SCN_READ | SCN_WRITE,
    ".pdata": SCN_IDATA | SCN_READ,
    ".edata": SCN_IDATA | SCN_READ,
    ".reloc": SCN_IDATA | SCN_DISCARDABLE | SCN_READ,
}
SUBSYSTEMS = {"native": 1, "windows": 2, "console": 3}
DISCARD_PREFIX = (".reginfo", ".MIPS.abiflags", ".pdr", ".mdebug", ".comment", ".note", ".gnu.attributes",
                  ".debug", ".eh_frame", ".gnu.build.attributes", ".MIPS.options")
GP_SECTIONS = (".sdata", ".sbss", ".lit4", ".lit8", ".scommon")


class LinkError(Exception):
    pass


def out_section_for(sec, user=False):
    n = sec.name
    if n.startswith(DISCARD_PREFIX):
        return None
    if not sec.flags & E.SHF_ALLOC:
        return None
    if n.startswith(GP_SECTIONS):
        raise LinkError("gp-relative section %s: compile with -G0" % n)
    if n == "INIT" or n.startswith((".text.INIT", "INIT.")):
        if user:
            raise LinkError("section %s: INIT is for kernel-mode images" % n)
        return "INIT"
    if n == "PAGE" or n.startswith((".text.PAGE", "PAGE.")):
        if user:
            raise LinkError("section %s: PAGE is for kernel-mode images" % n)
        return "PAGE"
    if n.startswith(".text"):
        return ".text"
    if n.startswith(".rodata"):
        return ".rdata"
    if n.startswith((".data", ".bss")):
        return ".data"
    raise LinkError("section %s: no output section for it" % n)


def parse_def(path):
    """Module definition: LIBRARY name; EXPORTS lines `Name [@ord] [=Internal] [DATA] [NONAME]`."""
    lib = None
    ents = []
    mode = None
    for ln, line in enumerate(open(path), 1):
        line = line.split(";")[0].strip()
        if not line:
            continue
        w = line.split()
        if w[0].upper() == "LIBRARY":
            lib = w[1]
            mode = None
            continue
        if w[0].upper() == "EXPORTS":
            mode = "exports"
            w = w[1:]
            if not w:
                continue
        if mode != "exports":
            raise LinkError("%s:%d: unexpected line" % (path, ln))
        e = dict(name=w[0], ordinal=None, internal=w[0], data=False, noname=False)
        if "=" in w[0]:
            e["name"], e["internal"] = w[0].split("=", 1)
        for t in w[1:]:
            if t.startswith("@"):
                e["ordinal"] = int(t[1:], 0)
            elif t.startswith("="):
                e["internal"] = t[1:]
            elif t.upper() == "DATA":
                e["data"] = True
            elif t.upper() == "NONAME":
                e["noname"] = True
            else:
                raise LinkError("%s:%d: unknown token %s" % (path, ln, t))
        ents.append(e)
    if lib is None:
        raise LinkError("%s: no LIBRARY line" % path)
    return lib, ents


class Placed:
    """An input section placed in an output section."""
    def __init__(self, obj, sec, out):
        self.obj, self.sec, self.out = obj, sec, out
        self.rva = 0
        self.data = bytearray(sec.data) if sec.type != E.SHT_NOBITS else bytearray(sec.size)


class Linker:
    def __init__(self, a):
        self.a = a
        self.base = a.base
        self.user = getattr(a, "subsystem", "native") != "native"
        self.order = USER_ORDER if self.user else OUT_ORDER
        self.flags = USER_FLAGS if self.user else OUT_FLAGS
        self.salign = 0x1000 if self.user else ALIGN
        self.falign = 0x200 if self.user else ALIGN
        self.objs = []
        self.warnings = []

    def warn(self, m):
        self.warnings.append(m)
        print("ntlink: warning: " + m, file=sys.stderr)

    # input
    def load(self, paths):
        archives = []
        for p in paths:
            d = open(p, "rb").read()
            if d[:8] == b"!<arch>\n":
                archives.append((p, [E.ElfObject(b, "%s(%s)" % (p, n)) for n, b in E.read_archive(d, p)
                                     if b[:4] == b"\x7fELF"]))
            else:
                self.objs.append(E.ElfObject(d, p))
        for o in self.objs:
            self.check_obj(o)
        changed = True
        used = set()
        while changed and archives:
            changed = False
            und = self.undefined_names(True)
            for p, members in archives:
                for m in members:
                    if id(m) in used:
                        continue
                    if any(s.name in und and s.shndx != E.SHN_UNDEF and s.bind != E.STB_LOCAL
                           for s in m.syms):
                        used.add(id(m))
                        self.check_obj(m)
                        self.objs.append(m)
                        changed = True
                        und = self.undefined_names(True)

    def check_obj(self, o):
        if o.flags & (E.EF_MIPS_PIC | E.EF_MIPS_CPIC):
            raise LinkError("%s: PIC/abicalls object (use -mno-abicalls -fno-pic)" % o.name)
        abi = o.flags & 0x0000F000
        if abi not in (0, 0x1000):
            raise LinkError("%s: not an o32 object (e_flags 0x%x)" % (o.name, o.flags))

    def undefined_names(self, with_entry=False):
        defined = set()
        und = {self.a.entry} if with_entry and getattr(self.a, "entry", None) else set()
        for o in self.objs:
            for s in o.syms:
                if s.bind == E.STB_LOCAL or not s.name:
                    continue
                if s.shndx == E.SHN_UNDEF:
                    und.add(s.name)
                else:
                    defined.add(s.name)
        return und - defined

    # symbols
    def resolve_symbols(self):
        self.globals = {}  # name -> ElfSym (defining)
        commons = {}
        for o in self.objs:
            for s in o.syms:
                if s.bind == E.STB_LOCAL or not s.name or s.shndx == E.SHN_UNDEF:
                    continue
                if s.shndx == E.SHN_COMMON:
                    c = commons.get(s.name)
                    if c is None or s.size > c.size:
                        commons[s.name] = s
                    continue
                old = self.globals.get(s.name)
                if old is None or (old.bind == E.STB_WEAK and s.bind == E.STB_GLOBAL):
                    self.globals[s.name] = s
                elif s.bind == E.STB_GLOBAL and old.bind == E.STB_GLOBAL:
                    raise LinkError("symbol %s defined in %s and %s" % (s.name, old.obj.name, s.obj.name))
        self.commons = {n: s for n, s in commons.items() if n not in self.globals}

    def load_imports(self):
        self.implibs = []  # (dllname, {name: entry})
        self.impname = {}
        for p in self.a.lib or []:
            lib, ents = parse_def(p)
            names = sorted((e["name"] for e in ents if not e["noname"]), key=lambda n: n.encode("latin1"))
            hint = {n: i for i, n in enumerate(names)}
            tbl = {}
            for e in ents:
                e["hint"] = hint.get(e["name"], 0)
                tbl[e["name"]] = e
                self.impname.setdefault(e["name"], (lib, e))
            self.implibs.append((lib, tbl))

    def plan_imports(self):
        """Decide which undefined symbols are imports: __imp_X (IAT slot) or X (thunk)."""
        strong = set()
        for o in self.objs:
            for s in o.syms:
                if s.shndx == E.SHN_UNDEF and s.name and s.bind == E.STB_GLOBAL:
                    strong.add(s.name)
        und = sorted((self.undefined_names() - set(self.commons)) & strong)
        self.imports = {}  # dll -> [entry] in first-use order
        self.imp_slots = []  # (dll, entry)
        self.thunks = []  # (name, dll, entry)
        missing = []
        seen = set()
        for n in und:
            if n in ("__ImageBase",):
                continue
            key = n[6:] if n.startswith("__imp_") else n
            hit = self.impname.get(key)
            if hit is None:
                missing.append(n)
                continue
            lib, e = hit
            if not n.startswith("__imp_") and e["data"]:
                raise LinkError("%s is a DATA export of %s: use __imp_%s" % (n, lib, n))
            if (lib, key) not in seen:
                seen.add((lib, key))
                self.imports.setdefault(lib, []).append(e)
            if not n.startswith("__imp_"):
                self.thunks.append((n, lib, e))
        if missing:
            refs = {}
            for o in self.objs:
                for s in o.syms:
                    if s.name in missing and s.shndx == E.SHN_UNDEF:
                        refs.setdefault(s.name, o.name)
            raise LinkError("undefined symbols:\n" + "\n".join("  %s (in %s)" % (n, refs.get(n, "?"))
                                                                for n in missing))

    # layout
    def layout(self):
        self.placed = []
        by_out = {k: [] for k in self.order}
        self.secmap = {}
        for o in self.objs:
            for s in o.sections:
                out = out_section_for(s, self.user)
                if out is None:
                    continue
                if s.size == 0 and not any(y.shndx == s.idx and y.bind != E.STB_LOCAL for y in o.syms):
                    continue
                p = Placed(o, s, out)
                by_out[out].append(p)
                self.secmap[(id(o), s.idx)] = p
        # bss after data inside .data
        by_out[".data"].sort(key=lambda p: p.sec.type == E.SHT_NOBITS)
        self.by_out = by_out
        nsec = sum(1 for k in self.order if self.out_nonempty(k))
        self.hdr_size = align(0x80 + 4 + 20 + pefmt.OPT_SIZE + 16 * 8 + 40 * nsec, self.falign)
        self.out = {}
        self.init_size = {}
        rva = align(self.hdr_size, self.salign)
        idata_in = ".rdata"
        for k in self.order:
            if not self.out_nonempty(k):
                continue
            start = rva
            if k == ".text":
                rva = self.place_iat_thunks(rva)
            if k == "INIT":
                rva = self.place_idata(rva)
            for p in by_out[k]:
                rva = align(rva, p.sec.align)
                p.rva = rva
                rva += len(p.data)
                if p.sec.type != E.SHT_NOBITS:
                    self.init_size[k] = rva - start
            if k == idata_in and self.user:
                rva = self.place_idata(align(rva, 4))
                self.init_size[k] = rva - start
            if k == ".data":
                for n, s in sorted(self.commons.items()):
                    rva = align(rva, max(s.value, 1))
                    s.common_rva = rva
                    rva += s.size
            if k == ".pdata":
                rva += self.pdata_size
            if k == ".edata":
                rva += self.edata_size
            if k == ".reloc":
                rva += self.reloc_size
            if k != ".data":
                self.init_size[k] = rva - start
            self.init_size.setdefault(k, 0)
            self.out[k] = [start, rva - start]
            rva = align(rva, self.salign)
        self.image_size = rva

    def out_nonempty(self, k):
        if k == ".text":
            return True
        if k == "INIT":
            return bool(self.by_out["INIT"]) or bool(self.imports)
        if k == ".rdata" and self.user:
            return bool(self.by_out[k]) or bool(self.imports)
        if k == ".data":
            return bool(self.by_out[k]) or bool(self.commons)
        if k == ".pdata":
            return self.pdata_size > 0
        if k == ".edata":
            return self.edata_size > 0
        if k == ".reloc":
            return True
        return bool(self.by_out[k])

    def place_iat_thunks(self, rva):
        self.iat_rva = rva
        self.iat_slot = {}
        for lib in self.imports:
            for e in self.imports[lib]:
                self.iat_slot[(lib, e["name"])] = rva
                rva += 4
            rva += 4
        self.iat_size = rva - self.iat_rva
        rva = align(rva, 16)
        self.thunk_rva = {}
        for n, lib, e in self.thunks:
            self.thunk_rva[n] = rva
            rva += 16
        return rva

    def place_idata(self, rva):
        self.idata_rva = rva
        dlls = [(lib, [dict(name=e["name"], hint=e["hint"]) for e in self.imports[lib]])
                for lib in self.imports]
        self.idata_dlls = dlls
        if dlls:
            body, iat, slots = pefmt.build_imports(rva, self.iat_rva, dlls)
            for (lib, nm), r in self.iat_slot.items():
                if slots[(lib.lower(), nm)] != r:
                    raise LinkError("IAT slot mismatch")
            self.idata_body, self.iat_body = body, iat
            rva += len(body)
            rva = align(rva, 4)
        return rva

    # symbol values
    def sym_va(self, s, obj):
        """(va, relocatable) of an ElfSym referenced from obj."""
        if s.shndx == E.SHN_UNDEF and s.bind != E.STB_LOCAL and s.name:
            g = self.globals.get(s.name)
            if g is not None:
                return self.sym_va(g, g.obj)
            if s.name in self.commons:
                return self.base + self.commons[s.name].common_rva, True
            if s.name == "__ImageBase":
                return self.base, True
            if s.name.startswith("__imp_"):
                key = s.name[6:]
                lib = self.impname[key][0]
                return self.base + self.iat_slot[(lib, key)], True
            if s.name in self.thunk_rva:
                return self.base + self.thunk_rva[s.name], True
            if s.bind == E.STB_WEAK:
                return 0, False
            raise LinkError("unresolved %s" % s.name)
        if s.shndx == E.SHN_ABS:
            return s.value, False
        if s.shndx == E.SHN_COMMON:
            if s.name not in self.commons:  # a common next to a real definition: the definition wins
                return self.sym_va(self.globals[s.name], obj)
            return self.base + self.commons[s.name].common_rva, True
        p = self.secmap.get((id(s.obj), s.shndx))
        if p is None:
            sec = s.obj.sections[s.shndx]
            raise LinkError("%s: symbol %s in discarded section %s" % (s.obj.name, s.name, sec.name))
        return self.base + p.rva + s.value, True

    # relocation
    def apply_relocs(self):
        self.brel = []  # (rva, type, param)
        for p in self.placed_all():
            o = p.obj
            rel = p.sec.relocs
            pend = []  # (offset, symidx, S, relocatable)
            for k, (off, typ, si, add) in enumerate(rel):
                if add is not None:
                    raise LinkError("%s: RELA relocations not supported" % o.name)
                sym = o.syms[si]
                S, reloc = self.sym_va(sym, o)
                P = self.base + p.rva + off
                where = "%s %s+0x%x" % (o.name, p.sec.name, off)
                if typ == E.R_MIPS_NONE or typ == 37:  # R_MIPS_JALR hint
                    continue
                w = struct.unpack_from("<I", p.data, off)[0]
                if typ == E.R_MIPS_32:
                    v = (w + S) & 0xffffffff
                    struct.pack_into("<I", p.data, off, v)
                    if reloc:
                        self.brel.append((P - self.base, REL_HIGHLOW, None))
                elif typ == E.R_MIPS_26:
                    if sym.bind == E.STB_LOCAL:
                        t = S + ((w & 0x03ffffff) << 2)  # addend = offset in the section
                    else:
                        a = (w & 0x03ffffff) << 2
                        if a & 0x08000000:
                            a -= 0x10000000
                        t = a + S
                    t &= 0xffffffff
                    if (t & 0xf0000000) != ((P + 4) & 0xf0000000):
                        raise LinkError("%s: jump target 0x%x out of the 256 MB region" % (where, t))
                    if t & 3:
                        raise LinkError("%s: jump target 0x%x not aligned" % (where, t))
                    struct.pack_into("<I", p.data, off, (w & 0xfc000000) | ((t >> 2) & 0x03ffffff))
                    if reloc:
                        self.brel.append((P - self.base, REL_JMPADDR, None))
                elif typ == E.R_MIPS_HI16:
                    pend.append((off, si, S, reloc, w, where))
                elif typ == E.R_MIPS_LO16:
                    lo = w & 0xffff
                    slo = lo - 0x10000 if lo & 0x8000 else lo
                    keep = []
                    for (hoff, hsi, hS, hrel, hw, hwhere) in pend:
                        if hsi != si and not (sym.type == E.STT_SECTION and
                                              o.syms[hsi].shndx == sym.shndx and
                                              o.syms[hsi].type == E.STT_SECTION):
                            keep.append((hoff, hsi, hS, hrel, hw, hwhere))
                            continue
                        ahl = ((hw & 0xffff) << 16) + slo
                        v = (hS + ahl) & 0xffffffff
                        hi = ((v + 0x8000) >> 16) & 0xffff
                        struct.pack_into("<I", p.data, hoff, (hw & 0xffff0000) | hi)
                        if hrel:
                            self.brel.append((p.rva + hoff, REL_HIGHADJ, v & 0xffff))
                    pend = keep
                    v = (S + slo) & 0xffff
                    struct.pack_into("<I", p.data, off, (w & 0xffff0000) | v)
                    if reloc:
                        self.brel.append((P - self.base, REL_LOW, None))
                elif typ == E.R_MIPS_PC16:
                    a = (w & 0xffff) << 2
                    if a & 0x20000:
                        a -= 0x40000
                    v = S + a - P
                    if v & 3 or not (-0x20000 <= v < 0x20000):
                        raise LinkError("%s: branch out of range" % where)
                    struct.pack_into("<I", p.data, off, (w & 0xffff0000) | ((v >> 2) & 0xffff))
                else:
                    raise LinkError("%s: relocation R_MIPS_%s not supported (gp/PIC code?)" %
                                    (where, E.RNAMES.get(typ, str(typ))))
            if pend:
                raise LinkError("%s %s: R_MIPS_HI16 without a matching R_MIPS_LO16" %
                                (o.name, p.sec.name))

    def placed_all(self):
        for k in self.order:
            for p in self.by_out.get(k, []):
                yield p

    def thunk_code(self):
        out = bytearray()
        for n, lib, e in self.thunks:
            slot = self.base + self.iat_slot[(lib, e["name"])]
            hi = ((slot + 0x8000) >> 16) & 0xffff
            lo = slot & 0xffff
            r = self.thunk_rva[n]
            out += struct.pack("<4I", 0x3C080000 | hi, 0x8D080000 | lo, 0x01000008, 0)  # lui t0; lw t0; jr t0; nop
            self.brel.append((r, REL_HIGHADJ, lo))
            self.brel.append((r + 4, REL_LOW, None))
        return bytes(out)

    # exports, pdata
    def plan_exports(self):
        self.edata_size = 0
        self.exports = None
        if not self.a.defs:
            return
        lib, ents = parse_def(self.a.defs)
        used = {e["ordinal"] for e in ents if e["ordinal"]}
        names = sorted((e for e in ents if not e["noname"]), key=lambda e: e["name"].encode("latin1"))
        nxt = 1
        for e in names + [e for e in ents if e["noname"]]:
            if e["ordinal"] is None:
                while nxt in used:
                    nxt += 1
                e["ordinal"] = nxt
                used.add(nxt)
        self.exports = (lib, ents)
        dummy = [dict(ordinal=e["ordinal"], rva=1, name=None if e["noname"] else e["name"])
                 for e in ents]
        self.edata_size = len(pefmt.build_exports(0, lib, dummy, base=1))

    def plan_pdata(self):
        self.funcs = []
        for o in self.objs:
            for s in o.syms:
                if s.type != E.STT_FUNC or s.shndx in (E.SHN_UNDEF, E.SHN_ABS, E.SHN_COMMON):
                    continue
                if s.bind != E.STB_LOCAL and self.globals.get(s.name) is not s:
                    continue
                sec = o.sections[s.shndx]
                if out_section_for(sec, self.user) is None:
                    continue
                if not s.size:
                    self.warn("%s: function %s has no size; no .pdata entry" % (o.name, s.name))
                    continue
                self.funcs.append((o, s))
        seen = set()  # aliases (GCC's identical code folding) share one entry
        funcs = []
        for o, s in self.funcs:
            k = (id(o), s.shndx, s.value)
            if k not in seen:
                seen.add(k)
                funcs.append((o, s))
        self.funcs = funcs
        self.pdata_size = 20 * len(self.funcs)

    def build_pdata(self):
        ents = []
        self.func_info = []
        problems = []
        for o, s in self.funcs:
            p = self.secmap[(id(o), s.shndx)]
            begin = self.base + p.rva + s.value
            end = begin + s.size
            words = list(struct.unpack_from("<%dI" % (s.size // 4), p.data, s.value))
            pend, frame, saved = M.prologue(words, begin)
            problems += M.check_function(words, begin, end, s.name)
            ents.append((begin, end, 0, 0, pend))
            self.func_info.append((s.name, begin, end, pend, frame))
        ents.sort()
        for a, b in zip(ents, ents[1:]):
            if b[0] < a[1]:
                raise LinkError("overlapping functions at 0x%x and 0x%x" % (a[0], b[0]))
        prva = self.out[".pdata"][0] if ents else 0
        for k, e in enumerate(ents):
            for f in (0, 1, 4):
                self.brel.append((prva + 20 * k + 4 * f, REL_HIGHLOW, None))
        self.unwind_problems = problems
        return pefmt.build_pdata(ents)

    # output
    def build(self):
        a = self.a
        self.load(a.inputs)
        self.resolve_symbols()
        self.load_imports()
        self.plan_imports()
        self.plan_exports()
        self.plan_pdata()
        self.reloc_size = 0
        self.unwind_problems = []
        self.layout()
        self.apply_relocs()
        thunks = self.thunk_code()
        pdata = self.build_pdata() if self.funcs else b""
        relocs = pefmt.build_relocs(self.brel)
        # .reloc is the last section: its size changes nothing before it
        start = self.out[".reloc"][0]
        self.out[".reloc"][1] = len(relocs)
        self.init_size[".reloc"] = len(relocs)
        self.image_size = align(start + len(relocs), self.salign)
        return self.write(thunks, pdata, relocs)

    def write(self, thunks, pdata, relocs):
        a = self.a
        img = bytearray(self.image_size)
        for p in self.placed_all():
            img[p.rva:p.rva + len(p.data)] = p.data
        if self.imports:
            img[self.iat_rva:self.iat_rva + len(self.iat_body)] = self.iat_body
            img[self.idata_rva:self.idata_rva + len(self.idata_body)] = self.idata_body
        if thunks:
            r = min(self.thunk_rva.values())
            img[r:r + len(thunks)] = thunks
        if pdata:
            r = self.out[".pdata"][0]
            img[r:r + len(pdata)] = pdata
        edata = b""
        if self.exports:
            lib, ents = self.exports
            r = self.out[".edata"][0]
            el = []
            for e in ents:
                g = self.globals.get(e["internal"])
                if g is None:
                    raise LinkError("export %s: symbol %s not defined" % (e["name"], e["internal"]))
                va, _ = self.sym_va(g, g.obj)
                el.append(dict(ordinal=e["ordinal"], rva=va - self.base,
                               name=None if e["noname"] else e["name"]))
            edata = pefmt.build_exports(r, lib, el, base=1, timestamp=a.timestamp)
            assert len(edata) == self.edata_size
            img[r:r + len(edata)] = edata
            self.export_list = el
        rr = self.out[".reloc"][0]
        img[rr:rr + len(relocs)] = relocs
        entry = 0
        if a.entry:
            g = self.globals.get(a.entry)
            if g is None:
                raise LinkError("entry symbol %s not defined" % a.entry)
            entry = self.sym_va(g, g.obj)[0] - self.base
        secs = []
        fptr = self.hdr_size
        for k in self.order:
            if k not in self.out:
                continue
            start, size = self.out[k]
            if self.user:
                raw = align(self.init_size[k], self.falign)
                secs.append(PESection(k, size, start, raw, fptr if raw else 0, self.flags[k]))
                fptr += raw
            else:
                raw = align(size, ALIGN)
                secs.append(PESection(k, size, start, raw, start, self.flags[k]))
        size_code = sum(s.rawsize for s in secs if s.flags & SCN_CODE)
        size_idata = sum(s.rawsize for s in secs if s.flags & SCN_IDATA)
        data_secs = [s for s in secs if not s.flags & SCN_CODE]
        dirs = [(0, 0)] * 16
        if self.exports:
            dirs[0] = (self.out[".edata"][0], self.edata_size)
        if self.imports:
            dirs[1] = (self.idata_rva, 20 * (len(self.imports) + 1))
            dirs[12] = (self.iat_rva, self.iat_size)
        if pdata:
            dirs[3] = (self.out[".pdata"][0], len(pdata))
        dirs[5] = (rr, len(relocs))
        opt = dict(Magic=0x10B, MajorLinkerVersion=3, MinorLinkerVersion=10, SizeOfCode=size_code,
                   SizeOfInitializedData=size_idata, SizeOfUninitializedData=0,
                   AddressOfEntryPoint=entry, BaseOfCode=self.out[".text"][0],
                   BaseOfData=data_secs[0].rva if data_secs else 0, ImageBase=self.base,
                   SectionAlignment=self.salign, FileAlignment=self.falign, MajorOperatingSystemVersion=4,
                   MinorOperatingSystemVersion=0, MajorImageVersion=4, MinorImageVersion=0,
                   MajorSubsystemVersion=4, MinorSubsystemVersion=0, Win32VersionValue=0,
                   SizeOfImage=self.image_size, SizeOfHeaders=self.hdr_size, CheckSum=0,
                   Subsystem=SUBSYSTEMS[getattr(a, "subsystem", "native")], DllCharacteristics=0,
                   SizeOfStackReserve=getattr(a, "stack", 0x100000), SizeOfStackCommit=getattr(a, "stack_commit", 0x1000),
                   SizeOfHeapReserve=0x100000, SizeOfHeapCommit=0x1000,
                   LoaderFlags=0, NumberOfRvaAndSizes=16)
        chars = 0x0302 | (0x2000 if a.dll else 0)
        hdr = pefmt.build_headers(pefmt.MACHINE_R4000, chars, a.timestamp, opt, dirs, secs)
        img[:len(hdr)] = hdr
        if self.user:
            f = bytearray(hdr)
            for s in secs:
                if s.rawsize:
                    assert len(f) == s.rawptr
                    f += img[s.rva:s.rva + s.rawsize]
            f = bytes(f)
        else:
            last = secs[-1]
            f = bytes(img[:last.rawptr + last.rawsize])
        opt_off = 0x80 + 4 + 20
        ck = pefmt.pe_checksum(f, opt_off + pefmt.CHECKSUM_OFF)
        f = f[:opt_off + pefmt.CHECKSUM_OFF] + struct.pack("<I", ck) + f[opt_off + pefmt.CHECKSUM_OFF + 4:]
        self.secs = secs
        return f

    def write_map(self, path):
        with open(path, "w") as m:
            m.write("image base 0x%08x size 0x%x\n\nsections:\n" % (self.base, self.image_size))
            for s in self.secs:
                m.write("  %-8s 0x%08x size 0x%06x flags 0x%08x\n" % (s.name, self.base + s.rva, s.vsize,
                                                                    s.flags))
            m.write("\ninput sections:\n")
            for p in self.placed_all():
                m.write("  %-8s 0x%08x size 0x%06x align %-3d %s(%s)\n" % (
                    p.out, self.base + p.rva, len(p.data), p.sec.align, p.obj.name, p.sec.name))
            m.write("\nsymbols:\n")
            rows = []
            for o in self.objs:
                for s in o.syms:
                    if s.type in (E.STT_SECTION, E.STT_FILE) or not s.name or s.shndx == E.SHN_UNDEF:
                        continue
                    if s.bind != E.STB_LOCAL and self.globals.get(s.name) is not s:
                        continue
                    try:
                        va, _ = self.sym_va(s, o)
                    except LinkError:
                        continue
                    rows.append((va, s.name, "g" if s.bind != E.STB_LOCAL else "l",
                                 "f" if s.type == E.STT_FUNC else " ", s.size))
            for n, s in self.commons.items():
                rows.append((self.base + s.common_rva, n, "g", "c", s.size))
            for va, n, b, t, sz in sorted(rows):
                m.write("  0x%08x %s%s %6d %s\n" % (va, b, t, sz, n))
            m.write("\nimports:\n")
            for lib in self.imports:
                for e in self.imports[lib]:
                    m.write("  0x%08x __imp_%s (%s hint %d)\n" % (
                        self.base + self.iat_slot[(lib, e["name"])], e["name"], lib, e["hint"]))
            for n, r in sorted(self.thunk_rva.items(), key=lambda x: x[1]):
                m.write("  0x%08x thunk %s\n" % (self.base + r, n))
            if self.exports:
                m.write("\nexports (%s):\n" % self.exports[0])
                for e in sorted(self.export_list, key=lambda e: e["ordinal"]):
                    m.write("  @%-4d 0x%08x %s\n" % (e["ordinal"], self.base + e["rva"], e["name"]))
            m.write("\nfunctions (pdata):\n")
            for n, b, e, pe_, fr in sorted(self.func_info, key=lambda x: x[1]):
                m.write("  0x%08x-0x%08x prolog_end 0x%08x frame %4d %s\n" % (b, e, pe_, fr, n))


def main(argv=None):
    ap = argparse.ArgumentParser(description="ELF o32 objects -> NT MIPS PE image")
    ap.add_argument("-o", "--out", required=True)
    ap.add_argument("--dll", action="store_true", help="set IMAGE_FILE_DLL")
    ap.add_argument("--base", type=lambda x: int(x, 0), default=None)
    ap.add_argument("--entry")
    ap.add_argument("--def", dest="defs", help="exports (.def)")
    ap.add_argument("--lib", action="append", help="import definition (.def) of a DLL")
    ap.add_argument("--map")
    ap.add_argument("--timestamp", type=lambda x: int(x, 0), default=None)
    ap.add_argument("--allow-unwind-problems", action="store_true")
    ap.add_argument("--subsystem", choices=sorted(SUBSYSTEMS), default="native",
                    help="native = kernel-mode image (default); windows/console = Win32 user mode")
    ap.add_argument("--stack", type=lambda x: int(x, 0), default=0x100000, help="stack reserve")
    ap.add_argument("--stack-commit", type=lambda x: int(x, 0), default=0x1000,
                    help="stack committed at start (GCC code has no stack probes: a frame over 4 KB can "
                         "jump over the guard page; commit what such frames need)")
    ap.add_argument("inputs", nargs="+")
    a = ap.parse_args(argv)
    if a.base is None:
        if a.subsystem != "native":
            a.base = 0x10000000 if a.dll else 0x400000
        else:
            a.base = 0x80010000 if a.dll else 0x10000
    if a.base & 0xffff:
        print("ntlink: warning: base 0x%x is not 64 KB aligned" % a.base, file=sys.stderr)
    if a.timestamp is None:
        a.timestamp = int(os.environ.get("SOURCE_DATE_EPOCH", time.time())) & 0xffffffff
    L = Linker(a)
    try:
        data = L.build()
    except (LinkError, OSError, ValueError) as e:
        print("ntlink: error: %s" % e, file=sys.stderr)
        return 1
    if L.unwind_problems:
        for p in L.unwind_problems:
            print("ntlink: unwind: " + p, file=sys.stderr)
        if not a.allow_unwind_problems:
            print("ntlink: error: code breaks the NT unwind rules", file=sys.stderr)
            return 1
    open(a.out, "wb").write(data)
    if a.map:
        L.write_map(a.map)
    return 0


if __name__ == "__main__":
    sys.exit(main())
