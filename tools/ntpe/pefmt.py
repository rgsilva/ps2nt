"""PE/COFF reader and writers for NT MIPS images (machine 0x166)."""
import struct

MACHINE_R4000 = 0x166
DIR_NAMES = ["EXPORT", "IMPORT", "RESOURCE", "EXCEPTION", "SECURITY", "BASERELOC", "DEBUG",
             "COPYRIGHT", "GLOBALPTR", "TLS", "LOAD_CONFIG", "BOUND_IMPORT", "IAT", "DELAY_IMPORT",
             "COM", "RESERVED"]
REL_TYPES = {0: "ABSOLUTE", 1: "HIGH", 2: "LOW", 3: "HIGHLOW", 4: "HIGHADJ", 5: "MIPS_JMPADDR"}
REL_ABSOLUTE, REL_HIGH, REL_LOW, REL_HIGHLOW, REL_HIGHADJ, REL_JMPADDR = range(6)

SCN_CODE = 0x20
SCN_IDATA = 0x40
SCN_UDATA = 0x80
SCN_DISCARDABLE = 0x02000000
SCN_NOT_PAGED = 0x08000000
SCN_EXEC = 0x20000000
SCN_READ = 0x40000000
SCN_WRITE = 0x80000000

OPT_FIELDS = [
    ("Magic", "H"), ("MajorLinkerVersion", "B"), ("MinorLinkerVersion", "B"), ("SizeOfCode", "I"),
    ("SizeOfInitializedData", "I"), ("SizeOfUninitializedData", "I"), ("AddressOfEntryPoint", "I"),
    ("BaseOfCode", "I"), ("BaseOfData", "I"), ("ImageBase", "I"), ("SectionAlignment", "I"),
    ("FileAlignment", "I"), ("MajorOperatingSystemVersion", "H"), ("MinorOperatingSystemVersion", "H"),
    ("MajorImageVersion", "H"), ("MinorImageVersion", "H"), ("MajorSubsystemVersion", "H"),
    ("MinorSubsystemVersion", "H"), ("Win32VersionValue", "I"), ("SizeOfImage", "I"),
    ("SizeOfHeaders", "I"), ("CheckSum", "I"), ("Subsystem", "H"), ("DllCharacteristics", "H"),
    ("SizeOfStackReserve", "I"), ("SizeOfStackCommit", "I"), ("SizeOfHeapReserve", "I"),
    ("SizeOfHeapCommit", "I"), ("LoaderFlags", "I"), ("NumberOfRvaAndSizes", "I"),
]
OPT_FMT = "<" + "".join(f for _, f in OPT_FIELDS)
OPT_SIZE = struct.calcsize(OPT_FMT)  # 96
CHECKSUM_OFF = 64  # offset of CheckSum in the optional header


class PESection:
    def __init__(self, name, vsize, rva, rawsize, rawptr, flags, data=b"", relptr=0, lineptr=0,
                 nrel=0, nline=0):
        self.name, self.vsize, self.rva, self.rawsize, self.rawptr = name, vsize, rva, rawsize, rawptr
        self.flags, self.data = flags, data
        self.relptr, self.lineptr, self.nrel, self.nline = relptr, lineptr, nrel, nline

    def header(self):
        nm = self.name.encode("latin1")
        if len(nm) > 8:
            raise ValueError("section name too long: %s" % self.name)
        return struct.pack("<8sIIIIIIHHI", nm, self.vsize, self.rva, self.rawsize, self.rawptr,
                           self.relptr, self.lineptr, self.nrel, self.nline, self.flags)

    def contains(self, rva):
        return self.rva <= rva < self.rva + max(self.vsize, self.rawsize)


class PE:
    """Parsed PE image. All addresses are RVAs unless named va."""

    def __init__(self, data):
        if isinstance(data, str):
            data = open(data, "rb").read()
        self.raw = bytes(data)
        d = self.raw
        if d[:2] != b"MZ":
            raise ValueError("no MZ header")
        self.e_lfanew = struct.unpack_from("<I", d, 0x3C)[0]
        if d[self.e_lfanew:self.e_lfanew + 4] != b"PE\0\0":
            raise ValueError("no PE signature")
        fh = self.e_lfanew + 4
        (self.Machine, self.NumberOfSections, self.TimeDateStamp, self.PointerToSymbolTable,
         self.NumberOfSymbols, self.SizeOfOptionalHeader, self.Characteristics) = \
            struct.unpack_from("<HHIIIHH", d, fh)
        self.opt_off = fh + 20
        vals = struct.unpack_from(OPT_FMT, d, self.opt_off)
        self.opt = dict(zip([n for n, _ in OPT_FIELDS], vals))
        self.dirs = [struct.unpack_from("<II", d, self.opt_off + OPT_SIZE + 8 * i)
                     for i in range(self.opt["NumberOfRvaAndSizes"])]
        sh = self.opt_off + self.SizeOfOptionalHeader
        self.sections = []
        for i in range(self.NumberOfSections):
            f = struct.unpack_from("<8sIIIIIIHHI", d, sh + 40 * i)
            nm = f[0].rstrip(b"\0").decode("latin1")
            s = PESection(nm, f[1], f[2], f[3], f[4], f[9], b"", f[5], f[6], f[7], f[8])
            s.data = d[s.rawptr:s.rawptr + s.rawsize] if s.rawptr else b""
            self.sections.append(s)
        self.base = self.opt["ImageBase"]

    # access
    def section_of(self, rva):
        for s in self.sections:
            if s.contains(rva):
                return s
        return None

    def read(self, rva, n):
        s = self.section_of(rva)
        if s is None:
            if rva + n <= self.opt["SizeOfHeaders"]:
                return self.raw[rva:rva + n]
            raise ValueError("rva 0x%x not in a section" % rva)
        off = rva - s.rva
        b = s.data[off:off + n]
        return b + b"\0" * (n - len(b))

    def u16(self, rva):
        return struct.unpack("<H", self.read(rva, 2))[0]

    def u32(self, rva):
        return struct.unpack("<I", self.read(rva, 4))[0]

    def cstr(self, rva):
        out = bytearray()
        while True:
            c = self.read(rva + len(out), 1)
            if c == b"\0":
                return out.decode("latin1")
            out += c

    def dir(self, i):
        return self.dirs[i] if i < len(self.dirs) else (0, 0)

    def image(self):
        """Memory image as loaded at ImageBase (SizeOfImage bytes)."""
        m = bytearray(self.opt["SizeOfImage"])
        h = self.opt["SizeOfHeaders"]
        m[:h] = self.raw[:h]
        for s in self.sections:
            n = min(s.rawsize, s.vsize) if s.vsize else s.rawsize
            m[s.rva:s.rva + n] = s.data[:n]
        return m

    # tables
    def exports(self):
        rva, size = self.dir(0)
        if not rva:
            return None
        f = struct.unpack("<IIHHIIIIIII", self.read(rva, 40))
        ex = dict(rva=rva, size=size, Characteristics=f[0], TimeDateStamp=f[1], MajorVersion=f[2],
                  MinorVersion=f[3], NameRva=f[4], Base=f[5], NumberOfFunctions=f[6],
                  NumberOfNames=f[7], AddressOfFunctions=f[8], AddressOfNames=f[9],
                  AddressOfNameOrdinals=f[10])
        ex["Name"] = self.cstr(f[4])
        funcs = [self.u32(f[8] + 4 * i) for i in range(f[6])]
        names = [self.u32(f[9] + 4 * i) for i in range(f[7])]
        ords = [self.u16(f[10] + 2 * i) for i in range(f[7])]
        ex["functions"] = funcs
        ex["name_rvas"] = names
        ex["name_ordinals"] = ords
        ex["names"] = [self.cstr(r) for r in names]
        byidx = {}
        for nm, o in zip(ex["names"], ords):
            byidx.setdefault(o, nm)
        ent = []
        for i, a in enumerate(funcs):
            fwd = self.cstr(a) if rva <= a < rva + size else None
            ent.append(dict(ordinal=f[5] + i, rva=a, name=byidx.get(i), forwarder=fwd))
        ex["entries"] = ent
        return ex

    def imports(self):
        rva, size = self.dir(1)
        out = []
        if not rva:
            return out
        k = 0
        while True:
            oft, ts, fwd, name, ft = struct.unpack("<5I", self.read(rva + 20 * k, 20))
            if not (oft or ts or fwd or name or ft):
                break
            dll = dict(desc_rva=rva + 20 * k, OriginalFirstThunk=oft, TimeDateStamp=ts,
                       ForwarderChain=fwd, NameRva=name, FirstThunk=ft, Name=self.cstr(name))
            syms = []
            j = 0
            src = oft or ft
            while True:
                t = self.u32(src + 4 * j)
                iat = self.u32(ft + 4 * j)
                if t == 0:
                    break
                if t & 0x80000000:
                    syms.append(dict(ordinal=t & 0xffff, name=None, hint=None, thunk=t, iat=iat,
                                     iat_rva=ft + 4 * j))
                else:
                    syms.append(dict(ordinal=None, hint=self.u16(t), name=self.cstr(t + 2), thunk=t,
                                     iat=iat, iat_rva=ft + 4 * j))
                j += 1
            dll["symbols"] = syms
            out.append(dll)
            k += 1
        return out

    def reloc_blocks(self):
        """List of (page_rva, [u16 entries]) as stored."""
        rva, size = self.dir(5)
        out = []
        p = 0
        while p < size:
            page, bsz = struct.unpack("<II", self.read(rva + p, 8))
            if bsz < 8:
                raise ValueError("bad reloc block size %d at 0x%x" % (bsz, rva + p))
            ents = list(struct.unpack("<%dH" % ((bsz - 8) // 2), self.read(rva + p + 8, bsz - 8)))
            out.append((page, ents))
            p += bsz
        return out

    def relocs(self, with_padding=False):
        """Decoded relocations: list of (rva, type, param). ABSOLUTE padding is dropped
        unless with_padding."""
        out = []
        for page, ents in self.reloc_blocks():
            i = 0
            while i < len(ents):
                t, o = ents[i] >> 12, ents[i] & 0xfff
                if t == REL_HIGHADJ:
                    out.append((page + o, t, ents[i + 1]))
                    i += 2
                    continue
                if t != REL_ABSOLUTE or with_padding:
                    out.append((page + o, t, None))
                i += 1
        return out

    def pdata(self):
        rva, size = self.dir(3)
        out = []
        for k in range(size // 20):
            out.append(struct.unpack("<5I", self.read(rva + 20 * k, 20)))
        return out

    def debug_dir(self):
        rva, size = self.dir(6)
        out = []
        for k in range(size // 28):
            out.append(struct.unpack("<IIHHIIII", self.read(rva + 28 * k, 28)))
        return out


def pe_checksum(data, checksum_file_off):
    """Standard PE checksum: 16-bit one's complement style sum of the file plus its length.
    The 4 bytes at checksum_file_off count as zero."""
    b = bytearray(data)
    b[checksum_file_off:checksum_file_off + 4] = b"\0\0\0\0"
    if len(b) & 1:
        b += b"\0"
    s = 0
    for (w,) in struct.iter_unpack("<H", bytes(b)):
        s += w
        s = (s & 0xffff) + (s >> 16)
    s = (s & 0xffff) + (s >> 16)
    return (s & 0xffff) + len(data)


def chksum_words(sum16, data):
    """osloader/kernel ChkSum(): add 16-bit words with end-around carry into a 16-bit sum."""
    for (w,) in struct.iter_unpack("<H", data[:len(data) & ~1]):
        sum16 += w
        sum16 = (sum16 & 0xffff) + (sum16 >> 16)
    return sum16 & 0xffff


# writers

def build_relocs(relocs):
    """relocs: iterable of (rva, type, param). One block per 4 KB page, entries in rva order,
    HIGHADJ followed by its parameter word, each block padded with an ABSOLUTE entry to 4 bytes."""
    pages = {}
    for rva, t, p in relocs:
        pages.setdefault(rva & ~0xfff, []).append((rva, t, p))
    out = bytearray()
    for page in sorted(pages):
        ents = []
        for rva, t, p in sorted(pages[page], key=lambda x: x[0]):
            ents.append((t << 12) | (rva & 0xfff))
            if t == REL_HIGHADJ:
                ents.append(p & 0xffff)
        if len(ents) & 1:
            ents.append(0)
        out += struct.pack("<II", page, 8 + 2 * len(ents))
        out += struct.pack("<%dH" % len(ents), *ents)
    return bytes(out)


def build_exports(rva, dllname, entries, base=1, timestamp=0, characteristics=0, version=(0, 0)):
    """entries: list of dict(ordinal, rva, name or None, forwarder or None).
    Layout: directory, function table, name pointers, name ordinals, DLL name, names.
    Names are sorted (binary search in the loaders); name strings follow the name table order.
    A forwarder string ("DLL.Name") follows the name string of its entry."""
    if not entries:
        raise ValueError("no exports")
    hi = max(e["ordinal"] for e in entries)
    if min(e["ordinal"] for e in entries) < base:
        raise ValueError("ordinal below base")
    nfunc = hi - base + 1
    funcs = [0] * nfunc
    used = set()
    for e in entries:
        i = e["ordinal"] - base
        if i in used:
            raise ValueError("ordinal %d used twice" % e["ordinal"])
        used.add(i)
        funcs[i] = e.get("rva") or 0
    named = sorted((e for e in entries if e.get("name")), key=lambda e: e["name"].encode("latin1"))
    nn = len(named)
    p_funcs = rva + 40
    p_names = p_funcs + 4 * nfunc
    p_ords = p_names + 4 * nn
    p_dll = p_ords + 2 * nn
    strs = bytearray(dllname.encode("latin1") + b"\0")
    name_rvas = []
    for e in named:
        name_rvas.append(p_dll + len(strs))
        strs += e["name"].encode("latin1") + b"\0"
        if e.get("forwarder"):
            funcs[e["ordinal"] - base] = p_dll + len(strs)
            strs += e["forwarder"].encode("latin1") + b"\0"
    for e in entries:
        if e.get("forwarder") and not e.get("name"):
            funcs[e["ordinal"] - base] = p_dll + len(strs)
            strs += e["forwarder"].encode("latin1") + b"\0"
    out = bytearray(struct.pack("<IIHHIIIIIII", characteristics, timestamp, version[0], version[1],
                                p_dll, base, nfunc, nn, p_funcs, p_names, p_ords))
    out += struct.pack("<%dI" % nfunc, *funcs)
    out += struct.pack("<%dI" % nn, *name_rvas)
    out += struct.pack("<%dH" % nn, *[e["ordinal"] - base for e in named])
    out += strs
    return bytes(out)


def hint_name(hint, name):
    b = struct.pack("<H", hint) + name.encode("latin1") + b"\0"
    if len(b) & 1:
        b += b"\0"
    return b


def build_imports(rva, iat_rva, dlls, with_oft=True):
    """dlls: list of (dllname, [sym]) where sym is dict(name, hint) or dict(ordinal).
    Writes at rva: descriptors, lookup tables (OriginalFirstThunk), then for each DLL its
    hint/name entries followed by its name (the MS linker layout).
    The IAT (FirstThunk arrays, same contents as the lookup tables) is returned apart, for iat_rva.
    Returns (idata_bytes, iat_bytes, iat_slots) with iat_slots[(dll.lower(), name or ordinal)]
    = rva of the IAT slot."""
    nd = len(dlls)
    p_oft = rva + 20 * (nd + 1)
    ilt_size = sum(4 * (len(s) + 1) for _, s in dlls)
    q = p_oft + (ilt_size if with_oft else 0)
    strs = bytearray()
    thunks = []
    name_rvas = []
    for dll, syms in dlls:
        t = []
        for s in syms:
            if s.get("name") is None:
                t.append(0x80000000 | s["ordinal"])
            else:
                t.append(q + len(strs))
                strs += hint_name(s.get("hint", 0), s["name"])
        thunks.append(t)
        name_rvas.append(q + len(strs))
        strs += dll.encode("latin1") + b"\0"
        if len(strs) & 1:
            strs += b"\0"
    desc = bytearray()
    ilt = bytearray()
    iat = bytearray()
    slots = {}
    q_oft = p_oft
    q_iat = iat_rva
    for k, (dll, syms) in enumerate(dlls):
        desc += struct.pack("<5I", q_oft if with_oft else 0, 0, 0, name_rvas[k], q_iat)
        for s, t in zip(syms, thunks[k]):
            slots[(dll.lower(), s.get("name") or s["ordinal"])] = q_iat
            ilt += struct.pack("<I", t)
            iat += struct.pack("<I", t)
            q_iat += 4
            q_oft += 4
        ilt += b"\0\0\0\0"
        iat += b"\0\0\0\0"
        q_iat += 4
        q_oft += 4
    desc += b"\0" * 20
    body = bytes(desc) + (bytes(ilt) if with_oft else b"") + bytes(strs)
    return body, bytes(iat), slots


def build_pdata(entries):
    """entries: (begin, end, handler, handler_data, prolog_end) absolute VAs, sorted by begin."""
    out = bytearray()
    for e in sorted(entries):
        out += struct.pack("<5I", *e)
    return bytes(out)


def align(x, a):
    return (x + a - 1) & ~(a - 1)


DOS_STUB_CODE = bytes([
    0x0E,              # push cs
    0x1F,              # pop ds
    0xBA, 0x0E, 0x00,  # mov dx, 0x0e (message offset in this stub)
    0xB4, 0x09,        # mov ah, 9
    0xCD, 0x21,        # int 21h
    0xB8, 0x01, 0x4C,  # mov ax, 4c01h
    0xCD, 0x21,        # int 21h
]) + b"NT MIPS kernel-mode image.\r\n$"


def dos_header(e_lfanew=0x80):
    """MZ header (64 bytes) and a small real-mode stub, padded to e_lfanew."""
    h = bytearray(64)
    struct.pack_into("<HHHHHHHHHHHHHH", h, 0, 0x5A4D, 0x90, 3, 0, 4, 0, 0xFFFF, 0, 0xB8, 0, 0, 0,
                     0x40, 0)
    struct.pack_into("<I", h, 0x3C, e_lfanew)
    stub = DOS_STUB_CODE
    out = bytes(h) + stub
    if len(out) > e_lfanew:
        raise ValueError("stub too long")
    return out + b"\0" * (e_lfanew - len(out))


def build_headers(machine, characteristics, timestamp, opt, dirs, sections, e_lfanew=0x80):
    """Returns the header bytes up to SizeOfHeaders (CheckSum as given in opt)."""
    out = bytearray(dos_header(e_lfanew))
    out += b"PE\0\0"
    out += struct.pack("<HHIIIHH", machine, len(sections), timestamp, 0, 0,
                       OPT_SIZE + 8 * len(dirs), characteristics)
    out += struct.pack(OPT_FMT, *[opt[n] for n, _ in OPT_FIELDS])
    for a, s in dirs:
        out += struct.pack("<II", a, s)
    for s in sections:
        out += s.header()
    if len(out) > opt["SizeOfHeaders"]:
        raise ValueError("headers overflow SizeOfHeaders")
    out += b"\0" * (opt["SizeOfHeaders"] - len(out))
    return bytes(out)


def osloader_checksum(pe):
    """The image checksum as osloader BlLoadImage computes it (0x80604c5c-0x80604e80): headers
    (SizeOfHeaders bytes), then min(VirtualSize, SizeOfRawData) bytes of each section (odd sizes
    +1, VirtualSize 0 = raw size), then the file tail after the last section read; the CheckSum
    field is taken out with one's complement subtraction; the file size is added."""
    d = pe.raw
    h = pe.opt["SizeOfHeaders"]
    s = chksum_words(0, d[:h])
    pos = h
    for sec in pe.sections:
        vs, rs = sec.vsize, sec.rawsize
        if vs & 1:
            vs += 1
        if rs & 1:
            rs += 1
        if vs == 0:
            vs = rs
        n = 0 if sec.rawptr == 0 else min(vs, rs)
        if n:
            s = chksum_words(s, d[sec.rawptr:sec.rawptr + n])
            pos = sec.rawptr + n
    s = chksum_words(s, d[pos:])
    ck = pe.opt["CheckSum"]
    for half in (ck & 0xffff, ck >> 16):
        s = (s - (1 if s < half else 0) - half) & 0xffff
    return s + len(d)
