/* cp0probe: measures R5900 exception, TLB, FPU and CACHE behaviour. */
#include <kernel.h>
#include <sifrpc.h>
#include <loadfile.h>
#include <libpad.h>
#include <debug.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "probe.h"

#ifndef CASE_MASK
#define CASE_MASK 0x7ffe
#endif
#ifndef CACHE_SKIP
#define CACHE_SKIP 0 /* bit n set: do not run CACHE op n */
#endif
#ifndef PAGE_SECS
#define PAGE_SECS 15
#endif

struct exc_ctl exc_ctl __attribute__((aligned(64)));
u32 st_res[32] __attribute__((aligned(16)));
_Static_assert(__builtin_offsetof(struct exc_ctl, hits) == CTL_HITS, "CTL_HITS");
_Static_assert(__builtin_offsetof(struct exc_ctl, log) == CTL_LOG, "CTL_LOG");
_Static_assert(__builtin_offsetof(struct exc_ctl, fixed) == CTL_FIXED, "CTL_FIXED");

#define MFC0(r) ({ u32 _v; __asm__ volatile("mfc0 %0, $" #r : "=r"(_v)); _v; })
#define MTC0(r, v) __asm__ volatile("mtc0 %0, $" #r "\n\tsync.p" ::"r"((u32)(v)))

#define ST_IE   0x00000001
#define ST_EXL  0x00000002
#define ST_EIE  0x00010000
#define ST_CU0  0x10000000
#define ST_CU1  0x20000000
#define ST_IM2  0x00000400
#define ST_IM7  0x00008000

#define INTC_STAT ((volatile u32 *)0x1000f000)
#define INTC_MASK ((volatile u32 *)0x1000f010)
#define SIO_ISR   ((volatile u32 *)0x1000f130)
#define SIO_TX    ((volatile u8 *)0x1000f180)

#define VA_A 0x40000000u /* test pair P0/P1 */
#define VA_B 0x40010000u /* test pair P2/P3 */
#define VA_K2 0xc0000000u
#define VA_R 0x40200000u /* TLBWR target */
#define PTEBASE 0xff800000u

/* asm */
extern void flush_all(void);
extern void flush_all_nosync(void);
extern void tlb_read(int idx, u32 *e);
extern void tlb_write(int idx, const u32 *e);
extern u32 tlb_writerandom(const u32 *e);
extern u32 tlb_probe(u32 hi);
extern void random_samples(u32 *out, int n);
extern void exc_entry(void);
extern u32 s_lw(u32 a), s_jalr(u32 a), s_lw_ds(u32 a), s_lw_exl(u32 a), s_lw_asid(u32 a, u32 asid);
extern void s_sw(u32 a, u32 v), s_sw_ds(u32 a, u32 v), s_sw_exl(u32 a, u32 v);
extern char s_lw_i[], s_sw_i[], s_lw_ds_br[], s_sw_ds_br[];
typedef void (*istub_t)(u32 mem, u32 x, u32 y);
extern void s_ll(u32, u32, u32), s_sc(u32, u32, u32), s_lld(u32, u32, u32), s_scd(u32, u32, u32);
extern void s_dmult(u32, u32, u32), s_dmultu(u32, u32, u32), s_ddiv(u32, u32, u32), s_ddivu(u32, u32, u32);
extern void s_syscall(u32, u32, u32), s_break(u32, u32, u32), s_add_ov(u32, u32, u32), s_teq(u32, u32, u32);
extern void s_adds_nocu(u32, u32, u32), s_addd_nocu(u32, u32, u32);
extern char s_ll_i[], s_sc_i[], s_lld_i[], s_scd_i[], s_dmult_i[], s_dmultu_i[], s_ddiv_i[], s_ddivu_i[];
extern char s_syscall_i[], s_break_i[], s_add_ov_i[], s_teq_i[], s_adds_nocu_i[], s_addd_nocu_i[];
extern void s_f_addd(u32), s_f_ldc1(u32), s_f_sdc1(u32), s_f_dmtc1(u32), s_f_dmfc1(u32);
extern void s_f_cvtds(u32), s_f_ceqd(u32), s_f_truncws(u32), s_f_sqrtd(u32), s_f_adds(u32);
extern char s_f_addd_i[], s_f_ldc1_i[], s_f_sdc1_i[], s_f_dmtc1_i[], s_f_dmfc1_i[];
extern char s_f_cvtds_i[], s_f_ceqd_i[], s_f_truncws_i[], s_f_sqrtd_i[], s_f_adds_i[];
extern u32 s_f2_div(u32, u32, u32 *), s_f2_mul(u32, u32, u32 *), s_f2_add(u32, u32, u32 *);
extern u32 s_lw_unal(u32), s_user_kload(void);
extern void s_sw_unal(u32, u32);
extern char s_lw_unal_i[], s_sw_unal_i[], s_user_kload_i[];
extern void (*cache_stubs[32])(u32);
extern char *cache_stubs_i[32];
extern u32 s_mfc0_7(void), s_mfc0_17(void), s_mfc0_18(void), s_mfc0_19(void), s_mfc0_20(void);
extern u32 s_mfc0_21(void), s_mfc0_22(void), s_mfc0_23(void), s_mfc0_26(void), s_mfc0_27(void), s_mfc0_31(void);
extern char s_mfc0_7_i[], s_mfc0_17_i[], s_mfc0_18_i[], s_mfc0_19_i[], s_mfc0_20_i[];
extern char s_mfc0_21_i[], s_mfc0_22_i[], s_mfc0_23_i[], s_mfc0_26_i[], s_mfc0_27_i[], s_mfc0_31_i[];
extern u32 s_wr_reg_2(u32), s_wr_reg_3(u32), s_wr_reg_4(u32), s_wr_reg_5(u32), s_wr_reg_10(u32);
extern u32 s_status_or(u32);
extern u32 ifetch_code[2];

#define K0(f) ((typeof(&(f)))((u32)(f) | 0x80000000))

static u32 pages[4][1024] __attribute__((aligned(4096)));
static u32 membuf[16] __attribute__((aligned(64)));
static u32 cache_buf[64] __attribute__((aligned(64)));
static u32 pa[4];

/* ---- output ---- */
static char outbuf[48 * 1024];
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

/* to SIO now; to screen and printf later (sio_only = 0) */
static void outv(int sio_only, const char *fmt, va_list ap)
{
	char line[256];
	vsnprintf(line, sizeof(line) - 2, fmt, ap);
	strcat(line, "\n");
	sio_puts(line);
	if (!sio_only && outlen + (int)strlen(line) < (int)sizeof(outbuf) - 1) {
		strcpy(outbuf + outlen, line);
		outlen += strlen(line);
	}
}
static void out(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	outv(0, fmt, ap);
	va_end(ap);
}
static void outs(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	outv(1, fmt, ap);
	va_end(ap);
}

#ifndef SKIP
#define SKIP ""
#endif
/* sub-case ids listed in SKIP (build time) are not run */
static int skip(const char *id)
{
	const char *base = SKIP, *p = base;
	int n = strlen(id);
	while ((p = strstr(p, id)) != 0) {
		if ((p == base || p[-1] == ' ') && (p[n] == ' ' || p[n] == 0)) {
			out("%s skipped (build SKIP)", id);
			return 1;
		}
		p += n;
	}
	return 0;
}
#define SUB(id) if (skip(id)) ; else

/* ---- per-case setup ---- */
static u32 save_vec[0x280 / 4];
static u32 save_tlb[48][4];
static u32 save_wired, save_ehi, save_mask, save_compare, save_ctx, save_intcmask, save_kstatus;
static u32 user_status, kernel_status;
static int tA = -1; /* TLB index used for test entries */
static const u32 vec_off[5] = {0x000, 0x080, 0x100, 0x180, 0x200};

static void enter(void)
{
	int i;
	ee_kmode_enter();
	save_kstatus = MFC0(12);
	MTC0(12, save_kstatus & ~(ST_IE | ST_EIE));
	for (i = 0; i < 0x280 / 4; i++)
		save_vec[i] = ((volatile u32 *)0x80000000)[i];
	for (i = 0; i < 48; i++)
		tlb_read(i, save_tlb[i]);
	save_wired = MFC0(6);
	save_ehi = MFC0(10);
	save_mask = MFC0(5);
	save_compare = MFC0(11);
	save_ctx = MFC0(4);
	save_intcmask = *INTC_MASK;
	flush_all();
	memset(&exc_ctl, 0, sizeof(exc_ctl));
	u32 t = (u32)exc_entry | 0x80000000, k = (u32)&exc_ctl | 0x80000000;
	for (i = 0; i < 5; i++) {
		volatile u32 *v = (volatile u32 *)(0xa0000000 + vec_off[i]);
		u32 h = CTL_HITS + 4 * i;
		v[0] = 0x3c1a0000 | ((k + 0x8000) >> 16); /* lui k0, %hi(ctl) */
		v[1] = 0x275a0000 | (k & 0xffff);         /* addiu k0, k0, %lo(ctl) */
		v[2] = 0x8f5b0000 | h;                    /* lw k1, h(k0) */
		v[3] = 0x277b0001;                        /* addiu k1, k1, 1 */
		v[4] = 0xaf5b0000 | h;                    /* sw k1, h(k0) */
		v[5] = 0x3c1a0000 | ((t + 0x8000) >> 16); /* lui k0, %hi(entry) */
		v[6] = 0x275a0000 | (t & 0xffff);         /* addiu k0, k0, %lo(entry) */
		v[7] = 0x03400008;                        /* jr k0 */
		v[8] = 0x341b0000 | vec_off[i];           /* ori k1, zero, off */
	}
	flush_all();
	MTC0(4, PTEBASE);
	memset(&exc_ctl, 0, sizeof(exc_ctl));
	exc_ctl.limit = 4;
}

static void leave(void)
{
	int i;
	flush_all();
	for (i = 0; i < 0x280 / 4; i++)
		((volatile u32 *)0xa0000000)[i] = save_vec[i];
	flush_all();
	for (i = 0; i < 48; i++)
		tlb_write(i, save_tlb[i]);
	MTC0(6, save_wired);
	MTC0(5, save_mask);
	MTC0(4, save_ctx);
	MTC0(10, save_ehi);
	MTC0(11, save_compare);
	u32 m = *INTC_MASK;
	if (m != save_intcmask)
		*INTC_MASK = m ^ save_intcmask;
	MTC0(12, save_kstatus);
	MTC0(12, user_status);
}

u32 panic_regs[3];
u8 panic_stack[0x4000] __attribute__((aligned(16)));
/* unexpected exception: restore the kernel state and print the log */
void c_panic(void)
{
	static struct exc_ctl copy;
	u32 i;
	copy = exc_ctl;
	leave();
	printf("CP0PROBE PANIC n=%u ra=%08x sp=%08x vec=%03x\n", copy.n, panic_regs[0], panic_regs[1], panic_regs[2]);
	for (i = 0; i < copy.n && i < NLOG; i++) {
		struct exc_rec *r = &copy.log[i];
		printf("CP0PROBE PANIC %u: vec=%03x cause=%08x epc=%08x badv=%08x ehi=%08x ctx=%08x status=%08x eepc=%08x\n",
		       i, r->vec, r->cause, r->epc, r->badv, r->ehi, r->ctx, r->status, r->errorepc);
	}
	printf("%s", outbuf + outmark);
	scr_printf("\n     PANIC: unexpected exception vec=%03x cause=%08x epc=%08x", copy.log[0].vec, copy.log[0].cause,
	           copy.log[0].epc);
	SleepThread();
	for (;;)
		;
}

/* ---- helpers ---- */
/* TLB lookup in software over the saved entries (does not rely on TLBP) */
static int tlb_find(u32 (*t)[4], u32 va, u32 asid)
{
	int i;
	for (i = 0; i < 48; i++) {
		u32 m = ~(t[i][0] | 0x1fff);
		if ((t[i][1] & m) == (va & m) && ((t[i][2] & t[i][3] & 1) || (t[i][1] & 0xff) == asid))
			return i;
	}
	return -1;
}

static u32 va2pa(u32 va)
{
	if (va >= 0x80000000 && va < 0xc0000000)
		return va & 0x1fffffff;
	int i = tlb_find(save_tlb, va, save_ehi & 0xff);
	if (i < 0)
		return 0xffffffff;
	u32 *e = save_tlb[i];
	u32 half = ((e[0] | 0x1fff) + 1) >> 1;
	u32 lo = (va & half) ? e[3] : e[2];
	return (((lo >> 6) & 0xfffff) << 12) | (va & (half - 1));
}

static u32 lo_of(u32 p, u32 flags) { return ((p >> 12) << 6) | flags; }
#define LO_G 1
#define LO_V 2
#define LO_D 4
#define LO_C3 (3 << 3)

static void map(u32 hi, u32 lo0, u32 lo1)
{
	u32 e[4] = {0, hi, lo0, lo1};
	tlb_write(tA, e);
}
static void erase(void)
{
	u32 e[4] = {0, 0x80000000 + tA * 0x2000, 0, 0};
	tlb_write(tA, e);
}
static void setfix(u32 hi, u32 lo0, u32 lo1)
{
	exc_ctl.fix_mask = 0;
	exc_ctl.fix_hi = hi;
	exc_ctl.fix_lo0 = lo0;
	exc_ctl.fix_lo1 = lo1;
	exc_ctl.fix_idx = tA;
}
static void prep(u32 action)
{
	memset((void *)exc_ctl.log, 0, sizeof(exc_ctl.log));
	exc_ctl.n = 0;
	exc_ctl.fixed = 0;
	memset((void *)exc_ctl.hits, 0, sizeof(exc_ctl.hits));
	exc_ctl.action = action;
	exc_ctl.limit = 4;
}
static void fill_pages(void)
{
	int i;
	for (i = 0; i < 1024; i++) {
		pages[0][i] = 0xa0000000 | i;
		pages[1][i] = 0xb1000000 | i;
	}
}

static const char *hx(char *b, u32 v, u32 want)
{
	if (v == want)
		strcpy(b, "ok");
	else if ((v & 0x1fffffff) == (want & 0x1fffffff))
		strcpy(b, "ok(alias)");
	else
		sprintf(b, "%08x", v);
	return b;
}

/* vector entry counts, printed when they differ from the handler count (or always) */
static int hits_s(char *b, int always)
{
	u32 i, sum = 0;
	int n = 0;
	for (i = 0; i < 5; i++)
		sum += exc_ctl.hits[i];
	if (!always && sum == exc_ctl.n)
		return 0;
	n += sprintf(b, " hits");
	for (i = 0; i < 5; i++)
		if (exc_ctl.hits[i])
			n += sprintf(b + n, " %03x:%u", vec_off[i], exc_ctl.hits[i]);
	if (!sum)
		n += sprintf(b + n, " none");
	return n;
}

/* summary of exception record i; epc compared against want_epc */
static char *exc_s(char *b, int i, u32 want_epc, int full)
{
	char e1[16];
	if (exc_ctl.n == 0) {
		strcpy(b, "no exc");
		return b;
	}
	struct exc_rec *r = &exc_ctl.log[i];
	u32 ec = (r->cause >> 2) & 31, bd = r->cause >> 31;
	int n = sprintf(b, "v%03x c%u bd%u epc=%s", r->vec, ec, bd, hx(e1, r->epc, want_epc));
	if (r->vec == 0x80 || r->vec == 0x100)
		n += sprintf(b + n, " eepc=%08x", r->errorepc);
	if (full)
		n += sprintf(b + n, " bv=%08x eh=%08x cx=%08x", r->badv, r->ehi, r->ctx);
	if (exc_ctl.n > 1)
		n += sprintf(b + n, " n=%u", exc_ctl.n);
	n += hits_s(b + n, 0);
	return b;
}

/* ---- case 1: identification ---- */
static u32 wait_vblank(u32 limit)
{
	u32 c0 = MFC0(9);
	*INTC_STAT = 4;
	while (!(*INTC_STAT & 4))
		if (MFC0(9) - c0 > limit)
			return 0;
	return MFC0(9);
}

static void case1(void)
{
	u32 s = MFC0(12), r[16], i;
	MTC0(12, s | ST_CU1);
	u32 fcr0, fcr31;
	__asm__ volatile("cfc1 %0, $0\n\tcfc1 %1, $31" : "=r"(fcr0), "=r"(fcr31));
	MTC0(12, s);
	out("1a PRId=%08x Config=%08x FCR0=%08x FCR31=%08x", MFC0(15), MFC0(16), fcr0, fcr31);
	out("1b Status user=%08x kernel=%08x", user_status, kernel_status);
	out("1c Wired=%u Index=%08x EntryHi=%08x PageMask=%08x Context=%08x Compare=%08x",
	    save_wired, MFC0(0), save_ehi, save_mask, save_ctx, save_compare);
	random_samples(r, 12);
	out("1d Random: %u %u %u %u %u %u %u %u %u %u %u %u", r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], r[8], r[9],
	    r[10], r[11]);
	MTC0(6, 40);
	u32 after = MFC0(1);
	random_samples(r, 16);
	u32 mn = 99, mx = 0;
	for (i = 0; i < 16; i++) {
		if (r[i] < mn)
			mn = r[i];
		if (r[i] > mx)
			mx = r[i];
	}
	out("1e Wired=40: Random after write=%u, 16 reads min=%u max=%u (%u %u %u %u)", after, mn, mx, r[0], r[1], r[2],
	    r[3]);
	MTC0(6, save_wired);
	u32 v0 = wait_vblank(100000000), v1 = wait_vblank(100000000), v2 = wait_vblank(100000000);
	if (v0 && v1 && v2)
		out("1f Count per vblank: %u %u (x59.94 = %u Hz)", v1 - v0, v2 - v1, (u32)((v2 - v1) * 59.94));
	else
		out("1f Count per vblank: no vblank seen in INTC_STAT");
	int ng = 0, nv = 0;
	for (i = 0; i < 48; i++) {
		u32 *e = save_tlb[i];
		outs("1t %02u mask=%08x hi=%08x lo0=%08x lo1=%08x", i, e[0], e[1], e[2], e[3]);
		if ((e[2] | e[3]) & LO_V) {
			nv++;
			if (e[2] & e[3] & LO_G)
				ng++;
		}
	}
	out("1g TLB: %d entries valid, %d of them global; test index %d", nv, ng, tA);
	out("1h test pages PA: %08x %08x %08x %08x (VA %08x)", pa[0], pa[1], pa[2], pa[3], (u32)pages);
}

/* ---- case 2: TLB instructions ---- */
static void case2(void)
{
	u32 e[4], r[4], idx;
	e[0] = 0;
	e[1] = VA_A;
	e[2] = lo_of(pa[0], LO_C3 | LO_D | LO_V | LO_G);
	e[3] = lo_of(pa[1], LO_C3 | LO_D | LO_V | LO_G);
	tlb_write(tA, e);
	tlb_read(tA, r);
	out("2a TLBWI/TLBR: wrote %08x %08x %08x %08x read %08x %08x %08x %08x", e[0], e[1], e[2], e[3], r[0], r[1], r[2],
	    r[3]);
	idx = tlb_probe(VA_A);
	out("2b TLBP hit: Index=%08x (want %d)", idx, tA);
	idx = tlb_probe(VA_A + 0x100000);
	out("2c TLBP miss: Index=%08x (want bit31 set)", idx);
	u32 g[4] = {0, VA_A | 0x05, e[2], e[3] & ~LO_G};
	tlb_write(tA, g);
	tlb_read(tA, r);
	out("2d G only in lo0, ASID 5: read hi=%08x lo0=%08x lo1=%08x", r[1], r[2], r[3]);
	u32 m[4] = {0x6000, VA_A, e[2], e[3]};
	tlb_write(tA, m);
	tlb_read(tA, r);
	out("2e PageMask 0x6000 (16K): read mask=%08x hi=%08x", r[0], r[1]);
	erase();
	if (tlb_find(save_tlb, VA_R, 0) < 0) {
		u32 w[4] = {0, VA_R, e[2], e[3]};
		MTC0(6, 47);
		u32 rnd = tlb_writerandom(w);
		idx = tlb_probe(VA_R);
		u32 rnd2 = MFC0(1), now[48][4];
		int k;
		for (k = 0; k < 48; k++)
			tlb_read(k, now[k]);
		out("2f TLBWR with Wired=47: Random before=%u after=%u; TLBP Index=%08x; TLBR scan finds it at %d", rnd,
		    rnd2, idx, tlb_find(now, VA_R, 0));
		for (k = 0; k < 48; k++)
			tlb_write(k, save_tlb[k]);
		MTC0(6, save_wired);
	} else {
		out("2f TLBWR: skipped, VA %08x already mapped", VA_R);
	}
}

/* ---- case 3: translation ---- */
static void case3(void)
{
	char b[128];
	u32 v0, v1;
	fill_pages();
	u32 l0 = lo_of(pa[0], LO_C3 | LO_D | LO_V | LO_G), l1 = lo_of(pa[1], LO_C3 | LO_D | LO_V | LO_G);
	u32 bases[2] = {VA_A, VA_K2};
	static const char *ids[2] = {"3a", "3b"};
	int k;
	for (k = 0; k < 2; k++) SUB(ids[k]) {
		map(bases[k], l0, l1);
		prep(ACT_RESUME);
		v0 = s_lw(bases[k] + 0x10);
		v1 = s_lw(bases[k] + 0x1010);
		s_sw(bases[k] + 0x20, 0x12345678 + k);
		out("%s %s %08x: even=%s odd=%s store=%s; %s", ids[k], k ? "kseg2" : "kuseg", bases[k],
		    v0 == pages[0][4] ? "ok" : "BAD", v1 == pages[1][4] ? "ok" : "BAD",
		    pages[0][8] == 0x12345678 + k ? "ok" : "BAD", exc_s(b, 0, 0, 1));
	}
	SUB("3c") {
		map(VA_A | 5, l0 & ~LO_G, l1 & ~LO_G);
		prep(ACT_RESUME);
		v0 = s_lw(VA_A + 0x10);
		out("3c ASID 5 entry, current ASID 0: val=%08x; %s", v0, exc_s(b, 0, (u32)s_lw_i, 1));
	}
	SUB("3d") {
		map(VA_A | 5, l0 & ~LO_G, l1 & ~LO_G);
		prep(ACT_RESUME);
		v0 = K0(s_lw_asid)(VA_A + 0x10, 5);
		out("3d ASID 5 entry, current ASID 5: val=%s; %s", v0 == pages[0][4] ? "ok" : "BAD", exc_s(b, 0, 0, 1));
	}
	SUB("3e") {
		map(VA_A | 5, l0, l1);
		prep(ACT_RESUME);
		v0 = s_lw(VA_A + 0x10);
		out("3e ASID 5 entry G=1, current ASID 0: val=%s; %s", v0 == pages[0][4] ? "ok" : "BAD", exc_s(b, 0, 0, 1));
	}
	SUB("3f") {
		map(VA_A | 5, l0, l1 & ~LO_G);
		prep(ACT_RESUME);
		v0 = s_lw(VA_A + 0x10);
		out("3f ASID 5 entry G only in lo0, ASID 0: val=%08x; %s", v0, exc_s(b, 0, (u32)s_lw_i, 1));
	}
	erase();
}

/* ---- cases 4-8: TLB exceptions ---- */
static void tlbx_line(const char *id, const char *what, u32 epc, u32 val, u32 want, u32 badv)
{
	char b[160], c[16];
	struct exc_rec *r = &exc_ctl.log[0];
	u32 ctxw = PTEBASE | ((badv >> 13) << 4), ehw = badv & ~0x1fffu;
	if (exc_ctl.n) {
		out("%s %s: %s; bv=%s eh=%s cx=%s fixed=%u val=%s", id, what, exc_s(b, 0, epc, 0), hx(c, r->badv, badv),
		    r->ehi == ehw ? "ok" : (sprintf(c + 0, "%08x", r->ehi), c), r->ctx == ctxw ? "ok" : "BAD",
		    exc_ctl.fixed, val == want ? "ok" : "BAD");
		if (r->ehi != ehw || r->ctx != ctxw || r->badv != badv)
			outs("%s   raw bv=%08x eh=%08x cx=%08x", id, r->badv, r->ehi, r->ctx);
	} else
		out("%s %s: no exc; val=%08x (want %08x)", id, what, val, want);
}

/* one TLB fault sub-case: set entry (or erase), arm the fix, run, report */
enum { K_LW, K_SW, K_LWDS, K_SWDS, K_LWEXL, K_SWEXL, K_JALR };
static void tlbx(const char *id, const char *what, int kind, u32 va, int erase_first, u32 lo0, u32 lo1, int fix,
                 u32 flo0, u32 flo1, u32 *check)
{
	u32 v = 0, want = 0, epc = 0;
	if (skip(id))
		return;
	if (erase_first)
		erase();
	else
		map(va & ~0x1fffu, lo0, lo1);
	prep(fix ? ACT_TLBFIX : ACT_RESUME);
	setfix(va & ~0x1fffu, flo0, flo1);
	switch (kind) {
	case K_LW: v = s_lw(va); want = *check; epc = (u32)s_lw_i; break;
	case K_SW: s_sw(va, 0xcafe0000 | (va & 0xfff)); v = *check; want = 0xcafe0000 | (va & 0xfff); epc = (u32)s_sw_i; break;
	case K_LWDS: v = s_lw_ds(va); want = *check; epc = (u32)s_lw_ds_br; break;
	case K_SWDS: s_sw_ds(va, 0xcafe0000 | (va & 0xfff)); v = *check; want = 0xcafe0000 | (va & 0xfff); epc = (u32)s_sw_ds_br; break;
	case K_LWEXL: v = s_lw_exl(va); want = 0xdead0004; epc = 0x0badec00; break;
	case K_SWEXL: s_sw_exl(va, 0xcafe0000 | (va & 0xfff)); v = want = 0; epc = 0x0badec00; break;
	case K_JALR: v = s_jalr(va); want = 0x1234; epc = va; break;
	}
	tlbx_line(id, what, epc, v, want, va);
	erase();
}

#define FL (LO_C3 | LO_D | LO_V | LO_G)
static void case4(void)
{
	u32 l0 = lo_of(pa[0], FL), l1 = lo_of(pa[1], FL);
	fill_pages();
	tlbx("4a", "refill lw", K_LW, VA_A + 0x30, 1, 0, 0, 1, l0, l1, &pages[0][12]);
	tlbx("4b", "refill sw", K_SW, VA_A + 0x1034, 1, 0, 0, 1, l0, l1, &pages[1][13]);
	pages[2][0] = ifetch_code[0];
	pages[2][1] = ifetch_code[1];
	flush_all();
	tlbx("4c", "refill ifetch", K_JALR, VA_B, 1, 0, 0, 1, lo_of(pa[2], FL), lo_of(pa[3], FL), 0);
	tlbx("4d", "refill lw kseg2", K_LW, VA_K2 + 0x40, 1, 0, 0, 1, l0, l1, &pages[0][16]);
}

static void case5(void)
{
	u32 l0 = lo_of(pa[0], FL), l1 = lo_of(pa[1], FL);
	fill_pages();
	tlbx("5a", "invalid lw", K_LW, VA_A + 0x50, 0, l0 & ~LO_V, l1 & ~LO_V, 1, l0, l1, &pages[0][20]);
	tlbx("5b", "invalid sw", K_SW, VA_A + 0x1054, 0, l0 & ~LO_V, l1 & ~LO_V, 1, l0, l1, &pages[1][21]);
}

static void case6(void)
{
	u32 l0 = lo_of(pa[0], FL), l1 = lo_of(pa[1], FL);
	fill_pages();
	tlbx("6a", "modified sw", K_SW, VA_A + 0x58, 0, l0 & ~LO_D, l1 & ~LO_D, 1, l0, l1, &pages[0][22]);
	tlbx("6b", "lw from D=0 page", K_LW, VA_A + 0x5c, 0, l0 & ~LO_D, l1 & ~LO_D, 0, 0, 0, &pages[0][23]);
}

static void case7(void)
{
	u32 l0 = lo_of(pa[0], FL), l1 = lo_of(pa[1], FL);
	fill_pages();
	tlbx("7a", "refill lw in DS", K_LWDS, VA_A + 0x60, 1, 0, 0, 1, l0, l1, &pages[0][24]);
	tlbx("7b", "refill sw in DS", K_SWDS, VA_A + 0x64, 1, 0, 0, 1, l0, l1, &pages[0][25]);
	tlbx("7c", "invalid lw in DS", K_LWDS, VA_A + 0x68, 0, l0 & ~LO_V, l1 & ~LO_V, 1, l0, l1, &pages[0][26]);
	tlbx("7d", "modified sw in DS", K_SWDS, VA_A + 0x6c, 0, l0 & ~LO_D, l1 & ~LO_D, 1, l0, l1, &pages[0][27]);
}

static void case8(void)
{
	u32 l0 = lo_of(pa[0], FL), l1 = lo_of(pa[1], FL);
	fill_pages();
	tlbx("8a", "refill lw, EXL=1", K_LWEXL, VA_A + 0x70, 1, 0, 0, 0, 0, 0, 0);
	tlbx("8b", "refill sw, EXL=1", K_SWEXL, VA_A + 0x74, 1, 0, 0, 0, 0, 0, 0);
	tlbx("8c", "invalid lw, EXL=1", K_LWEXL, VA_A + 0x78, 0, l0 & ~LO_V, l1 & ~LO_V, 0, 0, 0, 0);
	tlbx("8d", "modified sw, EXL=1", K_SWEXL, VA_A + 0x7c, 0, l0 & ~LO_D, l1 & ~LO_D, 0, 0, 0, 0);
}

/* ---- case 9: interrupts ---- */
static void irq_line(const char *id, const char *what, u32 cause_after)
{
	char h[64];
	struct exc_rec *r = &exc_ctl.log[0];
	hits_s(h, 1);
	if (exc_ctl.n)
		out("%s %s: taken, last rec v%03x c%u IP=%02x Status=%08x n=%u;%s", id, what, r->vec, (r->cause >> 2) & 31,
		    (r->cause >> 8) & 0xff, r->status, exc_ctl.n, h);
	else
		out("%s %s: not taken; Cause after=%08x (IP=%02x)", id, what, cause_after, (cause_after >> 8) & 0xff);
}

static void spin(u32 cycles)
{
	u32 c0 = MFC0(9);
	while (exc_ctl.n == 0 && MFC0(9) - c0 < cycles)
		;
}

static void case9(void)
{
	u32 base = MFC0(12) & ~(0xff00 | ST_IE | ST_EIE);
	static const struct {
		const char *id, *what;
		u32 bits;
	} tv[] = {
	    {"9a", "timer IM7, IE=0 EIE=0", 0},
	    {"9b", "timer IM7, IE only", ST_IE},
	    {"9c", "timer IM7, EIE only", ST_EIE},
	    {"9d", "timer IM7, IE+EIE", ST_IE | ST_EIE},
	};
	static const struct {
		const char *id, *what;
		u32 bits;
	} iv[] = {
	    {"9e", "vblank INTC/IM2, IE=0 EIE=0", 0},
	    {"9f", "vblank INTC/IM2, IE only", ST_IE},
	    {"9g", "vblank INTC/IM2, EIE only", ST_EIE},
	    {"9h", "vblank INTC/IM2, IE+EIE", ST_IE | ST_EIE},
	};
	int i;
	MTC0(12, base);
	for (i = 0; i < 4; i++) SUB(tv[i].id) {
		prep(ACT_RESUME);
		MTC0(11, MFC0(9) + 20000);
		MTC0(12, base | ST_IM7 | tv[i].bits);
		spin(30000000);
		MTC0(12, base);
		irq_line(tv[i].id, tv[i].what, MFC0(13));
	}
	MTC0(11, MFC0(9) - 1);
	u32 m = *INTC_MASK;
	*INTC_MASK = m ^ 4; /* only VBLANK_S */
	for (i = 0; i < 4; i++) SUB(iv[i].id) {
		prep(ACT_RESUME);
		*INTC_STAT = 4;
		MTC0(12, base | ST_IM2 | iv[i].bits);
		spin(30000000);
		MTC0(12, base);
		irq_line(iv[i].id, iv[i].what, MFC0(13));
	}
	*INTC_STAT = 4;
	*INTC_MASK = *INTC_MASK ^ m;
}

/* ---- case 10, 12: single instructions ---- */
static void ins_line(const char *id, const char *what, istub_t f, char *ip, u32 x, u32 y, int regs)
{
	char b[128];
	if (skip(id))
		return;
	membuf[0] = 0x11111111;
	membuf[1] = 0x11111111;
	membuf[2] = 0xeeeeeeee;
	membuf[3] = 0xeeeeeeee;
	prep(ACT_RESUME);
	f((u32)membuf, x, y);
	if (regs == 1)
		out("%s %s: %s; r8=%08x%08x mem=%08x%08x", id, what, exc_s(b, 0, (u32)ip, 0), st_res[6], st_res[0],
		    membuf[1], membuf[0]);
	else if (regs == 2)
		out("%s %s: %s; hi=%08x%08x lo=%08x%08x", id, what, exc_s(b, 0, (u32)ip, 0), st_res[2], st_res[1],
		    st_res[4], st_res[3]);
	else if (regs == 3)
		out("%s %s: %s; r8=%08x", id, what, exc_s(b, 0, (u32)ip, 0), st_res[0]);
	else
		out("%s %s: %s CE=%u", id, what, exc_s(b, 0, (u32)ip, 0), (exc_ctl.log[0].cause >> 28) & 3);
}

static void case10(void)
{
	ins_line("10a", "ll", s_ll, s_ll_i, 0, 0, 1);
	ins_line("10b", "sc", s_sc, s_sc_i, 0, 0, 1);
	ins_line("10c", "lld", s_lld, s_lld_i, 0, 0, 1);
	ins_line("10d", "scd", s_scd, s_scd_i, 0, 0, 1);
	ins_line("10e", "dmult 0x12345678*9", s_dmult, s_dmult_i, 0x12345678, 9, 2);
	ins_line("10f", "dmultu 0x12345678*9", s_dmultu, s_dmultu_i, 0x12345678, 9, 2);
	ins_line("10g", "ddiv 100/7", s_ddiv, s_ddiv_i, 100, 7, 2);
	ins_line("10h", "ddivu 100/7", s_ddivu, s_ddivu_i, 100, 7, 2);
}

/* ---- case 11: FPU ---- */
static void f_line(const char *id, const char *what, void (*f)(u32), char *ip, int a, int b2, const char *note)
{
	char b[128];
	if (skip(id))
		return;
	membuf[0] = 0x11111111;
	membuf[1] = 0x22222222;
	membuf[2] = 0xeeeeeeee;
	membuf[3] = 0xeeeeeeee;
	prep(ACT_RESUME);
	f((u32)membuf);
	u32 va = a < 0 ? membuf[-a] : st_res[a], vb = b2 < 0 ? membuf[-b2] : st_res[b2];
	out("%s %s: %s; %s=%08x %08x FCR31=%08x", id, what, exc_s(b, 0, (u32)ip, 0), note, va, vb, st_res[16]);
}

static void f2_line(const char *id, const char *what, u32 (*f)(u32, u32, u32 *), u32 x, u32 y)
{
	char b[128];
	u32 fcr = 0xffffffff;
	if (skip(id))
		return;
	prep(ACT_RESUME);
	u32 r = f(x, y, &fcr);
	out("%s %s: %s; result=%08x FCR31=%08x", id, what, exc_s(b, 0, 0, 0), r, fcr);
}

static void case11(void)
{
	u32 s = MFC0(12);
	MTC0(12, s & ~ST_CU1);
	ins_line("11a", "add.s CU1=0", s_adds_nocu, s_adds_nocu_i, 0, 0, 0);
	ins_line("11b", "add.d CU1=0", s_addd_nocu, s_addd_nocu_i, 0, 0, 0);
	MTC0(12, s | ST_CU1);
	f_line("11c", "add.s 2.75+1 (control)", s_f_adds, s_f_adds_i, 0, 1, "f0,f1");
	f_line("11d", "add.d f0=f1+f2", s_f_addd, s_f_addd_i, 0, 1, "f0,f1");
	f_line("11e", "ldc1 f4,(11111111,22222222)", s_f_ldc1, s_f_ldc1_i, 4, 5, "f4,f5");
	f_line("11f", "sdc1 f4 (f00d0004)", s_f_sdc1, s_f_sdc1_i, -2, -3, "mem");
	f_line("11g", "dmtc1 r8=1122334455667788,f6", s_f_dmtc1, s_f_dmtc1_i, 6, 7, "f6,f7");
	f_line("11h", "dmfc1 r9,f6 (f00d0006)", s_f_dmfc1, s_f_dmfc1_i, 18, 17, "r9 hi,lo");
	f_line("11i", "cvt.d.s f8,f1(2.75)", s_f_cvtds, s_f_cvtds_i, 8, 9, "f8,f9");
	f_line("11j", "c.eq.d f1,f2", s_f_ceqd, s_f_ceqd_i, 1, 2, "f1,f2");
	f_line("11k", "trunc.w.s f10,f1(2.75)", s_f_truncws, s_f_truncws_i, 10, 11, "f10,f11");
	f_line("11l", "sqrt.d f12,f2", s_f_sqrtd, s_f_sqrtd_i, 12, 13, "f12,f13");
	f2_line("11m", "div.s 1.0/0.0", s_f2_div, 0x3f800000, 0);
	f2_line("11n", "div.s 0.0/0.0", s_f2_div, 0, 0);
	f2_line("11o", "mul.s FLT_MAX*2", s_f2_mul, 0x7f7fffff, 0x40000000);
	f2_line("11p", "add.s 0x7f800000(Inf)+1.0", s_f2_add, 0x7f800000, 0x3f800000);
	f2_line("11q", "mul.s 1e-30*1e-30 (underflow)", s_f2_mul, 0x0da24260, 0x0da24260);
	MTC0(12, s);
}

/* ---- case 12: other exceptions ---- */
static void case12(void)
{
	char b[128];
	u32 v;
	SUB("12a") {
		prep(ACT_RESUME);
		v = s_lw_unal((u32)membuf);
		out("12a lw unaligned: %s bv=%08x (want %08x) val=%08x", exc_s(b, 0, (u32)s_lw_unal_i, 0),
		    exc_ctl.log[0].badv, (u32)membuf + 1, v);
	}
	SUB("12b") {
		prep(ACT_RESUME);
		membuf[0] = membuf[1] = 0x11111111;
		s_sw_unal((u32)membuf, 0x99887766);
		out("12b sw unaligned: %s bv=%08x mem=%08x %08x", exc_s(b, 0, (u32)s_sw_unal_i, 0), exc_ctl.log[0].badv,
		    membuf[0], membuf[1]);
	}
	SUB("12c") {
		if (MFC0(12) & ST_CU0) {
			prep(ACT_RESUME);
			v = s_user_kload();
			out("12c user-mode lw 0x80000000: %s bv=%08x val=%08x Status in handler=%08x",
			    exc_s(b, 0, (u32)s_user_kload_i, 0), exc_ctl.log[0].badv, v, exc_ctl.log[0].status);
		} else
			out("12c user-mode lw: skipped (CU0=0)");
	}
	ins_line("12d", "syscall", s_syscall, s_syscall_i, 0, 0, 3);
	ins_line("12e", "break", s_break, s_break_i, 0, 0, 3);
	ins_line("12f", "add 7fffffff+1", s_add_ov, s_add_ov_i, 0x7fffffff, 1, 3);
	ins_line("12g", "teq $0,$0", s_teq, s_teq_i, 0, 0, 3);
}

/* ---- case 13: CACHE ---- */
static void case13(void)
{
	u32 cnt[32], i, w;
	char line[200];
	int n;
	memset(cnt, 0, sizeof(cnt));
	for (i = 0; i < 0x80000 / 4; i++) {
		w = ((volatile u32 *)0x80000000)[i];
		if ((w >> 26) == 0x2f)
			cnt[(w >> 16) & 31]++;
	}
	n = sprintf(line, "13a CACHE ops in EE kernel RAM 80000000-80080000 (op:count):");
	for (i = 0; i < 32; i++)
		if (cnt[i])
			n += sprintf(line + n, " %02x:%u", i, cnt[i]);
	out("%s", line);
	for (i = 0; i < 32; i += 8) {
		int j;
		n = sprintf(line, "13%c", 'b' + i / 8);
		for (j = i; j < i + 8; j++) {
			if (CACHE_SKIP & (1u << j)) {
				n += sprintf(line + n, " %02x:skip", j);
				continue;
			}
			prep(ACT_RESUME);
			cache_stubs[j]((u32)cache_buf | 0x80000000);
			if (exc_ctl.n)
				n += sprintf(line + n, " %02x:c%u%s", j, (exc_ctl.log[0].cause >> 2) & 31,
				             exc_ctl.log[0].epc == (u32)cache_stubs_i[j] ? "" : "?");
			else
				n += sprintf(line + n, " %02x:-", j);
			if (st_res[0] | st_res[1])
				outs("13t op %02x: TagLo=%08x TagHi=%08x", j, st_res[0], st_res[1]);
		}
		out("%s", line);
	}
}

/* ---- case 14: other CP0 differences ---- */
static void case14(void)
{
	char line[256];
	int n, i;
	u32 mask = 0x0fbfffe0;
	if (!skip("14a")) {
		u32 r = s_status_or(mask);
		out("14a Status |= %08x reads %08x (bits that stick: %08x)", mask, r, r & mask);
	}
	static const struct {
		int reg;
		u32 (*f)(void);
		char *ip;
	} rr[] = {
	    {7, s_mfc0_7, s_mfc0_7_i},    {17, s_mfc0_17, s_mfc0_17_i}, {18, s_mfc0_18, s_mfc0_18_i},
	    {19, s_mfc0_19, s_mfc0_19_i}, {20, s_mfc0_20, s_mfc0_20_i}, {21, s_mfc0_21, s_mfc0_21_i},
	    {22, s_mfc0_22, s_mfc0_22_i}, {23, s_mfc0_23, s_mfc0_23_i}, {26, s_mfc0_26, s_mfc0_26_i},
	    {27, s_mfc0_27, s_mfc0_27_i}, {31, s_mfc0_31, s_mfc0_31_i},
	};
	n = sprintf(line, "14b mfc0 of non-R5900/reserved regs:");
	for (i = 0; i < (int)(sizeof(rr) / sizeof(rr[0])); i++) {
		prep(ACT_RESUME);
		u32 v = rr[i].f();
		if (exc_ctl.n)
			n += sprintf(line + n, " %d:c%u", rr[i].reg, (exc_ctl.log[0].cause >> 2) & 31);
		else
			n += sprintf(line + n, " %d:%x", rr[i].reg, v);
	}
	out("%s", line);
	out("14c write ffffffff, read back: EntryLo0=%08x EntryLo1=%08x Context=%08x PageMask=%08x EntryHi=%08x",
	    K0(s_wr_reg_2)(~0u), K0(s_wr_reg_3)(~0u), K0(s_wr_reg_4)(~0u), K0(s_wr_reg_5)(~0u), K0(s_wr_reg_10)(~0u));
}

/* ---- driver ---- */
#define COL0 5  /* TV overscan margin: text in columns 5..74, rows 2..25 */
#define COLS 70
#define ROW0 2
#define ROWS 24

static void delay_ms(int ms)
{
	u32 c0, c;
	__asm__ volatile("mfc0 %0, $9" : "=r"(c0));
	do
		__asm__ volatile("mfc0 %0, $9" : "=r"(c));
	while (c - c0 < (u32)ms * 294912);
}

static int pad_ok;
static char pad_area[256] __attribute__((aligned(64)));
static u32 pad_prev;

static void pad_start(void)
{
	int t;
	SifInitRpc(0);
	if (SifLoadModule("rom0:XSIO2MAN", 0, NULL) < 0 && SifLoadModule("rom0:SIO2MAN", 0, NULL) < 0)
		return;
	if (SifLoadModule("rom0:XPADMAN", 0, NULL) < 0 && SifLoadModule("rom0:PADMAN", 0, NULL) < 0)
		return;
	if (padInit(0) != 1 || !padPortOpen(0, 0, pad_area))
		return;
	for (t = 0; t < 300 && padGetState(0, 0) != PAD_STATE_STABLE; t++)
		delay_ms(10);
	pad_ok = padGetState(0, 0) == PAD_STATE_STABLE;
}

/* buttons newly pressed since the last call (PAD_* bits) */
static u32 pad_pressed(void)
{
	struct padButtonStatus b;
	u32 cur, ev;
	if (!pad_ok || padGetState(0, 0) != PAD_STATE_STABLE || !padRead(0, 0, &b))
		return 0;
	cur = 0xffff ^ b.btns;
	ev = cur & ~pad_prev;
	pad_prev = cur;
	return ev;
}

/* waits PAGE_SECS; returns +1 (next page or time is up) or -1 (previous page) */
static int wait_page(void)
{
	int i;
	for (i = 0; i < PAGE_SECS * 10; i++) {
		u32 c0, ev;
		__asm__ volatile("mfc0 %0, $9" : "=r"(c0));
		for (;;) {
			u32 c;
			__asm__ volatile("mfc0 %0, $9" : "=r"(c));
			ev = pad_pressed();
			if (ev & (PAD_RIGHT | PAD_CROSS | PAD_START | PAD_R1))
				return 1;
			if (ev & (PAD_LEFT | PAD_SQUARE | PAD_SELECT | PAD_L1))
				return -1;
			if (c - c0 > 29491200)
				break;
		}
	}
	return 1;
}

struct row {
	short off, len, indent;
};
static struct row rows[1400];
static int nrows;

/* splits outbuf into screen rows of at most COLS columns; wrapped parts are indented by 2 */
static void wrap_rows(void)
{
	char *p = outbuf;
	nrows = 0;
	while (*p) {
		char *nl = strchr(p, '\n');
		int len = nl ? nl - p : (int)strlen(p), indent = 0;
		char *q = p;
		do {
			int w = COLS - indent, n = len;
			if (n > w) {
				int k = w;
				while (k > w / 2 && q[k] != ' ')
					k--;
				n = q[k] == ' ' ? k : w;
			}
			if (nrows < (int)(sizeof(rows) / sizeof(rows[0]))) {
				rows[nrows].off = q - outbuf;
				rows[nrows].len = n;
				rows[nrows++].indent = indent;
			}
			q += n;
			len -= n;
			if (len > 0 && *q == ' ') {
				q++;
				len--;
			}
			indent = 2;
		} while (len > 0);
		p = nl ? nl + 1 : p + strlen(p);
	}
}

static void show_page(int pg, int pages)
{
	int i, r0 = pg * (ROWS - 1);
	scr_clear();
	scr_setXY(COL0, ROW0);
	scr_printf("cp0probe page %d/%d", pg + 1, pages);
	if (pad_ok)
		scr_printf("  (pad: right/left = next/prev)");
	for (i = 0; i < ROWS - 1 && r0 + i < nrows; i++) {
		struct row *r = &rows[r0 + i];
		scr_setXY(COL0 + r->indent, ROW0 + 1 + i);
		scr_printf("%.*s", r->len, outbuf + r->off);
	}
}

static void choose_index(void)
{
	int i;
	for (i = 46; i >= 0; i--) {
		u32 *e = save_tlb[i];
		if (!((e[2] | e[3]) & LO_V))
			break;
	}
	tA = i < 0 ? 46 : i;
	for (i = 0; i < 4; i++)
		pa[i] = va2pa((u32)pages[i]);
}

typedef void (*case_fn)(void);
static const case_fn cases[15] = {0,      case1,  case2,  case3,  case4,  case5,  case6, case7,
                                  case8,  case9,  case10, case11, case12, case13, case14};

static void flush_text(void)
{
	char *p = outbuf + outmark, *nl;
	/* one printf per line: ps2link drops the rest of a long write */
	while ((nl = strchr(p, '\n')) != 0) {
		printf("%.*s\n", (int)(nl - p), p);
		p = nl + 1;
	}
	outmark = outlen;
}

#ifdef PREFLIGHT
static u32 pf_st;
static void pf_in(void)
{
	ee_kmode_enter();
	pf_st = MFC0(12);
	MTC0(12, pf_st & ~(ST_IE | ST_EIE));
}
static void pf_out(void)
{
	MTC0(12, pf_st);
	MTC0(12, user_status);
}
/* enter()/leave() one step at a time, with a printf after each step */
static void preflight(void)
{
	int i;
	u32 st, mask, t0, t1;
	printf("PF start user_status=%08x\n", user_status);
	ee_kmode_enter();
	st = MFC0(12);
	MTC0(12, user_status);
	printf("PF 1 kmode ok status=%08x\n", st);
	pf_in();
	pf_out();
	printf("PF 2 int off/on ok\n");
	pf_in();
	mask = MFC0(5);
	for (i = 0; i < 48; i++)
		tlb_read(i, save_tlb[i]);
	MTC0(5, mask);
	save_wired = MFC0(6);
	save_ehi = MFC0(10);
	pf_out();
	printf("PF 3 tlb read ok wired=%u entryhi=%08x pagemask=%08x\n", save_wired, save_ehi, mask);
	for (i = 0; i < 48; i++)
		printf("PF tlb %2d %08x %08x %08x %08x\n", i, save_tlb[i][0], save_tlb[i][1], save_tlb[i][2],
		       save_tlb[i][3]);
	pf_in();
	flush_all();
	pf_out();
	printf("PF 4 flush with sync ok\n");
	pf_in();
	for (i = 0; i < 0x280 / 4; i++)
		save_vec[i] = ((volatile u32 *)0x80000000)[i];
	pf_out();
	printf("PF 5 vector read ok\n");
	pf_in();
	for (i = 0; i < 0x280 / 4; i++)
		((volatile u32 *)0xa0000000)[i] = save_vec[i];
	flush_all();
	pf_out();
	printf("PF 6 vector write-back ok\n");
	pf_in();
	for (i = 0; i < 48; i++)
		tlb_write(i, save_tlb[i]);
	MTC0(5, mask);
	pf_out();
	printf("PF 7 tlb write-back ok\n");
	pf_in();
	t0 = MFC0(9);
	sio_puts("CP0PROBE PREFLIGHT 0123456789012345678901234567890123456789\n");
	t1 = MFC0(9);
	pf_out();
	printf("PF 8 sio ok, 60 chars took %u counts\n", t1 - t0);
	enter();
	leave();
	printf("PF 9 enter+leave ok\n");
#ifdef PF_NOSYNC
	for (i = 0; i < 1000; i++) {
		pf_in();
		flush_all_nosync();
		pf_out();
		if (i % 100 == 99)
			printf("PF 10 flush without sync x%d ok\n", i + 1);
	}
#endif
}
#endif

int main(void)
{
	int c, row = ROW0 + 1, pg = 0, pages;
	user_status = MFC0(12);
	init_scr();
	scr_setCursor(0);
	scr_setXY(COL0, ROW0);
	scr_printf("cp0probe: running cases");
#ifdef PREFLIGHT
	preflight();
#endif
	enter();
	kernel_status = save_kstatus;
	choose_index();
	out("CP0PROBE BEGIN mask=%04x", CASE_MASK);
	leave();
	for (c = 1; c <= 14; c++) {
		if (!(CASE_MASK & (1 << c)))
			continue;
		scr_setXY(COL0, row);
		scr_printf("case %d...", c);
		enter();
		outs("CP0PROBE CASE %d", c);
		cases[c]();
		leave();
		scr_printf(" done");
		row++;
		flush_text();
	}
	enter();
	out("CP0PROBE END");
	leave();
	flush_text();
	pad_start();
	wrap_rows();
	pages = (nrows + ROWS - 2) / (ROWS - 1);
	/* pages of the result text, forever */
	for (;;) {
		sio_puts("CP0PROBE PAGE\n");
		show_page(pg, pages);
		pg = (pg + wait_page() + pages) % pages;
	}
	return 0;
}
