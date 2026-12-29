/* GS output modes (PS2NT.CFG VIDEO=480i/480p/448p/720p), picture geometry and GS memory layout.
 * Shared by the launcher (under the Sony kernel) and the firmware. The launcher sets the sync
 * registers with the kernel's SetGsCrt; both sides write only PMODE, DISPFB, DISPLAY, BGCOLOR. */
#ifndef GSVIDEO_H
#define GSVIDEO_H

#include <stdint.h>

#define GSV_480I 0 /* NTSC interlaced, field mode, 640x448 (the old mode) */
#define GSV_480P 1 /* 480p (SetGsCrt mode 0x50), 640x480 */
#define GSV_448P 2 /* 480p signal, 448 rows shown in the middle */
#define GSV_720P 3 /* 720p (SetGsCrt mode 0x52), 1280x720 PSMCT16 display buffer */
#define GSV_COUNT 4

#define GSV_PSMCT32 0x00
#define GSV_PSMCT16 0x02

/* GS memory pages (8 KB), in this order from page 0: display frame buffer (165 pages: PSMCT32
   704x480, also for 640 wide; 720p: 240 pages, PSMCT16 1280x720), Z (masked, 1), NT picture
   texture (88: PSMCT16 704x480), CLUT (1), report overlay PSMCT32 640x480 (150), pointer
   texture (1). gsvgeo.gsm_* hold the page numbers of the current mode. */
#define GSM_DISP 0
#define GSM_TEXPAGES 88

struct gsvideo {
	unsigned int mode; /* GSV_* */
	int x, y;          /* VIDEO_X, VIDEO_Y: picture offset in pixels / lines */
	unsigned int w, h; /* VIDEO_W, VIDEO_H: size of the NT picture, 0 = full */
	unsigned int desk_w; /* width of the NT desktop: 0 = 640, 704 = 704-wide output in 480p and 448p */
};

struct gsvgeo {
	unsigned int buf_w, buf_h;               /* display frame buffer size (640x448, 640x480, 704x480, 1280x720) */
	unsigned int fbw, psm;                   /* its width in 64-pixel units, GSV_PSMCT32 or GSV_PSMCT16 */
	unsigned int pic_x, pic_y, pic_w, pic_h; /* NT picture area in the display frame buffer */
	unsigned int con_left, con_top;          /* first pixel column and row of the 640x400 text console */
	unsigned int gsm_z, gsm_tex, gsm_clut, gsm_ovl, gsm_ptr, gsm_end; /* GS pages; gsm_end = first free */
	int x, y;                                /* offsets in use (480i: y even) */
	unsigned int dx, dy, magh, dw, dh;       /* DISPLAY fields */
	uint64_t display, dispfb, pmode;
};

const char *gsvideo_name(unsigned int mode);
int gsvideo_parse(const char *s); /* "480i" ... -> GSV_*, -1 = unknown */
/* SetGsCrt arguments of a mode (launcher) */
void gsvideo_crt(unsigned int mode, int *interlace, int *crtmode, int *ffmd);
void gsvideo_geometry(const struct gsvideo *v, struct gsvgeo *g);
/* PMODE, DISPFB1/2, DISPLAY1/2, BGCOLOR; gs = base of the GS privileged registers
   (0x12000000 under the Sony kernel, 0xb2000000 in kseg1) */
void gsvideo_apply(unsigned int gs, const struct gsvgeo *g);

#endif
