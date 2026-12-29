/* Win32 GDI driver for the BUILD engine on Windows NT 4.0 MIPS (ps2nt), and WinMain.
   Replaces Engine/src/display.c (Ryan C. Gordon's SDL driver of Chocolate Duke3D); the 2D drawing
   helpers at the end and the mode list logic are taken from it.

   Video: the engine draws 8-bit pixels into our frame buffer (320x200 by default); _nextpage
   remaps them to system palette slots (apps/common/ntpal.h: identity palette, SYSPAL_NOSTATIC
   while active; a new mapping when the game switches to another base palette) and blits with
   StretchDIBits (2x) or SetDIBitsToDevice (1x), DIB_PAL_COLORS.
   Keyboard: the Win32 scan code (PC set 1, + the extended flag = 0xE0 prefix) goes straight to the
   game's keyhandler, like the DOS keyboard interrupt. A key-up waits 60 ms and is dropped when the
   same key goes down again in that time (PCSX2 sends a held key as up/down pairs).
   Timer: QueryPerformanceCounter (our HAL: 294.912 MHz) for the 120 Hz game clock. */
#include <windows.h>
#include "platform.h"
#include "build.h"
#include "display.h"
#include "fixedPoint_math.h"
#include "engine.h"
#include "network.h"
#include "draw.h"
#include "cache.h"
#include "SDL.h"

#include "../../common/ntpal.h"
#include "../../common/ntsnd.h"

int _argc;
char **_argv;
void nt_frame(unsigned ms);
int duke_main(int argc, char **argv);
void Error(int errorType, char *error, ...);

void snd_service(void);
void snd_disable(void);
int snd_lead;

int nt_diag, nt_stats;
static HINSTANCE inst;
static HWND hwnd;
static HDC hdc;
static int nt_scale = 2, full_screen = 1, stretch, noblit, use_mouse = 1, logging = 1, cursor_keep;
static int req_w = 320, req_h = 200;
static int fb_w, fb_h;
static uint8_t *fb, *sysbuf;
static int dst_x, dst_y, dst_w, dst_h;
static int active, closing;
static char title[64] = "Duke Nukem 3D";
static unsigned stat_t0, stat_frames, stat_blit_ms, stat_pal, stat_bounce;

/* display.c globals */
int32_t xres, yres, bytesperline, imageSize, maxpages;
uint8_t *frameplace;
uint8_t *frameoffset;
uint8_t *screen, vesachecked;
int32_t buffermode, origbuffermode, linearmode;
uint8_t permanentupdate = 0, vgacompatible;
SDL_Surface *surface = NULL;
int32_t total_render_time = 1;
int32_t total_rendered_frames = 0;
uint8_t lastPalette[768];
static int32_t last_render_ticks;
static int32_t mouse_relative_x, mouse_relative_y;
static short mouse_buttons;
static unsigned int lastkey;
static uint8_t drawpixel_color;

/* ---- log ---- */
void nt_log(const char *fmt, ...)
{
	va_list ap;

	if (!logging)
		return;
	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
}

static unsigned ms_now(void);
int _commit(int);

/* ---- display restore, mouse grab ---- */
static int cursor_hidden, mouse_on, mouse_cx, mouse_cy, grab = 1;

static void hide_cursor(int hide)
{
	if (hide == cursor_hidden || cursor_keep)
		return;
	cursor_hidden = hide;
	ShowCursor(!hide);
}

static void mouse_grab(int on)
{
	RECT r;

	if (full_screen)
		hide_cursor(on);
	if (!use_mouse || !hwnd || on == mouse_on)
		return;
	mouse_on = on;
	if (!on) {
		ClipCursor(NULL);
		ReleaseCapture();
		return;
	}
	GetWindowRect(hwnd, &r);
	mouse_cx = (r.left + r.right) / 2;
	mouse_cy = (r.top + r.bottom) / 2;
	SetCapture(hwnd);
	ClipCursor(&r);
	SetCursorPos(mouse_cx, mouse_cy);
}

static void restore_display(void)
{
	hide_cursor(0);
	if (mouse_on) {
		ClipCursor(NULL);
		ReleaseCapture();
		mouse_on = 0;
	}
	if (ntpal_hpal && full_screen)
		ntpal_activate(0);
}

SDL_GrabMode SDL_WM_GrabInput(SDL_GrabMode mode)
{
	if (mode != SDL_GRAB_QUERY) {
		grab = mode == SDL_GRAB_ON;
		mouse_grab(grab && active && (full_screen || use_mouse > 1));
	}
	return grab ? SDL_GRAB_ON : SDL_GRAB_OFF;
}

int SDL_ShowCursor(int toggle)
{
	if (toggle >= 0 && full_screen)
		hide_cursor(!toggle);
	return !cursor_hidden;
}

void SDL_QuitSubSystem(unsigned flags) { (void)flags; }

void SDL_Quit(void)
{
	restore_display();
}

/* game error: log, desktop back, message box */
void nt_error_box(const char *msg)
{
	nt_log("ERROR: %s\n", msg);
	fflush(stdout);
	closing = 1;
	restore_display();
	if (hwnd) {
		DestroyWindow(hwnd);
		hwnd = NULL;
	}
	MessageBoxA(NULL, msg, "Duke Nukem 3D", MB_OK | MB_ICONERROR | MB_SETFOREGROUND | MB_TOPMOST);
}

/* ---- keyboard ---- */
#define BOUNCE_MS 60
static unsigned up_at[256];     /* ms + 1 of a held-back key-up (index: scan | ext << 7), 0 = none */
static unsigned char kdown[256];

static void send_key(int code, int up)
{
	if (code & 0x80) {          /* extended: 0xE0 first */
		lastkey = 0xe0;
		keyhandler();
	}
	lastkey = (code & 0x7f) | (up ? 0x80 : 0);
	keyhandler();
}

static void key_event(int pressed, WPARAM vk, LPARAM lp)
{
	int scan = (lp >> 16) & 0x7f, code;

	if (vk == VK_PAUSE)
		scan = 0x59;        /* as display.c */
	else if (!scan)
		return;
	code = scan | ((lp >> 24) & 1) << 7;
	if (pressed) {
		if (lp & 0x40000000)    /* auto-repeat: SDL 1.2 did not send it either */
			return;
		if (up_at[code]) {      /* released and pressed again at once: still held */
			up_at[code] = 0;
			stat_bounce++;
			return;
		}
		kdown[code] = 1;
		send_key(code, 0);
	} else if (kdown[code] && !up_at[code]) {
		up_at[code] = ms_now() + 1;
	}
}

static void flush_ups(int all)
{
	unsigned now = ms_now() + 1;
	int c;

	for (c = 0; c < 256; c++)
		if (up_at[c] && (all || now - up_at[c] >= BOUNCE_MS)) {
			up_at[c] = 0;
			kdown[c] = 0;
			send_key(c, 1);
		}
}

static void release_all_keys(void)
{
	int c;

	for (c = 0; c < 256; c++)
		if (kdown[c] && !up_at[c])
			up_at[c] = 1;
	flush_ups(1);
	mouse_buttons = 0;
}

static void blit(void);

static LRESULT wndproc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
	PAINTSTRUCT ps;

	switch (m) {
	case WM_KEYDOWN:
	case WM_SYSKEYDOWN:
		key_event(1, wp, lp);
		return 0;
	case WM_KEYUP:
	case WM_SYSKEYUP:
		key_event(0, wp, lp);
		return 0;
	case WM_CHAR:
	case WM_SYSCHAR:
		return 0;
	case WM_SYSCOMMAND:
		if ((wp & 0xfff0) == SC_KEYMENU)  /* Alt alone: no window menu */
			return 0;
		break;
	case WM_LBUTTONDOWN: mouse_buttons |= 1; return 0;
	case WM_LBUTTONUP: mouse_buttons &= ~1; return 0;
	case WM_RBUTTONDOWN: mouse_buttons |= 2; return 0;
	case WM_RBUTTONUP: mouse_buttons &= ~2; return 0;
	case WM_MBUTTONDOWN: mouse_buttons |= 4; return 0;
	case WM_MBUTTONUP: mouse_buttons &= ~4; return 0;
	case 0x020A: /* WM_MOUSEWHEEL: a click of "button" 4 or 5 */
		mouse_buttons |= (short)HIWORD(wp) > 0 ? 8 : 16;
		return 0;
	case WM_ACTIVATEAPP:
		active = wp != 0;
		ntsnd_active(active);
		if (!active)
			release_all_keys();
		if (full_screen)
			ntpal_activate(active);
		mouse_grab(active && grab && (full_screen || use_mouse > 1));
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
	case WM_CLOSE:  /* Alt+F4: as the DOS game's quit, no questions */
		closing = 1;
		Error(EXIT_SUCCESS, "");
		return 0;
	case WM_DESTROY:
		return 0;
	}
	return DefWindowProcA(w, m, wp, lp);
}

static void pump(void)
{
	MSG msg;
	POINT p;

	while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
		TranslateMessage(&msg);
		DispatchMessageA(&msg);
	}
	ntpal_flush();
	snd_service();
	flush_ups(0);
	if (mouse_on && active) {
		GetCursorPos(&p);
		if (p.x != mouse_cx || p.y != mouse_cy) {
			mouse_relative_x += p.x - mouse_cx;
			mouse_relative_y += p.y - mouse_cy;
			SetCursorPos(mouse_cx, mouse_cy);
		}
	}
}

/* the game polls in tight loops (KB_KeyWaiting in the intro and menus): messages at most once per
   GetTickCount step (10 ms; GetTickCount reads shared memory, PeekMessage is a system call) */
void _handle_events(void)
{
	static DWORD last;
	DWORD now = GetTickCount();

	if (now == last)
		return;
	last = now;
	pump();
}

uint8_t _readlastkeyhit(void)
{
	return (uint8_t)lastkey;
}

void initkeys(void) {}
void uninitkeys(void) {}

int setupmouse(void)
{
	mouse_relative_x = mouse_relative_y = 0;
	moustat = 1;
	return 1;
}

void readmousexy(short *x, short *y)
{
	if (x)
		*x = (short)(mouse_relative_x << 2);
	if (y)
		*y = (short)(mouse_relative_y << 2);
	mouse_relative_x = mouse_relative_y = 0;
}

void readmousebstatus(short *bstatus)
{
	if (bstatus)
		*bstatus = mouse_buttons;
	mouse_buttons &= ~(8 | 16);  /* wheel: one click */
}

/* ---- joystick: none ---- */
void _joystick_init(void) {}
void _joystick_deinit(void) {}
int _joystick_update(void) { return 0; }
int _joystick_axis(int axis) { (void)axis; return 0; }
int _joystick_hat(int hat) { (void)hat; return -1; }
int _joystick_button(int button) { (void)button; return 0; }

/* ---- video ---- */
static void blit(void)
{
	if (!hwnd || !fb || noblit)
		return;
	ntpal_copy(sysbuf, fb, fb_w * fb_h);
	ntpal_present(sysbuf, fb_w, fb_h, dst_x, dst_y, dst_w, dst_h);
}

static int create_window(int w, int h)
{
	WNDCLASSA wc;
	DWORD style, exstyle = 0;
	RECT r;
	int i, sw, sh, sc = nt_scale;
	static int registered;

	if (!registered) {
		memset(&wc, 0, sizeof(wc));
		wc.lpfnWndProc = wndproc;
		wc.hInstance = inst;
		wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
		wc.style = CS_OWNDC;
		wc.lpszClassName = "Duke3DNTMIPS";
		RegisterClassA(&wc);
		registered = 1;
	}
	sw = GetSystemMetrics(SM_CXSCREEN);
	sh = GetSystemMetrics(SM_CYSCREEN);
	if (sc == 2 && (w * 2 > sw || h * 2 > sh))
		sc = 1;
	if (full_screen) {
		style = WS_POPUP;
		exstyle = WS_EX_TOPMOST;
		r.left = r.top = 0;
		r.right = sw;
		r.bottom = sh;
		dst_w = stretch ? sw : w * sc;
		dst_h = stretch ? sh : h * sc;
		dst_x = (sw - dst_w) / 2;
		dst_y = (sh - dst_h) / 2;
	} else {
		style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
		dst_w = w * sc;
		dst_h = h * sc;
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
	if (hwnd) {
		SetWindowPos(hwnd, NULL, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER);
		InvalidateRect(hwnd, NULL, TRUE);
		return 1;
	}
	hwnd = CreateWindowExA(exstyle, "Duke3DNTMIPS", title, style, r.left, r.top, r.right - r.left,
			       r.bottom - r.top, NULL, NULL, inst, NULL);
	if (!hwnd)
		return 0;
	hdc = GetDC(hwnd);
	ntpal_init(hdc);
	nt_log("ntvideo: screen %dx%d, %d bpp, %s, game %dx%d, picture %dx%d at %d,%d, palette device %s\n", sw, sh,
	       GetDeviceCaps(hdc, BITSPIXEL), full_screen ? "full screen" : "window", w, h, dst_w, dst_h, dst_x,
	       dst_y, GetDeviceCaps(hdc, RASTERCAPS) & RC_PALETTE ? "yes" : "no");
	ShowWindow(hwnd, SW_SHOW);
	SetForegroundWindow(hwnd);
	active = 1;
	if (full_screen)
		ntpal_activate(1);
	else
		ntpal_realize();
	UpdateWindow(hwnd);
	mouse_grab(grab && (full_screen || use_mouse > 1));
	stat_t0 = ms_now();
	pump();
	return 1;
}

void *get_framebuffer(void)
{
	return fb;
}

static void init_new_res_vars(int32_t davidoption)
{
	int i, j;

	(void)davidoption;
	setupmouse();
	xdim = xres = fb_w;
	ydim = yres = fb_h;
	nt_log("init_new_res_vars %d %d\n", xdim, ydim);
	bytesperline = fb_w;
	vesachecked = 1;
	vgacompatible = 1;
	linearmode = 1;
	qsetmode = fb_h;
	activepage = visualpage = 0;
	frameoffset = frameplace = fb;
	if (screen != NULL)
		screen = NULL;
	j = ydim * 4 * sizeof(int32_t);  /* horizlookup & horizlookup2 */
	free(horizlookup);
	free(horizlookup2);
	horizlookup = (int32_t *)malloc(j);
	horizlookup2 = (int32_t *)malloc(j);
	j = 0;
	for (i = 0; i <= ydim; i++) {
		ylookup[i] = j;
		j += bytesperline;
	}
	horizycent = ((ydim * 4) >> 1);
	oxyaspect = oxdimen = oviewingrange = -1;
	setBytesPerLine(bytesperline);
	setview(0L, 0L, xdim - 1, ydim - 1);
	setbrightness(curbrightness, palette);
	if (searchx < 0) {
		searchx = halfxdimen;
		searchy = (ydimen >> 1);
	}
}

static void add_vesa_mode(int w, int h)
{
	validmode[validmodecnt] = validmodecnt;
	validmodexdim[validmodecnt] = w;
	validmodeydim[validmodecnt] = h;
	validmodecnt++;
}

void getvalidvesamodes(void)
{
	static int done;

	if (done)
		return;
	done = 1;
	validmodecnt = 0;
	vidoption = 1;
	add_vesa_mode(320, 200);
	add_vesa_mode(640, 400);
	add_vesa_mode(640, 480);
}

void _platform_init(int argc, char **argv, const char *t, const char *iconName)
{
	LARGE_INTEGER q;

	(void)argc; (void)argv; (void)iconName;
	QueryPerformanceCounter(&q);
	srand((unsigned)q.QuadPart);
	Setup_UnstableNetworking();
	if (t)
		strncpy(title, t, sizeof(title) - 1);
}

int screencapture(char *filename, uint8_t inverseit)
{
	(void)filename; (void)inverseit;
	return 0;
}

void setvmode(int mode) { (void)mode; }

/* the resolution asked by the game (config file, menu) is used only with -res; the default is
   320x200, shown 2x */
int _setgamemode(uint8_t davidoption, int32_t daxdim, int32_t daydim)
{
	static int first = 1;
	int w = req_w, h = req_h;

	getvalidvesamodes();
	if (!first) {  /* a change from the menu */
		w = daxdim;
		h = daydim;
	}
	first = 0;
	if (w < 320 || h < 200 || w > MAXXDIM || h > MAXYDIM) {
		w = 320;
		h = 200;
	}
	w &= ~3;
	if (w != fb_w || h != fb_h) {
		free(fb);
		free(sysbuf);
		ntpal_last.pix = NULL;
		fb = calloc(1, w * h + 16);
		sysbuf = malloc(w * h);
		if (!fb || !sysbuf)
			Error(EXIT_FAILURE, "out of memory for a %dx%d screen\n", w, h);
		fb_w = w;
		fb_h = h;
	}
	if (!create_window(w, h))
		Error(EXIT_FAILURE, "cannot create the window (error %lu)\n", GetLastError());
	init_new_res_vars(davidoption);
	qsetmode = 200;
	last_render_ticks = getticks();
	return 0;
}

/* entries: blue, green, red (0-63), unused */
int VBE_setPalette(uint8_t *p)
{
	unsigned char rgb[768];
	static unsigned char shown[768];
	static int set;
	int i;

	memcpy(lastPalette, p, 768);
	for (i = 0; i < 256; i++, p += 4) {
		rgb[3 * i] = (unsigned char)(p[2] * 255 / 63);
		rgb[3 * i + 1] = (unsigned char)(p[1] * 255 / 63);
		rgb[3 * i + 2] = (unsigned char)(p[0] * 255 / 63);
	}
	if (!hwnd || (set && !memcmp(rgb, shown, sizeof(rgb))))
		return 1;
	memcpy(shown, rgb, sizeof(rgb));
	set = 1;
	ntpal_set_auto(rgb);
	stat_pal++;
	return 1;
}

int VBE_getPalette(int32_t start, int32_t num, uint8_t *p)
{
	int i;

	p += start * 4;
	for (i = start; i < start + num && i < 256; i++) {
		*p++ = lastPalette[4 * i];
		*p++ = lastPalette[4 * i + 1];
		*p++ = lastPalette[4 * i + 2];
		*p++ = 0;
	}
	return 1;
}

void _uninitengine(void)
{
	restore_display();
}

void _updateScreenRect(int32_t x, int32_t y, int32_t w, int32_t h)
{
	(void)x; (void)y; (void)w; (void)h;
	blit();
}

void _nextpage(void)
{
	unsigned t0, t;
	uint32_t ticks;

	pump();
	t0 = ms_now();
	blit();
	t = ms_now();
	stat_blit_ms += t - t0;
	stat_frames++;
	if (nt_stats && t - stat_t0 >= 10000) {
		MEMORYSTATUS ms;
		char b[512];

		ntsnd_stats(b, sizeof(b));
		nt_log("%s", b);
		ms.dwLength = sizeof(ms);
		GlobalMemoryStatus(&ms);
		nt_log("ntvideo: %u frames in %u ms = %u.%u fps, blit %u.%u ms/frame, %u palette changes (%u slot "
		       "mismatches, %u new mappings), %u key bounces, free RAM %lu KB\n",
		       stat_frames, t - stat_t0, stat_frames * 1000 / (t - stat_t0),
		       stat_frames * 10000 / (t - stat_t0) % 10, stat_blit_ms / stat_frames,
		       stat_blit_ms * 10 / stat_frames % 10, stat_pal, ntpal_mismatch, ntpal_remaps, stat_bounce,
		       ms.dwAvailPhys / 1024);
		stat_t0 = t;
		stat_frames = stat_blit_ms = stat_pal = stat_bounce = 0;
		if (logging)
			_commit(_fileno(stdout));  /* the log on disk even if the machine is switched off */
	}
	nt_frame(t);
	ticks = getticks();
	total_render_time = (ticks - last_render_ticks);
	if (total_render_time > 1000) {
		total_rendered_frames = 0;
		total_render_time = 1;
		last_render_ticks = ticks;
	}
	total_rendered_frames++;
}

void _idle(void)
{
	pump();
	Sleep(1);
}

void *_getVideoBase(void)
{
	return fb;
}

void clear2dscreen(void)
{
	int h = fb_h;

	if (qsetmode == 350)
		h = 350;
	else if (qsetmode == 480)
		h = ydim16 <= 336 ? 336 : 480;
	if (h > fb_h)
		h = fb_h;
	memset(fb, 0, fb_w * h);
}

/* ---- timer (Ken's design, as display.c) ---- */
static LARGE_INTEGER qpc_freq, qpc_base;
static int64_t timerfreq = 0;
static int32_t timerlastsample = 0;
static int timerticspersec = 0;
static void (*usertimercallback)(void) = NULL;

static unsigned ms_now(void)
{
	LARGE_INTEGER q;

	QueryPerformanceCounter(&q);
	return (unsigned)((unsigned long long)(q.QuadPart - qpc_base.QuadPart) /
			  (unsigned)(qpc_freq.QuadPart / 1000));
}

int TIMER_GetPlatformTicksInOneSecond(int64_t *t)
{
	*t = qpc_freq.QuadPart;
	return 1;
}

void TIMER_GetPlatformTicks(int64_t *t)
{
	LARGE_INTEGER q;

	QueryPerformanceCounter(&q);
	*t = q.QuadPart - qpc_base.QuadPart;
}

void (*installusertimercallback(void (*callback)(void)))(void)
{
	void (*old)(void) = usertimercallback;

	usertimercallback = callback;
	return old;
}

int inittimer(int tickspersecond)
{
	int64_t t;

	if (timerfreq)
		return 0;
	TIMER_GetPlatformTicksInOneSecond(&t);
	timerfreq = t;
	timerticspersec = tickspersecond;
	TIMER_GetPlatformTicks(&t);
	timerlastsample = (int32_t)(t * timerticspersec / timerfreq);
	usertimercallback = NULL;
	return 0;
}

void uninittimer(void)
{
	timerfreq = 0;
	timerticspersec = 0;
}

/* The game calls this in busy loops (intro, menus): QueryPerformanceCounter (a system call) only
   when GetTickCount (shared memory, 10 ms steps) has moved; totalclock then advances in 10 ms
   steps (the DOS timer interrupt gave 8.3 ms steps). */
void sampletimer(void)
{
	static DWORD last;
	DWORD now = GetTickCount();
	int64_t i;
	int32_t n;

	if (!timerfreq || now == last)
		return;
	last = now;
	snd_service();
	TIMER_GetPlatformTicks(&i);
	n = (int32_t)(i * timerticspersec / timerfreq) - timerlastsample;
	if (n > 0) {
		totalclock += n;
		timerlastsample += n;
	}
	if (usertimercallback)
		for (; n > 0; n--)
			usertimercallback();
}

uint32_t getticks(void)
{
	return ms_now();
}

int gettimerfreq(void)
{
	return timerticspersec;
}

/* ---- files ---- */
int nt_stat(const char *path, struct stat *st)
{
	struct _finddata_t fd;
	long h = _findfirst(path, &fd);

	if (h == -1)
		return -1;
	_findclose(h);
	st->st_size = (long)fd.size;
	st->st_mode = fd.attrib & 0x10 ? S_IFDIR : 0100000;
	return 0;
}

/* ---- start ---- */
typedef struct {
	DWORD code, flags;
	void *next;
	void *address;
	DWORD nparams;
	DWORD info[15];
} exc_record;
typedef struct {
	exc_record *rec;
	DWORD *ctx;  /* MIPS CONTEXT: Argument[4], FltF0-31, IntZero..IntRa (32-bit form) */
} exc_pointers;
LONG (*SetUnhandledExceptionFilter(LONG (*)(exc_pointers *)))(exc_pointers *);

static LONG crash_filter(exc_pointers *e)
{
	DWORD *c = e->ctx;

	nt_log("EXCEPTION 0x%08lx at %p, info %08lx %08lx; ra %08lx sp %08lx a0 %08lx v0 %08lx\n",
	       e->rec->code, e->rec->address, e->rec->info[0], e->rec->info[1], c[36 + 31], c[36 + 29],
	       c[36 + 4], c[36 + 2]);
	fflush(stdout);
	restore_display();
	return 0;  /* EXCEPTION_CONTINUE_SEARCH: the system's error box */
}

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
	static char *argv[64], *dargv[64];
	char *p;
	int argc, dargc = 1, i;

	(void)prev;
	(void)show;
	inst = hi;
	/* DUKE3D.GRP, config, savegames and the log live next to the EXE */
	GetModuleFileNameA(NULL, path, sizeof(path));
	p = strrchr(path, '\\');
	if (p) {
		*p = 0;
		SetCurrentDirectoryA(path);
	}
	strncpy(line, cmd, sizeof(line) - 1);
	argc = split_args(line, argv, 64);
	dargv[0] = "duke3d";
	for (i = 0; i < argc; i++) {
		const char *a = argv[i];

		if (!_stricmp(a, "-window"))
			full_screen = 0;
		else if (!_stricmp(a, "-stretch"))
			stretch = 1;
		else if (!_stricmp(a, "-stats"))
			nt_stats = 1;
		else if (!_stricmp(a, "-diag"))
			nt_diag = nt_stats = 1;
		else if (!_stricmp(a, "-nolog"))
			logging = 0;
		else if (!_stricmp(a, "-nosound"))
			snd_disable();
		else if (!_stricmp(a, "-sndlead") && i + 1 < argc)
			snd_lead = atoi(argv[++i]);
		else if (!_stricmp(a, "-nomouse"))
			use_mouse = 0;
		else if (!_stricmp(a, "-mouse"))
			use_mouse = 2;
		else if (!_stricmp(a, "-showcursor"))
			cursor_keep = 1;
		else if (!_stricmp(a, "-scale") && i + 1 < argc)
			nt_scale = atoi(argv[++i]) == 1 ? 1 : 2;
		else if (!_stricmp(a, "-res") && i + 2 < argc) {
			req_w = atoi(argv[++i]);
			req_h = atoi(argv[++i]);
		} else if (!_stricmp(a, "-blit") && i + 1 < argc)
			noblit = !strcmp(argv[++i], "none");
		else if (dargc < 63)
			dargv[dargc++] = argv[i];
	}
	dargv[dargc] = NULL;
	if (logging) {
		freopen("duke3d.log", "w", stdout);
		setvbuf(stdout, NULL, _IONBF, 0);
		printf("args:");
		for (i = 0; i < argc; i++)
			printf(" %s", argv[i]);
		printf("\n");
	}
	SetUnhandledExceptionFilter(crash_filter);
	QueryPerformanceFrequency(&qpc_freq);
	QueryPerformanceCounter(&qpc_base);
	if (qpc_freq.QuadPart < 1000)
		qpc_freq.QuadPart = 1000;
	nt_log("timer: %lu counts per second\n", (unsigned long)qpc_freq.QuadPart);
	{
		MEMORYSTATUS ms;

		ms.dwLength = sizeof(ms);
		GlobalMemoryStatus(&ms);
		nt_log("memory: %lu KB physical, %lu KB free\n", ms.dwTotalPhys / 1024, ms.dwAvailPhys / 1024);
	}
	atexit(restore_display);
	_argc = dargc;
	_argv = dargv;
	return duke_main(dargc, dargv);
}

/* ---- 2D drawing (map mode), from display.c ---- */
uint8_t  readpixel(uint8_t  * offset)
{
    return *offset;
} 

void drawpixel(uint8_t  * location, uint8_t  pixel)
{
    *location = pixel;
}

/* Fix this up The Right Way (TM) - DDOI */
void setcolor16(uint8_t col)
{
	drawpixel_color = col;
}

void drawpixel16(int32_t offset)
{
    drawpixel(fb + offset, drawpixel_color);
} /* drawpixel16 */


void fillscreen16(int32_t offset, int32_t color, int32_t blocksize)
{
    uint8_t *surface_end;
    uint8_t *wanted_end;
    uint8_t *pixels;


    pixels = get_framebuffer();

    /* Make this function pageoffset aware - DDOI */
    if (!pageoffset) { 
	    offset = offset << 3;
	    offset += 640*336;
    }

    surface_end = (pixels + (fb_w * fb_h)) - 1;
    wanted_end = (pixels + offset) + blocksize;

    if (offset < 0)
        offset = 0;

    if (wanted_end > surface_end)
        blocksize = ((uint32_t) surface_end) - ((uint32_t) pixels + offset);

    memset(pixels + offset, (int) color, blocksize);


    _nextpage();
} /* fillscreen16 */


/* Most of this line code is taken from Abrash's "Graphics Programming Blackbook".
Remember, sharing code is A Good Thing. AH */
static __inline void DrawHorizontalRun (uint8_t  **ScreenPtr, int XAdvance, int RunLength, uint8_t  Color)
{
    int i;
    uint8_t  *WorkingScreenPtr = *ScreenPtr;

    for (i=0; i<RunLength; i++)
    {
        *WorkingScreenPtr = Color;
        WorkingScreenPtr += XAdvance;
    }
    WorkingScreenPtr += fb_w;
    *ScreenPtr = WorkingScreenPtr;
}

static __inline void DrawVerticalRun (uint8_t  **ScreenPtr, int XAdvance, int RunLength, uint8_t  Color)
{
    int i;
    uint8_t  *WorkingScreenPtr = *ScreenPtr;

    for (i=0; i<RunLength; i++)
    {
      	*WorkingScreenPtr = Color;
    	WorkingScreenPtr += fb_w;
    }
    WorkingScreenPtr += XAdvance;
    *ScreenPtr = WorkingScreenPtr;
}

void drawline16(int32_t XStart, int32_t YStart, int32_t XEnd, int32_t YEnd, uint8_t  Color)
{
    int Temp, AdjUp, AdjDown, ErrorTerm, XAdvance, XDelta, YDelta;
    int WholeStep, InitialPixelCount, FinalPixelCount, i, RunLength;
    uint8_t  *ScreenPtr;
    int32_t dx, dy;


	dx = XEnd-XStart;
    dy = YEnd-YStart;
    
    //Analyse the slope
	if (dx >= 0)
	{
		if ((XStart > 639) || (XEnd < 0)) return;
		if (XStart < 0) { if (dy) YStart += scale(0-XStart,dy,dx); XStart = 0; }
		if (XEnd > 639) { if (dy) YEnd += scale(639-XEnd,dy,dx); XEnd = 639; }
	}
	else
	{
		if ((XEnd > 639) || (XStart < 0)) return;
		if (XEnd < 0) { if (dy) YEnd += scale(0-XEnd,dy,dx); XEnd = 0; }
		if (XStart > 639) { if (dy) YStart += scale(639-XStart,dy,dx); XStart = 639; }
	}
	if (dy >= 0)
	{
		if ((YStart >= ydim16) || (YEnd < 0)) return;
		if (YStart < 0) { if (dx) XStart += scale(0-YStart,dx,dy); YStart = 0; }
		if (YEnd >= ydim16) { if (dx) XEnd += scale(ydim16-1-YEnd,dx,dy); YEnd = ydim16-1; }
	}
	else
	{
		if ((YEnd >= ydim16) || (YStart < 0)) return;
		if (YEnd < 0) { if (dx) XEnd += scale(0-YEnd,dx,dy); YEnd = 0; }
		if (YStart >= ydim16) { if (dx) XStart += scale(ydim16-1-YStart,dx,dy); YStart = ydim16-1; }
	}

	/* Make sure the status bar border draws correctly - DDOI */
	if (!pageoffset) { YStart += 336; YEnd += 336; }

    /* We'll always draw top to bottom */
    if (YStart > YEnd) {
        Temp = YStart;
        YStart = YEnd;
        YEnd = Temp;
        Temp = XStart;
        XStart = XEnd;
        XEnd = Temp;
    }

    /* Point to the bitmap address first pixel to draw */
    ScreenPtr = (uint8_t  *) (get_framebuffer()) + XStart + (fb_w * YStart);

    /* Figure out whether we're going left or right, and how far we're going horizontally */
    if ((XDelta = XEnd - XStart) < 0)
    {
        XAdvance = (-1);
        XDelta = -XDelta;
    } else {
        XAdvance = 1;
    }

    /* Figure out how far we're going vertically */
    YDelta = YEnd - YStart;

    /* Special cases: Horizontal, vertical, and diagonal lines */
    if (XDelta == 0)
    {
        for (i=0; i <= YDelta; i++)
        {
            *ScreenPtr = Color;
            ScreenPtr += fb_w;
        }

        return;
    }
    if (YDelta == 0)
    {
    	for (i=0; i <= XDelta; i++)
    	{
      	    *ScreenPtr = Color;
    	    ScreenPtr += XAdvance;
    	}
        return;
    }
    if (XDelta == YDelta)
    {
    	for (i=0; i <= XDelta; i++)
        {
            *ScreenPtr = Color;
            ScreenPtr += XAdvance + fb_w;
        }
        return;
    }

    /* Determine whether the line is X or Y major, and handle accordingly */
    if (XDelta >= YDelta) /* X major line */
    {
        WholeStep = XDelta / YDelta;
        AdjUp = (XDelta % YDelta) * 2;
        AdjDown = YDelta * 2;
        ErrorTerm = (XDelta % YDelta) - (YDelta * 2);

        InitialPixelCount = (WholeStep / 2) + 1;
        FinalPixelCount = InitialPixelCount;

        if ((AdjUp == 0) && ((WholeStep & 0x01) == 0)) InitialPixelCount--;
        if ((WholeStep & 0x01) != 0) ErrorTerm += YDelta;

        DrawHorizontalRun(&ScreenPtr, XAdvance, InitialPixelCount, Color);

        for (i=0; i<(YDelta-1); i++)
        {
            RunLength = WholeStep;
            if ((ErrorTerm += AdjUp) > 0)
            {
        	RunLength ++;
        	ErrorTerm -= AdjDown;
            }

            DrawHorizontalRun(&ScreenPtr, XAdvance, RunLength, Color);
         }

         DrawHorizontalRun(&ScreenPtr, XAdvance, FinalPixelCount, Color);

         return;
    } else {	/* Y major line */
    	WholeStep = YDelta / XDelta;
    	AdjUp = (YDelta % XDelta) * 2;
    	AdjDown = XDelta * 2;
        ErrorTerm = (YDelta % XDelta) - (XDelta * 2);
        InitialPixelCount = (WholeStep / 2) + 1;
        FinalPixelCount = InitialPixelCount;

        if ((AdjUp == 0) && ((WholeStep & 0x01) == 0)) InitialPixelCount --;
        if ((WholeStep & 0x01) != 0) ErrorTerm += XDelta;

        DrawVerticalRun(&ScreenPtr, XAdvance, InitialPixelCount, Color);

        for (i=0; i<(XDelta-1); i++)
        {
            RunLength = WholeStep;
            if ((ErrorTerm += AdjUp) > 0)
            {
            	RunLength ++;
            	ErrorTerm -= AdjDown;
            }

            DrawVerticalRun(&ScreenPtr, XAdvance, RunLength, Color);
        }

        DrawVerticalRun(&ScreenPtr, XAdvance, FinalPixelCount, Color);
        return;
     }
} /* drawline16 */

