/* cp0probe3: exception handler, loop runner, TLB helpers and test stubs. */
#include "probe.h"

	.set noreorder
	.set noat

#define KCTL (exc_ctl + 0x80000000)

/* Every stub: set the resume address to local label 9, then run. */
#define SETRESUME	\
	la $25, exc_ctl; \
	la $24, 9f; \
	sw $24, CTL_RESUME($25)

#define FUNC(name) .globl name; .ent name; name:
#define END(name) .end name

	.text

/* Common handler. Entered from the vector stubs at kseg0; $27 = vector offset. */
	.p2align 6
	.globl exc_entry
	.ent exc_entry
exc_entry:
	lui $26, %hi(KCTL)
	addiu $26, $26, %lo(KCTL)
	sq $8, 0x00($26)
	sq $9, 0x10($26)
	sq $10, 0x20($26)
	sq $11, 0x30($26)
	mfc0 $10, $9
	sw $10, CTL_CNT($26)
	lw $8, CTL_N($26)
	sltiu $9, $8, NLOG
	beqz $9, 1f
	sll $9, $8, 5
	addu $9, $9, $26
	sw $27, CTL_LOG+0($9)
	mfc0 $10, $13
	sw $10, CTL_LOG+4($9)
	mfc0 $10, $14
	sw $10, CTL_LOG+8($9)
	mfc0 $10, $8
	sw $10, CTL_LOG+12($9)
	mfc0 $10, $10
	sw $10, CTL_LOG+16($9)
	mfc0 $10, $4
	sw $10, CTL_LOG+20($9)
	mfc0 $10, $12
	sw $10, CTL_LOG+24($9)
	mfc0 $10, $30
	sw $10, CTL_LOG+28($9)
1:	addiu $8, $8, 1
	sw $8, CTL_N($26)
	lw $9, CTL_LIMIT($26)
	sltu $9, $8, $9
	beqz $9, h_resume
	nop
	addiu $9, $27, -0x80
	beqz $9, h_resume
	addiu $9, $27, -0x100
	beqz $9, h_resume
	nop
	mfc0 $10, $13
	andi $11, $10, 0x7c
	bnez $11, h_notint
	nop
	lw $11, CTL_ACTION($26)
	addiu $9, $11, -ACT_IRQONCE
	beqz $9, h_irqonce
	addiu $9, $11, -ACT_IRQCOUNT
	beqz $9, h_irqcount
	nop
	/* interrupt: clear IE and EIE, clear Cause.IP0/IP1 */
	mfc0 $10, $12
	lui $11, 1
	ori $11, $11, 1
	nor $11, $11, $0
	and $10, $10, $11
	mtc0 $10, $12
	sync.p
	mfc0 $10, $13
	li $11, ~0x300
	and $10, $10, $11
	mtc0 $10, $13
	sync.p
	lw $11, CTL_ACTION($26)
	addiu $9, $11, -ACT_IRQRESUME
	beqz $9, h_resume
	nop
	b h_out
	nop
h_irqonce:
	li $9, ACT_IRQRESUME
	sw $9, CTL_ACTION($26)
h_rearm:
	mfc0 $10, $9
	lw $9, CTL_WD($26)
	addu $10, $10, $9
	mtc0 $10, $11
	sync.p
	b h_out
	nop
h_irqcount:
	mfc0 $10, $12
	lw $9, CTL_STAND($26)
	and $9, $9, $10
	sw $9, CTL_STAND($26)
	lw $9, CTL_STOR($26)
	or $9, $9, $10
	sw $9, CTL_STOR($26)
	lw $9, CTL_INTCACK($26)
	beqz $9, h_rearm
	lui $10, 0xb001
	sw $9, -0x1000($10)	/* INTC_STAT 0xb000f000 */
	lw $9, -0x1000($10)
	sync.l
	b h_rearm
	nop
h_notint:
	lw $11, CTL_ACTION($26)
	addiu $9, $11, -ACT_TLBFIX
	bnez $9, h_resume
	nop
	/* one TLB fix, then retry the instruction */
	sw $0, CTL_ACTION($26)
	lw $10, CTL_FIX_MASK($26)
	mtc0 $10, $5
	lw $10, CTL_FIX_HI($26)
	mtc0 $10, $10
	lw $10, CTL_FIX_LO0($26)
	mtc0 $10, $2
	lw $10, CTL_FIX_LO1($26)
	mtc0 $10, $3
	lw $10, CTL_FIX_IDX($26)
	mtc0 $10, $0
	sync.p
	tlbwi
	sync.p
	lw $10, CTL_FIXED($26)
	addiu $10, $10, 1
	sw $10, CTL_FIXED($26)
	b h_out
	nop
h_resume:
	lw $10, CTL_RESUME($26)
	bnez $10, 3f
	nop
	/* no resume address: unexpected exception, report it from C */
	lui $8, %hi(panic_regs)
	addiu $8, $8, %lo(panic_regs)
	sw $31, 0($8)
	sw $29, 4($8)
	sw $27, 8($8)
	lui $29, %hi(panic_stack + 0x3ff0)
	addiu $29, $29, %lo(panic_stack + 0x3ff0)
	lui $25, %hi(c_panic)
	addiu $25, $25, %lo(c_panic)
	jr $25
	nop
3:
	addiu $9, $27, -0x80
	beqz $9, 2f
	addiu $9, $27, -0x100
	beqz $9, 2f
	nop
	mtc0 $10, $14
	sync.p
	b h_out
	nop
2:	mtc0 $10, $30
	sync.p
h_out:
	lq $8, 0x00($26)
	lq $9, 0x10($26)
	lq $10, 0x20($26)
	lq $11, 0x30($26)
	sync.p
	eret
	nop
	.end exc_entry

/* Write back and invalidate the whole D cache, invalidate the whole I cache.
   sync.l / sync.p around every CACHE op. Uses $12,$13. */
FUNC(flush_all)
	lui $12, 0x8000
	li $13, 64
1:	sync.l
	cache 0x14, 0($12)
	sync.l
	cache 0x14, 1($12)
	sync.l
	addiu $13, $13, -1
	bnez $13, 1b
	addiu $12, $12, 64
	lui $12, 0x8000
	li $13, 128
2:	sync.p
	cache 0x07, 0($12)
	sync.p
	cache 0x07, 1($12)
	sync.p
	addiu $13, $13, -1
	bnez $13, 2b
	addiu $12, $12, 64
	jr $31
	nop
END(flush_all)

/* BTAC flush: CACHE 0x0c (BFH) with sync.p before and after. Uses $8. */
FUNC(s_bfh)
	lui $8, 0x8000
	sync.p
	.word 0xbd0c0000	/* cache 0x0c, 0($8) */
	sync.p
	jr $31
	nop
END(s_bfh)

/* TLB helpers. Entry layout: {pagemask, entryhi, lo0, lo1}. EntryHi is kept. */
FUNC(tlb_read)
	mfc0 $12, $10
	mtc0 $4, $0
	sync.p
	tlbr
	sync.p
	mfc0 $13, $5
	sw $13, 0($5)
	mfc0 $13, $10
	sw $13, 4($5)
	mfc0 $13, $2
	sw $13, 8($5)
	mfc0 $13, $3
	sw $13, 12($5)
	mtc0 $12, $10
	sync.p
	jr $31
	nop
END(tlb_read)

FUNC(tlb_write)
	mfc0 $12, $10
	lw $13, 0($5)
	mtc0 $13, $5
	lw $13, 4($5)
	mtc0 $13, $10
	lw $13, 8($5)
	mtc0 $13, $2
	lw $13, 12($5)
	mtc0 $13, $3
	mtc0 $4, $0
	sync.p
	tlbwi
	sync.p
	mtc0 $12, $10
	sync.p
	jr $31
	nop
END(tlb_write)

/* u32 s_lw(u32 a): load with exception catch */
FUNC(s_lw)
	SETRESUME
	li $2, 0xdead0001
	.globl s_lw_i
s_lw_i:
	lw $2, 0($4)
	nop
9:	jr $31
	nop
END(s_lw)

/* u32 s_sw(u32 a, u32 v): store with exception catch; returns 1 if done */
FUNC(s_sw)
	SETRESUME
	li $2, 0
	sw $5, 0($4)
	li $2, 1
	nop
9:	jr $31
	nop
END(s_sw)

/* u32 s_status_wr(u32 v): Status = v, read back, restore. Call through kseg0. */
FUNC(s_status_wr)
	mfc0 $12, $12
	mtc0 $4, $12
	sync.p
	mfc0 $2, $12
	mtc0 $12, $12
	sync.p
	jr $31
	nop
END(s_status_wr)

/* u32 s_config_wr(u32 v): Config = v, read back. Call through kseg1. */
FUNC(s_config_wr)
	sync.l
	sync.p
	mtc0 $4, $16
	sync.p
	mfc0 $2, $16
	jr $31
	nop
END(s_config_wr)

/* ---- case 30: loop runner ----
   lt_in[32]: registers $1-$24, $30 before the call; lt_out[32]: the same after.
   lt_par: [0] call address ($25), [1] Status during the run, [2] Compare = Count + [2] before (0: not set). */
	.data
	.p2align 4
	.globl lt_in
lt_in:	.space 128
	.globl lt_out
lt_out:	.space 128
	.globl lt_par
lt_par:	.space 16
lt_save:
	.space 208
	.text

FUNC(lt_run)
	SETRESUME
	la $8, lt_save
	sq $16, 0($8)
	sq $17, 16($8)
	sq $18, 32($8)
	sq $19, 48($8)
	sq $20, 64($8)
	sq $21, 80($8)
	sq $22, 96($8)
	sq $23, 112($8)
	sq $28, 128($8)
	sq $29, 144($8)
	sq $30, 160($8)
	sq $31, 176($8)
	mfc0 $9, $12
	sw $9, 192($8)
	la $10, lt_par
	lw $11, 8($10)
	beqz $11, 1f
	nop
	mfc0 $12, $9
	addu $12, $12, $11
	mtc0 $12, $11
	sync.p
1:	lw $11, 4($10)
	mtc0 $11, $12
	sync.p
	la $31, lt_in
	lw $25, 256($31)
	lw $1, 4($31)
	lw $2, 8($31)
	lw $3, 12($31)
	lw $4, 16($31)
	lw $5, 20($31)
	lw $6, 24($31)
	lw $7, 28($31)
	lw $8, 32($31)
	lw $9, 36($31)
	lw $10, 40($31)
	lw $11, 44($31)
	lw $12, 48($31)
	lw $13, 52($31)
	lw $14, 56($31)
	lw $15, 60($31)
	lw $16, 64($31)
	lw $17, 68($31)
	lw $18, 72($31)
	lw $19, 76($31)
	lw $20, 80($31)
	lw $21, 84($31)
	lw $22, 88($31)
	lw $23, 92($31)
	lw $24, 96($31)
	lw $30, 120($31)
	jalr $25
	nop
9:	lui $31, %hi(lt_out)
	addiu $31, $31, %lo(lt_out)
	sw $1, 4($31)
	sw $2, 8($31)
	sw $3, 12($31)
	sw $4, 16($31)
	sw $5, 20($31)
	sw $6, 24($31)
	sw $7, 28($31)
	sw $8, 32($31)
	sw $9, 36($31)
	sw $10, 40($31)
	sw $11, 44($31)
	sw $12, 48($31)
	sw $13, 52($31)
	sw $14, 56($31)
	sw $15, 60($31)
	sw $16, 64($31)
	sw $17, 68($31)
	sw $18, 72($31)
	sw $19, 76($31)
	sw $20, 80($31)
	sw $21, 84($31)
	sw $22, 88($31)
	sw $23, 92($31)
	sw $24, 96($31)
	sw $25, 100($31)
	sw $30, 120($31)
	la $8, lt_save
	lw $9, 192($8)
	mtc0 $9, $12
	sync.p
	lq $16, 0($8)
	lq $17, 16($8)
	lq $18, 32($8)
	lq $19, 48($8)
	lq $20, 64($8)
	lq $21, 80($8)
	lq $22, 96($8)
	lq $23, 112($8)
	lq $28, 128($8)
	lq $29, 144($8)
	lq $30, 160($8)
	lq $31, 176($8)
	jr $31
	nop
END(lt_run)

/* ---- case 31: CP0 regs 17-19 ---- */

/* void s_rd16_19(u32 *out): Config, reg 17, 18, 19 */
FUNC(s_rd16_19)
	mfc0 $12, $17
	sw $12, 4($4)
	mfc0 $12, $18
	sw $12, 8($4)
	mfc0 $12, $19
	sw $12, 12($4)
	mfc0 $12, $16
	sw $12, 0($4)
	jr $31
	nop
END(s_rd16_19)

/* u32 s_resw_N(u32 v, u32 *out): reg N = v; out = {Config before, Config after, reg N after};
   Config restored at once. Returns Config at the end. Call through kseg1. */
.macro HRESW name, reg
FUNC(\name)
	sync.l
	sync.p
	mfc0 $12, $16
	mtc0 $4, $\reg
	sync.p
	mfc0 $14, $16
	mfc0 $15, $\reg
	mtc0 $12, $16
	sync.p
	sw $12, 0($5)
	sw $14, 4($5)
	sw $15, 8($5)
	mfc0 $2, $16
	jr $31
	nop
END(\name)
.endm
HRESW s_resw_17, 17
HRESW s_resw_18, 18
HRESW s_resw_19, 19

/* ---- case 32, 37: u32 s_cpN_wr(u32 v): reg N = v, read back, restore. Call through kseg0. ---- */
.macro HCP0 name, reg
FUNC(\name)
	mfc0 $12, $\reg
	mtc0 $4, $\reg
	sync.p
	mfc0 $2, $\reg
	mtc0 $12, $\reg
	sync.p
	jr $31
	nop
END(\name)
.endm
HCP0 s_cp0_wr, 0
HCP0 s_cp1_wr, 1
HCP0 s_cp2_wr, 2
HCP0 s_cp3_wr, 3
HCP0 s_cp4_wr, 4
HCP0 s_cp5_wr, 5
HCP0 s_cp6_wr, 6
HCP0 s_cp8_wr, 8
HCP0 s_cp10_wr, 10
HCP0 s_cp11_wr, 11
HCP0 s_cp14_wr, 14
HCP0 s_cp15_wr, 15
HCP0 s_cp28_wr, 28
HCP0 s_cp29_wr, 29
HCP0 s_cp30_wr, 30

/* u32 s_wired_rand(u32 v): Wired = v, read Random, restore Wired */
FUNC(s_wired_rand)
	mfc0 $12, $6
	mtc0 $4, $6
	sync.p
	mfc0 $2, $1
	mtc0 $12, $6
	sync.p
	jr $31
	nop
END(s_wired_rand)

/* void s_pcr_rd(u32 *out): PCCR (mfps 0), PCR0, PCR1 (mfpc), BPC (mfbpc) */
FUNC(s_pcr_rd)
	SETRESUME
	.word 0x400cc800	/* mfps $12, 0 */
	sw $12, 0($4)
	.word 0x400cc801	/* mfpc $12, 0 */
	sw $12, 4($4)
	.word 0x400cc803	/* mfpc $12, 1 */
	sw $12, 8($4)
	.word 0x400cc000	/* mfbpc $12 */
	sw $12, 12($4)
9:	jr $31
	nop
END(s_pcr_rd)

/* u32 s_cmp0(u32 *out): Count = Compare = 0 (as KiSystemBegin), read Cause at once, after 16 and 100 nops;
   Compare = Count + 16, Cause after 32 nops. out[0..3] = Cause values. Count restored to old + elapsed. */
FUNC(s_cmp0)
	mfc0 $12, $9
	mtc0 $0, $9
	mtc0 $0, $11
	sync.p
	mfc0 $13, $13
	sw $13, 0($4)
	.rept 16
	nop
	.endr
	mfc0 $13, $13
	sw $13, 4($4)
	.rept 100
	nop
	.endr
	mfc0 $13, $13
	sw $13, 8($4)
	mfc0 $14, $9
	addiu $14, $14, 16
	mtc0 $14, $11
	sync.p
	.rept 32
	nop
	.endr
	mfc0 $13, $13
	sw $13, 12($4)
	mfc0 $14, $9
	addu $12, $12, $14
	mtc0 $12, $9
	sync.p
	jr $31
	nop
END(s_cmp0)

/* ---- case 33: EI/DI ---- */
/* u32 s_ei/s_di(u32 st): Status = st (may be user mode), ei/di, read Status, restore.
   Returns 0xdead0033 on an exception. Call through kuseg. */
.macro HEIDI name, insn
FUNC(\name)
	SETRESUME
	li $2, 0xdead0033
	mfc0 $12, $12
	mtc0 $4, $12
	sync.p
	.globl \name\()_i
\name\()_i:
	.word \insn
	sync.p
	mfc0 $2, $12
	nop
9:	mtc0 $12, $12
	sync.p
	jr $31
	nop
END(\name)
.endm
HEIDI s_ei, 0x42000038
HEIDI s_di, 0x42000039

/* ---- case 34: FPU ---- */
#define CU1_ON \
	mfc0 $12, $12; \
	lui $13, 0x2000; \
	or $13, $12, $13; \
	mtc0 $13, $12; \
	sync.p

/* u32 s_fcr31_wr(u32 v): FCR31 = v, read back, restore. 0xdead0034 on an exception. */
FUNC(s_fcr31_wr)
	SETRESUME
	li $2, 0xdead0034
	CU1_ON
	cfc1 $14, $31
	nop
	.globl s_fcr31_wr_i
s_fcr31_wr_i:
	ctc1 $4, $31
	nop
	nop
	cfc1 $2, $31
	nop
9:	ctc1 $14, $31
	nop
	mtc0 $12, $12
	sync.p
	jr $31
	nop
END(s_fcr31_wr)

/* u32 s_fcr0(void) */
FUNC(s_fcr0)
	CU1_ON
	cfc1 $2, $0
	nop
	mtc0 $12, $12
	sync.p
	jr $31
	nop
END(s_fcr0)

/* u32 s_fp_X(u32 *io): io = {FCR31 in, a ($f0), b ($f1), result ($f2), FCR31 after}. Returns 1 if no exception. */
.macro HFP name, insn
FUNC(\name)
	SETRESUME
	li $2, 0
	CU1_ON
	cfc1 $14, $31
	lw $8, 0($4)
	ctc1 $8, $31
	lw $8, 4($4)
	mtc1 $8, $f0
	lw $8, 8($4)
	mtc1 $8, $f1
	lui $8, 0x7fba
	mtc1 $8, $f2
	nop
	nop
	.globl \name\()_i
\name\()_i:
	\insn
	nop
	nop
	mfc1 $8, $f2
	sw $8, 12($4)
	cfc1 $8, $31
	sw $8, 16($4)
	li $2, 1
9:	ctc1 $14, $31
	nop
	mtc0 $12, $12
	sync.p
	jr $31
	nop
END(\name)
.endm
HFP s_fp_add, "add.s $f2, $f0, $f1"
HFP s_fp_mul, "mul.s $f2, $f0, $f1"
HFP s_fp_div, "div.s $f2, $f0, $f1"
HFP s_fp_sqrt, "sqrt.s $f2, $f1"
HFP s_fp_cvtw, "cvt.w.s $f2, $f0"
HFP s_fp_cvts, "cvt.s.w $f2, $f0"

/* ---- case 35: COP2/COP3/MMI ---- */
/* u32 s_cop_X(u32 st, u32 *buf): Status = st, one opcode, restore. Returns 1 if it ran. Call through kuseg. */
.macro HCOP name, insn
FUNC(\name)
	SETRESUME
	li $2, 0
	mfc0 $12, $12
	mtc0 $4, $12
	sync.p
	.globl \name\()_i
\name\()_i:
	.word \insn
	nop
	li $2, 1
9:	mtc0 $12, $12
	sync.p
	jr $31
	nop
END(\name)
.endm
HCOP s_cop_qmfc2, 0x48230000	/* qmfc2 $3, $vf0 */
HCOP s_cop_cfc2, 0x48430000	/* cfc2 $3, $vi0 */
HCOP s_cop_vnop, 0x4a0002ff	/* vnop */
HCOP s_cop_sqc2, 0xf8a00000	/* sqc2 $vf0, 0($5) */
#ifdef RISKY
HCOP s_cop_cop3, 0x4c000000	/* COP3 opcode space */
#endif

/* u32 s_mmi(u32 st, u32 *io): Status = st; io[32..47] = paddw(io[0..3], io[4..7]), io[48..63] = pextlw; restore.
   Returns 1 if it ran. Call through kuseg. */
FUNC(s_mmi)
	SETRESUME
	li $2, 0
	lq $8, 0($5)
	lq $9, 16($5)
	mfc0 $12, $12
	mtc0 $4, $12
	sync.p
	.globl s_mmi_i
s_mmi_i:
	paddw $10, $8, $9
	pextlw $11, $8, $9
	li $2, 1
	nop
9:	mtc0 $12, $12
	sync.p
	sq $10, 32($5)
	sq $11, 48($5)
	jr $31
	nop
END(s_mmi)

/* ---- case 36 ---- */
/* u32 s_tlbp(u32 hi): EntryHi = hi, TLBP, Index; EntryHi restored */
FUNC(s_tlbp)
	mfc0 $12, $10
	mtc0 $4, $10
	sync.p
	tlbp
	sync.p
	mfc0 $2, $0
	mtc0 $12, $10
	sync.p
	jr $31
	nop
END(s_tlbp)
