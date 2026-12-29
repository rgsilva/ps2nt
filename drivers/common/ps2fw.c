/* Firmware lookup and SIO print for the NT drivers. */
#include "ps2fw.h"

#define SPB_VENDOR_LEN 0x80001024u
#define SPB_VENDOR     0x80001028u

static PULONG Vendor;

PULONG Ps2FwVendor(VOID)
{
	PULONG v;
	if (Vendor)
		return Vendor;
	v = *(PULONG *)SPB_VENDOR;
	if ((ULONG)v < 0x80000000u || (ULONG)v >= 0x82000000u || *(PULONG)SPB_VENDOR_LEN < VV_COUNT * 4)
		return NULL;
	if (((ULONG(*)(VOID))v[VV_VERSION])() != PS2NT_MAGIC)
		return NULL;
	Vendor = v;
	return v;
}

static ULONG Put(char *buf, ULONG size, ULONG n, char c)
{
	if (n + 1 < size)
		buf[n] = c;
	return n + 1;
}

static ULONG Format(char *buf, ULONG size, const char *fmt, __builtin_va_list ap)
{
	ULONG n = 0;
	for (; *fmt; fmt++) {
		char c = *fmt, tmp[12];
		ULONG width = 0, v, base, i;
		int zero = 0;
		if (c != '%') {
			n = Put(buf, size, n, c);
			continue;
		}
		c = *++fmt;
		if (c == '0') {
			zero = 1;
			c = *++fmt;
		}
		while (c >= '0' && c <= '9') {
			width = width * 10 + (ULONG)(c - '0');
			c = *++fmt;
		}
		if (c == 's') {
			const char *s = __builtin_va_arg(ap, const char *);
			if (!s)
				s = "(null)";
			for (i = 0; s[i]; i++)
				n = Put(buf, size, n, s[i]);
			continue;
		}
		if (c == 'c') {
			n = Put(buf, size, n, (char)__builtin_va_arg(ap, int));
			continue;
		}
		if (c == 'p') {
			c = 'x';
			zero = 1;
			width = 8;
		}
		if (c != 'd' && c != 'u' && c != 'x') {
			if (!c)
				break;
			n = Put(buf, size, n, c);
			continue;
		}
		v = __builtin_va_arg(ap, ULONG);
		base = c == 'x' ? 16 : 10;
		i = 0;
		if (c == 'd' && (LONG)v < 0) {
			n = Put(buf, size, n, '-');
			v = (ULONG)(-(LONG)v);
		}
		do {
			ULONG d = v % base;
			tmp[i++] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
			v /= base;
		} while (v && i < sizeof(tmp));
		for (; i < width; width--)
			n = Put(buf, size, n, zero ? '0' : ' ');
		while (i)
			n = Put(buf, size, n, tmp[--i]);
	}
	if (size)
		buf[n < size ? n : size - 1] = 0;
	return n;
}

VOID Ps2Print(const char *fmt, ...)
{
	char buf[160];
	__builtin_va_list ap;
	ULONG n;
	if (!Ps2FwVendor())
		return;
	__builtin_va_start(ap, fmt);
	n = Format(buf, sizeof(buf), fmt, ap);
	__builtin_va_end(ap);
	if (n > sizeof(buf) - 1)
		n = sizeof(buf) - 1;
	Ps2Fw2(VV_SIOWRITE, (ULONG)buf, n);
}
