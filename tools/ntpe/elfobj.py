"""Reader for ELF32 little-endian MIPS relocatable objects and ar archives."""
import struct

SHT_PROGBITS, SHT_SYMTAB, SHT_STRTAB, SHT_RELA, SHT_NOBITS, SHT_REL = 1, 2, 3, 4, 8, 9
SHF_WRITE, SHF_ALLOC, SHF_EXEC = 1, 2, 4
SHN_UNDEF, SHN_ABS, SHN_COMMON = 0, 0xFFF1, 0xFFF2
STB_LOCAL, STB_GLOBAL, STB_WEAK = 0, 1, 2
STT_NOTYPE, STT_OBJECT, STT_FUNC, STT_SECTION, STT_FILE = 0, 1, 2, 3, 4

R_MIPS_NONE, R_MIPS_16, R_MIPS_32, R_MIPS_REL32, R_MIPS_26 = 0, 1, 2, 3, 4
R_MIPS_HI16, R_MIPS_LO16, R_MIPS_GPREL16, R_MIPS_LITERAL, R_MIPS_GOT16 = 5, 6, 7, 8, 9
R_MIPS_PC16, R_MIPS_CALL16, R_MIPS_GPREL32 = 10, 11, 12
RNAMES = {0: "NONE", 1: "16", 2: "32", 3: "REL32", 4: "26", 5: "HI16", 6: "LO16", 7: "GPREL16",
          8: "LITERAL", 9: "GOT16", 10: "PC16", 11: "CALL16", 12: "GPREL32"}

EF_MIPS_PIC, EF_MIPS_CPIC = 2, 4


class ElfSection:
    def __init__(self, idx, name, typ, flags, size, align, data, link, info, entsize):
        self.idx, self.name, self.type, self.flags = idx, name, typ, flags
        self.size, self.align, self.data = size, max(align, 1), data
        self.link, self.info, self.entsize = link, info, entsize
        self.relocs = []  # (offset, type, symidx, addend or None)


class ElfSym:
    __slots__ = ("idx", "name", "value", "size", "bind", "type", "shndx", "obj", "common_rva")

    def __init__(self, idx, name, value, size, info, shndx, obj):
        self.idx, self.name, self.value, self.size = idx, name, value, size
        self.bind, self.type, self.shndx, self.obj = info >> 4, info & 15, shndx, obj


class ElfObject:
    def __init__(self, data, name):
        self.name = name
        d = data
        if d[:4] != b"\x7fELF":
            raise ValueError("%s: not an ELF file" % name)
        if d[4] != 1 or d[5] != 1:
            raise ValueError("%s: not ELF32 little-endian" % name)
        (e_type, e_machine, _, _, _, e_shoff, e_flags, _, _, _, e_shentsize, e_shnum,
         e_shstrndx) = struct.unpack_from("<HHIIIIIHHHHHH", d, 16)
        if e_type != 1:
            raise ValueError("%s: not a relocatable object" % name)
        if e_machine != 8:
            raise ValueError("%s: not MIPS" % name)
        self.flags = e_flags
        raw = []
        for i in range(e_shnum):
            raw.append(struct.unpack_from("<IIIIIIIIII", d, e_shoff + i * e_shentsize))
        shstr = raw[e_shstrndx]
        strtab = d[shstr[4]:shstr[4] + shstr[5]]

        def nm(tab, off):
            return tab[off:tab.index(b"\0", off)].decode("latin1")
        self.sections = []
        for i, (n, typ, fl, addr, off, size, link, info, al, es) in enumerate(raw):
            data = d[off:off + size] if typ != SHT_NOBITS else b""
            self.sections.append(ElfSection(i, nm(strtab, n), typ, fl, size, al, data, link, info, es))
        self.syms = []
        for s in self.sections:
            if s.type == SHT_SYMTAB:
                st = self.sections[s.link].data
                for k in range(s.size // 16):
                    n, v, sz, info, oth, shn = struct.unpack_from("<IIIBBH", s.data, 16 * k)
                    self.syms.append(ElfSym(k, nm(st, n), v, sz, info, shn, self))
        for s in self.sections:
            if s.type in (SHT_REL, SHT_RELA):
                tgt = self.sections[s.info]
                es = 8 if s.type == SHT_REL else 12
                for k in range(s.size // es):
                    if s.type == SHT_REL:
                        off, info = struct.unpack_from("<II", s.data, es * k)
                        add = None
                    else:
                        off, info, add = struct.unpack_from("<IIi", s.data, es * k)
                    tgt.relocs.append((off, info & 0xff, info >> 8, add))


def read_archive(data, name):
    """Members of a System V/GNU ar archive as (member_name, bytes)."""
    if data[:8] != b"!<arch>\n":
        raise ValueError("%s: not an archive" % name)
    p = 8
    longnames = b""
    out = []
    while p + 60 <= len(data):
        h = data[p:p + 60]
        mname = h[:16].decode("latin1").rstrip()
        size = int(h[48:58].decode("latin1").strip())
        body = data[p + 60:p + 60 + size]
        p += 60 + size + (size & 1)
        if mname in ("/", "/SYM64/"):
            continue
        if mname == "//":
            longnames = body
            continue
        if mname.startswith("/") and mname[1:].isdigit():
            o = int(mname[1:])
            mname = longnames[o:longnames.index(b"\n", o)].decode("latin1")
        out.append((mname.rstrip("/"), body))
    return out
