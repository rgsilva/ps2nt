/* r59emu PS2 test: runs R4000 instructions that trap on the R5900 and checks the emulation.
   Output: "R59EMU <group> pass=N fail=M", up to 10 detail lines per failing group, "R59EMU END". */
#include <kernel.h>
#include <debug.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "r59emu.h"
#include "r59test.h"
#include "vec_gen.h"

#ifdef SELFTRAP
#define MODE "selftrap (break instead of the real trap)"
#else
#define MODE "hwtrap"
#endif

#define MFC0(r) ({ u32 _v; __asm__ volatile("mfc0 %0, $" #r : "=r"(_v)); _v; })
#define MTC0(r, v) __asm__ volatile("mtc0 %0, $" #r "\n\tsync.p" ::"r"((u32)(v)))
#define ST_IE  0x00000001
#define ST_EIE 0x00010000
#define ST_CU1 0x20000000
#define SIO_ISR ((volatile u32 *)0x1000f130)
#define SIO_TX  ((volatile u8 *)0x1000f180)
#define K0(p) ((u32)(p) | 0x80000000)

/* asm */
extern void r59emu_vector(void);
extern struct r59emu_frame r59emu_frame0;
extern u32 r59emu_next;
extern void t_next(void), t_panic_entry(void), t_watchdog(void), flush_all(void);
extern u32 at_swap(u32 *p, u32 v), at_swap_trap(u32 *p, u32 v), at_inc(u32 *p);
extern void at_count(u32 *p);
extern u64 at_add64(u64 *p, s32 v);
extern void ctx_save(u64 *b), ctx_load(const u64 *b), fpr_put(const u32 *v), fpr_get(u32 *v);
extern int bc1_ceq(const u32 *ab), bc1_clt(const u32 *ab);
extern void up_ll(u64 *b);
extern u32 link_probe(u32 *m);
extern u32 time_llsc(u32 *p, int n), time_addd(int n), time_loop(int n);
extern u32 time_ldc1(void *m, int n), time_ll(void *m, int n), time_inc(void *m, int n), time_copy(void *d, void *s, int n);
extern u32 time_trunc(void *m, int n), time_dmtc1(void *m, int n), time_fill(void *m, int n), time_clt(void *m, int n);
extern void t_vec_fast(void), t_vec_other(void), t_vec_null(void);
extern int t_skip(struct r59emu_frame *f);
extern void t_user(void (*fn)(struct vio *), struct vio *arg), fuzz_fn(struct vio *);
extern u32 fuzz_code[];
extern const u32 vtab_start[], vtab_end[], htab_start[], htab_end[];

struct t_ctl t_ctl __attribute__((aligned(64)));
u8 panic_stack[PANIC_STACK] __attribute__((aligned(16)));
static struct r59emu_state st;
static struct r59emu_fpu fpumem;
static u32 watch, watch_limit = 100000;
int (*r59emu_fn)(struct r59emu_frame *f); /* r59stub.S, R59EMU_TIMING */
static struct r59emu_stats stats;
static int fast;     /* 1: the vector has the fast path (r59fast.S) */
static int hook_tlb; /* 1: the memory hooks ask the TLB for every mapped address, as the firmware does for NT */

/* emulated instructions and traps of the fast path */
#define FA(o) (r59fast_area[(o) / 4])
static u32 fast_insns(void)
{
	static const u8 c[][2] = R59FAST_COUNTERS;
	u32 i, n = 0;
	for (i = 0; i < sizeof(c) / sizeof(c[0]); i++)
		n += FA(c[i][0]) + FA(c[i][0] + 4);
	return n;
}

static u32 emu_count(void)
{
	return st.count + fast_insns();
}

/* ---- output: SIO at once, printf after leave() (one line per call) ---- */
static char outbuf[64 * 1024];
static int outlen, outmark;

static void sio_puts(const char *s)
{
	for (; *s; s++) {
		int t = 200000;
		while ((*SIO_ISR & 0xf000) == 0x8000 && --t)
			;
		*SIO_TX = *s;
	}
}

static void out(const char *fmt, ...)
{
	char line[200];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(line, sizeof(line) - 2, fmt, ap);
	va_end(ap);
	strcat(line, "\n");
	sio_puts(line);
	if (outlen + (int)strlen(line) < (int)sizeof(outbuf) - 1) {
		strcpy(outbuf + outlen, line);
		outlen += strlen(line);
	}
}

static void flush_text(void)
{
	char *p = outbuf + outmark, *nl;
	while ((nl = strchr(p, '\n')) != 0) {
		printf("%.*s\n", (int)(nl - p), p);
		p = nl + 1;
	}
	outmark = outlen;
}

/* ---- kernel mode, own vectors ---- */
static u32 save_vec[0x280 / 4], save_kstatus, user_status;

static void enter(void)
{
	int i;
	u32 e = fast ? K0(t_vec_fast) : K0(t_vec_other), p = K0(t_panic_entry);
	ee_kmode_enter();
	save_kstatus = MFC0(12);
	MTC0(12, save_kstatus & ~(ST_IE | ST_EIE));
	for (i = 0; i < 0x280 / 4; i++)
		save_vec[i] = ((volatile u32 *)0x80000000)[i];
	flush_all();
	for (i = 0; i < 5; i++) {
		static const u32 off[5] = {0x000, 0x080, 0x100, 0x180, 0x200};
		volatile u32 *v = (volatile u32 *)(0xa0000000 + off[i]);
		u32 t = off[i] == 0x180 ? e : p;
		v[0] = 0x3c1a0000 | ((t + 0x8000) >> 16); /* lui k0, %hi(t) */
		v[1] = 0x275a0000 | (t & 0xffff);         /* addiu k0, k0, %lo(t) */
		v[2] = 0x03400008;                        /* jr k0 */
		v[3] = off[i] == 0x180 ? 0 : 0x341b0000 | off[i]; /* ori k1, zero, off (0x180: k1 is kept) */
	}
	flush_all();
	r59emu_frame0.st = &st;
	r59emu_frame0.fpu = &fpumem;
	r59emu_next = K0(t_next);
	r59emu_fn = r59emu_handle;
	FA(R59FAST_ST) = (u32)&st;
	FA(R59FAST_ARMED) = 0;
	FA(R59FAST_SAMPLE) = 1000000000; /* no trap goes to the full path for the PC table */
	t_ctl.armed = 0;
	t_ctl.user = 0;
}

/* another handler at 0x180 (after enter()) */
static void vec180(void (*f)(void))
{
	volatile u32 *v = (volatile u32 *)0xa0000180;
	v[0] = 0x3c1a0000 | ((K0(f) + 0x8000) >> 16);
	v[1] = 0x275a0000 | (K0(f) & 0xffff);
	v[3] = 0;
	flush_all();
}

static void leave(void)
{
	int i;
	flush_all();
	for (i = 0; i < 0x280 / 4; i++)
		((volatile u32 *)0xa0000000)[i] = save_vec[i];
	flush_all();
	MTC0(12, save_kstatus);
	MTC0(12, user_status);
}

/* unexpected exception, or the watchdog: restore, print, stop */
void c_panic(void)
{
	struct r59emu_frame *f = &r59emu_frame0;
	leave();
	flush_text();
	printf("R59EMU PANIC vec=%03x cause=%08x epc=%08x badv=%08x status=%08x ra=%08x sp=%08x\n", t_ctl.pvec,
	       t_ctl.pcause, t_ctl.pepc, t_ctl.pbadv, t_ctl.pstatus, t_ctl.pra, t_ctl.psp);
	printf("R59EMU PANIC frame: epc=%08x cause=%08x insn=%08x result=%u raise=%u badv=%08x count=%u watch=%u\n",
	       f->epc, f->cause, f->insn, f->result, f->raise_code, f->raise_badvaddr, emu_count(), watch);
	printf("R59EMU END (panic)\n");
	scr_printf("\n  PANIC vec=%03x cause=%08x epc=%08x\n", t_ctl.pvec, t_ctl.pcause, t_ctl.pepc);
	SleepThread();
	for (;;)
		;
}

/* ---- TLB window for the fault tests: WIN + 0x0000 page A, + 0x1000 page B read-only,
   + 0x2000 and + 0x3000 not valid, + 0x4000 and up no entry ---- */
#define WIN 0x40000000u
static u8 pages[0x2000] __attribute__((aligned(4096)));
static u32 win_save[2][4];

static u32 tlbprobe(u32 ehi)
{
	MTC0(10, ehi);
	__asm__ volatile("tlbp\n\tsync.p");
	return MFC0(0);
}

static void tlbread(u32 *t)
{
	__asm__ volatile("tlbr\n\tsync.p");
	t[0] = MFC0(2);
	t[1] = MFC0(3);
	t[2] = MFC0(5);
	t[3] = MFC0(10);
}

static void tlbset(u32 idx, const u32 *t)
{
	MTC0(0, idx);
	MTC0(2, t[0]);
	MTC0(3, t[1]);
	MTC0(5, t[2]);
	MTC0(10, t[3]);
	__asm__ volatile("tlbwi\n\tsync.p");
}

/* maps the window with TLB entries 46 and 47 (map = 1) or gives them back */
static void window(int map)
{
	u32 ehi = MFC0(10), pa = (u32)pages & 0x1fffffff, i;
	const u32 e[2][4] = {
	    {(pa >> 12) << 6 | 0x1f, ((pa + 0x1000) >> 12) << 6 | 0x1b, 0, WIN},
	    {(pa >> 12) << 6 | 0x1d, (pa >> 12) << 6 | 0x1d, 0, WIN + 0x2000},
	};
	for (i = 0; i < 2; i++) {
		if (map) {
			MTC0(0, 46 + i);
			tlbread(win_save[i]);
		}
		tlbset(46 + i, map ? e[i] : win_save[i]);
	}
	MTC0(10, ehi);
}

/* as nt_mem_check of the firmware (fw/nt.c): asks the TLB, never faults */
static int tlb_check(u32 va, int store)
{
	u32 ehi = MFC0(10), pm = MFC0(5), lo0 = MFC0(2), lo1 = MFC0(3), idx, t[4], half, lo;
	int r = 0;
	idx = tlbprobe((va & ~0x1fffu) | (ehi & 0xffu));
	if (idx & 0x80000000u)
		r = (store ? R59EMU_EXC_TLBS : R59EMU_EXC_TLBL) | R59EMU_HOOK_REFILL;
	else {
		tlbread(t);
		half = ((t[2] | 0x1fffu) + 1) >> 1;
		lo = (va & half) ? t[1] : t[0];
		if (!(lo & 2u))
			r = store ? R59EMU_EXC_TLBS : R59EMU_EXC_TLBL;
		else if (store && !(lo & 4u))
			r = R59EMU_EXC_MOD;
	}
	MTC0(10, ehi);
	MTC0(5, pm);
	MTC0(2, lo0);
	MTC0(3, lo1);
	return r;
}

/* ---- hooks for the core ---- */
static int ram(u32 va, unsigned size)
{
	return (va + size <= 0x02000000u) || (va >= 0x80000000u && va + size <= 0x82000000u);
}

#ifdef SELFTRAP
static int lookup(const u32 *a, const u32 *b, u32 va, u32 *w)
{
	for (; a < b; a += 2)
		if (a[0] == va) {
			*w = a[1];
			return 1;
		}
	return 0;
}
#endif

int r59emu_fetch(struct r59emu_frame *f, uint32_t va, uint32_t *w)
{
	u32 x;
	if (++watch > watch_limit)
		t_watchdog();
	if (hook_tlb && tlb_check(va, 0))
		return R59EMU_EXC_TLBL;
	if (!ram(va, 4) || (va & 3))
		return R59EMU_EXC_TLBL | R59EMU_HOOK_REFILL;
	x = *(volatile u32 *)va;
#ifdef SELFTRAP
	if (x == 0x0000000d && !lookup(vtab_start, vtab_end, va & 0x1fffffff, &x) &&
	    !lookup(htab_start, htab_end, va & 0x1fffffff, &x))
		x = 0x0000000d;
#endif
	*w = x;
	return 0;
}

/* addresses outside RAM and the window are reported as a refill */
int r59emu_load(struct r59emu_frame *f, uint32_t va, unsigned size, uint64_t *v)
{
	int r;
	if (((hook_tlb && va < 0x80000000u) || (va & 0xf0000000u) == WIN) && (r = tlb_check(va, 0)))
		return r;
	if (!ram(va, size) && (va & 0xf0000000u) != WIN)
		return R59EMU_EXC_TLBL | R59EMU_HOOK_REFILL;
	switch (size) {
	case 1: *v = *(volatile u8 *)va; break;
	case 2: *v = *(volatile u16 *)va; break;
	case 4: *v = *(volatile u32 *)va; break;
	default: *v = *(volatile u64 *)va; break;
	}
	return 0;
}

int r59emu_store(struct r59emu_frame *f, uint32_t va, unsigned size, uint64_t v)
{
	int r;
	if (((hook_tlb && va < 0x80000000u) || (va & 0xf0000000u) == WIN) && (r = tlb_check(va, 1)))
		return r;
	if (!ram(va, size) && (va & 0xf0000000u) != WIN)
		return R59EMU_EXC_TLBS | R59EMU_HOOK_REFILL;
	switch (size) {
	case 1: *(volatile u8 *)va = (u8)v; break;
	case 2: *(volatile u16 *)va = (u16)v; break;
	case 4: *(volatile u32 *)va = (u32)v; break;
	default: *(volatile u64 *)va = v; break;
	}
	return 0;
}

/* ---- groups ---- */
struct grp {
	const char *name;
	int pass, fail;
};
static struct grp groups[40];
static int ngroups;

static struct grp *grp(const char *name)
{
	int i;
	for (i = 0; i < ngroups; i++)
		if (!strcmp(groups[i].name, name))
			return &groups[i];
	groups[ngroups].name = name;
	return &groups[ngroups++];
}

static void check(struct grp *g, int ok, const char *fmt, ...)
{
	char line[180];
	va_list ap;
	if (ok) {
		g->pass++;
		return;
	}
	if (g->fail++ < 10) {
		va_start(ap, fmt);
		vsnprintf(line, sizeof(line), fmt, ap);
		va_end(ap);
		out("R59EMU %s FAIL %s", g->name, line);
	}
}

static void report(struct grp *g)
{
	out("R59EMU %s pass=%d fail=%d", g->name, g->pass, g->fail);
}

/* ---- generated vectors ---- */
static struct vio io __attribute__((aligned(16)));

static u64 sx(u32 v)
{
	return (u64)(s64)(s32)v;
}

static u64 resolve(const struct vec *v, u8 k, u64 val)
{
	switch (k) {
	case VK_MEM: return sx((u32)io.mem + (u32)val);
	case VK_TGT: return sx((u32)v->tgt);
	case VK_LINK: return sx((u32)v->br + 8);
	}
	return val;
}

static void run_vec(const struct vec *v, struct grp *g)
{
	int i, bad = 0;
	char why[96] = "";
	u32 count0, ft0, path, status = MFC0(12);
	u8 llexp;

	memset(&io, 0, sizeof(io));
	for (i = 1; i < 32; i++)
		io.gpr[i] = resolve(v, v->kin[i], v->gin[i]);
	io.hi = v->hi_in;
	io.lo = v->lo_in;
	memcpy(io.fpr, v->fin, sizeof(io.fpr));
	io.fcsr = v->fcsr_in;
	io.path = PATH_INIT;
	io.st_on = status;
	io.st_off = status & ~ST_CU1;
	memcpy(io.mem, v->mem_in, sizeof(io.mem));
	st.llbit = v->llbit_in;
	if (v->mem) {
		memcpy(fpumem.fpr, v->fin, sizeof(fpumem.fpr));
		fpumem.fcr31 = v->f31_in;
	} else
		st.fcr31 = v->f31_in;
	r59emu_frame0.result = VR_NOTRAP;
	r59emu_frame0.raise_code = 0;
	count0 = emu_count();
	ft0 = FA(R59FAST_TRAPS);
	t_ctl.ntrap = 0;
	t_ctl.cause = 0;
	t_ctl.armed = 1;
	v->fn(&io);
	t_ctl.armed = 0;

	if (FA(R59FAST_TRAPS) != ft0 && r59emu_frame0.result == VR_NOTRAP)
		r59emu_frame0.result = R59EMU_HANDLED; /* done by the fast path */

#define BAD(...) do { if (!bad++) snprintf(why, sizeof(why), __VA_ARGS__); } while (0)
	if (r59emu_frame0.result != v->result)
		BAD("result %x exp %x (ntrap %u cause %08x)", r59emu_frame0.result, v->result, t_ctl.ntrap, t_ctl.cause);
	for (i = 1; i < 32; i++) {
		u64 e;
		if (i == 26 || i == 27 || i == 29)
			continue;
		if (v->kout[i] == VK_EITHER) {
			if (io.gpr[i] != v->gout[i] && io.gpr[i] != sx((u32)v->br + 8))
				BAD("$%d %08x%08x", i, (u32)(io.gpr[i] >> 32), (u32)io.gpr[i]);
			continue;
		}
		e = resolve(v, v->kout[i], v->gout[i]);
		if (io.gpr[i] != e)
			BAD("$%d %08x%08x exp %08x%08x", i, (u32)(io.gpr[i] >> 32), (u32)io.gpr[i], (u32)(e >> 32), (u32)e);
	}
	{
		u64 lo = resolve(v, v->lokind, v->lo_out);
		if (io.hi != v->hi_out || io.lo != lo)
			BAD("hi/lo %08x%08x/%08x%08x exp %08x%08x/%08x%08x", (u32)(io.hi >> 32), (u32)io.hi, (u32)(io.lo >> 32),
			    (u32)io.lo, (u32)(v->hi_out >> 32), (u32)v->hi_out, (u32)(lo >> 32), (u32)lo);
	}
	for (i = 0; i < 32; i++) {
		u32 got = v->mem ? fpumem.fpr[i] : io.fpr[i];
		if (got != v->fout[i])
			BAD("$f%d %08x exp %08x", i, got, v->fout[i]);
		if (v->mem && io.fpr[i] != v->fin[i])
			BAD("hw $f%d %08x changed (mem mode)", i, io.fpr[i]);
	}
	if (!v->mem && ((io.fcsr >> 23) & 1) != v->c_out)
		BAD("C %u exp %u (hw fcsr %08x)", (io.fcsr >> 23) & 1, v->c_out, io.fcsr);
	if ((io.fcsr & 0x78) != v->hwfl_out)
		BAD("hw flags %02x exp %02x", io.fcsr & 0x78, v->hwfl_out);
	if ((v->mem ? fpumem.fcr31 : st.fcr31) != v->f31_out)
		BAD("fcr31 %08x exp %08x", v->mem ? fpumem.fcr31 : st.fcr31, v->f31_out);
	for (i = 0; i < 4; i++)
		if (io.mem[i] != v->mem_out[i])
			BAD("mem[%d] %08x%08x exp %08x%08x", i, (u32)(io.mem[i] >> 32), (u32)io.mem[i],
			    (u32)(v->mem_out[i] >> 32), (u32)v->mem_out[i]);
	path = v->path == VP_NONE ? PATH_INIT : v->path == VP_FALL ? 0 : (u32)&io;
	if (io.path != path)
		BAD("path %x exp %x", io.path, path);
	if (t_ctl.ntrap != v->ntrap)
		BAD("ntrap %u exp %u (cause %08x)", t_ctl.ntrap, v->ntrap, t_ctl.cause);
	if (emu_count() - count0 != v->count)
		BAD("count %u exp %u", emu_count() - count0, v->count);
	llexp = (v->result == R59EMU_RAISE || v->result == R59EMU_NOTMINE) ? 0 : v->llbit_out;
	if (st.llbit != llexp)
		BAD("llbit %u exp %u", st.llbit, llexp);
	if (v->result == R59EMU_RAISE) {
		u32 eb = (u32)resolve(v, v->rbkind, v->rbadv);
		if (r59emu_frame0.raise_code != v->rcode || r59emu_frame0.raise_flags != v->rflags ||
		    (v->rcode >= 1 && v->rcode <= 5 && r59emu_frame0.raise_badvaddr != eb))
			BAD("raise %u/%x/%08x exp %u/%x/%08x", r59emu_frame0.raise_code, r59emu_frame0.raise_flags,
			    r59emu_frame0.raise_badvaddr, v->rcode, v->rflags, eb);
	}
	check(g, !bad, "%s: %s%s", v->name, why, bad > 1 ? " (+more)" : "");
}

static void run_group(const char *name)
{
	char gn[16];
	struct grp *g;
	int i;
	static char names[16][16];
	static int nn;
	snprintf(gn, sizeof(gn), fast ? "fast-%s" : "%s", name);
	g = grp(strcpy(names[nn++], gn));
	enter();
	for (i = 0; i < NVEC; i++)
		if (!strcmp(vecs[i].group, name))
			run_vec(&vecs[i], g);
	report(g);
	leave();
}

/* ---- hand-written groups ---- */
static void arm(void)
{
	t_ctl.ntrap = 0;
	t_ctl.armed = 1;
}

static u32 cell[4] __attribute__((aligned(16)));
static u64 cell64 __attribute__((aligned(16)));

static void g_retry(void)
{
	struct grp *g = grp(fast ? "fast-retry" : "retry");
	u32 c0, r, i;
	u64 r64;
	int k;
	enter();
	arm();
	/* the retry loops below never end if ll/sc do not trap: check that first */
	cell[0] = 1;
	c0 = emu_count();
	r = at_swap(cell, 2);
	if (emu_count() - c0 != 2 || r != 1 || cell[0] != 2) {
		check(g, 0, "ll/sc do not trap (emulations %u, r=%u, mem=%u): retry group skipped", emu_count() - c0, r, cell[0]);
		t_ctl.armed = 0;
		report(g);
		leave();
		return;
	}
	for (i = 0; i < 100; i++) {
		cell[0] = 5 + i;
		c0 = emu_count();
		r = at_swap(cell, 1000 + i);
		check(g, r == 5 + i && cell[0] == 1000 + i && emu_count() - c0 == 2, "at_swap r=%u mem=%u emu=%u",
		      r, cell[0], emu_count() - c0);
	}
	{
		static const s32 from[] = {-1, 0, -5, 0x7fffffff, 41};
		for (k = 0; k < 5; k++) {
			u32 nv = (u32)from[k] + 1;
			cell[0] = (u32)from[k];
			c0 = emu_count();
			r = at_inc(cell);
			check(g, r == nv && cell[0] == nv && emu_count() - c0 == 2, "at_inc %d: r=%d mem=%d", from[k], (int)r,
			      (int)cell[0]);
		}
	}
	cell[0] = 0;
	c0 = emu_count();
	for (i = 0; i < 1000; i++)
		at_count(cell);
	check(g, cell[0] == 1000 && emu_count() - c0 == 2000, "at_count x1000: mem=%u emu=%u", cell[0], emu_count() - c0);
	cell64 = 0xffffffffull;
	r64 = at_add64(&cell64, 1);
	check(g, r64 == cell64 && cell64 == 0x100000000ull, "at_add64 +1: %08x%08x", (u32)(cell64 >> 32), (u32)cell64);
	r64 = at_add64(&cell64, -2);
	check(g, r64 == cell64 && cell64 == 0xfffffffeull, "at_add64 -2: %08x%08x", (u32)(cell64 >> 32), (u32)cell64);
	cell64 = 0x7fffffffffffffffull;
	r64 = at_add64(&cell64, 1);
	check(g, r64 == cell64 && cell64 == 0x8000000000000000ull, "at_add64 carry: %08x%08x", (u32)(cell64 >> 32), (u32)cell64);
	cell[0] = 7;
	c0 = emu_count();
	t_ctl.ntrap = 0;
	r = at_swap_trap(cell, 3);
	check(g, r == 7 && cell[0] == 3 && emu_count() - c0 == 4 && t_ctl.ntrap == 1,
	      "teq between ll and sc: r=%u mem=%u emu=%u (exp 4: sc fails once) traps=%u", r, cell[0], emu_count() - c0,
	      t_ctl.ntrap);
	t_ctl.armed = 0;
	report(g);
	leave();
}

static void g_ctx(void)
{
	struct grp *g = grp(fast ? "fast-ctx" : "ctx");
	static u32 a[32], b[32], z[32], got[32];
	static u64 buf[16] __attribute__((aligned(16))), src[16] __attribute__((aligned(16)));
	int i;
	u32 c0;
	for (i = 0; i < 32; i++) {
		a[i] = 0xa0000000u + (u32)i * 0x01010101u;
		b[i] = 0x0b000000u + (u32)i * 0x00010203u;
		z[i] = 0;
	}
	for (i = 0; i < 16; i++)
		src[i] = (u64)b[2 * i + 1] << 32 | b[2 * i];
	enter();
	arm();
	fpr_put(a);
	memset(buf, 0, sizeof(buf));
	c0 = emu_count();
	ctx_save(buf);
	for (i = 0; i < 16; i++)
		check(g, buf[i] == ((u64)a[2 * i + 1] << 32 | a[2 * i]), "sdc1 $f%d: %08x%08x", 2 * i, (u32)(buf[i] >> 32),
		      (u32)buf[i]);
	fpr_put(z);
	ctx_load(src);
	fpr_get(got);
	for (i = 0; i < 32; i++)
		check(g, got[i] == b[i], "ldc1 -> $f%d: %08x exp %08x", i, got[i], b[i]);
	check(g, emu_count() - c0 == 32 && t_ctl.ntrap == 0, "32 emulations: %u, traps %u", emu_count() - c0, t_ctl.ntrap);
	t_ctl.armed = 0;
	report(g);
	leave();
}

static void g_bc1(void)
{
	struct grp *g = grp(fast ? "fast-bc1native" : "bc1native");
	static const u32 eq[4] = {0, 0x3ff00000, 0, 0x3ff00000}, ne[4] = {0, 0x3ff00000, 0, 0x40000000};
	enter();
	arm();
	check(g, bc1_ceq(eq) == 1, "c.eq.d 1,1 then bc1t: not taken");
	check(g, bc1_ceq(ne) == 0, "c.eq.d 1,2 then bc1t: taken");
	check(g, bc1_clt(ne) == 0, "c.lt.d 1,2 then bc1f: taken");
	check(g, bc1_clt(eq) == 1, "c.lt.d 1,1 then bc1f: not taken");
	t_ctl.armed = 0;
	report(g);
	leave();
}

static void g_upper(void)
{
	struct grp *g = grp(fast ? "fast-upper128" : "upper128");
	static u64 b[10] __attribute__((aligned(16)));
	b[0] = 0x1111111111111111ull;
	b[1] = 0xaaaaaaaabbbbbbbbull;
	b[2] = 0x2222222222222222ull;
	b[3] = 0xccccccccddddddddull;
	b[8] = 0x0000000080000001ull;
	enter();
	arm();
	up_ll(b);
	t_ctl.armed = 0;
	check(g, b[4] == 0xffffffff80000001ull, "ll $8 low 64: %08x%08x", (u32)(b[4] >> 32), (u32)b[4]);
	check(g, b[5] == 0xaaaaaaaabbbbbbbbull, "ll $8 bits 127..64 kept: %08x%08x", (u32)(b[5] >> 32), (u32)b[5]);
	check(g, b[6] == b[2] && b[7] == b[3], "$9 all 128 bits kept");
	report(g);
	leave();
}

static void g_info(void)
{
	static u32 m[4] __attribute__((aligned(16)));
	u32 ra, nt;
	enter();
	arm();
	ra = link_probe(m);
	nt = t_ctl.ntrap;
	t_ctl.armed = 0;
	out("R59EMU info jal with a faulting emulated slot: ra=%08x (%s), traps=%u", ra,
	    ra == m[2] + 8 ? "link written before the slot trap" : ra == 0x77770000 ? "old value" : "other", nt);
	leave();
}

/* ---- fast path against full path: random code, same start state, all results compared ---- */
static u32 rs_ = 12345;
static u32 rnd(void)
{
	rs_ ^= rs_ << 13;
	rs_ ^= rs_ >> 17;
	rs_ ^= rs_ << 5;
	return rs_;
}

static u32 rreg(void) /* not k0, k1, sp */
{
	u32 r;
	do
		r = rnd() & 31;
	while (r == 26 || r == 27 || r == 29);
	return r;
}


#define FUZZ_CASES 1500
struct result {
	struct vio io;
	u32 mem[3][16];
	u32 sum, llbit, ntrap, epcsum, count, fcr31;
};
static struct vio start __attribute__((aligned(16)));
static struct result res[2];
static u32 start_mem[3][16], start_ll, start_f31;
static u32 *const spot[3] = {(u32 *)pages, (u32 *)(pages + 0xfc0), (u32 *)(pages + 0x1000)};

static void fuzz_run(struct result *r, int user)
{
	int i;
	io = start;
	for (i = 0; i < 0x2000 / 4; i++)
		((u32 *)K0(pages))[i] = WIN + ((i * 1103515245u + 12345u) >> 16 & 0x5fff);
	for (i = 0; i < 3; i++)
		memcpy((void *)K0(spot[i]), start_mem[i], 64);
	st.llbit = start_ll;
	st.fcr31 = start_f31;
	r59emu_frame0.result = VR_NOTRAP;
	r59emu_frame0.raise_code = r59emu_frame0.raise_badvaddr = r59emu_frame0.raise_flags = 0;
	r->count = emu_count();
	t_ctl.ntrap = t_ctl.epcsum = 0;
	t_ctl.armed = 1;
	if (user)
		t_user(fuzz_fn, &io);
	else
		fuzz_fn(&io);
	t_ctl.armed = 0;
	r->io = io;
	for (i = 0; i < 3; i++)
		memcpy(r->mem[i], (void *)K0(spot[i]), 64);
	for (i = r->sum = 0; i < 0x2000 / 4; i++)
		r->sum = r->sum * 31 + ((u32 *)K0(pages))[i];
	r->llbit = st.llbit;
	r->ntrap = t_ctl.ntrap;
	r->epcsum = t_ctl.epcsum;
	r->count = emu_count() - r->count;
	r->fcr31 = st.fcr31;
}

/* one LDC1/SDC1/LL/SC/LLD/SCD word with a base out of b[] */
static u32 memop(const u32 *b, int nb)
{
	static const u8 ops[10] = {0x35, 0x35, 0x3d, 0x3d, 0x35, 0x3d, 0x30, 0x38, 0x34, 0x3c};
	u32 op = ops[rnd() % 10], rt = op & 1 ? rnd() & 31 : rreg(), off = (rnd() % 8) * 8;
	if ((rnd() & 31) == 0)
		off += rnd() & 7;
	return op << 26 | b[rnd() % nb] << 21 | rt << 16 | off;
}

static u32 jr_reg, jr_to; /* register for a JR and the index of its target; 0: none */

static u32 fuzz_gen(u32 *w, const u32 *b, int nb)
{
	u32 n = 0, i, k = rnd() % 5;
	if (k == 0) { /* memcpy, FP context: runs with one or two base registers */
		u32 b0 = b[rnd() % nb], b1 = b[rnd() % nb], len = 1 + rnd() % 18, o = (rnd() & 1) * 8;
		for (i = 0; i < len; i++)
			w[n++] = (i & 8 ? 0x3du : 0x35u) << 26 | (i & 8 ? b1 : b0) << 21 | ((i & 7) * 2) << 16 | ((i & 7) * 8 + o);
	} else if (k == 1) { /* interlocked add in its forms, one field changed at times */
		for (i = 0; i < 3; i++) {
			u32 bb = b[rnd() % nb], x = rreg(), y_ = rnd() & 1 ? x : rreg(), t = rreg(), off = (rnd() & 7) * 4, m = n;
			w[n++] = 0xc0000000u | bb << 21 | x << 16 | off;
			w[n++] = 0x24000000u | x << 21 | y_ << 16 | (rnd() & 0xffff);
			if (rnd() & 1)
				w[n++] = y_ << 21 | t << 11 | 0x25;
			else
				t = y_;
			w[n++] = 0xe0000000u | bb << 21 | t << 16 | off;
			if ((rnd() & 3) == 0)
				w[m + rnd() % (n - m)] ^= 1u << (rnd() % 26);
			if ((w[n - 1] >> 26) != 0x38 || (rnd() & 3) == 0)
				w[n++] = memop(b, nb);
		}
	} else if (k == 2) { /* a branch with its slot, some code, the target */
		static const u8 br[4] = {4, 5, 0x14, 0x15};
		u32 skip = rnd() % 4, r = rreg();
		if (rnd() & 1)
			w[n++] = (u32)br[rnd() & 3] << 26 | r << 21 | (rnd() & 1 ? r : rreg()) << 16 | (skip + 1);
		else if (rnd() & 1)
			w[n++] = (2 | (rnd() & 1)) << 26 | ((((u32)fuzz_code >> 2) + skip + 2) & 0x3ffffff); /* J, JAL */
		else {
			do {
				jr_reg = rreg();
				for (i = 0; i < (u32)nb && b[i] != jr_reg; i++)
					;
			} while (!jr_reg || i < (u32)nb);
			jr_to = skip + 2;
			w[n++] = jr_reg << 21 | 8;
		}
		do
			w[n] = memop(b, nb);
		while ((rnd() & 7) && !(w[n] >> 26 & 1));
		n++;
		for (i = 0; i < skip; i++)
			w[n++] = memop(b, nb);
		for (i = 0; i < 10; i++)
			w[n++] = 0xd4000000u | (rnd() & 1) << 29 | b[i / 8 % nb] << 21 | (rnd() & 31) << 16 | (rnd() & 7) * 8;
	} else
		for (i = 0; i < 12; i++)
			w[n++] = (rnd() & 3) == 0 ? 0x44200000u | (rnd() & 1) << 23 | rreg() << 16 | (rnd() & 31) << 11 : (rnd() & 7) ? memop(b, nb) : 0x24000000u | rreg() << 21 | rreg() << 16 | (rnd() & 0xff);
	return n;
}

/* Is the code safe to run? Only the opcodes of the generator, base registers of the pool, no k0/k1/sp as a
   target. All registers and memory words start as addresses in or near the window, so that a changed base
   register is safe too; taint: registers with the 0/1 of an SC, or the kseg0 address (kbase: base only). */
static int fuzz_ok(const u32 *w, u32 n, const u32 *b, int nb, u32 kbase)
{
	u32 i, op, rs, rt, taint = jr_reg ? 1u << jr_reg : 0;
	int j;
	for (i = 0; i < n; i++) {
		op = w[i] >> 26;
		rs = (w[i] >> 21) & 31;
		rt = (w[i] >> 16) & 31;
		if (op == 0x35 || op == 0x3d || op == 0x30 || op == 0x34 || op == 0x38 || op == 0x3c) {
			for (j = 0; j < nb && b[j] != rs; j++)
				;
			if (j == nb || (taint >> rs & 1))
				return 0;
			if ((op & 0x3b) == 0x38) {
				if ((taint | kbase) >> rt & 1)
					return 0;
				taint |= 1u << rt;
			}
		} else if (op == 4 || op == 5 || op == 0x14 || op == 0x15) {
			if (i + 1 + (w[i] & 0xffff) >= n)
				return 0;
			continue;
		} else if (op == 2 || op == 3 || (op == 0 && (w[i] & 0x3f) == 8)) {
			taint |= 1u << 31; /* the code address of a JAL */
			continue;
		} else if (op == 0x11) {
			if (rt == 26 || rt == 27 || rt == 29 || ((taint | kbase) >> rt & 1))
				return 0;
			continue;
		} else if (op == 0) {
			if ((w[i] & 0x3f) != 0x25 || (w[i] & 0x7c0))
				return 0;
			if (rs == 26 || rs == 27 || rt == 26 || rt == 27 || ((taint | kbase) & (1u << rs | 1u << rt)))
				return 0;
			rt = (w[i] >> 11) & 31;
		} else if (op != 9 || ((taint | kbase) >> rs & 1))
			return 0;
		if (rs == 26 || rs == 27)
			return 0;
		if (op < 0x30 && !rs)
			taint |= 1u << rt; /* a value that is not an address of the window */
		if (!(op & 1 && op > 0x30) && (rt == 26 || rt == 27 || rt == 29))
			return 0;
	}
	return 1;
}

/* TRUNC.W.S and compares on special values, with moves of the condition bit to a GPR */
static u32 fuzz_fp(u32 *w)
{
	static const u32 sp[24] = {0, 0x80000000, 1, 0x807fffff, 0x3f7fffff, 0x3f800000, 0xbf800000, 0x3fffffff, 0x4b000001,
				   0x4b7fffff, 0x4b800000, 0x4effffff, 0x4f000000, 0xceffffff, 0xcf000000, 0x4f7fffff, 0x7f7fffff,
				   0x7f800000, 0xff800000, 0x7f800001, 0x7fc00000, 0xffbfffff, 0x40490fdb, 0xc2f6e979};
	static const u8 fn[10] = {0x0d, 0x0d, 0x0d, 0x3c, 0x3e, 0x3c, 0x3e, 0x3d, 0x0c, 0x38};
	u32 i, n = 0;
	for (i = 0; i < 32; i++) {
		u32 r = rnd() % 40;
		start.fpr[i] = r < 24 ? sp[r] : r < 32 ? rnd() : (rnd() & 0x80ffffff) | (0x3d + rnd() % 19) << 24;
	}
	start_f31 = (rnd() & 3) ? rnd() & 3 : rnd() & 0x0183ffff;
	for (i = 0; i < 12; i++) {
		u32 f = fn[rnd() % 10], ft = f < 16 ? 0 : rnd() & 31, fd = f < 16 ? rnd() & 31 : 0;
		if ((rnd() & 31) == 0)
			ft = rnd() & 31;
		if ((rnd() & 3) == 0) /* in the delay slot of BC1x, B or BNE */
			w[n++] = (rnd() & 3) ? 0x45000002u | (rnd() & 3) << 16 : 0x10000002u | (rnd() & 1) << 26;
		w[n++] = 0x46000000u | ft << 16 | (rnd() & 31) << 11 | fd << 6 | f;
		if (f >= 0x30)
			w[n++] = 0x4440f800u | rreg() << 16; /* cfc1 */
	}
	return n;
}

static void g_fuzz(int user, u32 cases)
{
	struct grp *g = grp(user ? "fuzz-user" : "fuzz-kernel");
	u32 c, i, j, n = 0, w[FUZZ_WORDS], b[4], ftr = 0, fi = 0, tr = 0, flt = 0;
	volatile u32 *code = (volatile u32 *)((u32)fuzz_code | 0xa0000000);
	fast = 1;
	enter();
	st.opts = R59EMU_OPT_USER64; /* as for NT; the fast path assumes it */
	window(1);
	for (c = 0; c < cases; c++) {
		u32 kbase;
		memset(&start, 0, sizeof(start));
		start.hi = (u64)rnd() << 32 | rnd();
		start.lo = (u64)rnd() << 32 | rnd();
		for (i = 0; i < 32; i++) {
			start.gpr[i] = WIN + (rnd() & 0x5fff);
			start.fpr[i] = WIN + (rnd() & 0x5fff);
		}
		start.fcsr = 0;
		start.st_on = start.st_off = MFC0(12);
		for (i = 0; i < 3 * 16; i++)
			start_mem[i / 16][i % 16] = WIN + (rnd() & 0x5fff);
		start_ll = rnd() & 1;
		start_f31 = 0;
		do {
			kbase = 0;
			jr_reg = 0;
			for (i = 0; i < 4; i++) {
				static const u32 a[12] = {WIN, WIN + 8, WIN + 0xfe0, WIN + 0xfd0, WIN + 0x1000, WIN + 0x2000, WIN + 0x5000,
							  0, 0x84000000u, 0xc0100000u, WIN + 4, WIN + 0xfec};
				u32 k = rnd() % 24;
				do {
					b[i] = rreg();
					for (j = 0; j < i && b[j] != b[i]; j++)
						;
				} while (!b[i] || j < i);
				k = k < 12 ? k : k & 3;
				if (k == 7)
					kbase |= 1u << b[i];
				start.gpr[b[i]] = sx(k == 7 ? K0(pages) : a[k]);
			}
			n = fuzz_gen(w, b, 1 + rnd() % 4);
			if (c % 5 == 4) {
				jr_reg = 0;
				n = fuzz_fp(w);
				break;
			}
		} while (n > FUZZ_WORDS - 1 || !fuzz_ok(w, n, b, 4, kbase));
		if (jr_reg)
			start.gpr[jr_reg] = sx((u32)&fuzz_code[jr_to]);
		flush_all();
		for (i = 0; i < FUZZ_WORDS; i++)
			code[i] = i < n ? w[i] : 0;
		for (i = 0; i < 2; i++) {
			u32 t0 = FA(R59FAST_TRAPS), n0 = fast_insns(), f0 = FA(R59FAST_FAULTS);
			vec180(i ? t_vec_fast : t_vec_other); /* and flush_all */
			fuzz_run(&res[i], user);
			ftr += FA(R59FAST_TRAPS) - t0;
			fi += fast_insns() - n0;
			flt += FA(R59FAST_FAULTS) - f0;
		}
		tr += res[0].count;
#ifdef FUZZ_PROGRESS
		if (c % 100 == 0)
			out("R59EMU case %u", c);
#endif
		/* k0, k1, sp of the vio are not results */
		for (i = 0; i < 2; i++) {
			res[i].io.gpr[0] = res[i].io.gpr[26] = res[i].io.gpr[27] = res[i].io.gpr[29] = 0;
			memset(res[i].io.save, 0, sizeof(res[i].io.save));
		}
		if (memcmp(&res[0], &res[1], sizeof(res[0]))) {
			const u32 *r0 = (const u32 *)&res[0], *r1 = (const u32 *)&res[1];
			for (i = 0; r0[i] == r1[i]; i++)
				;
			check(g, 0, "case %u word %x: full %08x fast %08x; traps %u/%u emu %u/%u code %08x %08x %08x %08x", c, i * 4,
			      r0[i], r1[i], res[0].ntrap, res[1].ntrap, res[0].count, res[1].count, w[0], w[1], w[2], w[3]);
		} else
			check(g, 1, "");
		watch = 0;
	}
	window(0);
	st.opts = 0;
	leave();
	fast = 0;
	report(g);
	out("R59EMU %s: %u emulated; fast path: %u instructions in %u traps, %u faults given to the full path", g->name, tr,
	    fi, ftr, flt);
	check(g, ftr > cases && flt > cases / 20 && fi * 2 > tr, "fast path not used enough");
}

/* ---- time ---- */
static u32 tbuf[2][16] __attribute__((aligned(64)));

static void g_time(void)
{
	static const char *const ops[] = {"ldc1", "ll", "ll+addiu+or+sc", "64-byte copy (16 ldc1/sdc1)", "trunc.w.s", "dmtc1", "add.d", "64-byte fill (8 sdc1, 1 in a slot)", "c.lt.s"};
	static const char *const how[] = {"trap+eret only", "+ save/restore", "+ C, simple hooks", "+ TLB hooks", "+ statistics",
					  "fast path"};
	static u32 t[6][9];
	u32 tb, n = 2000, h, i;
	watch_limit = 1000000;
	watch = 0;
	enter();
	arm();
	tb = time_loop((int)n);
	for (h = 0; h < 6; h++) {
		/* 0: no handler; 1: only the stub; 2..4: the full path; 5: fast path, hooks and statistics on */
		vec180(h == 0 ? t_vec_null : h == 5 ? t_vec_fast : t_vec_other);
		r59emu_fn = h == 1 ? t_skip : r59emu_handle;
		hook_tlb = h >= 3;
		st.stats = h >= 4 ? &stats : 0;
		for (i = 0; i < 2; i++) { /* the second pass counts */
			t[h][0] = time_ldc1(tbuf, (int)n);
			t[h][1] = time_ll(tbuf, (int)n);
			t[h][2] = time_inc(tbuf, (int)n);
			t[h][3] = time_copy(tbuf[0], tbuf[1], (int)n);
			t[h][4] = time_trunc(tbuf, (int)n);
			t[h][5] = time_dmtc1(tbuf, (int)n);
			t[h][6] = time_addd((int)n);
			t[h][7] = time_fill(tbuf, (int)n);
			t[h][8] = time_clt(tbuf, (int)n);
		}
	}
	t_ctl.armed = 0;
	hook_tlb = 0;
	st.stats = 0;
	leave();
	out("R59EMU time: Count cycles per loop round, minus the empty loop (%u); avg of %u", tb / n, n);
	for (i = 0; i < 9; i++)
		for (h = i == 7 ? 2 : 0; h < 6; h++) /* the first two cannot do a delay slot */
			out("R59EMU time %-34s %-18s %d", ops[i], how[h], ((int)t[h][i] - (int)tb) / (int)n);
	watch_limit = 100000;
	/* for a photo of the TV */
	scr_printf("\n cycles per round    trap  +regs     +C   +TLB  +stat   fast\n");
	for (i = 0; i < 9; i++) {
		scr_printf(" %-16.16s ", ops[i]);
		for (h = 0; h < 6; h++)
			scr_printf("%6d ", ((int)t[h][i] - (int)tb) / (int)n);
		scr_printf("\n");
	}
}

int main(void)
{
	static const char *vg[] = {"llsc", "muldiv", "fpu", "fpu-s", "ldst", "ds", "raise", "memfp"};
	unsigned i;
	int fails = 0;
	user_status = MFC0(12);
	init_scr();
	scr_setCursor(0);
	scr_printf("\n\n     r59emu test, %s\n", MODE);
	out("R59EMU BEGIN %s, %d vectors", MODE, NVEC);
	flush_text();
	/* all groups two times: full path only (r59stub.S), then with the fast path (r59fast.S) */
#ifdef SELFTRAP
#define PASSES 1
#else
#define PASSES 2
#endif
	for (fast = 0; fast < PASSES; fast++) {
		u32 t0 = FA(R59FAST_TRAPS);
		for (i = 0; i < sizeof(vg) / sizeof(vg[0]); i++) {
			scr_printf("     %s%s...", fast ? "fast-" : "", vg[i]);
			watch = 0;
			run_group(vg[i]);
			scr_printf(" done\n");
			flush_text();
		}
		watch = 0;
		g_retry();
		flush_text();
		watch = 0;
		g_ctx();
		flush_text();
		g_bc1();
		flush_text();
		g_upper();
		flush_text();
		g_info();
		flush_text();
		out("R59EMU %s: %u traps by the fast path", fast ? "second pass" : "first pass", FA(R59FAST_TRAPS) - t0);
	}
	fast = 0;
	scr_printf("     fuzz (about 1 minute)...");
#ifndef SELFTRAP
	watch = 0;
	g_fuzz(0, FUZZ_CASES);
	flush_text();
	g_fuzz(1, FUZZ_CASES);
	flush_text();
#endif
	init_scr();
	scr_setCursor(0);
	scr_printf("\n r59emu test, %s\n", MODE);
	for (i = 0; i < (unsigned)ngroups; i++) {
		scr_printf(" %-15s pass=%4d fail=%d%s", groups[i].name, groups[i].pass, groups[i].fail, i % 2 ? "\n" : "     ");
		fails += groups[i].fail;
	}
	if (ngroups & 1)
		scr_printf("\n");
	g_time();
	flush_text();
	out("R59EMU END %s", fails ? "FAIL" : "PASS");
	flush_text();
	scr_printf("\n R59EMU END %s\n", fails ? "FAIL" : "PASS");
	SleepThread();
	return 0;
}
