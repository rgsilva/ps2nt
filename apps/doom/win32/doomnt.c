/* Win32 platform layer for doomgeneric on Windows NT 4.0 MIPS: window, palette, blit, keyboard,
   timer, log file. Replaces doomgeneric's i_video.c and the doomgeneric_*.c backends.

   Video: DOOM draws 320x200 8-bit pixels into I_VideoBuffer. The blit remaps them to system
   palette slots (apps/common/ntpal.h: identity palette, fixed DOOM index -> slot mapping) and
   uses StretchDIBits (2x) or SetDIBitsToDevice (1x) with DIB_PAL_COLORS and the identity colour
   table. Full screen uses SYSPAL_NOSTATIC while DOOM is active: the 254 free system entries hold
   every distinct DOOM colour (exact black and white use the two static ones). Palette flashes only
   rewrite the slot colours. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "doomgeneric.h"
#include "doomkeys.h"
#include "doomtype.h"
#include "i_video.h"
#include "m_argv.h"
#include "tables.h"
#include "v_video.h"
#include "z_zone.h"

/* i_video.h globals */
byte *I_VideoBuffer;
boolean screenvisible = true;
boolean screensaver_mode = false;
float mouse_acceleration = 2.0f;
int mouse_threshold = 10;
int usegamma = 0;
int usemouse = 0;

static HINSTANCE inst;
static HWND hwnd;
static HDC hdc;
static byte game_rgb[768];         /* DOOM's colours, gamma applied */
static byte *sysbuf;               /* I_VideoBuffer through ntpal_remap */
static int havepal;
static int scale = 2;              /* 1: 320x200, 2: 640x400 */
static int full_screen = 1;        /* borderless window over the whole screen */
static int stretch;                /* full screen 640x480 (4:3) */
static int nostatic = 1;           /* SYSPAL_NOSTATIC while active (full screen only) */
static int dbl;                    /* -blit double: own 2x copy + SetDIBitsToDevice */
static int noblit;                 /* -blit none: no GDI call (speed tests) */
static int dst_x, dst_y, dst_w, dst_h;
static byte *big;                  /* 640x400 for -blit double */
static int active;
static int quitting;
static int closing;                /* error box: the window goes away for good */
static int stats;
static unsigned stat_t0, stat_frames, stat_blit_ms, stat_pal;

#define KQ 256
static unsigned short keyq[KQ];
static unsigned kq_r, kq_w;
static unsigned char down[256];

void I_Quit(void);

static void log_line(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
	fflush(stdout);
}

static unsigned char vk_to_doom(WPARAM vk)
{
	if (vk >= 'A' && vk <= 'Z')
		return (unsigned char)(vk - 'A' + 'a');
	if (vk >= '0' && vk <= '9')
		return (unsigned char)vk;
	if (vk >= VK_F1 && vk <= VK_F1 + 9)
		return (unsigned char)(KEY_F1 + (vk - VK_F1));
	switch (vk) {
	case VK_LEFT: return KEY_LEFTARROW;
	case VK_RIGHT: return KEY_RIGHTARROW;
	case VK_UP: return KEY_UPARROW;
	case VK_DOWN: return KEY_DOWNARROW;
	case VK_CONTROL: return KEY_FIRE;
	case VK_SPACE: return KEY_USE;
	case VK_MENU: return KEY_RALT;
	case VK_SHIFT: return KEY_RSHIFT;
	case VK_RETURN: return KEY_ENTER;
	case VK_ESCAPE: return KEY_ESCAPE;
	case VK_TAB: return KEY_TAB;
	case VK_BACK: return KEY_BACKSPACE;
	case VK_PAUSE: return KEY_PAUSE;
	case VK_F1 + 10: return KEY_F11;
	case VK_F1 + 11: return KEY_F12;
	case VK_CAPITAL: return KEY_CAPSLOCK;
	case VK_NUMLOCK: return KEY_NUMLOCK;
	case VK_SCROLL: return KEY_SCRLCK;
	case VK_HOME: return KEY_HOME;
	case VK_END: return KEY_END;
	case VK_PRIOR: return KEY_PGUP;
	case VK_NEXT: return KEY_PGDN;
	case VK_INSERT: return KEY_INS;
	case VK_DELETE: return KEY_DEL;
	case VK_OEM_MINUS: case VK_SUBTRACT: return KEY_MINUS;
	case VK_OEM_PLUS: return KEY_EQUALS;
	case VK_ADD: return '+';
	case VK_MULTIPLY: return '*';
	case VK_DIVIDE: return '/';
	case VK_OEM_COMMA: return ',';
	case VK_OEM_PERIOD: return '.';
	case VK_OEM_2: return '/';
	case VK_OEM_1: return ';';
	case VK_OEM_7: return '\'';
	case VK_OEM_4: return '[';
	case VK_OEM_6: return ']';
	case VK_OEM_5: return '\\';
	case VK_OEM_3: return '`';
	}
	return 0;
}

static void key_event(int pressed, WPARAM vk)
{
	unsigned char k = vk_to_doom(vk);

	if (!k || vk > 255)
		return;
	down[vk] = (unsigned char)pressed;
	if (kq_w - kq_r >= KQ)
		return;
	keyq[kq_w++ % KQ] = (unsigned short)(pressed << 8 | k);
}

static void release_all_keys(void)
{
	int i;

	for (i = 0; i < 256; i++)
		if (down[i])
			key_event(0, i);
}

#include "../../common/ntpal.h"
#include "../../common/ntsnd.h"

static void set_syspal(int on)
{
	if (!full_screen || !nostatic || on == ntpal_nostatic)
		return;
	ntpal_activate(on);
	log_line("ntvideo: SetSystemPaletteUse(%s)\n", on ? "NOSTATIC" : "STATIC");
}

/* 2x copy: each pixel twice in a row, each row twice */
static void double_pixels(void)
{
	const uint32_t *in = (const uint32_t *)sysbuf;
	uint32_t *o = (uint32_t *)big;
	int y, x;

	for (y = 0; y < SCREENHEIGHT; y++) {
		uint32_t *row = o;

		for (x = 0; x < SCREENWIDTH / 4; x++) {
			uint32_t p = *in++;
			uint32_t a = p & 0xff, b = (p >> 8) & 0xff, c = (p >> 16) & 0xff, d = p >> 24;

			o[0] = a | a << 8 | b << 16 | b << 24;
			o[1] = c | c << 8 | d << 16 | d << 24;
			o += 2;
		}
		memcpy(o, row, SCREENWIDTH * 2);
		o += SCREENWIDTH / 2;
	}
}

static void blit(void)
{
	if (!hwnd || !I_VideoBuffer || !havepal || noblit)
		return;
	ntpal_copy(sysbuf, I_VideoBuffer, SCREENWIDTH * SCREENHEIGHT);
	if (dbl) {
		double_pixels();
		ntpal_present(big, SCREENWIDTH * 2, SCREENHEIGHT * 2, dst_x, dst_y, dst_w, dst_h);
	} else {
		ntpal_present(sysbuf, SCREENWIDTH, SCREENHEIGHT, dst_x, dst_y, dst_w, dst_h);
	}
}

static LRESULT wndproc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
	PAINTSTRUCT ps;

	switch (m) {
	case WM_KEYDOWN:
	case WM_SYSKEYDOWN:
		if (m == WM_SYSKEYDOWN && wp == VK_F1 + 3)  /* Alt+F4 */
			break;
		key_event(1, wp);
		return 0;
	case WM_KEYUP:
	case WM_SYSKEYUP:
		key_event(0, wp);
		return 0;
	case WM_SYSCHAR:
		return 0;
	case WM_SYSCOMMAND:
		if ((wp & 0xfff0) == SC_KEYMENU)  /* Alt alone: no window menu */
			return 0;
		break;
	case WM_ACTIVATEAPP:
		active = wp != 0;
		ntsnd_active(active);
		if (!active)
			release_all_keys();
		set_syspal(active);
		if (full_screen && !closing)  /* the top-most full screen window steps aside while inactive */
			ShowWindow(w, active ? SW_RESTORE : SW_MINIMIZE);
		if (active)
			InvalidateRect(w, NULL, TRUE);
		return 0;
	case WM_QUERYNEWPALETTE:
		UnrealizeObject(ntpal_hpal);
		ntpal_realize();
		InvalidateRect(w, NULL, FALSE);
		return TRUE;
	case WM_PALETTECHANGED:
		if ((HWND)wp != w) {
			ntpal_realize();
			InvalidateRect(w, NULL, FALSE);
		}
		return 0;
	case WM_SETCURSOR:
		if (full_screen && LOWORD(lp) == 1) {  /* HTCLIENT */
			SetCursor(NULL);
			return TRUE;
		}
		break;
	case WM_ERASEBKGND:
		if (full_screen) {
			RECT r;

			GetClientRect(w, &r);
			PatBlt((HDC)wp, 0, 0, r.right, r.bottom, BLACKNESS);
			return 1;
		}
		break;
	case WM_PAINT:
		BeginPaint(w, &ps);
		blit();
		EndPaint(w, &ps);
		return 0;
	case WM_CLOSE:
		quitting = 1;
		return 0;
	case WM_DESTROY:
		return 0;
	}
	return DefWindowProcA(w, m, wp, lp);
}

static void pump(void)
{
	MSG msg;

	while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
		if (msg.message == WM_QUIT)
			quitting = 1;
		TranslateMessage(&msg);
		DispatchMessageA(&msg);
	}
	ntpal_flush();
	if (quitting == 1) {
		quitting = 2;
		I_Quit();
		exit(0);
	}
}

static void restore_display(void)
{
	set_syspal(0);
}

void I_InitGraphics(void)
{
	WNDCLASSA wc;
	DWORD style, exstyle = 0;
	RECT r;
	int i, sw, sh;

	if (M_CheckParm("-window"))
		full_screen = 0;
	if (M_CheckParm("-static"))
		nostatic = 0;
	if (M_CheckParm("-stretch"))
		stretch = 1;
	stats = M_CheckParm("-stats") != 0;
	i = M_CheckParmWithArgs("-scale", 1);
	if (i)
		scale = atoi(myargv[i + 1]) == 1 ? 1 : 2;
	i = M_CheckParmWithArgs("-blit", 1);
	noblit = i && !strcmp(myargv[i + 1], "none");
	dbl = i && !strcmp(myargv[i + 1], "double") && scale == 2 && !stretch;
	if (!full_screen)
		nostatic = 0;

	I_VideoBuffer = Z_Malloc(SCREENWIDTH * SCREENHEIGHT, PU_STATIC, NULL);
	memset(I_VideoBuffer, 0, SCREENWIDTH * SCREENHEIGHT);
	sysbuf = malloc(SCREENWIDTH * SCREENHEIGHT);
	if (dbl)
		big = malloc(SCREENWIDTH * SCREENHEIGHT * 4);

	memset(&wc, 0, sizeof(wc));
	wc.lpfnWndProc = wndproc;
	wc.hInstance = inst;
	wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
	wc.style = CS_OWNDC;
	wc.lpszClassName = "DoomNTMIPS";
	RegisterClassA(&wc);

	sw = GetSystemMetrics(SM_CXSCREEN);
	sh = GetSystemMetrics(SM_CYSCREEN);
	if (full_screen) {
		style = WS_POPUP;
		exstyle = WS_EX_TOPMOST;
		r.left = r.top = 0;
		r.right = sw;
		r.bottom = sh;
		dst_w = stretch ? sw : SCREENWIDTH * scale;
		dst_h = stretch ? sh : SCREENHEIGHT * scale;
		dst_x = (sw - dst_w) / 2;
		dst_y = (sh - dst_h) / 2;
	} else {
		style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
		stretch = 0;
		dst_w = SCREENWIDTH * scale;
		dst_h = SCREENHEIGHT * scale;
		dst_x = dst_y = 0;
		r.left = r.top = 0;
		r.right = dst_w;
		r.bottom = dst_h;
		AdjustWindowRect(&r, style, FALSE);
		i = (sw - (r.right - r.left)) / 2;
		r.right += i - r.left;
		r.left = i;
		i = (sh - (r.bottom - r.top)) / 2;
		if (i < 0)
			i = 0;
		r.bottom += i - r.top;
		r.top = i;
	}
	hwnd = CreateWindowExA(exstyle, wc.lpszClassName, "DOOM", style, r.left, r.top,
			       r.right - r.left, r.bottom - r.top, NULL, NULL, inst, NULL);
	if (!hwnd)
		I_Error("cannot create the window (error %lu)", GetLastError());
	hdc = GetDC(hwnd);

	ntpal_init(hdc);

	log_line("ntvideo: screen %dx%d, %d bpp, %s, picture %dx%d at %d,%d, palette device %s, blit %s\n",
		 sw, sh, GetDeviceCaps(hdc, BITSPIXEL), full_screen ? "full screen" : "window",
		 dst_w, dst_h, dst_x, dst_y, GetDeviceCaps(hdc, RASTERCAPS) & RC_PALETTE ? "yes" : "no",
		 noblit ? "none" : dbl ? "2x copy + SetDIBitsToDevice" :
		 dst_w == SCREENWIDTH ? "SetDIBitsToDevice" : "StretchDIBits");
	ShowWindow(hwnd, SW_SHOW);
	SetForegroundWindow(hwnd);
	active = 1;
	if (full_screen && nostatic)
		set_syspal(1);
	else
		ntpal_realize();
	stat_t0 = GetTickCount();
	if (havepal)
		I_SetPalette(NULL);
	UpdateWindow(hwnd);
	pump();
}

void I_ShutdownGraphics(void)
{
	restore_display();
}

void I_SetPalette(byte *p)
{
	int i;

	if (p) {
		havepal = 1;
		for (i = 0; i < 768; i++)
			game_rgb[i] = gammatable[usegamma][p[i]];
	}
	if (!ntpal_hpal)
		return;  /* before I_InitGraphics: set there */
	ntpal_set(game_rgb);
	stat_pal++;
}

int I_GetPaletteIndex(int r, int g, int b)
{
	int i, best = 0, bd = 0x7fffffff;

	for (i = 0; i < 256; i++) {
		int dr = r - game_rgb[3 * i], dg = g - game_rgb[3 * i + 1], db = b - game_rgb[3 * i + 2];
		int d = dr * dr + dg * dg + db * db;

		if (d < bd) {
			bd = d;
			best = i;
		}
	}
	return best;
}

void I_FinishUpdate(void)
{
	unsigned t = GetTickCount();

	blit();
	stat_blit_ms += GetTickCount() - t;
	stat_frames++;
	if (stats && t - stat_t0 >= 10000) {
		char b[512];

		ntsnd_stats(b, sizeof(b));
		log_line("%s", b);
		log_line("ntvideo: %u frames in %u ms = %u.%u fps, blit %u ms/frame avg, %u palette changes "
			 "(%u slot mismatches)\n", stat_frames, t - stat_t0, stat_frames * 1000 / (t - stat_t0),
			 stat_frames * 10000 / (t - stat_t0) % 10,
			 stat_blit_ms / stat_frames, stat_pal, ntpal_mismatch);
		stat_t0 = t;
		stat_frames = stat_blit_ms = stat_pal = 0;
	}
	pump();
}

void I_ReadScreen(byte *scr)
{
	memcpy(scr, I_VideoBuffer, SCREENWIDTH * SCREENHEIGHT);
}

void I_StartFrame(void) {}
void I_UpdateNoBlit(void) {}
void I_BeginRead(void) {}
void I_EndRead(void) {}
void I_GraphicsCheckCommandLine(void) {}
void I_SetGrabMouseCallback(grabmouse_callback_t func) { (void)func; }
void I_EnableLoadingDisk(void) {}
void I_BindVideoVariables(void) {}
void I_DisplayFPSDots(boolean dots_on) { (void)dots_on; }
void I_CheckIsScreensaver(void) {}

void I_StartTic(void)
{
	void I_GetEvent(void);

	pump();
	I_GetEvent();
}

void I_SetWindowTitle(char *title)
{
	DG_SetWindowTitle(title);
}

/* doomgeneric interface */
void DG_Init(void) {}
void DG_DrawFrame(void) {}

void DG_SleepMs(uint32_t ms)
{
	Sleep(ms);
}

uint32_t DG_GetTicksMs(void)
{
	return GetTickCount();
}

int DG_GetKey(int *pressed, unsigned char *key)
{
	if (kq_r == kq_w)
		pump();
	if (kq_r == kq_w)
		return 0;
	*pressed = keyq[kq_r % KQ] >> 8;
	*key = keyq[kq_r % KQ] & 0xff;
	kq_r++;
	return 1;
}

void DG_SetWindowTitle(const char *title)
{
	if (hwnd)
		SetWindowTextA(hwnd, title);
}

void DG_ErrorBox(const char *msg)
{
	log_line("%s\n", msg);
	closing = 1;
	ntsnd_active(0);
	restore_display();
	if (hwnd) {
		DestroyWindow(hwnd);
		hwnd = NULL;
	}
	MessageBoxA(NULL, msg, "DOOM", MB_OK | MB_ICONERROR | MB_SETFOREGROUND | MB_TOPMOST);
}

/* argv from the command line: blanks separate, quotes group */
static int split_args(char *s, char **argv, int max)
{
	int n = 0;

	while (*s && n < max - 1) {
		while (*s == ' ' || *s == '\t')
			s++;
		if (!*s)
			break;
		if (*s == '"') {
			argv[n++] = ++s;
			while (*s && *s != '"')
				s++;
		} else {
			argv[n++] = s;
			while (*s && *s != ' ' && *s != '\t')
				s++;
		}
		if (*s)
			*s++ = 0;
	}
	argv[n] = NULL;
	return n;
}

int WinMain(HINSTANCE hi, HINSTANCE prev, LPSTR cmd, int show)
{
	static char path[MAX_PATH], line[1024];
	static char *argv[64];
	char *p;
	int argc;

	(void)prev;
	(void)show;
	inst = hi;
	/* config, savegames and the log live next to the EXE */
	GetModuleFileNameA(NULL, path, sizeof(path));
	p = strrchr(path, '\\');
	if (p) {
		*p = 0;
		SetCurrentDirectoryA(path);
	}
	strncpy(line, cmd, sizeof(line) - 1);
	argv[0] = "doom";
	argc = 1 + split_args(line, argv + 1, 63);
	myargc = argc;
	myargv = argv;
	if (!M_CheckParm("-nolog")) {
		int i;

		freopen("doom.log", "w", stdout);
		freopen("doom.log", "a", stderr);
		setvbuf(stdout, NULL, _IONBF, 0);
		setvbuf(stderr, NULL, _IONBF, 0);
		for (i = 0; i < argc; i++)
			printf("%s%s", i ? " " : "args: ", argv[i]);
		printf("\n");
	}
	atexit(restore_display);
	doomgeneric_Create(argc, argv);
	for (;;)
		doomgeneric_Tick();
}
