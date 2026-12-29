/* Process entry for GUI EXEs (ntlink --subsystem windows). kernel32's
   BaseProcessStart calls the entry with no arguments; we end through msvcrt's exit(). */
#include <stdlib.h>
#include <windows.h>

void __set_app_type(int);

void WinMainCRTStartup(void)
{
	STARTUPINFOA si;
	char *p = GetCommandLineA();
	int show = SW_SHOWDEFAULT;

	__set_app_type(2);
	/* skip the program name (quoted or not) and the blanks after it */
	if (*p == '"') {
		for (p++; *p && *p != '"'; p++)
			;
		if (*p == '"')
			p++;
	} else {
		while (*p > ' ')
			p++;
	}
	while (*p && *p <= ' ')
		p++;
	si.dwFlags = 0;
	GetStartupInfoA(&si);
	if (si.dwFlags & STARTF_USESHOWWINDOW)
		show = si.wShowWindow;
	exit(WinMain(GetModuleHandleA(NULL), NULL, p, show));
}
