/* GS text console. See gscons.h. */
#include "gscons.h"

extern const unsigned char gscons_font[256][16];

#define D2_CHCR 0x0000a000
#define D2_MADR 0x0000a010
#define D2_QWC  0x0000a020
#define D_CTRL  0x0000e000

#define R_PRIM       0x00
#define R_RGBAQ      0x01
#define R_XYZ2       0x05
#define R_XYOFFSET_1 0x18
#define R_PRMODECONT 0x1a
#define R_SCANMSK    0x22
#define R_SCISSOR_1  0x40
#define R_DTHE       0x45
#define R_COLCLAMP   0x46
#define R_TEST_1     0x47
#define R_FBA_1      0x4a
#define R_FRAME_1    0x4c
#define R_ZBUF_1     0x4e
#define R_BITBLTBUF  0x50
#define R_TRXPOS     0x51
#define R_TRXREG     0x52
#define R_TRXDIR     0x53

#define PKT_QW 6144

static uint64_t pkt[PKT_QW * 2] __attribute__((aligned(64)));
static volatile uint64_t *upkt; /* uncached view of pkt */
static uint32_t npkt;           /* qwords in pkt */
static struct gscons_env env;
static struct gscons_area area; /* where the text goes */
static int ready;

static uint32_t rgb[16] = {
	0x000000, 0x0000aa, 0x00aa00, 0x00aaaa, 0xaa0000, 0xaa00aa, 0xaa5500, 0xaaaaaa,
	0x555555, 0x5555ff, 0x55ff55, 0x55ffff, 0xff5555, 0xff55ff, 0xffff55, 0xffffff,
}; /* VGA palette, 0xRRGGBB; gscons_init converts to PSMCT32 */
static const uint8_t ansi2vga[8] = {0, 4, 2, 6, 1, 5, 3, 7};

static uint8_t text[GSCONS_ROWS][GSCONS_COLS];
static uint8_t attr[GSCONS_ROWS][GSCONS_COLS]; /* vga fg | vga bg << 4 */
static int8_t dmin[GSCONS_ROWS], dmax[GSCONS_ROWS];
static int cx, cy;
static uint8_t fg = 7, bg = 0, bold, uline, rev;
static void (*echo)(char c);
static int echo_col;

/* CSI parser */
static int esc_state; /* 0 none, 1 got ESC, 2 in CSI */
static int nparam;
static int param[8];

static inline void wr32(uint32_t a, uint32_t v) { *(volatile uint32_t *)(uintptr_t)a = v; }
static inline uint32_t rd32(uint32_t a) { return *(volatile uint32_t *)(uintptr_t)a; }

static void dma_wait(void)
{
	uint32_t t = 50000000;
	while ((rd32(env.io + D2_CHCR) & 0x100) && --t)
		;
}

static void pkt_send(void)
{
	if (!npkt)
		return;
	dma_wait();
	__asm__ volatile("sync.l" ::: "memory");
	wr32(env.io + D2_MADR, (uint32_t)(uintptr_t)pkt & 0x1fffffff);
	wr32(env.io + D2_QWC, npkt);
	wr32(env.io + D2_CHCR, 0x101);
	dma_wait();
	npkt = 0;
}

static void qw(uint64_t lo, uint64_t hi)
{
	upkt[npkt * 2] = lo;
	upkt[npkt * 2 + 1] = hi;
	npkt++;
}

static void giftag(uint32_t nloop, uint32_t flg, uint32_t nreg, uint64_t regs)
{
	qw((uint64_t)nloop | (1ull << 15) | ((uint64_t)flg << 58) | ((uint64_t)nreg << 60), regs);
}

static void ad(uint32_t reg, uint64_t v) { qw(v, reg); }

static void need(uint32_t n)
{
	if (npkt + n > PKT_QW)
		pkt_send();
}

static void fill_rect(int x0, int y0, int x1, int y1, uint32_t c)
{
	need(5);
	giftag(4, 0, 1, 0xe);
	ad(R_PRIM, 6);
	ad(R_RGBAQ, (uint64_t)(c | 0x80000000u) | (0x3f800000ull << 32));
	ad(R_XYZ2, (uint64_t)(x0 << 4) | ((uint64_t)(y0 << 4) << 16));
	ad(R_XYZ2, (uint64_t)(x1 << 4) | ((uint64_t)(y1 << 4) << 16));
}

/* 4 PSMCT16 pixels of the low nibble of bits, leftmost = bit 3 */
static uint64_t quad16(uint32_t bits, uint64_t f, uint64_t b)
{
	return ((bits & 8) ? f : b) | ((bits & 4) ? f : b) << 16 | ((bits & 2) ? f : b) << 32 | ((bits & 1) ? f : b) << 48;
}

static uint64_t rgb16(uint32_t c)
{
	return ((c >> 3) & 0x1f) | ((c >> 6) & 0x3e0) | ((c >> 9) & 0x7c00) | 0x8000;
}

/* uploads cells [c0, c1] of row r */
static void draw_span(int r, int c0, int c1)
{
	int w = c1 - c0 + 1, y, c, i;
	int p16 = area.psm == 2;
	uint32_t n = (uint32_t)w * (p16 ? 16 : 32);
	need(6 + n);
	giftag(4, 0, 1, 0xe);
	ad(R_BITBLTBUF, ((uint64_t)(area.fbp * 32) << 32) | ((uint64_t)area.fbw << 48) | ((uint64_t)area.psm << 56));
	ad(R_TRXPOS, ((uint64_t)(area.left + c0 * 8) << 32) | ((uint64_t)(area.top + r * 16) << 48));
	ad(R_TRXREG, (uint64_t)(w * 8) | ((uint64_t)16 << 32));
	ad(R_TRXDIR, 0);
	giftag(n, 2, 0, 0);
	for (y = 0; y < 16; y++) {
		for (c = c0; c <= c1; c++) {
			uint8_t a = attr[r][c];
			uint32_t bits = gscons_font[text[r][c]][y];
			if ((a & 0x80) && y >= 14) /* underline flag */
				bits = 0xff;
			if (p16) {
				/* one qword = the 8 pixels of the cell row */
				uint64_t f = rgb16(rgb[a & 15]), b = rgb16(rgb[(a >> 4) & 7]);
				upkt[npkt * 2] = quad16(bits >> 4, f, b);
				upkt[npkt * 2 + 1] = quad16(bits, f, b);
				npkt++;
				continue;
			}
			uint64_t f = rgb[a & 15] | 0x80000000u, b = rgb[(a >> 4) & 7] | 0x80000000u;
			uint64_t pair[4];
			pair[0] = b | (b << 32);
			pair[1] = f | (b << 32);
			pair[2] = b | (f << 32);
			pair[3] = f | (f << 32);
			for (i = 0; i < 4; i += 2) {
				uint32_t b0 = (bits >> (6 - 2 * i)) & 3, b1 = (bits >> (4 - 2 * i)) & 3;
				/* pixel 2k is the high bit of each pair; pair index = left | right << 1 */
				upkt[npkt * 2] = pair[((b0 >> 1) & 1) | ((b0 & 1) << 1)];
				upkt[npkt * 2 + 1] = pair[((b1 >> 1) & 1) | ((b1 & 1) << 1)];
				npkt++;
			}
		}
	}
}

static void flush(void)
{
	int r;
	if (!ready)
		return;
	for (r = 0; r < GSCONS_ROWS; r++) {
		if (dmin[r] <= dmax[r]) {
			int a = dmin[r], b = dmax[r];
			while (b - a + 1 > 40) { /* keep one span inside the buffer */
				draw_span(r, a, a + 39);
				a += 40;
			}
			draw_span(r, a, b);
			dmin[r] = GSCONS_COLS;
			dmax[r] = -1;
		}
	}
	pkt_send();
}

static void dirty(int r, int c0, int c1)
{
	if (c0 < dmin[r])
		dmin[r] = (int8_t)c0;
	if (c1 > dmax[r])
		dmax[r] = (int8_t)c1;
}

static uint8_t cur_attr(void)
{
	uint8_t f = ansi2vga[fg & 7] | (bold ? 8 : 0), b = ansi2vga[bg & 7];
	if (rev) {
		uint8_t t = f;
		f = b;
		b = t & 7;
	}
	return (uint8_t)((f & 15) | (b << 4) | (uline ? 0x80 : 0));
}

static void erase(int r, int c0, int c1)
{
	int c;
	uint8_t a = (uint8_t)(ansi2vga[bg & 7] << 4 | ansi2vga[fg & 7]);
	if (rev)
		a = (uint8_t)(ansi2vga[fg & 7] << 4 | ansi2vga[bg & 7]);
	for (c = c0; c <= c1; c++) {
		text[r][c] = ' ';
		attr[r][c] = a;
	}
	dirty(r, c0, c1);
}

static void scroll(void)
{
	int r, c;
	for (r = 0; r < GSCONS_ROWS - 1; r++)
		for (c = 0; c < GSCONS_COLS; c++) {
			text[r][c] = text[r + 1][c];
			attr[r][c] = attr[r + 1][c];
		}
	for (r = 0; r < GSCONS_ROWS - 1; r++)
		dirty(r, 0, GSCONS_COLS - 1);
	erase(GSCONS_ROWS - 1, 0, GSCONS_COLS - 1);
}

static void echo_c(char c)
{
	if (!echo)
		return;
	if (c == '\n') {
		echo('\n');
		echo_col = 0;
	} else {
		echo(c);
		echo_col++;
	}
}

static void echo_nl(void)
{
	if (echo_col)
		echo_c('\n');
}

static void linefeed(void)
{
	if (++cy >= GSCONS_ROWS) {
		cy = GSCONS_ROWS - 1;
		scroll();
	}
}

static void putcell(uint8_t ch)
{
	if (cx >= GSCONS_COLS) {
		cx = 0;
		linefeed();
		echo_nl();
	}
	text[cy][cx] = ch;
	attr[cy][cx] = cur_attr();
	dirty(cy, cx, cx);
	cx++;
	if (ch >= 0x20 && ch < 0x7f)
		echo_c((char)ch);
	else
		echo_c('.');
}

static void sgr(void)
{
	int i;
	if (nparam == 0)
		param[nparam++] = 0;
	for (i = 0; i < nparam; i++) {
		int p = param[i];
		if (p == 0) {
			fg = 7;
			bg = 0;
			bold = uline = rev = 0;
		} else if (p == 1) {
			bold = 1;
		} else if (p == 4) {
			uline = 1;
		} else if (p == 7) {
			rev = 1;
		} else if (p == 22) {
			bold = 0;
		} else if (p == 24) {
			uline = 0;
		} else if (p == 27) {
			rev = 0;
		} else if (p >= 30 && p <= 37) {
			fg = (uint8_t)(p - 30);
		} else if (p == 39) {
			fg = 7;
		} else if (p >= 40 && p <= 47) {
			bg = (uint8_t)(p - 40);
		} else if (p == 49) {
			bg = 0;
		}
	}
}

static int p0(int def)
{
	return (nparam > 0 && param[0] > 0) ? param[0] : def;
}

static void csi(char f)
{
	int r;
	switch (f) {
	case 'H':
	case 'f': {
		int row = (nparam > 0 && param[0] > 0) ? param[0] : 1;
		int col = (nparam > 1 && param[1] > 0) ? param[1] : 1;
		if (row > GSCONS_ROWS)
			row = GSCONS_ROWS;
		if (col > GSCONS_COLS)
			col = GSCONS_COLS;
		if (row - 1 != cy)
			echo_nl();
		cy = row - 1;
		cx = col - 1;
		break;
	}
	case 'A':
		cy -= p0(1);
		if (cy < 0)
			cy = 0;
		break;
	case 'B':
		cy += p0(1);
		if (cy >= GSCONS_ROWS)
			cy = GSCONS_ROWS - 1;
		break;
	case 'C':
		cx += p0(1);
		if (cx >= GSCONS_COLS)
			cx = GSCONS_COLS - 1;
		break;
	case 'D':
		cx -= p0(1);
		if (cx < 0)
			cx = 0;
		break;
	case 'J': {
		int m = nparam ? param[0] : 0;
		int x = cx < GSCONS_COLS ? cx : GSCONS_COLS - 1;
		echo_nl();
		if (m == 0) {
			erase(cy, x, GSCONS_COLS - 1);
			for (r = cy + 1; r < GSCONS_ROWS; r++)
				erase(r, 0, GSCONS_COLS - 1);
		} else if (m == 1) {
			for (r = 0; r < cy; r++)
				erase(r, 0, GSCONS_COLS - 1);
			erase(cy, 0, x);
		} else {
			for (r = 0; r < GSCONS_ROWS; r++)
				erase(r, 0, GSCONS_COLS - 1);
			cx = cy = 0;
		}
		break;
	}
	case 'K': {
		int m = nparam ? param[0] : 0;
		int x = cx < GSCONS_COLS ? cx : GSCONS_COLS - 1;
		if (m == 0)
			erase(cy, x, GSCONS_COLS - 1);
		else if (m == 1)
			erase(cy, 0, x);
		else
			erase(cy, 0, GSCONS_COLS - 1);
		break;
	}
	case 'm':
		sgr();
		break;
	default:
		break;
	}
}

static void putch(uint8_t c)
{
	if (esc_state == 1) {
		if (c == '[') {
			esc_state = 2;
			nparam = 0;
			param[0] = 0;
			return;
		}
		esc_state = 0;
	}
	if (esc_state == 2) {
		if (c >= '0' && c <= '9') {
			if (nparam == 0)
				nparam = 1;
			if (nparam <= 8)
				param[nparam - 1] = param[nparam - 1] * 10 + (c - '0');
			return;
		}
		if (c == ';') {
			if (nparam == 0)
				nparam = 1;
			if (nparam < 8)
				param[nparam++] = 0;
			return;
		}
		if (c >= 0x20 && c < 0x40)
			return; /* intermediate bytes */
		esc_state = 0;
		if (nparam > 8)
			nparam = 8;
		csi((char)c);
		return;
	}
	switch (c) {
	case 0x9b:
		esc_state = 2;
		nparam = 0;
		param[0] = 0;
		return;
	case 0x1b:
		esc_state = 1;
		return;
	case '\r':
		cx = 0;
		return;
	case '\n':
		linefeed();
		echo_c('\n');
		return;
	case '\b':
		if (cx > 0)
			cx--;
		return;
	case '\t':
		do
			putcell(' ');
		while (cx % 8);
		return;
	case 0x07:
	case 0x00:
		return;
	default:
		putcell(c);
	}
}

void gscons_write(const char *s, uint32_t n)
{
	uint32_t i;
	for (i = 0; i < n; i++)
		putch((uint8_t)s[i]);
	flush();
}

void gscons_puts(const char *s)
{
	uint32_t n = 0;
	while (s[n])
		n++;
	gscons_write(s, n);
}

void gscons_clear(void)
{
	int r;
	for (r = 0; r < GSCONS_ROWS; r++)
		erase(r, 0, GSCONS_COLS - 1);
	cx = cy = 0;
	flush();
}

void gscons_status(struct gscons_status *st)
{
	st->x = (uint16_t)(cx < GSCONS_COLS ? cx : GSCONS_COLS - 1);
	st->y = (uint16_t)cy;
	st->fg = fg;
	st->bg = bg;
	st->bold = bold;
	st->uline = uline;
	st->reverse = rev;
}

void gscons_set_echo(void (*fn)(char c))
{
	echo = fn;
}

void gscons_set_area(const struct gscons_area *a, struct gscons_area *old)
{
	flush();
	if (old)
		*old = area;
	area = *a;
}

void gscons_fill(int x0, int y0, int x1, int y1, uint32_t c)
{
	int w = (int)env.fbw * 64, h = (int)env.fb_h;
	x0 = x0 < 0 ? 0 : x0;
	y0 = y0 < 0 ? 0 : y0;
	x1 = x1 > w ? w : x1;
	y1 = y1 > h ? h : y1;
	if (!ready || x1 <= x0 || y1 <= y0)
		return;
	flush();
	fill_rect(x0, y0, x1, y1, ((c >> 16) & 0xff) | (c & 0xff00) | ((c & 0xff) << 16));
	pkt_send();
}

uint32_t gscons_top(void)
{
	return area.top;
}

void gscons_init(const struct gscons_env *e)
{
	static int converted;
	int r, i;
	env = *e;
	if (!env.fb_h)
		env.fb_h = GSCONS_FB_H;
	if (!env.top)
		env.top = GSCONS_TOP;
	if (!env.fbw)
		env.fbw = GSCONS_FB_W / 64;
	if (!env.zbp)
		env.zbp = env.fbp + env.fb_h * 10 / 32;
	area.fbp = env.fbp;
	area.fbw = env.fbw;
	area.psm = env.psm;
	area.left = env.left;
	area.top = env.top;
	for (i = 0; i < 16 && !converted; i++) /* 0xRRGGBB -> PSMCT32 0xAABBGGRR, once */
		rgb[i] = ((rgb[i] >> 16) & 0xff) | (rgb[i] & 0xff00) | ((rgb[i] & 0xff) << 16);
	converted = 1;
	upkt = (volatile uint64_t *)(uintptr_t)(env.unc | ((uint32_t)(uintptr_t)pkt & 0x1fffffff));
	npkt = 0;
	dma_wait();
	wr32(env.io + D_CTRL, rd32(env.io + D_CTRL) | 1);
	giftag(11, 0, 1, 0xe);
	ad(R_FRAME_1, (uint64_t)env.fbp | ((uint64_t)env.fbw << 16) | ((uint64_t)env.psm << 24));
	ad(R_ZBUF_1, (uint64_t)env.zbp | (1ull << 32));
	ad(R_XYOFFSET_1, 0);
	ad(R_SCISSOR_1, ((uint64_t)(env.fbw * 64 - 1) << 16) | ((uint64_t)(env.fb_h - 1) << 48));
	ad(R_TEST_1, 0x30000);
	ad(R_PRMODECONT, 1);
	ad(R_COLCLAMP, 1);
	ad(R_DTHE, 0);
	ad(R_FBA_1, 0);
	ad(R_SCANMSK, 0);
	ad(R_PRIM, 6);
	fill_rect(0, 0, (int)env.fbw * 64, (int)env.fb_h, 0);
	pkt_send();
	for (r = 0; r < GSCONS_ROWS; r++) {
		dmin[r] = GSCONS_COLS;
		dmax[r] = -1;
	}
	fg = 7;
	bg = 0;
	bold = uline = rev = 0;
	esc_state = 0;
	ready = 1;
	gscons_clear();
}
