#ifndef _NTU_STDLIB_H
#define _NTU_STDLIB_H
#include "_ntu.h"
_NTU_BEGIN
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#define RAND_MAX 0x7fff
#define MAX_PATH_LEN 260
typedef struct { int quot, rem; } div_t;
typedef struct { long quot, rem; } ldiv_t;
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);
int atoi(const char *);
long atol(const char *);
long strtol(const char *, char **, int);
unsigned long strtoul(const char *, char **, int);
/* ntsdk runtime (soft float; msvcrt's versions return in FP registers) */
double atof(const char *);
double strtod(const char *, char **);
int abs(int);
long labs(long);
div_t div(int, int);
ldiv_t ldiv(long, long);
void exit(int) __attribute__((noreturn));
void _exit(int) __attribute__((noreturn));
void abort(void) __attribute__((noreturn));
int atexit(void (*)(void));
char *getenv(const char *);
int system(const char *);
int rand(void);
void srand(unsigned);
void qsort(void *, size_t, size_t, int (*)(const void *, const void *));
void *bsearch(const void *, const void *, size_t, size_t, int (*)(const void *, const void *));
char *_itoa(int, char *, int);
char *_fullpath(char *, const char *, size_t);
#define itoa _itoa
_NTU_END
#endif
