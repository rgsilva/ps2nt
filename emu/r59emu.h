/* r59emu: trap-and-emulate core for R4000 instructions that the R5900 does not have.
 * Freestanding: no libc, no FP instructions, no global state of its own (see README.md). */
#ifndef R59EMU_H
#define R59EMU_H

/* Byte offsets in struct r59emu_frame, for the assembly stub (R5900 layout: 32-bit pointers). */
#define R59EMU_F_GPR     0x000 /* 32 x 16 bytes */
#define R59EMU_F_HI      0x200
#define R59EMU_F_LO      0x208
#define R59EMU_F_HI1     0x210
#define R59EMU_F_LO1     0x218
#define R59EMU_F_EPC     0x220
#define R59EMU_F_CAUSE   0x224
#define R59EMU_F_STATUS  0x228
#define R59EMU_F_BADV    0x22c
#define R59EMU_F_RESULT  0x230
#define R59EMU_F_RCODE   0x234
#define R59EMU_F_RBADV   0x238
#define R59EMU_F_RFLAGS  0x23c
#define R59EMU_F_INSN    0x240
#define R59EMU_F_PRE     0x244
#define R59EMU_F_ST      0x248 /* first pointer; R5900 only */
#define R59EMU_F_SIZE    0x250 /* R5900 */

/* fast path (r59fast.S): word offsets in r59fast_area; 0x00-0x3f = saved t0-t7 */
#define R59FAST_ARMED   0x40 /* not 0: the fast path makes a memory access */
#define R59FAST_SAMPLE  0x44 /* traps until the next one that takes the full path */
#define R59FAST_LDSD    0x48 /* emulated LDC1/SDC1: kernel, user */
#define R59FAST_LLSC    0x50 /* emulated LL/SC/LLD/SCD: kernel, user */
#define R59FAST_TRAPS   0x58 /* traps done here */
#define R59FAST_ST      0x5c /* struct r59emu_state * (set before the vector is installed) */
#define R59FAST_FAULTS  0x60 /* faults of our accesses */
#define R59FAST_START   0x64 /* first PC of the run; branch outcome */
#define R59FAST_DMOVE   0x68 /* emulated DMFC1/DMTC1: kernel, user */
#define R59FAST_TMP     0x70 /* double word */
#define R59FAST_CVT     0x78 /* emulated TRUNC.W.S: kernel, user */
#define R59FAST_SINGLE  0x80 /* emulated C.LT.S C.LE.S: kernel, user */
#define R59FAST_V0      0x88 /* saved v0, ra */
#define R59FAST_RA      0x90
#define R59FAST_SIZE    0xc0
#define R59FAST_PERIOD  127  /* one of so many traps takes the full path (PC table) */
#define R59EMU_ST_FCR31 0x04 /* offsets in struct r59emu_state */
#define R59EMU_ST_STATS 0x10
#define R59EMU_STATS_WEIGHT 0 /* offset of r59emu_stats.weight */

/* r59emu_handle results */
#define R59EMU_HANDLED 0 /* done: return to f->epc */
#define R59EMU_NOTMINE 1 /* nothing changed: give the original exception to the OS */
#define R59EMU_RAISE   2 /* nothing changed (except FCR31 cause for code 15): give exception
                            f->raise_code to the OS, at the original EPC */

/* exception codes (Cause.ExcCode) */
#define R59EMU_EXC_MOD  1
#define R59EMU_EXC_TLBL 2
#define R59EMU_EXC_TLBS 3
#define R59EMU_EXC_ADEL 4
#define R59EMU_EXC_ADES 5
#define R59EMU_EXC_DBE  7
#define R59EMU_EXC_RI   10
#define R59EMU_EXC_CPU  11 /* always with Cause.CE = 1 */
#define R59EMU_EXC_OV   12
#define R59EMU_EXC_FPE  15

/* f->raise_flags */
#define R59EMU_RF_REFILL 1 /* TLB code 2/3: no TLB entry (refill), not "invalid" */
#define R59EMU_RF_BD     2 /* the OS must see Cause.BD = 1 (EPC is already the branch) */

/* hook return value: 0, or an exception code, ORed with R59EMU_HOOK_REFILL for a refill */
#define R59EMU_HOOK_REFILL 0x100

/* r59emu_state.opts */
#define R59EMU_OPT_USER64 1 /* allow 64-bit ops in user mode (R4000 with UX=0 gives RI) */

#ifndef __ASSEMBLER__
#include <stdint.h>

/* statistics classes of emulated instructions (r59emu_stats.cls) */
enum {
	R59EMU_C_LLSC,    /* LL SC LLD SCD */
	R59EMU_C_MULDIV,  /* DMULT DMULTU DDIV DDIVU */
	R59EMU_C_LDSD,    /* LDC1 SDC1 */
	R59EMU_C_DARITH,  /* ADD SUB MUL DIV .D */
	R59EMU_C_DOTHER,  /* SQRT ABS MOV NEG .D */
	R59EMU_C_CVT,     /* CVT ROUND TRUNC CEIL FLOOR (any format) */
	R59EMU_C_CMP,     /* C.cond.D */
	R59EMU_C_DMOVE,   /* DMFC1 DMTC1 */
	R59EMU_C_SINGLE,  /* .S and .W ops, LWC1 SWC1, MFC1 MTC1, CFC1 CTC1 (memory mode) */
	R59EMU_C_BC1,     /* BC1T BC1F (memory mode) */
	R59EMU_C_OTHER,
	R59EMU_NCLASS
};
#define R59EMU_PCSLOTS 128

/* Optional counters (r59emu_state.stats). Plain 32-bit counters, written with EXL = 1. */
struct r59emu_stats {
	uint32_t weight;                /* first member: PC table count of the next trap (0: see sampled) */
	uint32_t sampled;               /* 1: a trap with weight 0 is not put into the PC table (r59fast.S sets the
	                                   weight of 1 of R59FAST_PERIOD traps); 0: it counts as 1 */
	uint32_t full;                  /* RI/CpU traps seen by r59emu_handle */
	uint32_t cls[2][R59EMU_NCLASS]; /* [0] kernel, [1] user: emulated instructions */
	uint32_t slot;                  /* of them: in a branch delay slot */
	uint32_t notmine, raise;        /* traps not emulated / emulated with an exception to deliver */
	uint32_t pc_lost;               /* emulated instructions whose PC found no free slot */
	uint32_t pc_va[R59EMU_PCSLOTS]; /* trapping PC (EPC), 0 = free */
	uint32_t pc_w[R59EMU_PCSLOTS];  /* instruction word emulated there (delay slot: the word of the slot) */
	uint32_t pc_n[R59EMU_PCSLOTS];  /* traps with that PC and word (sum of the weights) */
	uint32_t nm_pc[8], nm_insn[8], nm_cause[8]; /* last traps not emulated: index notmine & 7 */
};

/* One per CPU. Owned by the firmware. */
struct r59emu_state {
	uint32_t llbit;  /* offset 0: set by LL/LLD, cleared by SC/SCD and r59emu_clear_link */
	uint32_t fcr31;  /* R4000 FCR31 for the hardware-register FP mode (bit 23 unused) */
	uint32_t opts;   /* R59EMU_OPT_* */
	uint32_t count;  /* instructions handled */
	struct r59emu_stats *stats; /* NULL: no statistics */
};

/* FP state in memory: used when the trap comes with Status.CU1 = 0. */
struct r59emu_fpu {
	uint32_t fpr[32]; /* FR=0: double n is fpr[n] (low word) and fpr[n+1] (high word), n even */
	uint32_t fcr31;   /* full R4000 FCR31 */
	uint32_t fcr0;    /* value for CFC1 $0 */
};

struct r59emu_frame {
	/* gpr[n][0]: bits 63..0, used by the core. gpr[n][1]: bits 127..64, kept by the stub only. */
	uint64_t gpr[32][2];
	uint64_t hi, lo;   /* bits 63..0 of the R5900 HI/LO */
	uint64_t hi1, lo1; /* bits 127..64 (HI1/LO1), kept by the stub only */
	uint32_t epc, cause, status, badvaddr; /* CP0 values at the trap */
	/* output */
	uint32_t result;         /* R59EMU_HANDLED / NOTMINE / RAISE */
	uint32_t raise_code;     /* R59EMU_EXC_* */
	uint32_t raise_badvaddr; /* for codes 1..5 */
	uint32_t raise_flags;    /* R59EMU_RF_* */
	uint32_t insn;           /* the instruction word that was looked at */
	uint32_t pre;            /* input: the word at epc if the stub has read it already, else 0 */
	struct r59emu_state *st;
	struct r59emu_fpu *fpu; /* NULL: no memory FP mode; COP1 with CU1 = 0 raises CpU */
} __attribute__((aligned(16)));

/* Emulates the instruction that caused the trap described by f. Returns R59EMU_*. */
int r59emu_handle(struct r59emu_frame *f);

/* The firmware calls this on every exception entry that is not an emulation trap. */
static inline void r59emu_clear_link(struct r59emu_state *st)
{
	st->llbit = 0;
}

/* The fast path in assembly (r59fast.S): counters and register save area, words at R59FAST_*. */
extern uint32_t r59fast_area[R59FAST_SIZE / 4];
/* class counters in it: offset and statistics class */
#define R59FAST_COUNTERS {{R59FAST_LDSD, R59EMU_C_LDSD}, {R59FAST_LLSC, R59EMU_C_LLSC}, {R59FAST_DMOVE, R59EMU_C_DMOVE}, \
			  {R59FAST_CVT, R59EMU_C_CVT}, {R59FAST_SINGLE, R59EMU_C_SINGLE}}

/* Hooks, provided by the platform. va is aligned for size. Return 0 or a hook error code.
   They must not change anything on failure. */
int r59emu_fetch(struct r59emu_frame *f, uint32_t va, uint32_t *insn);
int r59emu_load(struct r59emu_frame *f, uint32_t va, unsigned size, uint64_t *val); /* zero-extended */
int r59emu_store(struct r59emu_frame *f, uint32_t va, unsigned size, uint64_t val);
/* hardware FP registers and the hardware FCR31 (CU1 = 1 mode only) */
uint32_t r59emu_hw_getfpr(unsigned n);
void r59emu_hw_setfpr(unsigned n, uint32_t v);
uint32_t r59emu_hw_getfcsr(void);
void r59emu_hw_setfcsr(uint32_t v);
#endif

#endif
