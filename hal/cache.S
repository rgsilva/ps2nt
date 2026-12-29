/* halps2 assembly: caches, CP0 helpers, interrupt routines. Reorder mode: GAS fills delay
 * slots and applies the R5900 short-loop fix. R5900 caches: D 8 KB, I 16 KB, 2 ways, 64-byte
 * lines. Every CACHE op has sync.l (D) or sync.p (I) before and after (console: needed). */
	.text

#define FUNC(n) .globl n; .ent n; .type n, @function; n:
#define END(n) .end n; .size n, . - n

/* D cache: index writeback invalidate, both ways (address bit 0 = way) */
FUNC(HalSweepDcache)
	lui $8, 0x8000
	li $9, 64
1:	sync.l
	cache 0x14, 0($8)
	sync.l
	cache 0x14, 1($8)
	sync.l
	addiu $9, $9, -1
	addiu $8, $8, 64
	bnez $9, 1b
	jr $31
END(HalSweepDcache)

/* I cache: index invalidate, both ways */
FUNC(HalSweepIcache)
	lui $8, 0x8000
	li $9, 128
1:	sync.p
	cache 0x07, 0($8)
	sync.p
	cache 0x07, 1($8)
	sync.p
	addiu $9, $9, -1
	addiu $8, $8, 64
	bnez $9, 1b
	jr $31
END(HalSweepIcache)

/* VOID HalpDcacheHitRange(ULONG Va, ULONG Length): hit writeback invalidate per line */
FUNC(HalpDcacheHitRange)
	addu $9, $4, $5
	li $8, -64
	and $4, $4, $8
1:	sync.l
	cache 0x18, 0($4)
	sync.l
	addiu $4, $4, 64
	sltu $8, $4, $9
	bnez $8, 1b
	jr $31
END(HalpDcacheHitRange)

/* VOID HalpIcacheHitRange(ULONG Va, ULONG Length): hit invalidate per line */
FUNC(HalpIcacheHitRange)
	addu $9, $4, $5
	li $8, -64
	and $4, $4, $8
1:	sync.p
	cache 0x0b, 0($4)
	sync.p
	addiu $4, $4, 64
	sltu $8, $4, $9
	bnez $8, 1b
	jr $31
END(HalpIcacheHitRange)

/* VOID HalZeroPage(PVOID NewColor, PVOID OldColor, ULONG PageFrame): 32-bit stores through kseg0 */
FUNC(HalZeroPage)
	sll $8, $6, 12
	lui $9, 0x8000
	or $8, $8, $9
	addiu $9, $8, 4096
1:	sw $0, 0($8)
	sw $0, 4($8)
	sw $0, 8($8)
	sw $0, 12($8)
	sw $0, 16($8)
	sw $0, 20($8)
	sw $0, 24($8)
	sw $0, 28($8)
	addiu $8, $8, 32
	bne $8, $9, 1b
	jr $31
END(HalZeroPage)

FUNC(KeFlushWriteBuffer)
	sync.l
	jr $31
END(KeFlushWriteBuffer)

/* ULONG HalpDisableInterrupts(VOID): Status.IE = 0, returns the old Status */
FUNC(HalpDisableInterrupts)
	mfc0 $2, $12
	li $8, -2
	and $8, $2, $8
	mtc0 $8, $12
	sync.p
	jr $31
END(HalpDisableInterrupts)

/* VOID HalpRestoreInterrupts(ULONG Status): IE back as in Status */
FUNC(HalpRestoreInterrupts)
	andi $4, $4, 1
	mfc0 $8, $12
	or $8, $8, $4
	mtc0 $8, $12
	sync.p
	jr $31
END(HalpRestoreInterrupts)

FUNC(HalpReadCount)
	mfc0 $2, $9
	jr $31
END(HalpReadCount)

FUNC(HalpReadStatus)
	mfc0 $2, $12
	jr $31
END(HalpReadStatus)

/* VOID HalpSetStatusBits(ULONG Bits) */
FUNC(HalpSetStatusBits)
	mfc0 $8, $12
	or $8, $8, $4
	mtc0 $8, $12
	sync.p
	jr $31
END(HalpSetStatusBits)

/* VOID HalProcessorIdle(VOID): interrupts on (as HALFXS), then 8 nops: the console takes a
   pending interrupt 5 instructions after the enabling mtc0 (cp0probe2 21d), and KiIdleLoop
   disables again about 9 instructions after this mtc0 */
FUNC(HalProcessorIdle)
	mfc0 $2, $12
	ori $2, $2, 1
	mtc0 $2, $12
	sync.p
	.set noreorder
	nop
	nop
	nop
	nop
	nop
	nop
	nop
	nop
	jr $31
	nop
	.set reorder
END(HalProcessorIdle)

/* PCR->InterruptRoutine[7]: EE timer 0 at CLOCK_LEVEL; trap frame in s8 */
FUNC(HalpClockInterrupt)
	addiu $29, $29, -32
	sw $31, 28($29)
	jal HalpClockAck
	lui $8, %hi(__imp_KeUpdateSystemTime)
	lw $8, %lo(__imp_KeUpdateSystemTime)($8)
	move $4, $30
	lui $5, 100000 >> 16
	ori $5, $5, 100000 & 0xffff
	jalr $8
	lw $31, 28($29)
	addiu $29, $29, 32
	jr $31
END(HalpClockInterrupt)

/* PCR->InterruptRoutine[3..6, 8]: device levels; trap frame in s8 */
FUNC(HalpLevelInterrupt)
	addiu $29, $29, -32
	sw $31, 28($29)
	move $4, $30
	jal HalpDispatchLevel
	lw $31, 28($29)
	addiu $29, $29, 32
	jr $31
END(HalpLevelInterrupt)

/* VOID HalpCallIsr(PVOID Routine, PVOID TrapFrame): calls Routine with a0 = Routine and
   s8 = TrapFrame, as KiInterruptException calls PCR->InterruptRoutine[] */
FUNC(HalpCallIsr)
	addiu $29, $29, -32
	sw $31, 28($29)
	sw $30, 24($29)
	move $30, $5
	jalr $4
	lw $30, 24($29)
	lw $31, 28($29)
	addiu $29, $29, 32
	jr $31
END(HalpCallIsr)

/* KeSetCacheErrorRoutine target (KiCacheError, vector 0x100: debug exception on the R5900;
   the firmware vector 0x100 does not use it) */
FUNC(HalpCacheErrorRoutine)
	.set noreorder
1:	b 1b
	nop
	.set reorder
END(HalpCacheErrorRoutine)
