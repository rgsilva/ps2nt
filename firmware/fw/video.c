/* Video output in the firmware (../README.md "Video output modes"): the mode and the picture
 * geometry come from the launcher (bootinfo); the firmware writes only the GS DISPLAY, DISPFB,
 * PMODE and BGCOLOR registers. Calibration screen and scan benchmark of the diagnostics build. */
#include "fw.h"
#include "sif.h"
#include "../common/gscons.h"
#include "../common/gsvideo.h"

#define GS_PRIV 0xb2000000u
#define MFC0(r) ({ uint32_t v_; __asm__ volatile("mfc0 %0, $" #r : "=r"(v_)); v_; })

static struct gsvideo vid;
static struct gsvgeo geo;
static int loaded;

static void load(void)
{
	if (loaded)
		return;
	vid.mode = fw_bi.video < GSV_COUNT ? fw_bi.video : GSV_480I;
	vid.x = fw_bi.vx;
	vid.y = fw_bi.vy;
	vid.w = fw_bi.vw;
	vid.h = fw_bi.vh;
	gsvideo_geometry(&vid, &geo);
	loaded = 1;
}

const struct gsvgeo *video_geo(void)
{
	load();
	return &geo;
}

uint32_t video_mode(void)
{
	load();
	return vid.mode;
}

int video_width(uint32_t w)
{
	uint32_t old;
	load();
	old = geo.buf_w;
	vid.desk_w = w;
	gsvideo_geometry(&vid, &geo);
	return geo.buf_w != old;
}

/* cons_init: registers and the console layout of the mode */
void video_apply(struct gscons_env *e)
{
	load();
	gsvideo_apply(GS_PRIV, &geo);
	e->fb_h = geo.buf_h;
	e->top = geo.con_top;
	e->fbw = geo.fbw;
	e->psm = geo.psm;
	e->left = geo.con_left;
	e->zbp = geo.gsm_z;
}

/* desktop rows the driver should prefer: VIDEO_DESKTOP, else 448 for 448p and 480 for 480i/480p */
uint32_t video_desktop_rows(void)
{
	load();
	if (fw_bi.vdesk == 448 || fw_bi.vdesk == 480)
		return fw_bi.vdesk;
	return vid.mode == GSV_448P ? 448 : 480;
}

void video_report(void)
{
	static const char *const how[] = {"", ", confirmed", ", NOT confirmed: fallback", ", button held: forced",
					  ", VIDEO= unknown"};
	uint32_t f = fw_bi.vflags, k = f & 1 ? 1 : f & 2 ? 2 : f & 4 ? 3 : f & 8 ? 4 : 0;
	load();
	fw_diag("video: %s (PS2NT.CFG asks %s%s), frame buffer %ux%u, picture %ux%u at %u,%u, offset %d,%d\r\n",
		gsvideo_name(vid.mode), gsvideo_name(fw_bi.vwant), how[k], geo.buf_w, geo.buf_h, geo.pic_w, geo.pic_h,
		geo.pic_x, geo.pic_y, geo.x, geo.y);
	sio_printf("ARC: video: DISPLAY %08x%08x (dx %u dy %u magh %u dw %u dh %u) DISPFB %08x PMODE %04x, desktop %u rows\n",
		   (uint32_t)(geo.display >> 32), (uint32_t)geo.display, geo.dx, geo.dy, geo.magh, geo.dw, geo.dh,
		   (uint32_t)geo.dispfb, (uint32_t)geo.pmode, video_desktop_rows());
	sio_printf("ARC: video: GS pages: display 0-%u (%s %ux%u), Z %u, texture %u-%u, CLUT %u, overlay %u-%u, "
		   "pointer %u; %u of 512 used\n", geo.gsm_z - 1, geo.psm ? "PSMCT16" : "PSMCT32", geo.buf_w, geo.buf_h,
		   geo.gsm_z, geo.gsm_tex, geo.gsm_clut - 1, geo.gsm_clut, geo.gsm_ovl, geo.gsm_ptr - 1, geo.gsm_ptr,
		   geo.gsm_end);
}

/* ---- calibration screen (diagnostics build) ---- */

static void cal_text(int row, int col, const char *s)
{
	char b[16];
	snprintf_(b, sizeof(b), "\x9b%d;%dH", row, col);
	cons_write(b, (uint32_t)strlen(b));
	cons_write(s, (uint32_t)strlen(s));
}

/* white frame, grey inner line and four corner squares (red, green, blue, yellow) */
static void cal_frame(int x0, int y0, int x1, int y1)
{
	gscons_fill(x0, y0, x1, y0 + 2, 0xffffff);
	gscons_fill(x0, y1 - 2, x1, y1, 0xffffff);
	gscons_fill(x0, y0, x0 + 2, y1, 0xffffff);
	gscons_fill(x1 - 2, y0, x1, y1, 0xffffff);
	gscons_fill(x0 + 8, y0 + 8, x1 - 8, y0 + 9, 0x808080);
	gscons_fill(x0 + 8, y1 - 9, x1 - 8, y1 - 8, 0x808080);
	gscons_fill(x0 + 8, y0 + 8, x0 + 9, y1 - 8, 0x808080);
	gscons_fill(x1 - 9, y0 + 8, x1 - 8, y1 - 8, 0x808080);
	gscons_fill(x0, y0, x0 + 24, y0 + 24, 0xff0000);
	gscons_fill(x1 - 24, y0, x1, y0 + 24, 0x00ff00);
	gscons_fill(x0, y1 - 24, x0 + 24, y1, 0x0000ff);
	gscons_fill(x1 - 24, y1 - 24, x1, y1, 0xffff00);
}

static void cal_draw(void)
{
	char l[96];
	int x0, y0, x1, y1, wide = vid.mode == GSV_720P;
	gsvideo_geometry(&vid, &geo);
	cons_init();
	x0 = (int)geo.pic_x;
	y0 = (int)geo.pic_y;
	x1 = x0 + (int)geo.pic_w;
	y1 = y0 + (int)geo.pic_h;
	if (wide) {
		/* 720p: frame at the edges of the whole 1280x720 picture, cyan line around the NT picture area */
		cal_frame(0, 0, (int)geo.buf_w, (int)geo.buf_h);
		gscons_fill(x0 - 2, y0 - 2, x1 + 2, y0, 0x00ffff);
		gscons_fill(x0 - 2, y1, x1 + 2, y1 + 2, 0x00ffff);
		gscons_fill(x0 - 2, y0, x0, y1, 0x00ffff);
		gscons_fill(x1, y0, x1 + 2, y1, 0x00ffff);
	} else {
		cal_frame(x0, y0, x1, y1);
	}
	cal_text(4, 6, "\x9b" "1mps2nt video calibration\x9b" "0m");
	cal_text(6, 6, wide ? "Make the white frame and the four corner squares visible." :
			      "Make the white frame and the four corner squares just visible.");
	cal_text(7, 6, "Then copy these lines into PS2NT.CFG:");
	snprintf_(l, sizeof(l), "\x9b" "1;33mVIDEO=%s", gsvideo_name(vid.mode));
	cal_text(9, 10, l);
	snprintf_(l, sizeof(l), "VIDEO_X=%d  ", geo.x);
	cal_text(10, 10, l);
	snprintf_(l, sizeof(l), "VIDEO_Y=%d  ", geo.y);
	cal_text(11, 10, l);
	snprintf_(l, sizeof(l), "VIDEO_W=%u  ", geo.pic_w);
	cal_text(12, 10, l);
	snprintf_(l, sizeof(l), "VIDEO_H=%u  \x9b" "0m", geo.pic_h);
	cal_text(13, 10, l);
	cal_text(15, 6, "Gamepad: d-pad moves, L1/R1 width, L2/R2 height,");
	cal_text(16, 6, "         triangle = start values, START = done.");
	cal_text(17, 6, "Keyboard: arrows move, Home/End width, PgUp/PgDn height,");
	cal_text(18, 6, "          R = start values, Enter = done.");
	if (vid.mode == GSV_480P || vid.mode == GSV_448P) {
		snprintf_(l, sizeof(l), "Square / W key: desktop width. Now: \x9b" "1;36m%u by 480\x9b" "0m", geo.buf_w);
		cal_text(19, 6, l);
	}
	cal_text(20, 6, "X/Y move the whole picture. W/H scale the NT desktop.");
	cal_text(21, 6, wide ? "Cyan line: NT desktop area (640x480 = 1:1). Text: 640 wide." :
			       "The text console stays 640 wide.");
}

/* one step: 1 = changed, 2 = done */
static int cal_step(uint32_t what, int interlace)
{
	int dy = interlace ? 2 : 1;
	unsigned int sw = geo.buf_w > 704 ? 16 : 8, sh = geo.buf_w > 704 ? 12 : 2; /* 720p: 4:3 steps */
	switch (what) {
	case 1: vid.y -= dy; break;
	case 2: vid.y += dy; break;
	case 3: vid.x -= 1; break;
	case 4: vid.x += 1; break;
	case 5:
	case 6:
		vid.w = what == 6 ? geo.pic_w + sw : geo.pic_w > 320 + sw ? geo.pic_w - sw : 320;
		if (vid.w > geo.buf_w)
			vid.w = geo.buf_w;
		if (vid.w == 640 && geo.buf_w == 704) /* 640 = full width (gsvideo_geometry) */
			vid.w = what == 6 ? 648 : 632;
		break;
	case 7: vid.h = geo.pic_h > 240 + sh ? geo.pic_h - sh : 240; break;
	case 8: vid.h = geo.pic_h + sh; break;
	case 9: vid.x = fw_bi.vx; vid.y = fw_bi.vy; vid.w = fw_bi.vw; vid.h = fw_bi.vh; break;
	case 10: return 2;
	case 11:
		if (vid.mode != GSV_480P && vid.mode != GSV_448P)
			return 0;
		vid.desk_w = vid.desk_w == 704 ? 640 : 704;
		break;
	default: return 0;
	}
	return 1;
}

/* d-pad up/down/left/right, L1/R1, L2/R2, triangle, START, square -> step codes */
static uint32_t pad_what(uint32_t b)
{
	if (b & 0x0010u) return 1;
	if (b & 0x0040u) return 2;
	if (b & 0x0080u) return 3;
	if (b & 0x0020u) return 4;
	if (b & 0x0400u) return 5;
	if (b & 0x0800u) return 6;
	if (b & 0x0100u) return 7;
	if (b & 0x0200u) return 8;
	if (b & 0x1000u) return 9;
	if (b & 0x0008u) return 10;
	if (b & 0x8000u) return 11;
	return 0;
}

void video_calibrate(uint32_t secs)
{
	uint32_t held = 0, t_rep = 0, e0 = 0, i;
	uint64_t t_act = fw_now64();
	int interlace = vid.mode == GSV_480I, r;
	load();
	if (vid.mode == GSV_480P || vid.mode == GSV_448P)
		vid.desk_w = 704;
	cal_draw();
	while (fw_ms_since(t_act) < secs * 1000u) {
		uint32_t b = pad_buttons(), w = pad_what(b), now = read_count(), what = 0;
		int k = br_kbd_byte();
		if (w && w != held) {
			what = w;
			t_rep = now + 400u * 294912u;
		} else if (w && w <= 8 && (int32_t)(now - t_rep) >= 0) {
			what = w;
			t_rep = now + 80u * 294912u;
		}
		held = w;
		if (k >= 0) {
			if (k == 0xe0) {
				e0 = 1;
				continue;
			}
			if (!(k & 0x80)) {
				static const uint8_t ext[] = {0x48, 0x50, 0x4b, 0x4d, 0x47, 0x4f, 0x51, 0x49};
				if (e0) {
					for (i = 0; i < sizeof(ext); i++)
						if (k == ext[i])
							what = i + 1;
				} else if (k == 0x13)
					what = 9;
				else if (k == 0x11)
					what = 11;
				else if (k == 0x1c || k == 0x01)
					what = 10;
			}
			e0 = 0;
		}
		if (!what)
			continue;
		t_act = fw_now64();
		r = cal_step(what, interlace);
		if (r == 2)
			break;
		cal_draw();
	}
	i = geo.pic_w;
	video_width(640);
	cons_init();
	fw_diag("video calibration: VIDEO=%s VIDEO_X=%d VIDEO_Y=%d VIDEO_W=%u VIDEO_H=%u\r\n", gsvideo_name(vid.mode),
		geo.x, geo.y, i, geo.pic_h);
}
