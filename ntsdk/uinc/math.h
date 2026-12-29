/* No msvcrt math (it returns doubles in FP registers). With --float single (libntuf.a): the
   runtime's own single-precision functions (urt/mathf.c). */
#ifndef _NTU_MATH_H
#define _NTU_MATH_H
#include "_ntu.h"
_NTU_BEGIN
double fabs(double);
#ifdef __mips_hard_float
float sinf(float);
float cosf(float);
void sincosf(float, float *, float *);
float tanf(float);
float atanf(float);
float atan2f(float, float);
float fabsf(float);
float sqrtf(float);
float floorf(float);
float ceilf(float);
float fmodf(float, float);
float logf(float);
float expf(float);
float powf(float, float);
#endif
_NTU_END
#define fabs(x) __builtin_fabs(x)
#endif
