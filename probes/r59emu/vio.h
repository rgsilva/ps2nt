/* Layout of struct vio (one test vector's register file), shared by C and assembly. */
#ifndef VIO_H
#define VIO_H

#define VIO_GPR   0x000 /* 32 x u64 */
#define VIO_HI    0x100
#define VIO_LO    0x108
#define VIO_FPR   0x110 /* 32 x u32 */
#define VIO_FCSR  0x190 /* hardware FCR31: in = ctc1 value, out = cfc1 value */
#define VIO_PATH  0x194 /* 0xdead: no branch; 0: fall through; else: taken */
#define VIO_STOFF 0x198 /* Status for the instruction (memory FP mode: CU1 = 0) */
#define VIO_STON  0x19c /* Status after it */
#define VIO_MEM   0x1a0 /* 4 x u64 */
#define VIO_SAVE  0x1c0 /* 12 x u64: s0-s7, gp, fp, ra, sp */
#define VIO_SIZE  0x220

#define PATH_INIT 0xdead

#ifndef __ASSEMBLER__
#include <stdint.h>
struct vio {
	uint64_t gpr[32];
	uint64_t hi, lo;
	uint32_t fpr[32];
	uint32_t fcsr, path, st_off, st_on;
	uint64_t mem[4];
	uint64_t save[12];
} __attribute__((aligned(16)));
_Static_assert(sizeof(struct vio) == VIO_SIZE, "VIO_SIZE");
_Static_assert(__builtin_offsetof(struct vio, mem) == VIO_MEM, "VIO_MEM");

/* operand kinds in the vector table */
#define VK_LIT 0
#define VK_MEM 1 /* value = offset into vio.mem */
#define VK_TGT 2 /* the taken-branch label */
#define VK_LINK 3 /* branch address + 8 */
#define VK_EITHER 4 /* the input value or branch address + 8 (hardware may write the link first) */

#define VP_NONE 0
#define VP_FALL 1
#define VP_TAKEN 2

#define VR_NOTRAP 0xbad /* the instruction did not trap */

struct vec {
	const char *group, *name;
	void (*fn)(struct vio *);
	const char *br, *tgt;
	uint8_t mem;  /* FP state in memory (CU1 = 0 for the instruction) */
	uint8_t kin[32], kout[32];
	uint64_t gin[32], gout[32];
	uint64_t hi_in, lo_in, hi_out, lo_out;
	uint32_t fin[32], fout[32];
	uint32_t fcsr_in, c_out; /* hardware FCR31 in; expected condition bit */
	uint32_t hwfl_out;	 /* expected flags U O Z V (bits 3-6) in the hardware FCR31 */
	uint32_t f31_in, f31_out; /* R4000 FCR31 (state or memory block) */
	uint64_t mem_in[4], mem_out[4];
	uint8_t llbit_in, llbit_out, path, ntrap, count;
	uint8_t rbkind, lokind; /* kinds of raise_badvaddr and LO */
	uint32_t result, rcode, rbadv, rflags;
};
#endif
#endif
