#!/usr/bin/env python3
"""Host checks of tools/fpscan: word classes, rewrites, rounding-mode data flow, cabinets.
python3 tools/fpscan/test/test_fpclass.py"""
import os, sys, unittest, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, ".."))
sys.path.insert(0, os.path.join(HERE, "..", "..", "ntscan"))
sys.dont_write_bytecode = True
import cab, fpclass  # noqa: E402

CFC1_T1 = 0x4449F800     # cfc1 t1,$31
CTC1_T0 = 0x44C8F800     # ctc1 t0,$31
CTC1_T1 = 0x44C9F800     # ctc1 t1,$31
CTC1_ZERO = 0x44C0F800   # ctc1 zero,$31
LI_T0_1 = 0x24080001     # addiu t0,zero,1
CVTWS = 0x46006024       # cvt.w.s $f0,$f12
CVTWD = 0x46202124       # cvt.w.d $f4,$f4
NOP = 0
JR_RA = 0x03E00008


def rm_at(words, idx, entries=()):
    return fpclass.rm_track(words, 0x1000, entries)[0x1000 + 4 * idx]


class Classes(unittest.TestCase):
    def test_sqrt(self):
        self.assertEqual(fpclass.classify(0x46006004), "SQRT_R4K")
        self.assertEqual(fpclass.classify(0x46000004), "SQRT_F0")
        self.assertEqual(fpclass.classify(0x460C0004), "SQRT_EE")
        self.assertEqual(fpclass.sqrt_ee(0x46006004), 0x460C0004)  # win32k xSqrt, the proven fix
        self.assertEqual(fpclass.sqrt_ee(0x46001004), 0x46020004)

    def test_cvt(self):
        self.assertEqual(fpclass.classify(CVTWS), "CVTWS")
        self.assertEqual(fpclass.round_w_s(CVTWS), 0x4600600C)
        self.assertEqual(fpclass.classify(0x4600600C), "S_TRAP")
        self.assertEqual(fpclass.classify(0x46800020), "CVTSW")
        self.assertEqual(fpclass.classify(CVTWD), "D_OPS")

    def test_compares(self):
        self.assertEqual(fpclass.classify(0x460C6034), "S_CMPN")  # c.olt.s = R5900 c.lt.s
        self.assertEqual(fpclass.classify(0x460C603C), "S_CMPT")  # c.lt.s (fn 60)

    def test_other(self):
        self.assertEqual(fpclass.classify(0x00020018), None)       # mult zero,v0
        self.assertEqual(fpclass.classify(0x00021818), "MULT_RD")  # mult with rd = 3
        self.assertEqual(fpclass.classify(CFC1_T1), "FCSR_RD")
        self.assertEqual(fpclass.classify(CTC1_T0), "FCSR_WR")
        self.assertEqual(fpclass.classify(0x70000000), "R59_OP")


class Add64(unittest.TestCase):
    # dmfc1 v1,$f2; addu a1,a1,a2 (32-bit); dsll32 a2,a2,0; addu v1,v1,a2 (64-bit); dmtc1 v1,$f2
    HIGH = [0x44231000, 0x00A62821, 0x0006303C, 0x00661821, 0x44A31000, JR_RA, NOP]

    def test_high_half(self):  # an integer is added to the high half of a double
        self.assertEqual(fpclass.add64_sites(self.HIGH), [3])
        self.assertEqual(fpclass.daddu(0x010A4021), 0x010A402D)

    def test_not(self):
        self.assertEqual(fpclass.add64_sites([0x44280000, 0x010A402D, 0x44A80000]), [])  # daddu already
        self.assertEqual(fpclass.add64_sites([0x44080800, 0x010A4021, 0x44880800]), [])  # 32-bit halves
        self.assertEqual(fpclass.add64_sites([0x44280000, 0x010A4021, 0x24080001, 0x44A80000]), [])  # t0 redefined


class Add64Blocks(unittest.TestCase):
    """The 64-bit fact holds inside one basic block only."""
    MF, ADD, MT = 0x44280000, 0x010A4021, 0x44A80000  # dmfc1 t0,$f0; addu t0,t0,t2; dmtc1 t0,$f0
    SHL = 0x000A503C                                  # dsll32 t2,t2,0
    BEQ = 0x10800000                                  # beq a0,zero,+n

    def sites(self, *w, **k):
        return fpclass.add64_sites(list(w), 0x1000, **k)

    def test_one_block(self):
        self.assertEqual(self.sites(self.MF, NOP, self.ADD, NOP, self.MT), [2])

    def test_call(self):  # jal, jalr v1, bal
        for c in (0x0C001000, 0x0060F809, 0x04110100):
            self.assertEqual(self.sites(self.MF, c, NOP, self.ADD, self.MT), [])
            self.assertEqual(self.sites(self.MF, self.ADD, c, NOP, self.MT), [])
            self.assertEqual(self.sites(c, NOP, self.MF, self.ADD, self.MT), [3])

    def test_branch_falls_through(self):  # beq, beql, bc1t to a far target; j; jr ra
        for b in (self.BEQ | 0x100, 0x50800100, 0x45010100, 0x08001000, JR_RA):
            self.assertEqual(self.sites(self.MF, b, NOP, self.ADD, self.MT), [])

    def test_target(self):  # beq to the addu, backward bne to the addu, j to the addu
        self.assertEqual(self.sites(self.BEQ | 2, self.MF, NOP, self.ADD, self.MT), [])
        self.assertEqual(self.sites(self.MF, self.ADD, self.MT, 0x1480FFFD, NOP), [])
        self.assertEqual(self.sites(self.MF, self.ADD, self.MT, 0x08000401, NOP), [])
        self.assertEqual(self.sites(self.BEQ | 1, NOP, self.MF, self.ADD, self.MT), [3])
        self.assertEqual(self.sites(self.MF, self.ADD, self.MT, entries=[0x1004]), [])

    def test_target_before_dmtc1(self):
        self.assertEqual(self.sites(self.BEQ | 3, NOP, self.MF, self.ADD, self.MT), [])

    def test_delay_slot(self):
        self.assertEqual(self.sites(self.MF, self.BEQ | 0x100, self.ADD, self.MT), [])
        self.assertEqual(self.sites(self.BEQ | 0x100, self.MF, self.ADD, self.MT), [])  # fact made in the slot
        self.assertEqual(self.sites(self.MF, self.ADD, JR_RA, self.MT), [1])            # dmtc1 in the slot
        self.assertEqual(self.sites(self.MF, self.ADD, JR_RA, NOP, self.MT), [])

    def test_shift_after_target(self):  # a branch target, then dsll32 and addu: the shift makes the fact again
        self.assertEqual(self.sites(self.MF, self.BEQ | 1, NOP, self.SHL, self.ADD, self.MT), [4])


class RoundingMode(unittest.TestCase):
    def test_entry(self):
        self.assertEqual(rm_at([CVTWS, JR_RA, NOP], 0), "entry")

    def test_mips1_trunc(self):  # win32k bFToLTrunc: cfc1 t1; li t0,1; ctc1 t0; cvt.w.s; ctc1 t1
        w = [CFC1_T1, LI_T0_1, CTC1_T0, NOP, CVTWS, CTC1_T1, CVTWS, JR_RA, NOP]
        self.assertEqual(rm_at(w, 4), "RZ")
        self.assertEqual(rm_at(w, 6), "entry")

    def test_ctc1_zero(self):
        self.assertEqual(rm_at([CTC1_ZERO, CVTWD, JR_RA, NOP], 1), "RN")

    def test_and_minus4(self):  # msvcrt cosf: addiu at,zero,-4; and t0,t1,at; ctc1 t0
        w = [CFC1_T1, 0x2401FFFC, 0x01214024, CTC1_T0, CVTWS, JR_RA, NOP]
        self.assertEqual(rm_at(w, 4), "RN")

    def test_lui_and_ori(self):  # msvcrt fmodf: lui at,0xfffc; and t4,t3,at; ori t4,t4,1; ctc1 t4
        w = [0x444BF800, 0x3C01FFFC, 0x01616024, 0x358C0001, 0x44CCF800, CVTWD, JR_RA, NOP]
        self.assertEqual(rm_at(w, 5), "RZ")

    def test_merge(self):  # one path sets RZ, the other not: unknown after the join
        w = [0x10800003, NOP, LI_T0_1, CTC1_T0, CVTWS, JR_RA, NOP]  # beq a0,zero to index 4
        r = fpclass.rm_track(w, 0x1000)
        self.assertEqual(r[0x1000 + 16], "?")

    def test_likely_slot(self):  # the slot of a not-taken branch-likely does not run
        w = [CTC1_ZERO, 0x50800002, CTC1_T1, CVTWS, NOP, JR_RA, NOP]  # beql a0,zero,+2
        self.assertEqual(rm_at(w, 3), "RN")

    def test_second_entry(self):
        w = [CTC1_ZERO, CVTWS, JR_RA, NOP, CVTWS, JR_RA, NOP]
        self.assertEqual(rm_at(w, 4, entries=[0x1010]), "entry")


class Cabinet(unittest.TestCase):
    def test_roundtrip(self):
        data = bytes(range(256)) * 300 + zlib.compress(b"x" * 99999)
        c = cab.pack("test.dll", data, 0x2100, 0x7000, 0x20)
        self.assertEqual(cab.info(c)[:5], ("test.dll", len(data), 0x2100, 0x7000, 0x20))
        self.assertEqual(cab.unpack(c), data)


if __name__ == "__main__":
    unittest.main()
