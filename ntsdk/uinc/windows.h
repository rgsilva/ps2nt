/* Win32 subset for NT 4.0 MIPS user programs (ntsdk's own text; values and layouts as in the
   Win32 API). On MIPS, WINAPI/CALLBACK need no attribute: Win32 uses the plain o32 convention. */
#ifndef _NTU_WINDOWS_H
#define _NTU_WINDOWS_H
#include "_ntu.h"
#include <stdarg.h>
_NTU_BEGIN

#define WINAPI
#define CALLBACK
#define APIENTRY
#define CONST const
#define VOID void
#define FALSE 0
#define TRUE 1
#ifndef NULL
#define NULL ((void *)0)
#endif
#define MAX_PATH 260
#define INFINITE 0xffffffffu

typedef int BOOL;
typedef unsigned char BYTE;
typedef unsigned short WORD;
typedef unsigned long DWORD;
typedef long LONG;
typedef unsigned int UINT;
typedef int INT;
typedef char CHAR;
typedef short SHORT;
typedef unsigned short WCHAR;
typedef unsigned long ULONG;
typedef float FLOAT;
typedef void *PVOID, *LPVOID;
typedef const void *LPCVOID;
typedef char *LPSTR;
typedef const char *LPCSTR;
typedef WCHAR *LPWSTR;
typedef const WCHAR *LPCWSTR;
typedef BYTE *LPBYTE;
typedef DWORD *LPDWORD;
typedef LONG *LPLONG;
typedef BOOL *LPBOOL;
typedef UINT WPARAM;
typedef LONG LPARAM;
typedef LONG LRESULT;
typedef WORD ATOM;
typedef DWORD COLORREF;
typedef void *HANDLE;
typedef HANDLE HWND, HDC, HINSTANCE, HMODULE, HGDIOBJ, HBITMAP, HPALETTE, HBRUSH, HPEN, HFONT,
	HICON, HCURSOR, HMENU, HRGN, HGLOBAL, HLOCAL, HKEY, HACCEL;
typedef union { struct { DWORD LowPart; LONG HighPart; } u; long long QuadPart; } LARGE_INTEGER;

typedef struct { LONG left, top, right, bottom; } RECT, *LPRECT;
typedef struct { LONG x, y; } POINT, *LPPOINT;
typedef struct { LONG cx, cy; } SIZE;
typedef struct {
	HWND hwnd;
	UINT message;
	WPARAM wParam;
	LPARAM lParam;
	DWORD time;
	POINT pt;
} MSG, *LPMSG;
typedef LRESULT (*WNDPROC)(HWND, UINT, WPARAM, LPARAM);
typedef struct {
	UINT style;
	WNDPROC lpfnWndProc;
	int cbClsExtra;
	int cbWndExtra;
	HINSTANCE hInstance;
	HICON hIcon;
	HCURSOR hCursor;
	HBRUSH hbrBackground;
	LPCSTR lpszMenuName;
	LPCSTR lpszClassName;
} WNDCLASSA;
typedef struct {
	HDC hdc;
	BOOL fErase;
	RECT rcPaint;
	BOOL fRestore;
	BOOL fIncUpdate;
	BYTE rgbReserved[32];
} PAINTSTRUCT;
typedef struct {
	DWORD cb;
	LPSTR lpReserved, lpDesktop, lpTitle;
	DWORD dwX, dwY, dwXSize, dwYSize, dwXCountChars, dwYCountChars, dwFillAttribute, dwFlags;
	WORD wShowWindow, cbReserved2;
	LPBYTE lpReserved2;
	HANDLE hStdInput, hStdOutput, hStdError;
} STARTUPINFOA;
typedef struct {
	DWORD dwLength, dwMemoryLoad, dwTotalPhys, dwAvailPhys, dwTotalPageFile, dwAvailPageFile,
		dwTotalVirtual, dwAvailVirtual;
} MEMORYSTATUS;

/* GDI */
typedef struct { BYTE rgbBlue, rgbGreen, rgbRed, rgbReserved; } RGBQUAD;
typedef struct {
	DWORD biSize;
	LONG biWidth;
	LONG biHeight;
	WORD biPlanes;
	WORD biBitCount;
	DWORD biCompression;
	DWORD biSizeImage;
	LONG biXPelsPerMeter;
	LONG biYPelsPerMeter;
	DWORD biClrUsed;
	DWORD biClrImportant;
} BITMAPINFOHEADER;
typedef struct {
	BITMAPINFOHEADER bmiHeader;
	RGBQUAD bmiColors[1];
} BITMAPINFO;
typedef struct { BYTE peRed, peGreen, peBlue, peFlags; } PALETTEENTRY;
typedef struct {
	WORD palVersion;
	WORD palNumEntries;
	PALETTEENTRY palPalEntry[1];
} LOGPALETTE;
#define RGB(r, g, b) ((COLORREF)((BYTE)(r) | ((WORD)(BYTE)(g) << 8) | ((DWORD)(BYTE)(b) << 16)))
#define BI_RGB 0
#define DIB_RGB_COLORS 0
#define DIB_PAL_COLORS 1
#define SRCCOPY 0x00CC0020
#define PC_RESERVED 0x01
#define PC_EXPLICIT 0x02
#define PC_NOCOLLAPSE 0x04
#define SYSPAL_STATIC 1
#define SYSPAL_NOSTATIC 2
#define COLORONCOLOR 3
#define STRETCH_DELETESCANS COLORONCOLOR
#define BITSPIXEL 12
#define PLANES 14
#define SIZEPALETTE 104
#define NUMRESERVED 106
#define RASTERCAPS 38
#define RC_PALETTE 0x0100
#define HORZRES 8
#define VERTRES 10
#define TRANSPARENT 1
#define OPAQUE 2
#define BLACK_BRUSH 4
#define WHITE_BRUSH 0
#define DEFAULT_PALETTE 15
#define GDI_ERROR 0xFFFFFFFFu

HBITMAP CreateDIBSection(HDC, const BITMAPINFO *, UINT, void **, HANDLE, DWORD);
UINT SetDIBColorTable(HDC, UINT, UINT, const RGBQUAD *);
HDC CreateCompatibleDC(HDC);
BOOL DeleteDC(HDC);
HGDIOBJ SelectObject(HDC, HGDIOBJ);
BOOL DeleteObject(HGDIOBJ);
HGDIOBJ GetStockObject(int);
BOOL BitBlt(HDC, int, int, int, int, HDC, int, int, DWORD);
BOOL StretchBlt(HDC, int, int, int, int, HDC, int, int, int, int, DWORD);
int StretchDIBits(HDC, int, int, int, int, int, int, int, int, const void *, const BITMAPINFO *,
	UINT, DWORD);
int SetDIBitsToDevice(HDC, int, int, DWORD, DWORD, int, int, UINT, UINT, const void *,
	const BITMAPINFO *, UINT);
int SetStretchBltMode(HDC, int);
HPALETTE CreatePalette(const LOGPALETTE *);
HPALETTE SelectPalette(HDC, HPALETTE, BOOL);
UINT RealizePalette(HDC);
UINT SetPaletteEntries(HPALETTE, UINT, UINT, const PALETTEENTRY *);
BOOL AnimatePalette(HPALETTE, UINT, UINT, const PALETTEENTRY *);
BOOL UnrealizeObject(HGDIOBJ);
UINT GetSystemPaletteEntries(HDC, UINT, UINT, PALETTEENTRY *);
UINT SetSystemPaletteUse(HDC, UINT);
UINT GetSystemPaletteUse(HDC);
UINT GetNearestPaletteIndex(HPALETTE, COLORREF);
int GetDeviceCaps(HDC, int);
BOOL GdiFlush(void);
BOOL TextOutA(HDC, int, int, LPCSTR, int);
int SetBkMode(HDC, int);
COLORREF SetTextColor(HDC, COLORREF);
COLORREF SetBkColor(HDC, COLORREF);
BOOL PatBlt(HDC, int, int, int, int, DWORD);
#define PATCOPY 0x00F00021
#define BLACKNESS 0x00000042

/* USER */
#define WM_CREATE 0x0001
#define WM_DESTROY 0x0002
#define WM_MOVE 0x0003
#define WM_SIZE 0x0005
#define WM_ACTIVATE 0x0006
#define WM_SETFOCUS 0x0007
#define WM_KILLFOCUS 0x0008
#define WM_PAINT 0x000F
#define WM_CLOSE 0x0010
#define WM_QUIT 0x0012
#define WM_ERASEBKGND 0x0014
#define WM_SYSCOLORCHANGE 0x0015
#define WM_ACTIVATEAPP 0x001C
#define WM_SETCURSOR 0x0020
#define WM_KEYDOWN 0x0100
#define WM_KEYUP 0x0101
#define WM_CHAR 0x0102
#define WM_SYSKEYDOWN 0x0104
#define WM_SYSKEYUP 0x0105
#define WM_SYSCHAR 0x0106
#define WM_SYSCOMMAND 0x0112
#define WM_TIMER 0x0113
#define WM_MOUSEMOVE 0x0200
#define WM_LBUTTONDOWN 0x0201
#define WM_LBUTTONUP 0x0202
#define WM_RBUTTONDOWN 0x0204
#define WM_RBUTTONUP 0x0205
#define WM_MBUTTONDOWN 0x0207
#define WM_MBUTTONUP 0x0208
#define WM_QUERYNEWPALETTE 0x030F
#define WM_PALETTEISCHANGING 0x0310
#define WM_PALETTECHANGED 0x0311
#define SC_KEYMENU 0xF100
#define WA_INACTIVE 0
#define WS_OVERLAPPED 0x00000000L
#define WS_POPUP 0x80000000L
#define WS_VISIBLE 0x10000000L
#define WS_CAPTION 0x00C00000L
#define WS_BORDER 0x00800000L
#define WS_SYSMENU 0x00080000L
#define WS_THICKFRAME 0x00040000L
#define WS_MINIMIZEBOX 0x00020000L
#define WS_MAXIMIZEBOX 0x00010000L
#define WS_OVERLAPPEDWINDOW (WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | \
	WS_MINIMIZEBOX | WS_MAXIMIZEBOX)
#define WS_EX_TOPMOST 0x00000008L
#define CS_VREDRAW 0x0001
#define CS_HREDRAW 0x0002
#define CS_OWNDC 0x0020
#define CW_USEDEFAULT ((int)0x80000000)
#define SW_HIDE 0
#define SW_SHOWNORMAL 1
#define SW_SHOW 5
#define SW_MINIMIZE 6
#define SW_RESTORE 9
#define SW_SHOWDEFAULT 10
#define PM_NOREMOVE 0
#define PM_REMOVE 1
#define QS_ALLINPUT 0x00FF
#define WAIT_TIMEOUT 258
#define MB_OK 0
#define MB_OKCANCEL 1
#define MB_YESNO 4
#define MB_ICONHAND 0x10
#define MB_ICONERROR MB_ICONHAND
#define MB_ICONEXCLAMATION 0x30
#define MB_ICONINFORMATION 0x40
#define MB_SETFOREGROUND 0x10000
#define MB_TOPMOST 0x40000
#define IDOK 1
#define IDYES 6
#define MAKEINTRESOURCEA(i) ((LPSTR)(DWORD)(WORD)(i))
#define IDC_ARROW MAKEINTRESOURCEA(32512)
#define IDI_APPLICATION MAKEINTRESOURCEA(32512)
#define COLOR_WINDOW 5
#define SM_CXSCREEN 0
#define SM_CYSCREEN 1
#define SM_CYCAPTION 4
#define SM_CXFRAME 32
#define SM_CYFRAME 33
#define SWP_NOSIZE 0x0001
#define SWP_NOMOVE 0x0002
#define SWP_NOZORDER 0x0004
#define HWND_TOP ((HWND)0)
#define HWND_BROADCAST ((HWND)0xffff)
#define GWL_STYLE (-16)
#define LOWORD(l) ((WORD)(DWORD)(l))
#define HIWORD(l) ((WORD)((DWORD)(l) >> 16))
#define VK_LBUTTON 0x01
#define VK_BACK 0x08
#define VK_TAB 0x09
#define VK_RETURN 0x0D
#define VK_SHIFT 0x10
#define VK_CONTROL 0x11
#define VK_MENU 0x12
#define VK_PAUSE 0x13
#define VK_CAPITAL 0x14
#define VK_ESCAPE 0x1B
#define VK_SPACE 0x20
#define VK_PRIOR 0x21
#define VK_NEXT 0x22
#define VK_END 0x23
#define VK_HOME 0x24
#define VK_LEFT 0x25
#define VK_UP 0x26
#define VK_RIGHT 0x27
#define VK_DOWN 0x28
#define VK_INSERT 0x2D
#define VK_DELETE 0x2E
#define VK_NUMPAD0 0x60
#define VK_MULTIPLY 0x6A
#define VK_ADD 0x6B
#define VK_SUBTRACT 0x6D
#define VK_DECIMAL 0x6E
#define VK_DIVIDE 0x6F
#define VK_F1 0x70
#define VK_F12 0x7B
#define VK_NUMLOCK 0x90
#define VK_SCROLL 0x91
#define VK_OEM_1 0xBA
#define VK_OEM_PLUS 0xBB
#define VK_OEM_COMMA 0xBC
#define VK_OEM_MINUS 0xBD
#define VK_OEM_PERIOD 0xBE
#define VK_OEM_2 0xBF
#define VK_OEM_3 0xC0
#define VK_OEM_4 0xDB
#define VK_OEM_5 0xDC
#define VK_OEM_6 0xDD
#define VK_OEM_7 0xDE

ATOM RegisterClassA(const WNDCLASSA *);
HWND CreateWindowExA(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
BOOL ShowWindow(HWND, int);
BOOL UpdateWindow(HWND);
BOOL DestroyWindow(HWND);
LRESULT DefWindowProcA(HWND, UINT, WPARAM, LPARAM);
BOOL PeekMessageA(LPMSG, HWND, UINT, UINT, UINT);
BOOL GetMessageA(LPMSG, HWND, UINT, UINT);
BOOL TranslateMessage(const MSG *);
LRESULT DispatchMessageA(const MSG *);
void PostQuitMessage(int);
BOOL PostMessageA(HWND, UINT, WPARAM, LPARAM);
HDC GetDC(HWND);
int ReleaseDC(HWND, HDC);
HDC BeginPaint(HWND, PAINTSTRUCT *);
BOOL EndPaint(HWND, const PAINTSTRUCT *);
BOOL InvalidateRect(HWND, const RECT *, BOOL);
BOOL ValidateRect(HWND, const RECT *);
int MessageBoxA(HWND, LPCSTR, LPCSTR, UINT);
HCURSOR LoadCursorA(HINSTANCE, LPCSTR);
HICON LoadIconA(HINSTANCE, LPCSTR);
HCURSOR SetCursor(HCURSOR);
int ShowCursor(BOOL);
BOOL AdjustWindowRect(LPRECT, DWORD, BOOL);
BOOL AdjustWindowRectEx(LPRECT, DWORD, BOOL, DWORD);
int GetSystemMetrics(int);
BOOL SetWindowTextA(HWND, LPCSTR);
BOOL GetClientRect(HWND, LPRECT);
BOOL GetWindowRect(HWND, LPRECT);
BOOL SetWindowPos(HWND, HWND, int, int, int, int, UINT);
BOOL MoveWindow(HWND, int, int, int, int, BOOL);
HWND GetForegroundWindow(void);
BOOL SetForegroundWindow(HWND);
HWND SetFocus(HWND);
DWORD MsgWaitForMultipleObjects(DWORD, const HANDLE *, BOOL, DWORD, DWORD);
int wsprintfA(LPSTR, LPCSTR, ...);
int wvsprintfA(LPSTR, LPCSTR, va_list);
short GetKeyState(int);
short GetAsyncKeyState(int);
#define WM_USER 0x0400
LRESULT SendMessageA(HWND, UINT, WPARAM, LPARAM);
BOOL SetCursorPos(int, int);
BOOL GetCursorPos(LPPOINT);
BOOL ClipCursor(const RECT *);
HWND SetCapture(HWND);
BOOL ReleaseCapture(void);
BOOL ClientToScreen(HWND, LPPOINT);
#define SendMessage SendMessageA
#define RegisterClass RegisterClassA
#define CreateWindowEx CreateWindowExA
#define DefWindowProc DefWindowProcA
#define PeekMessage PeekMessageA
#define GetMessage GetMessageA
#define DispatchMessage DispatchMessageA
#define MessageBox MessageBoxA
#define LoadCursor LoadCursorA
#define LoadIcon LoadIconA
#define SetWindowText SetWindowTextA
#define wsprintf wsprintfA

/* KERNEL */
#define STD_INPUT_HANDLE ((DWORD)-10)
#define STD_OUTPUT_HANDLE ((DWORD)-11)
#define STD_ERROR_HANDLE ((DWORD)-12)
#define INVALID_HANDLE_VALUE ((HANDLE)-1)
#define GENERIC_READ 0x80000000u
#define GENERIC_WRITE 0x40000000u
#define FILE_SHARE_READ 1
#define FILE_SHARE_WRITE 2
#define CREATE_ALWAYS 2
#define OPEN_EXISTING 3
#define FILE_ATTRIBUTE_NORMAL 0x80
#define MEM_COMMIT 0x1000
#define MEM_RESERVE 0x2000
#define MEM_RELEASE 0x8000
#define PAGE_READWRITE 0x04
#define THREAD_PRIORITY_NORMAL 0
#define THREAD_PRIORITY_ABOVE_NORMAL 1
#define THREAD_PRIORITY_HIGHEST 2
#define THREAD_PRIORITY_TIME_CRITICAL 15
#define STARTF_USESHOWWINDOW 1

HMODULE GetModuleHandleA(LPCSTR);
DWORD GetModuleFileNameA(HMODULE, LPSTR, DWORD);
LPSTR GetCommandLineA(void);
void GetStartupInfoA(STARTUPINFOA *);
void ExitProcess(UINT) __attribute__((noreturn));
void Sleep(DWORD);
DWORD GetTickCount(void);
BOOL QueryPerformanceCounter(LARGE_INTEGER *);
BOOL QueryPerformanceFrequency(LARGE_INTEGER *);
void OutputDebugStringA(LPCSTR);
BOOL SetCurrentDirectoryA(LPCSTR);
DWORD GetCurrentDirectoryA(DWORD, LPSTR);
DWORD GetLastError(void);
HANDLE GetStdHandle(DWORD);
BOOL WriteFile(HANDLE, LPCVOID, DWORD, LPDWORD, void *);
BOOL ReadFile(HANDLE, LPVOID, DWORD, LPDWORD, void *);
HANDLE CreateFileA(LPCSTR, DWORD, DWORD, void *, DWORD, DWORD, HANDLE);
BOOL CloseHandle(HANDLE);
BOOL FlushFileBuffers(HANDLE);
void GlobalMemoryStatus(MEMORYSTATUS *);
LPVOID VirtualAlloc(LPVOID, DWORD, DWORD, DWORD);
BOOL VirtualFree(LPVOID, DWORD, DWORD);
HANDLE GetCurrentThread(void);
BOOL SetThreadPriority(HANDLE, int);
HANDLE GetCurrentProcess(void);
HANDLE CreateThread(void *, DWORD, DWORD (*)(void *), void *, DWORD, DWORD *);
DWORD WaitForSingleObject(HANDLE, DWORD);
HANDLE CreateEventA(void *, BOOL, BOOL, LPCSTR);
BOOL SetEvent(HANDLE);
BOOL DeviceIoControl(HANDLE, DWORD, LPVOID, DWORD, LPVOID, DWORD, LPDWORD, void *);
typedef struct { DWORD opaque[6]; } CRITICAL_SECTION;
void InitializeCriticalSection(CRITICAL_SECTION *);
void EnterCriticalSection(CRITICAL_SECTION *);
void LeaveCriticalSection(CRITICAL_SECTION *);
BOOL GetProcessWorkingSetSize(HANDLE, DWORD *, DWORD *);
int MultiByteToWideChar(UINT, DWORD, LPCSTR, int, LPWSTR, int);
#define GetModuleHandle GetModuleHandleA
#define GetModuleFileName GetModuleFileNameA
#define OutputDebugString OutputDebugStringA

/* WINMM */
DWORD timeGetTime(void);
UINT timeBeginPeriod(UINT);
UINT timeEndPeriod(UINT);

/* program entry (ntsdk runtime crtexe.c calls it for --subsystem windows) */
int WinMain(HINSTANCE, HINSTANCE, LPSTR, int);
_NTU_END
#endif
