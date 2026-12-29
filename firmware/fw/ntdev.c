/* Device services for the NT drivers (common/ps2nt.h VV_BLK*, VV_FB*; design in
 * ../../drivers/README.md): block units, the shadow frame buffer with its GS upload, and the
 * text recognition of the frame buffer for the scripted input. */
#include "fw.h"
#include "sif.h"
#include "../common/ps2nt.h"
#include "../common/gscons.h"
#include "../common/gsvideo.h"

#define MFC0(r) ({ uint32_t v_; __asm__ volatile("mfc0 %0, $" #r : "=r"(v_)); v_; })

static inline uint32_t rd32(uint32_t a) { return *(volatile uint32_t *)PTR(a); }
static inline void wr32(uint32_t a, uint32_t v) { *(volatile uint32_t *)PTR(a) = v; }

/* ---------------------------------------------------------------------------------------------
 * Block units (cfg.c). A request that cannot finish at once returns PS2NT_BLK_PENDING and finishes
 * in VV_BLKPOLL. */

#define NUNITS 5
static struct blkdev *units[NUNITS];
static uint32_t blk_reads, blk_writes, blk_sectors;

static void blk_do(struct ps2nt_blkreq *r)
{
	struct blkdev *d = r->unit < NUNITS ? units[r->unit] : 0;
	uint64_t lba = r->lba_lo | (uint64_t)r->lba_hi << 32;
	int rc;
	if (!d) {
		r->status = PS2NT_BLKS_BADREQ;
		return;
	}
	if (r->op == PS2NT_BLK_FLUSH) {
		r->status = PS2NT_BLKS_OK;
		return;
	}
	if (r->op == PS2NT_BLK_WRITE && (d->flags & PS2NT_BLKF_RO)) {
		r->status = PS2NT_BLKS_RO;
		return;
	}
	if (r->op != PS2NT_BLK_READ && r->op != PS2NT_BLK_WRITE) {
		r->status = PS2NT_BLKS_BADREQ;
		return;
	}
	if (lba >= d->nsectors || r->count > d->nsectors - lba) {
		r->status = PS2NT_BLKS_RANGE;
		return;
	}
	if (r->op == PS2NT_BLK_READ) {
		rc = d->read(d, lba, r->count, PTR(r->buf));
		blk_reads++;
	} else {
		rc = d->write(d, lba, r->count, PTR(r->buf));
		blk_writes++;
	}
	blk_sectors += r->count;
	r->status = rc ? PS2NT_BLKS_IO : PS2NT_BLKS_OK;
}

int ntdev_blkinfo(uint32_t unit, struct ps2nt_blkinfo *bi)
{
	struct blkdev *d = unit < NUNITS ? units[unit] : 0;
	if (!d || !bi)
		return -1;
	memset(bi, 0, sizeof(*bi));
	bi->type = d->type;
	bi->flags = d->flags;
	bi->sector_size = d->sector_size;
	bi->sectors_lo = (uint32_t)d->nsectors;
	bi->sectors_hi = (uint32_t)(d->nsectors >> 32);
	strlcpy_(bi->name, d->name, sizeof(bi->name));
	return 0;
}

/* checks for the asynchronous backends; 1 = the request goes to d->start */
static int blk_async(struct ps2nt_blkreq *r, struct blkdev **dp)
{
	struct blkdev *d = r->unit < NUNITS ? units[r->unit] : 0;
	uint64_t lba = r->lba_lo | (uint64_t)r->lba_hi << 32;
	*dp = d;
	if (!d || !d->start)
		return 0;
	if (r->op == PS2NT_BLK_FLUSH) /* to the bridge: data to the device (NTB_SYNC) */
		return (d->flags & PS2NT_BLKF_RO) ? 0 : 1;
	if (r->op != PS2NT_BLK_READ && r->op != PS2NT_BLK_WRITE)
		return 0;
	if (lba >= d->nsectors || r->count > d->nsectors - lba || r->count == 0)
		return 0;
	if (r->op == PS2NT_BLK_WRITE && (d->flags & PS2NT_BLKF_RO)) {
		r->status = PS2NT_BLKS_RO;
		return -1;
	}
	return 1;
}

int ntdev_blkio(struct ps2nt_blkreq *r)
{
	struct blkdev *d;
	int a = blk_async(r, &d);
	if (a < 0)
		return PS2NT_BLK_DONE;
	if (a > 0) {
		if (r->op == PS2NT_BLK_READ)
			blk_reads++;
		else if (r->op == PS2NT_BLK_WRITE)
			blk_writes++;
		if (r->op != PS2NT_BLK_FLUSH)
			blk_sectors += r->count;
		r->fw[0] = 0;
		if (d->start(d, r))
			return PS2NT_BLK_DONE;
		return PS2NT_BLK_PENDING;
	}
	blk_do(r);
	return PS2NT_BLK_DONE;
}

int ntdev_blkpoll(struct ps2nt_blkreq *r)
{
	struct blkdev *d = r->unit < NUNITS ? units[r->unit] : 0;
	if (d && d->poll && d->start)
		return d->poll(d, r) ? PS2NT_BLK_DONE : PS2NT_BLK_PENDING;
	blk_do(r);
	return PS2NT_BLK_DONE;
}

/* ---------------------------------------------------------------------------------------------
 * Frame buffer upload (../README.md "Frame buffer upload"). NT draws 8 bpp indexed or 16 bpp
 * pixels into the frame buffer at FB_PHYS (640x448, 640x480 or 704x480; FirmwarePermanent; NT maps it
 * uncached). One DMA chain on channel 2 (GIF PATH3) sends the pixels as a PSMT8 texture with the
 * CLUT or as a PSMCT16 texture (16 bpp = the GS texel layout, no conversion), and a sprite
 * that draws the texture into the NT picture area of the display frame buffer (scaled when the
 * sizes differ: bilinear unless PS2FBFILTER=0), then the heartbeat bars and the report overlay.
 * VIDEO_UPLOAD=full: the whole frame buffer every period. VIDEO_UPLOAD=tiles: the CPU compares
 * the frame buffer with a shadow copy in 64x16 tiles, copies changed lines into the shadow and
 * sends only the changed tiles, from the shadow (NT can change the frame buffer while the DMA
 * runs; the shadow does not change until the next period; 640x8 bpp only). Period: every GS vblank (INTC VBON,
 * firmware-owned like timer 1; VIDEO_RATE caps it) or the clock tick (VIDEO_VSYNC=0). */

#define FB_W 640
#define FB_W704 704 /* second desktop width, 480 rows; 675,840 bytes at 16 bpp: over SH_PHYS and CH_PHYS (no tiles then) */
#define FB_MAXH 480
#define FB_MAXBYTES (FB_W * FB_MAXH)
#define OVL_W 640
#define FBW_64 (FB_W / 64)
#define SH_PHYS (FB_PHYS + 0x50000) /* shadow copy (tiles) */
#define CH_PHYS (FB_PHYS + 0xa0000) /* chain of a partial upload */
#define CH_MAXQW 4096
#define TEX_TBP (video_geo()->gsm_tex * 32)
#define CLUT_CBP (video_geo()->gsm_clut * 32)
#define TILE_W 64
#define TILE_H 16
#define TCOLS (FB_W / TILE_W)
#define TROWS (FB_MAXH / TILE_H)
#define FULL_TILES 200 /* more dirty tiles: one transfer of the whole shadow */
#define VBBIT (1u << 2) /* INTC VBON */
#define COUNT_MS 294912u

#define D2_CHCR KSEG1(0x1000a000)
#define D2_MADR KSEG1(0x1000a010)
#define D2_QWC  KSEG1(0x1000a020)
#define D2_TADR KSEG1(0x1000a030)
#define D_CTRL  KSEG1(0x1000e000)

#define G_PRIM 0x00
#define G_RGBAQ 0x01
#define G_UV 0x03
#define G_XYZ2 0x05
#define G_TEX0_1 0x06
#define G_CLAMP_1 0x08
#define G_TEX1_1 0x14
#define G_TEXFLUSH 0x3f
#define G_BITBLTBUF 0x50
#define G_TRXPOS 0x51
#define G_TRXREG 0x52
#define G_TRXDIR 0x53

#define TAG_REFE 0ull
#define TAG_CNT 1ull
#define TAG_NEXT 2ull
#define TAG_REF 3ull
#define TAG_END 7ull

#define SYNCL() __asm__ volatile("sync.l" ::: "memory")
#define CACHE(op, p) __asm__ volatile("sync.l\n\tcache " #op ", 0(%0)\n\tsync.l" ::"r"(p) : "memory")

/* chain_mem: [0, HEAD) whole-frame image transfer, [HEAD, ...) tail: CLUT, border, sprite, REFE */
#define HEAD 8
static uint64_t chain_mem[2 * 64] __attribute__((aligned(64)));
#define DYN_QW 64
static uint64_t dyn_mem[2 * DYN_QW] __attribute__((aligned(64)));
static volatile uint64_t *dyn;
static uint32_t dyn_tag; /* qword index of the REFE tag in chain_mem */
static uint32_t clut_mem[256] __attribute__((aligned(64)));
static volatile uint64_t *chain; /* kseg1 view */
static volatile uint32_t *clut_u; /* kseg1 view */
static uint32_t chain_qw;

int fb_on;
uint32_t fb_h = 448; /* frame buffer rows of the current NT mode (live.py reads it) */
uint32_t fb_w = FB_W, fb_bpp = 8; /* width and bits per pixel of the current NT mode (live.py) */
static uint32_t fb_hold, fb_range = 1;
static uint32_t fb_filter = 1;
static uint32_t fb_period = 3, fb_ticks, fb_last;
static uint32_t dst_x, dst_y, dst_w, dst_h; /* NT picture in the display frame buffer */

/* hardware pointer (VIDEO_HWPOINTER=1, ps2vid pointer IOCTLs): 32x32 mono shape as a PSMCT32
   texture at GSM_PTR, drawn over the picture in two passes (alpha test 0x80: black/white,
   0x40: invert by blending Cs - Cd with Cs = white) */
#define GSM_PTR (video_geo()->gsm_ptr)
static uint32_t ptr_tex[32 * 32] __attribute__((aligned(64)));
static uint64_t ptr_mem[2 * 32] __attribute__((aligned(64)));
static uint32_t hwptr, ptr_on, ptr_dirty;
static int32_t ptr_x, ptr_y;
#define PTR_LOGMAX 12
static uint32_t ptr_seen[PTR_LOGMAX], ptr_nseen;

/* upload policy (ntdev_init) */
static uint32_t up_tiles_opt, up_tiles, up_vsync = 1, up_div = 1, up_uncached;
static uint32_t sh_valid, vb_since, vb_idle, vb_int = 1, vb_last, vb_dead;
static uint16_t dirty[TROWS];

/* statistics (PINE: iop/tools/fbcheck.py reads fb_stat) */
struct fb_stat {
	uint32_t uploads, skipped, vblanks, ticks_used;
	uint32_t full, partial, idle, tiles;     /* uploads by kind; tiles sent in partial uploads */
	uint32_t scans, scan_sum, scan_max, scan_last; /* compare time, Count cycles */
	uint32_t qw_sum, start_sum, start_max, dma_first;
	uint32_t dst_x, dst_y, dst_w, dst_h;     /* NT picture in the display frame buffer */
	uint32_t ptr_on, ptr_moves, ptr_shapes;  /* hardware pointer */
	int32_t ptr_x, ptr_y;                     /* top left, frame buffer pixels */
	uint32_t ptr_cached;                      /* texture lines found only in the D cache before the write-back */
};
struct fb_stat fb_stat;

static void cq(uint64_t lo, uint64_t hi)
{
	chain[chain_qw * 2] = lo;
	chain[chain_qw * 2 + 1] = hi;
	chain_qw++;
}

static uint64_t dmatag(uint64_t id, uint32_t qwc, uint32_t addr)
{
	return (uint64_t)qwc | (id << 28) | ((uint64_t)addr << 32);
}

static uint64_t giftag(uint32_t nloop, uint32_t eop, uint32_t flg, uint32_t nreg)
{
	return (uint64_t)nloop | ((uint64_t)eop << 15) | ((uint64_t)flg << 58) | ((uint64_t)nreg << 60);
}

static uint64_t xy(uint32_t x, uint32_t y)
{
	return (uint64_t)(x << 4) | ((uint64_t)(y << 4) << 16);
}

/* NT picture position: 1:1 when the rows fit (centred), else scaled into the picture area. A
   picture area taller than 480 rows (720p) scales the rows by pic_h / 480. */
static void place(void)
{
	const struct gsvgeo *g = video_geo();
	dst_x = g->pic_x;
	dst_w = g->pic_w;
	dst_h = g->pic_h > FB_MAXH ? fb_h * g->pic_h / FB_MAXH : fb_h <= g->pic_h ? fb_h : g->pic_h;
	dst_y = g->pic_y + (g->pic_h - dst_h) / 2;
	fb_stat.dst_x = dst_x;
	fb_stat.dst_y = dst_y;
	fb_stat.dst_w = dst_w;
	fb_stat.dst_h = dst_h;
}

static void border(uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1)
{
	if (x1 <= x0 || y1 <= y0)
		return;
	cq(6, G_PRIM);
	cq(0x80000000ull | (0x3f800000ull << 32), G_RGBAQ);
	cq(xy(x0, y0), G_XYZ2);
	cq(xy(x1, y1), G_XYZ2);
}

static void build_chain(void)
{
	const struct gsvgeo *g = video_geo();
	uint64_t tex0, tex1, psm = fb_bpp == 16 ? 0x02 : 0x13, tbw;
	uint32_t qwc = fb_w * fb_h * fb_bpp / 128, n0, sp;
	up_tiles = up_tiles_opt && fb_w == FB_W && fb_bpp == 8; /* the shadow holds 640x480x8 only */
	tbw = fb_bpp == 16 ? fb_w / 64 : (fb_w + 127) / 128 * 2; /* PSMT8: even buffer width */
	place();
	chain = (volatile uint64_t *)PTR(KSEG1(PHYS(chain_mem)));
	clut_u = (volatile uint32_t *)PTR(KSEG1(PHYS(clut_mem)));
	chain_qw = 0;
	/* whole frame -> PSMT8 / PSMCT16 texture (tiles: from the shadow) */
	cq(dmatag(TAG_CNT, 6, 0), 0);
	cq(giftag(4, 0, 0, 1), 0xe);
	cq(((uint64_t)TEX_TBP << 32) | (tbw << 48) | (psm << 56), G_BITBLTBUF);
	cq(0, G_TRXPOS);
	cq((uint64_t)fb_w | ((uint64_t)fb_h << 32), G_TRXREG);
	cq(0, G_TRXDIR);
	if (qwc <= 0x7fff) {
		cq(giftag(qwc, 0, 2, 0), 0);
		cq(dmatag(TAG_REF, qwc, up_tiles ? SH_PHYS : FB_PHYS), 0);
	} else { /* NLOOP has 15 bits: two IMAGE packets (16 bpp) */
		cq(giftag(qwc / 2, 0, 2, 0), 0);
		cq(dmatag(TAG_REF, qwc / 2, FB_PHYS), 0);
		cq(dmatag(TAG_CNT, 1, 0), 0);
		cq(giftag(qwc - qwc / 2, 0, 2, 0), 0);
		cq(dmatag(TAG_REF, qwc - qwc / 2, FB_PHYS + qwc / 2 * 16), 0);
	}
	if (fb_bpp == 8) {
		/* CLUT: 256 PSMCT32 entries as a 16x16 image */
		cq(dmatag(TAG_CNT, 6, 0), 0);
		cq(giftag(4, 0, 0, 1), 0xe);
		cq(((uint64_t)CLUT_CBP << 32) | (1ull << 48), G_BITBLTBUF);
		cq(0, G_TRXPOS);
		cq(16 | (16ull << 32), G_TRXREG);
		cq(0, G_TRXDIR);
		cq(giftag(64, 0, 2, 0), 0);
		cq(dmatag(TAG_REF, 64, PHYS(clut_mem)), 0);
	}
	/* black border around the picture, sprite: texture -> picture area. 8 bpp: TFX DECAL, CLUT
	   loaded. 16 bpp: the GS gives 5-bit colours as c << 3 (white 0xf8); TFX MODULATE with 0x84
	   gives c * 8.25 (white 0xff, error under 1) */
	tex0 = (uint64_t)TEX_TBP | (tbw << 14) | (psm << 20) | (10ull << 26) | (9ull << 30);
	if (fb_bpp == 8)
		tex0 |= (1ull << 35) | ((uint64_t)CLUT_CBP << 37) | (1ull << 61);
	else if (!fb_range)
		tex0 |= 1ull << 35;
	/* TEX1: LCM = 1 (LOD = K = 0: magnification filter), MMAG = 1 (bilinear) when scaled */
	tex1 = (dst_w != fb_w || dst_h != fb_h) && fb_filter ? 1 | (1 << 5) : 0;
	sp = chain_qw;
	cq(0, 0); /* CNT tag, below */
	cq(0, 0xe);
	n0 = chain_qw;
	border(0, 0, g->buf_w, dst_y);
	border(0, dst_y + dst_h, g->buf_w, g->buf_h);
	border(0, dst_y, dst_x, dst_y + dst_h);
	border(dst_x + dst_w, dst_y, g->buf_w, dst_y + dst_h);
	cq(0, G_TEXFLUSH);
	cq(tex0, G_TEX0_1);
	cq(tex1, G_TEX1_1);
	cq(1 | (1 << 2), G_CLAMP_1);
	cq(0x80848484ull | (0x3f800000ull << 32), G_RGBAQ);
	cq(6 | 0x10 | 0x100, G_PRIM);
	cq(0, G_UV);
	cq(xy(dst_x, dst_y), G_XYZ2);
	cq((uint64_t)(fb_w << 4) | ((uint64_t)(fb_h << 4) << 16), G_UV);
	cq(xy(dst_x + dst_w, dst_y + dst_h), G_XYZ2);
	chain[sp * 2] = dmatag(TAG_CNT, chain_qw - sp - 1, 0);
	chain[sp * 2 + 1] = 0;
	chain[(sp + 1) * 2] = giftag(chain_qw - n0, 1, 0, 1);
	dyn = (volatile uint64_t *)PTR(KSEG1(PHYS(dyn_mem)));
	dyn_tag = chain_qw;
	cq(dmatag(TAG_REFE, 1, PHYS(dyn_mem)), 0);
}

static uint32_t dn;

static void dq(uint64_t lo, uint64_t hi)
{
	dyn[dn * 2] = lo;
	dyn[dn * 2 + 1] = hi;
	dn++;
}

static void rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t abgr)
{
	dq(6, G_PRIM);
	dq((uint64_t)(abgr | 0x80000000u) | (0x3f800000ull << 32), G_RGBAQ);
	dq(xy(x, y), G_XYZ2);
	dq(xy(x + w, y + h), G_XYZ2);
}

#define G_TEST_1 0x47
#define G_ALPHA_1 0x42
#define G_XYOFFSET_1 0x18
#define PTR_OFF 1024

/* pointer sprites (GIF packet in ptr_mem); returns its qwords. Coordinates + PTR_OFF with
   XYOFFSET = PTR_OFF: the pointer can be partly left of or above the picture. */
static uint32_t ptr_build(void)
{
	volatile uint64_t *p = (volatile uint64_t *)PTR(KSEG1(PHYS(ptr_mem)));
	uint32_t n = 1, x0, y0, x1, y1, pass;
	x0 = (uint32_t)((int32_t)dst_x + ptr_x * (int32_t)dst_w / (int32_t)fb_w + PTR_OFF);
	y0 = (uint32_t)((int32_t)dst_y + ptr_y * (int32_t)dst_h / (int32_t)fb_h + PTR_OFF);
	x1 = x0 + 32 * dst_w / fb_w;
	y1 = y0 + 32 * dst_h / fb_h;
#define PQ(lo, hi) (p[n * 2] = (lo), p[n * 2 + 1] = (hi), n++)
	PQ(0, G_TEXFLUSH);
	PQ((uint64_t)(GSM_PTR * 32) | (1ull << 14) | (5ull << 26) | (5ull << 30) | (1ull << 34) | (1ull << 35), G_TEX0_1);
	PQ(0, G_TEX1_1);
	PQ(1 | (1 << 2), G_CLAMP_1);
	PQ((uint64_t)(PTR_OFF << 4) | ((uint64_t)(PTR_OFF << 4) << 32), G_XYOFFSET_1);
	PQ(0xa4 | (0x80ull << 32), G_ALPHA_1);
	for (pass = 0; pass < 2; pass++) {
		/* ATE, ATST EQUAL, AREF 0x80 / 0x40, AFAIL KEEP; ZTE, ZTST ALWAYS as gscons */
		PQ(1 | (4 << 1) | ((pass ? 0x40u : 0x80u) << 4) | 0x30000, G_TEST_1);
		PQ(6 | 0x10 | 0x100 | (pass ? 0x40 : 0), G_PRIM);
		PQ(0, G_UV);
		PQ(xy(x0, y0), G_XYZ2);
		PQ(xy(32, 32), G_UV);
		PQ(xy(x1, y1), G_XYZ2);
	}
	PQ(0x30000, G_TEST_1);
	PQ(0, G_XYOFFSET_1);
#undef PQ
	p[0] = giftag(n - 1, 1, 0, 1);
	p[1] = 0xe;
	return n;
}

/* ptr_tex is written through kseg0 and read by the DMA: write back each line (DHWBIN). Returns the
   lines whose memory copy differed from the cache before. */
static uint32_t ptr_flush(void)
{
	const volatile uint32_t *u = (const volatile uint32_t *)PTR(KSEG1(PHYS(ptr_tex)));
	uint32_t i, k, n = 0;
	for (i = 0; i < 32 * 32; i += 16) {
		for (k = 0; k < 16 && u[i + k] == ptr_tex[i + k]; k++)
			;
		n += k < 16;
		CACHE(0x18, &ptr_tex[i]);
	}
	return n;
}

/* each new shape once (first PTR_LOGMAX) to the log: '.' screen, '#' black, 'o' white, '^' inverted */
static void ptr_log(const uint8_t *m, uint32_t cached)
{
	char l[48];
	uint32_t h = 0, i, x, y, y0 = 32, y1 = 0;
	for (i = 0; i < 256; i++)
		h = h * 31 + m[i];
	for (i = 0; i < ptr_nseen; i++)
		if (ptr_seen[i] == h)
			return;
	if (ptr_nseen == PTR_LOGMAX)
		return;
	ptr_seen[ptr_nseen++] = h;
	for (i = 0; i < 32 * 32; i++)
		if (ptr_tex[i]) {
			y = i / 32;
			y0 = y < y0 ? y : y0;
			y1 = y;
		}
	snprintf_(l, sizeof(l), "PTR| shape %u (%08x), %u lines cached\n", ptr_nseen, h, cached);
	sio_puts(l);
	br_log_async(l);
	for (y = y0; y <= y1 && y0 < 32; y++) {
		snprintf_(l, sizeof(l), "PTR| %2u ", y);
		for (x = 0; x < 32; x++) {
			uint32_t v = ptr_tex[y * 32 + x];
			l[8 + x] = !v ? '.' : v == 0x80000000u ? '#' : v == 0x80ffffffu ? 'o' : '^';
		}
		l[40] = '\n';
		l[41] = 0;
		sio_puts(l);
		br_log_async(l);
	}
}

/* heartbeat bars (top left of the NT picture, 4 px high, 16 segments of 8 px): clock tick to NT
   (green), upload (cyan), keyboard poll (yellow), firmware watchdog timer (magenta); report
   overlay at the bottom of the picture */
#define HB_X 48
#define HB_Y 28
static void dyn_build(void)
{
	static const uint32_t col[4] = {0x0000ff00u, 0x00ffff00u, 0x0000ffffu, 0x00ff00ffu};
	const struct gsvgeo *g = video_geo();
	uint32_t pos[4], i, ofbp, sy, rows, oy, ox;
	dn = 1;
	if (wd_heart(pos))
		for (i = 0; i < 4; i++) {
			rect(dst_x + HB_X, dst_y + HB_Y + 6 * i, 128, 4, 0x00303030u);
			rect(dst_x + HB_X + 8 * (pos[i] & 15), dst_y + HB_Y + 6 * i, 8, 4, col[i]);
		}
	if (wd_overlay(&ofbp, &sy, &rows)) {
		oy = g->pic_y + g->pic_h - 16 - 16 * rows;
		ox = g->pic_x + g->pic_w / 2 > OVL_W / 2 ? g->pic_x + g->pic_w / 2 - OVL_W / 2 : 0; /* 640 wide, centred */
		dq(0, G_TEXFLUSH);
		dq((uint64_t)(ofbp * 32) | ((uint64_t)(OVL_W / 64) << 14) | (10ull << 26) | (9ull << 30) | (1ull << 35), G_TEX0_1);
		dq(0, G_TEX1_1);
		dq(1 | (1 << 2), G_CLAMP_1);
		dq(6 | 0x10 | 0x100, G_PRIM);
		dq(xy(0, sy), G_UV);
		dq(xy(ox, oy), G_XYZ2);
		dq(xy(OVL_W, sy + 16 * rows), G_UV);
		dq(xy(ox + OVL_W, oy + 16 * rows), G_XYZ2);
	}
	dyn[0] = giftag(dn - 1, 1, 0, 1);
	dyn[1] = 0xe;
	if (!ptr_on) {
		chain[dyn_tag * 2] = dmatag(TAG_REFE, dn, PHYS(dyn_mem));
		return;
	}
	i = dyn_tag;
	chain[i++ * 2] = dmatag(TAG_REF, dn, PHYS(dyn_mem));
	if (ptr_dirty) {
		ptr_dirty = 0;
		chain[i * 2] = dmatag(TAG_CNT, 6, 0);
		chain[i * 2 + 1] = 0;
		i++;
		chain[i * 2] = giftag(4, 0, 0, 1);
		chain[i++ * 2 + 1] = 0xe;
		chain[i * 2] = ((uint64_t)(GSM_PTR * 32) << 32) | (1ull << 48);
		chain[i++ * 2 + 1] = G_BITBLTBUF;
		chain[i * 2] = 0;
		chain[i++ * 2 + 1] = G_TRXPOS;
		chain[i * 2] = 32 | (32ull << 32);
		chain[i++ * 2 + 1] = G_TRXREG;
		chain[i * 2] = 0;
		chain[i++ * 2 + 1] = G_TRXDIR;
		chain[i * 2] = giftag(256, 0, 2, 0);
		chain[i++ * 2 + 1] = 0;
		chain[i * 2] = dmatag(TAG_REF, 256, PHYS(ptr_tex));
		chain[i++ * 2 + 1] = 0;
	}
	chain[i * 2] = dmatag(TAG_REFE, ptr_build(), PHYS(ptr_mem));
	chain[i * 2 + 1] = 0;
}

static int dma_busy(void)
{
	return (rd32(D2_CHCR) & 0x100) != 0;
}

static void dma_wait(void)
{
	uint32_t t = 50000000;
	while (dma_busy() && --t)
		;
}

/* ---- tiles: compare with the shadow, copy changed lines ---- */

#define L8(a) uint64_t a##0 = a[0], a##1 = a[1], a##2 = a[2], a##3 = a[3], a##4 = a[4], a##5 = a[5], \
		       a##6 = a[6], a##7 = a[7]

/* one 64-byte line: 1 = changed (shadow line updated and written back) */
static inline __attribute__((always_inline)) uint32_t line(const uint64_t *f, uint64_t *s, uint64_t force)
{
	L8(f);
	uint64_t d = (f0 ^ s[0]) | (f1 ^ s[1]) | (f2 ^ s[2]) | (f3 ^ s[3]) | (f4 ^ s[4]) | (f5 ^ s[5]) |
		     (f6 ^ s[6]) | (f7 ^ s[7]);
	if (!(d | force))
		return 0;
	s[0] = f0;
	s[1] = f1;
	s[2] = f2;
	s[3] = f3;
	s[4] = f4;
	s[5] = f5;
	s[6] = f6;
	s[7] = f7;
	CACHE(0x18, s); /* DHWBIN: the DMA reads memory */
	return 1;
}

/* frame buffer read through kseg0: each line is invalidated after the read (DHIN), so no line
   of it stays in the D cache (NT writes it uncached) */
#define LC(t) m |= line(f + 8 * (t), s + 8 * (t), force) << (t); CACHE(0x1a, f + 8 * (t))
#define LU(t) m |= line(f + 8 * (t), s + 8 * (t), force) << (t)

static uint32_t popc(uint32_t m)
{
	uint32_t n = 0;
	for (; m; m &= m - 1)
		n++;
	return n;
}

static uint32_t scan_cached(uint32_t rows, uint64_t force)
{
	const uint64_t *f = (const uint64_t *)PTR(KSEG0(FB_PHYS));
	uint64_t *s = (uint64_t *)PTR(KSEG0(SH_PHYS));
	uint32_t b, r, n = 0;
	for (b = 0; b < rows / TILE_H; b++) {
		uint32_t m = 0;
		for (r = 0; r < TILE_H; r++, f += FB_W / 8, s += FB_W / 8) {
			LC(0); LC(1); LC(2); LC(3); LC(4); LC(5); LC(6); LC(7); LC(8); LC(9);
		}
		dirty[b] = (uint16_t)m;
		n += popc(m);
	}
	return n;
}

static uint32_t scan_uncached(uint32_t rows, uint64_t force)
{
	const uint64_t *f = (const uint64_t *)PTR(KSEG1(FB_PHYS));
	uint64_t *s = (uint64_t *)PTR(KSEG0(SH_PHYS));
	uint32_t b, r, n = 0;
	for (b = 0; b < rows / TILE_H; b++) {
		uint32_t m = 0;
		for (r = 0; r < TILE_H; r++, f += FB_W / 8, s += FB_W / 8) {
			LU(0); LU(1); LU(2); LU(3); LU(4); LU(5); LU(6); LU(7); LU(8); LU(9);
		}
		dirty[b] = (uint16_t)m;
		n += popc(m);
	}
	return n;
}

static uint32_t fb_scan(uint32_t force)
{
	uint32_t t0, n, dt;
	SYNCL(); /* NT's uncached stores reach memory first */
	t0 = MFC0(9);
	n = up_uncached ? scan_uncached(fb_h, force ? ~0ull : 0) : scan_cached(fb_h, force ? ~0ull : 0);
	dt = MFC0(9) - t0;
	fb_stat.scans++;
	fb_stat.scan_sum += dt;
	fb_stat.scan_last = dt;
	if (dt > fb_stat.scan_max)
		fb_stat.scan_max = dt;
	return n;
}

/* partial chain at CH_PHYS: one IMAGE transfer per run of dirty tiles in a tile row (runs of
   whole rows merged), REF per pixel row from the shadow; NEXT to the tail. Returns qwords sent. */
static uint32_t build_partial(void)
{
	volatile uint64_t *c = (volatile uint64_t *)PTR(KSEG1(CH_PHYS));
	uint32_t q = 0, b = 0, nb = fb_h / TILE_H, sent = 0;
#define CQ(lo, hi) (c[q * 2] = (lo), c[q * 2 + 1] = (hi), q++)
	while (b < nb) {
		uint32_t m = dirty[b], t = 0;
		if (m == (1u << TCOLS) - 1) {
			uint32_t k = 1, n;
			while (b + k < nb && dirty[b + k] == (1u << TCOLS) - 1)
				k++;
			n = FB_W * TILE_H * k / 16;
			CQ(dmatag(TAG_CNT, 6, 0), 0);
			CQ(giftag(4, 0, 0, 1), 0xe);
			CQ(((uint64_t)TEX_TBP << 32) | ((uint64_t)FBW_64 << 48) | (0x13ull << 56), G_BITBLTBUF);
			CQ((uint64_t)(b * TILE_H) << 48, G_TRXPOS);
			CQ((uint64_t)FB_W | ((uint64_t)(TILE_H * k) << 32), G_TRXREG);
			CQ(0, G_TRXDIR);
			CQ(giftag(n, 0, 2, 0), 0);
			CQ(dmatag(TAG_REF, n, SH_PHYS + b * TILE_H * FB_W), 0);
			sent += n;
			b += k;
			continue;
		}
		while (t < TCOLS) {
			uint32_t t1, w, y, r, n;
			if (!(m & (1u << t))) {
				t++;
				continue;
			}
			for (t1 = t; t1 + 1 < TCOLS && (m & (1u << (t1 + 1))); t1++)
				;
			w = (t1 - t + 1) * TILE_W;
			y = b * TILE_H;
			n = w * TILE_H / 16;
			CQ(dmatag(TAG_CNT, 6, 0), 0);
			CQ(giftag(4, 0, 0, 1), 0xe);
			CQ(((uint64_t)TEX_TBP << 32) | ((uint64_t)FBW_64 << 48) | (0x13ull << 56), G_BITBLTBUF);
			CQ(((uint64_t)(t * TILE_W) << 32) | ((uint64_t)y << 48), G_TRXPOS);
			CQ((uint64_t)w | ((uint64_t)TILE_H << 32), G_TRXREG);
			CQ(0, G_TRXDIR);
			CQ(giftag(n, 0, 2, 0), 0);
			for (r = 0; r < TILE_H; r++)
				CQ(dmatag(TAG_REF, w / 16, SH_PHYS + (y + r) * FB_W + t * TILE_W), 0);
			sent += n;
			t = t1 + 1;
		}
		b++;
	}
	CQ(dmatag(TAG_NEXT, 0, PHYS(chain_mem) + HEAD * 16), 0);
#undef CQ
	return sent;
}

static void dma_start(uint32_t tadr)
{
	SYNCL();
	wr32(D_CTRL, rd32(D_CTRL) | 1);
	wr32(D2_QWC, 0);
	wr32(D2_MADR, 0);
	wr32(D2_TADR, tadr);
	wr32(D2_CHCR, 0x105);
}

static void fb_upload(void)
{
	uint32_t t0 = MFC0(9), dt, tadr = PHYS(chain_mem), qw = fb_w * fb_h * fb_bpp / 128;
	if (fb_hold || dma_busy()) {
		fb_stat.skipped++;
		return;
	}
	if (up_tiles) {
		uint32_t nd = fb_scan(!sh_valid);
		if (!sh_valid || nd > FULL_TILES) {
			sh_valid = 1;
			fb_stat.full++;
		} else if (nd) {
			tadr = CH_PHYS;
			qw = build_partial();
			fb_stat.partial++;
			fb_stat.tiles += nd;
		} else {
			tadr = PHYS(chain_mem) + HEAD * 16;
			qw = 0;
			fb_stat.idle++;
		}
		vb_int = nd ? 1 : vb_int;
		if (nd)
			vb_idle = 0;
		else if (++vb_idle >= 30)
			vb_int = 2; /* idle: every 2nd period */
		if (vb_int < up_div)
			vb_int = up_div;
	} else {
		fb_stat.full++;
	}
	dyn_build();
	fb_last = t0;
	dma_start(tadr);
	dt = MFC0(9) - t0;
	fb_stat.uploads++;
	fb_stat.qw_sum += qw;
	fb_stat.start_sum += dt;
	if (dt > fb_stat.start_max)
		fb_stat.start_max = dt;
	if (!fb_stat.dma_first) { /* first upload: time the DMA once */
		dma_wait();
		fb_stat.dma_first = MFC0(9) - t0;
		sio_printf("ARC: fb: first upload: %u cycles, DMA done after %u cycles\n", dt, fb_stat.dma_first);
	}
	if ((fb_stat.uploads & 1023) == 0)
		sio_printf("ARC: fb: %u uploads (full %u partial %u idle %u, %u tiles), %u skipped, %u vblanks; scan avg %u "
			   "max %u cycles; start avg %u max %u cycles\n",
			   fb_stat.uploads, fb_stat.full, fb_stat.partial, fb_stat.idle, fb_stat.tiles, fb_stat.skipped,
			   fb_stat.vblanks, fb_stat.scans ? fb_stat.scan_sum / fb_stat.scans : 0, fb_stat.scan_max,
			   fb_stat.start_sum / fb_stat.uploads, fb_stat.start_max);
}

uint32_t fb_upload_count(void)
{
	return fb_stat.uploads;
}

/* watchdog: an upload when the last one is older than ms (no vblank, no clock tick) */
void fb_kick(uint32_t ms)
{
	if (fb_on && MFC0(9) - fb_last > ms * COUNT_MS)
		fb_upload();
}

/* vblank (INTC VBON, EXL = 1, any IRQL) */
uint32_t fb_intc_own(void)
{
	return fb_on && up_vsync && !vb_dead ? VBBIT : 0;
}

/* PCSX2 test hook (iop/tools/live.py @fbcheck): 1 = hold NT here and upload on each vblank,
   3 = held (3 uploads done), 0 = let NT go on, 4 = held too long (1.2 s) */
volatile uint32_t fb_test;

static void test_hold(void)
{
	uint32_t t0 = MFC0(9), n = 0;
	fb_test = 2;
	while (fb_test && MFC0(9) - t0 < 1200u * COUNT_MS) {
		if (!(rd32(KSEG1(0x1000f000)) & VBBIT))
			continue;
		wr32(KSEG1(0x1000f000), VBBIT);
		fb_stat.vblanks++;
		if (dma_busy())
			continue;
		fb_upload();
		if (++n == 3)
			fb_test = 3;
	}
	if (fb_test)
		fb_test = 4;
}

void fb_vblank(void)
{
	if (fb_test == 1 && (MFC0(15) & 0xffffu) == 0x2e20u)
		test_hold();
	fb_stat.vblanks++;
	vb_last = MFC0(9);
	if (!fb_on)
		return;
	if (++vb_since < vb_int)
		return;
	if (dma_busy()) {
		fb_stat.skipped++;
		return;
	}
	vb_since = 0;
	fb_upload();
}

/* nt.c: once per delivered clock interrupt (EXL = 1). With vblank uploads: only a check that
   vblanks come; none for 200 ms: clock tick uploads from now on. */
void fb_tick(void)
{
	if (!fb_on)
		return;
	if (up_vsync && !vb_dead) {
		if (MFC0(9) - vb_last < 200u * COUNT_MS)
			return;
		vb_dead = 1;
		nt_masks_apply();
		sio_printf("ARC: fb: no vblank interrupt for 200 ms (%u so far): uploads on the clock tick\n",
			   fb_stat.vblanks);
	}
	if (++fb_ticks >= fb_period) {
		fb_ticks = 0;
		fb_stat.ticks_used++;
		fb_upload();
	}
}

int ntdev_fbinfo(struct ps2nt_fbinfo *fi)
{
	if (!fi)
		return -1;
	memset(fi, 0, sizeof(*fi));
	fi->phys = FB_PHYS;
	fi->size = FB_RESERVE;
	fi->width = fb_w;
	fi->height = fb_h;
	fi->stride = fb_w * fb_bpp / 8;
	fi->bpp = fb_bpp;
	fi->period = fb_period;
	fi->flags = PS2NT_FBF_MODES | (video_desktop_rows() == 448 ? PS2NT_FBF_PREF448 : 0) | (hwptr ? PS2NT_FBF_HWPTR : 0) |
		    PS2NT_FBF_FORMATS | PS2NT_FBF_W704;
	return 0;
}

/* frame of the current mode */
static void fb_clear(uint32_t v)
{
	volatile uint64_t *p = (volatile uint64_t *)PTR(KSEG1(FB_PHYS));
	uint64_t q = fb_bpp == 16 ? (v & 0xffffu) * 0x0001000100010001ull : (v & 0xffu) * 0x0101010101010101ull;
	uint32_t i, n = fb_w * fb_h * fb_bpp / 64;
	for (i = 0; i < n; i += 8) { /* 8 stores: no short loop (BPE=0) */
		p[i] = q;
		p[i + 1] = q;
		p[i + 2] = q;
		p[i + 3] = q;
		p[i + 4] = q;
		p[i + 5] = q;
		p[i + 6] = q;
		p[i + 7] = q;
	}
	sh_valid = 0;
}

/* GS output and upload chain for the NT mode. Another output width: new DISPLAY and drawing
   environment, black display buffer (cons_init) */
static void fb_output(void)
{
	if (video_width(fb_w))
		cons_init();
	build_chain();
}

/* new NT mode: width, rows, bits per pixel */
static int fb_format(uint32_t w, uint32_t h, uint32_t bpp)
{
	char l[128];
	if (!(w == FB_W && (h == 448 || h == FB_MAXH)) && !(w == FB_W704 && h == FB_MAXH))
		return -1;
	if (bpp != 8 && bpp != 16)
		return -1;
	fb_hold = 1;
	dma_wait();
	fb_w = w;
	fb_h = h;
	fb_bpp = bpp;
	fb_output();
	sh_valid = 0;
	if (hwptr)
		ptr_dirty = 1;
	fb_hold = 0;
	snprintf_(l, sizeof(l), "ARC: fb: mode %ux%u %u bpp, picture %ux%u at %u,%u (%s), output %u wide, DISPLAY dx %u dw %u\n",
		  w, h, bpp, dst_w, dst_h, dst_x, dst_y, dst_w != fb_w || dst_h != fb_h ? "scaled" : "1:1",
		  video_geo()->buf_w, video_geo()->dx, video_geo()->dw);
	sio_puts(l);
	br_log_async(l);
	return 0;
}

void ocr_reset(void);

static void fb_set(int on)
{
	fb_on = on;
	vb_since = 0;
	vb_last = MFC0(9);
	if (fw_ntmode)
		nt_masks_apply();
}

int ntdev_fbctl(uint32_t op, uint32_t arg)
{
	switch (op) {
	case PS2NT_FB_CONSOLE:
		ptr_on = 0;
		wd_fb_console(fb_on);
		if (fb_on) {
			fb_set(0);
			dma_wait();
			sio_printf("ARC: fb: off after %u uploads (full %u partial %u idle %u), %u skipped, scan avg %u max %u, "
				   "start avg %u max %u cycles\n", fb_stat.uploads, fb_stat.full, fb_stat.partial, fb_stat.idle,
				   fb_stat.skipped, fb_stat.scans ? fb_stat.scan_sum / fb_stat.scans : 0, fb_stat.scan_max,
				   fb_stat.uploads ? fb_stat.start_sum / fb_stat.uploads : 0, fb_stat.start_max);
		}
		video_width(FB_W);
		cons_init();
		return 0;
	case PS2NT_FB_ON:
		if (arg)
			fb_period = arg;
		if (!fb_on)
			sio_printf("ARC: fb: on, %ux%u %u bpp at %08x, picture %ux%u at %u,%u, upload %s, %s\n", fb_w, fb_h,
				   fb_bpp, FB_PHYS, dst_w, dst_h, dst_x, dst_y, up_tiles ? "tiles" : "full",
				   up_vsync && !vb_dead ? "on vblank" : "on the clock tick");
		wd_fb_on();
		dma_wait();
		fb_output(); /* 640 wide after PS2NT_FB_CONSOLE */
		sh_valid = 0;
		fb_ticks = 0;
		ocr_reset();
		fb_set(1);
		fb_upload();
		return 0;
	case PS2NT_FB_UPLOAD:
		if (fb_on)
			fb_upload();
		return 0;
	case PS2NT_FB_CLEAR:
		fb_clear(arg);
		return 0;
	case PS2NT_FB_PTRSHAPE: {
		/* arg: 32 rows AND mask then 32 rows XOR mask, 4 bytes per row, MSB = left pixel */
		const uint8_t *m = PTR(arg);
		uint32_t y, x;
		uint32_t n;
		if (!hwptr)
			return -1;
		ptr_dirty = 0;
		for (y = 0; y < 32; y++)
			for (x = 0; x < 32; x++) {
				uint32_t a = (m[y * 4 + x / 8] >> (7 - x % 8)) & 1, o = (m[128 + y * 4 + x / 8] >> (7 - x % 8)) & 1;
				ptr_tex[y * 32 + x] = a ? (o ? 0x40ffffffu : 0) : (o ? 0x80ffffffu : 0x80000000u);
			}
		n = ptr_flush();
		fb_stat.ptr_cached += n;
		ptr_dirty = 1;
		fb_stat.ptr_shapes++;
		ptr_log(m, n);
		return 0;
	}
	case PS2NT_FB_PTRPOS:
		if (!hwptr)
			return -1;
		if (arg == PS2NT_PTR_HIDE) {
			ptr_on = 0;
		} else {
			ptr_x = (int16_t)(arg & 0xffff);
			ptr_y = (int16_t)(arg >> 16);
			ptr_on = 1;
		}
		fb_stat.ptr_on = ptr_on;
		fb_stat.ptr_x = ptr_x;
		fb_stat.ptr_y = ptr_y;
		fb_stat.ptr_moves++;
		vb_int = up_div; /* tiles: back to the full rate */
		vb_idle = 0;
		return 0;
	case PS2NT_FB_MODE: /* older ps2vid: 640 wide, 8 bpp */
		return fb_format(FB_W, arg, 8);
	case PS2NT_FB_FORMAT:
		return fb_format(arg & 0xfff, (arg >> 12) & 0xfff, arg >> 24);
	}
	return -1;
}

/* cycles of one texture upload of w x 480 at bpp, in two IMAGE packets */
static uint32_t bench_tex(uint32_t w, uint32_t bpp)
{
	uint32_t t0, half = w * FB_MAXH * bpp / 256, tbw = bpp == 16 ? w / 64 : (w + 127) / 128 * 2;
	dma_wait();
	dyn = (volatile uint64_t *)PTR(KSEG1(PHYS(dyn_mem)));
	dn = 0;
	dq(dmatag(TAG_CNT, 6, 0), 0);
	dq(giftag(4, 0, 0, 1), 0xe);
	dq(((uint64_t)TEX_TBP << 32) | ((uint64_t)tbw << 48) | ((bpp == 16 ? 0x02ull : 0x13ull) << 56), G_BITBLTBUF);
	dq(0, G_TRXPOS);
	dq((uint64_t)w | ((uint64_t)FB_MAXH << 32), G_TRXREG);
	dq(0, G_TRXDIR);
	dq(giftag(half, 0, 2, 0), 0);
	dq(dmatag(TAG_REF, half, FB_PHYS), 0);
	dq(dmatag(TAG_CNT, 1, 0), 0);
	dq(giftag(half, 0, 2, 0), 0);
	dq(dmatag(TAG_REF, half, FB_PHYS + half * 16), 0);
	dq(dmatag(TAG_END, 0, 0), 0);
	t0 = MFC0(9);
	dma_start(PHYS(dyn_mem));
	dma_wait();
	return MFC0(9) - t0;
}

/* diagnostics: cost of the compare and of the uploads on this machine (Count cycles) */
void fb_bench(void)
{
	uint32_t t0, c[6], n, i, sh = fb_h, c16, w8, w16;
	volatile uint64_t *c2;
	fb_h = FB_MAXH;
	fb_w = FB_W;
	fb_bpp = 8;
	for (i = 0; i < FB_MAXBYTES / 4; i++)
		((volatile uint32_t *)PTR(KSEG1(FB_PHYS)))[i] = i * 2654435761u;
	fb_scan(1);
	t0 = MFC0(9);
	for (i = 0; i < 4; i++)
		n = scan_cached(FB_MAXH, 0);
	c[0] = (MFC0(9) - t0) / 4;
	t0 = MFC0(9);
	for (i = 0; i < 4; i++)
		n += scan_uncached(FB_MAXH, 0);
	c[1] = (MFC0(9) - t0) / 4;
	t0 = MFC0(9);
	n += scan_cached(FB_MAXH, ~0ull);
	c[2] = MFC0(9) - t0;
	/* texture upload only: whole frame per format, then 4 tiles */
	c[3] = bench_tex(FB_W, 8);
	c16 = bench_tex(FB_W, 16);
	w8 = bench_tex(FB_W704, 8);
	w16 = bench_tex(FB_W704, 16);
	for (i = 0; i < TROWS; i++)
		dirty[i] = i == 7 ? 0x0c : i == 8 ? 0x0c : 0;
	fb_h = FB_MAXH;
	t0 = MFC0(9);
	build_partial();
	c[4] = MFC0(9) - t0;
	c2 = (volatile uint64_t *)PTR(KSEG1(CH_PHYS));
	/* the NEXT tag at the end points to the tail: end the bench chain there instead */
	for (i = 0; i < CH_MAXQW; i++)
		if ((c2[i * 2] >> 28 & 7) == TAG_NEXT) {
			c2[i * 2] = dmatag(TAG_END, 0, 0);
			break;
		}
	t0 = MFC0(9);
	dma_start(CH_PHYS);
	dma_wait();
	c[5] = MFC0(9) - t0;
	fb_h = sh;
	build_chain();
	sh_valid = 0;
	fw_diag("fb bench (cycles at 294.912 MHz): compare 640x480 kseg0+DHIN %u (%u us), kseg1 %u (%u us), "
		"compare+copy all %u (%u us); DMA whole texture %u (%u us), 16 bpp %u (%u us), 4 tiles: chain %u + DMA %u; %u\r\n",
		c[0], c[0] / 295, c[1], c[1] / 295, c[2], c[2] / 295, c[3], c[3] / 295, c16, c16 / 295, c[4], c[5], n);
	fw_diag("fb bench: DMA whole texture 704x480: 8 bpp %u (%u us), 16 bpp %u (%u us)\r\n", w8, w8 / 295, w16, w16 / 295);
}

/* CSM1 layout of a 256-entry CLUT: entries 8-15 and 16-23 of each 32 are swapped */
void ntdev_fbclut(uint32_t first, uint32_t count, const uint32_t *rgb)
{
	uint32_t i;
	for (i = 0; i < count && first + i < 256; i++) {
		uint32_t n = first + i, j = (n & ~0x18u) | ((n & 0x08u) << 1) | ((n & 0x10u) >> 1);
		uint32_t c = rgb[i];
		clut_u[j] = (c & 0x00ffffffu) | 0x80000000u;
	}
}

/* ---------------------------------------------------------------------------------------------
 * Text recognition of the shadow frame buffer for "{text}" gates and the screen log ("SCR| "
 * lines on SIO). Cells: 8 x font height pixels from (0,0), as setupdd draws them
 * (FrameBufferDisplayString [seen SETUPDD.SYS 0x3d4f0-0x3d544]). Glyphs from \mips\vgaoem.fon. */

#define OCR_MAXH 16
#define OCR_COLS (FB_W / 8)
#define OCR_H 480 /* text-mode setup rows (448 or 480) */
#define OCR_MAXROWS (OCR_H / 8)
#define GHASH 1024
static uint8_t glyph[256][OCR_MAXH];
static uint16_t ghash[GHASH]; /* char + 1, 0 = empty */
static uint32_t font_h, ocr_rows, ocr_opt; /* PS2OCR: 2 = only while scripted keys are left */
static char screen[OCR_MAXROWS][OCR_COLS + 1];
static uint8_t cellbg[OCR_MAXROWS][OCR_COLS]; /* background pixel value of each cell */
static uint32_t scr_hash, scr_last_hash, scr_stable, scr_printed_hash, ocr_t;

static uint32_t hash_rows(const uint8_t *r)
{
	uint32_t h = 2166136261u, i;
	for (i = 0; i < font_h; i++)
		h = (h ^ r[i]) * 16777619u;
	return h;
}

static void ghash_add(uint32_t c)
{
	uint32_t h = hash_rows(glyph[c]) & (GHASH - 1), n;
	for (n = 0; n < GHASH; n++, h = (h + 1) & (GHASH - 1)) {
		if (!ghash[h]) {
			ghash[h] = (uint16_t)(c + 1);
			return;
		}
		if (!memcmp(glyph[ghash[h] - 1], glyph[c], font_h))
			return; /* first char with this shape wins */
	}
}

static int ghash_find(const uint8_t *r)
{
	uint32_t h = hash_rows(r) & (GHASH - 1), n;
	for (n = 0; n < GHASH && ghash[h]; n++, h = (h + 1) & (GHASH - 1))
		if (!memcmp(glyph[ghash[h] - 1], r, font_h))
			return ghash[h] - 1;
	return -1;
}

static uint32_t le16(const uint8_t *p) { return p[0] | p[1] << 8; }

/* Windows 2.0/3.0 FNT resource inside the FON file: 8-pixel wide glyphs only */
void ocr_init(void)
{
	static uint8_t fon[8192];
	uint32_t fid, got = 0, off, c;
	/* one scan holds interrupts off for longer than a clock period (3.37 M cycles in PCSX2):
	   default on in PCSX2 (PRId 2e20, test runs), off on the console; PS2OCR=0/1 sets it */
	ocr_opt = fw_opt_u("PS2OCR", (MFC0(15) & 0xffffu) == 0x2e20u);
	if (!ocr_opt) {
		sio_puts("ARC: ocr: off (PS2OCR=1 turns it on)\n");
		return;
	}
	if (dev_open("scsi(0)cdrom(1)fdisk(0)\\mips\\vgaoem.fon", 0, &fid))
		return;
	dev_read(fid, fon, sizeof(fon), &got);
	dev_close(fid);
	for (off = 0; off + 0x76 + 4 * 256 < got; off++) {
		uint32_t ver = le16(fon + off), w = le16(fon + off + 0x56), h = le16(fon + off + 0x58);
		uint32_t first = fon[off + 0x5f], last = fon[off + 0x60], ent = ver == 0x300 ? 6 : 4;
		if ((ver != 0x200 && ver != 0x300) || w != 8 || h < 8 || h > OCR_MAXH || last < first)
			continue;
		if (off + 0x76 + ent * (last - first + 2) > got || (ver == 0x300 && off + 0x94 > got))
			continue;
		if (ver == 0x300)
			continue; /* 3.0 layout not used by vgaoem.fon */
		for (c = first; c <= last; c++) {
			uint32_t go = off + le16(fon + off + 0x76 + 4 * (c - first) + 2);
			if (le16(fon + off + 0x76 + 4 * (c - first)) != 8 || go + h > got)
				break;
			memcpy(glyph[c], fon + go, h);
		}
		if (c <= last)
			continue;
		font_h = h;
		ocr_rows = OCR_H / h;
		for (c = 0; c < 256; c++)
			if (c == ' ' || (c >= first && c <= last && c != 0xdb))
				ghash_add(c);
		sio_printf("ARC: ocr: vgaoem.fon 8x%u glyphs %u-%u, %u rows\n", h, first, last, ocr_rows);
		return;
	}
	sio_puts("ARC: ocr: no usable font in vgaoem.fon\n");
}

void ocr_reset(void)
{
	scr_hash = scr_last_hash = scr_stable = scr_printed_hash = 0;
	ocr_t = MFC0(9) - 0x40000000u;
}

/* one cell: two pixel values at most; returns the char or '?', *bg = background value */
static char ocr_cell(const volatile uint8_t *p, uint8_t *bg)
{
	uint8_t m[OCR_MAXH], v0 = p[0], v1 = v0;
	uint32_t y, x;
	int two = 0, c;
	for (y = 0; y < font_h; y++, p += FB_W) {
		uint64_t row = *(const volatile uint64_t *)p;
		uint32_t bits = 0;
		for (x = 0; x < 8; x++) {
			uint8_t v = (uint8_t)(row >> (8 * x));
			if (v != v0) {
				if (!two) {
					two = 1;
					v1 = v;
				} else if (v != v1)
					return '?';
				bits |= 0x80u >> x;
			}
		}
		m[y] = (uint8_t)bits;
	}
	*bg = v0;
	if (!two)
		return ' ';
	c = ghash_find(m);
	if (c < 0) {
		for (y = 0; y < font_h; y++)
			m[y] = (uint8_t)~m[y];
		c = ghash_find(m);
		*bg = v1;
	}
	if (c < 0)
		return '?';
	return c < 0x20 || c > 0x7e ? (c == 0xcd || c == 0xc4 ? '-' : c == 0xba || c == 0xb3 ? '|' : '+') : (char)c;
}

static void ocr_scan(void)
{
	uint32_t r, c, h = 2166136261u;
	const volatile uint8_t *fb = PTR(KSEG1(FB_PHYS));
	ocr_rows = (fb_h < OCR_H ? fb_h : OCR_H) / font_h;
	for (r = 0; r < ocr_rows; r++) {
		for (c = 0; c < OCR_COLS; c++) {
			char ch = ocr_cell(fb + r * font_h * FB_W + c * 8, &cellbg[r][c]);
			screen[r][c] = ch;
			h = (h ^ (uint8_t)ch ^ ((uint32_t)cellbg[r][c] << 8)) * 16777619u;
		}
		screen[r][OCR_COLS] = 0;
	}
	scr_hash = h;
}

/* text rows; cells with another background than the row's first cell (highlight) in [ ] */
static void ocr_print(void)
{
	uint32_t r, n, c, k;
	sio_puts("SCR| ---- screen ----\n");
	for (r = 0; r < ocr_rows; r++) {
		char line[3 * OCR_COLS + 8];
		uint8_t base = cellbg[r][0];
		int hi = 0;
		for (n = OCR_COLS; n && screen[r][n - 1] == ' ' && cellbg[r][n - 1] == base; n--)
			;
		if (!n)
			continue;
		memcpy(line, "SCR| ", 5);
		k = 5;
		for (c = 0; c < n; c++) {
			int h = cellbg[r][c] != base;
			if (h != hi)
				line[k++] = h ? '[' : ']';
			hi = h;
			line[k++] = screen[r][c];
		}
		if (hi)
			line[k++] = ']';
		line[k++] = '\n';
		line[k] = 0;
		sio_puts(line);
	}
}

/* rescans at most every 250 ms; prints a screen once it is the same in two scans. A screen
   that does not change for 20 s after the end of the script, or for 60 s while the script
   waits, gives one "ARC: STOP:" line (end marker for the test runs). */
void ocr_poll(void)
{
	static uint32_t stopped;
	if (!fb_on || !font_h || fb_bpp != 8 || fb_w != FB_W || (ocr_opt == 2 && cons_script_done()))
		return;
	if (MFC0(9) - ocr_t < 73728000u)
		return;
	{
		static uint32_t timed;
		uint32_t t0 = MFC0(9);
		ocr_scan();
		ocr_t = MFC0(9);
		if (!timed) {
			timed = 1;
			sio_printf("ARC: ocr: one screen scan %u cycles (interrupts off)\n", ocr_t - t0);
		}
	}
	if (scr_hash == scr_last_hash) {
		if (++scr_stable == 1 && scr_hash != scr_printed_hash) {
			ocr_print();
			scr_printed_hash = scr_hash;
			stopped = 0;
		}
		if (!stopped && scr_stable >= (cons_script_done() ? 80u : 240u)) {
			stopped = 1;
			sio_printf("ARC: STOP: screen unchanged for %u s, script %s\n", scr_stable / 4,
				   cons_script_done() ? "done" : "waiting");
		}
	} else {
		scr_stable = 0;
	}
	scr_last_hash = scr_hash;
}

/* "{text}" gate in the frame buffer mode: text on the last scanned screen (one row) */
int ocr_find(const char *s, uint32_t n)
{
	uint32_t r, c;
	if (!fb_on || !font_h || !scr_stable || fb_bpp != 8 || fb_w != FB_W)
		return 0;
	for (r = 0; r < ocr_rows; r++)
		for (c = 0; c + n <= OCR_COLS; c++)
			if (!memcmp(&screen[r][c], s, n))
				return 1;
	return 0;
}

/* ---------------------------------------------------------------------------------------------*/

/* uploads off, then GS memory pages 0-509 black: one 640x1632 PSMCT32 sprite at FBP 0, no Z
   write (the next program finds no picture of ours) */
void ntdev_gs_black(void)
{
	volatile uint64_t *p = (volatile uint64_t *)PTR(KSEG1(PHYS(dyn_mem)));
	uint32_t n = 1;
	fb_on = 0;
	ptr_on = 0;
	dma_wait();
#define BQ(lo, hi) (p[n * 2] = (lo), p[n * 2 + 1] = (hi), n++)
	BQ((uint64_t)FBW_64 << 16, 0x4c);                         /* FRAME_1: FBP 0, PSMCT32 */
	BQ(1ull << 32, 0x4e);                                     /* ZBUF_1: ZMSK */
	BQ((uint64_t)(FB_W - 1) << 16 | (uint64_t)(1632 - 1) << 48, 0x40); /* SCISSOR_1 */
	BQ(0, G_XYOFFSET_1);
	BQ(0x30000, G_TEST_1);
	BQ(0, 0x4a);                                              /* FBA_1 */
	BQ(0, 0x45);                                              /* DTHE */
	BQ(0, 0x22);                                              /* SCANMSK */
	BQ(1, 0x1a);                                              /* PRMODECONT */
	BQ(6, G_PRIM);
	BQ(0x80000000ull | (0x3f800000ull << 32), G_RGBAQ);
	BQ(xy(0, 0), G_XYZ2);
	BQ(xy(FB_W, 1632), G_XYZ2);
#undef BQ
	p[0] = giftag(n - 1, 1, 0, 1);
	p[1] = 0xe;
	SYNCL();
	wr32(D_CTRL, rd32(D_CTRL) | 1);
	wr32(D2_QWC, n);
	wr32(D2_MADR, PHYS(dyn_mem));
	wr32(D2_CHCR, 0x101);
	dma_wait();
}

void ntdev_quiesce(void)
{
	uint32_t st;
	ntdev_gs_black();
	wr32(KSEG1(0x1000f010), rd32(KSEG1(0x1000f010))); /* INTC_MASK: toggle the set bits off */
	wr32(KSEG1(0x1000f000), rd32(KSEG1(0x1000f000))); /* INTC_STAT: clear */
	st = rd32(KSEG1(0x1000e010));                      /* D_STAT: masks off, keep SIF status */
	wr32(KSEG1(0x1000e010), st & 0x03ff0000u);
	wr32(KSEG1(0x10000010), 0xc00);                    /* T0_MODE: stop, clear EQUF/OVFF */
	wr32(KSEG1(0x10000810), 0xc00);                    /* T1_MODE */
}

void ntdev_init(void)
{
	static const char *const paths[NUNITS] = {"scsi(0)disk(0)rdisk(0)", "scsi(0)cdrom(1)fdisk(0)",
						  0, "scsi(0)cdrom(3)fdisk(0)",
						  "scsi(0)disk(4)fdisk(0)"};
	uint32_t i;
	for (i = 0; i < NUNITS; i++) {
		struct cfgnode *n = paths[i] ? cfg_walk(paths[i], 0) : 0;
		units[i] = n ? n->dev : 0;
	}
	char v[16];
	fb_h = 448;
	fb_w = FB_W;
	fb_bpp = 8;
	fb_hold = 0;
	fb_filter = fw_opt_u("PS2FBFILTER", 1);
	fb_range = fw_opt_u("PS2FB16RANGE", 1);
	up_tiles_opt = fw_opt("VIDEO_UPLOAD", v, sizeof(v)) && !strcmp(v, "tiles");
	up_vsync = fw_opt_u("VIDEO_VSYNC", 1);
	i = fw_opt_u("VIDEO_RATE", 60);
	up_div = i >= 60 ? 1 : i >= 30 ? 2 : i >= 20 ? 3 : 4;
	vb_int = up_div;
	up_uncached = fw_opt_u("PS2FBSCAN", 0);
	hwptr = fw_opt_u("VIDEO_HWPOINTER", 0);
	ptr_on = 0;
	build_chain();
	sio_printf("ARC: fb: upload %s, %s, at most %u per second%s; modes 640x448/480, 704x480 at 8 and 16 bpp\n",
		   up_tiles_opt ? "tiles (64x16, shadow compare; 640 wide 8 bpp only)" : "full", up_vsync ? "on vblank" : "on the clock tick",
		   60 / up_div, up_uncached ? ", scan through kseg1" : "");
	ocr_init();
	for (i = 0; i < NUNITS; i++)
		if (units[i])
			sio_printf("ARC: ntdev: unit %u %s, %u sectors of %u%s\n", i, units[i]->name,
				   (uint32_t)units[i]->nsectors, units[i]->sector_size,
				   units[i]->type == PS2NT_BLK_CDROM ? ", CD-ROM" : "");
	sio_printf("ARC: ntdev: frame buffer %08x+%x\n", FB_PHYS, FB_RESERVE);
}
