/* Win32 platform layer for Quake on Windows NT 4.0 MIPS (ps2nt): WinMain, Sys_*, VID_*, IN_*.
   Replaces quakegeneric's sys_null.c, vid_null.c, in_null.c and its quakegeneric_*.c backends.

   Video: Quake draws 8-bit pixels into vid.buffer (320x200 by default). VID_Update remaps them to
   system palette slots (apps/common/ntpal.h: identity palette, SYSPAL_NOSTATIC while active) and
   blits with StretchDIBits (2x) or SetDIBitsToDevice (1x), DIB_PAL_COLORS. Palette flashes
   (damage, bonus, underwater) only rewrite the slots: no GDI colour mapping is involved.
   Sound: qsnd.c. Network: loopback only (net_loop/net_none). */
#include "quakedef.h"
#include "d_local.h"
#include <windows.h>
#include <direct.h>

#include "../../common/ntpal.h"
#include "../../common/ntsnd.h"

/* ---- options and state ---- */
static HINSTANCE inst;
static HWND hwnd;
static HDC hdc;
static int scale = 2, full_screen = 1, stretch, noblit, stats, use_mouse = 1, logging = 1, keylog, diag;
extern int diag_keydown, diag_keyrepeat, diag_keyup, diag_qdown, diag_qup;
void Diag_FPTest(void);
void Diag_Frame(void);
extern int hunk_size, hunk_low_used, hunk_high_used;
static int hunk_max;
static int width = 320, height = 200;
static int dst_x, dst_y, dst_w, dst_h;
static int active, closing;
static byte *sysbuf;  /* vid.buffer through remap */
static int mouse_on, mouse_cx, mouse_cy;
static unsigned stat_t0, stat_frames, stat_blit_ms, stat_pal;
qboolean isDedicated;

#define KQ 256
static unsigned short keyq[KQ];
static unsigned kq_r, kq_w;
static unsigned char down[256];

/* ---- log ---- */
static void log_line(const char *fmt, ...)
{
	va_list ap;

	if (!logging)
		return;
	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
}

static void hide_cursor(int hide);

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

/* ---- keyboard ---- */
static int vk_to_quake(WPARAM vk)
{
	if (vk >= 'A' && vk <= 'Z')
		return (int)(vk - 'A' + 'a');
	if (vk >= '0' && vk <= '9')
		return (int)vk;
	if (vk >= VK_F1 && vk <= VK_F12)
		return K_F1 + (int)(vk - VK_F1);
	switch (vk) {
	case VK_LEFT: return K_LEFTARROW;
	case VK_RIGHT: return K_RIGHTARROW;
	case VK_UP: return K_UPARROW;
	case VK_DOWN: return K_DOWNARROW;
	case VK_CONTROL: return K_CTRL;
	case VK_SHIFT: return K_SHIFT;
	case VK_MENU: return K_ALT;
	case VK_SPACE: return K_SPACE;
	case VK_RETURN: return K_ENTER;
	case VK_ESCAPE: return K_ESCAPE;
	case VK_TAB: return K_TAB;
	case VK_BACK: return K_BACKSPACE;
	case VK_PAUSE: return K_PAUSE;
	case VK_HOME: return K_HOME;
	case VK_END: return K_END;
	case VK_PRIOR: return K_PGUP;
	case VK_NEXT: return K_PGDN;
	case VK_INSERT: return K_INS;
	case VK_DELETE: return K_DEL;
	case VK_OEM_MINUS: case VK_SUBTRACT: return '-';
	case VK_OEM_PLUS: return '=';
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

static void queue_key(int pressed, int k)
{
	if (kq_w - kq_r >= KQ)
		return;
	keyq[kq_w++ % KQ] = (unsigned short)(pressed << 15 | k);
}

static void key_event(int pressed, WPARAM vk, LPARAM lp)
{
	int k = vk_to_quake(vk);

	if (((lp >> 16) & 0x1ff) == 0x29)  /* the key under Esc is the console key in any layout */
		k = '`';
	if (keylog && pressed && host_initialized)
		Con_Printf("key: vk 0x%02x scan 0x%02x -> %d\n", (unsigned)vk, (unsigned)(lp >> 16) & 0x1ff, k);
	if (!k || vk > 255)
		return;
	if (pressed == down[vk] && !pressed)
		return;
	down[vk] = (unsigned char)pressed;
	queue_key(pressed, k);
}

static void release_all_keys(void)
{
	int i;

	for (i = 0; i < 256; i++)
		if (down[i])
			key_event(0, i, 0);
}

/* ---- mouse: pointer held in the middle of the window, deltas per frame ---- */
static int cursor_hidden, cursor_keep;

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
	POINT p;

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
	p.x = (r.left + r.right) / 2;
	p.y = (r.top + r.bottom) / 2;
	mouse_cx = p.x;
	mouse_cy = p.y;
	SetCapture(hwnd);
	ClipCursor(&r);
	SetCursorPos(mouse_cx, mouse_cy);
}

/* ---- video ---- */
static void blit(void)
{
	if (!hwnd || !vid.buffer || noblit)
		return;
	ntpal_copy(sysbuf, vid.buffer, width * height);
	ntpal_present(sysbuf, width, height, dst_x, dst_y, dst_w, dst_h);
}

static void pump(void);

static LRESULT wndproc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
	PAINTSTRUCT ps;

	switch (m) {
	case WM_KEYDOWN:
	case WM_SYSKEYDOWN:
		if (lp & 0x40000000)
			diag_keyrepeat++;
		else
			diag_keydown++;
		if (m == WM_SYSKEYDOWN && wp == VK_F1 + 3)  /* Alt+F4 */
			break;
		key_event(1, wp, lp);
		return 0;
	case WM_KEYUP:
	case WM_SYSKEYUP:
		diag_keyup++;
		key_event(0, wp, lp);
		return 0;
	case WM_SYSCHAR:
		return 0;
	case WM_SYSCOMMAND:
		if ((wp & 0xfff0) == SC_KEYMENU)  /* Alt alone: no window menu */
			return 0;
		break;
	case WM_LBUTTONDOWN: queue_key(1, K_MOUSE1); return 0;
	case WM_LBUTTONUP: queue_key(0, K_MOUSE1); return 0;
	case WM_RBUTTONDOWN: queue_key(1, K_MOUSE2); return 0;
	case WM_RBUTTONUP: queue_key(0, K_MOUSE2); return 0;
	case WM_MBUTTONDOWN: queue_key(1, K_MOUSE3); return 0;
	case WM_MBUTTONUP: queue_key(0, K_MOUSE3); return 0;
	case 0x020A: /* WM_MOUSEWHEEL */
		queue_key(1, (short)HIWORD(wp) > 0 ? K_MWHEELUP : K_MWHEELDOWN);
		queue_key(0, (short)HIWORD(wp) > 0 ? K_MWHEELUP : K_MWHEELDOWN);
		return 0;
	case WM_ACTIVATEAPP:
		active = wp != 0;
		ntsnd_active(active);
		if (!active)
			release_all_keys();
		if (full_screen)
			ntpal_activate(active);
		mouse_grab(active && full_screen);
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
		if (host_initialized)
			Cbuf_AddText("quit\n");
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
}

viddef_t vid;
static short *zbuffer;
static byte *surfcache;

void VID_SetPalette(unsigned char *palette)
{
	ntpal_set(palette);
	stat_pal++;
}

void VID_ShiftPalette(unsigned char *palette)
{
	VID_SetPalette(palette);
}

void VID_Init(unsigned char *palette)
{
	WNDCLASSA wc;
	DWORD style, exstyle = 0;
	RECT r;
	int i, sw, sh, cache;

	if (COM_CheckParm("-window"))
		full_screen = 0;
	if (COM_CheckParm("-stretch"))
		stretch = 1;
	stats = COM_CheckParm("-stats") != 0;
	i = COM_CheckParm("-scale");
	if (i && i + 1 < com_argc)
		scale = Q_atoi(com_argv[i + 1]) == 1 ? 1 : 2;
	i = COM_CheckParm("-width");
	if (i && i + 1 < com_argc)
		width = Q_atoi(com_argv[i + 1]);
	i = COM_CheckParm("-height");
	if (i && i + 1 < com_argc)
		height = Q_atoi(com_argv[i + 1]);
	width &= ~7;
	if (width < 320)
		width = 320;
	if (height < 200)
		height = 200;
	if (width > 640)
		width = 640;
	if (height > 480)
		height = 480;
	i = COM_CheckParm("-blit");
	noblit = i && i + 1 < com_argc && !strcmp(com_argv[i + 1], "none");
	if (COM_CheckParm("-nomouse"))
		use_mouse = 0;
	keylog = COM_CheckParm("-keylog") != 0;
	cursor_keep = COM_CheckParm("-showcursor") != 0;

	vid.width = vid.conwidth = width;
	vid.height = vid.conheight = height;
	vid.maxwarpwidth = WARP_WIDTH;
	vid.maxwarpheight = WARP_HEIGHT;
	vid.numpages = 1;
	vid.colormap = host_colormap;
	vid.fullbright = 256 - LittleLong(*((int *)vid.colormap + 2048));
	vid.buffer = vid.conbuffer = malloc(width * height);
	vid.rowbytes = vid.conrowbytes = width;
	vid.direct = 0;
	sysbuf = malloc(width * height);
	zbuffer = malloc(width * height * sizeof(short));
	d_pzbuffer = zbuffer;
	cache = D_SurfaceCacheForRes(width, height);
	surfcache = malloc(cache);
	if (!vid.buffer || !sysbuf || !zbuffer || !surfcache)
		Sys_Error("VID_Init: out of memory");
	D_InitCaches(surfcache, cache);

	memset(&wc, 0, sizeof(wc));
	wc.lpfnWndProc = wndproc;
	wc.hInstance = inst;
	wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
	wc.style = CS_OWNDC;
	wc.lpszClassName = "QuakeNTMIPS";
	RegisterClassA(&wc);

	sw = GetSystemMetrics(SM_CXSCREEN);
	sh = GetSystemMetrics(SM_CYSCREEN);
	if (scale == 2 && (width * 2 > sw || height * 2 > sh))
		scale = 1;
	if (full_screen) {
		style = WS_POPUP;
		exstyle = WS_EX_TOPMOST;
		r.left = r.top = 0;
		r.right = sw;
		r.bottom = sh;
		dst_w = stretch ? sw : width * scale;
		dst_h = stretch ? sh : height * scale;
		dst_x = (sw - dst_w) / 2;
		dst_y = (sh - dst_h) / 2;
	} else {
		style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
		stretch = 0;
		use_mouse = use_mouse && COM_CheckParm("-mouse");
		dst_w = width * scale;
		dst_h = height * scale;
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
	/* displayed pixel width / height (Quake's vid.aspect) */
	vid.aspect = ((float)dst_w / (float)width) / ((float)dst_h / (float)height);

	hwnd = CreateWindowExA(exstyle, wc.lpszClassName, "Quake", style, r.left, r.top, r.right - r.left,
			       r.bottom - r.top, NULL, NULL, inst, NULL);
	if (!hwnd)
		Sys_Error("cannot create the window (error %lu)", GetLastError());
	hdc = GetDC(hwnd);
	ntpal_init(hdc);
	log_line("ntvideo: screen %dx%d, %d bpp, %s, Quake %dx%d, picture %dx%d at %d,%d, palette device %s, "
		 "surface cache %d KB\n", sw, sh, GetDeviceCaps(hdc, BITSPIXEL), full_screen ? "full screen" : "window",
		 width, height, dst_w, dst_h, dst_x, dst_y, GetDeviceCaps(hdc, RASTERCAPS) & RC_PALETTE ? "yes" : "no",
		 cache / 1024);
	ShowWindow(hwnd, SW_SHOW);
	SetForegroundWindow(hwnd);
	active = 1;
	if (full_screen)
		ntpal_activate(1);
	else
		ntpal_realize();
	VID_SetPalette(palette);
	mouse_grab(full_screen);
	stat_t0 = GetTickCount();
	UpdateWindow(hwnd);
	pump();
}

void VID_Shutdown(void)
{
	restore_display();
}

void VID_Update(vrect_t *rects)
{
	unsigned t = GetTickCount();

	(void)rects;
	blit();
	stat_blit_ms += GetTickCount() - t;
	stat_frames++;
	if (hunk_low_used + hunk_high_used > hunk_max)
		hunk_max = hunk_low_used + hunk_high_used;
	if (stats && t - stat_t0 >= 10000) {
		MEMORYSTATUS ms;
		char b[512];

		ntsnd_stats(b, sizeof(b));
		log_line("%s", b);
		ms.dwLength = sizeof(ms);
		GlobalMemoryStatus(&ms);
		log_line("ntvideo: %u frames in %u ms = %u.%u fps, blit %u ms/frame, %u palette changes (%u slot "
			 "mismatches), hunk used %d KB (max %d of %d), free RAM %lu KB, free page file %lu KB\n",
			 stat_frames, t - stat_t0, stat_frames * 1000 / (t - stat_t0),
			 stat_frames * 10000 / (t - stat_t0) % 10, stat_blit_ms / stat_frames, stat_pal, ntpal_mismatch,
			 (hunk_low_used + hunk_high_used) / 1024, hunk_max / 1024, hunk_size / 1024,
			 ms.dwAvailPhys / 1024, ms.dwAvailPageFile / 1024);
		stat_t0 = t;
		stat_frames = stat_blit_ms = stat_pal = 0;
	}
}

void D_BeginDirectRect(int x, int y, byte *pbitmap, int width, int height) {}
void D_EndDirectRect(int x, int y, int width, int height) {}

/* ---- input ---- */
void IN_Init(void)
{
	if (use_mouse && !COM_CheckParm("-nomlook"))
		Cbuf_AddText("+mlook\n");
}

void IN_Shutdown(void)
{
	mouse_grab(0);
}

void IN_Commands(void) {}

void IN_ClearStates(void) {}

void IN_Move(usercmd_t *cmd)
{
	POINT p;
	float mx, my;

	if (!mouse_on || !active)
		return;
	GetCursorPos(&p);
	if (p.x == mouse_cx && p.y == mouse_cy)
		return;
	SetCursorPos(mouse_cx, mouse_cy);
	mx = (float)(p.x - mouse_cx) * sensitivity.value;
	my = (float)(p.y - mouse_cy) * sensitivity.value;
	if ((in_strafe.state & 1) || (lookstrafe.value && (in_mlook.state & 1)))
		cmd->sidemove += m_side.value * mx;
	else
		cl.viewangles[YAW] -= m_yaw.value * mx;
	if (in_mlook.state & 1)
		V_StopPitchDrift();
	if ((in_mlook.state & 1) && !(in_strafe.state & 1)) {
		cl.viewangles[PITCH] += m_pitch.value * my;
		if (cl.viewangles[PITCH] > 80)
			cl.viewangles[PITCH] = 80;
		if (cl.viewangles[PITCH] < -70)
			cl.viewangles[PITCH] = -70;
	} else {
		cmd->forwardmove -= m_forward.value * my;
	}
}

/* ---- system ---- */
#define MAX_HANDLES 32
static FILE *sys_handles[MAX_HANDLES];

static int findhandle(void)
{
	int i;

	for (i = 1; i < MAX_HANDLES; i++)
		if (!sys_handles[i])
			return i;
	Sys_Error("out of handles");
	return -1;
}

int Sys_FileOpenRead(char *path, int *hndl)
{
	FILE *f;
	int i = findhandle(), len;

	f = fopen(path, "rb");
	if (!f) {
		*hndl = -1;
		return -1;
	}
	sys_handles[i] = f;
	*hndl = i;
	fseek(f, 0, SEEK_END);
	len = ftell(f);
	fseek(f, 0, SEEK_SET);
	return len;
}

int Sys_FileOpenWrite(char *path)
{
	FILE *f;
	int i = findhandle();

	f = fopen(path, "wb");
	if (!f)
		Sys_Error("Error opening %s", path);
	sys_handles[i] = f;
	return i;
}

void Sys_FileClose(int handle)
{
	fclose(sys_handles[handle]);
	sys_handles[handle] = NULL;
}

void Sys_FileSeek(int handle, int position)
{
	fseek(sys_handles[handle], position, SEEK_SET);
}

int Sys_FileRead(int handle, void *dest, int count)
{
	return (int)fread(dest, 1, count, sys_handles[handle]);
}

int Sys_FileWrite(int handle, void *data, int count)
{
	return (int)fwrite(data, 1, count, sys_handles[handle]);
}

int Sys_FileTime(char *path)
{
	FILE *f = fopen(path, "rb");

	if (f) {
		fclose(f);
		return 1;
	}
	return -1;
}

void Sys_mkdir(char *path)
{
	_mkdir(path);
}

void Sys_MakeCodeWriteable(unsigned long startaddr, unsigned long length) {}

void Sys_DebugLog(char *file, char *fmt, ...)
{
	va_list ap;
	FILE *f = fopen(file, "a");

	if (!f)
		return;
	va_start(ap, fmt);
	vfprintf(f, fmt, ap);
	va_end(ap);
	fclose(f);
}

void Sys_Error(char *error, ...)
{
	static int in_error;
	char text[1024];
	va_list ap;

	va_start(ap, error);
	vsnprintf(text, sizeof(text), error, ap);
	va_end(ap);
	log_line("Sys_Error: %s\n", text);
	fflush(stdout);
	if (in_error++)
		ExitProcess(2);
	closing = 1;
	ntsnd_active(0);
	restore_display();
	if (hwnd) {
		DestroyWindow(hwnd);
		hwnd = NULL;
	}
	MessageBoxA(NULL, text, "Quake Error", MB_OK | MB_ICONERROR | MB_SETFOREGROUND | MB_TOPMOST);
	exit(1);
}

void Sys_Printf(char *fmt, ...)
{
	va_list ap;

	if (!logging)
		return;
	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
}

void Sys_Quit(void)
{
	closing = 1;
	restore_display();
	fflush(stdout);
	if (hwnd) {
		DestroyWindow(hwnd);
		hwnd = NULL;
	}
	exit(0);
}

/* seconds since start, from the HAL's 294.912 MHz counter */
static LARGE_INTEGER qpc_base, qpc_freq;
static float qpc_ffreq;

float Sys_FloatTime(void)
{
	LARGE_INTEGER now;
	unsigned long long d;
	unsigned sec, rem;

	QueryPerformanceCounter(&now);
	d = (unsigned long long)(now.QuadPart - qpc_base.QuadPart);
	sec = (unsigned)(d / (unsigned long long)qpc_freq.QuadPart);
	rem = (unsigned)(d - (unsigned long long)sec * (unsigned long long)qpc_freq.QuadPart);
	return (float)sec + (float)rem / qpc_ffreq;
}

char *Sys_ConsoleInput(void)
{
	return NULL;
}

void Sys_Sleep(void)
{
	Sleep(1);
}

/* A key-up followed within 60 ms by a key-down of the same key is a bounce, not a release: in
   PCSX2 (X auto-repeat) a held key arrives as 15-25 up/down pairs a second, and Quake's
   CL_KeyState then gives 0, 0.25, 0.5 or 0.75 of the move instead of 1. So key-ups wait 60 ms. */
#define BOUNCE 0.06f
static float up_at[256];  /* time of a key-up not yet given to Quake, 0 = none */
static int bounced;

void Sys_SendKeyEvents(void)
{
	float now;
	int k;

	pump();
	now = Sys_FloatTime() + 1.0f;  /* + 1: 0 means "none" */
	while (kq_r != kq_w) {
		unsigned short e = keyq[kq_r++ % KQ];
		int key = e & 0x7fff, down = (e >> 15) != 0;

		if (key < 256 && !down) {
			up_at[key] = now;
			continue;
		}
		if (key < 256 && up_at[key] != 0.0f) {
			up_at[key] = 0.0f;  /* released and pressed again at once: still held */
			bounced++;
			continue;
		}
		if (down)
			diag_qdown++;
		Key_Event(key, down);
	}
	for (k = 0; k < 256; k++)
		if (up_at[k] != 0.0f && now - up_at[k] >= BOUNCE) {
			up_at[k] = 0.0f;
			diag_qup++;
			Key_Event(k, false);
		}
}

int Sys_KeyBounces(void)
{
	int n = bounced;

	bounced = 0;
	return n;
}

void Sys_HighFPPrecision(void) {}
void Sys_LowFPPrecision(void) {}
void Sys_SetFPCW(void) {}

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
UINT SetErrorMode(UINT);

static LONG crash_filter(exc_pointers *e)
{
	DWORD *c = e->ctx;

	log_line("EXCEPTION 0x%08lx at %p, info %08lx %08lx; ra %08lx sp %08lx a0 %08lx v0 %08lx\n",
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

int WinMain(HINSTANCE hi, HINSTANCE prev, LPSTR cmd, int show)
{
	static char path[MAX_PATH], line[1024];
	static char *argv[MAX_NUM_ARGVS];
	static quakeparms_t parms;
	MEMORYSTATUS ms;
	float oldtime, newtime;
	char *p;
	int argc, i, last;

	(void)prev;
	(void)show;
	inst = hi;
	/* id1\, config, savegames and the log live next to the EXE */
	GetModuleFileNameA(NULL, path, sizeof(path));
	p = strrchr(path, '\\');
	if (p) {
		*p = 0;
		SetCurrentDirectoryA(path);
	}
	strncpy(line, cmd, sizeof(line) - 1);
	argv[0] = "quake";
	argc = 1 + split_args(line, argv + 1, MAX_NUM_ARGVS - 1);
	COM_InitArgv(argc, argv);
	if (COM_CheckParm("-nolog"))
		logging = 0;
	if (logging) {
		freopen("quake.log", "w", stdout);
		setvbuf(stdout, NULL, _IONBF, 0);
		for (i = 0; i < argc; i++)
			printf("%s%s", i ? " " : "args: ", argv[i]);
		printf("\n");
	}
	SetUnhandledExceptionFilter(crash_filter);
	QueryPerformanceFrequency(&qpc_freq);
	QueryPerformanceCounter(&qpc_base);
	if (!qpc_freq.QuadPart)
		qpc_freq.QuadPart = 1;
	qpc_ffreq = (float)(unsigned)qpc_freq.QuadPart;

	parms.memsize = 10 * 1024 * 1024;
	i = COM_CheckParm("-mem");
	if (i && i + 1 < com_argc)
		parms.memsize = Q_atoi(com_argv[i + 1]) * 1024 * 1024;
	i = COM_CheckParm("-heapsize");
	if (i && i + 1 < com_argc)
		parms.memsize = Q_atoi(com_argv[i + 1]) * 1024;
	ms.dwLength = sizeof(ms);
	GlobalMemoryStatus(&ms);
	log_line("memory: %lu KB physical, %lu KB free; hunk %d KB\n", ms.dwTotalPhys / 1024,
		 ms.dwAvailPhys / 1024, parms.memsize / 1024);
	parms.membase = malloc(parms.memsize);
	if (!parms.membase)
		Sys_Error("Not enough memory free (%d KB); try -mem 8", parms.memsize / 1024);
	parms.basedir = ".";
	parms.argc = com_argc;
	parms.argv = com_argv;
	atexit(restore_display);
	diag = COM_CheckParm("-diag") != 0;
	if (diag || COM_CheckParm("-stats"))
		Diag_FPTest();
	Host_Init(&parms);
	GlobalMemoryStatus(&ms);
	log_line("memory after start: %lu KB free\n", ms.dwAvailPhys / 1024);

	oldtime = Sys_FloatTime();
	for (;;) {
		if (!active && !cls.timedemo)
			Sleep(50);
		newtime = Sys_FloatTime();
		last = host_framecount;
		Host_Frame(newtime - oldtime);
		oldtime = newtime;
		if (diag && host_framecount != last)
			Diag_Frame();
		if (host_framecount == last && !cls.timedemo)
			Sleep(1);
	}
}
