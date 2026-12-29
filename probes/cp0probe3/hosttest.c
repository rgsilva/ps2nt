/* Host check of the loop generator and the simulator: every config must give its wanted iteration count. */
#include <stdio.h>
#include <string.h>
#include "loopgen.h"

static u8 mem[WIN_SIZE];

int main(void)
{
	static const int ns[] = {1, 2, 3, 4, 5, 8, 100, 1000};
	u32 w[64], r[32];
	int L, k, s, i, top, cnt, bad = 0, total = 0;
	for (L = 2; L <= 8; L++)
		for (k = 0; k < K_NUM; k++)
			for (s = 0; s < S_NUM; s++) {
				if (!sc_valid(L, k, s))
					continue;
				for (i = 0; i < 8; i++) {
					struct sconf c = {L, k, s, ns[i]};
					struct simr res;
					u32 base = 0x00200000;
					int nw = sc_build(&c, w, &top, r, &cnt);
					if (nw != L + 3) {
						printf("len L%d %s %s: %d words\n", L, k_name[k], s_name[s], nw);
						bad++;
					}
					r[25] = base;
					win_pattern(mem);
					sim_run(w, base, nw, base, r, mem, base + 4 * top, 1000000, &res);
					total++;
					if (res.status || res.hits != (u32)ns[i] || (cnt && r[16] != (u32)ns[i])) {
						printf("BAD L%d %s %s n=%d: status %d hits %u s0 %u\n", L, k_name[k], s_name[s], ns[i], res.status,
						       res.hits, r[16]);
						bad++;
					}
				}
			}
	printf("synthetic: %d configs, %d bad\n", total, bad);
	for (i = 0; i < nt_nloops; i++) {
		const struct ntx *x = &nt_loops[i];
		printf("%-40s %#7x %2u words:", x->b->name, x->b->va, x->b->n);
		for (k = 0; k < x->np; k++) {
			struct simr res;
			u32 base = 0x00200000 + (x->b->va & 63) - 4;
			int nw = nx_build(x, w, &top);
			reg_markers(r);
			win_pattern(mem);
			x->setup(x->p[k], r, mem);
			r[25] = base;
			sim_run(w, base, nw, base, r, mem, base + 4 * top, 1000000, &res);
			printf(" p%d:%s%u[%x..%x]", x->p[k], res.status ? "ERR" : "", res.hits, res.lo, res.hi);
			if (res.status) {
				printf("(st%d pc %x w %08x)", res.status, res.bad_pc, res.bad_w);
				bad++;
			}
		}
		printf("\n");
	}
	printf("%s\n", bad ? "FAIL" : "OK");
	return bad != 0;
}
