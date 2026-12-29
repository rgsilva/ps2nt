/* Host test harness for r59emu: fake memory, fake code, fake hardware FPU. */
#ifndef HARNESS_H
#define HARNESS_H
#include <stdint.h>
#include <stdio.h>
#include "r59emu.h"

/* memory regions */
#define HM_RO     1 /* store gives TLB modified */
#define HM_INVAL  2 /* any access gives TLB invalid */
#define HM_REFILL 4 /* any access gives TLB refill */
#define HM_BUS    8 /* any access gives bus error */
struct hregion {
	uint32_t base, size;
	unsigned flags;
	uint8_t *buf;
};
void h_reset(void);
void h_region(uint32_t base, uint32_t size, unsigned flags, uint8_t *buf);
void h_code(uint32_t addr, uint32_t w);
extern uint32_t h_fpr[32], h_fcsr;
extern unsigned h_nload, h_nstore;

/* a fresh frame: kernel mode, CU1 = 1, RI trap at pc (bd: delay slot of the branch at pc) */
struct hctx {
	struct r59emu_frame f;
	struct r59emu_state st;
	struct r59emu_fpu fpu;
};
void h_frame(struct hctx *c, uint32_t pc, int bd, uint32_t code);

/* counting */
struct tgroup {
	const char *name;
	unsigned pass, fail, shown;
};
void t_check(struct tgroup *g, int ok, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
void t_report(struct tgroup *g);
extern unsigned t_total_fail;

int t_fpu(void);
int t_fpu_special(void);
int t_int(void);
int t_branch(void);
int t_mem(void);
int t_stats(void);
#endif
