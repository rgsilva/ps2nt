#ifndef _NTU_STRING_H
#define _NTU_STRING_H
#include "_ntu.h"
_NTU_BEGIN
void *memcpy(void *, const void *, size_t);
void *memmove(void *, const void *, size_t);
void *memset(void *, int, size_t);
int memcmp(const void *, const void *, size_t);
void *memchr(const void *, int, size_t);
size_t strlen(const char *);
char *strcpy(char *, const char *);
char *strncpy(char *, const char *, size_t);
char *strcat(char *, const char *);
char *strncat(char *, const char *, size_t);
int strcmp(const char *, const char *);
int strncmp(const char *, const char *, size_t);
int strcoll(const char *, const char *);
char *strchr(const char *, int);
char *strrchr(const char *, int);
char *strstr(const char *, const char *);
char *strpbrk(const char *, const char *);
size_t strspn(const char *, const char *);
size_t strcspn(const char *, const char *);
char *strtok(char *, const char *);
char *strerror(int);
char *_strdup(const char *);
int _stricmp(const char *, const char *);
int _strnicmp(const char *, const char *, size_t);
char *_strupr(char *);
char *_strlwr(char *);
#define strdup _strdup
#define strcasecmp _stricmp
#define strncasecmp _strnicmp
#define stricmp _stricmp
#define strnicmp _strnicmp
_NTU_END
#endif
