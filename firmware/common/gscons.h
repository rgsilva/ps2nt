/* Text console on the GS: 640x400 text area (80x25 cells of 8x16) in a PSMCT32 or PSMCT16 frame buffer
 * (640x448, 640x480, 1280x720), ARC/VT100 control sequences.
 * Uses DMA channel 2 (GIF) in normal mode with polling. No interrupts, no OS calls. */
#ifndef GSCONS_H
#define GSCONS_H

#include <stdint.h>

#define GSCONS_COLS 80
#define GSCONS_ROWS 25
#define GSCONS_FB_W 640
#define GSCONS_FB_H 448 /* default rows (480i) */
#define GSCONS_TOP  24  /* default first text pixel row (overscan margin) */

/* Address spaces, set once by gscons_init. */
struct gscons_env {
	uint32_t io;  /* base of 0x10000000 (EE registers): 0x10000000 under the Sony kernel, 0xb0000000 in kseg1 */
	uint32_t unc; /* uncached view of RAM: phys | unc */
	uint32_t fbp; /* frame buffer base, FBP units (8 KB) */
	uint32_t fb_h; /* frame buffer rows; 0 = GSCONS_FB_H */
	uint32_t top;  /* first text pixel row; 0 = GSCONS_TOP */
	uint32_t fbw;  /* frame buffer width in 64-pixel units; 0 = GSCONS_FB_W / 64 */
	uint32_t psm;  /* 0 PSMCT32, 2 PSMCT16 */
	uint32_t left; /* first text pixel column */
	uint32_t zbp;  /* Z buffer page (masked); 0 = after a 640-wide PSMCT32 buffer of fb_h rows */
};

/* GS area that the text goes to */
struct gscons_area {
	uint32_t fbp, fbw, psm, left, top;
};

struct gscons_status {
	uint16_t x, y;       /* cursor, 0-based */
	uint8_t fg, bg;      /* ANSI colour index 0-7 */
	uint8_t bold, uline, reverse;
};

void gscons_init(const struct gscons_env *env);
void gscons_clear(void);
void gscons_write(const char *s, uint32_t n);
void gscons_puts(const char *s);
void gscons_status(struct gscons_status *st);
/* plain text echo of everything written (no control sequences), or 0 */
void gscons_set_echo(void (*fn)(char c));
/* text goes into another GS area from now on (text state kept); old = the area before, or 0 */
void gscons_set_area(const struct gscons_area *a, struct gscons_area *old);
/* filled rectangle [x0, x1) x [y0, y1) in the frame buffer, colour 0xRRGGBB */
void gscons_fill(int x0, int y0, int x1, int y1, uint32_t rgb);
uint32_t gscons_top(void);

#endif
