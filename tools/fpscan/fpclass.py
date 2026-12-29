"""COP1 (and a few integer) encodings whose R4000 meaning differs from what the R5900 does
without a trap. One word -> one class key. docs/fp-differences.md has the table."""

# class key -> (short text, traps on the R5900)
CLASSES = {
    "SQRT_R4K": ("sqrt.s fd,fs with fs != 0 (R4000 form): R5900 takes sqrt of ft = $f0", False),
    "SQRT_F0": ("sqrt.s fd,$f0: same result on both CPUs", False),
    "SQRT_EE": ("sqrt.s with ft != 0 (R5900 form; reserved on the R4000)", False),
    "CVTWS": ("cvt.w.s: R4000 rounds by FCSR.RM, R5900 truncates", False),
    "CVTSW": ("cvt.s.w: native (R5900 truncates above 2^24)", False),
    "S_ARITH": ("add/sub/mul/div.s: native, R5900 rounding toward zero, no Inf/NaN/denormals", False),
    "S_BIT": ("abs/mov/neg.s: native, same bits", False),
    "S_CMPN": ("c.f/c.eq/c.olt/c.ole.s: native (R5900 C.F/EQ/LT/LE), no NaN on the R5900", False),
    "S_CMPT": ("other c.cond.s: traps, emulated IEEE", True),
    "S_TRAP": ("round/trunc/ceil/floor.w.s, cvt.d.s, cvt.l.s, *.l.s: trap, emulated", True),
    "S_R59": ("S-format function the R4000 does not have (R5900 MADD/MAX/RSQRT..., or reserved)", False),
    "D_OPS": ("D/L-format ops, cvt.d.w: trap, emulated (SoftFloat)", True),
    "FCSR_RD": ("cfc1 $31: R5900 layout (RM reads 1, no enables, other flag bits)", False),
    "FCSR_WR": ("ctc1 $31: R5900 keeps 0x0183c079; RM and enables are lost", False),
    "FIR_RD": ("cfc1 $0: implementation register (0x2e40 on the console)", False),
    "C1_MOVE": ("mfc1/mtc1", False),
    "C1_LS": ("lwc1/swc1", False),
    "C1_LSD": ("ldc1/sdc1/dmfc1/dmtc1: trap, emulated", True),
    "ODD64": ("dmfc1/dmtc1/ldc1/sdc1 with an odd register: R4000 (FR=0) uses the pair; r59emu refuses (RI)", True),
    "ADD64": ("addu/subu on a 64-bit double pattern that goes to dmtc1: the R5900 keeps only the sign-extended low word", False),
    "C1_BR": ("bc1f/bc1t(l)", False),
    "MULT_RD": ("mult/multu with rd != 0: the R5900 also writes LO to rd", False),
    "R59_OP": ("primary opcode the R5900 reuses (MMI 28, LQ 30, SQ 31, PREF 51, COP1X 19)", False),
}
ORDER = list(CLASSES)
SILENT = {"SQRT_R4K", "CVTWS", "CVTSW", "S_ARITH", "S_CMPN", "FCSR_RD", "FCSR_WR", "FIR_RD", "MULT_RD",
          "S_R59", "R59_OP", "ADD64"}
NATIVE_CMP = (48, 50, 52, 54)


def classify(w):
    op = w >> 26
    if op == 17:
        rs, ft, fs, fn = (w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31, w & 63
        if rs == 16:
            if fn <= 3:
                return "S_ARITH"
            if fn == 4:
                if ft:
                    return "SQRT_EE"
                return "SQRT_R4K" if fs else "SQRT_F0"
            if fn <= 7:
                return "S_BIT"
            if fn <= 15 or fn in (33, 37):
                return "S_TRAP"
            if fn == 36:
                return "CVTWS"
            if fn >= 48:
                return "S_CMPN" if fn in NATIVE_CMP else "S_CMPT"
            return "S_R59"
        if rs in (17, 21):
            return "D_OPS"
        if rs == 20:
            return "CVTSW" if fn == 32 else "D_OPS"
        if rs in (2, 6) and not (w & 0x7FF):
            if fs == 31:
                return "FCSR_RD" if rs == 2 else "FCSR_WR"
            if fs == 0 and rs == 2:
                return "FIR_RD"
            return None
        if rs in (0, 4):
            return "C1_MOVE"
        if rs in (1, 5):
            return "ODD64" if fs & 1 and not (w & 0x7FF) else "C1_LSD"
        if rs == 8:
            return "C1_BR"
        return None
    if op in (49, 57):
        return "C1_LS"
    if op in (53, 61):
        return "ODD64" if (w >> 16) & 1 else "C1_LSD"
    if op == 0 and (w & 63) in (24, 25) and (w >> 11) & 31:
        return "MULT_RD"
    if op in (19, 28, 30, 31, 51):
        return "R59_OP"
    return None


def sqrt_ee(w):
    """R5900 form of an R4000-form sqrt.s word: operand moved from fs to ft."""
    fs = (w >> 11) & 31
    return (w & ~(0x1F << 11)) | (fs << 16)


def even64(w):
    """The same 64-bit move or load/store with the register's bit 0 cleared (the R4000 pair)."""
    return w & ~(1 << 16) if w >> 26 in (53, 61) else w & ~(1 << 11)


def daddu(w):
    """addu/subu -> daddu/dsubu (function 33 -> 45, 35 -> 47)."""
    return w + 12


def _blocks(words, base, entries=()):
    """Basic block number of each word. A block ends after the delay slot of every branch, jump
    and call, and before every target of a branch or jump of the region and every address of
    `entries`."""
    from mipsdec import decode
    n = len(words)
    start = {(e - base) // 4 for e in entries if base <= e < base + 4 * n}
    slot = -1
    for i, w in enumerate(words):
        d = decode(w, base + 4 * i)
        if d.target is not None:
            start.add((d.target - base) // 4)
        if d.delay and i != slot:
            slot = i + 1
            start.add(i + 2)
    out, k = [], 0
    for i in range(n):
        k += i in start
        out.append(k)
    return out


def add64_sites(words, base=0, entries=()):
    """Indexes of addu/subu rd,rs,rt where, inside one basic block, rs or rt is a 64-bit pattern
    (from dmfc1 or dsll32) and rd goes to a dmtc1 before it is written again."""
    if not any((x >> 21) == 0x225 for x in words):  # no dmtc1
        return []
    blk = _blocks(words, base, entries)
    wide, out = set(), []
    for i, w in enumerate(words):
        if i and blk[i] != blk[i - 1]:
            wide = set()
        op, fn = w >> 26, w & 63
        rs, rt, rd = (w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31
        if op == 17 and rs == 1 and not (w & 0x7FF):
            wide.add(rt)
            continue
        if op == 0 and fn == 60:
            wide.add(rd)
            continue
        if op == 0 and fn in (33, 35) and rs and rt and rd and (rs in wide or rt in wide):
            for j in range(i + 1, min(i + 9, len(words))):
                x = words[j]
                if blk[j] != blk[i]:
                    break
                if x >> 26 == 17 and (x >> 21) & 31 == 5 and (x >> 16) & 31 == rd:
                    out.append(i)
                    break
                if _dest(x) == rd:
                    break
        d = _dest(w)
        if d:
            wide.discard(d)
    return out


def round_w_s(w):
    """round.w.s with the same fd and fs as a cvt.w.s word (function 36 -> 12)."""
    return (w & ~63) | 12


def floor_w_s(w):
    return (w & ~63) | 15


def ceil_w_s(w):
    return (w & ~63) | 14


def trunc_w_s(w):
    return (w & ~63) | 13


RM_NAMES = {0: "RN", 1: "RZ", 2: "RP", 3: "RM"}
CVT_FOR_RM = {"RN": round_w_s, "RZ": trunc_w_s, "RP": ceil_w_s, "RM": floor_w_s}


FLIP = {0: 1, 1: 0, "o": "n", "n": "o"}


def _bit(op, x, y):
    if op == "and":
        if x == 0 or y == 0:
            return 0
        if x == 1:
            return y
        if y == 1:
            return x
        return x if x == y else None
    if op == "or":
        if x == 1 or y == 1:
            return 1
        if x == 0:
            return y
        if y == 0:
            return x
        return x if x == y else None
    if x is None or y is None:
        return None
    if isinstance(y, int):
        x, y = y, x
    if isinstance(x, int):
        return y if x == 0 else FLIP[y] if not isinstance(y, int) else x ^ y
    return 0 if x == y else 1


def _transfer(st, w):
    """st = (rm, regs); regs: gpr -> (bit0, bit1), each 0, 1, 'o' (bit of the entry RM), 'n'."""
    cur, reg = st
    op = w >> 26
    rs, rt, rd = (w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31
    imm = w & 0xFFFF

    def val(r):
        return (0, 0) if r == 0 else reg.get(r)

    reg = dict(reg)
    if op == 17 and rs == 2 and rd == 31 and not (w & 0x7FF):
        if cur == "entry":
            reg[rt] = ("o", "o")
        elif cur in RM_CODE:
            c = RM_CODE[cur]
            reg[rt] = (c & 1, c >> 1)
        else:
            reg.pop(rt, None)
    elif op == 17 and rs == 6 and rd == 31 and not (w & 0x7FF):
        v = val(rt)
        if v and all(isinstance(x, int) for x in v):
            cur = RM_NAMES[v[0] | v[1] << 1]
        elif v == ("o", "o"):
            cur = "entry"
        else:
            cur = "?"
    elif op == 15:
        reg[rt] = (0, 0)
    elif op in (12, 13, 14) or (op == 9 and rs == 0):
        if op == 9:
            c = imm if imm < 0x8000 else imm - 0x10000
            reg[rt] = (c & 1, (c >> 1) & 1)
        else:
            v = val(rs)
            o = {12: "and", 13: "or", 14: "xor"}[op]
            if v is None:
                reg.pop(rt, None)
            else:
                reg[rt] = tuple(_bit(o, v[k], (imm >> k) & 1) for k in range(2))
    elif op == 0 and (w & 63) in (33, 36, 37, 38) and not (w >> 6) & 31:
        a, b = val(rs), val(rt)
        o = {33: "or", 36: "and", 37: "or", 38: "xor"}[w & 63]
        if (w & 63) == 33 and not (rs == 0 or rt == 0):
            a = None
        if a is None or b is None:
            reg.pop(rd, None)
        else:
            reg[rd] = tuple(_bit(o, a[k], b[k]) for k in range(2))
        if rd == 0:
            reg.pop(0, None)
    else:
        d = _dest(w)
        if d:
            reg.pop(d, None)
    for k in [k for k, v in reg.items() if v is None or None in v]:
        del reg[k]
    return cur, reg


RM_CODE = {v: k for k, v in RM_NAMES.items()}
CALL_CLOBBER = set(range(1, 16)) | {24, 25, 31}


def _merge(a, b):
    if a is None:
        return b
    cur = a[0] if a[0] == b[0] else "?"
    reg = {k: v for k, v in a[1].items() if b[1].get(k) == v}
    return cur, reg


def rm_track(words, base, entries=()):
    """FCSR.RM in force before each instruction of a function, by a forward data flow over its
    branches. Values: 'entry' (the caller's mode), 'RN' 'RZ' 'RP' 'RM', '?' (unknown, or paths
    disagree). Calls keep the mode (callees restore FCSR); returns, tail jumps and `jr` end a path.
    `entries`: other entry addresses (start with the caller's mode). Code no path reaches (jump
    table targets) gets a straight-line pass that starts unknown at every branch target."""
    from mipsdec import decode
    n = len(words)
    succ = [[] for _ in range(n)]
    calls = set()
    slot = set()
    for i, w in enumerate(words):
        if i in slot:
            continue
        d = decode(w, base + 4 * i)
        if not d.delay:
            if i + 1 < n:
                succ[i].append(i + 1)
            continue
        if i + 1 >= n:
            continue
        slot.add(i + 1)
        m = d.mnem
        likely = m in ("beql", "bnel", "blezl", "bgtzl", "bltzl", "bgezl", "bc1tl", "bc1fl", "bltzall", "bgezall")
        succ[i] = [i + 1] + ([i + 2] if likely and i + 2 < n else [])
        tgt = None
        if d.target is not None and base <= d.target < base + 4 * n:
            tgt = (d.target - base) // 4
        if m in ("jal", "jalr", "bltzal", "bgezal", "bltzall", "bgezall"):
            calls.add(i + 1)
            if i + 2 < n:
                succ[i + 1].append(i + 2)
            if tgt is not None:
                succ[i + 1].append(tgt)
            continue
        if m == "jr":
            continue
        uncond = m == "j" or (m == "beq" and (w >> 16) & 31 == (w >> 21) & 31)
        if tgt is not None:
            succ[i + 1].append(tgt)
        if not uncond and not likely and i + 2 < n:
            succ[i + 1].append(i + 2)
    ins = [None] * n
    work = sorted({0} | {(e - base) // 4 for e in entries if base <= e < base + 4 * n and not (e - base) & 3})
    for k in work:
        ins[k] = ("entry", {})
    while work:
        i = work.pop()
        out = _transfer(ins[i], words[i])
        if i in calls:
            out = (out[0], {k: v for k, v in out[1].items() if k not in CALL_CLOBBER})
        for j in succ[i]:
            m = _merge(ins[j], out)
            if m != ins[j]:
                ins[j] = m
                work.append(j)
    res = {base + 4 * k: (ins[k][0] if ins[k] else "dead") for k in range(n)}
    # code no path reaches (jump tables): straight-line order, unknown at every branch target
    labels = {t for k in range(n) for t in succ[k] if t != k + 1}
    st = ("?", {})
    for k in range(n):
        if k in labels or ins[k] is not None:
            st = ins[k] or ("?", {})
        elif res[base + 4 * k] == "dead":
            res[base + 4 * k] = st[0] if st[0] != "entry" else "?"
        st = _transfer(st, words[k])
    return res


def _dest(w):
    op = w >> 26
    rs, rt, rd = (w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31
    if op == 0:
        fn = w & 63
        if fn in (8, 12, 13, 15, 17, 19, 24, 25, 26, 27, 28, 29, 30, 31) or 48 <= fn <= 54:
            return 0
        return rd
    if op == 3:
        return 31
    if op == 1:
        return 31 if rt in (16, 17, 18, 19) else 0
    if op in (8, 9, 10, 11, 12, 13, 14, 15, 24, 25) or 32 <= op <= 39 or op in (26, 27, 48, 52, 55, 56, 60):
        return rt
    if op == 17 and rs in (0, 1, 2):
        return rt
    if op == 16 and rs in (0, 1):
        return rt
    return 0
