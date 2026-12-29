/* r59emu internal definitions. */
#ifndef R59INT_H
#define R59INT_H
#include "r59emu.h"

#define ST_ERL 0x00000004u
#define ST_KSU 0x00000018u
#define ST_CU1 0x20000000u
#define CAUSE_BD 0x80000000u

#define FCSR_C 0x00800000u
#define FCSR_FS 0x01000000u
#define FCSR_MASK 0x0183ffffu /* writable R4000 FCR31 bits */

/* internal status: 0 = done, else R59EMU_NOTMINE or R59EMU_RAISE */
#define OK 0

struct emu {
	struct r59emu_frame *f;
	uint32_t code; /* ExcCode of the trap */
	int mem;       /* FP state in f->fpu (CU1 was 0) */
	int user;      /* trap came from user mode */
};

static inline uint64_t sx32(uint32_t v)
{
	return (uint64_t)(int64_t)(int32_t)v;
}

static inline uint64_t getr(struct emu *e, unsigned n)
{
	return e->f->gpr[n][0];
}

static inline void setr(struct emu *e, unsigned n, uint64_t v)
{
	if (n)
		e->f->gpr[n][0] = v;
}

int r59_raise(struct emu *e, uint32_t code, uint32_t badv, uint32_t flags);
int r59_bad(struct emu *e);
int r59_no64(struct emu *e);
int r59_load(struct emu *e, uint32_t va, unsigned size, uint64_t *v);
int r59_store(struct emu *e, uint32_t va, unsigned size, uint64_t v);

/* FP part (r59fpu.c) */
int r59_fpu(struct emu *e, uint32_t w);
int r59_fpu_ldst(struct emu *e, uint32_t w);
int r59_fpu_cond(struct emu *e);
#endif
