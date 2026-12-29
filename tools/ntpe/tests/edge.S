/* Relocation edge cases for the ntlink tests. */
	.set	noreorder
	.text
	.globl	EdgeHiLo
	.ent	EdgeHiLo
	.type	EdgeHiLo, @function
EdgeHiLo:
	/* one HI16, two LO16 (GNU extension) */
	lui	$2, %hi(edge_far + 0x7ff0)
	lw	$3, %lo(edge_far + 0x7ff0)($2)
	lw	$4, %lo(edge_far + 0x7ff4)($2)
	/* two HI16 before one LO16 */
	lui	$5, %hi(edge_far + 0x8010)
	lui	$6, %hi(edge_far + 0x8010)
	addiu	$5, $5, %lo(edge_far + 0x8010)
	/* local symbol (section-relative) with a big addend */
	lui	$7, %hi(edge_local + 0x12344)
	addiu	$7, $7, %lo(edge_local + 0x12344)
	/* absolute symbol: no base relocation */
	lui	$8, %hi(EDGE_ABS)
	addiu	$8, $8, %lo(EDGE_ABS)
	/* weak undefined: 0, no base relocation */
	lui	$9, %hi(edge_weak_missing)
	addiu	$9, $9, %lo(edge_weak_missing)
	jal	EdgeLeaf
	nop
	j	1f
	nop
1:	jr	$31
	nop
	.end	EdgeHiLo
	.size	EdgeHiLo, . - EdgeHiLo

	.globl	EdgeLeaf
	.ent	EdgeLeaf
	.type	EdgeLeaf, @function
EdgeLeaf:
	b	2f
	nop
2:	jr	$31
	nop
	.end	EdgeLeaf
	.size	EdgeLeaf, . - EdgeLeaf

	.weak	edge_weak_missing
	.set	EDGE_ABS, 0xBFC00000
	.globl	EDGE_ABS

	.data
	.align	4
edge_local:
	.word	EdgeHiLo, EdgeLeaf + 8, edge_far, edge_local + 4, EDGE_ABS, edge_weak_missing
	.space	0x12400
	.globl	edge_far
edge_far:
	.space	0x10000
