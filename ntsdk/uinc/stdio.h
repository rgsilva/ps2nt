/* stdio for msvcrt.dll (NT 4.0). FILE is msvcrt's 32-byte struct _iobuf (_file at +16, seen in _fileno). */
#ifndef _NTU_STDIO_H
#define _NTU_STDIO_H
#include "_ntu.h"
#include <stdarg.h>
_NTU_BEGIN
typedef struct _iobuf {
	char *_ptr;
	int _cnt;
	char *_base;
	int _flag;
	int _file;
	int _charbuf;
	int _bufsiz;
	char *_tmpfname;
} FILE;
typedef long fpos_t;
_NTU_IMPDATA(FILE, _iob);
#define stdin (&__imp__iob[0])
#define stdout (&__imp__iob[1])
#define stderr (&__imp__iob[2])
#define EOF (-1)
#define BUFSIZ 512
#define FILENAME_MAX 260
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#define _IOFBF 0x0000
#define _IOLBF 0x0040
#define _IONBF 0x0004
FILE *fopen(const char *, const char *);
FILE *freopen(const char *, const char *, FILE *);
FILE *_fdopen(int, const char *);
int fclose(FILE *);
size_t fread(void *, size_t, size_t, FILE *);
size_t fwrite(const void *, size_t, size_t, FILE *);
int fseek(FILE *, long, int);
long ftell(FILE *);
void rewind(FILE *);
int fgetpos(FILE *, fpos_t *);
int fsetpos(FILE *, const fpos_t *);
int fflush(FILE *);
int feof(FILE *);
int ferror(FILE *);
void clearerr(FILE *);
int fgetc(FILE *);
int getc(FILE *);
int getchar(void);
char *fgets(char *, int, FILE *);
int fputc(int, FILE *);
int putc(int, FILE *);
int putchar(int);
int fputs(const char *, FILE *);
int puts(const char *);
int ungetc(int, FILE *);
int setvbuf(FILE *, char *, int, size_t);
void setbuf(FILE *, char *);
int printf(const char *, ...);
int fprintf(FILE *, const char *, ...);
int sprintf(char *, const char *, ...);
int vprintf(const char *, va_list);
int vfprintf(FILE *, const char *, va_list);
int vsprintf(char *, const char *, va_list);
int _snprintf(char *, size_t, const char *, ...);
int _vsnprintf(char *, size_t, const char *, va_list);
/* C99 forms (ntsdk runtime): always terminated, return the full length */
int snprintf(char *, size_t, const char *, ...);
int vsnprintf(char *, size_t, const char *, va_list);
int scanf(const char *, ...);
int sscanf(const char *, const char *, ...);
int fscanf(FILE *, const char *, ...);
int remove(const char *);
int rename(const char *, const char *);
FILE *tmpfile(void);
char *tmpnam(char *);
void perror(const char *);
int _fileno(FILE *);
#define fileno _fileno
#define fdopen _fdopen
_NTU_END
#endif
