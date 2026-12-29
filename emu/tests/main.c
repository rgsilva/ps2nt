/* Host test runner for r59emu. */
#include "harness.h"

int main(void)
{
	t_int();
	t_branch();
	t_mem();
	t_stats();
	t_fpu_special();
	t_fpu();
	printf("HOST TOTAL %s (%u failures)\n", t_total_fail ? "FAIL" : "PASS", t_total_fail);
	return t_total_fail != 0;
}
