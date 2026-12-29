/* Console test: msvcrt stdio, arguments, 64-bit division and soft float through the runtime. */
#include <stdio.h>
#include <stdlib.h>
#include <windows.h>

static volatile long long big = 0x123456789abcLL;
static volatile float fa = 1.5f, fb = 2.25f;

int main(int argc, char **argv)
{
	int i;
	long long q = big / 7;
	float f = fa * fb;

	printf("hello from NT MIPS user mode (gcc, ntlink)\n");
	for (i = 0; i < argc; i++)
		printf("argv[%d] = %s\n", i, argv[i]);
	printf("64-bit: 0x%lx%08lx / 7 = 0x%lx%08lx rem %d\n", (unsigned long)(big >> 32),
	       (unsigned long)big, (unsigned long)(q >> 32), (unsigned long)q, (int)(big % 7));
	printf("float: 1.5 * 2.25 = %d/1000\n", (int)(f * 1000));
	printf("double: 1/3 = %.6f\n", 1.0 / (double)(argc + 2));
	printf("ticks %lu\n", GetTickCount());
	return 3;
}
