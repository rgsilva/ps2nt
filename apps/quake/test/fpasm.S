/* fptest helpers: fill all 32 FP registers from a seed, keep them over a spin or a call, check. */
	.set noreorder
	.text
/* int fp_spin(unsigned seed, unsigned spins): mismatching registers after the spin (f0-f31) */
	.globl fp_spin
	.ent fp_spin
fp_spin:
	addiu $sp, $sp, -64
	swc1 $f20, 0($sp)
	swc1 $f21, 4($sp)
	swc1 $f22, 8($sp)
	swc1 $f23, 12($sp)
	swc1 $f24, 16($sp)
	swc1 $f25, 20($sp)
	swc1 $f26, 24($sp)
	swc1 $f27, 28($sp)
	swc1 $f28, 32($sp)
	swc1 $f29, 36($sp)
	swc1 $f30, 40($sp)
	swc1 $f31, 44($sp)
	lui $9, 0x0101
	ori $9, $9, 0x0101
	move $8, $4
	.irp r,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	mtc1 $8, $f\r
	addu $8, $8, $9
	.endr
1:	addiu $5, $5, -1
	nop
	nop
	nop
	nop
	bne $5, $0, 1b
	nop
	move $2, $0
	move $8, $4
	.irp r,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	mfc1 $10, $f\r
	xor $10, $10, $8
	sltu $10, $0, $10
	addu $2, $2, $10
	addu $8, $8, $9
	.endr
	lwc1 $f20, 0($sp)
	lwc1 $f21, 4($sp)
	lwc1 $f22, 8($sp)
	lwc1 $f23, 12($sp)
	lwc1 $f24, 16($sp)
	lwc1 $f25, 20($sp)
	lwc1 $f26, 24($sp)
	lwc1 $f27, 28($sp)
	lwc1 $f28, 32($sp)
	lwc1 $f29, 36($sp)
	lwc1 $f30, 40($sp)
	lwc1 $f31, 44($sp)
	jr $31
	addiu $sp, $sp, 64
	.end fp_spin

/* int fp_call(unsigned seed, void (*fn)(void)): fill f20-f31, call fn, mismatches in f20-f31 */
	.globl fp_call
	.ent fp_call
fp_call:
	addiu $sp, $sp, -80
	sw $31, 76($sp)
	sw $16, 72($sp)
	sw $17, 68($sp)
	swc1 $f20, 16($sp)
	swc1 $f21, 20($sp)
	swc1 $f22, 24($sp)
	swc1 $f23, 28($sp)
	swc1 $f24, 32($sp)
	swc1 $f25, 36($sp)
	swc1 $f26, 40($sp)
	swc1 $f27, 44($sp)
	swc1 $f28, 48($sp)
	swc1 $f29, 52($sp)
	swc1 $f30, 56($sp)
	swc1 $f31, 60($sp)
	move $16, $4
	lui $17, 0x0101
	ori $17, $17, 0x0101
	move $8, $4
	.irp r,20,21,22,23,24,25,26,27,28,29,30,31
	mtc1 $8, $f\r
	addu $8, $8, $17
	.endr
	jalr $5
	nop
	move $2, $0
	move $8, $16
	.irp r,20,21,22,23,24,25,26,27,28,29,30,31
	mfc1 $10, $f\r
	xor $10, $10, $8
	sltu $10, $0, $10
	addu $2, $2, $10
	addu $8, $8, $17
	.endr
	lwc1 $f20, 16($sp)
	lwc1 $f21, 20($sp)
	lwc1 $f22, 24($sp)
	lwc1 $f23, 28($sp)
	lwc1 $f24, 32($sp)
	lwc1 $f25, 36($sp)
	lwc1 $f26, 40($sp)
	lwc1 $f27, 44($sp)
	lwc1 $f28, 48($sp)
	lwc1 $f29, 52($sp)
	lwc1 $f30, 56($sp)
	lwc1 $f31, 60($sp)
	lw $17, 68($sp)
	lw $16, 72($sp)
	lw $31, 76($sp)
	jr $31
	addiu $sp, $sp, 80
	.end fp_call

/* unsigned fp_fcr(int n): cfc1 $0 (n = 0) or $31 */
	.globl fp_fcr
	.ent fp_fcr
fp_fcr:
	bne $4, $0, 1f
	nop
	cfc1 $2, $0
	jr $31
	nop
1:	cfc1 $2, $31
	jr $31
	nop
	.end fp_fcr
