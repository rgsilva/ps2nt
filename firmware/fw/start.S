/* ps2arc firmware: entry, exception save, ARC call thunks, CP0 helpers. n32 code, kseg0. */
	.set noreorder
	.set noat

#define FUNC(n) .globl n; .type n,@function; .ent n; n:
#define END(n) .end n; .size n, . - n

	.section .text.start, "ax"
/* a0 = struct bootinfo * (launcher memory, read once by fw_main) */
FUNC(_start)
	lui $8, 0x2000          /* Status: CU1, kernel mode, interrupts off */
	mtc0 $8, $12
	sync.p
	lui $29, %hi(_stack_top)
	addiu $29, $29, %lo(_stack_top)
	lui $8, %hi(_bss_start)
	addiu $8, $8, %lo(_bss_start)
	lui $9, %hi(_end)
	addiu $9, $9, %lo(_end)
1:	sw $0, 0($8)
	addiu $8, $8, 4
	sltu $10, $8, $9
	bnez $10, 1b
	nop
	jal fw_main
	nop
2:	b 2b
	nop
END(_start)

	.text
/* Common entry of the firmware vectors (k1 = vector offset) and of r59emu_next.
   Saves everything into exc_frame and calls exc_panic on its own stack. */
FUNC(emu_next)
	ori $27, $0, 0x180
	j exc_save
	nop
END(emu_next)

FUNC(exc_save)
	lui $26, %hi(exc_frame)
	addiu $26, $26, %lo(exc_frame)
	sd $0, 0x00($26)
	sd $1, 0x08($26)
	sd $2, 0x10($26)
	sd $3, 0x18($26)
	sd $4, 0x20($26)
	sd $5, 0x28($26)
	sd $6, 0x30($26)
	sd $7, 0x38($26)
	sd $8, 0x40($26)
	sd $9, 0x48($26)
	sd $10, 0x50($26)
	sd $11, 0x58($26)
	sd $12, 0x60($26)
	sd $13, 0x68($26)
	sd $14, 0x70($26)
	sd $15, 0x78($26)
	sd $16, 0x80($26)
	sd $17, 0x88($26)
	sd $18, 0x90($26)
	sd $19, 0x98($26)
	sd $20, 0xa0($26)
	sd $21, 0xa8($26)
	sd $22, 0xb0($26)
	sd $23, 0xb8($26)
	sd $24, 0xc0($26)
	sd $25, 0xc8($26)
	sd $0, 0xd0($26)
	sd $0, 0xd8($26)
	sd $28, 0xe0($26)
	sd $29, 0xe8($26)
	sd $30, 0xf0($26)
	sd $31, 0xf8($26)
	mfhi $8
	sd $8, 0x100($26)
	mflo $8
	sd $8, 0x108($26)
	mfc0 $8, $14
	sw $8, 0x110($26)
	mfc0 $8, $13
	sw $8, 0x114($26)
	mfc0 $8, $12
	sw $8, 0x118($26)
	mfc0 $8, $8
	sw $8, 0x11c($26)
	mfc0 $8, $30
	sw $8, 0x120($26)
	sw $27, 0x124($26)
	mfc0 $8, $10
	sw $8, 0x128($26)
	lui $29, %hi(panic_stack_top)
	addiu $29, $29, %lo(panic_stack_top)
	jal exc_panic
	move $4, $26
3:	b 3b
	nop
END(exc_save)

/* ARC firmware vector thunks. NT calls with the o32 convention: a0-a3, more arguments at 16(sp),
   8-byte stack alignment. The C side is n32: arguments 5 and 6 go to a4/a5, the stack is
   16-byte aligned, ra and the caller sp are kept on the new frame. */
.macro FV n
FUNC(fv_\n)
	move $12, $29
	addiu $29, $29, -32
	li $13, -16
	and $29, $29, $13
	sd $31, 0($29)
	sd $12, 8($29)
	lw $8, 16($12)
	lw $9, 20($12)
	jal arc_fv_\n
	nop
	ld $31, 0($29)
	ld $29, 8($29)
	jr $31
	nop
END(fv_\n)
.endm

	.irp n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32,33,34,35,36
	FV \n
	.endr

/* vendor vector (NT HAL services, common/ps2nt.h): same thunk, C side arc_vv_N in nt.c */
.macro VV n
FUNC(vv_\n)
	move $12, $29
	addiu $29, $29, -32
	li $13, -16
	and $29, $29, $13
	sd $31, 0($29)
	sd $12, 8($29)
	lw $8, 16($12)
	lw $9, 20($12)
	jal arc_vv_\n
	nop
	ld $31, 0($29)
	ld $29, 8($29)
	jr $31
	nop
END(vv_\n)
.endm

	.irp n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28
	VV \n
	.endr

	.data
	.p2align 2
	.globl fw_vendor
fw_vendor:
	.irp n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28
	.word vv_\n
	.endr

	.p2align 2
	.globl fw_vector
fw_vector:
	.irp n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32,33,34,35,36
	.word fv_\n
	.endr

	.text
/* uint32_t call_o32(entry, sp, a0, a1, a2): calls o32 code. sp = 0 keeps the current stack.
   All n32 callee-saved registers are kept here with 64-bit stores (o32 code keeps only 32 bits). */
FUNC(call_o32)
	addiu $29, $29, -96
	sd $31, 0($29)
	sd $16, 8($29)
	sd $17, 16($29)
	sd $18, 24($29)
	sd $19, 32($29)
	sd $20, 40($29)
	sd $21, 48($29)
	sd $22, 56($29)
	sd $23, 64($29)
	sd $28, 72($29)
	sd $30, 80($29)
	move $16, $29
	move $25, $4
	beqz $5, 1f
	nop
	move $29, $5
1:	li $2, -16
	and $29, $29, $2
	addiu $29, $29, -32
	move $4, $6
	move $5, $7
	move $6, $8
	move $7, $0
	jalr $25
	nop
	move $29, $16
	ld $31, 0($29)
	ld $16, 8($29)
	ld $17, 16($29)
	ld $18, 24($29)
	ld $19, 32($29)
	ld $20, 40($29)
	ld $21, 48($29)
	ld $22, 56($29)
	ld $23, 64($29)
	ld $28, 72($29)
	ld $30, 80($29)
	jr $31
	addiu $29, $29, 96
END(call_o32)

/* Write back and invalidate the D cache, invalidate the I cache (R5900: D 8 KB, I 16 KB, 64-byte
   lines, 2 ways). sync.l / sync.p around every CACHE op (measured: needed on the console). */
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

/* All 48 TLB entries invalid (V = 0, EntryHi in kseg0, never matched), Wired = 0, PageMask = 0. */
FUNC(tlb_clear)
	mtc0 $0, $5
	mtc0 $0, $6
	mtc0 $0, $2
	mtc0 $0, $3
	sync.p
	li $12, 0
	li $13, 48
1:	sll $14, $12, 13
	lui $15, 0x8000
	or $14, $14, $15
	mtc0 $14, $10
	mtc0 $12, $0
	sync.p
	tlbwi
	sync.p
	addiu $12, $12, 1
	bne $12, $13, 1b
	nop
	mtc0 $0, $10
	sync.p
	jr $31
	nop
END(tlb_clear)

FUNC(read_count)
	mfc0 $2, $9
	jr $31
	nop
END(read_count)

FUNC(read_config)
	mfc0 $2, $16
	jr $31
	nop
END(read_config)

/* uint32_t config_write(uint32_t v): Config = v, BTAC flush (CACHE 0x0c BFH), returns Config.
   Call through kseg1 with interrupts off. Uses $8. */
FUNC(config_write)
	sync.l
	sync.p
	mtc0 $4, $16
	sync.p
	lui $8, 0x8000
	sync.p
	.word 0xbd0c0000        /* cache 0x0c, 0($8) */
	sync.p
	mfc0 $2, $16
	jr $31
	nop
END(config_write)

FUNC(read_status)
	mfc0 $2, $12
	jr $31
	nop
END(read_status)

FUNC(write_status)
	mtc0 $4, $12
	sync.p
	jr $31
	nop
END(write_status)

	.bss
	.p2align 4
panic_stack:
	.space 8192
panic_stack_top:
