/* fpcall_dd(fn, &a, &b, &r): r = fn(a, b) for double fn(double, double) (o32: $f12, $f14 -> $f0).
   fpcall_ff(fn, &a, &b, &r): the same for float fn(float, float) and float fn(float).
   Doubles move as two words (FR = 0 pairs): ldc1/sdc1 would trap.
   fpodd(op, &in, &out): copies the double at in to out through the pair $f12:$f13, with one
   64-bit move that names the odd register: op 0 dmfc1, 1 dmtc1, 2 ldc1, 3 sdc1. */
	.set noreorder
	.text
	.globl fpcall_dd
	.ent fpcall_dd
fpcall_dd:
	addiu $sp, $sp, -24
	sw $ra, 20($sp)
	sw $a3, 16($sp)
	move $t9, $a0
	.word 0xc4ac0000	/* lwc1 $f12, 0($a1) */
	.word 0xc4ad0004	/* lwc1 $f13, 4($a1) */
	.word 0xc4ce0000	/* lwc1 $f14, 0($a2) */
	.word 0xc4cf0004	/* lwc1 $f15, 4($a2) */
	jalr $t9
	nop
	lw $a3, 16($sp)
	.word 0xe4e00000	/* swc1 $f0, 0($a3) */
	.word 0xe4e10004	/* swc1 $f1, 4($a3) */
	lw $ra, 20($sp)
	jr $ra
	addiu $sp, $sp, 24
	.end fpcall_dd

	.globl fpcall_ff
	.ent fpcall_ff
fpcall_ff:
	addiu $sp, $sp, -24
	sw $ra, 20($sp)
	sw $a3, 16($sp)
	move $t9, $a0
	.word 0xc4ac0000	/* lwc1 $f12, 0($a1) */
	.word 0xc4ce0000	/* lwc1 $f14, 0($a2) */
	jalr $t9
	nop
	lw $a3, 16($sp)
	.word 0xe4e00000	/* swc1 $f0, 0($a3) */
	lw $ra, 20($sp)
	jr $ra
	addiu $sp, $sp, 24
	.end fpcall_ff

	.globl fpodd
	.ent fpodd
fpodd:
	.word 0xc4ac0000	/* lwc1 $f12, 0($a1) */
	.word 0xc4ad0004	/* lwc1 $f13, 4($a1) */
	beqz $a0, 1f
	addiu $a0, $a0, -1
	beqz $a0, 2f
	addiu $a0, $a0, -1
	beqz $a0, 3f
	nop
	jr $ra
	.word 0xf4cd0000	/* sdc1 $f13, 0($a2) */
1:	.word 0x44286800	/* dmfc1 $t0, $f13 */
	jr $ra
	.word 0xfcc80000	/* sd $t0, 0($a2) */
2:	.word 0xdca80000	/* ld $t0, 0($a1) */
	.word 0x44806000	/* mtc1 $zero, $f12 */
	.word 0x44806800	/* mtc1 $zero, $f13 */
	.word 0x44a86800	/* dmtc1 $t0, $f13 */
	b 4f
	nop
3:	.word 0x44806000	/* mtc1 $zero, $f12 */
	.word 0x44806800	/* mtc1 $zero, $f13 */
	.word 0xd4ad0000	/* ldc1 $f13, 0($a1) */
4:	.word 0xe4cc0000	/* swc1 $f12, 0($a2) */
	jr $ra
	.word 0xe4cd0004	/* swc1 $f13, 4($a2) */
	.end fpodd
