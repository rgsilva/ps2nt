"""Loader for MIPS PE images, raw COFF images and separate DBG symbol files."""
import struct, bisect

CODE_FLAG = 0x20


class Section:
    def __init__(self, name, va, vsize, data, flags):
        self.name, self.va, self.vsize, self.data, self.flags = name, va, vsize, data, flags

    @property
    def end(self):
        return self.va + len(self.data)


class Sym:
    __slots__ = ("name", "addr", "sect", "sclass", "typ", "size")

    def __init__(self, name, addr, sect, sclass, typ, size=0):
        self.name, self.addr, self.sect, self.sclass, self.typ, self.size = name, addr, sect, sclass, typ, size

    @property
    def is_func(self):
        return (self.typ >> 4) & 3 == 2


def parse_coff_symbols(d, off, nsyms, secs_by_num=None):
    """Parse an 18-byte COFF symbol table at off; the string table follows it."""
    stroff = off + nsyms * 18
    strsz = struct.unpack_from("<I", d, stroff)[0] if stroff + 4 <= len(d) else 0
    out = []
    i = 0
    while i < nsyms:
        e = d[off + i * 18: off + i * 18 + 18]
        nm, val, sec, typ, scl, naux = struct.unpack("<8sIhHBB", e)
        if nm[:4] == b"\0\0\0\0":
            so = struct.unpack("<I", nm[4:])[0]
            s = stroff + so
            name = d[s:d.index(b"\0", s)].decode("latin1")
        else:
            name = nm.rstrip(b"\0").decode("latin1")
        size = 0
        if naux and (typ >> 4) & 3 == 2:
            size = struct.unpack_from("<I", d, off + (i + 1) * 18 + 4)[0]
        out.append(Sym(name, val, sec, scl, typ, size))
        i += 1 + naux
    return out


class Image:
    def __init__(self, path, dbg=None):
        self.path = path
        d = open(path, "rb").read()
        self.raw = d
        self.sections = []
        self.syms = []
        self.pdata = []  # (begin, end, prolog_end)
        self.kind = "coff"
        o = 0
        self.base = 0
        if d[:2] == b"MZ":
            o = struct.unpack_from("<I", d, 0x3C)[0]
            assert d[o:o + 4] == b"PE\0\0"
            o += 4
            self.kind = "pe"
        m, ns, ts, ps, nsym, so, fl = struct.unpack_from("<HHIIIHH", d, o)
        if m != 0x166:
            raise ValueError("machine 0x%x is not MIPS little-endian" % m)
        self.machine, self.timestamp = m, ts
        oh = o + 20
        exc = None
        if self.kind == "pe":
            self.base = struct.unpack_from("<I", d, oh + 28)[0]
            exc = struct.unpack_from("<II", d, oh + 96 + 3 * 8)
        sh = oh + so
        for i in range(ns):
            nm, vs, va, rs, rp, _, _, _, _, ch = struct.unpack_from("<8sIIIIIIHHI", d, sh + 40 * i)
            nm = nm.rstrip(b"\0").decode("latin1")
            if self.kind == "pe":
                va += self.base
            n = min(vs, rs) if (self.kind == "pe" and vs) else rs
            data = d[rp:rp + rs] if rp else b""
            if self.kind == "pe" and vs and vs < rs:
                data = data[:vs]
            self.sections.append(Section(nm, va, vs, data if not (ch & 0x80) else b"", ch))
        self.secnum = {i + 1: s for i, s in enumerate(self.sections)}
        if self.kind == "pe" and exc and exc[0]:
            self._read_pdata(exc[0] + self.base, exc[1])
        if self.kind == "coff" and ps and nsym:
            self.syms = parse_coff_symbols(d, ps, nsym)
        if dbg:
            self._read_dbg(dbg)

    def read32(self, va):
        for s in self.sections:
            if s.va <= va < s.end:
                return struct.unpack_from("<I", s.data, va - s.va)[0]
        return None

    def _read_pdata(self, va, size):
        for s in self.sections:
            if s.va <= va < s.end:
                for k in range(0, size - 19, 20):
                    b, e, h, hd, pe = struct.unpack_from("<5I", s.data, va - s.va + k)
                    if b == 0 and e == 0:
                        continue
                    self.pdata.append((b, e, pe))
                break
        self.pdata.sort()

    def _read_dbg(self, path):
        d = open(path, "rb").read()
        sig, fl, mach, ch, ts, ck, base, size, nsec, expsz, dirsz, al = struct.unpack_from("<HHHHIIIIIIII", d, 0)
        if sig != 0x4944:
            raise ValueError("not a DBG file")
        self.dbg_match = (ts == self.timestamp)
        p = 48 + 40 * nsec + expsz
        for k in range(dirsz // 28):
            _, _, _, _, typ, sz, rva, ptr = struct.unpack_from("<IIHHIIII", d, p + 28 * k)
            if typ == 1:
                nsyms, lva = struct.unpack_from("<II", d, ptr)
                self.syms = parse_coff_symbols(d, ptr + lva, nsyms)
                for y in self.syms:
                    if y.sect > 0:
                        y.addr += self.base

    def code_sections(self):
        return [s for s in self.sections if s.flags & CODE_FLAG and s.data]

    def is_code_addr(self, a):
        return any(s.va <= a < s.end for s in self.code_sections())


class FuncMap:
    """Function ranges: .pdata entries, plus sized function symbols that .pdata does not cover."""

    def __init__(self, img):
        self.img = img
        self.names = {}
        self.rank = {}
        funcsyms = []
        for s in img.syms:
            sec = img.secnum.get(s.sect)
            if not sec or not (sec.flags & CODE_FLAG):
                continue
            if s.name.startswith(".") or s.sclass not in (2, 3, 6):
                continue
            if s.is_func:
                funcsyms.append(s)
            if s.name.startswith("$"):
                continue
            r = (2 if s.is_func else 0) + (1 if s.sclass == 2 else 0)
            if s.addr not in self.names or r > self.rank[s.addr]:
                self.names[s.addr] = s.name
                self.rank[s.addr] = r
        self.symaddrs = sorted(self.names)
        rs = [(b, e, "pdata") for b, e, _ in img.pdata]

        pd = sorted(rs)
        pst = [x[0] for x in pd]

        def in_pdata(a):
            i = bisect.bisect_right(pst, a) - 1
            return i >= 0 and pd[i][0] <= a < pd[i][1]
        fs = sorted({s.addr: s for s in funcsyms}.values(), key=lambda s: s.addr)
        for k, s in enumerate(fs):
            if in_pdata(s.addr):
                continue
            end = s.addr + s.size if s.size else None
            if end is None:
                nxt = [x.addr for x in fs[k + 1:k + 2]]
                sec = [c for c in img.code_sections() if c.va <= s.addr < c.end]
                end = nxt[0] if nxt else (sec[0].end if sec else s.addr + 4)
            rs.append((s.addr, end, "sym"))
        rs.sort()
        self.ranges = rs
        self.starts = [r[0] for r in rs]
        srcs = {r[2] for r in rs}
        self.source = "+".join(sorted(srcs)) if rs else "none"

    def find(self, addr):
        """Return (start, end, name, src) when addr is inside a known function, else None."""
        i = bisect.bisect_right(self.starts, addr) - 1
        for k in (i, i - 1):
            if k >= 0:
                b, e, src = self.ranges[k]
                if b <= addr < e:
                    return b, e, self.name_at(b), src
        return None

    def name_at(self, a):
        if a in self.names:
            return self.names[a]
        i = bisect.bisect_right(self.symaddrs, a) - 1
        if i >= 0 and a - self.symaddrs[i] < 0x10000:
            return "%s+0x%x" % (self.names[self.symaddrs[i]], a - self.symaddrs[i])
        return "sub_%08x" % a

    def near(self, addr):
        return self.name_at(addr)
