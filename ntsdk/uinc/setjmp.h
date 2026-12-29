/* ntsdk's own setjmp/longjmp (urt/setjmp.S); not msvcrt's. */
#ifndef _NTU_SETJMP_H
#define _NTU_SETJMP_H
#include "_ntu.h"
_NTU_BEGIN
typedef int jmp_buf[24];
int setjmp(jmp_buf);
void longjmp(jmp_buf, int) __attribute__((noreturn));
#define _setjmp setjmp
_NTU_END
#endif
