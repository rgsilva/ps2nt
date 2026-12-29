/* GS output modes and picture geometry. See gsvideo.h and ../README.md "Video output modes".
 * Values: ps2sdk libgraph graph_mode.c (graph_mode[] NTSC {652, 26, 2560, 224, 0x02} and 480P
 * {232, 35, 1440, 480, 0x50}; graph_set_screen doubles y and height in interlaced field mode;
 * graph_enable_output without the flicker filter = PMODE EN2, AMOD 1, ALP 0x80). 720p: gsKit
 * gsKit_init_screen GS_MODE_DTV_720P (StartX 306, StartY 24, DW 1280, DH 720: 1 VCK per pixel).
 * 704 wide: gsKit GS_MODE_DTV_480P with Width 704, as OPL's 704x480p (StartX 232 + (1440 - 1408) / 2
 * = 248, StartY 35, DW 1408). */
#include "gsvideo.h"

struct gsvmode {
	const char *name;
	int interlace, crtmode, ffmd;   /* SetGsCrt */
	unsigned int dx, dy, vck, rows; /* DISPLAY start, VCK per pixel, rows shown */
	unsigned int buf_w, psm, pages; /* display frame buffer width, format, GS pages */
	unsigned int pic_w, pic_h;      /* default NT picture area */
	unsigned int wide;              /* buffer width for a wider NT desktop, 0 = the same buffer */
};

/* 480i: dy = (26 - 1) * 2, 2560 VCK / 640 px. 480p: 1440 VCK = 720 px, 640 px = 1280 VCK
   centred: 232 + 80. 448p: 16 rows lower, 448 rows. 720p: 1280 px = 1280 VCK; the 640x480
   desktop sits 1:1 in the middle. The other modes have 165 display pages (PSMCT32 704x480). */
static const struct gsvmode modes[GSV_COUNT] = {
	{"480i", 1, 0x02, 0, 652, 50, 4, 448, 640, GSV_PSMCT32, 165, 640, 448, 0},
	{"480p", 0, 0x50, 1, 312, 35, 2, 480, 640, GSV_PSMCT32, 165, 640, 480, 704},
	{"448p", 0, 0x50, 1, 312, 51, 2, 448, 640, GSV_PSMCT32, 165, 640, 448, 704},
	{"720p", 0, 0x52, 1, 306, 24, 1, 720, 1280, GSV_PSMCT16, 240, 640, 480, 0},
};

#define DISPLAY(dx, dy, magh, magv, dw, dh)                                                      \
	((uint64_t)((dx) & 0xfff) | (uint64_t)((dy) & 0x7ff) << 12 | (uint64_t)((magh) & 0xf) << 23 | \
	 (uint64_t)((magv) & 3) << 27 | (uint64_t)((dw) & 0xfff) << 32 | (uint64_t)((dh) & 0x7ff) << 44)

const char *gsvideo_name(unsigned int mode)
{
	return mode < GSV_COUNT ? modes[mode].name : "?";
}

int gsvideo_parse(const char *s)
{
	int i;
	for (i = 0; i < GSV_COUNT; i++) {
		const char *a = modes[i].name, *b = s;
		while (*a && (*b | 0x20) == *a) {
			a++;
			b++;
		}
		if (!*a && (!*b || *b == ' ' || *b == '\t' || *b == '\r'))
			return i;
	}
	return -1;
}

void gsvideo_crt(unsigned int mode, int *interlace, int *crtmode, int *ffmd)
{
	const struct gsvmode *m = &modes[mode < GSV_COUNT ? mode : 0];
	*interlace = m->interlace;
	*crtmode = m->crtmode;
	*ffmd = m->ffmd;
}

static int clampi(int v, int lo, int hi)
{
	return v < lo ? lo : v > hi ? hi : v;
}

void gsvideo_geometry(const struct gsvideo *v, struct gsvgeo *g)
{
	const struct gsvmode *m = &modes[v->mode < GSV_COUNT ? v->mode : 0];
	int dx, dy, wide = m->wide && v->desk_w > m->buf_w;
	unsigned int w = v->w;
	g->buf_w = wide ? m->wide : m->buf_w;
	g->buf_h = m->rows;
	g->fbw = g->buf_w / 64;
	g->psm = m->psm;
	if (wide && (!w || w == 640)) /* VIDEO_W=640 = full, also with the wider desktop */
		w = g->buf_w;
	g->pic_w = w ? (unsigned int)clampi((int)w, 320, (int)g->buf_w) & ~7u : m->pic_w;
	g->pic_h = v->h ? (unsigned int)clampi((int)v->h, 240, (int)m->rows) & ~1u : m->pic_h;
	g->pic_x = (g->buf_w - g->pic_w) / 2;
	g->pic_y = (m->rows - g->pic_h) / 2;
	g->con_left = (g->buf_w - 640) / 2;
	g->con_top = (m->rows - 400) / 2;
	g->gsm_z = m->pages;
	g->gsm_tex = g->gsm_z + 1;
	g->gsm_clut = g->gsm_tex + GSM_TEXPAGES;
	g->gsm_ovl = g->gsm_clut + 1;
	g->gsm_ptr = g->gsm_ovl + 150;
	g->gsm_end = g->gsm_ptr + 1;
	g->x = clampi(v->x, -160, 160);
	g->y = clampi(v->y, -120, 120);
	if (m->interlace)
		g->y &= ~1; /* whole field lines */
	dx = (int)m->dx + g->x * (int)m->vck - (int)((g->buf_w - m->buf_w) / 2 * m->vck);
	dy = (int)m->dy + g->y;
	g->dx = (unsigned int)clampi(dx, 0, 4095);
	g->dy = (unsigned int)clampi(dy, 0, 2047);
	g->magh = m->vck - 1;
	g->dw = g->buf_w * m->vck - 1;
	g->dh = m->rows - 1;
	g->display = DISPLAY(g->dx, g->dy, g->magh, 0, g->dw, g->dh);
	g->dispfb = (uint64_t)GSM_DISP | (uint64_t)g->fbw << 9 | (uint64_t)g->psm << 15; /* DBX = DBY = 0 */
	g->pmode = 0x2 | 0x4 | 0x40 | 0x8000; /* EN2, CRTMD 1, AMOD 1, ALP 0x80 */
}

void gsvideo_apply(unsigned int gs, const struct gsvgeo *g)
{
	volatile uint64_t *r = (volatile uint64_t *)(uintptr_t)gs;
	r[0x70 / 8] = g->dispfb;  /* DISPFB1 */
	r[0x80 / 8] = g->display; /* DISPLAY1 */
	r[0x90 / 8] = g->dispfb;  /* DISPFB2 */
	r[0xa0 / 8] = g->display; /* DISPLAY2 */
	r[0xe0 / 8] = 0;          /* BGCOLOR */
	r[0x00 / 8] = g->pmode;   /* PMODE */
}
