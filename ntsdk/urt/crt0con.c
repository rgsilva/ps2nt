/* Process entry for console EXEs (ntlink --subsystem console). kernel32's
   BaseProcessStart calls the entry with no arguments; we end through msvcrt's exit(). */
#include <stdlib.h>
#include <windows.h>

int main(int, char **, char **);
int __getmainargs(int *, char ***, char ***, int, int *);
void __set_app_type(int);

void mainCRTStartup(void)
{
	int argc, si = 0;
	char **argv, **env;

	__set_app_type(1);
	__getmainargs(&argc, &argv, &env, 0, &si);
	exit(main(argc, argv, env));
}
