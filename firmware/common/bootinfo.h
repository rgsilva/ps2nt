/* Hand-off from the launcher (part A) to the firmware (part B). */
#ifndef BOOTINFO_H
#define BOOTINFO_H

#include <stdint.h>

#define BOOTINFO_MAGIC 0x42413250u /* "P2AB" */

/* Fixed physical memory map (see README.md). */
#define PS2_RAM_SIZE  0x02000000u
#define FW_PHYS       0x01f00000u /* firmware code, data, stack: up to the end of RAM */
#define FW_LOAD       (0x80000000u | FW_PHYS)
#define FB_PHYS       0x01e00000u /* shadow frame buffer for the NT video driver */
#define FB_RESERVE    0x00100000u

struct bootinfo {
	uint32_t magic;
	uint32_t size;       /* sizeof(struct bootinfo) */
	uint32_t fbp;        /* GS frame buffer, FBP units */
	uint32_t ee_status;  /* Status of the launcher thread at takeover (for the log) */
	/* IOP bridge */
	uint32_t iop_cmdbuf; /* IOP sifcmd receive buffer (SifGetReg(SIF_SYSREG_SUBADDR)), 0 = unknown */
	uint32_t bflags;     /* BI_F_* */
	uint32_t slot_size[3]; /* bridge slots opened by the launcher: disk, CD-ROM, NVRAM */
	char bootdir[64];    /* directory of the launcher ELF ("host:", "mass:/PS2NT/") */
	/* video output (PS2NT.CFG VIDEO*), set by the launcher; gsvideo.h */
	uint32_t video;      /* GSV_* on the screen now */
	int32_t vx, vy;      /* VIDEO_X, VIDEO_Y */
	uint32_t vw, vh;     /* VIDEO_W, VIDEO_H (0 = full) */
	uint32_t vflags;     /* BI_V_* */
	uint32_t vdesk;      /* VIDEO_DESKTOP: 0 = auto, 448 or 480 rows */
	uint32_t vwant;      /* GSV_* asked for in PS2NT.CFG */
};

#define BI_F_BRIDGE 1u /* ntbridge.irx answered the launcher */
#define BI_F_DIAG   2u /* stop after the diagnostics (ps2arc-diag.elf or DIAG=1 in PS2NT.CFG) */
#define BI_F_BPE    4u /* PS2BPE=1 in PS2NT.CFG: leave branch prediction (Config.BPE) on */
#define BI_F_DISKBAD 8u /* PS2NT.CFG names a DISK that the bridge refused or could not open */

#define BI_V_CONFIRMED 1u /* the user confirmed the mode on the screen */
#define BI_V_FALLBACK  2u /* not confirmed in time: back to 480i */
#define BI_V_FORCED    4u /* a pad button or key held at start: 480i */
#define BI_V_BADNAME   8u /* VIDEO= value not known: 480i */

/* gamepad area (128 bytes) that padman fills by SIF DMA: launcher and firmware use the same one,
   so ntbridge opens the pad port only once */
#define PAD_PHYS (FB_PHYS + FB_RESERVE - 128)

#endif
