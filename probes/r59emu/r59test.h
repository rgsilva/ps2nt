/* r59emu PS2 test: t_ctl layout, shared by C and assembly. */
#ifndef R59TEST_H
#define R59TEST_H

#define CTL_ARMED   0x00 /* 1: t_next resumes after a non-emulated trap */
#define CTL_NTRAP   0x04 /* traps seen by t_next */
#define CTL_CAUSE   0x08 /* Cause of the last one */
#define CTL_EPCSUM  0x0c /* over all traps: EPC and the emulator's results */
#define CTL_PVEC    0x10 /* panic: vector (0x181 = t_next not armed, 0x999 = watchdog) */
#define CTL_PCAUSE  0x14
#define CTL_PEPC    0x18
#define CTL_PBADV   0x1c
#define CTL_PSTATUS 0x20
#define CTL_PRA     0x24
#define CTL_PSP     0x28
#define CTL_USER    0x2c /* not 0: a syscall ends t_user */
#define CTL_URA     0x30
#define CTL_USP     0x34
#define CTL_T0      0x38 /* t_next: saved t0, t1 */
#define CTL_T1      0x40
#define PANIC_STACK 0x4000
#define FUZZ_WORDS  40   /* instruction slots of fuzz_fn */

#ifndef __ASSEMBLER__
#include <stdint.h>
struct t_ctl {
	volatile uint32_t armed, ntrap, cause, epcsum;
	uint32_t pvec, pcause, pepc, pbadv, pstatus, pra, psp;
	uint32_t user, ura, usp;
	uint64_t t0, t1;
};
extern struct t_ctl t_ctl;
extern uint8_t panic_stack[PANIC_STACK];
#endif
#endif
