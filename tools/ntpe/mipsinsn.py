"""MIPS instruction field helpers, prologue analysis for .pdata, and the R5900/NT code rules."""

ZERO, AT, V0, V1, A0, A1, A2, A3 = 0, 1, 2, 3, 4, 5, 6, 7
K0, K1, GP, SP, S8, RA = 26, 27, 28, 29, 30, 31
SAVED = set(range(16, 24)) | {S8, RA}
ARGS = {A0, A1, A2, A3}
REGN = ("zero at v0 v1 a0 a1 a2 a3 t0 t1 t2 t3 t4 t5 t6 t7 s0 s1 s2 s3 s4 s5 s6 s7 t8 t9 k0 k1 gp sp "
        "s8 ra").split()


def op(w): return w >> 26
def rs(w): return (w >> 21) & 31
def rt(w): return (w >> 16) & 31
def rd(w): return (w >> 11) & 31
def sa(w): return (w >> 6) & 31
def fn(w): return w & 63
def imm(w): return w & 0xffff
def simm(w): return (w & 0xffff) - 0x10000 if w & 0x8000 else w & 0xffff


JR_RA = 0x03E00008


def is_jr_ra(w): return w == JR_RA
def is_addiu_sp(w): return op(w) == 9 and rs(w) == SP and rt(w) == SP
def is_store_sp(w): return op(w) in (0x2B, 0x3F) and rs(w) == SP          # sw, sd
def is_move(w): return op(w) == 0 and fn(w) in (0x21, 0x25) and rt(w) == ZERO  # addu/or rd,rs,zero
def is_fpsave_sp(w): return op(w) in (0x39, 0x3D) and rs(w) == SP and rt(w) >= 20  # swc1/sdc1 f20-f31
def is_load_sp(w): return op(w) in (0x23, 0x37, 0x31, 0x35) and rs(w) == SP     # lw, ld, lwc1, ldc1


def branch_target(w, pc):
    """Target of a conditional/unconditional PC-relative branch, else None."""
    o = op(w)
    if o in (4, 5, 6, 7, 0x14, 0x15, 0x16, 0x17) or (o == 1 and rt(w) in (0, 1, 2, 3, 16, 17, 18, 19)):
        return (pc + 4 + (simm(w) << 2)) & 0xffffffff
    return None


def is_branch(w):
    return branch_target(w, 0) is not None


def is_likely(w):
    o = op(w)
    return o in (0x14, 0x15, 0x16, 0x17) or (o == 1 and rt(w) in (2, 3, 18, 19))


def is_jump(w):
    o = op(w)
    return o in (2, 3) or (o == 0 and fn(w) in (8, 9))


def writes_gpr(w):
    """Destination GPR of an instruction, or None (approximate, enough for the rules below)."""
    o = op(w)
    if o == 0:
        f = fn(w)
        if f in (8, 0x0C, 0x0D, 0x18, 0x19, 0x1A, 0x1B, 0x11, 0x13, 0x30, 0x31, 0x32, 0x33, 0x34, 0x36):
            return rd(w) if f in (0x18, 0x19) and rd(w) else None
        if f == 9:
            return rd(w)
        return rd(w)
    if o == 3:
        return RA
    if o in (8, 9, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x18, 0x19, 0x20, 0x21, 0x22, 0x23, 0x24,
             0x25, 0x26, 0x27, 0x37, 0x1A, 0x1B):
        return rt(w)
    if o == 1 and rt(w) in (16, 17, 18, 19):
        return RA
    if o == 0x10 and rs(w) == 0:  # mfc0
        return rt(w)
    return None


def reads_gprs(w):
    o = op(w)
    if o == 0:
        return {rs(w), rt(w)}
    if o in (2, 3, 0x0F):
        return set()
    if o == 0x10:
        return {rt(w)} if rs(w) == 4 else set()
    return {rs(w), rt(w)} if o in (4, 5, 0x14, 0x15) or o >= 0x28 else {rs(w)}


def prologue(words, begin):
    """Prologue as NT's RtlVirtualUnwind reads it: from the function start, a run of
    `addiu sp,sp,-N` (GCC splits frames over 32 KB in two), `sw/sd reg,off(sp)`,
    `swc1/sdc1 f20-f31,off(sp)` (--float single) and `move` instructions.
    Returns (prolog_end_address, frame_size, saved_regs)."""
    i = 0
    frame = 0
    saved = []
    last = 0
    tmp = {}  # lui/ori into a temporary for `subu sp,sp,reg` (frames over 64 KB)
    while i < len(words):
        w = words[i]
        if is_addiu_sp(w) and simm(w) < 0 and (frame == 0 or (last == i and frame >= 32000)):
            frame += -simm(w)
            last = i + 1
        elif op(w) == 0x0F and rt(w) in range(2, 16) and frame >= 32000:  # lui
            tmp[rt(w)] = (w & 0xFFFF) << 16
        elif op(w) == 0x0D and rt(w) == rs(w) and rt(w) in tmp:  # ori
            tmp[rt(w)] |= w & 0xFFFF
        elif op(w) == 0x0D and rs(w) == ZERO and rt(w) in range(2, 16) and frame >= 32000:  # li
            tmp[rt(w)] = w & 0xFFFF
        elif op(w) == 0 and fn(w) == 0x23 and rd(w) == SP and rs(w) == SP and rt(w) in tmp:  # subu sp,sp,r
            frame += tmp.pop(rt(w))
            last = i + 1
        elif is_fpsave_sp(w):
            last = i + 1
        elif is_store_sp(w) and (rt(w) in SAVED or rt(w) in ARGS):
            if rt(w) in SAVED:
                saved.append(rt(w))
            last = i + 1
        elif is_move(w) and rd(w) == S8 and rs(w) == SP:
            last = i + 1
        else:
            break
        i += 1
    return begin + 4 * last, frame, saved


def is_late_save(words, k0, saved, w):
    """A store of a callee-saved register after the prologue is a (shrink-wrapped) register save
    when the register was not saved by the prologue and the function loads it back from the same
    slot. Otherwise it is a plain store, e.g. an outgoing stack argument at 16(sp)."""
    r, off = rt(w), simm(w)
    if r in saved:
        return False
    return any(op(x) in (0x23, 0x37) and rs(x) == SP and rt(x) == r and simm(x) == off
               for x in words[k0:])


def check_function(words, begin, end, name):
    """NT unwind rules and R5900 rules for one function. Returns a list of problem strings."""
    probs = []
    pend, frame, saved = prologue(words, begin)
    n = len(words)
    k0 = (pend - begin) // 4
    for i in range(n):
        w = words[i]
        pc = begin + 4 * i
        if i >= k0:
            if is_store_sp(w) and rt(w) in SAVED and frame and is_late_save(words, k0, saved, w):
                probs.append("0x%08x %s: save of %s after the prologue end 0x%08x" %
                             (pc, name, REGN[rt(w)], pend))
            if writes_gpr(w) == SP:
                ok = False
                if is_addiu_sp(w) and simm(w) == frame:
                    nxt = words[i + 1] if i + 1 < n else None
                    prv = words[i - 1] if i else None
                    if nxt == JR_RA or prv == JR_RA:
                        ok = True
                elif i and words[i - 1] == JR_RA and not frame:
                    ok = True  # sp set in the delay slot of the return (longjmp)
                elif (is_addiu_sp(w) and 0 < simm(w) < frame) or \
                        (op(w) == 0 and fn(w) == 0x21 and rd(w) == SP and rs(w) == SP and rt(w) != SP):
                    # first step of a split frame pop: only loads from sp and the last pop up to jr ra
                    j = i + 1
                    while j < n and (is_load_sp(words[j]) or words[j] == 0):
                        j += 1
                    if j + 1 < n and is_addiu_sp(words[j]) and simm(words[j]) > 0 and \
                            JR_RA in (words[j - 1], words[j + 1]):
                        ok = True
                    elif frame >= 32000 and JR_RA in (words[i - 1], words[i + 1] if i + 1 < n else None):
                        ok = True  # last step of a split frame pop
                if not ok:
                    probs.append("0x%08x %s: sp changed outside prologue/epilogue" % (pc, name))
        if op(w) == 2 and frame:
            tgt = ((pc + 4) & 0xF0000000) | ((w & 0x03FFFFFF) << 2)
            if not (begin <= tgt < end):
                probs.append("0x%08x %s: tail jump out of a function with a frame" % (pc, name))
        if op(w) == 0 and fn(w) == 8 and rs(w) != RA and frame and i and is_addiu_sp(words[i - 1]):
            probs.append("0x%08x %s: indirect tail jump after frame pop" % (pc, name))
    return probs


# R5900 and NT kernel-mode rules

def forbidden(w):
    """Reason string if the instruction must not appear in our kernel-mode code, else None."""
    o = op(w)
    if o == 0x11 or o in (0x31, 0x35, 0x39, 0x3D):
        return "FPU instruction"
    if o == 0x13:
        return "COP1X instruction"
    if o in (0x12, 0x32, 0x36, 0x3A, 0x3E):
        return "COP2/VU0 instruction (state not saved by NT)"
    if o in (0x30, 0x34, 0x38, 0x3C):
        return "LL/LLD/SC/SCD (R5900 has none)"
    if o in (0x1C,):
        return "R5900 MMI/SPECIAL2 instruction (128-bit or pipeline-1 state not saved by NT)"
    if o in (0x1E, 0x1F):
        return "LQ/SQ (128-bit)"
    if o in (0x37, 0x3F, 0x1A, 0x1B, 0x2C, 0x2D, 0x18, 0x19, 0x27):
        return "64-bit load/store/arith"
    if o == 0:
        f = fn(w)
        if f in (0x14, 0x16, 0x17, 0x2C, 0x2D, 0x2E, 0x2F, 0x38, 0x3A, 0x3B, 0x3C, 0x3E, 0x3F,
                 0x1C, 0x1D, 0x1E, 0x1F):
            return "64-bit SPECIAL instruction"
        if f == 0x28 or f == 0x29:
            return "R5900 MFSA/MTSA"
    for r in (writes_gpr(w),):
        if r in (K0, K1, GP):
            return "writes %s" % REGN[r]
    if o not in (2, 3) and (rs(w) in (K0, K1, GP) or (o == 0 and rt(w) in (K0, K1, GP))):
        if o not in (0x10,):
            return "reads %s" % REGN[rs(w) if rs(w) in (K0, K1, GP) else rt(w)]
    return None


def short_loops(words, base):
    """R5900 short-loop erratum (binutils tc-mips.c): a backward conditional branch whose loop
    body including the delay slot is 6 instructions or fewer, with no other branch or jump in
    the loop, and a delay slot that is not a NOP. Branch-likely loops are listed too (their
    behaviour on the erratum is not documented). Returns (address, length, kind)."""
    out = []
    for i, w in enumerate(words):
        pc = base + 4 * i
        t = branch_target(w, pc)
        if t is None or t > pc:
            continue
        length = (pc - t) // 4 + 2
        if length > 6 or t < base:
            continue
        j0 = (t - base) // 4
        inner = words[j0:i]
        if any(is_branch(x) or is_jump(x) for x in inner):
            continue
        ds = words[i + 1] if i + 1 < len(words) else 0
        if is_likely(w):
            out.append((pc, length, "branch-likely"))
        elif ds != 0:
            out.append((pc, length, "filled delay slot"))
    return out
