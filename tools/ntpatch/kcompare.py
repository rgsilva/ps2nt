#!/usr/bin/env python3
"""Compares two NTOSKRNL.EXE builds: CP0 site scans, functions, strings, version resource.

  kcompare.py scan  [--ref-exe E --ref-dbg D] --exe NEW --dbg NEWDBG [--data NEW.patches]
  kcompare.py funcs [...] [--top N]
  kcompare.py func  [...] NAME [NAME ...]
  kcompare.py strings [...]

Defaults for the reference: nt/wks/NTOSKRNL.EXE + nt/wks/NTOSKRNL.DBG (Workstation CD).
scan: for each build, the site lists that made the patch groups: Cause moves (group D must cover
  all except KiGeneralException/KiInvalidUserAddress), CP0 17/18/19 moves (B, C), PSR constants
  (lui 0x2000/0xa000-class + ori with EXL: group A), EntryLo writers (E), dmfc0/dmtc0, FCR31 moves
  (F), and Status writes that clear IE with no nop after them. Sites are named symbol+offset;
  the lists of the two builds are compared by that name.
funcs: function sizes (.pdata ranges named by the .DBG): added, removed, changed size; and the
  number of same-size functions whose words differ (relocated fields and gp offsets compared by
  symbol).
func: one function, word by word (relocated fields cleared, gp-relative words by data symbol).
strings: ASCII and UTF-16 strings (>= 6 chars) outside .text/.pdata/.reloc (INIT included: the
  Workstation build keeps some strings there) that exist in one build only.
"""
import argparse, os, re, sys, collections

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import kbuild  # noqa: E402
from kbuild import R, text  # noqa: E402

ROOT = kbuild.ROOT
EXCLUDED_D = ("KiGeneralException", "KiInvalidUserAddress")


def scans(b, dset=None):
    out = collections.OrderedDict()
    c0 = kbuild.scan_cop0(b)
    out["cause"] = [(p, "%s %s,Cause" % (k, R[rt])) for p, k, rt, rd in c0 if rd == 13]
    out["cp0-17-18-19"] = [(p, "%s %s,%s" % (k, R[rt], kbuild.mipsdec.CP0[rd])) for p, k, rt, rd in c0
                           if rd in (17, 18, 19)]
    out["entrylo"] = [(p, "%s %s,%s" % (k, R[rt], kbuild.mipsdec.CP0[rd])) for p, k, rt, rd in c0
                      if rd in (2, 3) and k in ("mtc0", "dmtc0")]
    out["dmfc0-dmtc0"] = [(p, "%s %s,%s" % (k, R[rt], kbuild.mipsdec.CP0[rd])) for p, k, rt, rd in c0
                          if k in ("dmfc0", "dmtc0")]
    psr = []
    for p, w in b.code_words():
        if w >> 26 != 15:
            continue
        hi = w & 0xFFFF
        if hi & 0x2000 == 0 or (hi >> 12) not in (2, 3, 0xA, 0xB) or hi & 0x0FFE:
            continue
        rt = (w >> 16) & 31
        for k in (1, 2, 3):
            x = b.word(p + 4 * k)
            if x >> 26 == 13 and ((x >> 21) & 31) == rt:
                v = (hi << 16) | (x & 0xFFFF)
                if v & 2:  # EXL: a PSR image for eret
                    psr.append((p, "lui %s,0x%04x ; ori -> 0x%08x" % (R[rt], hi, v)))
                break
    out["psr-constants"] = psr
    out["fcr31"] = [(p, "%s %s,$31" % (k, R[rt])) for p, k, rt in kbuild.scan_fcr31(b)]
    dis = kbuild.scan_disable_sites(b)
    out["disable-ie-no-nop"] = [(p, "mtc0 Status (IE=0), next: " + " ; ".join(text(w) for w in nx))
                                for p, n, nx in dis if n == 0]
    out["_disable_counts"] = collections.Counter(n for p, n, nx in dis)
    out["_status_writes"] = sum(1 for p, k, rt, rd in c0 if rd == 12 and k == "mtc0")
    return out


def cmd_scan(a, r, t):
    sr, st = scans(r), scans(t)
    print("# reference %s, new %s" % (a.ref_exe, a.exe))
    print("Status writes: %d / %d; IE-clearing writes by nops after them: %s / %s" % (
        sr["_status_writes"], st["_status_writes"], dict(sr["_disable_counts"]), dict(st["_disable_counts"])))
    for key in sr:
        if key.startswith("_"):
            continue
        A = collections.Counter(r.where(p) + " | " + d for p, d in sr[key])
        B = collections.Counter(t.where(p) + " | " + d for p, d in st[key])
        print("\n## %s: %d sites (reference), %d sites (new)" % (key, len(sr[key]), len(st[key])))
        for p, d in st[key]:
            print("  new %08x  %-40s %s" % (p, t.where(p), d))
        onlyr = A - B
        onlyt = B - A
        if not onlyr and not onlyt:
            print("  same list by symbol+offset in both builds")
        for x in sorted(onlyr):
            print("  ONLY IN REFERENCE: %s" % x)
        for x in sorted(onlyt):
            print("  ONLY IN NEW: %s" % x)
    if a.data:
        import kcatalog
        img, rows = kcatalog.load_data(a.data)
        dset = {x["va"] for x in rows if x["grp"] == "D"}
        miss = [p for p, d in st["cause"] if p not in dset and not t.where(p).startswith(EXCLUDED_D)]
        print("\ngroup D coverage in %s: %d Cause moves, %d in group D, %d excluded (%s), %d not covered" % (
            os.path.basename(a.data), len(st["cause"]), len(dset),
            sum(1 for p, d in st["cause"] if t.where(p).startswith(EXCLUDED_D)), "/".join(EXCLUDED_D), len(miss)))
        for p in miss:
            print("  NOT COVERED %08x %s" % (p, t.where(p)))


def func_table(b):
    out = {}
    for start, end, src in b.fm.ranges:
        name = b.where(start)
        if "+0x" in name or name.startswith("sub_"):
            continue
        out.setdefault(name, (start, end))
    return out


def same_code(r, t, ra, ta, n):
    for k in range(0, n, 4):
        if r.norm_gp(ra + k) != t.norm_gp(ta + k):
            return False
    return True


def cmd_funcs(a, r, t):
    fr, ft = func_table(r), func_table(t)
    added = sorted(set(ft) - set(fr))
    removed = sorted(set(fr) - set(ft))
    changed, same, differ = [], 0, []
    for n in sorted(set(fr) & set(ft)):
        (rb, re_), (tb, te) = fr[n], ft[n]
        if re_ - rb != te - tb:
            changed.append((n, re_ - rb, te - tb))
        else:
            if same_code(r, t, rb, tb, re_ - rb):
                same += 1
            else:
                differ.append(n)
    tr = sum(e - b for b, e in fr.values())
    tt = sum(e - b for b, e in ft.values())
    print("functions: reference %d (%d bytes), new %d (%d bytes)" % (len(fr), tr, len(ft), tt))
    print("in both: %d; same size and same code: %d; same size, other code: %d; other size: %d" % (
        len(set(fr) & set(ft)), same, len(differ), len(changed)))
    print("only in the reference (%d): %s" % (len(removed), ", ".join("%s (%d)" % (x, fr[x][1] - fr[x][0]) for x in removed)))
    print("only in the new build (%d): %s" % (len(added), ", ".join("%s (%d)" % (x, ft[x][1] - ft[x][0]) for x in added)))
    print("\nother size, by |change| (reference bytes -> new bytes):")
    for n, x, y in sorted(changed, key=lambda c: (-abs(c[2] - c[1]), c[0]))[:a.top]:
        print("  %-44s %6d -> %6d  (%+d)" % (n, x, y, y - x))
    print("\nsame size, other code (%d): %s" % (len(differ), ", ".join(differ[:a.top]) + (" ..." if len(differ) > a.top else "")))
    sizes = collections.Counter()
    for n, x, y in changed:
        sizes[n[:2]] += y - x
    print("\nsize change by name prefix (2 letters, other-size functions only): " +
          ", ".join("%s %+d" % kv for kv in sorted(sizes.items(), key=lambda kv: kv[1])))


def cmd_func(a, r, t):
    for name in a.names:
        ra, ta = min(r.byname[name]), min(t.byname[name])
        rf, tf = r.func(ra), t.func(ta)
        print("%s: reference %08x-%08x (%d), new %08x-%08x (%d)" % (
            name, rf[0], rf[1], rf[1] - rf[0], tf[0], tf[1], tf[1] - tf[0]))
        n = min(rf[1] - rf[0], tf[1] - tf[0])
        diffs = 0
        for k in range(0, n, 4):
            x, y = r.norm(rf[0] + k), t.norm(tf[0] + k)
            if x == y:
                continue
            gx, gy = r.norm_gp(rf[0] + k), t.norm_gp(tf[0] + k)
            tag = "gp, same symbol %s" % gx[1][3:] if gx == gy else "DIFFERENT"
            if gx != gy:
                diffs += 1
            print("  +0x%03x  %08x %-28s | %08x %-28s %s" % (
                k, r.word(rf[0] + k), text(r.word(rf[0] + k)), t.word(tf[0] + k), text(t.word(tf[0] + k)), tag))
        print("  %d words differ after relocation masking and gp symbol compare%s" % (
            diffs, "" if rf[1] - rf[0] == tf[1] - tf[0] else " (lengths differ: compared the first %d bytes)" % n))


def strings_of(b):
    out = set()
    for s in b.pe.sections:
        if s.name in (".reloc", ".pdata", ".text"):
            continue
        for m in re.finditer(rb"[\x20-\x7e]{6,}", s.data):
            if re.search(rb"[A-Za-z]{4}", m.group()):
                out.add(m.group().decode())
        for m in re.finditer(rb"(?:[\x20-\x7e]\x00){6,}", s.data):
            out.add("U:" + m.group().decode("utf-16le"))
    return out


def cmd_strings(a, r, t):
    sr, st = strings_of(r), strings_of(t)
    print("strings only in the reference (%d):" % len(sr - st))
    for x in sorted(sr - st):
        print("  " + x)
    print("strings only in the new build (%d):" % len(st - sr))
    for x in sorted(st - sr):
        print("  " + x)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("cmd", choices=["scan", "funcs", "func", "strings"])
    ap.add_argument("names", nargs="*")
    ap.add_argument("--ref-exe", default=os.path.join(ROOT, "nt/wks/NTOSKRNL.EXE"))
    ap.add_argument("--ref-dbg", default=os.path.join(ROOT, "nt/wks/NTOSKRNL.DBG"))
    ap.add_argument("--exe", required=True)
    ap.add_argument("--dbg", required=True)
    ap.add_argument("--data")
    ap.add_argument("--top", type=int, default=30)
    a = ap.parse_intermixed_args()
    r = kbuild.Build(a.ref_exe, a.ref_dbg)
    t = kbuild.Build(a.exe, a.dbg)
    {"scan": cmd_scan, "funcs": cmd_funcs, "func": cmd_func, "strings": cmd_strings}[a.cmd](a, r, t)


if __name__ == "__main__":
    main()
