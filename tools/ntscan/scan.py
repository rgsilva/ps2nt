"""Scanner: finds R5900-problem instructions in a loaded image."""
import re, struct, collections
from mipsdec import decode, R, CP0, sx16
from image import Image, FuncMap

CLASS_INFO = [
    ("LLSC", "1  LL/SC/LLD/SCD"),
    ("DMULDIV", "2  DMULT/DMULTU/DDIV/DDIVU"),
    ("INT64", "3  other 64-bit integer ops"),
    ("C1MOVE", "4a COP1 moves/control (MFC1 MTC1 CFC1 CTC1 DMFC1 DMTC1)"),
    ("C1LS", "4b COP1 loads/stores (LWC1 SWC1 LDC1 SDC1)"),
    ("C1ARITH", "4c COP1 arith/compare/convert"),
    ("C1BR", "4d COP1 branches (BC1x)"),
    ("CACHE", "5  CACHE"),
    ("C0MOVE", "6  COP0 MFC0/MTC0/DMFC0/DMTC0"),
    ("C0TLB", "6  TLBR/TLBWI/TLBWR/TLBP/ERET"),
    ("C0OTHER", "6  other COP0 (BC0x)"),
    ("BRL", "9  branch-likely"),
    ("TRAP", "9  TRAP family"),
    ("SYNC", "9  SYNC"),
    ("MOVNZ", "9  MOVN/MOVZ"),
    ("MIPS4", "9  other MIPS IV (PREF, COP1X, MOVCI, COP1 recip/rsqrt/movcc)"),
    ("COP2", "9  COP2 / LWC2 etc."),
    ("UNKNOWN", "9  unknown/reserved encodings"),
]
CLASS_KEYS = [k for k, _ in CLASS_INFO]
CLASS_DESC = dict(CLASS_INFO)

HI_SET = {0x8000: "0x80000000", 0xA000: "0xA0000000", 0xBFC0: "0xBFC00000"}
VEC_OFFS = {0x0: "0", 0x80: "0x80", 0x100: "0x100", 0x180: "0x180", 0x200: "0x200"}
SYM_RE = re.compile(r"Tlb|Exception|Vector|Interlocked|Float|Fpu|Emulat|Cache|Sweep|Flush|Prid|Processor", re.I)


class Hit:
    __slots__ = ("addr", "w", "text", "tags", "detail", "cp0", "delay", "fstart", "fname", "infunc", "fsrc", "mnem")


def fkey(h):
    return h.fstart if h.infunc else ("out", h.fname.split("+")[0])


class Scan:
    def __init__(self, img, fm=None):
        self.img = img
        self.fm = fm or FuncMap(img)
        self.hits = []
        self.total_words = 0
        self.fetch_cache = {}
        self._scan()

    def word(self, a):
        for s in self.img.code_sections():
            if s.va <= a < s.end - 3:
                return struct.unpack_from("<I", s.data, a - s.va)[0]
        return None

    def insn(self, a):
        w = self.word(a)
        return None if w is None else decode(w, a)

    def _scan(self):
        fm = self.fm
        for sec in self.img.code_sections():
            n = len(sec.data) // 4
            words = struct.unpack("<%dI" % n, sec.data[: n * 4])
            self.total_words += n
            prev_delay = False
            for i, w in enumerate(words):
                a = sec.va + 4 * i
                d = decode(w, a)
                if d.tags:
                    h = Hit()
                    h.addr, h.w, h.text, h.tags, h.detail, h.cp0, h.mnem = a, w, d.text(), d.tags, d.detail, d.cp0, d.mnem
                    h.delay = prev_delay
                    f = fm.find(a)
                    if f:
                        h.fstart, h.fname, h.infunc, h.fsrc = f[0], f[2], True, f[3]
                    else:
                        h.fstart, h.fname, h.infunc, h.fsrc = None, fm.near(a), False, None
                    self.hits.append(h)
                prev_delay = d.delay

    # ---- summaries
    def summary(self):
        rows = []
        for k in CLASS_KEYS:
            hs = [h for h in self.hits if k in h.tags]
            rows.append((k, len(hs), len({h.fstart for h in hs if h.infunc}), sum(1 for h in hs if not h.infunc),
                         sum(1 for h in hs if h.delay)))
        return rows

    def by_func(self, tag, pred=None):
        c = collections.OrderedDict()
        for h in self.hits:
            if tag in h.tags and (pred is None or pred(h)):
                c.setdefault(fkey(h), [h.fname, 0, collections.Counter()])
                c[fkey(h)][1] += 1
                c[fkey(h)][2][h.detail or h.mnem] += 1
        return c

    # ---- COP0 lists
    def cp0_lists(self):
        L = collections.OrderedDict()
        L["PRId reads"] = [h for h in self.hits if h.mnem in ("mfc0", "dmfc0") and h.cp0 == 15]
        L["Status writes"] = [h for h in self.hits if h.mnem in ("mtc0", "dmtc0") and h.cp0 == 12]
        L["Wired writes"] = [h for h in self.hits if h.mnem in ("mtc0", "dmtc0") and h.cp0 == 6]
        for r in (20, 16, 18, 19, 17):
            L["%s reads" % CP0[r]] = [h for h in self.hits if h.mnem in ("mfc0", "dmfc0") and h.cp0 == r]
            L["%s writes" % CP0[r]] = [h for h in self.hits if h.mnem in ("mtc0", "dmtc0") and h.cp0 == r]
        return L

    def cp0_table(self):
        c = collections.Counter()
        for h in self.hits:
            if h.cp0 is not None:
                c[(CP0[h.cp0], h.mnem)] += 1
        return c

    # ---- constant tracking for Status writes
    def trace_reg(self, addr, reg, window=12):
        """Evaluate straight-line code before addr; return (kind, value-or-sources, branch_in_window)."""
        start = addr - 4 * window
        f = self.fm.find(addr)
        if f:
            start = max(start, f[0])
        regs = {0: ("c", 0)}
        branch = False
        a = start
        while a < addr:
            d = self.insn(a)
            w = d.w
            a += 4
            rs, rt, rd, sa = (w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31, (w >> 6) & 31
            imm = w & 0xFFFF
            op = w >> 26

            def g(r):
                return regs.get(r, ("u", {"live-in %s" % R[r]}))

            def comb(x, y, fn):
                if x[0] == "c" and y[0] == "c":
                    return ("c", fn(x[1], y[1]) & 0xFFFFFFFF)
                s = set()
                for z in (x, y):
                    if z[0] == "u":
                        s |= z[1]
                return ("u", s)
            if d.delay:
                branch = True
                if d.mnem in ("jal", "jalr") or d.dest == 31:
                    for r in (2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 24, 25):
                        regs[r] = ("u", {"call result"})
                continue
            if d.dest is None or d.dest == 0:
                continue
            m = d.mnem
            if m == "lui":
                regs[rt] = ("c", imm << 16)
            elif m in ("ori", "addiu", "addi", "andi", "xori"):
                fn = {"ori": lambda x, y: x | y, "andi": lambda x, y: x & y, "xori": lambda x, y: x ^ y}.get(m, lambda x, y: x + y)
                v = sx16(imm) & 0xFFFFFFFF if m in ("addiu", "addi") else imm
                regs[rt] = comb(g(rs), ("c", v), fn)
            elif m in ("or", "addu", "and", "xor", "add", "subu", "sub", "nor"):
                fn = {"or": lambda x, y: x | y, "and": lambda x, y: x & y, "xor": lambda x, y: x ^ y,
                      "subu": lambda x, y: x - y, "sub": lambda x, y: x - y,
                      "nor": lambda x, y: ~(x | y)}.get(m, lambda x, y: x + y)
                regs[rd] = comb(g(rs), g(rt), fn)
            elif m in ("sll", "srl", "sra"):
                x = g(rt)
                if x[0] == "c":
                    v = x[1]
                    if m == "sll": v = v << sa
                    elif m == "srl": v = v >> sa
                    else: v = (v - (1 << 32) if v & 0x80000000 else v) >> sa
                    regs[rd] = ("c", v & 0xFFFFFFFF)
                else:
                    regs[rd] = x
            elif m in ("mfc0", "dmfc0"):
                regs[rt] = ("u", {"%s %s" % (m, CP0[d.cp0])})
            elif d.mnem in ("lw", "lb", "lbu", "lh", "lhu", "lwl", "lwr", "ld", "lwu", "ll"):
                regs[rt] = ("u", {"load"})
            else:
                regs[d.dest] = ("u", {"op %s" % m})
        return g_final(regs, reg), branch

    def status_writes(self):
        out = []
        for h in self.hits:
            if h.mnem in ("mtc0", "dmtc0") and h.cp0 == 12:
                rt = (h.w >> 16) & 31
                (kind, val), br = self.trace_reg(h.addr, rt)
                out.append((h, rt, kind, val, br))
        return out

    def prid_disasm(self, h, n=12):
        lines = []
        for i in range(n + 1):
            a = h.addr + 4 * i
            d = self.insn(a)
            if d is None:
                break
            lines.append("%08x: %08x  %s" % (a, d.w, d.text() if d.mnem != ".word" else ".word 0x%08x" % d.w))
        return lines

    # ---- exception vector references
    def vector_refs(self):
        res = []
        for sec in self.img.code_sections():
            n = len(sec.data) // 4
            words = struct.unpack("<%dI" % n, sec.data[: n * 4])
            for i, w in enumerate(words):
                if w >> 26 != 15 or (w & 0xFFFF) not in HI_SET:
                    continue
                reg = (w >> 16) & 31
                hi = HI_SET[w & 0xFFFF]
                a0 = sec.va + 4 * i
                f = self.fm.find(a0)
                uses = []
                stepped = False
                for j in range(i + 1, min(i + 17, n)):
                    x = words[j]
                    op = x >> 26
                    rs, rt = (x >> 21) & 31, (x >> 16) & 31
                    off = sx16(x & 0xFFFF)
                    if rs == reg and op in (13, 9, 8, 25) and off in VEC_OFFS and off != 0:
                        uses.append(("%s+%s" % (hi, VEC_OFFS[off]), "imm", sec.va + 4 * j))
                    elif rs == reg and op >= 32 and op != 47 and op != 51 and off in VEC_OFFS:
                        uses.append(("%s+%s" % (hi, VEC_OFFS[off]), "mem", sec.va + 4 * j))
                    if op == 9 and rs == reg and rt == reg and (x & 0xFFFF) == 4:
                        stepped = True
                    elif stepped and rs == reg and 32 <= op < 64 and off == -4 and op != 47 and op != 51:
                        uses.append(("%s+0" % hi, "copy-loop", sec.va + 4 * j))
                        break
                    if x >> 26 == 15 and rt == reg:
                        break
                    dd = decode(x, 0)
                    if dd.dest == reg and not (op in (13, 9, 8, 25) and rs == reg):
                        break
                if uses:
                    res.append((a0, f[2] if f else self.fm.near(a0), bool(f), uses))
        return res

    def symbols_appendix(self):
        out = []
        seen = set()
        for s in self.img.syms:
            if s.name.startswith(".") or s.sect <= 0 or not SYM_RE.search(s.name):
                continue
            if (s.name, s.addr) in seen:
                continue
            seen.add((s.name, s.addr))
            sec = self.img.secnum.get(s.sect)
            out.append((s.addr, s.name, sec.name if sec else "?", "func" if s.is_func else "data/label", "ext" if s.sclass == 2 else "static"))
        out.sort()
        return out


def g_final(regs, reg):
    v = regs.get(reg, ("u", {"live-in %s" % R[reg]}))
    return v
