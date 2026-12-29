"""One NT MIPS kernel build: image, symbols (.DBG), functions, relocations, CP0 scans.

Used by ntderive.py and kcompare.py. Addresses are link-time VAs (ImageBase 0x10000).
"""
import os, sys, struct, bisect, hashlib, time

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools", "ntscan"))
sys.path.insert(0, os.path.join(ROOT, "tools", "ntpe"))
from image import Image, FuncMap  # noqa: E402
import mipsdec  # noqa: E402
import pefmt  # noqa: E402

R = mipsdec.R
REL_NAMES = {1: "HIGH", 2: "LOW", 3: "HIGHLOW", 4: "HIGHADJ", 5: "JMPADDR"}
# field of the word that the loader changes, per relocation type
REL_MASK = {1: 0xFFFF, 2: 0xFFFF, 3: 0xFFFFFFFF, 4: 0xFFFF, 5: 0x03FFFFFF}


class Build:
    def __init__(self, exe, dbg):
        self.exe, self.dbg = exe, dbg
        self.raw = open(exe, "rb").read()
        self.pe = pefmt.PE(self.raw)
        self.img = Image(exe, dbg)
        if not getattr(self.img, "dbg_match", False):
            raise SystemExit("%s: the time stamp of %s does not match the image" % (exe, dbg))
        self.base = self.pe.base
        self.fm = FuncMap(self.img)
        self.rel = {}
        for rva, t, param in self.pe.relocs():
            self.rel[self.base + rva] = (t, param)
        # symbols by name (code and data), and code labels by address
        self.byname = {}
        self.labels = {}
        for s in self.img.syms:
            if s.sect <= 0 or s.name.startswith(".") or s.name.startswith("$"):
                continue
            if s.name.startswith("__F") or s.name.startswith("___S"):
                continue
            self.byname.setdefault(s.name, set()).add(s.addr)
            if self.img.is_code_addr(s.addr):
                # several names at one address (KiTbMiss = KiTbMissStartAddress2.x): the shortest
                # name wins, so both builds use the same name whatever the .DBG order is
                old = self.labels.get(s.addr)
                if old is None or (len(s.name), s.name) < (len(old[0]), old[0]):
                    self.labels[s.addr] = (s.name, s.is_func, s.sclass == 2)
        self.label_addrs = sorted(self.labels)
        self.gp = None
        self.symat = {}
        for s in self.img.syms:
            if s.name == "_gp" and s.sect < 0:
                self.gp = self.base + s.addr
            elif s.sect > 0 and not s.name.startswith((".", "$")):
                self.symat.setdefault(s.addr, s.name)

    # identity
    @property
    def timestamp(self):
        return self.pe.TimeDateStamp

    @property
    def checksum(self):
        return self.pe.opt["CheckSum"]

    def ident(self):
        return dict(size=len(self.raw), checksum=self.checksum, timestamp=self.timestamp,
                    date=time.strftime("%Y-%m-%d %H:%M:%S", time.gmtime(self.timestamp)),
                    sha1=hashlib.sha1(self.raw).hexdigest())

    # memory
    def word(self, va):
        return self.img.read32(va)

    def file_offset(self, va):
        rva = va - self.base
        s = self.pe.section_of(rva)
        if s is None or not s.rawptr:
            return None
        return rva - s.rva + s.rawptr

    def section_name(self, va):
        s = self.pe.section_of(va - self.base)
        return s.name if s else None

    def code_words(self):
        for s in self.img.code_sections():
            for p in range(s.va, s.end - 3, 4):
                yield p, struct.unpack_from("<I", s.data, p - s.va)[0]

    # symbols
    def label_before(self, va):
        """Nearest code label at or before va: (name, addr)."""
        i = bisect.bisect_right(self.label_addrs, va) - 1
        if i < 0:
            return None, None
        a = self.label_addrs[i]
        return self.labels[a][0], a

    def where(self, va):
        n, a = self.label_before(va)
        if n is None:
            return "0x%08x" % va
        return n if a == va else "%s+0x%x" % (n, va - a)

    def func(self, va):
        """(start, end, name) of the function (pdata range) holding va, or None."""
        f = self.fm.find(va)
        return (f[0], f[1], f[2]) if f else None

    def func_by_name(self):
        out = {}
        for b, e, src in self.fm.ranges:
            out.setdefault(self.fm.name_at(b), []).append((b, e))
        return out

    # normalised words for pattern matching
    def norm(self, va):
        """(word with relocated fields cleared, relocation type or 0)."""
        w = self.word(va)
        r = self.rel.get(va)
        if r is None:
            return (w, 0)
        return (w & ~REL_MASK[r[0]] & 0xFFFFFFFF, r[0])


    def gp_symbol(self, w, va=None):
        """For a gp-relative load/store/addiu: the symbol name at gp+offset (or the address).
        Also `addu at,rX,gp` followed by a load/store off(at) (indexed gp table), when va is given."""
        if self.gp is None or (w >> 26) not in (9, 32, 33, 35, 36, 37, 39, 40, 41, 43, 49, 53, 55, 57, 61, 63):
            return None
        base = (w >> 21) & 31
        if base != 28:
            if base != 1 or va is None or (w >> 26) == 9:
                return None
            ok = False
            for k in (1, 2):
                x = self.word(va - 4 * k)
                if x is not None and x >> 26 == 0 and (x & 63) == 33 and ((x >> 11) & 31) == 1 and \
                        28 in ((x >> 21) & 31, (x >> 16) & 31):
                    ok = True
                    break
            if not ok:
                return None
        off = w & 0xFFFF
        a = (self.gp + (off - 0x10000 if off & 0x8000 else off)) & 0xFFFFFFFF
        if a in self.symat:
            return self.symat[a]
        if not hasattr(self, "_symaddrs"):
            self._symaddrs = sorted(self.symat)
        i = bisect.bisect_right(self._symaddrs, a) - 1
        if i >= 0 and a - self._symaddrs[i] < 0x1000:
            return "%s+0x%x" % (self.symat[self._symaddrs[i]], a - self._symaddrs[i])
        return "0x%08x" % a

    def norm_gp(self, va):
        """norm(), and a gp-relative word becomes (opcode/registers, symbol name)."""
        w = self.word(va)
        g = self.gp_symbol(w, va)
        if g is not None and va not in self.rel:
            return (w & 0xFFFF0000, "gp:" + g)
        return self.norm(va)


# ---- CP0 helpers -----------------------------------------------------------

def is_cop0_move(w):
    """(kind, rt, rd) for mfc0/mtc0/dmfc0/dmtc0 with a clean low field, else None."""
    if w >> 26 != 16 or w & 0x7FF:
        return None
    rs = (w >> 21) & 31
    k = {0: "mfc0", 1: "dmfc0", 4: "mtc0", 5: "dmtc0"}.get(rs)
    if k is None:
        return None
    return k, (w >> 16) & 31, (w >> 11) & 31


def is_fcr31_move(w):
    if w >> 26 != 17 or w & 0x7FF:
        return None
    rs = (w >> 21) & 31
    if rs not in (2, 6) or ((w >> 11) & 31) != 31:
        return None
    return ("cfc1" if rs == 2 else "ctc1"), (w >> 16) & 31


def lw0(rt, off): return 0x8C000000 | (rt << 16) | (off & 0xFFFF)
def sw0(rt, off): return 0xAC000000 | (rt << 16) | (off & 0xFFFF)
def teq_code(code): return 0x34 | ((code & 0x3FF) << 6)
def sll(rd, rt, sa): return (rt << 16) | (rd << 11) | (sa << 6)
def srl(rd, rt, sa): return sll(rd, rt, sa) | 2


def text(w, va=0):
    if w == 0x0000040F:
        return "sync.p"
    d = mipsdec.decode(w, va)
    t = d.text()
    if d.mnem == "teq":
        t = "teq zero,zero,0x%x" % ((w >> 6) & 0x3FF)
    return t


# ---- scans -----------------------------------------------------------------

def scan_cop0(b):
    """All CP0 moves: list of (va, kind, rt, rd)."""
    out = []
    for p, w in b.code_words():
        m = is_cop0_move(w)
        if m:
            out.append((p,) + m)
    return out


def writes_reg(w):
    """Integer register written by w (None if none)."""
    op = w >> 26
    rs, rt, rd = (w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31
    if op == 0:
        fn = w & 63
        if w == 0 or fn in (8, 12, 13, 15, 17, 19, 24, 25, 26, 27, 28, 29, 30, 31) or 48 <= fn <= 54:
            return None
        return rd
    if op in (8, 9, 10, 11, 12, 13, 14, 15, 24, 25, 26, 27, 32, 33, 34, 35, 36, 37, 38, 39, 48, 52, 55):
        return rt
    if op == 3:
        return 31
    if op == 16 and rs in (0, 1, 2):
        return rt
    if op == 17 and rs in (0, 1, 2):
        return rt
    if op == 1 and rt in (16, 17, 18, 19):
        return 31
    return None


def is_branch(w):
    op = w >> 26
    if op in (1, 2, 3, 4, 5, 6, 7, 20, 21, 22, 23):
        return True
    if op == 0 and (w & 63) in (8, 9):
        return True
    if op in (16, 17, 18) and ((w >> 21) & 31) == 8:
        return True
    return False


def ie_of_slice(b, va, reg, maxn=24):
    """Bit 0 (Status.IE) of the value that `mtc0 reg,Status` at va writes: 0, 1 or None (unknown).
    Straight-line backward walk inside the function; known-bits evaluation of lui/ori/andi/and/or/
    addiu/move; a mfc0 Status or anything else gives unknown."""
    f = b.func(va)
    start = f[0] if f else va - 4 * maxn

    def val(r, p, depth):
        # value of bit 0 and the full constant (or None) of register r just before p
        if r == 0:
            return 0, 0
        q = p - 4
        n = 0
        while q >= start and n < maxn:
            w = b.word(q)
            if writes_reg(w) == r:
                op = w >> 26
                rs, rt = (w >> 21) & 31, (w >> 16) & 31
                imm = w & 0xFFFF
                if op == 15:
                    return 0, imm << 16
                if op == 9:  # addiu
                    if rs == 0:
                        v = (imm - 0x10000 if imm & 0x8000 else imm) & 0xFFFFFFFF
                        return v & 1, v
                    return None, None
                if op == 13:  # ori
                    b0, c = val(rs, q, depth + 1)
                    if imm & 1:
                        return 1, (c | imm) if c is not None else None
                    return b0, (c | imm) if c is not None else None
                if op == 12:  # andi
                    if not imm & 1:
                        return 0, None
                    b0, c = val(rs, q, depth + 1)
                    return b0, None
                if op == 0 and (w & 63) == 36:  # and
                    x = val(rs, q, depth + 1)
                    y = val((w >> 16) & 31, q, depth + 1)
                    if x[0] == 0 or y[0] == 0:
                        return 0, None
                    if x[0] == 1 and y[0] == 1:
                        return 1, None
                    return None, None
                if op == 0 and (w & 63) in (37, 33) and rt == 0:  # or/addu rd,rs,zero (move)
                    return val(rs, q, depth + 1)
                if op == 0 and (w & 63) in (37, 33) and rs == 0:
                    return val(rt, q, depth + 1)
                if op == 0 and (w & 63) == 37:  # or
                    x = val(rs, q, depth + 1)
                    y = val(rt, q, depth + 1)
                    if x[0] == 1 or y[0] == 1:
                        return 1, None
                    if x[0] == 0 and y[0] == 0:
                        return 0, None
                    return None, None
                if op == 0 and (w & 63) == 0:  # sll by >0 clears bit 0
                    if ((w >> 6) & 31) > 0:
                        return 0, None
                    return val(rt, q, depth + 1)
                return None, None
            q -= 4
            n += 1
        return None, None

    return val(reg, va, 0)[0]


def scan_disable_sites(b):
    """mtc0 Status writes whose value has IE = 0 (statically known). Each with the number of nops
    right after it (0..3) and the next three words."""
    out = []
    for p, kind, rt, rd in scan_cop0(b):
        if kind != "mtc0" or rd != 12:
            continue
        if ie_of_slice(b, p, rt) != 0:
            continue
        nxt = [b.word(p + 4 * k) for k in (1, 2, 3)]
        nops = 0
        for w in nxt:
            if w != 0:
                break
            nops += 1
        out.append((p, nops, nxt))
    return out


def scan_psr_constants(b):
    """`lui r,0xa000` (CU1|CU3-style user PSR constants; group A candidates) and the use
    that follows (ori/or into a store). Returns (va, rt, imm)."""
    out = []
    for p, w in b.code_words():
        if w >> 26 == 15 and (w & 0xFFFF) in (0xA000, 0xA001, 0x2001, 0xB000, 0x8000):
            out.append((p, (w >> 16) & 31, w & 0xFFFF))
    return out


def scan_fcr31(b):
    out = []
    for p, w in b.code_words():
        m = is_fcr31_move(w)
        if m:
            out.append((p,) + m)
    return out
