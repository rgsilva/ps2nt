#!/usr/bin/env python3
"""Disassemble named functions of an NT MIPS image with symbol names.

Usage:
  ntdis.py [-i IMAGE] [-d DBG] NAME|0xADDR [...]   one function each (symbol to next code symbol)
  ntdis.py ... -n COUNT 0xADDR                      COUNT words from ADDR
  ntdis.py ... --range 0xBEGIN 0xEND                a fixed range
  ntdis.py ... --syms PATTERN                       list symbols whose name contains PATTERN
  ntdis.py ... --xref NAME|0xADDR                   list jal / j / lui+lo references to a symbol
Defaults: nt/wks/NTOSKRNL.EXE with nt/wks/NTOSKRNL.DBG.
The disassembly comes from the ps2dev objdump (mips:4000) run in Docker; the output of each
section is cached in $NTDIS_CACHE (default $TMPDIR/ntdis-cache).
Annotations: call/branch targets with symbol names, lui/addiu/load/store pairs with the data symbol,
"R" when the word has a base relocation (the loader changes it), CP0 register names.
"""
import os, re, sys, struct, bisect, subprocess, hashlib, argparse, tempfile

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools", "ntscan"))
from image import Image  # noqa: E402

CP0 = ["Index", "Random", "EntryLo0", "EntryLo1", "Context", "PageMask", "Wired", "Reg7",
       "BadVAddr", "Count", "EntryHi", "Compare", "Status", "Cause", "EPC", "PRId",
       "Config", "LLAddr", "WatchLo", "WatchHi", "XContext", "Reg21", "Reg22", "Reg23",
       "Reg24", "Reg25", "ECC", "CacheErr", "TagLo", "TagHi", "ErrorEPC", "Reg31"]
LINE = re.compile(r"^\s*([0-9a-f]+):\t([0-9a-f]{8})\s+\t(\S+)(?:\s+(.*))?$")
REGS = "zero at v0 v1 a0 a1 a2 a3 t0 t1 t2 t3 t4 t5 t6 t7 s0 s1 s2 s3 s4 s5 s6 s7 t8 t9 k0 k1 gp sp s8 ra".split()
RELOC_TYPES = {0: "ABS", 1: "HIGH", 2: "LOW", 3: "HIGHLOW", 4: "HIGHADJ", 5: "JMPADDR"}


class Dis:
    def __init__(self, path, dbg):
        self.img = Image(path, dbg)
        self.syms = {}
        for s in self.img.syms:
            if s.sect <= 0 or s.name.startswith(".") or s.name.startswith("$"):
                continue
            if s.name.startswith("__F") or s.name.startswith("___S"):
                continue
            old = self.syms.get(s.addr)
            if old is None or (s.sclass == 2 and not old[1]) or (s.is_func and not old[2]):
                self.syms[s.addr] = (s.name, s.sclass == 2, s.is_func)
        self.addrs = sorted(self.syms)
        self.byname = {}
        for a, (n, _, _) in self.syms.items():
            self.byname.setdefault(n, a)
        self.code_addrs = sorted(a for a in self.addrs if self.img.is_code_addr(a))
        self.relocs = self._relocs()
        self.gp = None
        for s in self.img.syms:
            if s.name == "_gp" and s.sect < 0:
                self.gp = self.img.base + s.addr
        self.cache = {}

    def _relocs(self):
        img = self.img
        d = img.raw
        if img.kind != "pe":
            return {}
        o = struct.unpack_from("<I", d, 0x3C)[0] + 4 + 20
        rva, size = struct.unpack_from("<II", d, o + 96 + 5 * 8)
        va = img.base + rva
        sec = [s for s in img.sections if s.va <= va < s.end]
        if not sec:
            return {}
        s = sec[0]
        p = va - s.va
        end = p + size
        out = {}
        while p < end:
            page, bs = struct.unpack_from("<II", s.data, p)
            if bs == 0:
                break
            k = 8
            while k < bs:
                e = struct.unpack_from("<H", s.data, p + k)[0]
                k += 2
                t, off = e >> 12, e & 0xFFF
                if t == 0:
                    continue
                out[img.base + page + off] = RELOC_TYPES.get(t, str(t))
                if t == 4:
                    k += 2
            p += bs
        return out

    def name(self, a, exact=False):
        if a in self.syms:
            return self.syms[a][0]
        if exact:
            return None
        i = bisect.bisect_right(self.addrs, a) - 1
        if i >= 0 and a - self.addrs[i] < 0x4000:
            return "%s+0x%x" % (self.syms[self.addrs[i]][0], a - self.addrs[i])
        return None

    def file_offset(self, va):
        d = self.img.raw
        if self.img.kind != "pe":
            return None
        o = struct.unpack_from("<I", d, 0x3C)[0] + 4
        ns = struct.unpack_from("<H", d, o + 2)[0]
        so = struct.unpack_from("<H", d, o + 16)[0]
        sh = o + 20 + so
        for i in range(ns):
            nm, vs, sva, rs, rp = struct.unpack_from("<8sIIII", d, sh + 40 * i)
            sva += self.img.base
            if sva <= va < sva + rs:
                return rp + va - sva
        return None

    def section_of(self, va):
        for s in self.img.code_sections():
            if s.va <= va < s.end:
                return s
        return None

    def objdump_section(self, s):
        if s.name in self.cache:
            return self.cache[s.name]
        cdir = os.environ.get("NTDIS_CACHE", os.path.join(tempfile.gettempdir(), "ntdis-cache"))
        os.makedirs(cdir, exist_ok=True)
        h = hashlib.sha1(s.data).hexdigest()[:16]
        cf = os.path.join(cdir, "%s_%x_%s.txt" % (s.name.strip("."), s.va, h))
        if not os.path.exists(cf):
            tmp = tempfile.mkdtemp(prefix="ntdis_", dir=cdir)
            os.chmod(tmp, 0o777)
            open(os.path.join(tmp, "b.bin"), "wb").write(s.data)
            cmd = ["docker", "run", "--rm", "-v", tmp + ":/w", "ps2dev/ps2dev:v2.0.0",
                   "mips64r5900el-ps2-elf-objdump", "-D", "-z", "-b", "binary", "-m", "mips:4000", "-EL",
                   "-M", "cp0-names=r4000", "--adjust-vma=0x%x" % s.va, "/w/b.bin"]
            out = subprocess.run(cmd, capture_output=True, text=True, check=True).stdout
            open(cf, "w").write(out)
            os.remove(os.path.join(tmp, "b.bin"))
            os.rmdir(tmp)
        res = {}
        for ln in open(cf):
            m = LINE.match(ln.rstrip("\n"))
            if m:
                res[int(m.group(1), 16)] = (int(m.group(2), 16), m.group(3), (m.group(4) or "").strip())
        self.cache[s.name] = res
        return res

    def func_range(self, a):
        for b, e, _ in self.img.pdata:
            if b <= a < e:
                return a, e
        i = bisect.bisect_right(self.code_addrs, a)
        end = self.code_addrs[i] if i < len(self.code_addrs) else self.section_of(a).end
        return a, end

    def resolve(self, x):
        if x.startswith("0x"):
            return int(x, 16)
        if x in self.byname:
            return self.byname[x]
        m = re.match(r"(.+)\+0x([0-9a-f]+)$", x)
        if m and m.group(1) in self.byname:
            return self.byname[m.group(1)] + int(m.group(2), 16)
        raise SystemExit("unknown symbol %s" % x)

    def lines(self, a, end):
        s = self.section_of(a)
        if s is None:
            raise SystemExit("0x%x is not in a code section" % a)
        od = self.objdump_section(s)
        hi = {}
        out = []
        p = a
        while p < end:
            ent = od.get(p)
            if ent is None:
                w = self.img.read32(p)
                ent = (w, ".word", "0x%08x" % w)
            w, mn, ops = ent
            notes = []
            op = w >> 26
            rs, rt = (w >> 21) & 31, (w >> 16) & 31
            imm = w & 0xFFFF
            simm = imm - 0x10000 if imm & 0x8000 else imm
            if p in self.relocs:
                notes.append("R:" + self.relocs[p])
            if op in (2, 3):
                t = (p & 0xF0000000) | ((w & 0x3FFFFFF) << 2)
                n = self.name(t)
                if n:
                    notes.append("-> " + n)
            elif op in (1, 4, 5, 6, 7, 20, 21, 22, 23) or (op in (16, 17, 18) and rs == 8):
                t = p + 4 + (simm << 2)
                n = self.name(t)
                if n:
                    notes.append("-> " + n)
            if op == 15:
                hi[rt] = imm << 16
            elif op in (9, 13, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 46, 49, 53, 55, 57, 61, 63, 48, 56) \
                    and rs in hi:
                v = (hi[rs] | imm) if op == 13 else (hi[rs] + simm) & 0xFFFFFFFF
                n = self.name(v)
                notes.append("=0x%08x%s" % (v, " " + n if n else ""))
                if op in (9, 13):
                    hi.pop(rt, None)
            else:
                # forget a register that gets written by something else
                if op == 0:
                    rd = (w >> 11) & 31
                    hi.pop(rd, None)
                elif op in (8, 10, 11, 12, 14, 24, 25, 32, 33, 34, 35, 36, 37, 38, 39, 55):
                    hi.pop(rt, None)
            if op in (32, 33, 35, 36, 37, 39, 40, 41, 43, 49, 53, 55, 57, 61, 63, 34, 38, 42, 46, 48, 56):
                if rs == 0 and simm < 0:
                    notes.append("PCR+0x%x" % (simm + 0x1000) if simm >= -0x1000 else "abs 0x%08x" % (simm & 0xFFFFFFFF))
                elif rs == 28 and self.gp is not None:
                    v = (self.gp + simm) & 0xFFFFFFFF
                    n = self.name(v)
                    notes.append("gp:0x%08x%s" % (v, " " + n if n else ""))
            if op == 16 and rs in (0, 1, 4, 5):
                notes.append("%s %s %s" % ({0: "mfc0", 1: "dmfc0", 4: "mtc0", 5: "dmtc0"}[rs],
                                           REGS[rt], CP0[(w >> 11) & 31]))
            lab = self.name(p, exact=True)
            if lab:
                out.append("%s:" % lab)
            out.append("  %08x: %08x  %-8s %-28s %s" % (p, w, mn, ops, ("; " + "  ".join(notes)) if notes else ""))
            p += 4
        return out

    def xref(self, t):
        res = []
        for s in self.img.code_sections():
            od = self.objdump_section(s)
            hi = {}
            for p in range(s.va, s.end - 3, 4):
                w = struct.unpack_from("<I", s.data, p - s.va)[0]
                op = w >> 26
                rs, rt = (w >> 21) & 31, (w >> 16) & 31
                imm = w & 0xFFFF
                simm = imm - 0x10000 if imm & 0x8000 else imm
                if op in (2, 3) and ((p & 0xF0000000) | ((w & 0x3FFFFFF) << 2)) == t:
                    res.append((p, "jal" if op == 3 else "j"))
                if op == 15:
                    hi[rt] = imm << 16
                elif rs in hi and op in (9, 13, 32, 33, 35, 36, 37, 40, 41, 43, 55, 63, 49, 57):
                    v = (hi[rs] | imm) if op == 13 else (hi[rs] + simm) & 0xFFFFFFFF
                    if v == t:
                        res.append((p, od.get(p, (0, "?", ""))[1]))
        return res


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("-i", "--image", default=os.path.join(ROOT, "nt/wks/NTOSKRNL.EXE"))
    ap.add_argument("-d", "--dbg", default=None)
    ap.add_argument("-n", type=int, default=0)
    ap.add_argument("--range", nargs=2)
    ap.add_argument("--syms")
    ap.add_argument("--xref")
    ap.add_argument("names", nargs="*")
    a = ap.parse_args()
    dbg = a.dbg
    if dbg is None and a.image.endswith("NTOSKRNL.EXE"):
        dbg = os.path.join(ROOT, "nt/wks/NTOSKRNL.DBG")
    D = Dis(a.image, dbg)
    if a.syms:
        for ad in D.addrs:
            n = D.syms[ad][0]
            if a.syms.lower() in n.lower():
                print("0x%08x %s%s" % (ad, n, " (code)" if D.img.is_code_addr(ad) else ""))
        return
    if a.xref:
        t = D.resolve(a.xref)
        for p, k in D.xref(t):
            print("0x%08x %-6s in %s" % (p, k, D.name(p)))
        return
    if a.range:
        b, e = int(a.range[0], 16), int(a.range[1], 16)
        print("\n".join(D.lines(b, e)))
        return
    for x in a.names:
        b = D.resolve(x)
        e = b + 4 * a.n if a.n else D.func_range(b)[1]
        fo = D.file_offset(b)
        print("; %s 0x%08x-0x%08x (%d bytes) file offset 0x%x" % (x, b, e, e - b, fo if fo is not None else -1))
        print("\n".join(D.lines(b, e)))
        print()


if __name__ == "__main__":
    main()
