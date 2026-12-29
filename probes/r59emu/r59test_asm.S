/* r59emu PS2 test: exception glue, retry loops, context save/restore, timing loops. */
#include "vecmac.h"
#include "r59test.h"
#include "r59emu.h"

	.set noreorder
	.set noat

#define K(sym) (sym + 0x80000000)
#define FUNC(name) .globl name; .ent name; name:
#define END(name) .end name

	.text
TAB_BEGIN(htab)

/* ---- next handler after r59emu_vector: k0/k1 only ----
   armed: count, keep Cause, resume after the instruction (EPC + 4, or + 8 in a delay slot).
   not armed, or more than 30000: panic. */
	.p2align 4
FUNC(t_next)
	lui $26, %hi(K(t_ctl))
	addiu $26, $26, %lo(K(t_ctl))
	lw $27, CTL_ARMED($26)
	beqz $27, 9f
	nop
	lw $27, CTL_NTRAP($26)
	addiu $27, $27, 1
	sw $27, CTL_NTRAP($26)
	sltiu $27, $27, 30000
	beqz $27, 9f
	nop
	/* epcsum = epcsum * 2 ^ word for EPC and the results of the emulator */
	sd $8, CTL_T0($26)
	sd $9, CTL_T1($26)
	lui $9, %hi(K(r59emu_frame0))
	addiu $9, $9, %lo(K(r59emu_frame0))
	lw $27, CTL_EPCSUM($26)
	mfc0 $8, $14
	sll $27, $27, 1
	xor $27, $27, $8
	.irp o, R59EMU_F_RESULT, R59EMU_F_RCODE, R59EMU_F_RBADV, R59EMU_F_RFLAGS
	lw $8, \o($9)
	sll $27, $27, 1
	xor $27, $27, $8
	.endr
	sw $27, CTL_EPCSUM($26)
	ld $8, CTL_T0($26)
	ld $9, CTL_T1($26)
	mfc0 $27, $13
	sw $27, CTL_CAUSE($26)
	bltz $27, 1f
	mfc0 $27, $14
	addiu $27, $27, -4
1:	addiu $27, $27, 8
	mtc0 $27, $14
	sync.p
	eret
	nop
9:	b t_panic_entry
	ori $27, $0, 0x181
END(t_next)

/* ---- vector 0x180 with the fast path, as in the firmware (fw/ntvec.S nt_v180) ---- */
	.p2align 4
FUNC(t_vec_fast)
	mfc0 $26, $13
	andi $26, $26, 0x7c
	xori $26, $26, 0x28
	bnez $26, 1f
	lui $26, %hi(K(r59fast_area))
	j r59fast_ri
	nop
1:	lw $26, %lo(K(r59fast_area + R59FAST_ARMED))($26)
	beqz $26, t_vec_other
	nop
	j r59fast_fault
	nop
END(t_vec_fast)

/* ---- vector 0x180 without it ---- */
FUNC(t_vec_other)
	lui $26, %hi(K(t_ctl))
	lw $26, %lo(K(t_ctl) + CTL_USER)($26)
	beqz $26, 1f
	mfc0 $26, $13
	andi $26, $26, 0x7c
	xori $26, $26, 0x20
	beqz $26, 2f
	nop
1:	j r59emu_vector
	nop
/* syscall at the end of t_user: back to its caller in kernel mode */
2:	lui $26, %hi(K(t_ctl))
	addiu $26, $26, %lo(K(t_ctl))
	sw $0, CTL_USER($26)
	lw $27, CTL_URA($26)
	mtc0 $27, $14
	mfc0 $27, $12
	ori $27, $27, 0x18
	xori $27, $27, 0x18
	mtc0 $27, $12
	sync.p
	eret
	nop
END(t_vec_other)

/* void t_user(void (*fn)(void *), void *arg): calls fn(arg) in user mode (interrupts off) */
FUNC(t_user)
	lui $26, %hi(t_ctl)
	addiu $26, $26, %lo(t_ctl)
	lui $27, %hi(1f)
	addiu $27, $27, %lo(1f)
	sw $27, CTL_URA($26)
	addiu $27, $0, 1
	sw $27, CTL_USER($26)
	addiu $29, $29, -16
	sd $31, 0($29)
	mtc0 $4, $14
	mfc0 $27, $12
	ori $27, $27, 0x12              /* KSU = user, EXL */
	mtc0 $27, $12
	lui $31, %hi(2f)
	addiu $31, $31, %lo(2f)
	move $4, $5
	sync.p
	eret
	nop
2:	addiu $3, $0, 0xff              /* PCSX2 looks at v1 (its system call emulation) */
	syscall
	nop
1:	ld $31, 0($29)
	jr $31
	addiu $29, $29, 16
END(t_user)

/* void fuzz_fn(struct vio *): the instructions patched at fuzz_code with all registers loaded */
FUNC(fuzz_fn)
	VPRO
	.globl fuzz_code
fuzz_code:
	.rept FUZZ_WORDS
	nop
	.endr
	VEPI
END(fuzz_fn)

/* ---- cost split: handlers for one RI instruction (EPC + 4), each a part of the full path ---- */
FUNC(t_vec_null)                        /* exception entry, EPC, eret */
	mfc0 $26, $14
	addiu $26, $26, 4
	mtc0 $26, $14
	sync.p
	eret
	nop
END(t_vec_null)

FUNC(t_skip)                            /* instead of r59emu_handle: EPC + 4 (register save/restore stay) */
	lw $2, R59EMU_F_EPC($4)
	addiu $2, $2, 4
	sw $2, R59EMU_F_EPC($4)
	jr $31
	move $2, $0
END(t_skip)

/* ---- vector stubs jump here with k1 = vector offset ---- */
FUNC(t_panic_entry)
	lui $26, %hi(K(t_ctl))
	addiu $26, $26, %lo(K(t_ctl))
	sw $27, CTL_PVEC($26)
	mfc0 $27, $13
	sw $27, CTL_PCAUSE($26)
	mfc0 $27, $14
	sw $27, CTL_PEPC($26)
	mfc0 $27, $8
	sw $27, CTL_PBADV($26)
	mfc0 $27, $12
	sw $27, CTL_PSTATUS($26)
	sw $31, CTL_PRA($26)
	sw $29, CTL_PSP($26)
	lui $29, %hi(K(panic_stack + PANIC_STACK - 16))
	addiu $29, $29, %lo(K(panic_stack + PANIC_STACK - 16))
	lui $25, %hi(c_panic)
	addiu $25, $25, %lo(c_panic)
	jr $25
	nop
END(t_panic_entry)

/* void t_watchdog(void): from C inside the emulator; switch to the panic stack */
FUNC(t_watchdog)
	lui $26, %hi(K(t_ctl))
	addiu $26, $26, %lo(K(t_ctl))
	b t_panic_entry
	ori $27, $0, 0x999
END(t_watchdog)

/* D cache write-back+invalidate, I cache invalidate; sync.l / sync.p around every op */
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

/* ---- retry loops: LL or LLD, one ALU instruction, SC or SCD, and a branch-likely back with the next LL
   or LLD in its delay slot, the form that a compiler makes for interlocked functions ---- */
#define LL(rt, off, rs)  EMU(0xc0000000 | (rs) << 21 | (rt) << 16 | (off))
#define SC(rt, off, rs)  EMU(0xe0000000 | (rs) << 21 | (rt) << 16 | (off))
#define LLD(rt, off, rs) EMU(0xd0000000 | (rs) << 21 | (rt) << 16 | (off))
#define SCD(rt, off, rs) EMU(0xf0000000 | (rs) << 21 | (rt) << 16 | (off))

/* u32 at_swap(u32 *p, u32 v): *p = v, returns the old value. ALU instruction: a register copy */
FUNC(at_swap)
	LL(3, 0, 4)
1:	or $10, $5, $0
	SC(10, 0, 4)
	beql $0, $10, 1b
	LL(3, 0, 4)
	jr $31
	or $2, $3, $0
END(at_swap)

/* u32 at_inc(u32 *p): *p += 1, returns the new value. The sum goes to a second register: the one of the
   LL must keep the old value */
FUNC(at_inc)
	LL(12, 0, 4)
1:	addiu $13, $12, 1
	SC(13, 0, 4)
	beql $0, $13, 1b
	LL(12, 0, 4)
	jr $31
	addiu $2, $12, 1
END(at_inc)

/* void at_count(u32 *p): *p += 1 with one register for LL, sum and SC, an offset and another base register */
FUNC(at_count)
	addiu $24, $4, -8
	LL(9, 8, 24)
1:	addiu $9, $9, 1
	SC(9, 8, 24)
	beql $9, $0, 1b
	LL(9, 8, 24)
	jr $31
	nop
END(at_count)

/* u64 at_add64(u64 *p, s32 v): *p += v, returns the new value */
FUNC(at_add64)
	LLD(14, 0, 4)
1:	daddu $15, $14, $5
	SCD(15, 0, 4)
	beql $0, $15, 1b
	LLD(14, 0, 4)
	jr $31
	daddu $2, $14, $5
END(at_add64)

/* u32 at_swap_trap(u32 *p, u32 v): at_swap with a trap between the first LL and SC. The trap clears the link:
   the first SC fails, the loop runs again. */
FUNC(at_swap_trap)
	LL(3, 0, 4)
	teq $0, $0
1:	or $10, $5, $0
	SC(10, 0, 4)
	beql $0, $10, 1b
	LL(3, 0, 4)
	jr $31
	or $2, $3, $0
END(at_swap_trap)

/* ---- FP context: void ctx_save(u64 *p), ctx_load(const u64 *p): 16 x sdc1 / ldc1, $f0, $f2 ... $f30 ---- */
#define EVEN 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
FUNC(ctx_save)
	.irp n, EVEN
	EMU(0xf4800000 | \n << 17 | \n << 3)
	.endr
	jr $31
	nop
END(ctx_save)

FUNC(ctx_load)
	.irp n, EVEN
	EMU(0xd4800000 | \n << 17 | \n << 3)
	.endr
	jr $31
	nop
END(ctx_load)

/* void fpr_put(const u32 *v), fpr_get(u32 *v): 32 x lwc1 / swc1 (native) */
FUNC(fpr_put)
	.irp n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	lwc1 $f\n, 4*\n($4)
	.endr
	jr $31
	nop
END(fpr_put)

FUNC(fpr_get)
	.irp n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	swc1 $f\n, 4*\n($4)
	.endr
	jr $31
	nop
END(fpr_get)

/* int bc1_ceq(const u32 *ab): $f2/$f3 = ab[0..1], $f4/$f5 = ab[2..3]; emulated c.eq.d, then a
   native bc1t reads the condition bit. Returns 1 if taken. */
FUNC(bc1_ceq)
	lwc1 $f2, 0($4)
	lwc1 $f3, 4($4)
	lwc1 $f4, 8($4)
	lwc1 $f5, 12($4)
	EMU(0x46241032)	/* c.eq.d $f2, $f4 */
	bc1t 1f
	nop
	jr $31
	addiu $2, $0, 0
1:	jr $31
	addiu $2, $0, 1
END(bc1_ceq)

/* int bc1_clt(const u32 *ab): emulated c.lt.d $f2, $f4, then native bc1f. Returns 1 if bc1f taken. */
FUNC(bc1_clt)
	lwc1 $f2, 0($4)
	lwc1 $f3, 4($4)
	lwc1 $f4, 8($4)
	lwc1 $f5, 12($4)
	EMU(0x4624103c)	/* c.lt.d $f2, $f4 */
	bc1f 1f
	nop
	jr $31
	addiu $2, $0, 0
1:	jr $31
	addiu $2, $0, 1
END(bc1_clt)

/* void up_ll(u64 *b): b[0..1] -> $8, b[2..3] -> $9 (128 bits); ll $8, 64(a0); $8 -> b[4..5],
   $9 -> b[6..7]. Shows what an emulated instruction does to bits 127..64. */
FUNC(up_ll)
	lq $8, 0($4)
	lq $9, 16($4)
	EMU(0xc0880040)	/* ll $8, 64($4) */
	sq $8, 32($4)
	sq $9, 48($4)
	jr $31
	nop
END(up_ll)

/* u32 link_probe(void *m): jal with an unaligned ll in its slot (raise, resumed after the
   slot by t_next). Returns $31 as left by the hardware and the emulator; *(u32 *)(m+8) = jal address. */
FUNC(link_probe)
	move $12, $31
	lui $31, 0x7777
	lui $13, %hi(1f)
	addiu $13, $13, %lo(1f)
	sw $13, 8($4)
1:	jal 2f
	EMU(0xc0880001)	/* ll $8, 1($4) */
2:	move $2, $31
	jr $12
	move $31, $12
END(link_probe)

/* u32 time_llsc(u32 *p, int n): Count cycles for n x (ll; sc) */
FUNC(time_llsc)
	mfc0 $3, $9
1:	EMU(0xc0880000)	/* ll $8, 0($4) */
	EMU(0xe0880000)	/* sc $8, 0($4) */
	addiu $5, $5, -1
	bnez $5, 1b
	nop
	mfc0 $2, $9
	jr $31
	subu $2, $2, $3
END(time_llsc)

/* u32 time_addd(int n): Count cycles for n x add.d $f0, $f2, $f4 */
FUNC(time_addd)
	mfc0 $3, $9
1:	EMU(0x46241000)	/* add.d $f0, $f2, $f4 */
	addiu $4, $4, -1
	bnez $4, 1b
	nop
	mfc0 $2, $9
	jr $31
	subu $2, $2, $3
END(time_addd)

/* u32 time_loop(int n): the same loop with one nop */
FUNC(time_loop)
	mfc0 $3, $9
1:	nop
	addiu $4, $4, -1
	bnez $4, 1b
	nop
	mfc0 $2, $9
	jr $31
	subu $2, $2, $3
END(time_loop)

/* timing loops: Count cycles for n rounds; $4 = memory (32-byte aligned), $5 = n */
.macro TLOOP name
FUNC(\name)
	mfc0 $3, $9
1:
.endm
.macro TEND name
	addiu $5, $5, -1
	bnez $5, 1b
	nop
	mfc0 $2, $9
	jr $31
	subu $2, $2, $3
END(\name)
.endm

TLOOP time_ldc1
	EMU(0xd4800000)	/* ldc1 $f0, 0(a0) */
	nop
TEND time_ldc1
TLOOP time_ll
	EMU(0xc0880000)	/* ll $8, 0(a0) */
	nop
TEND time_ll
TLOOP time_inc		/* interlocked add with a register copy before the SC */
	LL(6, 0, 4)
	addiu $6, $6, 1
	or $7, $6, $0
	SC(7, 0, 4)
TEND time_inc
TLOOP time_copy		/* 64 bytes: 8 x ldc1, 8 x sdc1. $5 = source, $6 = n */
	.irp n, 0, 1, 2, 3, 4, 5, 6, 7
	EMU(0xd4a00000 | \n << 17 | \n << 3)
	.endr
	.irp n, 0, 1, 2, 3, 4, 5, 6, 7
	EMU(0xf4800000 | \n << 17 | \n << 3)
	.endr
	addiu $6, $6, -1
	bnez $6, 1b
	nop
	mfc0 $2, $9
	jr $31
	subu $2, $2, $3
END(time_copy)
TLOOP time_fill		/* 64 bytes: 8 x sdc1, the last one in the delay slot */
	.irp n, 0, 1, 2, 3, 4, 5, 6
	EMU(0xf4800000 | \n << 3)
	.endr
	addiu $5, $5, -1
	bnez $5, 1b
	EMU(0xf4800038)
	mfc0 $2, $9
	jr $31
	subu $2, $2, $3
END(time_fill)
TLOOP time_trunc
	EMU(0x4600100d)	/* trunc.w.s $f0, $f2 */
	nop
TEND time_trunc
TLOOP time_clt
	EMU(0x4604103c)	/* c.lt.s $f2, $f4 */
	nop
TEND time_clt
TLOOP time_dmtc1
	EMU(0x44a20000)	/* dmtc1 v0, $f0 */
	nop
TEND time_dmtc1

TAB_END(htab)
