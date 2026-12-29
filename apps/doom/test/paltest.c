/* Palette-change test for the 8 bpp DIB path of doomnt.c (DOOM's pickup/damage flashes).
   Shows a 16x16 grid of all 256 indices (320x200, 2x full screen like DOOM) under DOOM's
   PLAYPAL palettes (doom1.wad in the current folder). Each key press runs a DOOM-like flash
   (palette changes every 3 tics with a frame every tic) and then holds the next target palette.
   After each settle it reads the screen back with GetPixel (GDI's view of the pixels) and logs the
   blocks whose colour is not the palette entry to paltest.log.
   paltest [-m old|fixed] [-noredraw]: old = doomnt.c's method before the fix; fixed = ntpal.h;
   -noredraw: no new frame after the last palette change of a step (pixels drawn with the previous
   palette stay). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

COLORREF GetPixel(HDC, int, int);

#include "../../common/ntpal.h"

#define W 320
#define H 200

static HWND hwnd;
static HDC hdc;
static HPALETTE hpal;
static struct {
	BITMAPINFOHEADER h;
	WORD idx[256];
} bmi;
static PALETTEENTRY pal[256];
static unsigned char playpal[14][768];
static unsigned char img[W * H];
static unsigned char sysimg[W * H];
static int dst_x, dst_y, dst_w = W * 2, dst_h = H * 2;
static int ident, noredraw;
static volatile int keys;
static FILE *lg;

static void logf_(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vfprintf(lg, fmt, ap);
	va_end(ap);
	fflush(lg);
}

static int load_playpal(void)
{
	FILE *f = fopen("doom1.wad", "rb");
	int n, ofs, i;
	struct { int pos, size; char name[8]; } d;

	if (!f)
		return 0;
	fseek(f, 4, SEEK_SET);
	fread(&n, 4, 1, f);
	fread(&ofs, 4, 1, f);
	for (i = 0; i < n; i++) {
		fseek(f, ofs + 16 * i, SEEK_SET);
		fread(&d, 16, 1, f);
		if (!strncmp(d.name, "PLAYPAL", 8)) {
			fseek(f, d.pos, SEEK_SET);
			fread(playpal, 768, 14, f);
			fclose(f);
			return 1;
		}
	}
	fclose(f);
	return 0;
}

static void blit(void)
{
	const unsigned char *src = img;
	int i;

	if (ident) {
		for (i = 0; i < W * H; i++)
			sysimg[i] = ntpal_remap[img[i]];
		src = sysimg;
	}
	StretchDIBits(hdc, dst_x, dst_y, dst_w, dst_h, 0, 0, W, H, src, (BITMAPINFO *)&bmi, DIB_PAL_COLORS,
		      SRCCOPY);
	GdiFlush();
}

/* before the fix (doomnt.c of games-doom): own colours in the logical palette, GDI maps */
static void setpal_old(const unsigned char *p)
{
	int i, black = 0, white = 0;

	for (i = 0; i < 256; i++, p += 3) {
		pal[i].peRed = p[0];
		pal[i].peGreen = p[1];
		pal[i].peBlue = p[2];
		pal[i].peFlags = PC_NOCOLLAPSE;
		if (!black && (p[0] | p[1] | p[2]) == 0) {
			pal[i].peFlags = 0;
			black = 1;
		} else if (!white && (p[0] & p[1] & p[2]) == 255) {
			pal[i].peFlags = 0;
			white = 1;
		}
	}
	SetPaletteEntries(hpal, 0, 256, pal);
	UnrealizeObject(hpal);
	SelectPalette(hdc, hpal, FALSE);
	RealizePalette(hdc);
}

static void setpal(int n)
{
	if (ident)
		ntpal_set(playpal[n]);
	else
		setpal_old(playpal[n]);
}

static void draw_grid(void)
{
	int x, y;

	for (y = 0; y < H; y++)
		for (x = 0; x < W; x++)
			img[y * W + x] = y < 192 ? (unsigned char)((y / 12) * 16 + x / 20) : (unsigned char)(x & 255);
}

static int check(int n, const char *what)
{
	int i, bad = 0;
	const unsigned char *p = playpal[n];

	for (i = 0; i < 256; i++) {
		int x = dst_x + ((i % 16) * 20 + 10) * 2, y = dst_y + ((i / 16) * 12 + 6) * 2;
		COLORREF c = GetPixel(hdc, x - dst_x, y - dst_y);
		int r = c & 0xff, g = (c >> 8) & 0xff, b = (c >> 16) & 0xff;

		if (r != p[i * 3] || g != p[i * 3 + 1] || b != p[i * 3 + 2]) {
			if (bad < 12)
				logf_("  %s pal %d: index %d shows %d,%d,%d, want %d,%d,%d\n", what, n, i, r, g, b,
				      p[i * 3], p[i * 3 + 1], p[i * 3 + 2]);
			bad++;
		}
	}
	logf_("%s pal %d: %d of 256 blocks wrong (GDI GetPixel)%s\n", what, n, bad, ident ? "" : "");
	if (ident)
		logf_("  system palette != ours after realize: %u entries so far\n", ntpal_mismatch);
	return bad;
}

static LRESULT wndproc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
	PAINTSTRUCT ps;

	switch (m) {
	case WM_KEYDOWN:
		if (wp == VK_ESCAPE)
			keys = -100;
		else
			keys++;
		return 0;
	case WM_SETCURSOR:
		SetCursor(NULL);
		return TRUE;
	case WM_ERASEBKGND:
		return 1;
	case WM_PAINT:
		BeginPaint(w, &ps);
		blit();
		EndPaint(w, &ps);
		return 0;
	}
	return DefWindowProcA(w, m, wp, lp);
}

static void pump(void)
{
	MSG msg;

	while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
		TranslateMessage(&msg);
		DispatchMessageA(&msg);
	}
}

/* frames for ms milliseconds, one per tic (28 ms) */
static void frames(int ms)
{
	DWORD t = GetTickCount();

	while ((int)(GetTickCount() - t) < ms) {
		blit();
		pump();
		Sleep(28);
	}
}

int main(int argc, char **argv)
{
	static const int target[] = {9, 10, 11, 12, 0, 1, 4, 13, 0, 10, 0, 2, 0};
	static const int flash[] = {9, 10, 11, 12, 11, 10, 9, 0, 2, 3, 4, 3, 2, 1, 0, 13, 0};
	WNDCLASSA wc;
	LOGPALETTE *lp;
	int i, step = 0, cur = 0, bad = 0, sw, sh;

	lg = fopen("paltest.log", "w");
	for (i = 1; i < argc; i++)
		if (!strcmp(argv[i], "-m") && i + 1 < argc)
			ident = !strcmp(argv[++i], "fixed");
		else if (!strcmp(argv[i], "-noredraw"))
			noredraw = 1;
	if (!load_playpal()) {
		logf_("no doom1.wad\n");
		return 1;
	}
	logf_("paltest: method %s%s\n", ident ? "fixed" : "old", noredraw ? ", no redraw after a change" : "");
	memset(&wc, 0, sizeof(wc));
	wc.lpfnWndProc = wndproc;
	wc.hInstance = GetModuleHandleA(NULL);
	wc.style = CS_OWNDC;
	wc.lpszClassName = "paltest";
	RegisterClassA(&wc);
	sw = GetSystemMetrics(SM_CXSCREEN);
	sh = GetSystemMetrics(SM_CYSCREEN);
	dst_x = (sw - dst_w) / 2;
	dst_y = (sh - dst_h) / 2;
	hwnd = CreateWindowExA(WS_EX_TOPMOST, "paltest", "paltest", WS_POPUP, dst_x, dst_y, dst_w, dst_h, NULL,
			       NULL, wc.hInstance, NULL);
	dst_x = dst_y = 0;
	hdc = GetDC(hwnd);
	memset(&bmi, 0, sizeof(bmi));
	bmi.h.biSize = sizeof(bmi.h);
	bmi.h.biWidth = W;
	bmi.h.biHeight = -H;
	bmi.h.biPlanes = 1;
	bmi.h.biBitCount = 8;
	bmi.h.biCompression = BI_RGB;
	bmi.h.biClrUsed = 256;
	for (i = 0; i < 256; i++)
		bmi.idx[i] = (WORD)i;
	if (ident) {
		ntpal_init(hdc);
		hpal = ntpal_hpal;
	} else {
		lp = malloc(sizeof(LOGPALETTE) + 255 * sizeof(PALETTEENTRY));
		lp->palVersion = 0x300;
		lp->palNumEntries = 256;
		memset(lp->palPalEntry, 0, 256 * sizeof(PALETTEENTRY));
		hpal = CreatePalette(lp);
		free(lp);
		logf_("SetSystemPaletteUse(NOSTATIC) = %u\n", SetSystemPaletteUse(hdc, SYSPAL_NOSTATIC));
	}
	ShowWindow(hwnd, SW_SHOW);
	SetForegroundWindow(hwnd);
	if (ident)
		ntpal_activate(1);
	draw_grid();
	setpal(0);
	frames(500);
	bad += check(0, "start");
	keys = 0;
	while (keys >= 0) {
		frames(50);
		if (keys <= step)
			continue;
		if (step >= (int)(sizeof(target) / sizeof(target[0])))
			break;
		/* DOOM-like flash: a palette change every 3 tics, a frame every tic */
		for (i = 0; i < (int)(sizeof(flash) / sizeof(flash[0])); i++) {
			setpal(flash[i]);
			frames(3 * 28);
		}
		cur = target[step++];
		setpal(cur);
		if (noredraw)  /* the old picture under the new palette (what a display shows mid-blit) */
			Sleep(600);
		else
			frames(600);
		bad += check(cur, "hold");
		logf_("step %d: holding pal %d\n", step, cur);
	}
	logf_("paltest: %d wrong blocks in total\n", bad);
	if (ident)
		ntpal_restore();
	else
		SetSystemPaletteUse(hdc, SYSPAL_STATIC);
	DestroyWindow(hwnd);
	return bad != 0;
}
