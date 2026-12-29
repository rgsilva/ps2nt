/* SDL 2 subset (win32/SDL.h) on Win32 GDI for Wolf4SDL on Windows NT 4.0 MIPS (ps2nt), and WinMain.

   Video: Wolf4SDL draws 8-bit pixels into its screen buffer surface and copies it to "screen"
   (8-bit here); SDL_UpdateTexture + SDL_RenderPresent remap that frame to system palette slots
   (apps/common/ntpal.h: identity palette, SYSPAL_NOSTATIC while active) and blit it with
   StretchDIBits (2x, the default) or SetDIBitsToDevice (1x), DIB_PAL_COLORS.
   Keyboard: virtual keys -> SDL scan codes into an event queue; a key-up waits 60 ms and is
   dropped when the same key goes down again in that time (PCSX2 sends a held key as up/down pairs).
   Time: SDL_GetTicks from QueryPerformanceCounter (our HAL: 294.912 MHz). */
#include <windows.h>
#include <direct.h>
#include "SDL.h"
#include "wolfnt.h"

#include "../../common/ntpal.h"
#include "../../common/ntsnd.h"

int wolf_main(int argc, char *argv[]);
int _commit(int);
void nt_frame(unsigned ms);

int nt_diag, nt_stats;
extern int nt_nosound, nt_sndlead;  /* sdsnd.c */
static HINSTANCE inst;
static HWND hwnd;
static HDC hdc;
static int scale = 2, full_screen = 1, stretch, noblit, use_mouse = 1, logging = 1, cursor_keep;
static int game_w = 320, game_h = 200;
static int dst_x, dst_y, dst_w, dst_h;
static int active, closing;
static unsigned char *sysbuf;
static const unsigned char *frame;  /* last frame given to SDL_UpdateTexture */
static int frame_pitch;
static unsigned char shown[768];     /* palette on the screen */
static int pal_set;
static unsigned stat_t0, stat_frames, stat_blit_ms, stat_pal, stat_bounce, stat_idle_ms;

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

/* ---- time ---- */
static LARGE_INTEGER qpc_base;
static unsigned qpc_per_ms;

Uint32 SDL_GetTicks(void)
{
	LARGE_INTEGER now;

	QueryPerformanceCounter(&now);
	return (Uint32)((unsigned long long)(now.QuadPart - qpc_base.QuadPart) / qpc_per_ms);
}

void SDL_Delay(Uint32 ms)
{
	Uint32 t0 = SDL_GetTicks();

	ntpal_flush();
	Sleep(ms);
	stat_idle_ms += SDL_GetTicks() - t0;
}

/* ---- display restore ---- */
static int cursor_hidden, mouse_on, mouse_cx, mouse_cy, grab;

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

/* ---- events ---- */
#define EQ 256
static SDL_Event evq[EQ];
static unsigned eq_r, eq_w;
static unsigned char keydown[SDL_NUM_SCANCODES];
static unsigned up_at[SDL_NUM_SCANCODES];  /* ms + 1 of a held-back key-up, 0 = none */
static Uint32 mouse_buttons;
#define BOUNCE_MS 60

static void push(const SDL_Event *e)
{
	if (eq_w - eq_r < EQ)
		evq[eq_w++ % EQ] = *e;
}

static void push_key(Uint32 type, int sc)
{
	SDL_Event e;

	memset(&e, 0, sizeof(e));
	e.type = type;
	e.key.keysym.scancode = (SDL_Scancode)sc;
	push(&e);
}

static int vk_to_sc(WPARAM vk, LPARAM lp)
{
	int ext = (lp >> 24) & 1, scan = (lp >> 16) & 0xff;

	if (vk >= 'A' && vk <= 'Z')
		return SDL_SCANCODE_A + (int)(vk - 'A');
	if (vk >= '1' && vk <= '9')
		return SDL_SCANCODE_1 + (int)(vk - '1');
	if (vk >= VK_F1 && vk <= VK_F1 + 11)
		return SDL_SCANCODE_F1 + (int)(vk - VK_F1);
	if (vk >= VK_NUMPAD0 + 1 && vk <= VK_NUMPAD0 + 9)
		return SDL_SCANCODE_KP_1 + (int)(vk - VK_NUMPAD0 - 1);
	switch (vk) {
	case '0': return SDL_SCANCODE_0;
	case VK_NUMPAD0: return SDL_SCANCODE_KP_0;
	case VK_RETURN: return ext ? SDL_SCANCODE_KP_ENTER : SDL_SCANCODE_RETURN;
	case VK_CONTROL: return ext ? SDL_SCANCODE_RCTRL : SDL_SCANCODE_LCTRL;
	case VK_MENU: return ext ? SDL_SCANCODE_RALT : SDL_SCANCODE_LALT;
	case VK_SHIFT: return scan == 0x36 ? SDL_SCANCODE_RSHIFT : SDL_SCANCODE_LSHIFT;
	case VK_UP: return SDL_SCANCODE_UP;
	case VK_DOWN: return SDL_SCANCODE_DOWN;
	case VK_LEFT: return SDL_SCANCODE_LEFT;
	case VK_RIGHT: return SDL_SCANCODE_RIGHT;
	case VK_HOME: return SDL_SCANCODE_HOME;
	case VK_END: return SDL_SCANCODE_END;
	case VK_PRIOR: return SDL_SCANCODE_PAGEUP;
	case VK_NEXT: return SDL_SCANCODE_PAGEDOWN;
	case VK_INSERT: return SDL_SCANCODE_INSERT;
	case VK_DELETE: return SDL_SCANCODE_DELETE;
	case 0x0C: return SDL_SCANCODE_KP_5;  /* VK_CLEAR: keypad 5 without Num Lock */
	case VK_ESCAPE: return SDL_SCANCODE_ESCAPE;
	case VK_SPACE: return SDL_SCANCODE_SPACE;
	case VK_TAB: return SDL_SCANCODE_TAB;
	case VK_BACK: return SDL_SCANCODE_BACKSPACE;
	case VK_CAPITAL: return SDL_SCANCODE_CAPSLOCK;
	case VK_SCROLL: return SDL_SCANCODE_SCROLLLOCK;
	case VK_PAUSE: return SDL_SCANCODE_PAUSE;
	case VK_OEM_MINUS: case VK_SUBTRACT: return SDL_SCANCODE_MINUS;
	case VK_OEM_PLUS: case VK_ADD: return SDL_SCANCODE_EQUALS;
	case VK_OEM_COMMA: return SDL_SCANCODE_COMMA;
	case VK_OEM_PERIOD: return SDL_SCANCODE_PERIOD;
	case VK_OEM_1: return SDL_SCANCODE_SEMICOLON;
	case VK_OEM_2: return SDL_SCANCODE_SLASH;
	case VK_OEM_3: return SDL_SCANCODE_GRAVE;
	case VK_OEM_4: return SDL_SCANCODE_LEFTBRACKET;
	case VK_OEM_5: return SDL_SCANCODE_BACKSLASH;
	case VK_OEM_6: return SDL_SCANCODE_RIGHTBRACKET;
	case VK_OEM_7: return SDL_SCANCODE_APOSTROPHE;
	}
	return 0;
}

static void key_event(int pressed, WPARAM vk, LPARAM lp)
{
	int sc = vk_to_sc(vk, lp);

	if (!sc)
		return;
	if (pressed) {
		if (up_at[sc]) {  /* released and pressed again at once: still held */
			up_at[sc] = 0;
			stat_bounce++;
			return;
		}
		keydown[sc] = 1;
		push_key(SDL_KEYDOWN, sc);
	} else if (keydown[sc] && !up_at[sc]) {
		up_at[sc] = SDL_GetTicks() + 1;
	}
}

static void flush_ups(int all)
{
	unsigned now = SDL_GetTicks() + 1;
	int sc;

	for (sc = 0; sc < SDL_NUM_SCANCODES; sc++)
		if (up_at[sc] && (all || now - up_at[sc] >= BOUNCE_MS)) {
			up_at[sc] = 0;
			keydown[sc] = 0;
			push_key(SDL_KEYUP, sc);
		}
}

static void release_all_keys(void)
{
	int sc;

	for (sc = 0; sc < SDL_NUM_SCANCODES; sc++)
		if (keydown[sc] && !up_at[sc])
			up_at[sc] = 1;
	flush_ups(1);
	mouse_buttons = 0;
}

static void blit(void);

static LRESULT wndproc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
	PAINTSTRUCT ps;
	SDL_Event e;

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
		if (wp >= 32 && wp < 127) {
			memset(&e, 0, sizeof(e));
			e.type = SDL_TEXTINPUT;
			e.text.text[0] = (char)wp;
			push(&e);
		}
		return 0;
	case WM_SYSCHAR:
		return 0;
	case WM_SYSCOMMAND:
		if ((wp & 0xfff0) == SC_KEYMENU)  /* Alt alone: no window menu */
			return 0;
		break;
	case WM_LBUTTONDOWN: mouse_buttons |= SDL_BUTTON(SDL_BUTTON_LEFT); return 0;
	case WM_LBUTTONUP: mouse_buttons &= ~SDL_BUTTON(SDL_BUTTON_LEFT); return 0;
	case WM_RBUTTONDOWN: mouse_buttons |= SDL_BUTTON(SDL_BUTTON_RIGHT); return 0;
	case WM_RBUTTONUP: mouse_buttons &= ~SDL_BUTTON(SDL_BUTTON_RIGHT); return 0;
	case WM_MBUTTONDOWN: mouse_buttons |= SDL_BUTTON(SDL_BUTTON_MIDDLE); return 0;
	case WM_MBUTTONUP: mouse_buttons &= ~SDL_BUTTON(SDL_BUTTON_MIDDLE); return 0;
	case WM_ACTIVATEAPP:
		active = wp != 0;
		ntsnd_active(active);
		if (!active)
			release_all_keys();
		if (full_screen)
			ntpal_activate(active);
		mouse_grab(active && grab);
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
		memset(&e, 0, sizeof(e));
		e.type = SDL_QUIT;
		push(&e);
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
		TranslateMessage(&msg);
		DispatchMessageA(&msg);
	}
	ntpal_flush();
	flush_ups(0);
}

int SDL_PollEvent(SDL_Event *e)
{
	pump();
	if (eq_r == eq_w)
		return 0;
	if (e)
		*e = evq[eq_r++ % EQ];
	return 1;
}

int SDL_WaitEvent(SDL_Event *e)
{
	for (;;) {
		pump();
		if (eq_r != eq_w) {
			if (e)
				*e = evq[eq_r++ % EQ];
			return 1;
		}
		MsgWaitForMultipleObjects(0, NULL, FALSE, 10, QS_ALLINPUT);
	}
}

Uint8 SDL_EventState(Uint32 type, int state) { (void)type; (void)state; return 0; }

int SDL_GetModState(void)
{
	return GetKeyState(VK_NUMLOCK) & 1 ? KMOD_NUM : 0;
}

Uint32 SDL_GetMouseState(int *x, int *y)
{
	if (x)
		*x = 0;
	if (y)
		*y = 0;
	return mouse_buttons;
}

Uint32 SDL_GetRelativeMouseState(int *x, int *y)
{
	POINT p;
	int dx = 0, dy = 0;

	if (mouse_on && active) {
		GetCursorPos(&p);
		dx = p.x - mouse_cx;
		dy = p.y - mouse_cy;
		if (dx || dy)
			SetCursorPos(mouse_cx, mouse_cy);
	}
	if (x)
		*x = dx;
	if (y)
		*y = dy;
	return mouse_buttons;
}

void SDL_WarpMouseInWindow(SDL_Window *w, int x, int y)
{
	(void)w; (void)x; (void)y;
	if (mouse_on)
		SetCursorPos(mouse_cx, mouse_cy);
}

void SDL_SetWindowGrab(SDL_Window *w, SDL_bool on)
{
	(void)w;
	grab = on && (full_screen || use_mouse > 1);
	mouse_grab(grab && active);
}

int SDL_SetRelativeMouseMode(SDL_bool on) { (void)on; return 0; }

int SDL_ShowCursor(int toggle)
{
	if (toggle >= 0 && full_screen)
		hide_cursor(!toggle);
	return !cursor_hidden;
}

/* ---- video ---- */
static struct SDL_Window { int dummy; } the_window;
static struct SDL_Renderer { int dummy; } the_renderer;
static struct SDL_Texture { int dummy; } the_texture;

static void blit(void)
{
	int y;

	if (!hwnd || !frame || noblit)
		return;
	for (y = 0; y < game_h; y++)
		ntpal_copy(sysbuf + y * game_w, (const unsigned char *)frame + y * frame_pitch, game_w);
	ntpal_present(sysbuf, game_w, game_h, dst_x, dst_y, dst_w, dst_h);
}

SDL_Window *SDL_CreateWindow(const char *title, int x, int y, int w, int h, Uint32 flags)
{
	WNDCLASSA wc;
	DWORD style, exstyle = 0;
	RECT r;
	int i, sw, sh;

	(void)x; (void)y; (void)flags;
	game_w = w & ~3;
	game_h = h;
	sysbuf = malloc(game_w * game_h);
	if (!sysbuf)
		return NULL;
	memset(&wc, 0, sizeof(wc));
	wc.lpfnWndProc = wndproc;
	wc.hInstance = inst;
	wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
	wc.style = CS_OWNDC;
	wc.lpszClassName = "Wolf3DNTMIPS";
	RegisterClassA(&wc);

	sw = GetSystemMetrics(SM_CXSCREEN);
	sh = GetSystemMetrics(SM_CYSCREEN);
	if (scale == 2 && (game_w * 2 > sw || game_h * 2 > sh))
		scale = 1;
	if (full_screen) {
		style = WS_POPUP;
		exstyle = WS_EX_TOPMOST;
		r.left = r.top = 0;
		r.right = sw;
		r.bottom = sh;
		dst_w = stretch ? sw : game_w * scale;
		dst_h = stretch ? sh : game_h * scale;
		dst_x = (sw - dst_w) / 2;
		dst_y = (sh - dst_h) / 2;
	} else {
		style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
		dst_w = game_w * scale;
		dst_h = game_h * scale;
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
	hwnd = CreateWindowExA(exstyle, wc.lpszClassName, title, style, r.left, r.top, r.right - r.left,
			       r.bottom - r.top, NULL, NULL, inst, NULL);
	if (!hwnd)
		return NULL;
	hdc = GetDC(hwnd);
	ntpal_init(hdc);
	nt_log("ntvideo: screen %dx%d, %d bpp, %s, game %dx%d, picture %dx%d at %d,%d, palette device %s\n", sw, sh,
	       GetDeviceCaps(hdc, BITSPIXEL), full_screen ? "full screen" : "window", game_w, game_h, dst_w, dst_h,
	       dst_x, dst_y, GetDeviceCaps(hdc, RASTERCAPS) & RC_PALETTE ? "yes" : "no");
	ShowWindow(hwnd, SW_SHOW);
	SetForegroundWindow(hwnd);
	active = 1;
	if (full_screen)
		ntpal_activate(1);
	else
		ntpal_realize();
	UpdateWindow(hwnd);
	stat_t0 = SDL_GetTicks();
	pump();
	return &the_window;
}

void SDL_DestroyWindow(SDL_Window *w)
{
	(void)w;
	restore_display();
}

SDL_Renderer *SDL_CreateRenderer(SDL_Window *w, int index, Uint32 flags)
{
	(void)w; (void)index; (void)flags;
	return &the_renderer;
}

void SDL_DestroyRenderer(SDL_Renderer *r) { (void)r; }
int SDL_SetRenderDrawBlendMode(SDL_Renderer *r, int mode) { (void)r; (void)mode; return 0; }
int SDL_SetHint(const char *name, const char *value) { (void)name; (void)value; return 1; }

SDL_Texture *SDL_CreateTexture(SDL_Renderer *r, Uint32 format, int access, int w, int h)
{
	(void)r; (void)format; (void)access; (void)w; (void)h;
	return &the_texture;
}

void SDL_DestroyTexture(SDL_Texture *t) { (void)t; }

int SDL_UpdateTexture(SDL_Texture *t, const SDL_Rect *rect, const void *pixels, int pitch)
{
	(void)t; (void)rect;
	frame = pixels;
	frame_pitch = pitch;
	return 0;
}

int SDL_RenderCopy(SDL_Renderer *r, SDL_Texture *t, const SDL_Rect *src, const SDL_Rect *dst)
{
	(void)r; (void)t; (void)src; (void)dst;
	return 0;
}

void SDL_RenderPresent(SDL_Renderer *rr)
{
	unsigned t0 = SDL_GetTicks(), t;

	(void)rr;
	blit();
	t = SDL_GetTicks();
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
		       "mismatches), %u key bounces, idle %u%%, free RAM %lu KB\n",
		       stat_frames, t - stat_t0, stat_frames * 1000 / (t - stat_t0),
		       stat_frames * 10000 / (t - stat_t0) % 10, stat_blit_ms / stat_frames,
		       stat_blit_ms * 10 / stat_frames % 10, stat_pal, ntpal_mismatch, stat_bounce,
		       stat_idle_ms * 100 / (t - stat_t0), ms.dwAvailPhys / 1024);
		stat_t0 = t;
		stat_frames = stat_blit_ms = stat_pal = stat_bounce = stat_idle_ms = 0;
		if (logging)
			_commit(_fileno(stdout));  /* the log on disk even if the machine is switched off */
	}
	nt_frame(t);
	pump();
}

SDL_Surface *SDL_CreateRGBSurface(Uint32 flags, int w, int h, int depth, Uint32 rm, Uint32 gm, Uint32 bm,
				  Uint32 am)
{
	SDL_Surface *s;

	(void)flags; (void)rm; (void)gm; (void)bm; (void)am;
	if (depth != 8)
		return NULL;
	s = calloc(1, sizeof(*s));
	if (!s)
		return NULL;
	s->w = w;
	s->h = h;
	s->pitch = (w + 3) & ~3;
	s->pixels = calloc(s->pitch, h);
	if (!s->pixels) {
		free(s);
		return NULL;
	}
	s->format = &s->fmt;
	s->fmt.BitsPerPixel = 8;
	s->fmt.BytesPerPixel = 1;
	s->fmt.palette = &s->pal;
	s->pal.ncolors = 256;
	s->pal.colors = s->cols;
	return s;
}

void SDL_FreeSurface(SDL_Surface *s)
{
	if (!s)
		return;
	free(s->pixels);
	free(s);
}

/* the palette of any surface is the screen's palette (Wolf4SDL sets the same colours on both) */
int SDL_SetPaletteColors(SDL_Palette *p, const SDL_Color *c, int first, int n)
{
	unsigned char rgb[768];
	int i;

	for (i = 0; i < n && first + i < 256; i++)
		p->colors[first + i] = c[i];
	for (i = 0; i < 256; i++) {
		rgb[3 * i] = p->colors[i].r;
		rgb[3 * i + 1] = p->colors[i].g;
		rgb[3 * i + 2] = p->colors[i].b;
	}
	if (!hwnd || (pal_set && !memcmp(rgb, shown, sizeof(rgb))))
		return 0;
	memcpy(shown, rgb, sizeof(rgb));
	pal_set = 1;
	ntpal_set(rgb);
	stat_pal++;
	return 0;
}

int SDL_FillRect(SDL_Surface *s, const SDL_Rect *r, Uint32 color)
{
	int x0 = 0, y0 = 0, w = s->w, h = s->h, y;

	if (r) {
		x0 = r->x;
		y0 = r->y;
		w = r->w;
		h = r->h;
		if (x0 < 0) { w += x0; x0 = 0; }
		if (y0 < 0) { h += y0; y0 = 0; }
		if (x0 + w > s->w) w = s->w - x0;
		if (y0 + h > s->h) h = s->h - y0;
	}
	for (y = y0; y < y0 + h && w > 0; y++)
		memset((unsigned char *)s->pixels + y * s->pitch + x0, (int)color, w);
	return 0;
}

int SDL_BlitSurface(SDL_Surface *src, const SDL_Rect *sr, SDL_Surface *dst, SDL_Rect *dr)
{
	int sx = 0, sy = 0, w = src->w, h = src->h, dx = 0, dy = 0, y;

	if (sr) {
		sx = sr->x;
		sy = sr->y;
		w = sr->w;
		h = sr->h;
	}
	if (dr) {
		dx = dr->x;
		dy = dr->y;
	}
	if (dx + w > dst->w)
		w = dst->w - dx;
	if (dy + h > dst->h)
		h = dst->h - dy;
	if (src->pitch == dst->pitch && !sx && !dx && w == src->w && w == dst->w) {
		memcpy((unsigned char *)dst->pixels + dy * dst->pitch,
		       (unsigned char *)src->pixels + sy * src->pitch, (size_t)h * src->pitch);
		return 0;
	}
	for (y = 0; y < h; y++)
		memcpy((unsigned char *)dst->pixels + (dy + y) * dst->pitch + dx,
		       (unsigned char *)src->pixels + (sy + y) * src->pitch + sx, w);
	return 0;
}

int SDL_LockSurface(SDL_Surface *s) { (void)s; return 0; }
void SDL_UnlockSurface(SDL_Surface *s) { (void)s; }

Uint32 SDL_MapRGBA(const SDL_PixelFormat *f, Uint8 r, Uint8 g, Uint8 b, Uint8 a)
{
	(void)f; (void)a;
	return (Uint32)r << 16 | (Uint32)g << 8 | b;
}

int SDL_SaveBMP(SDL_Surface *s, const char *file) { (void)s; (void)file; return -1; }

/* ---- system ---- */
int SDL_Init(Uint32 flags) { (void)flags; return 0; }

void SDL_Quit(void)
{
	restore_display();
}

const char *SDL_GetError(void)
{
	return "no error text";
}

int SDL_ShowSimpleMessageBox(Uint32 flags, const char *title, const char *msg, SDL_Window *w)
{
	(void)w;
	nt_log("%s: %s\n", flags == SDL_MESSAGEBOX_ERROR ? "ERROR" : "message", msg);
	fflush(stdout);
	closing = 1;
	ntsnd_active(0);
	restore_display();
	if (hwnd) {
		DestroyWindow(hwnd);
		hwnd = NULL;
	}
	MessageBoxA(NULL, msg, title, MB_OK | MB_SETFOREGROUND | MB_TOPMOST |
		    (flags == SDL_MESSAGEBOX_ERROR ? MB_ICONERROR : MB_ICONINFORMATION));
	return 0;
}

DWORD GetFileAttributesA(const char *);

int nt_stat(const char *path, struct stat *st)
{
	DWORD a = GetFileAttributesA(path);

	if (a == 0xffffffff)
		return -1;
	st->st_size = 0;
	st->st_mode = a & 0x10 ? 0040000 : 0100000;
	return 0;
}

/* an exception that nobody handles: code, address and a few registers into the log */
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

extern signed char fullscreen;

int WinMain(HINSTANCE hi, HINSTANCE prev, LPSTR cmd, int show)
{
	static char path[MAX_PATH], line[1024];
	static char *argv[64], *wargv[64];
	LARGE_INTEGER f;
	char *p;
	int argc, wargc = 1, i;

	(void)prev;
	(void)show;
	inst = hi;
	/* data files, config, savegames and the log live next to the EXE */
	GetModuleFileNameA(NULL, path, sizeof(path));
	p = strrchr(path, '\\');
	if (p) {
		*p = 0;
		SetCurrentDirectoryA(path);
	}
	strncpy(line, cmd, sizeof(line) - 1);
	argc = split_args(line, argv, 64);
	wargv[0] = "wolf3d";
	for (i = 0; i < argc; i++) {
		const char *a = argv[i];

		if (!strcmp(a, "-window"))
			full_screen = 0;
		else if (!strcmp(a, "-stretch"))
			stretch = 1;
		else if (!strcmp(a, "-stats"))
			nt_stats = 1;
		else if (!strcmp(a, "-diag"))
			nt_diag = nt_stats = 1;
		else if (!strcmp(a, "-nolog"))
			logging = 0;
		else if (!strcmp(a, "-nosound"))
			nt_nosound = 1;
		else if (!strcmp(a, "-sndlead") && i + 1 < argc)
			nt_sndlead = atoi(argv[++i]);
		else if (!strcmp(a, "-nomouse"))
			use_mouse = 0;
		else if (!strcmp(a, "-mouse"))
			use_mouse = 2;
		else if (!strcmp(a, "-showcursor"))
			cursor_keep = 1;
		else if (!strcmp(a, "-scale") && i + 1 < argc)
			scale = atoi(argv[++i]) == 1 ? 1 : 2;
		else if (!strcmp(a, "-blit") && i + 1 < argc)
			noblit = !strcmp(argv[++i], "none");
		else if (wargc < 63)
			wargv[wargc++] = argv[i];
	}
	wargv[wargc] = NULL;
	if (logging) {
		freopen("wolf3d.log", "w", stdout);
		setvbuf(stdout, NULL, _IONBF, 0);
		printf("args:");
		for (i = 0; i < argc; i++)
			printf(" %s", argv[i]);
		printf("\n");
	}
	SetUnhandledExceptionFilter(crash_filter);
	QueryPerformanceFrequency(&f);
	QueryPerformanceCounter(&qpc_base);
	qpc_per_ms = (unsigned)(f.QuadPart / 1000);
	if (!qpc_per_ms)
		qpc_per_ms = 1;
	nt_log("timer: %u counts per ms\n", qpc_per_ms);
	fullscreen = (signed char)full_screen;
	atexit(restore_display);
	return wolf_main(wargc, wargv);
}

unsigned nt_tickcount(void)
{
	return GetTickCount();
}
