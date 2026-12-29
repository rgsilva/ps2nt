/* Firmware interface: the ps2arc vendor vector (firmware/common/ps2nt.h) and ARC calls.
 * The firmware services disable interrupts themselves. */
#include "halp.h"

PULONG HalpVendor;

typedef ULONG (*FW0)(VOID);
typedef ULONG (*FW1)(ULONG);
typedef ULONG (*FW2)(ULONG, ULONG);
typedef ULONG (*FW4)(ULONG, ULONG, ULONG, ULONG);

BOOLEAN HalpFirmwareInit(VOID)
{
	PULONG v;
	if (HalpVendor)
		return TRUE;
	v = *(PULONG *)SPB_VENDOR;
	if ((ULONG)v < 0x80000000u || *(PULONG)SPB_VENDOR_LEN < VV_COUNT * 4)
		return FALSE;
	if (((FW0)v[VV_VERSION])() != PS2NT_MAGIC)
		return FALSE;
	HalpVendor = v;
	return TRUE;
}

VOID HalpConWrite(const char *s, ULONG n)
{
	if (HalpFirmwareInit())
		((FW2)HalpVendor[VV_CONWRITE])((ULONG)s, n);
}

VOID HalpSioWrite(const char *s, ULONG n)
{
	ULONG i, t;
	if (HalpFirmwareInit()) {
		((FW2)HalpVendor[VV_SIOWRITE])((ULONG)s, n);
		return;
	}
	for (i = 0; i < n; i++) {
		for (t = 200000; (*(volatile ULONG *)EE_SIO_ISR & 0xf000) == 0x8000 && t; t--)
			;
		*(volatile UCHAR *)EE_SIO_TX = (UCHAR)s[i];
	}
}

int HalpNtInstall(struct ps2nt_install *p)
{
	return (int)((FW1)HalpVendor[VV_NTINSTALL])((ULONG)p);
}

struct ps2nt_shared *HalpShared(VOID)
{
	return (struct ps2nt_shared *)((FW0)HalpVendor[VV_SHARED])();
}

VOID HalpIntEnable(ULONG Vector, ULONG Level)
{
	((FW2)HalpVendor[VV_INTENABLE])(Vector, Level);
}

/* firmware frame buffer upload off, text console on */
VOID HalpFbConsole(VOID)
{
	if (HalpFirmwareInit())
		((FW2)HalpVendor[VV_FBCTL])(PS2NT_FB_CONSOLE, 0);
}

VOID HalpEoi(ULONG Vector)
{
	((FW1)HalpVendor[VV_EOI])(Vector);
}

VOID HalpHalt(const char *why)
{
	HalpDisableInterrupts();
	if (HalpFirmwareInit())
		((FW1)HalpVendor[VV_HALT])((ULONG)why);
	for (;;)
		;
}

/* ARC firmware vector call (o32 thunks in the firmware) */
ULONG HalpArc(ULONG Index, ULONG a0, ULONG a1, ULONG a2, ULONG a3)
{
	PULONG fv = *(PULONG *)SPB_FV;
	return ((FW4)fv[Index])(a0, a1, a2, a3);
}

/* ---- formatter: %s %c %d %u %x %08x %p, %% ---- */

static ULONG put(char *buf, ULONG size, ULONG n, char c)
{
	if (n + 1 < size)
		buf[n] = c;
	return n + 1;
}

int HalpFormat(char *buf, ULONG size, const char *fmt, __builtin_va_list ap)
{
	ULONG n = 0;
	for (; *fmt; fmt++) {
		char c = *fmt, tmp[12];
		ULONG width = 0, v, base, i;
		int zero = 0, neg = 0;
		if (c != '%') {
			n = put(buf, size, n, c);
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
				n = put(buf, size, n, s[i]);
			for (; i < width; i++)
				n = put(buf, size, n, ' ');
			continue;
		}
		if (c == 'c') {
			n = put(buf, size, n, (char)__builtin_va_arg(ap, int));
			continue;
		}
		if (c == 'p') {
			c = 'x';
			zero = 1;
			width = 8;
		}
		if (c != 'd' && c != 'u' && c != 'x') {
			n = put(buf, size, n, c ? c : '%');
			if (!c)
				break;
			continue;
		}
		v = __builtin_va_arg(ap, ULONG);
		base = c == 'x' ? 16 : 10;
		if (c == 'd' && (LONG)v < 0) {
			neg = 1;
			v = (ULONG)(-(LONG)v);
		}
		i = 0;
		do {
			ULONG d = v % base;
			tmp[i++] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
			v /= base;
		} while (v && i < sizeof(tmp));
		if (neg)
			tmp[i++] = '-';
		for (; i < width; width--)
			n = put(buf, size, n, zero ? '0' : ' ');
		while (i)
			n = put(buf, size, n, tmp[--i]);
	}
	if (size)
		buf[n < size ? n : size - 1] = 0;
	return (int)n;
}

/* EE SIO debug line (PCSX2 log); the console mirror lines start with "CON| " */
VOID HalpPrint(const char *fmt, ...)
{
	static char buf[256];
	__builtin_va_list ap;
	ULONG s = HalpDisableInterrupts();
	int n;
	__builtin_va_start(ap, fmt);
	n = HalpFormat(buf, sizeof(buf), fmt, ap);
	__builtin_va_end(ap);
	if (n > (int)sizeof(buf) - 1)
		n = sizeof(buf) - 1;
	HalpSioWrite(buf, (ULONG)n);
	HalpRestoreInterrupts(s);
}
