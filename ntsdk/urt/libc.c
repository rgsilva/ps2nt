/* C library parts that msvcrt.dll lacks or has in another form. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <windows.h>

int vsnprintf(char *buf, size_t n, const char *fmt, va_list ap)
{
	int r;

	if (n == 0)
		return 0;
	r = _vsnprintf(buf, n, fmt, ap);
	if (r < 0 || (size_t)r >= n) {
		buf[n - 1] = 0;
		r = (int)n;  /* truncated: the real length is unknown; >= n tells the caller */
	}
	return r;
}

int snprintf(char *buf, size_t n, const char *fmt, ...)
{
	va_list ap;
	int r;

	va_start(ap, fmt);
	r = vsnprintf(buf, n, fmt, ap);
	va_end(ap);
	return r;
}

void usleep(unsigned long us)
{
	Sleep(us / 1000);
}

/* decimal only; not correctly rounded in the last bit */
double strtod(const char *s, char **end)
{
	const char *p = s;
	double v = 0, scale = 1;
	int neg = 0, e = 0, eneg = 0, digits = 0;

	while (isspace((unsigned char)*p))
		p++;
	if (*p == '-' || *p == '+')
		neg = *p++ == '-';
	for (; *p >= '0' && *p <= '9'; p++, digits++)
		v = v * 10 + (*p - '0');
	if (*p == '.')
		for (p++; *p >= '0' && *p <= '9'; p++, digits++) {
			v = v * 10 + (*p - '0');
			scale *= 10;
		}
	if (!digits) {
		if (end)
			*end = (char *)s;
		return 0;
	}
	if (*p == 'e' || *p == 'E') {
		const char *q = p + 1;

		if (*q == '-' || *q == '+')
			eneg = *q++ == '-';
		if (*q >= '0' && *q <= '9') {
			for (; *q >= '0' && *q <= '9'; q++)
				if (e < 400)
					e = e * 10 + (*q - '0');
			p = q;
		}
	}
	while (e-- > 0) {
		if (eneg)
			scale *= 10;
		else
			v *= 10;
	}
	v /= scale;
	if (end)
		*end = (char *)p;
	return neg ? -v : v;
}

double atof(const char *s)
{
	return strtod(s, 0);
}
