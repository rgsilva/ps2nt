/* fonttest: GDI font metrics on the screen DC (no floating point: built with -msoft-float).
   fonttest [FACE]: device caps, then CreateFont heights -13 / -17 / 13 / 16 and the text
   metrics of each (the numbers Excel and Word lay out rows and bars with). */
#include <stdio.h>
#include <string.h>
#include <windows.h>

typedef struct {
	LONG tmHeight, tmAscent, tmDescent, tmInternalLeading, tmExternalLeading, tmAveCharWidth,
	    tmMaxCharWidth, tmWeight, tmOverhang, tmDigitizedAspectX, tmDigitizedAspectY;
	unsigned char tmFirstChar, tmLastChar, tmDefaultChar, tmBreakChar, tmItalic, tmUnderlined,
	    tmStruckOut, tmPitchAndFamily, tmCharSet;
	unsigned char pad[16];
} TM;
HFONT CreateFontA(int, int, int, int, int, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD,
		  LPCSTR);
BOOL GetTextMetricsA(HDC, TM *);
BOOL GetTextExtentPoint32A(HDC, LPCSTR, int, SIZE *);
int ReleaseDC(HWND, HDC);

int main(int argc, char **argv)
{
	static const int caps[][2] = {{4, 0}, {6, 0}, {8, 0}, {10, 0}, {12, 0}, {88, 0}, {90, 0}};
	static const char *const cname[] = {"HORZSIZE", "VERTSIZE", "HORZRES", "VERTRES", "BITSPIXEL",
					    "LOGPIXELSX", "LOGPIXELSY"};
	static const int hs[] = {-13, -17, 13, 16, -133};
	const char *face = argc > 1 ? argv[1] : "Arial";
	HDC dc = GetDC(0);
	unsigned i;
	for (i = 0; i < sizeof(caps) / sizeof(caps[0]); i++)
		printf("%s %d\n", cname[i], GetDeviceCaps(dc, caps[i][0]));
	for (i = 0; i < sizeof(hs) / sizeof(hs[0]); i++) {
		TM tm;
		SIZE sz;
		HFONT f = CreateFontA(hs[i], 0, 0, 0, 400, 0, 0, 0, 0, 0, 0, 0, 0, face);
		HGDIOBJ old = SelectObject(dc, f);
		memset(&tm, 0, sizeof(tm));
		GetTextMetricsA(dc, &tm);
		GetTextExtentPoint32A(dc, "0000000000", 10, &sz);
		printf("%s h %d: tmHeight %ld asc %ld desc %ld intlead %ld extlead %ld avgw %ld maxw %ld; "
		       "10 x '0' = %ld x %ld\n", face, hs[i], tm.tmHeight, tm.tmAscent, tm.tmDescent,
		       tm.tmInternalLeading, tm.tmExternalLeading, tm.tmAveCharWidth, tm.tmMaxCharWidth,
		       sz.cx, sz.cy);
		SelectObject(dc, old);
		DeleteObject(f);
	}
	ReleaseDC(0, dc);
	return 0;
}
