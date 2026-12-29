/* takeover(bi, blob, len): the last code of the launcher. Called in kernel mode (ee_kmode_enter).
 * Interrupts off, INTC/DMAC interrupt masks cleared, firmware copied to FW_LOAD, caches flushed,
 * jump with a0 = bootinfo (kseg0). Uses registers only. The SIF0 receive channel (DMA 5) stays as
 * the Sony kernel left it (armed, chain mode): the firmware SIF layer continues with it. */
	.set noreorder
	.set noat
	.text
	.globl takeover
	.ent takeover
takeover:
	mfc0 $8, $12
	li $9, ~0x00010007          /* clear EIE, ERL, EXL, IE */
	and $8, $8, $9
	mtc0 $8, $12
	sync.p
	lui $9, %hi(1f)
	addiu $9, $9, %lo(1f)
	lui $10, 0x8000
	or $9, $9, $10
	jr $9                       /* continue in kseg0 */
	nop
1:	lui $10, 0xb000
	ori $10, $10, 0xf010        /* INTC_MASK: writing 1 toggles; write the set bits to clear them */
	lw $11, 0($10)
	sw $11, 0($10)
	lui $10, 0xb000
	ori $10, $10, 0xe010        /* D_STAT: bits 16-25 are masks (toggle on write), 0-9 status (clear on 1) */
	lw $11, 0($10)
	lui $12, 0x03ff
	and $11, $11, $12
	ori $11, $11, 0x3ff
	sw $11, 0($10)
	sync.l
	/* copy the firmware: $5 blob, $6 len -> FW_LOAD */
	lui $10, 0x8000
	or $5, $5, $10
	lui $12, 0x81f0
	addiu $6, $6, 3
	srl $6, $6, 2
2:	lw $11, 0($5)
	sw $11, 0($12)
	addiu $5, $5, 4
	addiu $12, $12, 4
	addiu $6, $6, -1
	bnez $6, 2b
	nop
	/* write back D cache, invalidate I cache, with sync barriers */
	lui $12, 0x8000
	li $13, 64
3:	sync.l
	cache 0x14, 0($12)
	sync.l
	cache 0x14, 1($12)
	sync.l
	addiu $13, $13, -1
	bnez $13, 3b
	addiu $12, $12, 64
	lui $12, 0x8000
	li $13, 128
4:	sync.p
	cache 0x07, 0($12)
	sync.p
	cache 0x07, 1($12)
	sync.p
	addiu $13, $13, -1
	bnez $13, 4b
	addiu $12, $12, 64
	lui $10, 0x8000
	or $4, $4, $10
	lui $9, 0x81f0
	jr $9
	nop
	.end takeover

	.section .rodata
	.p2align 6
	.globl fw_blob, fw_blob_end
fw_blob:
	.incbin FW_BIN
fw_blob_end:
