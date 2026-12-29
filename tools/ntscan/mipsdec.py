"""Small MIPS III/IV little-endian instruction decoder with R5900-problem tags."""

R = "zero at v0 v1 a0 a1 a2 a3 t0 t1 t2 t3 t4 t5 t6 t7 s0 s1 s2 s3 s4 s5 s6 s7 t8 t9 k0 k1 gp sp s8 ra".split()

CP0 = ["Index", "Random", "EntryLo0", "EntryLo1", "Context", "PageMask", "Wired", "Reg7",
       "BadVAddr", "Count", "EntryHi", "Compare", "Status", "Cause", "EPC", "PRId",
       "Config", "LLAddr", "WatchLo", "WatchHi", "XContext", "Reg21", "Reg22", "Reg23",
       "Reg24", "Reg25", "ECC", "CacheErr", "TagLo", "TagHi", "ErrorEPC", "Reg31"]

CACHE_TARGET = {0: "I", 1: "D", 2: "SI", 3: "SD"}
# R4000 cache ops by op field bits 4..2
CACHE_OPS = {
    0: {0: "Index_Invalidate", 1: "Index_Load_Tag", 2: "Index_Store_Tag", 4: "Hit_Invalidate", 5: "Fill", 6: "Hit_Write_Back"},
    1: {0: "Index_Write_Back_Invalidate", 1: "Index_Load_Tag", 2: "Index_Store_Tag", 3: "Create_Dirty_Excl",
        4: "Hit_Invalidate", 5: "Hit_Write_Back_Invalidate", 6: "Hit_Write_Back"},
    2: {0: "Index_Invalidate", 1: "Index_Load_Tag", 2: "Index_Store_Tag", 4: "Hit_Invalidate"},
    3: {0: "Index_Write_Back_Invalidate", 1: "Index_Load_Tag", 2: "Index_Store_Tag", 3: "Create_Dirty_Excl",
        4: "Hit_Invalidate", 5: "Hit_Write_Back_Invalidate", 6: "Hit_Write_Back"},
}


def cache_desc(opf):
    t = opf & 3
    o = opf >> 2
    return "%s-cache %s" % (CACHE_TARGET[t], CACHE_OPS.get(t, {}).get(o, "op%d(unknown)" % o))


SPECIAL = {0: "sll", 2: "srl", 3: "sra", 4: "sllv", 6: "srlv", 7: "srav", 8: "jr", 9: "jalr", 10: "movz",
           11: "movn", 12: "syscall", 13: "break", 15: "sync", 16: "mfhi", 17: "mthi", 18: "mflo", 19: "mtlo",
           20: "dsllv", 22: "dsrlv", 23: "dsrav", 24: "mult", 25: "multu", 26: "div", 27: "divu",
           28: "dmult", 29: "dmultu", 30: "ddiv", 31: "ddivu", 32: "add", 33: "addu", 34: "sub", 35: "subu",
           36: "and", 37: "or", 38: "xor", 39: "nor", 42: "slt", 43: "sltu", 44: "dadd", 45: "daddu",
           46: "dsub", 47: "dsubu", 48: "tge", 49: "tgeu", 50: "tlt", 51: "tltu", 52: "teq", 54: "tne",
           56: "dsll", 58: "dsrl", 59: "dsra", 60: "dsll32", 62: "dsrl32", 63: "dsra32"}
REGIMM = {0: "bltz", 1: "bgez", 2: "bltzl", 3: "bgezl", 8: "tgei", 9: "tgeiu", 10: "tlti", 11: "tltiu",
          12: "teqi", 14: "tnei", 16: "bltzal", 17: "bgezal", 18: "bltzall", 19: "bgezall"}
OPS = {8: "addi", 9: "addiu", 10: "slti", 11: "sltiu", 12: "andi", 13: "ori", 14: "xori", 24: "daddi",
       25: "daddiu", 26: "ldl", 27: "ldr", 32: "lb", 33: "lh", 34: "lwl", 35: "lw", 36: "lbu", 37: "lhu",
       38: "lwr", 39: "lwu", 40: "sb", 41: "sh", 42: "swl", 43: "sw", 44: "sdl", 45: "sdr", 46: "swr",
       48: "ll", 49: "lwc1", 50: "lwc2", 52: "lld", 53: "ldc1", 54: "ldc2", 55: "ld", 56: "sc",
       57: "swc1", 58: "swc2", 60: "scd", 61: "sdc1", 62: "sdc2", 63: "sd"}
LOADS = {"lb", "lh", "lwl", "lw", "lbu", "lhu", "lwr", "lwu", "ldl", "ldr", "ld", "ll", "lld"}
STORES = {"sb", "sh", "swl", "sw", "sdl", "sdr", "swr", "sd", "sc", "scd"}
FPMEM = {"lwc1", "ldc1", "swc1", "sdc1", "lwc2", "ldc2", "swc2", "sdc2"}
BRANCH_OPS = {4: "beq", 5: "bne", 6: "blez", 7: "bgtz", 20: "beql", 21: "bnel", 22: "blezl", 23: "bgtzl"}
LLSC = {"ll", "sc", "lld", "scd"}
DMULDIV = {"dmult", "dmultu", "ddiv", "ddivu"}
INT64 = {"dadd", "daddu", "daddi", "daddiu", "dsub", "dsubu", "dsll", "dsrl", "dsra", "dsll32", "dsrl32",
         "dsra32", "dsllv", "dsrlv", "dsrav", "ld", "sd", "ldl", "ldr", "sdl", "sdr", "lwu", "dmfc0", "dmtc0"}
TRAPS = {"tge", "tgeu", "tlt", "tltu", "teq", "tne", "tgei", "tgeiu", "tlti", "tltiu", "teqi", "tnei"}

FMT = {16: "s", 17: "d", 20: "w", 21: "l"}
FARITH = {0: "add", 1: "sub", 2: "mul", 3: "div", 4: "sqrt", 5: "abs", 6: "mov", 7: "neg", 8: "round.l",
          9: "trunc.l", 10: "ceil.l", 11: "floor.l", 12: "round.w", 13: "trunc.w", 14: "ceil.w", 15: "floor.w"}
FMIPS4 = {17: "movf", 18: "movz", 19: "movn", 21: "recip", 22: "rsqrt"}
FCMP = ["f", "un", "eq", "ueq", "olt", "ult", "ole", "ule", "sf", "ngle", "seq", "ngl", "lt", "nge", "le", "ngt"]
COP1X = {0: "lwxc1", 1: "ldxc1", 8: "swxc1", 9: "sdxc1", 15: "prefx"}


class Insn:
    __slots__ = ("w", "mnem", "ops", "tags", "cp0", "delay", "target", "dest", "detail", "fall")

    def __init__(self, w, mnem, ops="", tags=(), cp0=None, delay=False, target=None, dest=None, detail=None):
        self.w, self.mnem, self.ops, self.tags = w, mnem, ops, tags
        self.cp0, self.delay, self.target, self.dest, self.detail = cp0, delay, target, dest, detail

    def text(self):
        return (self.mnem + " " + self.ops).strip()


def sx16(x):
    return x - 0x10000 if x & 0x8000 else x


def _special_ok(m, w, rs, rt, rd, sa):
    if m in ("sll", "srl", "sra", "dsll", "dsrl", "dsra", "dsll32", "dsrl32", "dsra32"):
        return rs == 0
    if m == "jr":
        return rt == 0 and rd == 0 and sa == 0
    if m == "jalr":
        return rt == 0 and sa == 0
    if m in ("mfhi", "mflo"):
        return rs == 0 and rt == 0 and sa == 0
    if m in ("mthi", "mtlo"):
        return rt == 0 and rd == 0 and sa == 0
    if m in ("mult", "multu", "div", "divu", "dmult", "dmultu", "ddiv", "ddivu"):
        return rd == 0 and sa == 0
    if m in TRAPS or m in ("syscall", "break"):
        return True
    if m == "sync":
        return rs == 0 and rt == 0 and rd == 0
    return sa == 0


def decode(w, pc=0):
    op = w >> 26
    rs, rt, rd, sa, fn = (w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31, (w >> 6) & 31, w & 63
    imm = w & 0xFFFF
    si = sx16(imm)
    tgt_b = (pc + 4 + (si << 2)) & 0xFFFFFFFF

    def unk(note=""):
        return Insn(w, ".word", "0x%08x" % w, ("UNKNOWN",), detail=note or "op%d" % op)

    if op == 0:
        if w == 0:
            return Insn(w, "nop")
        m = SPECIAL.get(fn)
        if fn == 1:
            if sa or (rt & 2):
                return unk("movci reserved bits")
            return Insn(w, "movci", "%s,%s,cc%d" % (R[rd], R[rs], (rt >> 2) & 7), ("MIPS4",), dest=rd)
        if m is None:
            return unk("special funct %d" % fn)
        if not _special_ok(m, w, rs, rt, rd, sa):
            return unk("special %s with non-zero reserved fields" % m)
        tags = []
        if m in LLSC: tags.append("LLSC")
        if m in DMULDIV: tags.append("DMULDIV")
        elif m in INT64: tags.append("INT64")
        if m in TRAPS: tags.append("TRAP")
        if m == "sync": tags.append("SYNC")
        if m in ("movn", "movz"): tags.append("MOVNZ")
        delay = m in ("jr", "jalr")
        if m in ("sll", "srl", "sra", "dsll", "dsrl", "dsra", "dsll32", "dsrl32", "dsra32"):
            return Insn(w, m, "%s,%s,%d" % (R[rd], R[rt], sa), tuple(tags), dest=rd)
        if m in ("sllv", "srlv", "srav", "dsllv", "dsrlv", "dsrav"):
            return Insn(w, m, "%s,%s,%s" % (R[rd], R[rt], R[rs]), tuple(tags), dest=rd)
        if m == "jr":
            return Insn(w, m, R[rs], (), delay=True)
        if m == "jalr":
            return Insn(w, m, "%s,%s" % (R[rd], R[rs]), (), delay=True, dest=rd)
        if m in ("syscall", "break", "sync"):
            return Insn(w, m, "", tuple(tags))
        if m in ("mfhi", "mflo"):
            return Insn(w, m, R[rd], (), dest=rd)
        if m in ("mthi", "mtlo"):
            return Insn(w, m, R[rs])
        if m in ("mult", "multu", "div", "divu", "dmult", "dmultu", "ddiv", "ddivu"):
            return Insn(w, m, "%s,%s" % (R[rs], R[rt]), tuple(tags))
        if m in TRAPS:
            return Insn(w, m, "%s,%s" % (R[rs], R[rt]), tuple(tags))
        return Insn(w, m, "%s,%s,%s" % (R[rd], R[rs], R[rt]), tuple(tags), dest=rd)
    if op == 1:
        m = REGIMM.get(rt)
        if m is None:
            return unk("regimm rt %d" % rt)
        if m in TRAPS:
            return Insn(w, m, "%s,%d" % (R[rs], si), ("TRAP",))
        tags = ("BRL",) if m in ("bltzl", "bgezl", "bltzall", "bgezall") else ()
        return Insn(w, m, "%s,0x%x" % (R[rs], tgt_b), tags, delay=True, target=tgt_b,
                    dest=31 if "al" in m else None)
    if op in (2, 3):
        t = ((pc + 4) & 0xF0000000) | ((w & 0x3FFFFFF) << 2)
        return Insn(w, "j" if op == 2 else "jal", "0x%x" % t, (), delay=True, target=t, dest=31 if op == 3 else None)
    if op in BRANCH_OPS:
        m = BRANCH_OPS[op]
        if op in (6, 7, 22, 23) and rt:
            return unk("blez/bgtz with rt")
        tags = ("BRL",) if m.endswith("l") else ()
        o = ("%s,%s,0x%x" % (R[rs], R[rt], tgt_b)) if op in (4, 5, 20, 21) else ("%s,0x%x" % (R[rs], tgt_b))
        return Insn(w, m, o, tags, delay=True, target=tgt_b)
    if op in (8, 9, 10, 11, 24, 25):
        m = OPS[op]
        tags = ("INT64",) if m in INT64 else ()
        return Insn(w, m, "%s,%s,%d" % (R[rt], R[rs], si), tags, dest=rt)
    if op in (12, 13, 14):
        return Insn(w, OPS[op], "%s,%s,0x%x" % (R[rt], R[rs], imm), (), dest=rt)
    if op == 15:
        if rs:
            return unk("lui with rs")
        return Insn(w, "lui", "%s,0x%x" % (R[rt], imm), (), dest=rt)
    if op == 47:
        d = cache_desc(rt)
        return Insn(w, "cache", "0x%x,%d(%s)" % (rt, si, R[rs]), ("CACHE",), detail=d)
    if op == 51:
        return Insn(w, "pref", "%d,%d(%s)" % (rt, si, R[rs]), ("MIPS4",))
    if op in OPS and (op >= 26):
        m = OPS[op]
        tags = []
        if m in LLSC: tags.append("LLSC")
        if m in INT64: tags.append("INT64")
        if m in ("lwc1", "swc1", "ldc1", "sdc1"): tags.append("C1LS")
        if m in ("lwc2", "swc2", "ldc2", "sdc2"): tags.append("COP2")
        if m in FPMEM:
            reg = ("$f%d" if "c1" in m else "$c2_%d") % rt
            return Insn(w, m, "%s,%d(%s)" % (reg, si, R[rs]), tuple(tags))
        return Insn(w, m, "%s,%d(%s)" % (R[rt], si, R[rs]), tuple(tags), dest=rt if m in LOADS or m in ("sc", "scd") else None)
    if op == 16:
        return _cop0(w, rs, rt, rd, fn, si, tgt_b, unk)
    if op == 17:
        return _cop1(w, rs, rt, rd, sa, fn, si, tgt_b, unk)
    if op == 18:
        return Insn(w, "cop2", "0x%x" % (w & 0x1FFFFFF), ("COP2",))
    if op == 19:
        m = COP1X.get(fn)
        if m is None and fn >= 32:
            m = ["madd", "msub", "nmadd", "nmsub"][(fn >> 3) & 3] + "." + ("s" if (fn & 7) == 0 else "d" if (fn & 7) == 1 else "?")
        return Insn(w, m or "cop1x", "0x%x" % (w & 0x1FFFFFF), ("MIPS4",), detail=m or "cop1x funct %d" % fn)
    if op in (28, 30, 31):
        return Insn(w, ".word", "0x%08x" % w, ("UNKNOWN",), detail="op%d (R5900 MMI/LQ/SQ encoding; reserved on R4000)" % op)
    return unk()


def _cop0(w, rs, rt, rd, fn, si, tgt_b, unk):
    if rs in (0, 1, 4, 5):
        if w & 0x7FF:
            return unk("cop0 move with reserved bits")
        m = {0: "mfc0", 1: "dmfc0", 4: "mtc0", 5: "dmtc0"}[rs]
        tags = ["C0MOVE"] + (["INT64"] if rs in (1, 5) else [])
        return Insn(w, m, "%s,%s" % (R[rt], CP0[rd]), tuple(tags), cp0=rd, dest=rt if rs in (0, 1) else None)
    if rs == 8:
        m = ["bc0f", "bc0t", "bc0fl", "bc0tl"][rt & 3] if rt < 4 else None
        if m:
            return Insn(w, m, "0x%x" % tgt_b, ("C0OTHER",) + (("BRL",) if m.endswith("l") else ()), delay=True, target=tgt_b)
        return unk("bc0 rt %d" % rt)
    if rs & 0x10:
        if w & 0x01FFFFC0:
            return unk("cop0 CO with reserved bits")
        m = {1: "tlbr", 2: "tlbwi", 6: "tlbwr", 8: "tlbp", 24: "eret"}.get(fn)
        if m:
            return Insn(w, m, "", ("C0TLB",))
        return unk("cop0 CO funct %d" % fn)
    return unk("cop0 rs %d" % rs)


def _cop1(w, rs, rt, rd, sa, fn, si, tgt_b, unk):
    if rs in (0, 1, 2, 4, 5, 6):
        if w & 0x7FF:
            return unk("cop1 move with reserved bits")
        m = {0: "mfc1", 1: "dmfc1", 2: "cfc1", 4: "mtc1", 5: "dmtc1", 6: "ctc1"}[rs]
        return Insn(w, m, "%s,$f%d" % (R[rt], rd), ("C1MOVE",), dest=rt if rs in (0, 1, 2) else None)
    if rs == 8:
        m = ["bc1f", "bc1t", "bc1fl", "bc1tl"][rt & 3] if rt < 4 else None
        if m:
            tags = ("C1BR",) + (("BRL",) if m.endswith("l") else ())
            return Insn(w, m, "0x%x" % tgt_b, tags, delay=True, target=tgt_b)
        return unk("bc1 rt %d" % rt)
    f = FMT.get(rs)
    if f is None:
        return unk("cop1 rs %d" % rs)
    if fn in FARITH and f in "sd":
        if fn not in (0, 1, 2, 3) and rt:
            return unk("cop1 unary with rt")
        n = FARITH[fn] + "." + f
        return Insn(w, n, "$f%d,$f%d,$f%d" % (sa, rd, rt), ("C1ARITH",), detail=n)
    if fn in FMIPS4 and f in "sd":
        if fn in (21, 22) and rt:
            return unk("cop1 unary with rt")
        n = FMIPS4[fn] + "." + f
        return Insn(w, n, "$f%d,$f%d" % (sa, rd), ("MIPS4", "C1ARITH"), detail=n)
    if fn in (32, 33, 36, 37):
        t = {32: "s", 33: "d", 36: "w", 37: "l"}[fn]
        if t == f or rt:
            return unk("cvt.%s.%s" % (t, f))
        n = "cvt.%s.%s" % (t, f)
        return Insn(w, n, "$f%d,$f%d" % (sa, rd), ("C1ARITH",), detail=n)
    if fn >= 48 and f in "sd":
        if sa:
            return unk("c.cond with fd")
        n = "c.%s.%s" % (FCMP[fn & 15], f)
        return Insn(w, n, "$f%d,$f%d" % (rd, rt), ("C1ARITH",), detail=n)
    return unk("cop1 fmt %s funct %d" % (f, fn))
