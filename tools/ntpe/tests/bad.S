/* Code that ntcheck must reject: one case per function. */
	.set	noreorder
	.text
	.globl	BadEntry
	.ent	BadEntry
	.type	BadEntry, @function
BadEntry:
	jr	$31
	nop
	.end	BadEntry
	.size	BadEntry, . - BadEntry

	.ent	BadShortLoop
	.type	BadShortLoop, @function
BadShortLoop:                   /* 3-instruction loop, filled delay slot */
1:	addiu	$4, $4, -1
	bnez	$4, 1b
	addiu	$5, $5, 4
	jr	$31
	nop
	.end	BadShortLoop
	.size	BadShortLoop, . - BadShortLoop

	.ent	BadInsns
	.type	BadInsns, @function
	.set	mips3
BadInsns:
	ll	$2, 0($4)
	ld	$3, 0($4)
	dmult	$2, $3
	.word	0xc4800000      /* lwc1 $f0,0($4) */
	move	$26, $2
	addiu	$28, $28, 4
	jr	$31
	nop
	.set	mips0
	.end	BadInsns
	.size	BadInsns, . - BadInsns

	.ent	BadFrame
	.type	BadFrame, @function
BadFrame:
	addiu	$29, $29, -32
	sw	$31, 28($29)
	addiu	$29, $29, -16   /* sp change in the body */
	sw	$16, 0($29)     /* save after the prologue (restored below) */
	lw	$16, 0($29)
	addiu	$29, $29, 48
	j	BadEntry        /* tail jump out of a framed function */
	nop
	.end	BadFrame
	.size	BadFrame, . - BadFrame
