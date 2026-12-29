/* nttty.irx: replaces printf in the stdio export table, so every module loaded after this one
 * prints through tty_printf: the text goes to the old printf (IOP tty) and into a ring that
 * ntbridge reads with nttty_read. Modules loaded before keep the old printf. */
#include "irx_imports.h"
#include <stdarg.h>
#include "nttty.h"

IRX_ID("nttty", 1, 1);

extern struct irx_export_table _exp_nttty;

#define RING 8192
static char ring[RING];
static volatile unsigned int head, tail, lost;
static int (*old_printf)(const char *fmt, ...);

static void put(const char *s, unsigned int n)
{
	int x;
	unsigned int i;
	CpuSuspendIntr(&x);
	if (head - tail + n > RING) {
		lost += n;
	} else {
		for (i = 0; i < n; i++)
			ring[(head + i) & (RING - 1)] = s[i];
		head += n;
	}
	CpuResumeIntr(x);
}

/* %[-0][width][.prec][h|l|ll](d i u x X o c s p %) */
static int vfmt(char *b, int max, const char *f, va_list ap)
{
	int n = 0;
	for (; *f && n < max - 1; f++) {
		char c = *f, t[24];
		const char *s;
		unsigned long long v;
		unsigned int w = 0, prec = 0, i = 0, base = 10, len, longs = 0;
		int left = 0, zero = 0, neg = 0, hasprec = 0, up = 0;
		if (c != '%') {
			b[n++] = c;
			continue;
		}
		for (c = *++f; c == '-' || c == '0' || c == '+' || c == ' ' || c == '#'; c = *++f) {
			if (c == '-')
				left = 1;
			if (c == '0')
				zero = 1;
		}
		if (c == '*') {
			w = (unsigned int)va_arg(ap, int);
			c = *++f;
		}
		for (; c >= '0' && c <= '9'; c = *++f)
			w = w * 10 + (unsigned int)(c - '0');
		if (c == '.') {
			hasprec = 1;
			c = *++f;
			if (c == '*') {
				prec = (unsigned int)va_arg(ap, int);
				c = *++f;
			}
			for (; c >= '0' && c <= '9'; c = *++f)
				prec = prec * 10 + (unsigned int)(c - '0');
		}
		for (; c == 'l' || c == 'h' || c == 'z'; c = *++f)
			if (c == 'l')
				longs++;
		if (!c)
			break;
		if (c == 's' || c == 'c') {
			char ch;
			if (c == 'c') {
				ch = (char)va_arg(ap, int);
				s = &ch;
				len = 1;
			} else {
				s = va_arg(ap, const char *);
				if (!s)
					s = "(null)";
				for (len = 0; s[len] && (!hasprec || len < prec); len++)
					;
			}
			for (; !left && w > len && n < max - 1; w--)
				b[n++] = ' ';
			for (i = 0; i < len && n < max - 1; i++)
				b[n++] = s[i];
			for (; left && w > len && n < max - 1; w--)
				b[n++] = ' ';
			continue;
		}
		if (c == 'p') {
			c = 'x';
			zero = 1;
			w = 8;
		}
		if (c == 'x' || c == 'X')
			base = 16;
		else if (c == 'o')
			base = 8;
		else if (c != 'd' && c != 'i' && c != 'u') {
			b[n++] = c;
			continue;
		}
		up = c == 'X';
		if (longs >= 2)
			v = va_arg(ap, unsigned long long);
		else
			v = va_arg(ap, unsigned int);
		if ((c == 'd' || c == 'i') && longs < 2 && (int)v < 0) {
			neg = 1;
			v = (unsigned int)-(int)v;
		} else if ((c == 'd' || c == 'i') && longs >= 2 && (long long)v < 0) {
			neg = 1;
			v = (unsigned long long)-(long long)v;
		}
		do {
			unsigned int d = (unsigned int)(v % base);
			t[i++] = (char)(d < 10 ? '0' + d : (up ? 'A' : 'a') + d - 10);
			v /= base;
		} while (v && i < sizeof(t));
		while (hasprec && i < prec && i < sizeof(t))
			t[i++] = '0';
		len = i + (unsigned int)neg;
		if (!left && !zero)
			for (; w > len && n < max - 1; w--)
				b[n++] = ' ';
		if (neg && n < max - 1)
			b[n++] = '-';
		if (!left && zero)
			for (; w > len && n < max - 1; w--)
				b[n++] = '0';
		while (i && n < max - 1)
			b[n++] = t[--i];
		for (; left && w > len && n < max - 1; w--)
			b[n++] = ' ';
	}
	b[n] = 0;
	return n;
}

static int tty_printf(const char *fmt, ...)
{
	char b[256];
	va_list ap;
	int n;
	va_start(ap, fmt);
	n = vfmt(b, sizeof(b), fmt, ap);
	va_end(ap);
	put(b, (unsigned int)n);
	old_printf("%s", b);
	return n;
}

int nttty_read(char *buf, int max)
{
	int x, n = 0;
	CpuSuspendIntr(&x);
	while (tail != head && n < max)
		buf[n++] = ring[tail++ & (RING - 1)];
	CpuResumeIntr(x);
	return n;
}

/* to the IOP tty only (text that is logged already) */
void nttty_rawputs(const char *s)
{
	old_printf("%s", s);
}

unsigned int nttty_lost(void)
{
	return lost;
}

int _start(int argc, char *argv[])
{
	static iop_library_t lib;
	void **x;
	(void)argc;
	(void)argv;
	lib.version = 0x0102;
	lib.name[0] = 's';
	lib.name[1] = 't';
	lib.name[2] = 'd';
	lib.name[3] = 'i';
	lib.name[4] = 'o';
	x = QueryLibraryEntryTable(&lib);
	if (!x || RegisterLibraryEntries(&_exp_nttty) != 0)
		return MODULE_NO_RESIDENT_END;
	old_printf = (int (*)(const char *, ...))x[4];
	x[4] = (void *)tty_printf;
	old_printf("nttty: printf of later modules captured\n");
	return MODULE_RESIDENT_END;
}
