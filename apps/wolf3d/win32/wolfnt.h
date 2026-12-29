/* Included before every Wolf4SDL source (ntcc --cflag -include): what the ntsdk C library
   headers do not have. */
#ifndef WOLFNT_H
#define WOLFNT_H

double sin(double);
double cos(double);
double tan(double);
double atan(double);
double atan2(double, double);

/* stat(): existence and size only (GetFileAttributesA / msvcrt) */
struct stat {
	long st_size;
	unsigned st_mode;
};
int nt_stat(const char *path, struct stat *st);
#define stat(p, b) nt_stat(p, b)

char *_ltoa(long, char *, int);
#define ltoa _ltoa

/* sdlnt.c */
extern int nt_diag, nt_stats;
void nt_log(const char *fmt, ...);
#endif
