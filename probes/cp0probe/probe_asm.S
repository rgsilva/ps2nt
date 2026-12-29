/* cp0probe: exception handler, TLB helpers and test stubs. */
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
FUNC(exc_entry)
	lui $26, %hi(KCTL)
	addiu $26, $26, %lo(KCTL)
	sq $8, 0x00($26)
	sq $9, 0x10($26)
	sq $10, 0x20($26)
	sq $11, 0x30($26)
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
	beqz $9, resume
	nop
	addiu $9, $27, -0x80
	beqz $9, resume
	addiu $9, $27, -0x100
	beqz $9, resume
	nop
	mfc0 $10, $13
	andi $11, $10, 0x7c
	bnez $11, notint
	nop
	/* interrupt: clear IE and EIE, return to EPC */
	mfc0 $10, $12
	lui $11, 1
	ori $11, $11, 1
	nor $11, $11, $0
	and $10, $10, $11
	mtc0 $10, $12
	sync.p
	b out
	nop
notint:
	lw $11, CTL_ACTION($26)
	addiu $9, $11, -ACT_TLBFIX
	bnez $9, resume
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
	b out
	nop
resume:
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
	b out
	nop
2:	mtc0 $10, $30
	sync.p
out:
	lq $8, 0x00($26)
	lq $9, 0x10($26)
	lq $10, 0x20($26)
	lq $11, 0x30($26)
	sync.p
	eret
	nop
END(exc_entry)

/* Flush without barriers: hangs at random on the real console. Kept for the preflight only. */
FUNC(flush_all_nosync)
	sync.l
	lui $12, 0x8000
	li $13, 64
1:	cache 0x14, 0($12)
	nop
	cache 0x14, 1($12)
	nop
	addiu $13, $13, -1
	nop
	bnez $13, 1b
	addiu $12, $12, 64
	sync.l
	lui $12, 0x8000
	li $13, 128
2:	cache 0x07, 0($12)
	nop
	cache 0x07, 1($12)
	nop
	addiu $13, $13, -1
	nop
	bnez $13, 2b
	addiu $12, $12, 64
	sync.p
	jr $31
	nop
END(flush_all_nosync)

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

/* u32 tlb_writerandom(const u32 *e): returns Random just before TLBWR */
FUNC(tlb_writerandom)
	mfc0 $12, $10
	lw $13, 0($4)
	mtc0 $13, $5
	lw $13, 4($4)
	mtc0 $13, $10
	lw $13, 8($4)
	mtc0 $13, $2
	lw $13, 12($4)
	mtc0 $13, $3
	sync.p
	mfc0 $2, $1
	tlbwr
	sync.p
	mtc0 $12, $10
	sync.p
	jr $31
	nop
END(tlb_writerandom)

/* u32 tlb_probe(u32 entryhi): returns Index */
FUNC(tlb_probe)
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
END(tlb_probe)

/* void random_samples(u32 *out, int n): back-to-back reads of Random */
FUNC(random_samples)
1:	mfc0 $12, $1
	sw $12, 0($4)
	addiu $5, $5, -1
	nop
	nop
	bnez $5, 1b
	addiu $4, $4, 4
	jr $31
	nop
END(random_samples)

/* ---- memory access stubs (cases 3-8) ---- */

/* u32 s_lw(u32 *a0) */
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

/* void s_sw(u32 *a0, u32 a1) */
FUNC(s_sw)
	SETRESUME
	.globl s_sw_i
s_sw_i:
	sw $5, 0($4)
	nop
9:	jr $31
	nop
END(s_sw)

/* u32 s_jalr(void *a0): calls a0, which returns a value in v0 */
FUNC(s_jalr)
	SETRESUME
	move $15, $31
	li $2, 0xdead0002
	jalr $4
	nop
9:	move $31, $15
	jr $31
	nop
END(s_jalr)

/* load/store in a branch delay slot; s_*_ds_br is the branch */
FUNC(s_lw_ds)
	SETRESUME
	li $2, 0xdead0003
	.globl s_lw_ds_br
s_lw_ds_br:
	beq $0, $0, 9f
	lw $2, 0($4)
	nop
9:	jr $31
	nop
END(s_lw_ds)

FUNC(s_sw_ds)
	SETRESUME
	.globl s_sw_ds_br
s_sw_ds_br:
	beq $0, $0, 9f
	sw $5, 0($4)
	nop
9:	jr $31
	nop
END(s_sw_ds)

/* access with Status.EXL already set; EPC preset to 0x0badec00 */
FUNC(s_lw_exl)
	SETRESUME
	li $2, 0xdead0004
	li $12, 0x0badec00
	mtc0 $12, $14
	mfc0 $12, $12
	ori $13, $12, 2
	mtc0 $13, $12
	sync.p
	lw $2, 0($4)
	nop
9:	mtc0 $12, $12
	sync.p
	jr $31
	nop
END(s_lw_exl)

FUNC(s_sw_exl)
	SETRESUME
	li $12, 0x0badec00
	mtc0 $12, $14
	mfc0 $12, $12
	ori $13, $12, 2
	mtc0 $13, $12
	sync.p
	sw $5, 0($4)
	nop
9:	mtc0 $12, $12
	sync.p
	jr $31
	nop
END(s_sw_exl)

/* u32 s_lw_asid(u32 *a0, u32 asid): load with EntryHi.ASID = a1. Call through kseg0. */
FUNC(s_lw_asid)
	SETRESUME
	li $2, 0xdead0005
	mfc0 $12, $10
	mtc0 $5, $10
	sync.p
	lw $2, 0($4)
	nop
9:	mtc0 $12, $10
	sync.p
	jr $31
	nop
END(s_lw_asid)

/* ---- instruction stubs: st_res[0..5] = $8, HI lo/hi, LO lo/hi, $9 ---- */
#define ISTUB(name, insn) \
FUNC(name); \
	SETRESUME; \
	li $8, 0x22222222; \
	li $9, 0x33333333; \
	li $12, 0x44444444; \
	mthi $12; \
	li $12, 0x55555555; \
	mtlo $12; \
	.globl name##_i; \
name##_i: \
	.word insn; \
	nop; \
9:	la $12, st_res; \
	sw $8, 0($12); \
	mfhi $13; \
	sw $13, 4($12); \
	dsrl32 $13, $13, 0; \
	sw $13, 8($12); \
	mflo $13; \
	sw $13, 12($12); \
	dsrl32 $13, $13, 0; \
	sw $13, 16($12); \
	sw $9, 20($12); \
	dsrl32 $13, $8, 0; \
	sw $13, 24($12); \
	jr $31; \
	nop; \
END(name)

/* $4 = memory, $5/$6 = operands */
ISTUB(s_ll,     0xc0880000)	/* ll   $8, 0($4) */
ISTUB(s_sc,     0xe0880000)	/* sc   $8, 0($4) */
ISTUB(s_lld,    0xd0880000)	/* lld  $8, 0($4) */
ISTUB(s_scd,    0xf0880000)	/* scd  $8, 0($4) */
ISTUB(s_dmult,  0x00a6001c)	/* dmult  $5, $6 */
ISTUB(s_dmultu, 0x00a6001d)	/* dmultu $5, $6 */
ISTUB(s_ddiv,   0x00a6001e)	/* ddiv   $5, $6 */
ISTUB(s_ddivu,  0x00a6001f)	/* ddivu  $5, $6 */
ISTUB(s_syscall, 0x0000000c)
ISTUB(s_break,  0x0000000d)
ISTUB(s_add_ov, 0x00a64020)	/* add $8, $5, $6 */
ISTUB(s_teq,    0x00000034)	/* teq $0, $0 */
ISTUB(s_adds_nocu, 0x46020800)	/* add.s $f0, $f1, $f2 */
ISTUB(s_addd_nocu, 0x46220800)	/* add.d $f0, $f1, $f2 */

/* ---- FPU stubs (CU1 = 1): st_res[0..15] = $f0..$f15, [16] = FCR31, [17],[18] = $9 lo/hi, [19..22] = mem ---- */
#define FSTUB(name, insn) \
FUNC(name); \
	SETRESUME; \
	li $12, 0x40300000; mtc1 $12, $f1; \
	li $12, 0x3f800000; mtc1 $12, $f2; \
	mtc1 $0, $f3; \
	li $12, 0xf00d0000; mtc1 $12, $f0; \
	addiu $12, $12, 4;  mtc1 $12, $f4; \
	addiu $12, $12, 1;  mtc1 $12, $f5; \
	addiu $12, $12, 1;  mtc1 $12, $f6; \
	addiu $12, $12, 1;  mtc1 $12, $f7; \
	addiu $12, $12, 1;  mtc1 $12, $f8; \
	addiu $12, $12, 1;  mtc1 $12, $f9; \
	addiu $12, $12, 1;  mtc1 $12, $f10; \
	addiu $12, $12, 1;  mtc1 $12, $f11; \
	addiu $12, $12, 1;  mtc1 $12, $f12; \
	addiu $12, $12, 1;  mtc1 $12, $f13; \
	addiu $12, $12, 1;  mtc1 $12, $f14; \
	addiu $12, $12, 1;  mtc1 $12, $f15; \
	ctc1 $0, $31; \
	li $8, 0x11223344; dsll32 $8, $8, 0; \
	li $12, 0x55667788; dsll32 $12, $12, 0; dsrl32 $12, $12, 0; or $8, $8, $12; \
	li $9, 0x99999999; \
	.globl name##_i; \
name##_i: \
	.word insn; \
	nop; \
9:	la $12, st_res; \
	mfc1 $13, $f0;  sw $13, 0($12); \
	mfc1 $13, $f1;  sw $13, 4($12); \
	mfc1 $13, $f2;  sw $13, 8($12); \
	mfc1 $13, $f3;  sw $13, 12($12); \
	mfc1 $13, $f4;  sw $13, 16($12); \
	mfc1 $13, $f5;  sw $13, 20($12); \
	mfc1 $13, $f6;  sw $13, 24($12); \
	mfc1 $13, $f7;  sw $13, 28($12); \
	mfc1 $13, $f8;  sw $13, 32($12); \
	mfc1 $13, $f9;  sw $13, 36($12); \
	mfc1 $13, $f10; sw $13, 40($12); \
	mfc1 $13, $f11; sw $13, 44($12); \
	mfc1 $13, $f12; sw $13, 48($12); \
	mfc1 $13, $f13; sw $13, 52($12); \
	mfc1 $13, $f14; sw $13, 56($12); \
	mfc1 $13, $f15; sw $13, 60($12); \
	cfc1 $13, $31;  sw $13, 64($12); \
	sw $9, 68($12); \
	dsrl32 $13, $9, 0; sw $13, 72($12); \
	jr $31; \
	nop; \
END(name)

/* $f1 = 2.75, $f2 = 1.0, $f3 = 0; $4 = memory; $8 = 0x1122334455667788 */
FSTUB(s_f_addd,   0x46220800)	/* add.d   $f0, $f1, $f2 */
FSTUB(s_f_ldc1,   0xd4840000)	/* ldc1    $f4, 0($4) */
FSTUB(s_f_sdc1,   0xf4840008)	/* sdc1    $f4, 8($4) */
FSTUB(s_f_dmtc1,  0x44a83000)	/* dmtc1   $8, $f6 */
FSTUB(s_f_dmfc1,  0x44293000)	/* dmfc1   $9, $f6 */
FSTUB(s_f_cvtds,  0x46000a21)	/* cvt.d.s $f8, $f1 */
FSTUB(s_f_ceqd,   0x46220832)	/* c.eq.d  $f1, $f2 */
FSTUB(s_f_truncws,0x46000a8d)	/* trunc.w.s $f10, $f1 */
FSTUB(s_f_sqrtd,  0x46201304)	/* sqrt.d  $f12, $f2 */
FSTUB(s_f_adds,   0x46020800)	/* add.s   $f0, $f1, $f2 (control) */

/* u32 s_f2_OP(u32 x, u32 y, u32 *fcr31): returns bits of x OP y (single) */
#define F2STUB(name, op) \
FUNC(name); \
	SETRESUME; \
	mtc1 $4, $f14; \
	mtc1 $5, $f15; \
	li $12, 0xf00df00d; \
	mtc1 $12, $f16; \
	ctc1 $0, $31; \
	op $f16, $f14, $f15; \
	nop; \
9:	mfc1 $2, $f16; \
	cfc1 $13, $31; \
	sw $13, 0($6); \
	jr $31; \
	nop; \
END(name)

F2STUB(s_f2_div, div.s)
F2STUB(s_f2_mul, mul.s)
F2STUB(s_f2_add, add.s)

/* ---- case 12 ---- */
FUNC(s_lw_unal)
	SETRESUME
	li $2, 0xdead0006
	.globl s_lw_unal_i
s_lw_unal_i:
	lw $2, 1($4)
	nop
9:	jr $31
	nop
END(s_lw_unal)

FUNC(s_sw_unal)
	SETRESUME
	.globl s_sw_unal_i
s_sw_unal_i:
	sw $5, 1($4)
	nop
9:	jr $31
	nop
END(s_sw_unal)

/* user mode (KSU=2) load from 0x80000000; needs CU0 to get back to kernel mode */
FUNC(s_user_kload)
	SETRESUME
	li $2, 0xdead0007
	mfc0 $12, $12
	ori $13, $12, 0x10
	mtc0 $13, $12
	sync.p
	lui $4, 0x8000
	.globl s_user_kload_i
s_user_kload_i:
	lw $2, 0($4)
	nop
9:	mtc0 $12, $12
	sync.p
	jr $31
	nop
END(s_user_kload)

/* ---- case 13: CACHE op N on $4, with full flush before and after; st_res = TagLo, TagHi ---- */
#define CSTUB(n) \
FUNC(s_cache_##n); \
	SETRESUME; \
	move $15, $31; \
	jal flush_all; \
	nop; \
	mtc0 $0, $28; \
	mtc0 $0, $29; \
	sync.p; \
	.globl s_cache_##n##_i; \
s_cache_##n##_i: \
	.word 0xbc800000 | (n << 16); \
	nop; \
	sync.p; \
9:	mfc0 $8, $28; \
	mfc0 $9, $29; \
	jal flush_all; \
	nop; \
	la $12, st_res; \
	sw $8, 0($12); \
	sw $9, 4($12); \
	move $31, $15; \
	jr $31; \
	nop; \
END(s_cache_##n)

CSTUB(0)
CSTUB(1)
CSTUB(2)
CSTUB(3)
CSTUB(4)
CSTUB(5)
CSTUB(6)
CSTUB(7)
CSTUB(8)
CSTUB(9)
CSTUB(10)
CSTUB(11)
CSTUB(12)
CSTUB(13)
CSTUB(14)
CSTUB(15)
CSTUB(16)
CSTUB(17)
CSTUB(18)
CSTUB(19)
CSTUB(20)
CSTUB(21)
CSTUB(22)
CSTUB(23)
CSTUB(24)
CSTUB(25)
CSTUB(26)
CSTUB(27)
CSTUB(28)
CSTUB(29)
CSTUB(30)
CSTUB(31)

	.data
	.p2align 2
	.globl cache_stubs
cache_stubs:
	.word s_cache_0, s_cache_1, s_cache_2, s_cache_3, s_cache_4, s_cache_5, s_cache_6, s_cache_7
	.word s_cache_8, s_cache_9, s_cache_10, s_cache_11, s_cache_12, s_cache_13, s_cache_14, s_cache_15
	.word s_cache_16, s_cache_17, s_cache_18, s_cache_19, s_cache_20, s_cache_21, s_cache_22, s_cache_23
	.word s_cache_24, s_cache_25, s_cache_26, s_cache_27, s_cache_28, s_cache_29, s_cache_30, s_cache_31
	.globl cache_stubs_i
cache_stubs_i:
	.word s_cache_0_i, s_cache_1_i, s_cache_2_i, s_cache_3_i, s_cache_4_i, s_cache_5_i, s_cache_6_i, s_cache_7_i
	.word s_cache_8_i, s_cache_9_i, s_cache_10_i, s_cache_11_i, s_cache_12_i, s_cache_13_i, s_cache_14_i, s_cache_15_i
	.word s_cache_16_i, s_cache_17_i, s_cache_18_i, s_cache_19_i, s_cache_20_i, s_cache_21_i, s_cache_22_i, s_cache_23_i
	.word s_cache_24_i, s_cache_25_i, s_cache_26_i, s_cache_27_i, s_cache_28_i, s_cache_29_i, s_cache_30_i, s_cache_31_i
	.text

/* ---- case 14: CP0 register access ---- */
#define RSTUB(n) \
FUNC(s_mfc0_##n); \
	SETRESUME; \
	li $2, 0xdeadc0de; \
	.globl s_mfc0_##n##_i; \
s_mfc0_##n##_i: \
	mfc0 $2, $n; \
	nop; \
9:	jr $31; \
	nop; \
END(s_mfc0_##n)

RSTUB(7)
RSTUB(17)
RSTUB(18)
RSTUB(19)
RSTUB(20)
RSTUB(21)
RSTUB(22)
RSTUB(23)
RSTUB(26)
RSTUB(27)
RSTUB(31)

/* u32 s_wr_reg_N(u32 v): write v to CP0 reg N, read back, restore. Call through kseg0. */
#define WSTUB(n) \
FUNC(s_wr_reg_##n); \
	mfc0 $12, $n; \
	mtc0 $4, $n; \
	sync.p; \
	mfc0 $2, $n; \
	mtc0 $12, $n; \
	sync.p; \
	jr $31; \
	nop; \
END(s_wr_reg_##n)

WSTUB(2)
WSTUB(3)
WSTUB(4)
WSTUB(5)
WSTUB(10)

/* u32 s_status_or(u32 bits): Status |= bits, read back, restore */
FUNC(s_status_or)
	mfc0 $12, $12
	or $13, $12, $4
	mtc0 $13, $12
	sync.p
	mfc0 $2, $12
	mtc0 $12, $12
	sync.p
	jr $31
	nop
END(s_status_or)

/* ifetch target code, copied into a test page */
	.globl ifetch_code
ifetch_code:
	jr $31
	addiu $2, $0, 0x1234
