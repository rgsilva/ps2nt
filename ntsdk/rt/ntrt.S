/* GCC 64-bit division helpers mapped to the ntoskrnl.exe exports with the same o32 interface:
 * dividend a0/a1, divisor a2/a3, result v0 (low)/v1 (high)
 * [seen NTOSKRNL __ull_div 0xd65cc, __ll_div 0xf3e08, __ll_rem 0xf44a0, __ull_rem 0xd64b8]. */
	.set	noreorder
	.text

	.macro	FORWARD name, target
	.globl	\name
	.ent	\name
	.type	\name, @function
	.align	2
\name:
	lui	$8, %hi(__imp_\target)
	lw	$8, %lo(__imp_\target)($8)
	jr	$8
	nop
	.end	\name
	.size	\name, . - \name
	.endm

	FORWARD	__divdi3, __ll_div
	FORWARD	__udivdi3, __ull_div
	FORWARD	__moddi3, __ll_rem
	FORWARD	__umoddi3, __ull_rem
