/* setjmp/longjmp of our own (msvcrt's need its frame layout and unwind data).
   jmp_buf: s0-s7, s8, sp, ra, then f20-f31 in the --float single build. */
	.set noreorder
	.text
	.globl setjmp
	.ent setjmp
setjmp:
	sw $16, 0($4)
	sw $17, 4($4)
	sw $18, 8($4)
	sw $19, 12($4)
	sw $20, 16($4)
	sw $21, 20($4)
	sw $22, 24($4)
	sw $23, 28($4)
	sw $30, 32($4)
	sw $29, 36($4)
	sw $31, 40($4)
#ifdef __mips_hard_float
	swc1 $f20, 44($4)
	swc1 $f21, 48($4)
	swc1 $f22, 52($4)
	swc1 $f23, 56($4)
	swc1 $f24, 60($4)
	swc1 $f25, 64($4)
	swc1 $f26, 68($4)
	swc1 $f27, 72($4)
	swc1 $f28, 76($4)
	swc1 $f29, 80($4)
	swc1 $f30, 84($4)
	swc1 $f31, 88($4)
#endif
	jr $31
	move $2, $0
	.end setjmp

	.globl longjmp
	.ent longjmp
longjmp:
	lw $16, 0($4)
	lw $17, 4($4)
	lw $18, 8($4)
	lw $19, 12($4)
	lw $20, 16($4)
	lw $21, 20($4)
	lw $22, 24($4)
	lw $23, 28($4)
	lw $30, 32($4)
	lw $8, 36($4)
	lw $31, 40($4)
#ifdef __mips_hard_float
	lwc1 $f20, 44($4)
	lwc1 $f21, 48($4)
	lwc1 $f22, 52($4)
	lwc1 $f23, 56($4)
	lwc1 $f24, 60($4)
	lwc1 $f25, 64($4)
	lwc1 $f26, 68($4)
	lwc1 $f27, 72($4)
	lwc1 $f28, 76($4)
	lwc1 $f29, 80($4)
	lwc1 $f30, 84($4)
	lwc1 $f31, 88($4)
#endif
	bne $5, $0, 1f
	move $2, $5
	li $2, 1
1:	jr $31
	move $29, $8
	.end longjmp
