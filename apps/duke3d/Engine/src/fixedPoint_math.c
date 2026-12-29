// "Build Engine & Tools" Copyright (c) 1993-1997 Ken Silverman
// Ken Silverman's official web site: "http://www.advsys.net/ken"
// See the included license file "BUILDLIC.TXT" for license info.
// This file has been modified from Ken Silverman's original release
// converted from asm to c by Jonof

#include <stdio.h>
#include "platform.h"
#include "fixedPoint_math.h"

void clearbuf(void *d, int32_t c, int32_t a)
{
	int32_t *p = (int32_t*)d;
	while ((c--) > 0) *(p++) = a;
}

void clearbufbyte(void *D, int32_t c, int32_t a)
{ // Cringe City
	uint8_t  *p = (uint8_t *)D;
	int32_t m[4] = { 0xffl,0xff00l,0xff0000l,0xff000000l };
	int32_t n[4] = { 0,8,16,24 };
	int32_t z=0;
	while ((c--) > 0) {
		*(p++) = (uint8_t )((a & m[z])>>n[z]);
		z=(z+1)&3;
	}
}

void copybuf(void *s, void *d, int32_t c)
{
	int32_t *p = (int32_t*)s, *q = (int32_t*)d;
	while ((c--) > 0) *(q++) = *(p++);
}

void copybufbyte(void *S, void *D, int32_t c)
{
	uint8_t  *p = (uint8_t *)S, *q = (uint8_t *)D;
	while((c--) > 0) *(q++) = *(p++);
}

void copybufreverse(void *S, void *D, int32_t c)
{
	uint8_t  *p = (uint8_t *)S, *q = (uint8_t *)D;
	while((c--) > 0) *(q++) = *(p--);
}

void qinterpolatedown16(int32_t* bufptr, int32_t num, int32_t val, int32_t add)
{ // gee, I wonder who could have provided this...
    int32_t i, *lptr = bufptr;
    for(i=0;i<num;i++) { lptr[i] = (val>>16); val += add; }
}

void qinterpolatedown16short(int32_t* bufptr, int32_t num, int32_t val, int32_t add)
{ // ...maybe the same person who provided this too?
    int32_t i; short *sptr = (short *)bufptr;
    for(i=0;i<num;i++) { sptr[i] = (short)(val>>16); val += add; }
}


#ifdef __NTMIPS__
/* ps2nt: (u1:u0) / v for u1 < v, Hacker's Delight divlu (two 32-bit divu); the R5900 traps the
   64-bit DDIV, and GCC's generic __divdi3 path is slower */
static uint32_t nt_divlu(uint32_t u1, uint32_t u0, uint32_t v)
{
	uint32_t un1, un0, vn1, vn0, q1, q0, un32, un21, un10, rhat;
	int s = 0;

	if (!(v & 0xffff0000u)) { s += 16; v <<= 16; }
	if (!(v & 0xff000000u)) { s += 8; v <<= 8; }
	if (!(v & 0xf0000000u)) { s += 4; v <<= 4; }
	if (!(v & 0xc0000000u)) { s += 2; v <<= 2; }
	if (!(v & 0x80000000u)) { s += 1; v <<= 1; }
	vn1 = v >> 16;
	vn0 = v & 0xffff;
	un32 = s ? (u1 << s) | (u0 >> (32 - s)) : u1;
	un10 = u0 << s;
	un1 = un10 >> 16;
	un0 = un10 & 0xffff;
	q1 = un32 / vn1;
	rhat = un32 - q1 * vn1;
	while (q1 >= 65536 || q1 * vn0 > (rhat << 16) + un1) {
		q1--;
		rhat += vn1;
		if (rhat >= 65536)
			break;
	}
	un21 = (un32 << 16) + un1 - q1 * v;
	q0 = un21 / vn1;
	rhat = un21 - q0 * vn1;
	while (q0 >= 65536 || q0 * vn0 > (rhat << 16) + un0) {
		q0--;
		rhat += vn1;
		if (rhat >= 65536)
			break;
	}
	return (q1 << 16) + q0;
}

int32_t nt_sdiv64_32(int64_t n, int32_t d)
{
	uint64_t un = n < 0 ? -(uint64_t)n : (uint64_t)n;
	uint32_t ud = d < 0 ? -(uint32_t)d : (uint32_t)d, q;

	if ((uint32_t)(un >> 32) >= ud)      /* quotient over 32 bits (x86 would fault) or d == 0 */
		return (int32_t)(n / d);
	q = nt_divlu((uint32_t)(un >> 32), (uint32_t)un, ud);
	return (n < 0) != (d < 0) ? -(int32_t)q : (int32_t)q;
}
#endif
