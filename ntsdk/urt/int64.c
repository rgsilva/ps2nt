/* libgcc 64-bit integer helpers in 32-bit code only. ntdll's __ll_div family uses ld/sd and
   64-bit divides, which the R5900 traps; these do not trap. Algorithms: Hacker's Delight
   (divlu, divDu). */
#include <stdint.h>

typedef union {
	uint64_t u;
	int64_t s;
	struct { uint32_t lo, hi; } w;
} dw;

int __clzsi2(uint32_t x)
{
	int n = 0;

	if (x == 0)
		return 32;
	if (!(x & 0xffff0000u)) { n += 16; x <<= 16; }
	if (!(x & 0xff000000u)) { n += 8; x <<= 8; }
	if (!(x & 0xf0000000u)) { n += 4; x <<= 4; }
	if (!(x & 0xc0000000u)) { n += 2; x <<= 2; }
	if (!(x & 0x80000000u)) n += 1;
	return n;
}

int __ctzsi2(uint32_t x)
{
	int n = 0;

	if (x == 0)
		return 32;
	while (!(x & 1)) { n++; x >>= 1; }
	return n;
}

/* (u1:u0) / v, needs u1 < v; remainder to *r */
static uint32_t divlu(uint32_t u1, uint32_t u0, uint32_t v, uint32_t *r)
{
	const uint32_t b = 65536;
	uint32_t un1, un0, vn1, vn0, q1, q0, un32, un21, un10, rhat;
	int s = __clzsi2(v);

	v <<= s;
	vn1 = v >> 16;
	vn0 = v & 0xffff;
	un32 = s ? (u1 << s) | (u0 >> (32 - s)) : u1;
	un10 = u0 << s;
	un1 = un10 >> 16;
	un0 = un10 & 0xffff;
	q1 = un32 / vn1;
	rhat = un32 - q1 * vn1;
	while (q1 >= b || q1 * vn0 > b * rhat + un1) {
		q1--;
		rhat += vn1;
		if (rhat >= b)
			break;
	}
	un21 = un32 * b + un1 - q1 * v;
	q0 = un21 / vn1;
	rhat = un21 - q0 * vn1;
	while (q0 >= b || q0 * vn0 > b * rhat + un0) {
		q0--;
		rhat += vn1;
		if (rhat >= b)
			break;
	}
	if (r)
		*r = (un21 * b + un0 - q0 * v) >> s;
	return q1 * b + q0;
}

uint64_t __udivmoddi4(uint64_t a, uint64_t d, uint64_t *rem)
{
	dw u, v, q, r;

	u.u = a;
	v.u = d;
	if (v.w.hi == 0) {
		uint32_t k;

		if (u.w.hi < v.w.lo) {
			q.w.hi = 0;
			q.w.lo = divlu(u.w.hi, u.w.lo, v.w.lo, &k);
		} else {
			q.w.hi = u.w.hi / v.w.lo;  /* traps (break 7) for d == 0 */
			k = u.w.hi - q.w.hi * v.w.lo;
			q.w.lo = divlu(k, u.w.lo, v.w.lo, &k);
		}
		if (rem)
			*rem = k;
		return q.u;
	}
	{
		int n = __clzsi2(v.w.hi);
		dw v1, u1;
		uint64_t q0;

		v1.u = v.u << n;
		u1.u = u.u >> 1;
		q0 = (uint64_t)divlu(u1.w.hi, u1.w.lo, v1.w.hi, 0) << n >> 31;
		if (q0)
			q0--;
		r.u = u.u - q0 * v.u;
		if (r.u >= v.u) {
			q0++;
			r.u -= v.u;
		}
		if (rem)
			*rem = r.u;
		return q0;
	}
}

uint64_t __udivdi3(uint64_t a, uint64_t b)
{
	return __udivmoddi4(a, b, 0);
}

uint64_t __umoddi3(uint64_t a, uint64_t b)
{
	uint64_t r;

	__udivmoddi4(a, b, &r);
	return r;
}

int64_t __divdi3(int64_t a, int64_t b)
{
	int neg = (a < 0) ^ (b < 0);
	uint64_t q = __udivmoddi4(a < 0 ? -(uint64_t)a : (uint64_t)a,
				  b < 0 ? -(uint64_t)b : (uint64_t)b, 0);

	return neg ? -(int64_t)q : (int64_t)q;
}

int64_t __moddi3(int64_t a, int64_t b)
{
	uint64_t r;

	__udivmoddi4(a < 0 ? -(uint64_t)a : (uint64_t)a, b < 0 ? -(uint64_t)b : (uint64_t)b, &r);
	return a < 0 ? -(int64_t)r : (int64_t)r;
}

uint64_t __ashldi3(uint64_t a, int n)
{
	dw x;

	x.u = a;
	if (n & 32) {
		x.w.hi = x.w.lo << (n & 31);
		x.w.lo = 0;
	} else if (n) {
		x.w.hi = (x.w.hi << n) | (x.w.lo >> (32 - n));
		x.w.lo <<= n;
	}
	return x.u;
}

uint64_t __lshrdi3(uint64_t a, int n)
{
	dw x;

	x.u = a;
	if (n & 32) {
		x.w.lo = x.w.hi >> (n & 31);
		x.w.hi = 0;
	} else if (n) {
		x.w.lo = (x.w.lo >> n) | (x.w.hi << (32 - n));
		x.w.hi >>= n;
	}
	return x.u;
}

int64_t __ashrdi3(int64_t a, int n)
{
	dw x;

	x.s = a;
	if (n & 32) {
		x.w.lo = (uint32_t)((int32_t)x.w.hi >> (n & 31));
		x.w.hi = (uint32_t)((int32_t)x.w.hi >> 31);
	} else if (n) {
		x.w.lo = (x.w.lo >> n) | (x.w.hi << (32 - n));
		x.w.hi = (uint32_t)((int32_t)x.w.hi >> n);
	}
	return x.s;
}

int64_t __muldi3(int64_t a, int64_t b)
{
	dw x, y, r;

	x.s = a;
	y.s = b;
	r.u = (uint64_t)x.w.lo * y.w.lo;
	r.w.hi += x.w.lo * y.w.hi + x.w.hi * y.w.lo;
	return r.s;
}
