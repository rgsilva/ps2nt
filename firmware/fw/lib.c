/* Small freestanding C library. */
#include "fw.h"

void *memcpy(void *d, const void *s, size_t n)
{
	uint8_t *dp = d;
	const uint8_t *sp = s;
	if (((U32(dp) | U32(sp) | n) & 3) == 0) {
		uint32_t *dw = d;
		const uint32_t *sw = s;
		for (n >>= 2; n; n--)
			*dw++ = *sw++;
		return d;
	}
	while (n--)
		*dp++ = *sp++;
	return d;
}

void *memmove(void *d, const void *s, size_t n)
{
	uint8_t *dp = d;
	const uint8_t *sp = s;
	if (dp <= sp || dp >= sp + n)
		return memcpy(d, s, n);
	while (n--)
		dp[n] = sp[n];
	return d;
}

void *memset(void *d, int c, size_t n)
{
	uint8_t *p = d;
	if (((U32(p) | n) & 3) == 0) {
		uint32_t v = (uint8_t)c * 0x01010101u, *w = d;
		for (n >>= 2; n; n--)
			*w++ = v;
		return d;
	}
	while (n--)
		*p++ = (uint8_t)c;
	return d;
}

int memcmp(const void *a, const void *b, size_t n)
{
	const uint8_t *x = a, *y = b;
	for (; n; n--, x++, y++)
		if (*x != *y)
			return *x - *y;
	return 0;
}

size_t strlen(const char *s)
{
	size_t n = 0;
	while (s[n])
		n++;
	return n;
}

int strcmp(const char *a, const char *b)
{
	while (*a && *a == *b)
		a++, b++;
	return (uint8_t)*a - (uint8_t)*b;
}

int strncmp(const char *a, const char *b, size_t n)
{
	for (; n; n--, a++, b++) {
		if (*a != *b)
			return (uint8_t)*a - (uint8_t)*b;
		if (!*a)
			break;
	}
	return 0;
}

int toupper_(int c) { return (c >= 'a' && c <= 'z') ? c - 32 : c; }
int tolower_(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

int stricmp_(const char *a, const char *b)
{
	while (*a && toupper_(*a) == toupper_(*b))
		a++, b++;
	return toupper_((uint8_t)*a) - toupper_((uint8_t)*b);
}

int strnicmp_(const char *a, const char *b, size_t n)
{
	for (; n; n--, a++, b++) {
		if (toupper_(*a) != toupper_(*b))
			return toupper_((uint8_t)*a) - toupper_((uint8_t)*b);
		if (!*a)
			break;
	}
	return 0;
}

char *strcpy(char *d, const char *s)
{
	char *r = d;
	while ((*d++ = *s++))
		;
	return r;
}

size_t strlcpy_(char *d, const char *s, size_t n)
{
	size_t i = 0;
	if (n) {
		for (; i + 1 < n && s[i]; i++)
			d[i] = s[i];
		d[i] = 0;
	}
	return i;
}

char *strchr(const char *s, int c)
{
	for (; *s; s++)
		if (*s == (char)c)
			return (char *)s;
	return c ? 0 : (char *)s;
}

char *strrchr(const char *s, int c)
{
	const char *r = 0;
	for (; *s; s++)
		if (*s == (char)c)
			r = s;
	return (char *)r;
}

uint32_t strtou_(const char *s, const char **end, int base)
{
	uint32_t v = 0;
	if (base == 0) {
		base = 10;
		if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
			base = 16;
			s += 2;
		}
	}
	for (;; s++) {
		int d;
		if (*s >= '0' && *s <= '9')
			d = *s - '0';
		else if (*s >= 'a' && *s <= 'f')
			d = *s - 'a' + 10;
		else if (*s >= 'A' && *s <= 'F')
			d = *s - 'A' + 10;
		else
			break;
		if (d >= base)
			break;
		v = v * (uint32_t)base + (uint32_t)d;
	}
	if (end)
		*end = s;
	return v;
}

struct outbuf {
	char *p;
	size_t n, len;
};

static void out(struct outbuf *o, char c)
{
	if (o->len + 1 < o->n)
		o->p[o->len] = c;
	o->len++;
}

static void out_num(struct outbuf *o, uint64_t v, unsigned base, int upper, int width, int zero, int left, int neg)
{
	char tmp[24];
	int i = 0, len;
	const char *dig = upper ? "0123456789ABCDEF" : "0123456789abcdef";
	if (v == 0)
		tmp[i++] = '0';
	while (v) {
		tmp[i++] = dig[v % base];
		v /= base;
	}
	len = i + neg;
	if (!left && !zero)
		for (; len < width; width--)
			out(o, ' ');
	if (neg)
		out(o, '-');
	if (!left && zero)
		for (; len < width; width--)
			out(o, '0');
	while (i)
		out(o, tmp[--i]);
	if (left)
		for (; len < width; width--)
			out(o, ' ');
}

int vsnprintf_(char *buf, size_t n, const char *fmt, va_list ap)
{
	struct outbuf o = {buf, n, 0};
	for (; *fmt; fmt++) {
		int width = 0, zero = 0, left = 0, lng = 0, prec = -1;
		if (*fmt != '%') {
			out(&o, *fmt);
			continue;
		}
		fmt++;
		for (;; fmt++) {
			if (*fmt == '0')
				zero = 1;
			else if (*fmt == '-')
				left = 1;
			else
				break;
		}
		while (*fmt >= '0' && *fmt <= '9')
			width = width * 10 + *fmt++ - '0';
		if (*fmt == '.') {
			prec = 0;
			if (fmt[1] == '*') {
				prec = va_arg(ap, int);
				fmt += 2;
			} else {
				for (fmt++; *fmt >= '0' && *fmt <= '9'; fmt++)
					prec = prec * 10 + *fmt - '0';
			}
		}
		while (*fmt == 'l') {
			lng++;
			fmt++;
		}
		switch (*fmt) {
		case 'd':
		case 'i': {
			int64_t v = lng >= 2 ? va_arg(ap, int64_t) : va_arg(ap, int);
			out_num(&o, v < 0 ? (uint64_t)-v : (uint64_t)v, 10, 0, width, zero, left, v < 0);
			break;
		}
		case 'u':
		case 'x':
		case 'X': {
			uint64_t v = lng >= 2 ? va_arg(ap, uint64_t) : va_arg(ap, unsigned);
			out_num(&o, v, *fmt == 'u' ? 10 : 16, *fmt == 'X', width, zero, left, 0);
			break;
		}
		case 'p':
			out_num(&o, U32(va_arg(ap, void *)), 16, 0, 8, 1, 0, 0);
			break;
		case 'c':
			out(&o, (char)va_arg(ap, int));
			break;
		case 's': {
			const char *s = va_arg(ap, const char *);
			int len;
			if (!s)
				s = "(null)";
			for (len = 0; s[len] && (prec < 0 || len < prec); len++)
				;
			if (!left)
				for (; len < width; width--)
					out(&o, ' ');
			for (int i = 0; s[i] && (prec < 0 || i < prec); i++)
				out(&o, s[i]);
			if (left)
				for (; len < width; width--)
					out(&o, ' ');
			break;
		}
		case '%':
			out(&o, '%');
			break;
		case 0:
			fmt--;
			break;
		default:
			out(&o, '%');
			out(&o, *fmt);
		}
	}
	if (n)
		buf[o.len < n ? o.len : n - 1] = 0;
	return (int)o.len;
}

int snprintf_(char *buf, size_t n, const char *fmt, ...)
{
	va_list ap;
	int r;
	va_start(ap, fmt);
	r = vsnprintf_(buf, n, fmt, ap);
	va_end(ap);
	return r;
}

/* 64-bit division helpers (the R5900 has no DDIV; no libgcc) */
static uint64_t udivmod64(uint64_t n, uint64_t d, uint64_t *rem)
{
	uint64_t q = 0, r = 0;
	int i;
	if (d == 0) {
		*rem = n;
		return ~0ull;
	}
	if ((n >> 32) == 0 && (d >> 32) == 0) {
		*rem = (uint32_t)n % (uint32_t)d;
		return (uint32_t)n / (uint32_t)d;
	}
	for (i = 63; i >= 0; i--) {
		r = (r << 1) | ((n >> i) & 1);
		if (r >= d) {
			r -= d;
			q |= 1ull << i;
		}
	}
	*rem = r;
	return q;
}

uint64_t __udivdi3(uint64_t n, uint64_t d);
uint64_t __umoddi3(uint64_t n, uint64_t d);
int64_t __divdi3(int64_t n, int64_t d);
int64_t __moddi3(int64_t n, int64_t d);

uint64_t __udivdi3(uint64_t n, uint64_t d)
{
	uint64_t r;
	return udivmod64(n, d, &r);
}

uint64_t __umoddi3(uint64_t n, uint64_t d)
{
	uint64_t r;
	udivmod64(n, d, &r);
	return r;
}

int64_t __divdi3(int64_t n, int64_t d)
{
	uint64_t r, q = udivmod64(n < 0 ? -(uint64_t)n : (uint64_t)n, d < 0 ? -(uint64_t)d : (uint64_t)d, &r);
	return ((n < 0) != (d < 0)) ? -(int64_t)q : (int64_t)q;
}

int64_t __moddi3(int64_t n, int64_t d)
{
	uint64_t r;
	udivmod64(n < 0 ? -(uint64_t)n : (uint64_t)n, d < 0 ? -(uint64_t)d : (uint64_t)d, &r);
	return n < 0 ? -(int64_t)r : (int64_t)r;
}

uint64_t __muldi3(uint64_t a, uint64_t b);
uint64_t __muldi3(uint64_t a, uint64_t b)
{
	uint32_t al = (uint32_t)a, ah = (uint32_t)(a >> 32), bl = (uint32_t)b, bh = (uint32_t)(b >> 32);
	uint64_t lo = (uint64_t)al * bl; /* MULTU */
	return lo + ((uint64_t)(uint32_t)(al * bh + ah * bl) << 32);
}
