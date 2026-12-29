/* fpcheck [fdceougx]: calls the NT functions that the FP filter of ps2disk corrects and prints the
   results as bits with "ok" or "WRONG, want ..." (docs/fp-differences.md; last line = count).
   Groups: f = msvcrt float functions, d = fmod, c = cosh and fmod paths with an odd-register
   dmfc1/dmtc1, e = exp, o = oleaut32 strings, g = GDI, u = double -> unsigned >= 2^31 (oleaut32
   VarUI4FromR8: reads the FCSR flags), x = 64-bit moves with an odd register in this program's
   own code (u and x need r59emu, not the filter). Default all.
   Build: tools/fpscan/test/build.sh. */
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>

HMODULE LoadLibraryA(LPCSTR);
void *GetProcAddress(HMODULE, LPCSTR);
int SetMapMode(HDC, int);
BOOL SetWindowExtEx(HDC, int, int, void *);
BOOL SetViewportExtEx(HDC, int, int, void *);
BOOL LPtoDP(HDC, POINT *, int);
int ReleaseDC(HWND, HDC);
HFONT CreateFontA(int, int, int, int, int, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD,
		  LPCSTR);
typedef struct {
	LONG tmHeight, tmAscent, tmDescent, tmInternalLeading, tmExternalLeading, tmAveCharWidth,
	    tmMaxCharWidth, tmWeight, tmOverhang, tmDigitizedAspectX, tmDigitizedAspectY;
	unsigned char rest[32];
} TM;
BOOL GetTextMetricsA(HDC, TM *);

typedef struct {
	DWORD code, flags;
	void *next, *addr;
} EXREC;
typedef struct {
	EXREC *rec;
	void *ctx;
} EXPTRS;
void *SetUnhandledExceptionFilter(long (*)(EXPTRS *));

static jmp_buf catcher;
static int bad;
static long filter(EXPTRS *e)
{
	printf("  -> exception %08lx at %p\n", (unsigned long)e->rec->code, e->rec->addr);
	fflush(stdout);
	bad++;
	longjmp(catcher, 1);
}

void fpcall_dd(void *fn, const unsigned long long *a, const unsigned long long *b, unsigned long long *r);
void fpodd(unsigned op, const unsigned long long *in, unsigned long long *out);
void fpcall_ff(void *fn, const unsigned *a, const unsigned *b, unsigned *r);

static const struct {
	const char *name;
	unsigned a, b, want;
} f1[] = {
	{"sqrtf", 0x40000000, 0, 0x3fb504f3},  /* 2 */
	{"sqrtf", 0x41100000, 0, 0x40400000},  /* 9 */
	{"asinf", 0x3f666666, 0, 0x3f8f549b},  /* 0.9 */
	{"sinf", 0x40a00000, 0, 0xbf757c10},   /* 5 */
	{"cosf", 0x40a00000, 0, 0x3e913c2c},   /* 5 */
	{"tanf", 0x3fc00000, 0, 0x41619f6b},   /* 1.5 */
	{"expf", 0x3ecccccd, 0, 0x3fbef41d},   /* 0.4 */
	{"expf", 0x40200000, 0, 0x4142eb7f},   /* 2.5 */
	{"fmodf", 0x40f00000, 0x40000000, 0x3fc00000}, /* 7.5, 2 */
};
static const struct {
	char grp;
	const char *dll, *name;
	unsigned long long a, b, want; /* IEEE double bits */
} f2[] = {
	{'d', "msvcrt.dll", "fmod", 0x401e000000000000ull, 0x4000000000000000ull,
	 0x3ff8000000000000ull}, /* 7.5, 2.0 */
	{'d', "msvcrt.dll", "fmod", 0xc01f000000000000ull, 0x4000000000000000ull,
	 0xbffc000000000000ull}, /* -7.75, 2.0 */
	{'d', "crtdll.dll", "fmod", 0x401e000000000000ull, 0x4000000000000000ull,
	 0x3ff8000000000000ull}, /* 7.5, 2.0 */
	{'d', "msvcrt20.dll", "fmod", 0x401e000000000000ull, 0x4000000000000000ull,
	 0x3ff8000000000000ull}, /* 7.5, 2.0 */
	{'c', "msvcrt.dll", "cosh", 0x3ff0000000000000ull, 0x0000000000000000ull,
	 0x3ff8b07551d9f550ull}, /* 1.0, 0.0 */
	{'c', "msvcrt.dll", "cosh", 0x4024000000000000ull, 0x0000000000000000ull,
	 0x40c5829dd053712eull}, /* 10.0, 0.0 */
	{'c', "msvcrt.dll", "fmod", 0x4202a05f20000000ull, 0x4008000000000000ull,
	 0x3ff0000000000000ull}, /* 10000000000.0, 3.0 */
	{'c', "msvcrt.dll", "fmod", 0x7e37e43c8800759cull, 0x401c000000000000ull,
	 0x3ff0000000000000ull}, /* 1e+300, 7.0 */
	{'e', "msvcrt.dll", "exp", 0x3fe0000000000000ull, 0x0000000000000000ull,
	 0x3ffa61298e1e069cull}, /* 0.5 */
	{'e', "msvcrt.dll", "exp", 0x3ff0000000000000ull, 0x0000000000000000ull,
	 0x4005bf0a8b145769ull}, /* 1.0 */
	{'e', "msvcrt.dll", "exp", 0x4000000000000000ull, 0x0000000000000000ull,
	 0x401d8e64b8d4ddaeull}, /* 2.0 */
	{'e', "msvcrt.dll", "exp", 0xbff0000000000000ull, 0x0000000000000000ull,
	 0x3fd78b56362cef38ull}, /* -1.0 */
};

/* one unit in the last place of difference is accepted (the R5900 rounds single toward zero) */
static void verdict(int ok, unsigned long long want)
{
	if (ok)
		printf(" ok\n");
	else
		printf(" WRONG, want %x%08x\n", (unsigned)(want >> 32), (unsigned)want);
	bad += !ok;
	fflush(stdout);
}

int main(int argc, char **argv)
{
	HMODULE m = LoadLibraryA("msvcrt.dll");
	const char *only = argc > 1 ? argv[1] : "fdceougx";
	unsigned i;
	SetUnhandledExceptionFilter(filter);
	for (i = 0; strchr(only, 'f') && i < sizeof(f1) / sizeof(f1[0]); i++) {
		void *fn = GetProcAddress(m, f1[i].name);
		unsigned r = 0;
		printf("msvcrt %s(%08x%s%.0x)", f1[i].name, f1[i].a, f1[i].b ? ", " : "", f1[i].b);
		fflush(stdout);
		if (fn && !setjmp(catcher))
			fpcall_ff(fn, &f1[i].a, &f1[i].b, &r);
		else if (fn)
			continue;
		printf(" = %08x", r);
		verdict(r - f1[i].want + 1 <= 2, f1[i].want);
	}
	for (i = 0; i < sizeof(f2) / sizeof(f2[0]); i++) {
		void *fn;
		unsigned long long a = f2[i].a, b = f2[i].b, r = 0;
		if (!strchr(only, f2[i].grp))
			continue;
		fn = GetProcAddress(LoadLibraryA(f2[i].dll), f2[i].name);
		printf("%s %s(%08x%08x, %08x%08x)", f2[i].dll, f2[i].name, (unsigned)(a >> 32), (unsigned)a,
		       (unsigned)(b >> 32), (unsigned)b);
		fflush(stdout);
		if (fn && !setjmp(catcher))
			fpcall_dd(fn, &a, &b, &r);
		else if (fn)
			continue;
		printf(" = %08x%08x", (unsigned)(r >> 32), (unsigned)r);
		verdict(r - f2[i].want + 1 <= 2, f2[i].want);
	}
	if (strchr(only, 'o')) {
		typedef long (*v4)(const unsigned short *, unsigned long, unsigned long, unsigned long *);
		static const char *const in[] = {"2.7", "2.5", "3.5", "1234567.89", "4000000000.4"};
		static const unsigned want[] = {3, 2, 4, 1234568, 4000000000u};
		v4 fn = (v4)GetProcAddress(LoadLibraryA("oleaut32.dll"), "VarUI4FromStr");
		for (i = 0; i < sizeof(in) / sizeof(in[0]); i++) {
			unsigned short w[32];
			unsigned long r = 0;
			long hr = -1;
			unsigned k;
			for (k = 0; in[i][k] && k < 31; k++)
				w[k] = (unsigned char)in[i][k];
			w[k] = 0;
			if (fn)
				hr = fn(w, 0x409, 0, &r);
			printf("oleaut32 VarUI4FromStr(\"%s\") = %lu (hr %08lx)", in[i], r, (unsigned long)hr);
			verdict(r == want[i], want[i]);
		}
	}
	if (strchr(only, 'u')) {
		static const struct {
			unsigned long long a;
			unsigned want;
		} in[] = {
			{0x4004000000000000ull, 2},	     /* 2.5 */
			{0x41dfffffffc00000ull, 0x7fffffff}, /* 2^31 - 1 */
			{0x41e0000000000000ull, 0x80000000}, /* 2^31 */
			{0x41e65a0bc0000000ull, 3000000000u},
			{0x41efffffffe00000ull, 0xffffffff}, /* 2^32 - 1 */
		};
		void *fn = GetProcAddress(LoadLibraryA("oleaut32.dll"), "VarUI4FromR8");
		for (i = 0; fn && i < sizeof(in) / sizeof(in[0]); i++) {
			unsigned long long out = 0, r;
			printf("oleaut32 VarUI4FromR8(%08x%08x)", (unsigned)(in[i].a >> 32), (unsigned)in[i].a);
			fflush(stdout);
			if (setjmp(catcher))
				continue;
			fpcall_dd(fn, &in[i].a, &out, &r); /* $a2 = &out: the result pointer */
			printf(" = %08x", (unsigned)out);
			verdict((unsigned)out == in[i].want, in[i].want);
		}
	}
	if (strchr(only, 'x')) {
		static const char *const name[] = {"dmfc1 $f13", "dmtc1 $f13", "ldc1 $f13", "sdc1 $f13"};
		for (i = 0; i < 4; i++) {
			static const unsigned long long v = 0x400921fb54442d18ull;
			unsigned long long r = 0;
			printf("odd %s", name[i]);
			fflush(stdout);
			if (setjmp(catcher))
				continue;
			fpodd(i, &v, &r);
			printf(" = %08x%08x", (unsigned)(r >> 32), (unsigned)r);
			verdict(r == v, v);
		}
	}
	if (strchr(only, 'g')) {
		HDC dc = GetDC(0);
		POINT p[6];
		static const char *const faces[] = {"Arial", "Times New Roman", "Courier New"};
		for (i = 0; i < 6; i++)
			p[i].x = p[i].y = (LONG)i * 5 + 1;
		SetMapMode(dc, 8); /* MM_ANISOTROPIC */
		SetWindowExtEx(dc, 30, 30, 0);
		SetViewportExtEx(dc, 20, 20, 0);
		LPtoDP(dc, p, 6);
		printf("gdi LPtoDP 2/3: 1 6 11 16 21 26 ->");
		for (i = 0; i < 6; i++)
			printf(" %ld", p[i].x);
		verdict(p[0].x == 1 && p[1].x == 4 && p[2].x == 7 && p[3].x == 11 && p[4].x == 14 && p[5].x == 17, 0);
		SetMapMode(dc, 1);
		for (i = 0; i < 3; i++) {
			TM tm;
			HFONT f = CreateFontA(-13, 0, 0, 0, 400, 0, 0, 0, 0, 0, 0, 0, 0, faces[i]);
			HGDIOBJ old = SelectObject(dc, f);
			memset(&tm, 0, sizeof(tm));
			GetTextMetricsA(dc, &tm);
			printf("gdi %s -13: height %ld asc %ld desc %ld intlead %ld extlead %ld avgw %ld maxw %ld",
			       faces[i], tm.tmHeight, tm.tmAscent, tm.tmDescent, tm.tmInternalLeading,
			       tm.tmExternalLeading, tm.tmAveCharWidth, tm.tmMaxCharWidth);
			verdict(tm.tmInternalLeading >= 0 && tm.tmInternalLeading < 8 && tm.tmAveCharWidth < 16, 0);
			SelectObject(dc, old);
			DeleteObject(f);
		}
		ReleaseDC(0, dc);
	}
	printf("fpcheck %s: %d wrong\n", only, bad);
	return bad;
}
