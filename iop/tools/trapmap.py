#!/usr/bin/env python3
"""Names the trapping PCs of a firmware log: function, instruction, class.

  trapmap.py LOG [--disk IMG] [--dir DIR ...] [--n N] [--windows | --window T] [--func]

Input: the "STAT| top k|u" lines of the log file (the hottest PCs of each PS2STATS window; the
console's ps2nt-log.txt has them), or, if there are none, the last "STAT| top pc" dump (SIO, @stats).
--windows: one table per window; --window T: only the window whose "STAT| t" time is T seconds;
default: all windows added up. --func: also the totals per function.
--dir: folder with more images (e.g. the files of IExplore.cab), as the ones of the disk image.

Module bases: kernel-mode images from the loader block lines ("ARC: LB module NAME base B size S")
and the image load lines ("NT| load NAME at B"); user-mode DLLs and programs from the PE headers
of the files in \\WINNT\\SYSTEM32 of the disk image (NT 4.0 system DLLs load at their preferred
base). Symbols: the kernel .DBG of the log's build (tools/ntpatch/kcatalog.py), nt/sym/*.dbg (your own files) and
the debug symbols of the CD (nt/x/dbg, extracted on demand).
The last statistics dump of the log is used.
"""
import argparse, os, re, struct, subprocess, sys, tempfile
sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools", "ntdis"))
sys.path.insert(0, os.path.join(ROOT, "tools", "ntscan"))
SYMDIR = os.path.join(ROOT, "nt", "x", "dbg", "SUPPORT", "DEBUG", "MIPS", "SYMBOLS")
sys.path.insert(0, os.path.join(ROOT, "tools", "ntpatch"))
import kcatalog  # noqa: E402
KDBG = {}  # stem -> .DBG of the kernel build of the log


def pe_header(data):
    pe = struct.unpack_from("<I", data, 0x3c)[0]
    if data[pe:pe + 4] != b"PE\0\0":
        return None
    opt = pe + 24
    return struct.unpack_from("<I", data, opt + 28)[0], struct.unpack_from("<I", data, opt + 56)[0]


def disk_modules(img):
    """(base, size, name, path) of the PE files in \\WINNT\\SYSTEM32 of the NT partition"""
    out = []
    f = open(img, "rb")
    mbr = f.read(512)
    parts = []
    for i in range(4):
        e = mbr[446 + 16 * i:462 + 16 * i]
        t, s, n = e[4], struct.unpack_from("<I", e, 8)[0], struct.unpack_from("<I", e, 12)[0]
        if t in (5, 0xf):
            f.seek(s * 512)
            eb = f.read(512)
            for j in range(4):
                e2 = eb[446 + 16 * j:462 + 16 * j]
                if e2[4] in (4, 6, 0xe):
                    parts.append(s + struct.unpack_from("<I", e2, 8)[0])
        elif t in (4, 6, 0xe):
            parts.append(s)
    tmp = tempfile.mkdtemp(prefix="trapmap-")
    for start in parts:
        spec = "%s@@%d" % (img, start * 512)
        r = subprocess.run(["mdir", "-b", "-i", spec, "::/WINNT/SYSTEM32"], capture_output=True, text=True)
        if r.returncode:
            continue
        for p in r.stdout.split():
            name = p.rsplit("/", 1)[-1]
            if not name.lower().endswith((".dll", ".exe", ".cpl", ".drv", ".sys")):
                continue
            dst = os.path.join(tmp, name)
            subprocess.run(["mcopy", "-n", "-o", "-i", spec, p, dst], capture_output=True)
            try:
                d = open(dst, "rb").read(4096)
                h = pe_header(d)
            except (OSError, struct.error):
                h = None
            if h:
                out.append((h[0], h[1], name.lower(), dst))
        break
    return out


_dis = {}


def symbolize(name, path, base, pc):
    """name+offset with the image's symbols if they are found"""
    try:
        from ntdis import Dis
    except ImportError:
        return None
    key = name.lower()
    if key not in _dis:
        dbg = None
        stem = os.path.splitext(key)[0]
        for cand in ([KDBG[stem]] if stem in KDBG else []) + [os.path.join(ROOT, "nt", "sym", stem + ".dbg"), os.path.join(ROOT, "nt", "sym", stem.upper() + ".DBG"),
                     os.path.join(ROOT, "nt", "sym", "sys", stem + ".dbg")]:
            if os.path.exists(cand):
                dbg = cand
                break
        if dbg is None and os.path.isdir(SYMDIR):
            for sub in os.listdir(SYMDIR):
                for ext in (".DB_", ".DBG"):
                    c = os.path.join(SYMDIR, sub, stem.upper() + ext)
                    if os.path.exists(c):
                        if ext == ".DBG":
                            dbg = c
                        else:
                            outd = tempfile.mkdtemp(prefix="trapmap-dbg-")
                            subprocess.run(["cabextract", "-q", "-d", outd, c], capture_output=True)
                            fs = os.listdir(outd)
                            dbg = os.path.join(outd, fs[0]) if fs else None
                        break
                if dbg:
                    break
        try:
            _dis[key] = Dis(path, dbg) if path and dbg else None
        except Exception:  # noqa: BLE001
            _dis[key] = None
    d = _dis[key]
    if not d:
        return None
    return d.name(d.img.base + (pc - base))


def insn_class(w):
    """the r59emu statistics class of an instruction word (emu/r59emu.c stat_class)"""
    op, fmt, fn = w >> 26, (w >> 21) & 31, w & 63
    if op in (0x30, 0x34, 0x38, 0x3c):
        return "llsc"
    if op == 0:
        return "muldiv"
    if op in (0x35, 0x3d):
        return "ldsd"
    if op in (0x31, 0x39):
        return "single"
    if op != 0x11:
        return "other"
    if fmt in (1, 5):
        return "dmove"
    if fmt == 8:
        return "bc1"
    if fmt < 16:
        return "single"
    if 0x0c <= fn <= 0x0f or 0x20 <= fn <= 0x25:
        return "cvt"
    if fmt == 17:
        return "darith" if fn <= 3 else "cmp" if fn >= 0x30 else "dother" if fn <= 7 else "cvt"
    return "single" if fmt in (16, 20) else "cvt"


FPNAME = {0: "add", 1: "sub", 2: "mul", 3: "div", 4: "sqrt", 5: "abs", 6: "mov", 7: "neg", 8: "round.l", 9: "trunc.l",
          10: "ceil.l", 11: "floor.l", 12: "round.w", 13: "trunc.w", 14: "ceil.w", 15: "floor.w", 32: "cvt.s",
          33: "cvt.d", 36: "cvt.w", 37: "cvt.l"}
CONDS = "f un eq ueq olt ult ole ule sf ngle seq ngl lt nge le ngt".split()


def insn_text(w):
    r = "zero at v0 v1 a0 a1 a2 a3 t0 t1 t2 t3 t4 t5 t6 t7 s0 s1 s2 s3 s4 s5 s6 s7 t8 t9 k0 k1 gp sp s8 ra".split()
    op, rs, rt, rd, fd, fn = w >> 26, (w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31, (w >> 6) & 31, w & 63
    imm = (w & 0xffff) - ((w & 0x8000) << 1)
    mem = {0x30: "ll", 0x34: "lld", 0x38: "sc", 0x3c: "scd", 0x35: "ldc1", 0x3d: "sdc1", 0x31: "lwc1", 0x39: "swc1"}
    if op in mem:
        return "%s %s,%d(%s)" % (mem[op], ("$f%d" % rt) if op & 1 else r[rt], imm, r[rs])
    if op == 0 and 0x1c <= fn <= 0x1f:
        return "%s %s,%s" % (("dmult", "dmultu", "ddiv", "ddivu")[fn - 0x1c], r[rs], r[rt])
    if op == 0x11:
        if rs in (0, 1, 2, 4, 5, 6):
            return "%s %s,$f%d" % (("mfc1", "dmfc1", "cfc1", "", "mtc1", "dmtc1", "ctc1")[rs], r[rt], rd)
        fmt = {16: "s", 17: "d", 20: "w", 21: "l"}.get(rs, "?")
        if fn >= 48:
            return "c.%s.%s $f%d,$f%d" % (CONDS[fn & 15], fmt, rd, rt)
        n = FPNAME.get(fn, "fn%d" % fn) + "." + fmt
        return "%s $f%d,$f%d%s" % (n, fd, rd, ",$f%d" % rt if fn < 4 else "")
    return "%08x" % w


def dir_modules(d):
    out = []
    for name in sorted(os.listdir(d)):
        p = os.path.join(d, name)
        try:
            h = pe_header(open(p, "rb").read(4096)) if os.path.isfile(p) else None
        except (OSError, struct.error):
            h = None
        if h:
            out.append((h[0], h[1], name.lower(), p))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("log")
    ap.add_argument("--disk", default=None)
    ap.add_argument("--dir", action="append", default=[])
    ap.add_argument("--n", type=int, default=16)
    ap.add_argument("--windows", action="store_true")
    ap.add_argument("--window", type=float, default=None)
    ap.add_argument("--func", action="store_true")
    a = ap.parse_args()
    mods, tops, wins, t = [], [], [], 0.0
    lines = [re.sub(r"^\[\s*[\d.]+\]\s*", "", ln.rstrip("\n\r"))
             for ln in open(a.log, errors="replace").read().splitlines()]
    kb = kcatalog.from_log(lines)
    KDBG["ntoskrnl"] = kcatalog.from_iso(kb, "dbg")
    kpaths = {"ntoskrnl.exe": kcatalog.stock_file(kb),
              "hal.dll": os.path.join(ROOT, "hal", "build", "halps2.dll")}
    print("kernel: %s CD build (%s)" % (kb["medium"], kb["key"]))
    for ln in lines:
        if re.match(r"ARC: LB module ntoskrnl", ln):
            mods = []  # a new boot: the module list of the last one counts
        m = re.match(r"ARC: LB module (\S+)\s+base ([0-9a-f]+) entry [0-9a-f]+ size ([0-9a-f]+)", ln)
        if m:
            mods.append((int(m.group(2), 16), int(m.group(3), 16), m.group(1), kpaths.get(m.group(1).lower())))
        m = re.match(r"NT\| load\s+(\(user\))?(\S+) at ([0-9a-f]+) size ([0-9a-f]+)", ln)
        if m:
            mods.append((int(m.group(3), 16), int(m.group(4), 16), m.group(2).rsplit("/", 1)[-1], None))
        if ln.startswith("STAT| totals"):
            tops = []
        m = re.match(r"STAT\| top pc\s+\d+: ([0-9a-f]+)\s+(\d+)(?:\s+([0-9a-f]{8}))?", ln)
        if m:
            tops.append((int(m.group(1), 16), int(m.group(3) or "0", 16), int(m.group(2))))
        m = re.match(r"STAT\| t ([\d.]+) s", ln)
        if m and (not wins or wins[-1][0] != float(m.group(1))):
            wins.append((float(m.group(1)), {}, {}))
        m = re.match(r"STAT\| top ([ku]) (\d+):(.*)", ln)
        if m and wins:  # the same line can be there twice (SIO and IOP log)
            wins[-1][2][m.group(1)] = int(m.group(2))
            for pc, w, n in re.findall(r"([0-9a-f]{8})/([0-9a-f]{8}) (\d+)", m.group(3)):
                wins[-1][1][(int(pc, 16), int(w, 16))] = int(n)
    wins = [w for w in wins if w[1]]
    if not any(b == 0x80010000 for b, _, _, _ in mods):  # logs without module lines: the loader's fixed addresses
        mods += [(0x80010000, kb.get("loaded", 0x122000), "ntoskrnl.exe", kpaths["ntoskrnl.exe"]),
                 (0x80002000, 0x7000, "hal.dll", kpaths["hal.dll"]), (0xde000000, 0x1e0080, "win32k.sys", None)]
    dm = disk_modules(a.disk) if a.disk else []
    for d in a.dir:
        dm += dir_modules(d)
    paths = {name: path for _, _, name, path in dm}
    mods = [(b, sz, n, p or paths.get(n.lower())) for b, sz, n, p in mods] + dm

    def where(pc):
        best = None
        for base, size, name, path in mods:
            if base <= pc < base + size and (best is None or base > best[0]):
                best = (base, size, name, path)
        if not best and 0x81f00000 <= pc < 0x82000000:
            return "firmware (its copy of NT's general exception handler)", "firmware!nt_genexc"
        if not best:
            return "?", "?"
        sym = symbolize(best[2], best[3], best[0], pc)
        fn = best[2] + ("!" + sym.split("+")[0].strip() if sym else "")
        return "%s+0x%x%s" % (best[2], pc - best[0], " (%s)" % sym if sym else ""), fn

    def table(title, rows, total):
        rows = sorted(rows, key=lambda r: -r[2])
        print("%s: %u traps, %u in the list" % (title, total, sum(r[2] for r in rows)))
        for pc, w, n in rows[:a.n]:
            print("  %s %08x %9u %5.1f%%  %-6s %-24s %s" % ("u" if pc < 0x80000000 else "k", pc, n, 100.0 * n / max(total, 1),
                                                          insn_class(w) if w else "-", insn_text(w) if w else "-", where(pc)[0]))
        if a.func:
            f = {}
            for pc, w, n in rows:
                k = where(pc)[1]
                f[k] = f.get(k, 0) + n
            for k, n in sorted(f.items(), key=lambda x: -x[1])[:a.n]:
                print("  %9u %5.1f%%  %s" % (n, 100.0 * n / max(total, 1), k))

    if not wins:
        table("last dump", tops, sum(n for _, _, n in tops))
        return
    if a.window is not None:
        wins = [w for w in wins if abs(w[0] - a.window) < 0.5]
    if a.windows or a.window is not None:
        for t, d, tot in wins:
            table("window ending at %.0f s" % t, [(pc, w, n) for (pc, w), n in d.items()], sum(tot.values()))
        return
    acc = {}
    for _, d, _ in wins:
        for k, n in d.items():
            acc[k] = acc.get(k, 0) + n
    table("%d windows" % len(wins), [(pc, w, n) for (pc, w), n in acc.items()], sum(sum(x[2].values()) for x in wins))


if __name__ == "__main__":
    main()
