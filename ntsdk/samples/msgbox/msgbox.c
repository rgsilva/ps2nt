/* GUI test: a message box, then a window with a WndProc called back by user32. */
#include <stdio.h>
#include <string.h>
#include <windows.h>

static int painted;

static LRESULT wndproc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
	PAINTSTRUCT ps;
	char buf[64];

	switch (m) {
	case WM_PAINT:
		BeginPaint(w, &ps);
		painted++;
		sprintf(buf, "WndProc called, WM_PAINT %d", painted);
		TextOutA(ps.hdc, 10, 10, buf, (int)strlen(buf));
		TextOutA(ps.hdc, 10, 30, "Press Esc to close.", 19);
		EndPaint(w, &ps);
		return 0;
	case WM_KEYDOWN:
		if (wp == VK_ESCAPE)
			DestroyWindow(w);
		return 0;
	case WM_DESTROY:
		PostQuitMessage(7);
		return 0;
	}
	return DefWindowProcA(w, m, wp, lp);
}

int WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
	WNDCLASSA wc = { 0 };
	MSG msg;
	HWND w;

	MessageBoxA(NULL, cmd[0] ? cmd : "no arguments", "Hello from GCC on NT MIPS", MB_OK);
	wc.lpfnWndProc = wndproc;
	wc.hInstance = inst;
	wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
	wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
	wc.lpszClassName = "ntsdkmsgbox";
	if (!RegisterClassA(&wc))
		return 1;
	w = CreateWindowExA(0, wc.lpszClassName, "ntsdk window", WS_OVERLAPPEDWINDOW, 40, 40, 360, 160,
			    NULL, NULL, inst, NULL);
	if (!w)
		return 2;
	ShowWindow(w, show);
	UpdateWindow(w);
	while (GetMessageA(&msg, NULL, 0, 0) > 0) {
		TranslateMessage(&msg);
		DispatchMessageA(&msg);
	}
	return (int)msg.wParam;
}
