/* Single-precision math for --float single programs (libntuf.a only). Polynomials after Cephes
   (S. L. Moshier). Cody-Waite reduction by pi/2: good to about 1e-7 relative for |x| < 1e4,
   rougher above. msvcrt's math is not usable (double, FP registers in the MS ABI). */
#include <math.h>

#define PIO2_1 1.5703125f
#define PIO2_2 4.837512969970703125e-4f
#define PIO2_3 7.54978995489188216e-8f
#define TWOOPI 0.636619772367581343f
#define PIO2F 1.57079632679489662f
#define PIO4F 0.785398163397448310f
#define PIF 3.14159265358979324f

static float sin_poly(float y)
{
	float z = y * y;

	return ((-1.9515295891e-4f * z + 8.3321608736e-3f) * z - 1.6666654611e-1f) * z * y + y;
}

static float cos_poly(float y)
{
	float z = y * y;

	return ((2.443315711809948e-5f * z - 1.388731625493765e-3f) * z + 4.166664568298827e-2f) * z * z
	       - 0.5f * z + 1.0f;
}

/* x = k * pi/2 + y, |y| <= pi/4 */
static int reduce(float x, float *y)
{
	float a = x * TWOOPI;
	int k;

	if (a > 1e9f || a < -1e9f) {
		*y = 0.0f;
		return 0;
	}
	k = (int)(a < 0.0f ? a - 0.5f : a + 0.5f);
	a = (float)k;
	*y = ((x - a * PIO2_1) - a * PIO2_2) - a * PIO2_3;
	return k;
}

static float quad(int k, float y)
{
	switch (k & 3) {
	case 0: return sin_poly(y);
	case 1: return cos_poly(y);
	case 2: return -sin_poly(y);
	default: return -cos_poly(y);
	}
}

float sinf(float x)
{
	float y;
	int k = reduce(x, &y);

	return quad(k, y);
}

float cosf(float x)
{
	float y;
	int k = reduce(x, &y);

	return quad(k + 1, y);
}

/* GCC turns sinf(a) + cosf(a) into this */
void sincosf(float x, float *s, float *c)
{
	float y;
	int k = reduce(x, &y);

	*s = quad(k, y);
	*c = quad(k + 1, y);
}

float tanf(float x)
{
	float y, s, c;
	int k = reduce(x, &y);

	s = sin_poly(y);
	c = cos_poly(y);
	return k & 1 ? -c / s : s / c;
}

float atanf(float x)
{
	float y, z;
	int neg = x < 0.0f;

	if (neg)
		x = -x;
	if (x > 2.414213562373095f) {
		y = PIO2F;
		x = -1.0f / x;
	} else if (x > 0.4142135623730950f) {
		y = PIO4F;
		x = (x - 1.0f) / (x + 1.0f);
	} else {
		y = 0.0f;
	}
	z = x * x;
	y += (((8.05374449538e-2f * z - 1.38776856032e-1f) * z + 1.99777106478e-1f) * z
	      - 3.33329491539e-1f) * z * x + x;
	return neg ? -y : y;
}

float atan2f(float y, float x)
{
	float a;

	if (x == 0.0f) {
		if (y > 0.0f)
			return PIO2F;
		if (y < 0.0f)
			return -PIO2F;
		return 0.0f;
	}
	a = atanf(y / x);
	if (x < 0.0f)
		a += y < 0.0f ? -PIF : PIF;
	return a;
}

float fabsf(float x)
{
	return __builtin_fabsf(x);
}

/* The R5900's SQRT.S takes its operand from the ft field (fd = sqrt(ft)); GNU as encodes
   "sqrt.s fd, fs" in the MIPS form (operand in fs, ft = 0), which on the EE (and in PCSX2) returns
   the square root of $f0. So: the EE encoding by hand, sqrt.s $f0, ft = $f12 (0x460c0004), and
   ntcc builds with -fno-builtin-sqrtf so that GCC calls this instead of emitting sqrt.s. */
#ifdef __mips__
__asm__(".text\n\t.globl sqrtf\n\t.ent sqrtf\n\t.type sqrtf, @function\nsqrtf:\n"
	"\t.set noreorder\n\t.word 0x460c0004\n\tjr $31\n\tnop\n\t.set reorder\n"
	"\t.end sqrtf\n\t.size sqrtf, .-sqrtf\n");
#else
float sqrtf(float x)
{
	return __builtin_sqrtf(x);  /* host test */
}
#endif

/* |x| >= 2^23 has no fraction; below that the int conversion (cvt.w.s, truncating) is exact */
float floorf(float x)
{
	float f;

	if (x >= 8388608.0f || x <= -8388608.0f)
		return x;
	f = (float)(int)x;
	return f > x ? f - 1.0f : f;
}

float ceilf(float x)
{
	float f;

	if (x >= 8388608.0f || x <= -8388608.0f)
		return x;
	f = (float)(int)x;
	return f < x ? f + 1.0f : f;
}

float fmodf(float x, float y)
{
	float q;

	if (y == 0.0f)
		return 0.0f;
	q = x / y;
	if (q >= 8388608.0f || q <= -8388608.0f)
		return 0.0f;
	return x - (float)(int)q * y;
}

typedef union { float f; unsigned u; } fu;

float logf(float x)
{
	fu v;
	int e;
	float m, z, y;

	if (x <= 0.0f)
		return -1e30f;
	v.f = x;
	e = (int)((v.u >> 23) & 0xff) - 126;
	v.u = (v.u & 0x807fffffu) | 0x3f000000u;  /* m in [0.5, 1) */
	m = v.f;
	if (m < 0.707106781186547524f) {
		e--;
		m = m + m - 1.0f;
	} else {
		m = m - 1.0f;
	}
	z = m * m;
	y = (((((((( 7.0376836292e-2f * m - 1.1514610310e-1f) * m + 1.1676998740e-1f) * m
	         - 1.2420140846e-1f) * m + 1.4249322787e-1f) * m - 1.6668057665e-1f) * m
	       + 2.0000714765e-1f) * m - 2.4999993993e-1f) * m + 3.3333331174e-1f) * m * z;
	y += -2.12194440e-4f * (float)e;
	y += -0.5f * z;
	return m + y + 0.693359375f * (float)e;
}

float expf(float x)
{
	fu v;
	float z, k;
	int n;

	if (x > 88.0f)
		return 1.7e38f;
	if (x < -87.0f)
		return 0.0f;
	k = x * 1.44269504088896341f;
	n = (int)(k < 0.0f ? k - 0.5f : k + 0.5f);
	k = (float)n;
	x = x - k * 0.693359375f + k * 2.12194440e-4f;
	z = x * x;
	z = ((((( 1.9875691500e-4f * x + 1.3981999507e-3f) * x + 8.3334519073e-3f) * x
	       + 4.1665795894e-2f) * x + 1.6666665459e-1f) * x + 5.0000001201e-1f) * z + x + 1.0f;
	v.u = (unsigned)(n + 127) << 23;
	return z * v.f;
}

float powf(float x, float y)
{
	int i;

	if (y == 0.0f)
		return 1.0f;
	if (x == 0.0f)
		return 0.0f;
	if (x > 0.0f)
		return expf(y * logf(x));
	i = (int)y;
	if ((float)i != y)
		return 0.0f;
	x = expf(y * logf(-x));
	return i & 1 ? -x : x;
}
