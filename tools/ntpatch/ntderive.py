#!/usr/bin/env python3
"""Derives the patch data file for a new NTOSKRNL.EXE build from the reference build.

  ntderive.py [--ref-exe E --ref-dbg D --ref-data P] --exe NEW.EXE --dbg NEW.DBG
              [--manual FILE] [-o OUT] [--window N]

Defaults for the reference: nt/wks/NTOSKRNL.EXE, nt/wks/NTOSKRNL.DBG, ntoskrnl-0013fb59.patches
(Workstation CD).
Default output: tools/ntpatch/ntoskrnl-<checksum>.patches (checksum of the new stock file).
Default manual file: tools/ntpatch/ntoskrnl-<checksum>.manual, if it exists.

For each reference word:
1. anchor = the nearest code symbol at or before the site in the reference (its .DBG), offset kept;
   the same symbol name is looked up in the new .DBG.
2. the window of N words before and after the site (clipped to the reference function, .pdata)
   is compared word by word with the new build at anchor+offset. A word is compared with its
   relocated field cleared (HIGH/LOW/HIGHADJ: low 16 bits, JMPADDR: low 26 bits, HIGHLOW: all) and
   the relocation type must be the same. All other bits (opcode, registers, immediates, branch
   offsets, gp offsets) must be equal. If the window does not match at the same offset, the whole
   new function is searched; exactly one hit is accepted ("shifted").
3. the old word must have the kind of its group, and the new word is computed again from the new
   build (rules below); the rule is first checked against the reference row.
Sites that do not match are REFUSED and listed. A manual file can resolve them after hand analysis:
  map REFVA NEWVA ; reason        (the same rule computes the new word; the old word is checked;
                                   the window must match with gp-relative words compared by the
                                   data symbol they name in each .DBG)
  new GROUP NEWVA ; reason        (a site that exists only in the new build)
Rules per group (docs/kernel-patches.md):
  A  lui rt,imm (imm bit 0 clear)      -> lui rt,imm|1           (Status.EIE in a PSR constant)
  B  mtc0 rt,WatchLo/WatchHi           -> nop
  C  mtc0/mfc0 rt,LLAddr               -> sw/lw rt,-4(zero)      (PCR+0xffc)
  D  mfc0 rt,Cause / mtc0 rt,Cause     -> lw rt,-8(zero) / teq zero,zero,0x3c0+rt
  E  nop before mtc0 rX,EntryLoN       -> sll/srl rX,rX,2 (rX as in the reference; checked that rX
                                          is the register written to EntryLo next, and not written
                                          in between)
  F  cfc1/ctc1 rt,$31                  -> lw/sw rt,-12(zero)     (PCR+0xff4)
  G1 ori rt,rs,0x180                   -> ori rt,rs,0x800
  G2 mfc0 rt,Cause                     -> lw rt,-16(zero)        (PCR+0xff0)
  G3 addiu (LOW reloc of KiTbMissStartAddress3.x) -> low half of KiTbMiss (new build symbols)
  G4 KiTbMiss rewrite                  -> same position-independent words (old words must match)
Exit status 1 when any site stays refused (the output is still written, without those sites).
"""
import argparse, os, struct, sys

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import kbuild  # noqa: E402
from kbuild import R, lw0, sw0, teq_code, sll, srl, text, is_cop0_move, is_fcr31_move  # noqa: E402
import kcatalog  # noqa: E402

ROOT = kbuild.ROOT
EXCLUDED_D = ("KiGeneralException", "KiInvalidUserAddress")


class Refuse(Exception):
    pass


# ---- per-group rules -------------------------------------------------------

def rule(b, grp, va, old, refrow):
    """New word for `old` at va in build b, by the rule of the group. refrow: the reference row
    (used for E: register; G: which sub-kind). Raises Refuse."""
    m = is_cop0_move(old)
    if grp == "A":
        if old >> 26 != 15 or old & 1:
            raise Refuse("A: old word %08x is not `lui rt,imm` with imm bit 0 clear" % old)
        return old | 1
    if grp == "B":
        if not m or m[0] != "mtc0" or m[2] not in (18, 19):
            raise Refuse("B: old word %08x is not mtc0 to WatchLo/WatchHi" % old)
        return 0
    if grp == "C":
        if not m or m[2] != 17 or m[0] not in ("mtc0", "mfc0"):
            raise Refuse("C: old word %08x is not mtc0/mfc0 LLAddr" % old)
        return sw0(m[1], -4) if m[0] == "mtc0" else lw0(m[1], -4)
    if grp == "D":
        if not m or m[2] != 13 or m[0] not in ("mtc0", "mfc0"):
            raise Refuse("D: old word %08x is not mtc0/mfc0 Cause" % old)
        return teq_code(0x3C0 | m[1]) if m[0] == "mtc0" else lw0(m[1], -8)
    if grp == "E":
        if old != 0:
            raise Refuse("E: old word %08x is not a nop" % old)
        rn = refrow["new"]
        rx = (rn >> 16) & 31
        if rn not in (sll(rx, rx, 2), srl(rx, rx, 2)):
            raise Refuse("E: reference new word %08x is not sll/srl rX,rX,2" % rn)
        # the next mtc0 EntryLo0/1 within 16 words must take rX; rX not written before it
        for k in range(1, 17):
            w = b.word(va + 4 * k)
            mm = is_cop0_move(w)
            if mm and mm[0] == "mtc0" and mm[2] in (2, 3):
                if mm[1] != rx:
                    continue
                return rn
            if kbuild.writes_reg(w) == rx or kbuild.is_branch(w):
                break
        raise Refuse("E: no `mtc0 %s,EntryLo` after the site without a write to %s or a branch" % (R[rx], R[rx]))
    if grp == "F":
        f = is_fcr31_move(old)
        if not f:
            raise Refuse("F: old word %08x is not cfc1/ctc1 $31" % old)
        return lw0(f[1], -12) if f[0] == "cfc1" else sw0(f[1], -12)
    if grp == "G":
        rn, ro = refrow["new"], refrow["old"]
        if ro >> 26 == 13 and (ro & 0xFFFF) == 0x180:                      # G1
            if old >> 26 != 13 or old & 0xFFFF != 0x180:
                raise Refuse("G1: old word %08x is not ori rt,rs,0x180" % old)
            return (old & 0xFFFF0000) | 0x800
        if is_cop0_move(ro) and is_cop0_move(ro)[2] == 13:               # G2
            if not m or m[0] != "mfc0" or m[2] != 13:
                raise Refuse("G2: old word %08x is not mfc0 rt,Cause" % old)
            return lw0(m[1], -16)
        if "RELOC" in refrow["note"]:                                       # G3
            r = b.rel.get(va)
            if not r or r[0] != 2 or old >> 26 != 9:
                raise Refuse("G3: old word %08x is not an addiu with a LOW relocation" % old)
            a3 = min(b.byname.get("KiTbMissStartAddress3.x", [0]))
            a0 = min(b.byname.get("KiTbMiss", [0]))
            if old & 0xFFFF != a3 & 0xFFFF:
                raise Refuse("G3: low half %04x is not KiTbMissStartAddress3.x %08x" % (old & 0xFFFF, a3))
            if ((a0 + 0x8000) >> 16) != ((a3 + 0x8000) >> 16):
                raise Refuse("G3: KiTbMiss and KiTbMissStartAddress3.x have different high halves")
            return (old & 0xFFFF0000) | (a0 & 0xFFFF)
        return rn                                                          # G4: fixed code
    raise Refuse("unknown group %s" % grp)


# ---- matching --------------------------------------------------------------

def window(b, va, n, lim):
    lo, hi = lim
    out = []
    for k in range(-n, n + 1):
        p = va + 4 * k
        if lo <= p < hi:
            out.append((k, b.norm(p)))
    return out


def match_at(t, tva, win, lim, gp=False):
    lo, hi = lim
    for k, nw in win:
        p = tva + 4 * k
        if not (lo <= p < hi) or (t.norm_gp(p) if gp else t.norm(p)) != nw:
            return False
    return True


def check_manual(r, t, rva, tva, n):
    """A manual map must still match with gp-relative words compared by their data symbol."""
    rf = r.func(rva)
    tf = t.func(tva)
    if rf is None or tf is None:
        raise Refuse("manual map: site not in a function")
    win = [(k, r.norm_gp(rva + 4 * k)) for k in range(-n, n + 1) if rf[0] <= rva + 4 * k < rf[1]]
    if not match_at(t, tva, win, tf[:2], gp=True):
        raise Refuse("manual map %08x: window does not match even with gp symbols compared" % tva)
    gpw = sum(1 for k, nw in win if isinstance(nw[1], str))
    return "%d words, %d gp-relative compared by symbol" % (len(win), gpw)


def first_diff(r, t, rva, tva, win):
    for k, nw in win:
        p = tva + 4 * k
        tw = t.norm(p)
        if tw != nw:
            return "word %+d: ref %08x %-28s new %08x %s" % (
                k, r.word(rva + 4 * k), text(r.word(rva + 4 * k), rva + 4 * k), t.word(p) or 0,
                text(t.word(p) or 0, p))
    return ""


def locate(r, t, row, n):
    """Returns (newva, how) or raises Refuse."""
    rva = row["va"]
    aname, aaddr = r.label_before(rva)
    if aname is None:
        raise Refuse("no reference symbol before the site")
    off = rva - aaddr
    rf = r.func(rva) or (rva - 4 * n, rva + 4 * n + 4, "?")
    win = window(r, rva, n, rf[:2])
    cands = sorted(t.byname.get(aname, ()))
    if not cands:
        raise Refuse("symbol %s is not in the new .DBG" % aname)
    diffs = []
    for ta in cands:
        tva = ta + off
        tf = t.func(tva)
        if tf is None:
            diffs.append("%s+0x%x: not in a function" % (aname, off))
            continue
        if match_at(t, tva, win, tf[:2]):
            return tva, "exact", aname, off
        diffs.append("%s+0x%x in the new build: %s" % (aname, off, first_diff(r, t, rva, tva, win)))
    # search the new function(s) of the anchor
    hits = []
    for ta in cands:
        tf = t.func(ta)
        if tf is None:
            continue
        for p in range(tf[0], tf[1], 4):
            if match_at(t, p, win, tf[:2]):
                hits.append(p)
    hits = sorted(set(hits))
    if len(hits) == 1:
        return hits[0], "shifted %+d" % (hits[0] - (cands[0] + off)), aname, off
    if len(hits) > 1:
        raise Refuse("window matches %d times in the new function: %s" % (
            len(hits), ", ".join("%08x" % h for h in hits)))
    raise Refuse("window (%d words) does not match; %s" % (len(win), "; ".join(diffs)))


def load_manual(path):
    maps, news = {}, []
    if not path or not os.path.exists(path):
        return maps, news
    for n, line in enumerate(open(path), 1):
        s = line.split("#", 1)[0].rstrip()
        if not s.strip():
            continue
        body, _, why = s.partition(";")
        w = body.split()
        if w[0] == "map" and len(w) == 3:
            maps[int(w[1], 16)] = (int(w[2], 16), why.strip())
        elif w[0] == "new" and len(w) == 4:
            news.append((w[1], int(w[2], 16), w[3], why.strip()))
        else:
            sys.exit("ntderive: %s:%d: bad line" % (path, n))
    return maps, news


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--ref-exe", default=os.path.join(ROOT, "nt/wks/NTOSKRNL.EXE"))
    ap.add_argument("--ref-dbg", default=os.path.join(ROOT, "nt/wks/NTOSKRNL.DBG"))
    ap.add_argument("--ref-data", default=os.path.join(HERE, "ntoskrnl-0013fb59.patches"))
    ap.add_argument("--exe", required=True)
    ap.add_argument("--dbg", required=True)
    ap.add_argument("--manual")
    ap.add_argument("-o", dest="out")
    ap.add_argument("--window", type=int, default=6)
    a = ap.parse_args()

    r = kbuild.Build(a.ref_exe, a.ref_dbg)
    t = kbuild.Build(a.exe, a.dbg)
    img, rows = kcatalog.load_data(a.ref_data)
    if (len(r.raw), r.checksum) != (img["size"], img["checksum"]):
        sys.exit("ntderive: %s is not the reference build of %s" % (a.ref_exe, a.ref_data))
    tid = t.ident()
    out = a.out or os.path.join(HERE, "ntoskrnl-%08x.patches" % tid["checksum"])
    manual = a.manual or os.path.join(HERE, "ntoskrnl-%08x.manual" % tid["checksum"])
    maps, news = load_manual(manual)

    res, refused, used_maps = [], [], set()
    for row in rows:
        # check that the rule reproduces the reference row
        try:
            rn = rule(r, row["grp"], row["va"], row["old"], row)
        except Refuse as e:
            sys.exit("ntderive: rule fails on the reference row %08x: %s" % (row["va"], e))
        if rn != row["new"]:
            sys.exit("ntderive: rule gives %08x for the reference row %08x, the data has %08x" % (
                rn, row["va"], row["new"]))
        try:
            if row["va"] in maps:
                tva, why = maps[row["va"]]
                used_maps.add(row["va"])
                how = "manual (%s): %s" % (check_manual(r, t, row["va"], tva, a.window), why)
            else:
                tva, how, aname, off = locate(r, t, row, a.window)
            old = t.word(tva)
            if row["grp"] != "G" or "RELOC" not in row["note"]:
                if old != row["old"] and row["grp"] != "E":
                    raise Refuse("old word %08x, the reference has %08x" % (old, row["old"]))
            new = rule(t, row["grp"], tva, old, row)
            if tva in t.rel and "RELOC" not in row["note"]:
                raise Refuse("the new site %08x has a base relocation" % tva)
            res.append(dict(grp=row["grp"], va=tva, off=t.file_offset(tva), old=old, new=new,
                            where=t.where(tva), insn=text(new, tva),
                            note=("RELOC LOW, " if "RELOC" in row["note"] else "") +
                            "from %08x %s, %s" % (row["va"], row["where"], how),
                            ref=row, how=how))
        except Refuse as e:
            refused.append((row, str(e)))
    for grp, tva, where, why in news:
        old = t.word(tva)
        fake = dict(grp=grp, va=None, old=old, new=0, note="", where=where)
        try:
            new = rule(t, grp, tva, old, fake)
        except Refuse as e:
            refused.append((fake, "new site %08x: %s" % (tva, e)))
            continue
        res.append(dict(grp=grp, va=tva, off=t.file_offset(tva), old=old, new=new, where=t.where(tva),
                        insn=text(new, tva), note="new site, " + why, ref=None, how="new"))
    for k in maps:
        if k not in used_maps:
            sys.exit("ntderive: manual map for %08x names no reference row" % k)

    # D coverage: every Cause access outside the excluded functions must be in the result
    dset = {x["va"] for x in res if x["grp"] == "D"}
    uncovered = []
    for p, kind, rt, rd in kbuild.scan_cop0(t):
        if rd == 13 and kind in ("mfc0", "mtc0") and p not in dset:
            if not t.where(p).startswith(EXCLUDED_D):
                uncovered.append(p)
    dup = len({x["va"] for x in res}) != len(res)

    # KiGeneralException: copied by the firmware, word CAUSE_OFF edited; must be the same code
    if "kge" not in img:
        sys.exit("ntderive: %s has no kernel line" % a.ref_data)
    kge = min(t.byname.get("KiGeneralException", {0}))
    kf = t.func(kge) if kge else None
    kge_size = kf[1] - kf[0] if kf else 0
    if kge_size != img["kge_size"]:
        sys.exit("ntderive: KiGeneralException %08x size %#x, the reference has %#x" % (kge, kge_size, img["kge_size"]))
    for o in range(0, kge_size, 4):
        if t.norm(kge + o) != r.norm(img["kge"] + o):
            sys.exit("ntderive: KiGeneralException+%#x differs from the reference" % o)

    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    with open(out + ".tmp", "w") as f:
        f.write("# patch data for NTOSKRNL.EXE build 1381 MIPS, link date %s UTC, %d bytes, CheckSum 0x%08x.\n"
                % (tid["date"], tid["size"], tid["checksum"]))
        f.write("# SHA-1 of the stock file: %s\n" % tid["sha1"])
        f.write("# Made by tools/ntpatch/ntderive.py from %s (reference CheckSum 0x%08x)%s.\n"
                % (os.path.basename(a.ref_data), r.checksum,
                   " and %s" % os.path.basename(manual) if os.path.exists(manual) else ""))
        f.write("# Do not edit by hand: change the manual file and run ntderive.py again.\n")
        f.write("# image SIZE CHECKSUM TIMEDATESTAMP of the stock file\n")
        f.write("image %d 0x%08x 0x%08x\n" % (tid["size"], tid["checksum"], tid["timestamp"]))
        f.write("# kernel SIZEOFIMAGE KGE_VA KGE_SIZE CAUSE_OFF (KiGeneralException; CAUSE_OFF = its mfc0 t7,Cause)\n")
        f.write("kernel 0x%08x 0x%08x 0x%x 0x%x\n" % (t.pe.opt["SizeOfImage"], kge, kge_size, img["cause_off"]))
        f.write("# GROUP VA FILEOFF OLD NEW WHERE ; INSN [; note]\n")
        for x in res:
            f.write("%s %08x %06x %08x %08x %s ; %s ; %s\n" % (
                x["grp"], x["va"], x["off"], x["old"], x["new"], x["where"], x["insn"], x["note"]))
    os.replace(out + ".tmp", out)

    # report
    cnt = {}
    for x in res:
        k = "manual" if x["how"].startswith("manual") else ("new" if x["how"] == "new" else
                                                             ("exact" if x["how"] == "exact" else "shifted"))
        cnt[k] = cnt.get(k, 0) + 1
    print("ntderive: reference %s CheckSum %08x, %d rows" % (a.ref_exe, r.checksum, len(rows)))
    print("ntderive: new build %s CheckSum %08x, link date %s" % (a.exe, tid["checksum"], tid["date"]))
    print("ntderive: matched exact %d, shifted %d, manual %d, new sites %d, refused %d" % (
        cnt.get("exact", 0), cnt.get("shifted", 0), cnt.get("manual", 0), cnt.get("new", 0), len(refused)))
    for x in res:
        ref = x["ref"]
        print("  %s %08x -> %08x %-36s %08x->%08x %s" % (
            x["grp"], ref["va"] if ref else 0, x["va"], x["where"], x["old"], x["new"], x["how"]))
    for row, why in refused:
        print("REFUSED %s %s %s: %s" % (row["grp"], "%08x" % row["va"] if row["va"] else "-", row["where"], why))
    for p in uncovered:
        print("NOT COVERED (group D): %08x %s %s" % (p, t.where(p), text(t.word(p), p)))
    if dup:
        print("ntderive: ERROR: two rows name the same address")
    print("ntderive: wrote %s" % out)
    if refused or uncovered or dup:
        sys.exit(1)


if __name__ == "__main__":
    main()
