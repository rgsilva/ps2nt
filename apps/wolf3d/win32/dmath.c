/* Double-precision sin, cos, tan, atan, atan2 for the soft-float build (msvcrt's math returns
   doubles in FP registers: never called). Wolf4SDL needs them for its start-up tables and a few
   rare angle calculations (boss projectiles, death camera). Error below 1e-15. */
#include "wolfnt.h"

#define PIO2_HI 1.57079632673412561417e+00
#define PIO2_LO 6.07710050650619224932e-11
#define NT_PI 3.14159265358979323846
#define NT_PIO2 1.57079632679489661923
#define NT_PIO4 0.78539816339744830962

/* sin and cos of r, |r| <= pi/4 (Taylor series) */
static double ksin(double r)
{
	double r2 = r * r, t = r, s = r;
	int k;

	for (k = 1; k < 12; k++) {
		t = -t * r2 / ((2 * k) * (2 * k + 1));
		s += t;
	}
	return s;
}

static double kcos(double r)
{
	double r2 = r * r, t = 1, s = 1;
	int k;

	for (k = 1; k < 12; k++) {
		t = -t * r2 / ((2 * k - 1) * (2 * k));
		s += t;
	}
	return s;
}

/* x = n * pi/2 + r */
static int reduce(double x, double *r)
{
	double fn = x / NT_PIO2;
	int n = (int)(fn < 0 ? fn - 0.5 : fn + 0.5);

	*r = (x - n * PIO2_HI) - n * PIO2_LO;
	return n;
}

double sin(double x)
{
	double r;

	switch (reduce(x, &r) & 3) {
	case 0: return ksin(r);
	case 1: return kcos(r);
	case 2: return -ksin(r);
	default: return -kcos(r);
	}
}

double cos(double x)
{
	double r;

	switch (reduce(x, &r) & 3) {
	case 0: return kcos(r);
	case 1: return -ksin(r);
	case 2: return -kcos(r);
	default: return ksin(r);
	}
}

double tan(double x)
{
	double r;
	int n = reduce(x, &r);

	return n & 1 ? -kcos(r) / ksin(r) : ksin(r) / kcos(r);
}

/* atan of t, |t| <= tan(pi/8) (series) */
static double katan(double t)
{
	double t2 = t * t, p = t, s = t;
	int k;

	for (k = 1; k < 24; k++) {
		p = -p * t2;
		s += p / (2 * k + 1);
	}
	return s;
}

double atan(double x)
{
	int neg = x < 0;
	double a;

	if (neg)
		x = -x;
	if (x > 2.41421356237309504880)        /* tan(3pi/8) */
		a = NT_PIO2 - katan(1 / x);
	else if (x > 0.41421356237309504880)   /* tan(pi/8) */
		a = NT_PIO4 + katan((x - 1) / (x + 1));
	else
		a = katan(x);
	return neg ? -a : a;
}

double atan2(double y, double x)
{
	if (x > 0)
		return atan(y / x);
	if (x < 0)
		return y >= 0 ? atan(y / x) + NT_PI : atan(y / x) - NT_PI;
	if (y > 0)
		return NT_PIO2;
	if (y < 0)
		return -NT_PIO2;
	return 0;
}
