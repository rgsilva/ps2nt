/* r59emu fast path (R5900 assembly): LDC1/SDC1 runs (also one in a branch delay slot), DMFC1/DMTC1,
 * LL/SC/LLD/SCD, interlocked add sequences, TRUNC.W.S, C.LT.S, C.LE.S.
 *
 * r59fast_ri: entry from the general exception vector for ExcCode 10 (RI), EXL = 1, k0/k1 free.
 *   Handled here: EPC moved, eret. Everything else goes to r59emu_save1 (the full path) with all
 *   guest registers, EPC and k1 = Cause unchanged.
 * r59fast_fault: the vector must jump here (k1 unchanged, k0 free) for every other ExcCode while
 *   the word r59fast_area + R59FAST_ARMED is not 0: an access of this code raised it (TLB refill,
 *   invalid, modified). k1 = PC of the instruction in work, which has changed nothing yet. The
 *   full path emulates that instruction with Cause = RI, so the fault is found and delivered there.
 *   If instructions before it are done already: eret to it, it traps again as the first one.
 *
 * Register use: k0 r59fast_area, k1 PC of the instruction in work, t7 (a nested fault needs k1, t7),
 * t0-t7 saved in the area. No other guest register is changed except by the emulation.
 *
 * R59EMU_ALIAS: as in r59stub.S. R59FAST_CAUSE: address of a copy of Cause (signed 16 bits). */
#include "r59emu.h"

#ifndef R59EMU_ALIAS
#define R59EMU_ALIAS 0
#endif
#define K(sym) (sym + R59EMU_ALIAS)
#define MAXRUN 32 /* instructions of one LDC1/SDC1 run (time with interrupts off) */

#define insn $8   /* t0 */
#define va   $9   /* t1 */
#define x    $10  /* t2: scratch */
#define lk   $11  /* t3: link of the register tables, scratch */
#define y    $12  /* t4: scratch */
#define z    $13  /* t5: run limit; old memory value */
#define v    $14  /* t6: base register value; value to/from the tables */
#define um   $15  /* t7: bit 31 = trap from user mode */

	.set noreorder
	.set noat

	.data
	.p2align 6
	.globl r59fast_area
r59fast_area:
	.space R59FAST_SIZE

	.text

.macro GETT
	ld $8, 0x00($26)
	ld $9, 0x08($26)
	ld $10, 0x10($26)
	ld $11, 0x18($26)
	ld $12, 0x20($26)
	ld $13, 0x28($26)
	ld $14, 0x30($26)
	ld $15, 0x38($26)
.endm

/* v = guest register x / guest register x = v (x: number, changed; lk changed) */
.macro TABLE tab
	sll x, x, 3
	lui lk, %hi(K(\tab))
	addu x, x, lk
	addiu x, x, %lo(K(\tab))
	jalr lk, x
	nop
.endm

/* to \bad when va is not aligned (mask \m), a user access to a kernel address, or kseg0/kseg1
   above 32 MB */
.macro CHECK m, bad
	andi x, va, \m
	bnez x, \bad
	and x, va, um
	bltz x, \bad
	nop
	bgez va, 8f
	srl x, va, 30
	xori x, x, 2
	bnez x, 8f
	lui x, 0x1e00
	and x, va, x
	bnez x, \bad
	nop
8:
.endm

	.p2align 6
	.globl r59fast_ri
	.ent r59fast_ri
r59fast_ri:
	lui $26, %hi(K(r59fast_area))
	addiu $26, $26, %lo(K(r59fast_area))
	sd $8, 0x00($26)
	sd $9, 0x08($26)
	sd $10, 0x10($26)
	sd $11, 0x18($26)
	sd $12, 0x20($26)
	sd $13, 0x28($26)
	sd $14, 0x30($26)
	sd $15, 0x38($26)
	mfc0 $27, $14
	mfc0 um, $12
	mfc0 x, $13
	lw y, R59FAST_SAMPLE($26)
	sw $27, R59FAST_ARMED($26)      /* not 0 */
	lw insn, 0($27)
	sll lk, um, 2
	bgez lk, r59fast_slow           /* CU1 = 0 */
	addiu y, y, -1
	bltz y, r59fast_sample
	sw y, R59FAST_SAMPLE($26)
	bltz x, .Lslot                  /* the instruction is in a branch delay slot */
	sll um, um, 27                  /* KSU = 2 (bit 4) to bit 31 */
	srl x, insn, 26
	ori y, x, 0x08
	xori y, y, 0x3d
	beqz y, .Lldsd                  /* 35 LDC1, 3d SDC1 */
	andi y, x, 0x33
	xori y, y, 0x30
	beqz y, .Lllsc                  /* 30 LL, 34 LLD, 38 SC, 3c SCD */
	srl x, insn, 21
	andi y, x, 0x7fb
	xori y, y, 0x221
	beqz y, .Ldmove                 /* 221 DMFC1, 225 DMTC1 */
	xori x, x, 0x230
	beqz x, .Lsingle                /* 230: COP1, S format */
	nop

/* the first instruction is not handled here: nothing was changed. frame.pre = the word at EPC */
	.globl r59fast_slow
r59fast_slow:
	lui x, %hi(K(r59emu_frame0 + R59EMU_F_PRE))
	lw y, 0($27)
	sw y, %lo(K(r59emu_frame0 + R59EMU_F_PRE))(x)
	sw $0, R59FAST_ARMED($26)
	GETT
	j r59emu_save1
	mfc0 $27, $13

/* one of R59FAST_PERIOD traps takes the full path: it counts for all of them in the PC table */
r59fast_sample:
	addiu y, $0, R59FAST_PERIOD - 1
	sw y, R59FAST_SAMPLE($26)
	lw y, R59FAST_ST($26)
	lw y, R59EMU_ST_STATS(y)
	beqz y, r59fast_slow
	addiu x, $0, R59FAST_PERIOD
	b r59fast_slow
	sw x, R59EMU_STATS_WEIGHT(y)
	.end r59fast_ri

/* ---- LDC1 / SDC1: this one and the ones that follow it directly (same page of code) ---- */
.Lldsd:
	sw $27, R59FAST_START($26)
	addiu z, $27, 4 * MAXRUN
	xor x, z, $27
	srl x, x, 12
	beqz x, 1f
	srl x, z, 12
	sll z, x, 12                    /* end of the code page */
1:
.Lbase:
	srl x, insn, 21
	andi x, x, 31
	TABLE r59fast_rd                /* v = base register */
	sll va, insn, 16
	sra va, va, 16
	addu va, v, va
.Lcheck:
	CHECK 7, .Lbad
.Lmove:
	srl x, insn, 13                 /* register pair * 16 */
	andi x, x, 0xf0
	srl y, insn, 21                 /* + 256 for SDC1 */
	andi y, y, 0x100
	or x, x, y
	lui lk, %hi(K(r59fast_fp))
	addu x, x, lk
	addiu x, x, %lo(K(r59fast_fp))
	jalr lk, x
	nop
	addiu $27, $27, 4
	beq $27, z, .Ldone
	nop
	lw y, 0($27)
	srl x, y, 26
	ori x, x, 0x08
	xori x, x, 0x3d
	bnez x, .Ldone
	xor x, y, insn
	srl x, x, 21
	andi x, x, 31
	bnez x, .Lbase                  /* another base register */
	move insn, y
	sll x, insn, 16
	sra x, x, 16
	addu x, x, v
	xor y, x, va
	srl y, y, 12
	bnez y, .Lcheck                 /* another page: check again */
	move va, x
	andi x, va, 7
	beqz x, .Lmove
	nop
.Lbad:	/* not possible here: the first one goes to the full path, a later one traps again */
	mfc0 x, $14
	beq x, $27, r59fast_slow
	nop
.Ldone:
	lw y, R59FAST_START($26)
	subu y, $27, y
	srl y, y, 2
	addiu x, $26, R59FAST_LDSD
/* y emulated instructions of the class with the counters at x; k1 = new PC */
.Lcount:
	srl lk, um, 31
	sll lk, lk, 2
	addu x, x, lk
	lw v, 0(x)
	addu v, v, y
	sw v, 0(x)
.Leret:
	mtc0 $27, $14
	sw $0, R59FAST_ARMED($26)
	lw x, R59FAST_TRAPS($26)
	addiu x, x, 1
	sw x, R59FAST_TRAPS($26)
	GETT
	sync.p
	eret
	nop

/* ---- LDC1 / SDC1 in the delay slot of JR (FP save in the kernel's interrupt entry and exit), J, JAL,
   BEQ, BNE, BEQL, BNEL (memset loop of the C library), BC1F, BC1T, BC1FL, BC1TL: insn = the branch, k1 = its address. The
   registers are the ones the branch saw. um bit 0 = 1: write the link register (JAL). ---- */
.Lslot:
	srl y, insn, 26
	beqz y, .Lsjr
	andi x, y, 0x3e
	xori x, x, 2
	beqz x, .Lsj
	xori x, y, 0x11
	beqz x, .Lsbc1
	andi x, y, 0x2e
	xori x, x, 4
	bnez x, r59fast_slow
	srl x, insn, 21
	andi x, x, 31
	TABLE r59fast_rd
	move z, v
	srl x, insn, 16
	andi x, x, 31
	TABLE r59fast_rd
	xor z, z, v                     /* 0: equal */
	sltu z, $0, z                   /* 1: not equal */
	andi x, y, 1                    /* 1: branch if not equal */
	xor z, z, x                     /* 0: taken */
.Lstgt:
	sll v, insn, 16
	sra v, v, 14
	addu v, v, $27
	beqz z, 1f
	addiu v, v, 4                   /* target */
	b 1f
	addiu v, $27, 8
.Lsbc1:                                 /* BC1F BC1T BC1FL BC1TL, condition 0 */
	srl x, insn, 18
	xori x, x, 0x1140
	bnez x, r59fast_slow
	srl x, insn, 16
	cfc1 z, $31
	srl z, z, 23
	xor z, z, x
	b .Lstgt
	andi z, z, 1                    /* 0: taken */
.Lsj:
	andi x, y, 1
	or um, um, x
	sll v, insn, 6
	srl v, v, 4
	addiu x, $27, 4
	srl x, x, 28
	sll x, x, 28
	b 1f
	or v, v, x
.Lsjr:
	andi x, insn, 0x3f
	xori x, x, 8
	bnez x, r59fast_slow
	srl x, insn, 21
	andi x, x, 31
	TABLE r59fast_rd
1:	sw v, R59FAST_START($26)        /* the new PC */
	lw insn, 4($27)
	srl x, insn, 26
	ori x, x, 0x08
	xori x, x, 0x3d
	bnez x, .Lssingle
	srl x, insn, 21
	andi x, x, 31
	xori y, x, 31
	bnez y, 1f
	andi y, um, 1
	bnez y, r59fast_slow            /* JAL, base register = the link register */
1:	nop
	TABLE r59fast_rd
	sll va, insn, 16
	sra va, va, 16
	addu va, v, va
	CHECK 7, r59fast_slow
	srl x, insn, 13
	andi x, x, 0xf0
	srl y, insn, 21
	andi y, y, 0x100
	or x, x, y
	lui lk, %hi(K(r59fast_fp))
	addu x, x, lk
	addiu x, x, %lo(K(r59fast_fp))
	jalr lk, x
	nop
	andi x, um, 1
	bnezl x, 1f
	addiu $31, $27, 8
1:	lw $27, R59FAST_START($26)      /* done: go on at the new PC, as after a trap there */
	srl y, um, 31
	sll y, y, 2
	addu y, y, $26
	lw v, R59FAST_LDSD(y)
	addiu v, v, 1
	sw v, R59FAST_LDSD(y)
	bltz $27, 2f                    /* user code that branches to a kernel address: not our work */
	and x, $27, um
1:	andi x, $27, 3
	bnez x, .Leret
	nop
	lw insn, 0($27)
	srl x, insn, 26
	ori x, x, 0x08
	xori x, x, 0x3d
	beqz x, .Lldsd
	nop
	b .Leret
	nop
2:	bltz x, .Leret
	nop
	b 1b
	nop
.Lssingle:                              /* TRUNC.W.S or a compare in the slot (um bit 1), not of JAL */
	xori x, x, 0x230
	bnez x, r59fast_slow
	andi x, um, 1
	bnez x, r59fast_slow
	nop
	b .Lsingle
	ori um, um, 2

/* ---- DMTC1 / DMFC1: through a double word in the area ---- */
.Ldmove:
	andi x, insn, 0x7ff
	bnez x, r59fast_slow
	srl y, insn, 21
	andi y, y, 4                    /* 4: DMTC1 */
	srl z, insn, 8
	andi z, z, 0xf0                 /* register pair * 16 (fs) */
	addiu va, $26, R59FAST_TMP
	beqz y, 1f
	srl x, insn, 16
	andi x, x, 31
	TABLE r59fast_rd
	b 2f
	sd v, 0(va)
1:	addiu z, z, 0x100
2:	lui lk, %hi(K(r59fast_fp))
	addu x, z, lk
	addiu x, x, %lo(K(r59fast_fp))
	jalr lk, x
	nop
	bnez y, 3f
	nop
	ld v, 0(va)
	srl x, insn, 16
	andi x, x, 31
	TABLE r59fast_wr
3:	addiu $27, $27, 4
	addiu y, $0, 1
	b .Lcount
	addiu x, $26, R59FAST_DMOVE

/* ---- TRUNC.W.S, C.LT.S, C.LE.S on numbers, with integer code; NaN and results over 31 bits: full
   path. st->fcr31 gets the cause and inexact bits of the full path (r59fpu.c arith). ---- */
.macro FPTAB tab, sh                    /* $2 = FP register (insn >> sh) & 31, or back; x, lk changed */
	srl x, insn, \sh
	andi x, x, 31
	sll x, x, 3
	lui lk, %hi(K(\tab))
	addu x, x, lk
	addiu x, x, %lo(K(\tab))
	jalr $31, x
	nop
.endm
.Lsingle:
	sd $2, R59FAST_V0($26)
	sd $31, R59FAST_RA($26)
	andi y, insn, 0x3f
	xori x, y, 0x0d
	bnez x, .Lcmp
	srl x, insn, 16
	andi x, x, 31
	bnez x, .Lsbad
	nop
	FPTAB r59emu_mfc1_tab, 11
	srl y, $2, 23
	andi y, y, 0xff                 /* exponent */
	sltiu x, y, 158
	beqz x, .Lsbad                  /* 2^31 and more, Inf, NaN */
	sltiu x, y, 127
	bnez x, 2f                      /* below 1: 0 */
	sll z, $2, 1                    /* not 0: inexact */
	sll v, $2, 8
	lui x, 0x8000
	or v, v, x                      /* 1.fraction in bits 31..0 */
	addiu lk, $0, 158
	subu lk, lk, y                  /* 1..31 */
	subu x, $0, lk
	sllv z, v, x                    /* the bits shifted out */
	b 3f
	srlv v, v, lk
2:	move v, $0
3:	bgez $2, 4f
	lw lk, R59FAST_ST($26)
	subu v, $0, v
4:	lw y, R59EMU_ST_FCR31(lk)
	addiu x, $0, 0x3f
	sll x, x, 12
	or y, y, x
	xor y, y, x                     /* cause bits off */
	beqz z, 5f
	andi x, y, 0x80
	bnez x, .Lsbad                  /* inexact enabled */
	ori y, y, 0x1004
5:	sw y, R59EMU_ST_FCR31(lk)
	move $2, v
	FPTAB r59emu_mtc1_tab, 6
	addiu x, $26, R59FAST_CVT
.Lsend:
	ld $2, R59FAST_V0($26)
	ld $31, R59FAST_RA($26)
	andi lk, um, 2
	beqz lk, 1f
	addiu $27, $27, 4
	lw $27, R59FAST_START($26)      /* it was in a delay slot */
1:	b .Lcount
	addiu y, $0, 1

.Lcmp:
	andi x, insn, 0x7fd             /* 3c LT, 3e LE; condition code 0 */
	xori x, x, 0x3c
	bnez x, .Lsbad
	lui y, 0x7f80
	FPTAB r59emu_mfc1_tab, 11
	sll z, $2, 1
	srl z, z, 1                     /* magnitude */
	sltu x, y, z
	bnez x, .Lsbad                  /* NaN */
	nop
	bgez $2, 1f
	nop
	subu z, $0, z
1:	FPTAB r59emu_mfc1_tab, 16
	sll v, $2, 1
	srl v, v, 1
	sltu x, y, v
	bnez x, .Lsbad
	nop
	bgez $2, 1f
	nop
	subu v, $0, v
1:	andi x, insn, 2
	bnez x, 2f
	slt y, v, z                     /* fs > ft */
	b 3f
	slt y, z, v                     /* fs < ft */
2:	xori y, y, 1
3:	lw lk, R59FAST_ST($26)
	lw z, R59EMU_ST_FCR31(lk)
	addiu x, $0, 0x3f
	sll x, x, 12
	or z, z, x
	xor z, z, x
	sw z, R59EMU_ST_FCR31(lk)
	cfc1 z, $31
	lui x, 0x0080
	or z, z, x
	xor z, z, x
	sll y, y, 23
	or z, z, y
	ctc1 z, $31                     /* condition bit */
	b .Lsend
	addiu x, $26, R59FAST_SINGLE

.Lsbad:
	ld $2, R59FAST_V0($26)
	b r59fast_slow
	ld $31, R59FAST_RA($26)

/* ---- LL SC LLD SCD ---- */
.Lllsc:
	srl x, insn, 21
	andi x, x, 31
	TABLE r59fast_rd
	sll va, insn, 16
	sra va, va, 16
	addu va, v, va
	CHECK 3, r59fast_slow
	srl y, insn, 27                 /* bit 1: 64-bit, bit 2: store */
	andi x, y, 2
	beqz x, 1f
	andi x, va, 7
	bnez x, r59fast_slow
1:	andi x, y, 4
	bnez x, .Lsc
	andi x, y, 2
	bnez x, .Llld
	nop

/* LL: "ll X; addiu Y,X,n; [or T,Y,zero;] sc T" on one address (interlocked add, the compiler's and
   the kernel's form) is done as a whole: X = old, Y = old + n, T = 1. Any other code: LL only. */
	lw z, 0(va)
	addiu x, $27, 12
	xor x, x, $27
	srl x, x, 12
	bnez x, .Lll1                   /* the next 3 words are not all in this page */
	nop
	lw y, 4($27)
	srl x, insn, 16
	andi x, x, 31
	ori x, x, 0x120                 /* addiu ?, X */
	srl lk, y, 21
	bne lk, x, .Lll1
	sll v, y, 16
	sra v, v, 16
	addu v, z, v                    /* new value */
	srl y, y, 16
	andi y, y, 31                   /* Y: not zero, not the base */
	beqz y, .Lll1
	srl x, insn, 21
	andi x, x, 31
	beq x, y, .Lll1
	srl lk, insn, 16
	andi lk, lk, 31                 /* X: not zero, not the base */
	beqz lk, .Lll1
	nop
	beq x, lk, .Lll1
	nop
	lw lk, 8($27)
	srl x, lk, 26
	xori x, x, 0x38
	beqz x, 2f                      /* sc Y */
	sll x, y, 21
	xor x, x, lk
	xori x, x, 0x25                 /* or T, Y, zero: T << 11 is left */
	andi y, x, 0xf800
	bne y, x, .Lll1
	srl y, y, 11
	beqz y, .Lll1
	srl x, insn, 21
	andi x, x, 31
	beq x, y, .Lll1
	nop
	lw lk, 12($27)
2:	sll x, y, 16                    /* lk must be "sc y" with the base and offset of the LL */
	xor x, x, lk
	xor x, x, insn
	lui lk, 0x001f
	and lk, insn, lk
	xor x, x, lk
	lui lk, 0x2000
	bne x, lk, .Lll1
	nop
	sw v, 0(va)                     /* a fault here: nothing was changed */
	lw x, R59FAST_ST($26)
	sw $0, 0(x)
	move y, v
	move v, z
	srl x, insn, 16
	andi x, x, 31
	TABLE r59fast_wr                /* X */
	lw insn, 4($27)
	move v, y
	srl x, insn, 16
	andi x, x, 31
	TABLE r59fast_wr                /* Y */
	lw insn, 8($27)
	srl x, insn, 26
	xori x, x, 0x38
	beqz x, 3f
	addiu $27, $27, 12
	lw insn, 0($27)
	addiu $27, $27, 4
3:	addiu v, $0, 1
	srl x, insn, 16
	andi x, x, 31
	TABLE r59fast_wr                /* T */
	addiu y, $0, 2
	b .Lcount
	addiu x, $26, R59FAST_LLSC

.Llld:
	b .Lll2
	ld v, 0(va)
.Lll1:
	move v, z
.Lll2:
	srl x, insn, 16
	andi x, x, 31
	TABLE r59fast_wr
	lw x, R59FAST_ST($26)
	addiu y, $0, 1
	b .Lcount4
	sw y, 0(x)

.Lsc:
	lw z, R59FAST_ST($26)
	lw z, 0(z)
	beqz z, 2f
	srl x, insn, 16
	andi x, x, 31
	TABLE r59fast_rd
	andi x, y, 2
	bnez x, 1f
	nop
	b 2f
	sw v, 0(va)
1:	sd v, 0(va)
2:	lw x, R59FAST_ST($26)
	sw $0, 0(x)
	move v, z
	srl x, insn, 16
	andi x, x, 31
	TABLE r59fast_wr
	addiu y, $0, 1
.Lcount4:
	addiu $27, $27, 4
	b .Lcount
	addiu x, $26, R59FAST_LLSC

/* ---- an access above raised an exception ---- */
	.globl r59fast_fault
	.ent r59fast_fault
r59fast_fault:
	lui $26, %hi(K(r59fast_area))
	addiu $26, $26, %lo(K(r59fast_area))
	sw $0, R59FAST_ARMED($26)
	lw y, R59FAST_FAULTS($26)
	addiu y, y, 1
	sw y, R59FAST_FAULTS($26)
	mfc0 x, $14
	bne x, $27, .Lfault2            /* not the instruction that trapped */
	nop
	lui x, %hi(K(r59emu_frame0 + R59EMU_F_PRE))
	sw $0, %lo(K(r59emu_frame0 + R59EMU_F_PRE))(x)
	GETT
	mfc0 $27, $13                   /* Cause with ExcCode 10; BD is still the one of the trap */
	ori $27, $27, 0x7c
	xori $27, $27, 0x7c ^ (10 << 2)
	j r59emu_save1
#ifdef R59FAST_CAUSE
	sw $27, R59FAST_CAUSE($0)
#else
	nop
#endif
.Lfault2:                               /* the ones before it are done: it traps again as the first one */
	b .Ldone
	nop
	.end r59fast_fault

/* ---- register tables: jalr lk, table + n * size ---- */
	.p2align 6
r59fast_rd:                             /* v = guest register n */
	.irp n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	jr lk
	.if (\n >= 8) && (\n <= 15)
	ld v, 8 * (\n - 8)($26)
	.elseif (\n == 26) || (\n == 27)
	move v, $0
	.else
	or v, $\n, $0
	.endif
	.endr
r59fast_wr:                             /* guest register n = v */
	.irp n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	jr lk
	.if (\n >= 8) && (\n <= 15)
	sd v, 8 * (\n - 8)($26)
	.elseif (\n == 0) || (\n == 26) || (\n == 27)
	nop
	.else
	or $\n, v, $0
	.endif
	.endr
	.p2align 6
r59fast_fp:                             /* 16 x LDC1, 16 x SDC1 of an even/odd pair; va 8-byte aligned */
	.irp n, 0,2,4,6,8,10,12,14,16,18,20,22,24,26,28,30
	.word 0xc5200000 | (\n << 16)   /* lwc1 $f(n), 0(va) */
	jr lk
	.word 0xc5210004 | (\n << 16)   /* lwc1 $f(n+1), 4(va) */
	nop
	.endr
	.irp n, 0,2,4,6,8,10,12,14,16,18,20,22,24,26,28,30
	.word 0xe5200000 | (\n << 16)   /* swc1 */
	jr lk
	.word 0xe5210004 | (\n << 16)
	nop
	.endr
