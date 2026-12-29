/* FP context test for --float single user code on our HAL: FP registers across preemption
   (3 threads), across system calls and kernel callbacks (inter-thread SendMessage into a
   WndProc), float math in a WndProc; and how this CPU (or PCSX2) does non-IEEE cases.
   fptest [seconds]: prints the results; exit code = number of failures. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <windows.h>

int fp_spin(unsigned seed, unsigned spins);
int fp_call(unsigned seed, void (*fn)(void));
unsigned fp_fcr(int n);


static volatile int stop;
static float ref;
static HWND win;
static volatile LONG bad_wnd, n_wnd;

/* a fixed float workload: same bits every time unless FP state is lost */
static float work(int n)
{
	float s = 0.0f, x = 0.25f;
	int i;

	for (i = 1; i <= n; i++) {
		s += sinf(x) * sqrtf((float)i) / (1.0f + x);
		x = x * 1.0001f + 0.003f;
	}
	return s;
}

static int same(float a, float b)
{
	return memcmp(&a, &b, 4) == 0;
}

struct th {
	unsigned seed;
	unsigned loops, bad_regs, bad_math;
};

static DWORD spinner(void *p)
{
	struct th *t = p;

	while (!stop) {
		t->bad_regs += fp_spin(t->seed + t->loops, 20000);
		if (!same(work(300), ref))
			t->bad_math++;
		t->loops++;
	}
	return 0;
}

static LRESULT wndproc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
	if (m == WM_USER) {
		n_wnd++;
		if (!same(work(200), *(float *)lp))
			bad_wnd++;
		return 7;
	}
	return DefWindowProcA(w, m, wp, lp);
}

/* the other thread: SendMessage across threads = kernel callback in the main thread */
static float ref200;

static DWORD sender(void *p)
{
	(void)p;
	while (!stop) {
		if (SendMessageA(win, WM_USER, 0, (LPARAM)&ref200) != 7)
			bad_wnd++;
		Sleep(1);
	}
	return 0;
}

static void pump_some(void)
{
	MSG msg;
	DWORD t = GetTickCount();

	while (GetTickCount() - t < 30) {
		while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
			TranslateMessage(&msg);
			DispatchMessageA(&msg);
		}
		MsgWaitForMultipleObjects(0, NULL, FALSE, 5, 0x04ff);
	}
}

static void sys_some(void)
{
	Sleep(0);
	GetTickCount();
	Sleep(2);
}

static unsigned bits(float f)
{
	unsigned u;

	memcpy(&u, &f, 4);
	return u;
}

static float fbits(unsigned u)
{
	float f;

	memcpy(&f, &u, 4);
	return f;
}

static void semantics(void)
{
	volatile float a, b, z = 0.0f, one = 1.0f, three = 3.0f, big = 1e38f, tiny = 1e-38f;
	volatile float inf = fbits(0x7f800000u), nan = fbits(0x7fc00000u);
	volatile int i;

	a = 2.75f; i = (int)a; printf("(int)2.75 = %d\n", i);
	a = -2.75f; i = (int)a; printf("(int)-2.75 = %d\n", i);
	a = 3e9f; i = (int)a; printf("(int)3e9 = %d (0x%08x)\n", i, (unsigned)i);
	a = -3e9f; i = (int)a; printf("(int)-3e9 = %d (0x%08x)\n", i, (unsigned)i);
	a = one / z; printf("1/0 = 0x%08x\n", bits(a));
	a = -one / z; printf("-1/0 = 0x%08x\n", bits(a));
	a = z / z; printf("0/0 = 0x%08x\n", bits(a));
	a = -4.0f; b = sqrtf(a); printf("sqrt(-4) = 0x%08x\n", bits(b));
	a = big * 10.0f; printf("1e38*10 = 0x%08x\n", bits(a));
	a = tiny * 1e-5f; printf("1e-38*1e-5 = 0x%08x (IEEE denormal 0x00000000..0x007fffff)\n", bits(a));
	a = one / three; b = a * three; printf("1/3 = 0x%08x (IEEE 0x3eaaaaab), (1/3)*3 = 0x%08x (IEEE 0x3f800000)\n",
					      bits(a), bits(b));
	a = 0.1f; b = a + 0.2f; printf("0.1+0.2 = 0x%08x (IEEE 0x3e99999a)\n", bits(b));
	a = inf + one; printf("[0x7f800000]+1 = 0x%08x\n", bits(a));
	printf("[0x7f800000] > 1e38: %d\n", inf > big);
	a = nan + one; printf("[0x7fc00000]+1 = 0x%08x\n", bits(a));
	printf("[0x7fc00000] == itself: %d\n", nan == nan);
	a = z * inf; printf("0*[0x7f800000] = 0x%08x\n", bits(a));
	a = -0.0f; b = a + z; printf("-0+0 = 0x%08x\n", bits(b));
	a = 16777216.0f; b = a + one; printf("2^24+1 = 0x%08x (IEEE 0x4b800000)\n", bits(b));
	a = 1.5f; i = (int)floorf(a); printf("floorf(1.5) = %d, floorf(-1.5) = %d, ceilf(-1.5) = %d\n",
					     i, (int)floorf(-a), (int)ceilf(-a));
}

int main(int argc, char **argv)
{
	int secs = argc > 1 ? atoi(argv[1]) : 20;
	struct th t[3];
	HANDLE h[3], hs;
	WNDCLASSA wc;
	DWORD t0;
	unsigned calls = 0, bad_call = 0, k;
	int fails = 0;

	printf("fptest: FCR0 0x%08x FCR31 0x%08x\n", fp_fcr(0), fp_fcr(1));
	semantics();
	ref = work(300);
	ref200 = work(200);
	printf("work(300) = 0x%08x, work(200) = 0x%08x\n", bits(ref), bits(ref200));

	memset(&wc, 0, sizeof(wc));
	wc.lpfnWndProc = wndproc;
	wc.hInstance = GetModuleHandleA(NULL);
	wc.lpszClassName = "fptest";
	RegisterClassA(&wc);
	win = CreateWindowExA(0, "fptest", "fptest", 0, 0, 0, 10, 10, NULL, NULL, wc.hInstance, NULL);

	memset(t, 0, sizeof(t));
	for (k = 0; k < 3; k++) {
		t[k].seed = 0x3f800000u + k * 0x100000u;
		h[k] = CreateThread(NULL, 0, spinner, &t[k], 0, NULL);
	}
	hs = CreateThread(NULL, 0, sender, NULL, 0, NULL);
	t0 = GetTickCount();
	while (GetTickCount() - t0 < (DWORD)secs * 1000) {
		bad_call += fp_call(0x40000000u + calls, calls & 1 ? pump_some : sys_some);
		calls++;
	}
	stop = 1;
	WaitForSingleObject(hs, 5000);
	pump_some();
	for (k = 0; k < 3; k++) {
		WaitForSingleObject(h[k], 10000);
		printf("thread %u: %u loops, %u bad registers, %u bad results\n", k, t[k].loops, t[k].bad_regs,
		       t[k].bad_math);
		fails += t[k].bad_regs + t[k].bad_math + (t[k].loops == 0);
	}
	printf("main: %u calls (Sleep / message pump with kernel callbacks), %u bad f20-f31\n", calls, bad_call);
	printf("wndproc: %ld inter-thread messages, %ld bad results\n", n_wnd, bad_wnd);
	fails += bad_call + bad_wnd + (n_wnd == 0);
	printf("fptest: %s (%d failures)\n", fails ? "FAIL" : "PASS", fails);
	return fails;
}
