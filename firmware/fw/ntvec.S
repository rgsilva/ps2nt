/* ps2arc firmware: exception vectors for Windows NT (installed by nt_install for the HAL).
 * Templates nt_v000 .. nt_v200 are copied to 0x80000000 + offset. They use only k0 at entry,
 * except where noted. Absolute j/jal targets stay valid after the copy (same 256 MB region).
 * Kernel words used: PCR+0xff0 Cause image, PCR+0xffc k1 (patch group C), PCR+0xff8 (group D). */
#include "r59emu.h"
	.set noreorder
	.set noat

#define FUNC(n) .globl n; .type n,@function; .ent n; n:
#define END(n) .end n; .size n, . - n

	.text
	.p2align 4

/* 0x000 TLB refill (EXL = 0): NT's KiTbMiss 3.x, PTE bits 31:30 cleared (R5900 EntryLo0 bit 31 =
   scratchpad), sync.p around the CP0 writes. TagLo = PTE pair address while the PTE loads run:
   NT's general handler uses it (and k1 = BadVAddr) for a fault on the page table. */
	.globl nt_v000
	.globl nt_v000_end
nt_v000:
	mfc0 $26, $4
	mfc0 $27, $8
	sra $26, $26, 1
	mtc0 $26, $28
	sync.p
	lw $27, 0($26)
	lw $26, 4($26)
	sll $27, $27, 2
	srl $27, $27, 2
	sll $26, $26, 2
	srl $26, $26, 2
	mtc0 $27, $2
	mtc0 $26, $3
	sync.p
	tlbwr
	sync.p
	mtc0 $0, $28
	sync.p
	eret
	nop
nt_v000_end:

/* 0x080 performance counter (level 2): counters off, back to ErrorEPC. */
	.globl nt_v080
	.globl nt_v080_end
nt_v080:
	mtps $0, 0
	sync.p
	eret
	nop
nt_v080_end:

/* 0x100 debug (level 2): firmware panic. */
	.globl nt_v100
	.globl nt_v100_end
nt_v100:
	ori $27, $0, 0x100
	j exc_save
	nop
nt_v100_end:

/* 0x180 general exception. RI: the r59emu fast path (emu/r59fast.S), CpU: r59emu. A fault of an
   access of the fast path goes back to it. Trap and breakpoint: nt_teq_entry (virtual Cause
   writes; debug print and image load breaks are logged, then NT's handler).
   Everything else: NT's handler copy with k1 unchanged (nested refill from 0x000).
   The real Cause goes to PCR+0xff0 first: the handler copy reads its Cause there. */
	.globl nt_v180
	.globl nt_v180_end
nt_v180:
	mfc0 $26, $13
	sw $26, -16($0)
	andi $26, $26, 0x7c
	xori $26, $26, 0x28
	bnez $26, 3f
	lui $26, %hi(r59fast_area)
	.globl nt_v180_ri
nt_v180_ri:                             /* PS2FAST=0: j r59emu_vector (nt_install) */
	j r59fast_ri
	nop
3:	lw $26, %lo(r59fast_area + R59FAST_ARMED)($26)
	bnez $26, 4f
	lw $26, -16($0)
	andi $26, $26, 0x7c
	addiu $26, $26, -36
	beq $26, $0, 2f
	addiu $26, $26, -8
	beq $26, $0, 1f
	addiu $26, $26, -8
	beq $26, $0, 2f
	lui $26, %hi(fw_emu_state)
	sw $0, %lo(fw_emu_state)($26)
	j nt_exc_to_nt
	nop
1:	j r59emu_vector
	nop
2:	j nt_teq_entry
	nop
4:	j r59fast_fault
	nop
nt_v180_end:

/* Exceptions given to NT: one counter per ExcCode (nt_exc_counts), then NT's handler copy.
   k1 is kept for NT (nested refill path): saved and restored around the count. */
FUNC(nt_exc_to_nt)
	lui $26, %hi(nt_exc_k1)
	sw $27, %lo(nt_exc_k1)($26)
	lui $26, %hi(nt_exc_counts)
	addiu $26, $26, %lo(nt_exc_counts)
	mfc0 $27, $13
	andi $27, $27, 0x7c
	addu $26, $26, $27
	lw $27, 0($26)
	addiu $27, $27, 1
	sw $27, 0($26)
	/* TLB load/store exception below 0x10000 (NULL pointer use): EPC and BadVAddr into nt_low_ring */
	mfc0 $27, $13
	andi $27, $27, 0x78
	addiu $27, $27, -8
	bne $27, $0, 3f
	mfc0 $27, $8
	srl $27, $27, 16
	bne $27, $0, 3f
	lui $26, %hi(nt_low_n)
	lw $27, %lo(nt_low_n)($26)
	addiu $27, $27, 1
	sw $27, %lo(nt_low_n)($26)
	andi $27, $27, 7
	sll $27, $27, 3
	lui $26, %hi(nt_low_ring)
	addiu $26, $26, %lo(nt_low_ring)
	addu $26, $26, $27
	mfc0 $27, $14
	sw $27, 0($26)
	mfc0 $27, $8
	sw $27, 4($26)
3:	lui $26, %hi(nt_exc_k1)
	lw $27, %lo(nt_exc_k1)($26)
	j nt_genexc
	nop
END(nt_exc_to_nt)

	.data
	.p2align 2
	.globl nt_exc_counts
nt_exc_counts:
	.space 128
nt_exc_k1:
	.word 0
	.globl nt_low_n
	.globl nt_low_ring
nt_low_n:
	.word 0
	.p2align 3
nt_low_ring:
	.space 64
	.p2align 3
	.globl nt_late_ie
nt_late_ie:
	.word 0, 0 /* count, last EPC */
	.text

/* 0x200 interrupt. */
	.globl nt_v200
	.globl nt_v200_end
nt_v200:
	j nt_int_entry
	nop
nt_v200_end:

/* Interrupt entry (EXL = 1, k0/k1 free). nt_intr decides: 0 = eret, 1 = enter NT with the
   Cause image it wrote to PCR+0xff0. Saves the n32 caller-saved registers, HI, LO, sp.
   Status.IE = 0 at entry: the interrupt came in after an mtc0 that disabled interrupts (the
   console takes interrupts up to 3 instructions after it, cp0probe2 21d): eret, the source
   stays pending until the code enables interrupts again. */
FUNC(nt_int_entry)
	mfc0 $26, $12
	andi $26, $26, 1
	bnez $26, 2f
	nop
	lui $26, %hi(nt_late_ie)
	addiu $26, $26, %lo(nt_late_ie)
	lw $27, 0($26)
	addiu $27, $27, 1
	sw $27, 0($26)
	mfc0 $27, $14
	sw $27, 4($26)
	sync.p
	eret
	nop
2:	lui $26, %hi(nt_isave)
	addiu $26, $26, %lo(nt_isave)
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
	sd $24, 0xc0($26)
	sd $25, 0xc8($26)
	sd $29, 0xe8($26)
	sd $31, 0xf8($26)
	mfhi $8
	sd $8, 0x100($26)
	mflo $8
	sd $8, 0x108($26)
	lui $29, %hi(nt_istack_top)
	addiu $29, $29, %lo(nt_istack_top)
	jal nt_intr
	nop
	move $27, $2
	lui $26, %hi(nt_isave)
	addiu $26, $26, %lo(nt_isave)
	ld $8, 0x100($26)
	mthi $8
	ld $8, 0x108($26)
	mtlo $8
	ld $1, 0x08($26)
	ld $2, 0x10($26)
	ld $3, 0x18($26)
	ld $4, 0x20($26)
	ld $5, 0x28($26)
	ld $6, 0x30($26)
	ld $7, 0x38($26)
	ld $8, 0x40($26)
	ld $9, 0x48($26)
	ld $10, 0x50($26)
	ld $11, 0x58($26)
	ld $12, 0x60($26)
	ld $13, 0x68($26)
	ld $14, 0x70($26)
	ld $15, 0x78($26)
	ld $24, 0xc0($26)
	ld $25, 0xc8($26)
	ld $29, 0xe8($26)
	ld $31, 0xf8($26)
	bnez $27, 1f
	nop
	sync.p
	eret
	nop
1:	j nt_genexc
	nop
END(nt_int_entry)

/* void nt_late_test(void): enters nt_int_entry as an interrupt with Status.IE = 0 would (EXL = 1,
   EPC = nt_late_test_ret); the entry must count it and eret here. Interrupts off; k0/k1 used. */
FUNC(nt_late_test)
	mfc0 $8, $12
	lui $9, %hi(nt_late_test_ret)
	addiu $9, $9, %lo(nt_late_test_ret)
	mtc0 $9, $14
	ori $10, $8, 3
	xori $10, $10, 1
	mtc0 $10, $12
	sync.p
	j nt_int_entry
	nop
	.globl nt_late_test_ret
nt_late_test_ret:
	mtc0 $8, $12
	sync.p
	jr $31
	nop
END(nt_late_test)

/* Trap entry (EXL = 1, k0/k1 free; never nested in the refill handler). All GPRs go to
   nt_tframe; nt_teq(frame) returns 0 = eret (EPC already moved), 1 = NT's handler. */
FUNC(nt_teq_entry)
	lui $26, %hi(nt_tframe)
	addiu $26, $26, %lo(nt_tframe)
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
	lui $29, %hi(nt_istack_top)
	addiu $29, $29, %lo(nt_istack_top)
	jal nt_teq
	move $4, $26
	move $27, $2
	lui $26, %hi(nt_tframe)
	addiu $26, $26, %lo(nt_tframe)
	ld $8, 0x100($26)
	mthi $8
	ld $8, 0x108($26)
	mtlo $8
	ld $1, 0x08($26)
	ld $2, 0x10($26)
	ld $3, 0x18($26)
	ld $4, 0x20($26)
	ld $5, 0x28($26)
	ld $6, 0x30($26)
	ld $7, 0x38($26)
	ld $8, 0x40($26)
	ld $9, 0x48($26)
	ld $10, 0x50($26)
	ld $11, 0x58($26)
	ld $12, 0x60($26)
	ld $13, 0x68($26)
	ld $14, 0x70($26)
	ld $15, 0x78($26)
	ld $16, 0x80($26)
	ld $17, 0x88($26)
	ld $18, 0x90($26)
	ld $19, 0x98($26)
	ld $20, 0xa0($26)
	ld $21, 0xa8($26)
	ld $22, 0xb0($26)
	ld $23, 0xb8($26)
	ld $24, 0xc0($26)
	ld $25, 0xc8($26)
	ld $28, 0xe0($26)
	ld $29, 0xe8($26)
	ld $30, 0xf0($26)
	ld $31, 0xf8($26)
	bnez $27, 1f
	nop
	sync.p
	eret
	nop
1:	j nt_genexc
	nop
END(nt_teq_entry)

/* r59emu_next in NT mode: the emulator did not handle the trap. All GPRs are the guest's,
   k0/k1 free, EXL = 1, EPC/BD unchanged. NOTMINE: NT's handler (PCR+0xff0 holds the real
   Cause). RAISE (frame0.raise_*):
     refill (code 2/3, RF_REFILL): KiTbMiss for raise_badvaddr, then eret: the trapped
       instruction runs again (k1 = address and TagLo set as in KiTbMiss, for NT's
       page-table fault path);
     codes 1-3: the access again, natively (load for 2, store for 1/3): the CPU raises the
       TLB exception at 0x180 with EXL = 1, so NT sees EPC, BD, BadVAddr, EntryHi, Context;
     codes 4/5: an 8-byte access at the address (or at address + 1 when it is 8-byte
       aligned: user access to a kernel address) gives AdEL/AdES;
     other codes: NT's handler with that ExcCode in the Cause image (CE = 1 for code 11);
     RF_BD (memory FP mode only): not supported, firmware panic. */
FUNC(nt_after_emu)
	lui $26, %hi(r59emu_frame0)
	addiu $26, $26, %lo(r59emu_frame0)
	lw $27, R59EMU_F_RESULT($26)
	xori $27, $27, R59EMU_RAISE
	bnez $27, 9f
	nop
	lw $27, R59EMU_F_RFLAGS($26)
	andi $27, $27, R59EMU_RF_BD
	bnez $27, 8f
	nop
	lw $27, R59EMU_F_RCODE($26)
	addiu $27, $27, -1
	sltiu $27, $27, 5
	beqz $27, 7f
	nop
	lw $27, R59EMU_F_RFLAGS($26)
	andi $27, $27, R59EMU_RF_REFILL
	bnez $27, 6f
	nop
	lw $27, R59EMU_F_RCODE($26)
	addiu $27, $27, -4
	bgez $27, 5f
	nop
	addiu $27, $27, 2
	bnez $27, 4f
	lw $26, R59EMU_F_RBADV($26)
	lw $27, 0($26)
	b 8f
	nop
4:	sw $0, 0($26)
	b 8f
	nop
5:	lw $26, R59EMU_F_RBADV($26)
	bnez $27, 51f
	andi $27, $26, 7
	bnez $27, 50f
	nop
	ld $27, 1($26)
	b 8f
	nop
50:	ld $27, 0($26)
	b 8f
	nop
51:	bnez $27, 52f
	nop
	sd $0, 1($26)
	b 8f
	nop
52:	sd $0, 0($26)
	b 8f
	nop
6:	lw $27, R59EMU_F_RBADV($26)
	mfc0 $26, $10
	andi $26, $26, 0xff
	srl $27, $27, 13
	sll $27, $27, 13
	or $26, $26, $27
	mtc0 $26, $10
	sync.p
	srl $27, $27, 9
	lui $26, 0x8000
	or $26, $26, $27
	sra $26, $26, 1
	lui $27, %hi(r59emu_frame0)
	addiu $27, $27, %lo(r59emu_frame0)
	lw $27, R59EMU_F_RBADV($27)
	mtc0 $26, $28
	sync.p
	lw $27, 0($26)
	lw $26, 4($26)
	sll $27, $27, 2
	srl $27, $27, 2
	sll $26, $26, 2
	srl $26, $26, 2
	mtc0 $27, $2
	mtc0 $26, $3
	sync.p
	tlbwr
	sync.p
	mtc0 $0, $28
	sync.p
	eret
	nop
7:	lw $27, R59EMU_F_RCODE($26)
	sll $27, $27, 2
	mfc0 $26, $13
	ori $26, $26, 0x7c
	xori $26, $26, 0x7c
	or $26, $26, $27
	xori $27, $27, 44
	bnez $27, 71f
	nop
	lui $27, 0x1000
	or $26, $26, $27
71:	sw $26, -16($0)
9:	j nt_genexc
	nop
8:	ori $27, $0, 0x181
	j exc_save
	nop
END(nt_after_emu)

/* uint32_t nt_tlbprobe(uint32_t ehi): EntryHi = ehi, tlbp; returns Index. Caller restores EntryHi. */
FUNC(nt_tlbprobe)
	mtc0 $4, $10
	sync.p
	tlbp
	sync.p
	mfc0 $2, $0
	jr $31
	nop
END(nt_tlbprobe)

/* void nt_tlbread(uint32_t out[4]): tlbr of entry Index; out = EntryLo0, EntryLo1, PageMask, EntryHi. */
FUNC(nt_tlbread)
	tlbr
	sync.p
	mfc0 $8, $2
	sw $8, 0($4)
	mfc0 $8, $3
	sw $8, 4($4)
	mfc0 $8, $5
	sw $8, 8($4)
	mfc0 $8, $10
	sw $8, 12($4)
	jr $31
	nop
END(nt_tlbread)

/* void nt_tlbrestore(ehi, pagemask, lo0, lo1) */
FUNC(nt_tlbrestore)
	mtc0 $4, $10
	mtc0 $5, $5
	mtc0 $6, $2
	mtc0 $7, $3
	sync.p
	jr $31
	nop
END(nt_tlbrestore)

	.bss
	.p2align 6
	.globl nt_genexc
nt_genexc:
	.space 0x240
	.p2align 4
nt_isave:
	.space 0x110
	.p2align 4
	.globl nt_tframe
nt_tframe:
	.space 0x110
	.p2align 4
nt_istack:
	.space 4096
nt_istack_top:
