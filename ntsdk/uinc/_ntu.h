/* Common definitions of the ntsdk user-mode headers (Win32 on NT 4.0 MIPS, msvcrt.dll). */
#ifndef _NTU_H
#define _NTU_H
#include <stddef.h>
#ifdef __cplusplus
#define _NTU_BEGIN extern "C" {
#define _NTU_END }
#else
#define _NTU_BEGIN
#define _NTU_END
#endif
/* data exported by a DLL: reached through its IAT slot (__imp_NAME) */
#define _NTU_IMPDATA(type, name) extern type *__imp_##name
#endif
