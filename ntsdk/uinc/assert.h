#ifndef _NTU_ASSERT_H
#define _NTU_ASSERT_H
#include "_ntu.h"
_NTU_BEGIN
void _assert(const char *, const char *, unsigned);
_NTU_END
#endif
#undef assert
#ifdef NDEBUG
#define assert(e) ((void)0)
#else
#define assert(e) ((e) ? (void)0 : _assert(#e, __FILE__, __LINE__))
#endif
