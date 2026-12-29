#ifndef _NTU_SYS_STAT_H
#define _NTU_SYS_STAT_H
#include "../_ntu.h"
#include <sys/types.h>
_NTU_BEGIN
int _mkdir(const char *);
/* POSIX form; the mode is ignored */
#define mkdir(path, ...) _mkdir(path)
_NTU_END
#endif
