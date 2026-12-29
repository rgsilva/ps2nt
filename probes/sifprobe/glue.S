/* sifprobe helpers for fw/sif.c: Count, Status, D/I cache flush (same loops as fw/start.S). */
	.set noreorder
	.set noat
	.text
	.globl read_count, status_get, status_set, flush_all
	.ent read_count
read_count:
	mfc0 $2, $9
	jr $31
	nop
	.end read_count
	.ent status_get
status_get:
	mfc0 $2, $12
	jr $31
	nop
	.end status_get
	.ent status_set
status_set:
	mtc0 $4, $12
	sync.p
	jr $31
	nop
	.end status_set
	.ent flush_all
flush_all:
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
	.end flush_all

	.section .rodata
	.p2align 6
	.globl irx_ntbridge, irx_ntbridge_end
irx_ntbridge:
	.incbin NTB_IRX
irx_ntbridge_end:
