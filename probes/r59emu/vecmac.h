/* Assembly macros for the generated test vectors (vec_gen.S) and the hand-written tests. */
#ifndef VECMAC_H
#define VECMAC_H
#include "vio.h"

/* An instruction that must trap. SELFTRAP: a break, with the real word in .data.r59tab. */
#ifdef SELFTRAP
#define EMU(w) 777: .word 0x0000000d; .pushsection .data.r59tab, "aw"; .word 777b, (w); .popsection
#else
#define EMU(w) .word (w)
#endif

#define TAB_BEGIN(name) .pushsection .data.r59tab, "aw"; .globl name##_start; name##_start: .popsection
#define TAB_END(name) .pushsection .data.r59tab, "aw"; .globl name##_end; name##_end: .popsection

/* a0 = struct vio *: save callee-saved registers, load the whole register file, sp = vio */
.macro VPRO
	sd $16, VIO_SAVE+0($4)
	sd $17, VIO_SAVE+8($4)
	sd $18, VIO_SAVE+16($4)
	sd $19, VIO_SAVE+24($4)
	sd $20, VIO_SAVE+32($4)
	sd $21, VIO_SAVE+40($4)
	sd $22, VIO_SAVE+48($4)
	sd $23, VIO_SAVE+56($4)
	sd $28, VIO_SAVE+64($4)
	sd $30, VIO_SAVE+72($4)
	sd $31, VIO_SAVE+80($4)
	sd $29, VIO_SAVE+88($4)
	move $29, $4
	.irp n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	lwc1 $f\n, VIO_FPR+4*\n($29)
	.endr
	lw $8, VIO_FCSR($29)
	ctc1 $8, $31
	ld $8, VIO_HI($29)
	mthi $8
	ld $8, VIO_LO($29)
	mtlo $8
	.irp n, 1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,28,30,31
	ld $\n, VIO_GPR+8*\n($29)
	.endr
.endm

/* store the register file into the vio, restore the caller, return */
.macro VEPI
	.irp n, 1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,28,30,31
	sd $\n, VIO_GPR+8*\n($29)
	.endr
	mfhi $8
	sd $8, VIO_HI($29)
	mflo $8
	sd $8, VIO_LO($29)
	.irp n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	swc1 $f\n, VIO_FPR+4*\n($29)
	.endr
	cfc1 $8, $31
	sw $8, VIO_FCSR($29)
	ld $16, VIO_SAVE+0($29)
	ld $17, VIO_SAVE+8($29)
	ld $18, VIO_SAVE+16($29)
	ld $19, VIO_SAVE+24($29)
	ld $20, VIO_SAVE+32($29)
	ld $21, VIO_SAVE+40($29)
	ld $22, VIO_SAVE+48($29)
	ld $23, VIO_SAVE+56($29)
	ld $28, VIO_SAVE+64($29)
	ld $30, VIO_SAVE+72($29)
	ld $31, VIO_SAVE+80($29)
	ld $29, VIO_SAVE+88($29)
	jr $31
	nop
.endm

/* memory FP mode: Status with CU1 = 0 around the instruction */
.macro MEMON
	lw $26, VIO_STOFF($29)
	mtc0 $26, $12
	sync.p
.endm
.macro MEMOFF
	lw $26, VIO_STON($29)
	mtc0 $26, $12
	sync.p
.endm
#endif
