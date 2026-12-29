#ifndef _NTU_UNISTD_H
#define _NTU_UNISTD_H
#include "_ntu.h"
_NTU_BEGIN
int _access(const char *, int);
int _unlink(const char *);
int _isatty(int);
char *_getcwd(char *, int);
int _chdir(const char *);
int _rmdir(const char *);
int _close(int);
int _read(int, void *, unsigned);
int _write(int, const void *, unsigned);
long _lseek(int, long, int);
void usleep(unsigned long);  /* ntsdk runtime: Sleep */
#define F_OK 0
#define W_OK 2
#define R_OK 4
#define access _access
#define unlink _unlink
#define isatty _isatty
#define getcwd _getcwd
#define chdir _chdir
#define rmdir _rmdir
#define close _close
#define read _read
#define write _write
#define lseek _lseek
_NTU_END
#endif
