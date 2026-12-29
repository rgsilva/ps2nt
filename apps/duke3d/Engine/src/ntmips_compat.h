/* Platform header for Windows NT 4.0 MIPS (ps2nt): msvcrt.dll C library through ntsdk/uinc,
   the PLATFORM_WIN32 code paths of Chocolate Duke3D, no SDL. */
#ifndef _INCLUDE_NTMIPS_COMPAT_H_
#define _INCLUDE_NTMIPS_COMPAT_H_

#define PLATFORM_WIN32 1
#define USER_DUMMY_NETWORK 1
#define LITTLE_ENDIAN 1234
#define BIG_ENDIAN 4321
#define BYTE_ORDER LITTLE_ENDIAN

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <inttypes.h>
#include <io.h>
#include <direct.h>
#include <fcntl.h>
#include <assert.h>
#include <sys/types.h>
#include <sys/stat.h>

#define kmalloc(x) malloc(x)
#define kkmalloc(x) malloc(x)
#define kfree(x) free(x)
#define kkfree(x) free(x)

#ifdef FP_OFF
#undef FP_OFF
#endif
#define FP_OFF(x) ((long) (x))

#define printext16 printext256
#define printext16_noupdate printext256_noupdate

#ifndef max
#define max(x, y)  (((x) > (y)) ? (x) : (y))
#endif
#ifndef min
#define min(x, y)  (((x) < (y)) ? (x) : (y))
#endif

#define __int64 long long
#define strncasecmp _strnicmp
#define strnicmp _strnicmp
#define strcmpi _stricmp
#define strlwr _strlwr
#define strupr _strupr
char *_strlwr(char *);
int _strnicmp(const char *, const char *, size_t);
long _filelength(int);
#define filelength _filelength
int _getch(void);
#define getch _getch

/* msvcrt (VC 4.2): struct _finddata_t, _findfirst/_findnext/_findclose */
struct _finddata_t {
	unsigned attrib;
	long time_create, time_access, time_write;
	unsigned long size;
	char name[260];
};
long _findfirst(const char *, struct _finddata_t *);
int _findnext(long, struct _finddata_t *);
int _findclose(long);

/* stat(): existence, size, directory flag (win32/dukent.c) */
struct stat {
	long st_size;
	unsigned st_mode;
};
int nt_stat(const char *path, struct stat *st);
#define stat(p, b) nt_stat(p, b)
#define S_IFDIR 0040000
#define _O_BINARY 0x8000
#define _O_RDONLY 0x0000
#define _O_WRONLY 0x0001
#define _O_RDWR 0x0002
#define _O_TRUNC 0x0200
#define _O_CREAT 0x0100
#define _S_IREAD 0x0100
#define _S_IWRITE 0x0080
#define _S_IRDWR 0x0180
#define S_IREAD 0x0100
#define S_IWRITE 0x0080
#define S_IRUSR S_IREAD
#define S_IWUSR S_IWRITE
#define S_IRGRP 0
#define S_IROTH 0


/* dukent.c */
extern int nt_diag, nt_stats;
void nt_log(const char *fmt, ...);

#endif
