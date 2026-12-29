/* Identity palette for 8 bpp games on the NT palette device (ps2vid), SYSPAL_NOSTATIC.
   The logical palette is laid out like the system palette: slot 0 black and slot 255 white (the
   two static entries), slots 1-254 PC_NOCOLLAPSE. So logical index k is system entry k, and the
   picture is blitted (DIB_PAL_COLORS, identity colour table) with system indices: the game's
   index i is drawn as ntpal_remap[i]. A palette change writes new colours into the slots and
   realizes again; the mapping game index -> slot never changes (see ntpal_map).
   Why: with the game's colours as the logical palette, GDI gives each realization its own slot
   order (one slot more or less for black/white in a flash palette shifts most entries by one);
   frame buffer pixels written before the change then show the neighbouring entry's colour with the
   new CLUT until the next full redraw (DOOM on the console: green/white dots on dark pixels during
   pickup flashes, since the darkest entry of each DOOM colour ramp is next to the brightest of the
   next ramp).
   Display without a palette (16 bpp): the screen keeps the colours of the last blit, a palette
   change does not touch it. There the slots are the game's indices, the colours go with each blit
   (DIB_RGB_COLORS), and a palette change blits the last picture again (ntpal_flush), so that fades
   and screens drawn before their palette is set look as on a palette display.
   Drawing: ntpal_copy (game indices -> slots), ntpal_present (blit). The message pump and the
   game's sleep call ntpal_flush.
   Include in one .c file; needs <windows.h>, <string.h>. */

static HPALETTE ntpal_hpal;
static HDC ntpal_dc;
static PALETTEENTRY ntpal_e[256];
static int ntpal_nostatic;
static unsigned ntpal_mismatch;      /* system entries that differed from ours after a realize */
static int ntpal_direct;             /* the display has no palette */
static unsigned char ntpal_rgb[768]; /* the palette set last */
static int ntpal_dirty;              /* direct: palette changed since the last blit */
static unsigned ntpal_reblits;
static unsigned char ntpal_remap[256];
static int ntpal_mapped;
static struct {
	BITMAPINFOHEADER h;
	union {
		WORD idx[256];
		RGBQUAD rgb[256];
	} c;
} ntpal_bmi;
static struct {
	const void *pix;
	int w, h, x, y, dw, dh;
} ntpal_last;                        /* the last blit */

/* w x h slot pixels (w a multiple of 4, top-down) to dw x dh at x, y of the window */
static void ntpal_present(const void *pix, int w, int h, int x, int y, int dw, int dh)
{
	UINT use = ntpal_direct ? DIB_RGB_COLORS : DIB_PAL_COLORS;

	ntpal_bmi.h.biWidth = w;
	ntpal_bmi.h.biHeight = -h;
	if (dw == w && dh == h)
		SetDIBitsToDevice(ntpal_dc, x, y, w, h, 0, 0, 0, h, pix, (BITMAPINFO *)&ntpal_bmi, use);
	else
		StretchDIBits(ntpal_dc, x, y, dw, dh, 0, 0, w, h, pix, (BITMAPINFO *)&ntpal_bmi, use, SRCCOPY);
	GdiFlush();
	ntpal_last.pix = pix;
	ntpal_last.w = w;
	ntpal_last.h = h;
	ntpal_last.x = x;
	ntpal_last.y = y;
	ntpal_last.dw = dw;
	ntpal_last.dh = dh;
	ntpal_dirty = 0;
}

/* direct: shows a palette change on the picture that is on the screen */
static void ntpal_flush(void)
{
	if (!ntpal_dirty || !ntpal_last.pix)
		return;
	ntpal_reblits++;
	ntpal_present(ntpal_last.pix, ntpal_last.w, ntpal_last.h, ntpal_last.x, ntpal_last.y, ntpal_last.dw,
		      ntpal_last.dh);
}

/* game indices -> slots, n a multiple of 4 */
static void ntpal_copy(void *dst, const void *src, int n)
{
	const unsigned char *r = ntpal_remap;
	const unsigned *in = (const unsigned *)src;
	unsigned *o = (unsigned *)dst;
	int i;

	if (ntpal_direct) {
		memcpy(dst, src, n);
		return;
	}
	for (i = 0, n /= 4; i < n; i++) {
		unsigned w = in[i];

		o[i] = r[w & 255] | (unsigned)r[(w >> 8) & 255] << 8 | (unsigned)r[(w >> 16) & 255] << 16 |
		       (unsigned)r[w >> 24] << 24;
	}
}

static void ntpal_realize(void)
{
	if (ntpal_direct)
		return;
	SelectPalette(ntpal_dc, ntpal_hpal, FALSE);
	RealizePalette(ntpal_dc);
}

/* checks that system entry k == logical entry k after a realize (the identity holds) */
static unsigned ntpal_verify(void)
{
	PALETTEENTRY s[256];
	unsigned k, bad = 0;

	if (GetSystemPaletteEntries(ntpal_dc, 0, 256, s) != 256)
		return 256;
	for (k = 1; k < 255; k++)
		if (s[k].peRed != ntpal_e[k].peRed || s[k].peGreen != ntpal_e[k].peGreen ||
		    s[k].peBlue != ntpal_e[k].peBlue)
			bad++;
	return bad;
}

/* palette display or not: at the start, and when the display changed while the game was inactive */
static void ntpal_mode(void)
{
	int k;

	ntpal_direct = !(GetDeviceCaps(ntpal_dc, RASTERCAPS) & RC_PALETTE);
	ntpal_mapped = 0;
	ntpal_dirty = 0;
	for (k = 0; k < 256; k++) {
		if (ntpal_direct)
			ntpal_remap[k] = (unsigned char)k;
		else
			ntpal_bmi.c.idx[k] = (WORD)k;
	}
}

static void ntpal_offsets(void);

static void ntpal_init(HDC dc)
{
	struct {
		WORD ver, n;
		PALETTEENTRY e[256];
	} lp;
	int k;

	ntpal_dc = dc;
	for (k = 0; k < 256; k++) {
		ntpal_e[k].peRed = ntpal_e[k].peGreen = ntpal_e[k].peBlue = (BYTE)k;
		ntpal_e[k].peFlags = PC_NOCOLLAPSE;
	}
	ntpal_e[0].peFlags = ntpal_e[255].peFlags = 0;
	lp.ver = 0x300;
	lp.n = 256;
	memcpy(lp.e, ntpal_e, sizeof(ntpal_e));
	ntpal_hpal = CreatePalette((LOGPALETTE *)&lp);
	memset(&ntpal_bmi, 0, sizeof(ntpal_bmi));
	ntpal_bmi.h.biSize = sizeof(ntpal_bmi.h);
	ntpal_bmi.h.biPlanes = 1;
	ntpal_bmi.h.biBitCount = 8;
	ntpal_bmi.h.biCompression = BI_RGB;
	ntpal_bmi.h.biClrUsed = 256;
	ntpal_offsets();
	ntpal_mode();
}

static void ntpal_set(const unsigned char *rgb);

/* while the game is the active program: all 254 non-static entries are ours */
static void ntpal_activate(int on)
{
	if (on == ntpal_nostatic)
		return;
	ntpal_nostatic = on;
	if (on && ntpal_direct == !!(GetDeviceCaps(ntpal_dc, RASTERCAPS) & RC_PALETTE)) {
		ntpal_mode();
		ntpal_set(ntpal_rgb);
	}
	if (ntpal_direct)
		return;
	if (on) {
		SetSystemPaletteUse(ntpal_dc, SYSPAL_NOSTATIC);
		UnrealizeObject(ntpal_hpal);
		ntpal_realize();
		return;
	}
	/* back to the 20 static colours: realize the default palette, then let every window
	   realize its palette and repaint */
	SetSystemPaletteUse(ntpal_dc, SYSPAL_STATIC);
	SelectPalette(ntpal_dc, (HPALETTE)GetStockObject(DEFAULT_PALETTE), FALSE);
	RealizePalette(ntpal_dc);
	UnrealizeObject(ntpal_hpal);
	PostMessageA(HWND_BROADCAST, WM_SYSCOLORCHANGE, 0, 0);
	PostMessageA(HWND_BROADCAST, 0x0311 /* WM_PALETTECHANGED */, 0, 0);
	InvalidateRect(NULL, NULL, TRUE);
}

/* Game index -> slot, fixed at the first palette: duplicates share a slot, every distinct colour
   its own slot 1-254 (DOOM has 249, Quake 244). Only with more than 254 distinct colours: exact
   black -> slot 0 and exact white -> slot 255 (the static entries: they stay black and white in a
   tinted palette), and over 254 the nearest slot. Later palettes (DOOM's and Quake's flashes, gamma) are tints of the first one,
   so only the slot colours change, never the mapping: a pixel drawn before a palette change shows
   the new colour of its own game index, never another index's colour. */
static unsigned char ntpal_owner[256];   /* slot -> game index whose colour it shows */
static unsigned char ntpal_mappal[768];  /* the palette the mapping was made from */
static int ntpal_lossy;                  /* the mapping has shared or static slots for distinct colours */

static int ntpal_same(const unsigned char *rgb, int a, int b)
{
	return rgb[3 * a] == rgb[3 * b] && rgb[3 * a + 1] == rgb[3 * b + 1] && rgb[3 * a + 2] == rgb[3 * b + 2];
}

static void ntpal_map(const unsigned char *rgb)
{
	int i, j, n = 1, black = -1, white = -1, distinct = 0;

	for (i = 0; i < 256; i++) {
		for (j = 0; j < i && !ntpal_same(rgb, i, j); j++)
			;
		distinct += j == i;
	}
	for (i = 0; distinct > 254 && i < 256; i++) {  /* the static entries only when needed */
		const unsigned char *p = rgb + 3 * i;

		if (black < 0 && (p[0] | p[1] | p[2]) == 0)
			black = i;
		if (white < 0 && (p[0] & p[1] & p[2]) == 255)
			white = i;
	}
	for (i = 0; i < 256; i++) {
		if (black >= 0 && ntpal_same(rgb, i, black)) {
			ntpal_remap[i] = 0;
			continue;
		}
		if (white >= 0 && ntpal_same(rgb, i, white)) {
			ntpal_remap[i] = 255;
			continue;
		}
		for (j = 0; j < i; j++)
			if (ntpal_same(rgb, i, j) && ntpal_remap[j] != 0 && ntpal_remap[j] != 255)
				break;
		if (j < i) {
			ntpal_remap[i] = ntpal_remap[j];
			continue;
		}
		if (n < 255) {
			ntpal_owner[n] = (unsigned char)i;
			ntpal_remap[i] = (unsigned char)n++;
			continue;
		}
		{
			int best = 1, bd = 0x7fffffff;

			for (j = 1; j < 255; j++) {
				const unsigned char *a = rgb + 3 * i, *b = rgb + 3 * ntpal_owner[j];
				int d = (a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) +
					(a[2] - b[2]) * (a[2] - b[2]);

				if (d < bd) {
					bd = d;
					best = j;
				}
			}
			ntpal_remap[i] = (unsigned char)best;
		}
	}
	for (j = n; j < 255; j++)  /* unused slots */
		ntpal_owner[j] = ntpal_owner[n > 1 ? n - 1 : 1];
	memcpy(ntpal_mappal, rgb, sizeof(ntpal_mappal));
	ntpal_lossy = distinct > 254;
	ntpal_mapped = 1;
}

/* Slot colours must all differ and differ from the static black and white: an equal colour makes
   GDI map that logical entry onto the other system entry, the translation is then no longer the
   identity and GDI's slow DIB_PAL_COLORS path runs (2x blit 15 ms instead of 6 ms in PCSX2).
   Equal colours get small offsets, away from the near end of each channel: 343 different ones, 0-6
   per channel, the smallest first. A black palette (fade) stays black to the eye. */
static unsigned char ntpal_off[343][3];

static void ntpal_offsets(void)
{
	int m, r, g, b, n = 0;

	for (m = 0; m < 7; m++)
		for (g = 0; g <= m; g++)
			for (r = 0; r <= m; r++)
				for (b = 0; b <= m; b++)
					if (r == m || g == m || b == m) {
						ntpal_off[n][0] = (unsigned char)r;
						ntpal_off[n][1] = (unsigned char)g;
						ntpal_off[n++][2] = (unsigned char)b;
					}
}

static unsigned ntpal_hash[512];

static int ntpal_seen(unsigned c)
{
	unsigned h = (c * 2654435761u) >> 23;

	while (ntpal_hash[h]) {
		if (ntpal_hash[h] == c + 1)
			return 1;
		h = (h + 1) & 511;
	}
	ntpal_hash[h] = c + 1;
	return 0;
}

/* rgb: 256 x (r, g, b), the game's palette. Writes the slot colours and realizes them. */
static void ntpal_set(const unsigned char *rgb)
{
	int s, k;

	if (rgb != ntpal_rgb)
		memcpy(ntpal_rgb, rgb, sizeof(ntpal_rgb));
	if (ntpal_direct) {
		ntpal_flush();  /* a second change without a blit between them is a fade: show each step */
		for (s = 0; s < 256; s++) {
			ntpal_bmi.c.rgb[s].rgbRed = rgb[3 * s];
			ntpal_bmi.c.rgb[s].rgbGreen = rgb[3 * s + 1];
			ntpal_bmi.c.rgb[s].rgbBlue = rgb[3 * s + 2];
			ntpal_bmi.c.rgb[s].rgbReserved = 0;
		}
		ntpal_dirty = 1;
		return;
	}
	if (!ntpal_mapped)
		ntpal_map(rgb);
	memset(ntpal_hash, 0, sizeof(ntpal_hash));
	ntpal_seen(0);
	ntpal_seen(0xffffff);
	for (s = 1; s < 255; s++) {
		const unsigned char *p = rgb + 3 * ntpal_owner[s];
		int d, c[3];

		for (d = 0; d < 343; d++) {
			for (k = 0; k < 3; k++)
				c[k] = p[k] < 128 ? p[k] + ntpal_off[d][k] : p[k] - ntpal_off[d][k];
			if (!ntpal_seen(c[0] | c[1] << 8 | (unsigned)c[2] << 16))
				break;
		}
		ntpal_e[s].peRed = (BYTE)c[0];
		ntpal_e[s].peGreen = (BYTE)c[1];
		ntpal_e[s].peBlue = (BYTE)c[2];
		ntpal_e[s].peFlags = PC_NOCOLLAPSE;
	}
	SetPaletteEntries(ntpal_hpal, 1, 254, ntpal_e + 1);
	UnrealizeObject(ntpal_hpal);
	ntpal_realize();
	if (ntpal_nostatic)
		ntpal_mismatch += ntpal_verify();
}

/* For games with several base palettes (Duke Nukem 3D: game, water, slime, title screens): as
   ntpal_set, but the mapping is made again when the new palette is not a tint of the mapped one,
   i.e. when two indices that share a slot now have different colours. Fades and flashes keep the
   mapping (equal colours stay equal; a fully black palette fits any mapping). A lossy mapping
   (over 254 distinct colours: static black/white, nearest slots) is made again at every change. */
static unsigned ntpal_remaps;

static void ntpal_set_auto(const unsigned char *rgb)
{
	int i, again = 0;

	if (ntpal_direct) {
		ntpal_set(rgb);
		return;
	}
	if (ntpal_mapped && ntpal_lossy)
		again = memcmp(rgb, ntpal_mappal, sizeof(ntpal_mappal)) != 0;
	for (i = 0; ntpal_mapped && !again && i < 256; i++) {
		int o = ntpal_owner[ntpal_remap[i]];

		if (o != i && ntpal_same(ntpal_mappal, i, o) && !ntpal_same(rgb, i, o))
			again = 1;
	}
	if (again) {
		ntpal_mapped = 0;
		ntpal_remaps++;
	}
	ntpal_set(rgb);
}

static void ntpal_restore(void)
{
	ntpal_activate(0);
}
