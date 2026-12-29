/* clipdump PREFIX: writes each clipboard format to PREFIX.nnn (nnn = format number) and prints
   the format names and sizes (what Excel gives and Word reads). */
#include <stdio.h>
#include <windows.h>

BOOL OpenClipboard(HWND);
BOOL CloseClipboard(void);
UINT EnumClipboardFormats(UINT);
HANDLE GetClipboardData(UINT);
int GetClipboardFormatNameA(UINT, LPSTR, int);
DWORD GlobalSize(HANDLE);
LPVOID GlobalLock(HANDLE);
BOOL GlobalUnlock(HANDLE);

int main(int argc, char **argv)
{
	UINT f = 0;
	if (!OpenClipboard(0)) {
		printf("clipboard busy\n");
		return 1;
	}
	while ((f = EnumClipboardFormats(f)) != 0) {
		char name[80] = "", path[200];
		HANDLE h;
		DWORD n = 0;
		void *p;
		GetClipboardFormatNameA(f, name, sizeof(name));
		/* 2 bitmap, 3 metafile, 9 palette, 14 emf: not plain memory */
		if (f == 2 || f == 3 || f == 9 || f == 14 || !(h = GetClipboardData(f)) || !(p = GlobalLock(h))) {
			printf("%u %s: not dumped\n", f, name);
			continue;
		}
		n = GlobalSize(h);
		printf("%u %s: %lu\n", f, name, (unsigned long)n);
		if (argc > 1) {
			FILE *o;
			sprintf(path, "%s.%u", argv[1], f);
			if ((o = fopen(path, "wb")) != 0) {
				fwrite(p, 1, n, o);
				fclose(o);
			}
		}
		GlobalUnlock(h);
	}
	CloseClipboard();
	return 0;
}
