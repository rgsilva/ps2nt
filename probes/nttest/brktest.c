/* brktest: debug-service breaks (0x14 print, 0x17 load symbols, 0x18 unload symbols) with bad
   arguments. The firmware reads the arguments for its "NT| " log lines and must not fault on them.
   NT skips 0x14 and gives the program a breakpoint exception for 0x17 and 0x18 (caught here).
   Prints one line per case; the last line is "brktest: done". */
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>

void OutputDebugStringA(LPCSTR); /* shows in the firmware log as "NT| " */
#define BRK(name, code) \
	static __attribute__((noinline)) void name(unsigned a0, unsigned a1) \
	{ \
		register unsigned r4 __asm__("$4") = a0, r5 __asm__("$5") = a1; \
		__asm__ volatile(".word (" #code " << 16) | 13" : "+r"(r4), "+r"(r5) : : "memory"); \
	}
BRK(brk_print, 0x14)
BRK(brk_load, 0x17)
BRK(brk_unload, 0x18)

void *SetUnhandledExceptionFilter(long (*)(void *));
static jmp_buf catcher;

static long filter(void *e)
{
	(void)e;
	longjmp(catcher, 1);
}

/* the first break of a page fills the TLB: touch it just before */
static void run(const char *what, void (*f)(unsigned, unsigned), unsigned a0, unsigned a1, void *touch)
{
	char b[120];
	sprintf(b, "brktest: %s, a0 %08x a1 %08x\n", what, a0, a1);
	OutputDebugStringA(b);
	printf("%-44s a0 %08x a1 %08x ", what, a0, a1);
	fflush(stdout);
	if (touch)
		(void)*(volatile char *)touch;
	if (!setjmp(catcher)) {
		f(a0, a1);
		printf("went on\n");
	} else {
		printf("exception, went on\n");
	}
	fflush(stdout);
}

int main(void)
{
	/* p: one committed page, then a reserved page */
	char *p = VirtualAlloc(VirtualAlloc(NULL, 0x2000, MEM_RESERVE, PAGE_READWRITE), 0x1000, MEM_COMMIT, PAGE_READWRITE);
	unsigned u = (unsigned)p, *w = (unsigned *)p;
	int i;
	if (!p)
		return 1;
	SetUnhandledExceptionFilter(filter);
	strcpy(p + 0x100, "brktest name");
	w[0] = 12 | 13 << 16; /* STRING: Length, MaximumLength, Buffer */
	w[1] = u + 0x100;
	w[2] = 0x11112222;    /* KD_SYMBOLS_INFO: BaseOfDll, ProcessId, CheckSum, SizeOfImage */
	w[3] = 0x33;
	w[4] = 0;
	w[5] = 0x4444;
	run("print, good", brk_print, u + 0x100, 12, p);
	run("load, good", brk_load, u, u + 8, p);
	run("unload, good", brk_unload, u, u + 8, p);
	memcpy(p + 0x201, p, 8);
	memcpy(p + 0x302, p, 8);
	memcpy(p + 0x401, p + 8, 16);
	run("load, STRING at an odd address", brk_load, u + 0x201, u + 8, p);
	run("load, STRING at a halfword address", brk_load, u + 0x302, u + 8, p);
	run("load, symbol info at an odd address", brk_load, u, u + 0x401, p);
	run("unload, STRING at an odd address", brk_unload, u + 0x201, 0, p);
	for (i = 1; i < 8; i++)
		run("load, STRING over the end of the page", brk_load, u + 0x1000 - i, u + 8, p);
	for (i = 4; i < 16; i += 4)
		run("load, symbol info over the end", brk_load, u, u + 0x1000 - i, p);
	run("print, text over the end of the page", brk_print, u + 0xff0, 100, p + 0xff0);
	run("print, text up to the end of the page", brk_print, u + 0xff0, 16, p + 0xff0);
	run("print, length ffffffff", brk_print, u + 0x100, 0xffffffffu, p);
	run("print, length 0", brk_print, u + 0x100, 0, p);
	run("print, NULL", brk_print, 0, 100, p);
	run("print, range wraps", brk_print, 0xffffffffu, 32, p);
	run("print, last page, range wraps", brk_print, 0xfffffff0u, 100, p);
	run("print, range ends at 2^32", brk_print, 0xfffffff0u, 16, p);
	run("print, last page", brk_print, 0xfffff100u, 16, p);
	run("load, STRING wraps", brk_load, 0xfffffffcu, 0, p);
	run("load, STRING wraps, odd", brk_load, 0xffffffffu, 0xffffffffu, p);
	run("load, symbol info wraps", brk_load, u, 0xfffffff8u, p);
	w[1] = 0xfffffff0u;
	w[0] = 0xffffffffu;
	run("load, name wraps, length 65535", brk_load, u, u + 8, p);
	w[1] = 0x81fffff8u;
	run("load, name over the end of the RAM", brk_load, u, u + 8, p);
	OutputDebugStringA("brktest: done\n");
	printf("brktest: done\n");
	return 0;
}
