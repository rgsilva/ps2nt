/* Loop code generator, NT loop extract table and a small MIPS simulator (shared by the ELF and hosttest). */
#ifndef LOOPGEN_H
#define LOOPGEN_H

#ifdef HOST
#include <stdint.h>
typedef uint32_t u32;
typedef uint16_t u16;
typedef uint8_t u8;
#else
#include <tamtypes.h>
#endif

#define WIN_VA   0x50000000u /* test data window: one TLB pair, 8 KB; next and previous pages unmapped */
#define WIN_SIZE 0x2000u

/* branch kinds */
enum { K_BNE, K_BNEZ, K_BEQ, K_BGTZ, K_BLTZ, K_BGEZ, K_BNEL, K_BNEZL, K_BEQL, K_NUM };
/* delay slot kinds */
enum { S_NOP, S_UPD, S_LOAD, S_STORE, S_UNREL, S_NUM };
extern const char *const k_name[K_NUM];
extern const char *const s_name[S_NUM];

struct sconf {
	int L;    /* words from the branch target to the delay slot, both included */
	int kind; /* K_* */
	int slot; /* S_* */
	int n;    /* wanted iterations */
};

/* 1 if the combination can be built */
int sc_valid(int L, int kind, int slot);
/* Writes entry nop, loop (L words), jr ra, nop to w. Returns the word count; *top = index of the loop top.
   r[32]: initial registers (the caller sets r[25] to the call address). has_cnt: s0 counts iterations. */
int sc_build(const struct sconf *c, u32 *w, int *top, u32 *r, int *has_cnt);

/* NT code blocks (ntcode.h) */
struct ntblk {
	const char *name;
	u32 va, n;
	const u32 *w;
};
extern const struct ntblk nt_funcs[];
extern const int nt_nfuncs;

/* NT loop extracts: words from ntcode.h, register/memory setup per parameter */
#define NX_NP 4
struct ntx {
	const struct ntblk *b;
	int np;
	int p[NX_NP];
	void (*setup)(int p, u32 *r, u8 *m);
};
extern const struct ntx nt_loops[];
extern const int nt_nloops;
/* writes entry nop, the extract, jr ra, nop; returns word count, *top = loop top index */
int nx_build(const struct ntx *x, u32 *w, int *top);

/* default window contents and register markers */
void win_pattern(u8 *m);
void reg_markers(u32 *r);

/* simulator */
enum { SIM_OK, SIM_EOP, SIM_EMEM, SIM_ESTEPS, SIM_EPC };
struct simr {
	int status;
	u32 steps, hits; /* hits: executions of the word at count_va */
	u32 lo, hi;      /* window byte range touched: [lo, hi) */
	u32 bad_pc, bad_w;
};
/* runs code (n words at code_va) from entry_va until `jr ra` and its delay slot; regs: 32 words in/out;
   mem: window copy (WIN_SIZE bytes) */
void sim_run(const u32 *code, u32 code_va, u32 n, u32 entry_va, u32 *regs, u8 *mem, u32 count_va, u32 maxsteps,
             struct simr *res);

#endif
