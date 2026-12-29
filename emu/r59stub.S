/* r59emu entry stub for the R5900 general exception vector (0x80000180).
 *
 * r59emu_vector: put it at the vector, or jump to it from the vector with k0/k1 only.
 * Not ExcCode 10/11: link cleared, result = NOTMINE, jump to *r59emu_next (k0/k1 lost).
 * ExcCode 10/11: all GPRs (128 bits each, sq), HI/LO, HI1/LO1 and the CP0 values go to
 * r59emu_frame0, then r59emu_handle runs on r59emu_stack with EXL still 1.
 *   HANDLED: everything is restored, EPC = frame.epc, ERET.
 *   else:    link cleared, everything is restored, jump to *r59emu_next (k0/k1 lost);
 *            frame.result / raise_* tell the next handler what to deliver.
 * The firmware sets r59emu_frame0.st (and .fpu) and r59emu_next before it installs the vector.
 * Guest k0/k1 are not kept (the exception may clobber them anyway).
 *
 * R59EMU_ALIAS: added to data addresses (0x80000000 runs a kuseg-linked test through kseg0).
 * R59EMU_SELFTRAP: ExcCode 9 (break) is taken as RI too (test only).
 * R59EMU_TIMING: the C handler is *r59emu_fn (test only). */
#include "r59emu.h"

#ifndef R59EMU_ALIAS
#define R59EMU_ALIAS 0
#endif
#define K(sym) (sym + R59EMU_ALIAS)
#define STACK_SIZE 4096

	.set noreorder
	.set noat

	.bss
	.p2align 6
	.globl r59emu_frame0
r59emu_frame0:
	.space R59EMU_F_SIZE
	.p2align 4
	.globl r59emu_stack
r59emu_stack:
	.space STACK_SIZE
r59emu_stack_top:

	.data
	.p2align 2
	.globl r59emu_next
r59emu_next:
	.word 0

	.text
	.p2align 4
	.globl r59emu_vector
	.ent r59emu_vector
r59emu_vector:
	mfc0 $26, $13
	nop
	andi $26, $26, 0x7c
	xori $27, $26, (10 << 2)
	beqz $27, r59emu_save
	xori $27, $26, (11 << 2)
	beqz $27, r59emu_save
#ifdef R59EMU_SELFTRAP
	xori $27, $26, (9 << 2)
	beqz $27, r59emu_save
#endif
	nop
	lui $27, %hi(K(r59emu_frame0))
	addiu $27, $27, %lo(K(r59emu_frame0))
	addiu $26, $0, R59EMU_NOTMINE
	sw $26, R59EMU_F_RESULT($27)
	lw $26, R59EMU_F_ST($27)
	sw $0, 0($26)
	lui $26, %hi(K(r59emu_next))
	lw $26, %lo(K(r59emu_next))($26)
	jr $26
	nop

	.globl r59emu_save
r59emu_save:
	lui $26, %hi(K(r59emu_frame0 + R59EMU_F_PRE))
	sw $0, %lo(K(r59emu_frame0 + R59EMU_F_PRE))($26)
	mfc0 $27, $13
	.globl r59emu_save1
r59emu_save1: /* from r59fast.S: k1 = Cause, frame.pre set */
	lui $26, %hi(K(r59emu_frame0))
	addiu $26, $26, %lo(K(r59emu_frame0))
	sq $0, 0x000($26)
	sq $1, 0x010($26)
	sq $2, 0x020($26)
	sq $3, 0x030($26)
	sq $4, 0x040($26)
	sq $5, 0x050($26)
	sq $6, 0x060($26)
	sq $7, 0x070($26)
	sq $8, 0x080($26)
	sq $9, 0x090($26)
	sq $10, 0x0a0($26)
	sq $11, 0x0b0($26)
	sq $12, 0x0c0($26)
	sq $13, 0x0d0($26)
	sq $14, 0x0e0($26)
	sq $15, 0x0f0($26)
	sq $16, 0x100($26)
	sq $17, 0x110($26)
	sq $18, 0x120($26)
	sq $19, 0x130($26)
	sq $20, 0x140($26)
	sq $21, 0x150($26)
	sq $22, 0x160($26)
	sq $23, 0x170($26)
	sq $24, 0x180($26)
	sq $25, 0x190($26)
	sq $0, 0x1a0($26)
	sq $0, 0x1b0($26)
	sq $28, 0x1c0($26)
	sq $29, 0x1d0($26)
	sq $30, 0x1e0($26)
	sq $31, 0x1f0($26)
	mfhi $8
	sd $8, R59EMU_F_HI($26)
	mflo $8
	sd $8, R59EMU_F_LO($26)
	mfhi1 $8
	sd $8, R59EMU_F_HI1($26)
	mflo1 $8
	sd $8, R59EMU_F_LO1($26)
	mfc0 $8, $14
	sw $8, R59EMU_F_EPC($26)
	move $8, $27
#ifdef R59EMU_SELFTRAP
	andi $9, $8, 0x7c
	xori $9, $9, (9 << 2)
	bnez $9, 1f
	nop
	xori $8, $8, ((9 ^ 10) << 2)
1:
#endif
	sw $8, R59EMU_F_CAUSE($26)
	mfc0 $8, $12
	sw $8, R59EMU_F_STATUS($26)
	mfc0 $8, $8
	sw $8, R59EMU_F_BADV($26)
	lui $29, %hi(K(r59emu_stack_top))
	addiu $29, $29, %lo(K(r59emu_stack_top))
	addiu $29, $29, -16
	move $4, $26
#ifdef R59EMU_TIMING
	lui $25, %hi(K(r59emu_fn))      /* test only: another handler (cost split) */
	lw $25, %lo(K(r59emu_fn))($25)
	jalr $25
	nop
#else
	jal r59emu_handle
	nop
#endif
	lui $26, %hi(K(r59emu_frame0))
	addiu $26, $26, %lo(K(r59emu_frame0))
	bnez $2, 2f
	nop
	lw $8, R59EMU_F_EPC($26)
	mtc0 $8, $14
	sync.p
	jal r59emu_restore
	nop
	sync.p
	eret
	nop
2:	lw $8, R59EMU_F_ST($26)
	sw $0, 0($8)
	jal r59emu_restore
	nop
	lui $26, %hi(K(r59emu_next))
	lw $26, %lo(K(r59emu_next))($26)
	jr $26
	nop
	.end r59emu_vector

/* Reloads everything from r59emu_frame0 ($26 = frame); returns through $27. */
	.ent r59emu_restore
r59emu_restore:
	move $27, $31
	ld $8, R59EMU_F_HI($26)
	mthi $8
	ld $8, R59EMU_F_LO($26)
	mtlo $8
	ld $8, R59EMU_F_HI1($26)
	mthi1 $8
	ld $8, R59EMU_F_LO1($26)
	mtlo1 $8
	lq $1, 0x010($26)
	lq $2, 0x020($26)
	lq $3, 0x030($26)
	lq $4, 0x040($26)
	lq $5, 0x050($26)
	lq $6, 0x060($26)
	lq $7, 0x070($26)
	lq $8, 0x080($26)
	lq $9, 0x090($26)
	lq $10, 0x0a0($26)
	lq $11, 0x0b0($26)
	lq $12, 0x0c0($26)
	lq $13, 0x0d0($26)
	lq $14, 0x0e0($26)
	lq $15, 0x0f0($26)
	lq $16, 0x100($26)
	lq $17, 0x110($26)
	lq $18, 0x120($26)
	lq $19, 0x130($26)
	lq $20, 0x140($26)
	lq $21, 0x150($26)
	lq $22, 0x160($26)
	lq $23, 0x170($26)
	lq $24, 0x180($26)
	lq $25, 0x190($26)
	lq $28, 0x1c0($26)
	lq $29, 0x1d0($26)
	lq $30, 0x1e0($26)
	lq $31, 0x1f0($26)
	jr $27
	nop
	.end r59emu_restore

/* ---- hardware FP access (CU1 = 1). Tables of 8-byte entries, used by r59fast.S too:
 * jr $31; mfc1 $2, $fn / mtc1 $2, $fn ---- */
	.p2align 4
	.globl r59emu_hw_getfpr
	.ent r59emu_hw_getfpr
r59emu_hw_getfpr:
	andi $4, $4, 31
	sll $4, $4, 3
	lui $8, %hi(K(r59emu_mfc1_tab))
	addu $8, $8, $4
	addiu $8, $8, %lo(K(r59emu_mfc1_tab))
	jr $8
	nop
	.end r59emu_hw_getfpr

	.globl r59emu_hw_setfpr
	.ent r59emu_hw_setfpr
r59emu_hw_setfpr:
	andi $4, $4, 31
	sll $4, $4, 3
	lui $8, %hi(K(r59emu_mtc1_tab))
	addu $8, $8, $4
	addiu $8, $8, %lo(K(r59emu_mtc1_tab))
	jr $8
	move $2, $5
	.end r59emu_hw_setfpr

	.p2align 3
	.globl r59emu_mfc1_tab
r59emu_mfc1_tab:
	.irp n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	jr $31
	mfc1 $2, $f\n
	.endr
	.globl r59emu_mtc1_tab
r59emu_mtc1_tab:
	.irp n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	jr $31
	mtc1 $2, $f\n
	.endr

	.globl r59emu_hw_getfcsr
	.ent r59emu_hw_getfcsr
r59emu_hw_getfcsr:
	cfc1 $2, $31
	jr $31
	nop
	.end r59emu_hw_getfcsr

	.globl r59emu_hw_setfcsr
	.ent r59emu_hw_setfcsr
r59emu_hw_setfcsr:
	ctc1 $4, $31
	jr $31
	nop
	.end r59emu_hw_setfcsr
