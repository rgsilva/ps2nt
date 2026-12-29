/* C relocation cases: jump table, function pointers, struct return, 64-bit division. */
typedef unsigned long long u64;
struct pair { int a, b; };
extern int EdgeTable[];
int edge_common_var;
static int counter;
int (*edge_fp[3])(int);
static int f0(int x) { return x + 1; }
static int f1(int x) { return x * 3; }
static int f2(int x) { return x ^ 5; }
int (*edge_fp[3])(int) = { f0, f1, f2 };

int EdgeSwitch(int x)
{
	switch (x) {
	case 0: return counter + 10;
	case 1: return 22;
	case 2: return 37;
	case 3: return 41;
	case 4: return edge_common_var;
	case 5: return 59;
	case 6: return 67;
	case 7: return 71;
	}
	return -1;
}

struct pair EdgePair(int a)
{
	struct pair p = { a, edge_fp[a % 3](a) };
	counter++;
	return p;
}

u64 EdgeDiv(u64 a, u64 b) { return a / b + a % b; }
long long EdgeSDiv(long long a, long long b) { return a / b + a % b; }
