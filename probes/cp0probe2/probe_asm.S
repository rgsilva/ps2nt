/* cp0probe2: exception handlers, TLB helpers and test stubs. */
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

/* Common handler. Entered from the vector stubs at kseg0; $27 = vector offset.
   st/ld: instructions that save and restore $8-$11 (sq/lq or sd/ld). */
.macro HANDLER name, st, ld
	.p2align 6
	.globl \name
	.ent \name
\name:
	lui $26, %hi(KCTL)
	addiu $26, $26, %lo(KCTL)
	\st $8, 0x00($26)
	\st $9, 0x10($26)
	\st $10, 0x20($26)
	\st $11, 0x30($26)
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
	beqz $9, \name\()_resume
	nop
	addiu $9, $27, -0x80
	beqz $9, \name\()_resume
	addiu $9, $27, -0x100
	beqz $9, \name\()_resume
	nop
	mfc0 $10, $13
	andi $11, $10, 0x7c
	bnez $11, \name\()_notint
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
	beqz $9, \name\()_resume
	nop
	b \name\()_out
	nop
\name\()_notint:
	lw $11, CTL_ACTION($26)
	addiu $9, $11, -ACT_TLBFIX
	bnez $9, \name\()_resume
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
	b \name\()_out
	nop
\name\()_resume:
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
	b \name\()_out
	nop
2:	mtc0 $10, $30
	sync.p
\name\()_out:
	\ld $8, 0x00($26)
	\ld $9, 0x10($26)
	\ld $10, 0x20($26)
	\ld $11, 0x30($26)
	sync.p
	eret
	nop
	.end \name
.endm

HANDLER exc_entry, sq, lq
HANDLER exc_entry64, sd, ld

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

/* u32 s_lw(u32 a0): load with exception catch */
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

/* ---- case 20: software interrupts ---- */

/* u32 s_cause_wr(u32 v): Cause = v, read back. Call through kseg0. */
FUNC(s_cause_wr)
	mtc0 $4, $13
	sync.p
	mfc0 $2, $13
	jr $31
	nop
END(s_cause_wr)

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

/* u32 h_nt_swi(u32 level, u32 st_on, u32 st_off): Status = st_on, NT KiRequestSoftwareInterrupt(level),
   16 nops, Status = st_off; returns Cause */
FUNC(h_nt_swi)
	SETRESUME
	move $15, $31
	move $14, $6
	mtc0 $5, $12
	sync.p
	jal nt_swi
	nop
	.rept 16
	nop
	.endr
	mtc0 $14, $12
	sync.p
9:	mfc0 $2, $13
	move $31, $15
	jr $31
	nop
END(h_nt_swi)

/* ---- case 21: CP0 hazards without sync.p ---- */

/* u32 h_st_N(u32 v): Status = v, N nops, read Status. No sync. */
.macro HST name, nops
FUNC(\name)
	mtc0 $4, $12
	.rept \nops
	nop
	.endr
	mfc0 $2, $12
	sync.p
	jr $31
	nop
END(\name)
.endm
HST h_st_0, 0
HST h_st_1, 1
HST h_st_2, 2
HST h_st_3, 3

/* u32 h_tlb_*(u32 *p): p = {lo0, lo1, hi, idx, va, mask}. Writes the CP0 registers
   (lo0 or EntryHi last), TLBWI at once, N nops, lw from va. Returns 0xdead0101 on an exception. */
.macro HTLB name, last, nops
FUNC(\name)
	SETRESUME
	li $2, 0xdead0101
	lw $12, 20($4)
	mtc0 $12, $5
	lw $12, 12($4)
	mtc0 $12, $0
	lw $13, 16($4)
	.if \last == 0
	lw $12, 8($4)
	mtc0 $12, $10
	lw $12, 4($4)
	mtc0 $12, $3
	lw $12, 0($4)
	mtc0 $12, $2
	.else
	lw $12, 4($4)
	mtc0 $12, $3
	lw $12, 0($4)
	mtc0 $12, $2
	lw $12, 8($4)
	mtc0 $12, $10
	.endif
	tlbwi
	.rept \nops
	nop
	.endr
	lw $2, 0($13)
	nop
9:	sync.p
	jr $31
	nop
END(\name)
.endm
HTLB h_tlb_lo_0, 0, 0
HTLB h_tlb_lo_1, 0, 1
HTLB h_tlb_lo_2, 0, 2
HTLB h_tlb_hi_0, 1, 0
HTLB h_tlb_hi_1, 1, 1
HTLB h_tlb_hi_2, 1, 2

/* Sets all entry registers from p, then sync.p. Uses $12. */
#define SETREGS \
	lw $12, 20($4); mtc0 $12, $5; \
	lw $12, 12($4); mtc0 $12, $0; \
	lw $12, 8($4);  mtc0 $12, $10; \
	lw $12, 4($4);  mtc0 $12, $3; \
	lw $12, 0($4);  mtc0 $12, $2; \
	sync.p

/* u32 h_wr_r_N(u32 *p): TLBWI, N nops, TLBR, sync.p, read EntryLo0 */
.macro HWRR name, nops
FUNC(\name)
	SETREGS
	tlbwi
	.rept \nops
	nop
	.endr
	tlbr
	sync.p
	mfc0 $2, $2
	jr $31
	nop
END(\name)
.endm
HWRR h_wr_r_0, 0
HWRR h_wr_r_1, 1
HWRR h_wr_r_2, 2

/* u32 h_r_mf_N(u32 *p): Index = p.idx, EntryLo0 = p.lo1, sync.p, TLBR, N nops, read EntryLo0 */
.macro HRMF name, nops
FUNC(\name)
	lw $12, 12($4)
	mtc0 $12, $0
	lw $12, 4($4)
	mtc0 $12, $2
	sync.p
	tlbr
	.rept \nops
	nop
	.endr
	mfc0 $2, $2
	sync.p
	jr $31
	nop
END(\name)
.endm
HRMF h_r_mf_0, 0
HRMF h_r_mf_1, 1
HRMF h_r_mf_2, 2

/* u32 h_wr_p_N(u32 *p): TLBWI, N nops, TLBP, sync.p, read Index */
.macro HWRP name, nops
FUNC(\name)
	SETREGS
	tlbwi
	.rept \nops
	nop
	.endr
	tlbp
	sync.p
	mfc0 $2, $0
	jr $31
	nop
END(\name)
.endm
HWRP h_wr_p_0, 0
HWRP h_wr_p_1, 1
HWRP h_wr_p_2, 2

/* u32 h_ehi_p_N(u32 hi): EntryHi = hi, N nops, TLBP, sync.p, read Index */
.macro HEHIP name, nops
FUNC(\name)
	mtc0 $0, $0
	sync.p
	mtc0 $4, $10
	.rept \nops
	nop
	.endr
	tlbp
	sync.p
	mfc0 $2, $0
	jr $31
	nop
END(\name)
.endm
HEHIP h_ehi_p_0, 0
HEHIP h_ehi_p_1, 1
HEHIP h_ehi_p_2, 2
HEHIP h_ehi_p_3, 3

/* u32 h_p_mf_N(u32 hi): EntryHi = hi, Index = 5, sync.p, TLBP, N nops, read Index */
.macro HPMF name, nops
FUNC(\name)
	li $12, 5
	mtc0 $12, $0
	mtc0 $4, $10
	sync.p
	tlbp
	.rept \nops
	nop
	.endr
	mfc0 $2, $0
	sync.p
	jr $31
	nop
END(\name)
.endm
HPMF h_p_mf_0, 0
HPMF h_p_mf_1, 1
HPMF h_p_mf_2, 2

/* void h_irq_on(u32 st_on, u32 st_off): Status = st_on, 16 nops, Status = st_off */
FUNC(h_irq_on)
	SETRESUME
	.globl h_irq_on_m
h_irq_on_m:
	mtc0 $4, $12
	.rept 16
	nop
	.endr
	mtc0 $5, $12
	sync.p
9:	jr $31
	nop
END(h_irq_on)

/* u32 h_irq_off(u32 st_on, u32 st_off, u32 k): Compare = Count + k, Status = st_on, 24 nops,
   Status = st_off (h_irq_off_m), 8 nops. Returns Cause read just before st_on. */
FUNC(h_irq_off)
	SETRESUME
	mfc0 $12, $9
	addu $12, $12, $6
	mtc0 $12, $11
	sync.p
	mfc0 $3, $13
	mtc0 $4, $12
	.rept 24
	nop
	.endr
	.globl h_irq_off_m
h_irq_off_m:
	mtc0 $5, $12
	.rept 8
	nop
	.endr
	sync.p
9:	move $2, $3
	jr $31
	nop
END(h_irq_off)

/* u32 h_eret_N(void): EPC = 1f (synced), EXL = 1, EPC = 2f, N nops, ERET.
   Returns 1 (old EPC used) or 2 (new EPC used). */
.macro HERET name, nops
FUNC(\name)
	SETRESUME
	li $2, 0xdead0303
	mfc0 $12, $12
	ori $13, $12, 2
	la $15, 1f
	mtc0 $15, $14
	sync.p
	mtc0 $13, $12
	sync.p
	la $15, 2f
	mtc0 $15, $14
	.rept \nops
	nop
	.endr
	eret
	nop
	b 9f
	nop
1:	b 9f
	li $2, 1
2:	li $2, 2
9:	mtc0 $12, $12
	sync.p
	jr $31
	nop
END(\name)
.endm
HERET h_eret_0, 0
HERET h_eret_1, 1
HERET h_eret_2, 2

/* NT KiServiceExit tail: mtc0 k0,Status (EXL); mtc0 k1,EPC; nop; nop; eret */
FUNC(h_eret_nt)
	SETRESUME
	li $2, 0xdead0303
	mfc0 $12, $12
	la $15, 1f
	mtc0 $15, $14
	sync.p
	ori $26, $12, 2
	la $27, 2f
	mtc0 $26, $12
	mtc0 $27, $14
	nop
	nop
	eret
	nop
	b 9f
	nop
1:	b 9f
	li $2, 1
2:	li $2, 2
9:	mtc0 $12, $12
	sync.p
	jr $31
	nop
END(h_eret_nt)

/* u32 h_cu_*(void): Status.CU1 set to the other value (synced), then to `on`, N nops, FP insn.
   Returns 1 if the FP insn ran without an exception. */
.macro HCU name, on, nops, insn
FUNC(\name)
	SETRESUME
	li $2, 0
	mfc0 $12, $12
	lui $13, 0x2000
	or $14, $12, $13
	nor $13, $13, $0
	and $13, $12, $13
	.if \on
	mtc0 $13, $12
	sync.p
	mtc0 $14, $12
	.else
	mtc0 $14, $12
	sync.p
	mtc0 $13, $12
	.endif
	.rept \nops
	nop
	.endr
	.globl \name\()_i
\name\()_i:
	\insn
	li $2, 1
	nop
9:	mtc0 $12, $12
	sync.p
	jr $31
	nop
END(\name)
.endm
HCU h_cu_on_0, 1, 0, "mtc1 $0, $f0"
HCU h_cu_on_1, 1, 1, "mtc1 $0, $f0"
HCU h_cu_on_2, 1, 2, "mtc1 $0, $f0"
HCU h_cu_on_a, 1, 0, "add.s $f0, $f0, $f0"
HCU h_cu_off_0, 0, 0, "mtc1 $0, $f0"
HCU h_cu_off_1, 0, 1, "mtc1 $0, $f0"
HCU h_cu_off_2, 0, 2, "mtc1 $0, $f0"
HCU h_cu_off_a, 0, 0, "add.s $f0, $f0, $f0"

/* u32 h_user(void): Status.KSU = user (h_user_m), then 6 loads from 0x80000000.
   Call from kuseg; needs CU0. */
FUNC(h_user)
	SETRESUME
	li $2, 0
	lui $4, 0x8000
	mfc0 $12, $12
	ori $13, $12, 0x10
	.globl h_user_m
h_user_m:
	mtc0 $13, $12
	lw $3, 0($4)
	lw $3, 0($4)
	lw $3, 0($4)
	lw $3, 0($4)
	lw $3, 0($4)
	lw $3, 0($4)
	li $2, 0x77
	nop
9:	mtc0 $12, $12
	sync.p
	jr $31
	nop
END(h_user)

/* u32 h_nt_fill(u32 *pte, u32 va): NT KeFillEntryTb(pte, va), then lw 0x10(va) */
FUNC(h_nt_fill)
	SETRESUME
	move $15, $31
	move $14, $5
	li $2, 0xdead0202
	jal nt_fill
	nop
	lw $2, 0x10($14)
	nop
9:	move $31, $15
	jr $31
	nop
END(h_nt_fill)

/* u32 h_nt_flush(u32 va): NT KiFlushSingleTb(x, va), then lw 0x10(va) */
FUNC(h_nt_flush)
	SETRESUME
	move $15, $31
	move $5, $4
	move $14, $4
	li $2, 0xdead0202
	jal nt_flush
	nop
	lw $2, 0x10($14)
	nop
9:	move $31, $15
	jr $31
	nop
END(h_nt_flush)

/* ---- case 23 ---- */

/* u32 s_bev(void): Status |= BEV, read back, restore. No memory access in between. Call through kseg0. */
FUNC(s_bev)
	sync.l
	mfc0 $12, $12
	lui $13, 0x40
	or $13, $12, $13
	mtc0 $13, $12
	sync.p
	mfc0 $2, $12
	mtc0 $12, $12
	sync.p
	jr $31
	nop
END(s_bev)

/* ---- case 24: 128-bit state ---- */
	.data
	.p2align 4
r128_save:
	.space 64
	.text

/* void s_r128_*(u32 *in, u32 *out): in = 10 x 128 bits for $8,$9,$12,$13,$16,$17,$26,$27,HI,LO;
   in[40] = SA source. Runs insn (break or nop). out = same 10 registers after, out[40] = SA. */
.macro HR128 name, insn
FUNC(\name)
	SETRESUME
	la $14, r128_save
	sq $16, 0($14)
	sq $17, 16($14)
	sq $31, 32($14)
	move $15, $5
	lq $14, 128($4)
	pmthi $14
	lq $14, 144($4)
	pmtlo $14
	lw $14, 160($4)
	mtsa $14
	lq $8, 0($4)
	lq $9, 16($4)
	lq $12, 32($4)
	lq $13, 48($4)
	lq $16, 64($4)
	lq $17, 80($4)
	lq $26, 96($4)
	lq $27, 112($4)
	.globl \name\()_i
\name\()_i:
	\insn
	nop
9:	sq $8, 0($15)
	sq $9, 16($15)
	sq $12, 32($15)
	sq $13, 48($15)
	sq $16, 64($15)
	sq $17, 80($15)
	sq $26, 96($15)
	sq $27, 112($15)
	pmfhi $14
	sq $14, 128($15)
	pmflo $14
	sq $14, 144($15)
	mfsa $14
	sw $14, 160($15)
	la $14, r128_save
	lq $16, 0($14)
	lq $17, 16($14)
	lq $31, 32($14)
	jr $31
	nop
END(\name)
.endm
HR128 s_r128_exc, break
HR128 s_r128_noexc, nop

/* void s_ins_*(u32 *in, u32 *out): $12 = in[0..3], $13 = in[4..7] (lq), HI/LO = in[8..15],
   mem64 at in[16..17]; run insn; out[0..3] = $12 (sq) */
.macro HINS name, insn
FUNC(\name)
	lq $14, 32($4)
	pmthi $14
	lq $14, 48($4)
	pmtlo $14
	lq $12, 0($4)
	lq $13, 16($4)
	\insn
	nop
	sq $12, 0($5)
	jr $31
	nop
END(\name)
.endm
HINS s_ins_ld, "ld $12, 64($4)"
HINS s_ins_lw, "lw $12, 64($4)"
HINS s_ins_lui, "lui $12, 0x8000"
HINS s_ins_addiu, "addiu $12, $0, -1"
HINS s_ins_addu, "addu $12, $13, $13"
HINS s_ins_daddu, "daddu $12, $13, $0"
HINS s_ins_or, "or $12, $13, $0"
HINS s_ins_sll, "sll $12, $13, 1"
HINS s_ins_dsll32, "dsll32 $12, $13, 0"
HINS s_ins_mfhi, "mfhi $12"
HINS s_ins_mfc0, "mfc0 $12, $15"
HINS s_ins_lq, "lq $12, 64($4)"
HINS s_ins_addu1, "addu $12, $12, $0"

/* void s_mul_*(u32 *in, u32, u32, u32 *out): HI:HI1 / LO:LO1 = in[8..15], $5 = in[16], $6 = in[17],
   $12 = in[0..3]; run insn; out = HI:HI1, LO:LO1, $12 (128 bits each) */
.macro HMUL name, insn
FUNC(\name)
	lq $14, 32($4)
	pmthi $14
	lq $14, 48($4)
	pmtlo $14
	lq $12, 0($4)
	lw $5, 64($4)
	lw $6, 68($4)
	\insn
	nop
	nop
	nop
	nop
	pmfhi $14
	sq $14, 0($7)
	pmflo $14
	sq $14, 16($7)
	sq $12, 32($7)
	jr $31
	nop
END(\name)
.endm
HMUL s_mul_mult, "mult $5, $6"
HMUL s_mul_mult3, "mult $12, $5, $6"
HMUL s_mul_multu, "multu $5, $6"
HMUL s_mul_mult1, "mult1 $5, $6"
HMUL s_mul_div, "div $0, $5, $6"
HMUL s_mul_div1, "div1 $0, $5, $6"
HMUL s_mul_mthi, "mthi $5"
HMUL s_mul_madd, "madd $5, $6"

/* ---- case 25 ---- */

/* u32 s_count_wr(u32 v): Count = v, read Count back at once (after sync.p) */
FUNC(s_count_wr)
	mtc0 $4, $9
	sync.p
	mfc0 $2, $9
	jr $31
	nop
END(s_count_wr)

/* ---- case 27 ---- */

/* u32 s_taglo_wr(u32 v) / s_taghi_wr: write, read back, write 0 */
FUNC(s_taglo_wr)
	mtc0 $4, $28
	sync.p
	mfc0 $2, $28
	mtc0 $0, $28
	sync.p
	jr $31
	nop
END(s_taglo_wr)

FUNC(s_taghi_wr)
	mtc0 $4, $29
	sync.p
	mfc0 $2, $29
	mtc0 $0, $29
	sync.p
	jr $31
	nop
END(s_taghi_wr)

/* void s_dmfc0_N(u32 *out): dmfc0 $2, $N; out[0] = low, out[1] = high */
.macro HDMF name, reg
FUNC(\name)
	SETRESUME
	li $2, 0x5555
	dsll32 $2, $2, 0
	ori $2, $2, 0x6666
	.globl \name\()_i
\name\()_i:
	.word 0x40220000 | (\reg << 11)	/* dmfc0 $2, $reg */
	nop
9:	sw $2, 0($4)
	dsrl32 $2, $2, 0
	sw $2, 4($4)
	jr $31
	nop
END(\name)
.endm
HDMF s_dmfc0_12, 12
HDMF s_dmfc0_14, 14
HDMF s_dmfc0_20, 20

#ifdef RESREG
/* void s_resreg_N(u32 *out): Config with BPE toggled -> reg N, read Config and reg N, restore Config.
   out[0] = Config before, out[1] = Config after, out[2] = reg N after. Call through kseg0. */
.macro HRES name, reg
FUNC(\name)
	sync.l
	mfc0 $12, $16
	sw $12, 0($4)
	xori $13, $12, 0x1000
	sync.l
	mtc0 $13, $\reg
	sync.p
	mfc0 $14, $16
	mfc0 $15, $\reg
	mtc0 $12, $16
	sync.p
	sw $14, 4($4)
	sw $15, 8($4)
	jr $31
	nop
END(\name)
.endm
HRES s_resreg_17, 17
HRES s_resreg_18, 18
HRES s_resreg_19, 19
#endif

/* ---- case 22: CACHE without barriers ---- */

/* void c_dx(int runs): D index WBINV (0x14) over 64 sets x 2 ways, `runs` times.
   variant: 0 = sync.l after each op, 1 = sync.l once before each pass, 2 = no sync */
.macro CDX name, variant
FUNC(\name)
1:	lui $12, 0x8000
	li $13, 64
	.if \variant == 1
	sync.l
	.endif
2:	cache 0x14, 0($12)
	.if \variant == 0
	sync.l
	.endif
	cache 0x14, 1($12)
	.if \variant == 0
	sync.l
	.endif
	addiu $13, $13, -1
	bnez $13, 2b
	addiu $12, $12, 64
	addiu $4, $4, -1
	bgtz $4, 1b
	nop
	sync.l
	jr $31
	nop
END(\name)
.endm
CDX c_dx_sync, 0
CDX c_dx_before, 1
CDX c_dx_none, 2

/* void c_ix(int runs): I index invalidate (0x07) over 128 sets x 2 ways.
   variant: 0 = sync.p after each op, 2 = no sync */
.macro CIX name, variant
FUNC(\name)
1:	lui $12, 0x8000
	li $13, 128
2:	cache 0x07, 0($12)
	.if \variant == 0
	sync.p
	.endif
	cache 0x07, 1($12)
	.if \variant == 0
	sync.p
	.endif
	addiu $13, $13, -1
	bnez $13, 2b
	addiu $12, $12, 64
	addiu $4, $4, -1
	bgtz $4, 1b
	nop
	sync.p
	jr $31
	nop
END(\name)
.endm
CIX c_ix_sync, 0
CIX c_ix_none, 2

/* void c_hit_OP(int runs, u32 addr): CACHE OP on addr, 128 times per run, no sync */
.macro CHIT name, op
FUNC(\name)
1:	li $13, 128
2:	cache \op, 0($5)
	addiu $13, $13, -1
	bnez $13, 2b
	nop
	addiu $4, $4, -1
	bgtz $4, 1b
	nop
	sync.l
	sync.p
	jr $31
	nop
END(\name)
.endm
CHIT c_hit_18, 0x18
CHIT c_hit_1a, 0x1a
CHIT c_hit_0b, 0x0b

/* target line for IHIN: one 64-byte line of code that is never run */
	.p2align 6
	.globl c_iline
c_iline:
	.rept 16
	nop
	.endr
