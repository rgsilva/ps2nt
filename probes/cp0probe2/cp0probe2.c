/* cp0probe2: second set of R5900 measurements for the NT port (cases 20-27). */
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
#define CASE_MASK 0x0fb00000
#endif
#define LB 512 /* line buffer */

#ifndef PAGE_SECS
#define PAGE_SECS 15
#endif
#ifndef HAZ_N
#define HAZ_N 1000 /* iterations per hazard sequence */
#endif
#ifndef C22_RUNS
#define C22_RUNS 1000 /* loop runs per case 22 variant */
#endif

struct exc_ctl exc_ctl __attribute__((aligned(64)));
u32 st_res[32] __attribute__((aligned(16)));
_Static_assert(__builtin_offsetof(struct exc_ctl, hits) == CTL_HITS, "CTL_HITS");
_Static_assert(__builtin_offsetof(struct exc_ctl, cnt) == CTL_CNT, "CTL_CNT");
_Static_assert(__builtin_offsetof(struct exc_ctl, log) == CTL_LOG, "CTL_LOG");
_Static_assert(__builtin_offsetof(struct exc_ctl, fixed) == CTL_FIXED, "CTL_FIXED");

#define MFC0(r) ({ u32 _v; __asm__ volatile("mfc0 %0, $" #r : "=r"(_v)); _v; })
#define MTC0(r, v) __asm__ volatile("mtc0 %0, $" #r "\n\tsync.p" ::"r"((u32)(v)))

#define ST_IE   0x00000001
#define ST_EXL  0x00000002
#define ST_EIE  0x00010000
#define ST_EDI  0x00020000
#define ST_BEV  0x00400000
#define ST_CU0  0x10000000
#define ST_CU1  0x20000000
#define ST_IM2  0x00000400
#define ST_IM7  0x00008000
#define ST_IM01 0x00000300

#define INTC_STAT ((volatile u32 *)0x1000f000)
#define INTC_MASK ((volatile u32 *)0x1000f010)
#define SIO_ISR   ((volatile u32 *)0x1000f130)
#define SIO_TX    ((volatile u8 *)0x1000f180)

#define VA_A 0x40000000u /* test pair P0/P1 */
#define VA_B 0x40010000u
#define VA_C 0x40400000u /* never mapped */
#define PTEBASE 0xff800000u

/* asm */
extern void flush_all(void);
extern void tlb_read(int idx, u32 *e);
extern void tlb_write(int idx, const u32 *e);
extern void exc_entry(void), exc_entry64(void);
extern u32 s_lw(u32 a);
extern char s_lw_i[];
extern u32 s_cause_wr(u32), s_status_wr(u32), h_nt_swi(u32, u32, u32);
extern u32 h_st_0(u32), h_st_1(u32), h_st_2(u32), h_st_3(u32);
extern u32 h_tlb_lo_0(u32 *), h_tlb_lo_1(u32 *), h_tlb_lo_2(u32 *);
extern u32 h_tlb_hi_0(u32 *), h_tlb_hi_1(u32 *), h_tlb_hi_2(u32 *);
extern u32 h_wr_r_0(u32 *), h_wr_r_1(u32 *), h_wr_r_2(u32 *);
extern u32 h_r_mf_0(u32 *), h_r_mf_1(u32 *), h_r_mf_2(u32 *);
extern u32 h_wr_p_0(u32 *), h_wr_p_1(u32 *), h_wr_p_2(u32 *);
extern u32 h_ehi_p_0(u32), h_ehi_p_1(u32), h_ehi_p_2(u32), h_ehi_p_3(u32);
extern u32 h_p_mf_0(u32), h_p_mf_1(u32), h_p_mf_2(u32);
extern void h_irq_on(u32, u32);
extern u32 h_irq_off(u32, u32, u32);
extern char h_irq_on_m[], h_irq_off_m[];
extern u32 h_eret_0(void), h_eret_1(void), h_eret_2(void), h_eret_nt(void);
extern u32 h_cu_on_0(void), h_cu_on_1(void), h_cu_on_2(void), h_cu_on_a(void);
extern u32 h_cu_off_0(void), h_cu_off_1(void), h_cu_off_2(void), h_cu_off_a(void);
extern u32 h_user(void);
extern char h_user_m[];
extern u32 h_nt_fill(u32 *pte, u32 va), h_nt_flush(u32 va);
extern u32 nt_tbmiss[], nt_tbmiss_end[];
extern u32 s_bev(void);
extern void s_r128_exc(u32 *in, u32 *out), s_r128_noexc(u32 *in, u32 *out);
extern char s_r128_exc_i[];
typedef void (*ins_fn)(u32 *in, u32 *out);
extern void s_ins_ld(u32 *, u32 *), s_ins_lw(u32 *, u32 *), s_ins_lui(u32 *, u32 *), s_ins_addiu(u32 *, u32 *);
extern void s_ins_addu(u32 *, u32 *), s_ins_daddu(u32 *, u32 *), s_ins_or(u32 *, u32 *), s_ins_sll(u32 *, u32 *);
extern void s_ins_dsll32(u32 *, u32 *), s_ins_mfhi(u32 *, u32 *), s_ins_mfc0(u32 *, u32 *), s_ins_lq(u32 *, u32 *);
extern void s_ins_addu1(u32 *, u32 *);
typedef void (*mul_fn)(u32 *in, u32, u32, u32 *out);
extern void s_mul_mult(u32 *, u32, u32, u32 *), s_mul_mult3(u32 *, u32, u32, u32 *), s_mul_multu(u32 *, u32, u32, u32 *);
extern void s_mul_mult1(u32 *, u32, u32, u32 *), s_mul_div(u32 *, u32, u32, u32 *), s_mul_div1(u32 *, u32, u32, u32 *);
extern void s_mul_mthi(u32 *, u32, u32, u32 *), s_mul_madd(u32 *, u32, u32, u32 *);
extern u32 s_count_wr(u32);
extern u32 s_taglo_wr(u32), s_taghi_wr(u32);
extern void s_dmfc0_12(u32 *), s_dmfc0_14(u32 *), s_dmfc0_20(u32 *);
extern char s_dmfc0_12_i[], s_dmfc0_14_i[], s_dmfc0_20_i[];
#ifdef RESREG
extern void s_resreg_17(u32 *), s_resreg_18(u32 *), s_resreg_19(u32 *);
#endif
#ifdef CASE22
typedef void (*c22_fn)(int runs, u32 addr);
extern void c_dx_sync(int, u32), c_dx_before(int, u32), c_dx_none(int, u32);
extern void c_ix_sync(int, u32), c_ix_none(int, u32);
extern void c_hit_18(int, u32), c_hit_1a(int, u32), c_hit_0b(int, u32);
extern char c_iline[];
#endif

#define K0(f) ((typeof(&(f)))((u32)(f) | 0x80000000))

static u32 pages[4][1024] __attribute__((aligned(4096)));
static u32 pa[4];
static u32 hp[8] __attribute__((aligned(16))); /* hazard stub parameters */
static u32 nt_pte[2] __attribute__((aligned(16)));
static u32 nt_pt[2] __attribute__((aligned(16)));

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
	char line[512];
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
static u32 tot_hits[5];

/* vector stub i: count the entry, k1 = offset, jump to handler t */
static void install_vec(int i, u32 t)
{
	volatile u32 *v = (volatile u32 *)(0xa0000000 + vec_off[i]);
	u32 k = (u32)&exc_ctl | 0x80000000, h = CTL_HITS + 4 * i;
	t |= 0x80000000;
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

static void set_handler(void (*f)(void))
{
	int i;
	for (i = 0; i < 5; i++)
		install_vec(i, (u32)f);
	flush_all();
}

static void add_hits(void)
{
	int i;
	for (i = 0; i < 5; i++) {
		tot_hits[i] += exc_ctl.hits[i];
		exc_ctl.hits[i] = 0;
	}
}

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
	set_handler(exc_entry);
	MTC0(4, PTEBASE);
	exc_ctl.limit = 4;
}

static void leave(void)
{
	int i;
	add_hits();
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

/* print what is collected so far (user mode), then continue in kernel mode */
static void checkpoint(void)
{
	leave();
	flush_text();
	enter();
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
	printf("CP0PROBE2 PANIC n=%u ra=%08x sp=%08x vec=%03x\n", copy.n, panic_regs[0], panic_regs[1], panic_regs[2]);
	for (i = 0; i < copy.n && i < NLOG; i++) {
		struct exc_rec *r = &copy.log[i];
		printf("CP0PROBE2 PANIC %u: vec=%03x cause=%08x epc=%08x badv=%08x ehi=%08x ctx=%08x status=%08x eepc=%08x\n",
		       i, r->vec, r->cause, r->epc, r->badv, r->ehi, r->ctx, r->status, r->errorepc);
	}
	flush_text();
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
#define FL (LO_C3 | LO_D | LO_V | LO_G)

static void map(u32 hi, u32 lo0, u32 lo1)
{
	u32 e[4] = {0, hi, lo0, lo1};
	tlb_write(tA, e);
}
static void erase_idx(int i)
{
	u32 e[4] = {0, 0x80000000 + i * 0x2000, 0, 0};
	tlb_write(i, e);
}
static void erase(void) { erase_idx(tA); }

static void prep(u32 action)
{
	memset((void *)exc_ctl.log, 0, sizeof(exc_ctl.log));
	exc_ctl.n = 0;
	exc_ctl.fixed = 0;
	add_hits();
	exc_ctl.action = action;
	exc_ctl.limit = 4;
}
static void fill_pages(void)
{
	int i;
	for (i = 0; i < 1024; i++) {
		pages[0][i] = 0xa0000000 | i;
		pages[1][i] = 0xb1000000 | i;
		pages[2][i] = 0xc2000000 | i;
		pages[3][i] = 0xd3000000 | i;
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
static char *exc_s(char *b, int i, u32 want_epc)
{
	char e1[16];
	if (exc_ctl.n == 0) {
		strcpy(b, "no exc");
		return b;
	}
	struct exc_rec *r = &exc_ctl.log[i];
	u32 ec = (r->cause >> 2) & 31, bd = r->cause >> 31;
	int n = sprintf(b, "v%03x c%u bd%u epc=%s", r->vec, ec, bd, hx(e1, r->epc, want_epc));
	if (exc_ctl.n > 1)
		n += sprintf(b + n, " n=%u", exc_ctl.n);
	hits_s(b + n, 0);
	return b;
}

static void irq_line(const char *id, const char *what, u32 cause_after)
{
	char h[64];
	struct exc_rec *r = &exc_ctl.log[0];
	hits_s(h, 1);
	if (exc_ctl.n)
		out("%s %s: taken, v%03x c%u Cause=%08x IP=%02x Status=%08x n=%u;%s", id, what, r->vec, (r->cause >> 2) & 31,
		    r->cause, (r->cause >> 8) & 0xff, r->status, exc_ctl.n, h);
	else
		out("%s %s: not taken; Cause after=%08x (IP=%02x)", id, what, cause_after, (cause_after >> 8) & 0xff);
}

static void spin(u32 cycles)
{
	u32 c0 = MFC0(9);
	while (exc_ctl.n == 0 && MFC0(9) - c0 < cycles)
		;
}

/* waits until (Cause & bits); returns 0 on timeout */
static int wait_cause(u32 bits, u32 cycles)
{
	u32 c0 = MFC0(9);
	while (!(MFC0(13) & bits))
		if (MFC0(9) - c0 > cycles)
			return 0;
	return 1;
}

/* instruction offset of the first logged EPC from label m (both reduced to physical) */
static int epc_off(char *m)
{
	return (int)((exc_ctl.log[0].epc & 0x1fffffff) - ((u32)m & 0x1fffffff)) / 4;
}

/* histogram of small offsets */
#define HMAX 24
struct hist {
	u32 none, below, above, c[HMAX];
};
static void hist_add(struct hist *h, int off)
{
	if (off < 0)
		h->below++;
	else if (off >= HMAX)
		h->above++;
	else
		h->c[off]++;
}
static int hist_s(char *b, struct hist *h)
{
	int i, n = 0;
	if (h->none)
		n += sprintf(b + n, " none:%u", h->none);
	if (h->below)
		n += sprintf(b + n, " <0:%u", h->below);
	for (i = 0; i < HMAX; i++)
		if (h->c[i])
			n += sprintf(b + n, " %d:%u", i, h->c[i]);
	if (h->above)
		n += sprintf(b + n, " >=%d:%u", HMAX, h->above);
	return n;
}

static u32 base_status(void) { return MFC0(12) & ~(0xff00 | ST_IE | ST_EIE); }

/* ---- case 20: software interrupts (Cause.IP0/IP1) ---- */
static void case20(void)
{
	u32 st0 = MFC0(12), base = base_status();
	u32 c0 = MFC0(13);
	u32 r1 = K0(s_cause_wr)((c0 & ~ST_IM01) | ST_IM01);
	u32 r2 = K0(s_cause_wr)(c0 & ~ST_IM01);
	out("20a Cause=%08x; write |0300 reads %08x (IP1,IP0 stick: %u%u); write without 0300 reads %08x", c0, r1, (r1 >> 9) & 1,
	    (r1 >> 8) & 1, r2);
	u32 r3 = K0(s_cause_wr)(0xffffffff);
	u32 r4 = K0(s_cause_wr)(0);
	K0(s_cause_wr)(c0 & ~ST_IM01);
	out("20b Cause write ffffffff reads %08x, write 0 reads %08x: bits that follow the write %08x", r3, r4, r3 ^ r4);
	u32 s1 = K0(s_status_wr)(base | ST_IM01);
	out("20c Status write %08x (IM0|IM1) reads %08x: IM1,IM0 stick: %u%u", base | ST_IM01, s1, (s1 >> 9) & 1,
	    (s1 >> 8) & 1);
	static const struct {
		const char *id, *what;
		u32 bits;
	} tv[] = {
	    {"20d", "Cause.IP0|IP1 + IM0|IM1, IE=0 EIE=0", 0},
	    {"20e", "Cause.IP0|IP1 + IM0|IM1, IE only", ST_IE},
	    {"20f", "Cause.IP0|IP1 + IM0|IM1, EIE only", ST_EIE},
	    {"20g", "Cause.IP0|IP1 + IM0|IM1, IE+EIE", ST_IE | ST_EIE},
	};
	int i;
	for (i = 0; i < 4; i++) SUB(tv[i].id) {
		prep(ACT_RESUME);
		MTC0(13, MFC0(13) | ST_IM01);
		MTC0(12, base | ST_IM01 | tv[i].bits);
		spin(3000000);
		MTC0(12, base);
		u32 ca = MFC0(13);
		MTC0(13, ca & ~ST_IM01);
		irq_line(tv[i].id, tv[i].what, ca);
	}
	static const char *nid[2] = {"20h", "20i"};
	for (i = 1; i <= 2; i++) SUB(nid[i - 1]) {
		prep(ACT_RESUME);
		u32 ca = h_nt_swi(i, base | ST_IM01 | ST_IE | ST_EIE, base);
		MTC0(13, ca & ~ST_IM01);
		char what[64];
		sprintf(what, "NT KiRequestSoftwareInterrupt(%d) copy, IM0|IM1 IE+EIE", i);
		irq_line(nid[i - 1], what, ca);
	}
	MTC0(13, MFC0(13) & ~ST_IM01);
	MTC0(12, st0);
}

/* ---- case 21: CP0 hazards without sync.p ---- */
#define FOR_N for (it = 0; it < HAZ_N; it++)

static void case21_status(void)
{
	u32 base = base_status(), v1 = base ^ (ST_IE | ST_EIE | ST_EDI);
	u32 (*f[4])(u32) = {K0(h_st_0), K0(h_st_1), K0(h_st_2), K0(h_st_3)};
	char b[LB];
	int n = 0, k, it;
	u32 first = 0, firstw = 0;
	n += sprintf(b, "21a mtc0 Status,N nops,mfc0 Status (toggle IE|EIE|EDI, IM=0), bad/%d:", HAZ_N);
	for (k = 0; k < 4; k++) {
		u32 bad = 0;
		FOR_N {
			u32 v = (it & 1) ? v1 : base, r = f[k](v);
			if (r != v) {
				if (!bad && !first) {
					first = r;
					firstw = v;
				}
				bad++;
			}
		}
		n += sprintf(b + n, " n%d=%u", k, bad);
	}
	MTC0(12, base);
	if (first)
		sprintf(b + n, " (first bad read %08x want %08x)", first, firstw);
	out("%s", b);
}

/* p = {lo0, lo1, hi, idx, va, mask} */
static void hp_set(u32 lo0, u32 lo1, u32 hi, u32 va)
{
	hp[0] = lo0;
	hp[1] = lo1;
	hp[2] = hi;
	hp[3] = tA;
	hp[4] = va;
	hp[5] = 0;
}

static void case21_tlbload(void)
{
	u32 L0 = lo_of(pa[0], FL), L1 = lo_of(pa[1], FL), L2 = lo_of(pa[2], FL);
	u32 (*flo[3])(u32 *) = {K0(h_tlb_lo_0), K0(h_tlb_lo_1), K0(h_tlb_lo_2)};
	u32 (*fhi[3])(u32 *) = {K0(h_tlb_hi_0), K0(h_tlb_hi_1), K0(h_tlb_hi_2)};
	char b[LB];
	int n, k, it;
	fill_pages();
	n = sprintf(b, "21b EntryLo0 last,TLBWI,N nops,lw (PFN alternates) ok/bad/exc:");
	for (k = 0; k < 3; k++) {
		u32 ok = 0, bad = 0, ex = 0;
		map(VA_A, L2, L1);
		FOR_N {
			int odd = it & 1;
			hp_set(odd ? L2 : L0, L1, VA_A, VA_A + 0x10);
			prep(ACT_RESUME);
			u32 v = flo[k](hp);
			if (exc_ctl.n)
				ex++;
			else if (v == (odd ? pages[2][4] : pages[0][4]))
				ok++;
			else
				bad++;
		}
		n += sprintf(b + n, " n%d=%u/%u/%u", k, ok, bad, ex);
	}
	out("%s", b);
	n = sprintf(b, "21b EntryHi last,TLBWI,N nops,lw (VPN alternates) ok/bad/exc:");
	for (k = 0; k < 3; k++) {
		u32 ok = 0, bad = 0, ex = 0;
		map(VA_B, L0, L1);
		FOR_N {
			u32 va = (it & 1) ? VA_B : VA_A;
			hp_set(L0, L1, va, va + 0x10);
			prep(ACT_RESUME);
			u32 v = fhi[k](hp);
			if (exc_ctl.n)
				ex++;
			else if (v == pages[0][4])
				ok++;
			else
				bad++;
		}
		n += sprintf(b + n, " n%d=%u/%u/%u", k, ok, bad, ex);
	}
	out("%s", b);
	erase();
	MTC0(10, save_ehi);
}

static void case21_tlbins(void)
{
	u32 L0 = lo_of(pa[0], FL), L1 = lo_of(pa[1], FL), L2 = lo_of(pa[2], FL);
	u32 (*fr[3])(u32 *) = {K0(h_wr_r_0), K0(h_wr_r_1), K0(h_wr_r_2)};
	u32 (*fm[3])(u32 *) = {K0(h_r_mf_0), K0(h_r_mf_1), K0(h_r_mf_2)};
	u32 (*fp[3])(u32 *) = {K0(h_wr_p_0), K0(h_wr_p_1), K0(h_wr_p_2)};
	u32 (*fe[4])(u32) = {K0(h_ehi_p_0), K0(h_ehi_p_1), K0(h_ehi_p_2), K0(h_ehi_p_3)};
	u32 (*fi[3])(u32) = {K0(h_p_mf_0), K0(h_p_mf_1), K0(h_p_mf_2)};
	char b[LB];
	int n, k, it;
	u32 bad, last;

	n = sprintf(b, "21c TLBWI,N nops,TLBR,sync.p,mfc0 EntryLo0 (alternates) bad/%d:", HAZ_N);
	for (k = 0; k < 3; k++) {
		bad = 0;
		map(VA_A, L2, L1);
		FOR_N {
			u32 w = (it & 1) ? L2 : L0;
			hp_set(w, L1, VA_A, 0);
			if (fr[k](hp) != w)
				bad++;
		}
		n += sprintf(b + n, " n%d=%u", k, bad);
	}
	out("%s", b);

	n = sprintf(b, "21c TLBR,N nops,mfc0 EntryLo0 (reg preset to other value) bad/%d:", HAZ_N);
	for (k = 0; k < 3; k++) {
		bad = 0;
		map(VA_A, L0, L1);
		FOR_N {
			hp_set(0, 0x02000016, VA_A, 0);
			if (fm[k](hp) != L0)
				bad++;
		}
		n += sprintf(b + n, " n%d=%u", k, bad);
	}
	out("%s", b);

	n = sprintf(b, "21c TLBWI (VPN alternates),N nops,TLBP,sync.p,mfc0 Index bad/%d:", HAZ_N);
	for (k = 0; k < 3; k++) {
		bad = 0;
		last = 0;
		map(VA_B, L0, L1);
		FOR_N {
			u32 va = (it & 1) ? VA_B : VA_A;
			hp_set(L0, L1, va, 0);
			u32 r = fp[k](hp);
			if (r != (u32)tA) {
				bad++;
				last = r;
			}
		}
		n += sprintf(b + n, " n%d=%u", k, bad);
		if (bad)
			n += sprintf(b + n, "(%08x)", last);
	}
	out("%s", b);

	map(VA_A, L0, L1);
	n = sprintf(b, "21c mtc0 EntryHi (hit/miss alternates),N nops,TLBP,sync.p,mfc0 Index bad/%d:", HAZ_N);
	for (k = 0; k < 4; k++) {
		bad = 0;
		FOR_N {
			int hit = !(it & 1);
			u32 r = fe[k](hit ? VA_A : VA_C);
			if (hit ? r != (u32)tA : !(r & 0x80000000))
				bad++;
		}
		n += sprintf(b + n, " n%d=%u", k, bad);
	}
	out("%s", b);

	n = sprintf(b, "21c TLBP (hit, Index preset 5),N nops,mfc0 Index bad/%d:", HAZ_N);
	for (k = 0; k < 3; k++) {
		bad = 0;
		last = 0;
		FOR_N {
			u32 r = fi[k](VA_A);
			if (r != (u32)tA) {
				bad++;
				last = r;
			}
		}
		n += sprintf(b + n, " n%d=%u", k, bad);
		if (bad)
			n += sprintf(b + n, "(%08x)", last);
	}
	out("%s", b);
	erase();
	MTC0(10, save_ehi);
}

static void case21_irq(void)
{
	u32 base = base_status();
	struct hist h;
	char b[LB];
	int it, n;

	/* enable latency, timer: IP7 pending before the enable */
	memset(&h, 0, sizeof(h));
	MTC0(11, MFC0(9) + 2000);
	if (wait_cause(ST_IM7, 1000000)) {
		FOR_N {
			prep(ACT_RESUME);
			K0(h_irq_on)(base | ST_IM7 | ST_IE | ST_EIE, base);
			if (exc_ctl.n)
				hist_add(&h, epc_off(h_irq_on_m));
			else
				h.none++;
		}
		n = sprintf(b, "21d enable IE+EIE with IP7 pending: insns after mtc0 before IRQ (EPC-mtc0)/4:");
		hist_s(b + n, &h);
		out("%s", b);
	} else
		out("21d enable latency, timer: timeout (IP7 not pending)");
	MTC0(11, MFC0(9) - 1);

	/* enable latency, INTC vblank (IP2) */
	memset(&h, 0, sizeof(h));
	u32 m = *INTC_MASK;
	*INTC_MASK = m ^ 4;
	*INTC_STAT = 4;
	if (wait_cause(ST_IM2, 40000000)) {
		FOR_N {
			prep(ACT_RESUME);
			K0(h_irq_on)(base | ST_IM2 | ST_IE | ST_EIE, base);
			if (exc_ctl.n)
				hist_add(&h, epc_off(h_irq_on_m));
			else
				h.none++;
		}
		n = sprintf(b, "21d enable IE+EIE with IP2 (vblank) pending: (EPC-mtc0)/4:");
		hist_s(b + n, &h);
		out("%s", b);
	} else
		out("21d enable latency, vblank: timeout (IP2 not pending)");
	*INTC_STAT = 4;
	*INTC_MASK = *INTC_MASK ^ m;

	/* disable window: timer match swept across the disabling mtc0 */
	memset(&h, 0, sizeof(h));
	u32 pre = 0;
	FOR_N {
		prep(ACT_RESUME);
		u32 ca = K0(h_irq_off)(base | ST_IM7 | ST_IE | ST_EIE, base, it % 100);
		if (ca & ST_IM7)
			pre++;
		else if (exc_ctl.n)
			hist_add(&h, epc_off(h_irq_off_m));
		else
			h.none++;
	}
	MTC0(11, MFC0(9) - 1);
	n = sprintf(b, "21d disable: Compare=Count+k (k=0..99), IRQ EPC rel. to disabling mtc0 (>0 = taken after it): pre=%u",
	            pre);
	hist_s(b + n, &h);
	out("%s", b);
	MTC0(12, base);
}

static void case21_eret(void)
{
	u32 (*f[4])(void) = {h_eret_0, h_eret_1, h_eret_2, h_eret_nt};
	static const char *nm[4] = {"n0", "n1", "n2", "NT(Status,EPC,2 nops)"};
	char b[LB];
	int n, k, it;
	n = sprintf(b, "21e mtc0 EPC,N nops,ERET (old EPC preset) new/old/other:");
	for (k = 0; k < 4; k++) {
		u32 nw = 0, old = 0, oth = 0;
		FOR_N {
			prep(ACT_RESUME);
			u32 r = f[k]();
			if (exc_ctl.n == 0 && r == 2)
				nw++;
			else if (exc_ctl.n == 0 && r == 1)
				old++;
			else
				oth++;
		}
		n += sprintf(b + n, " %s=%u/%u/%u", nm[k], nw, old, oth);
	}
	out("%s", b);
}

static void case21_cu1(void)
{
	u32 (*fon[4])(void) = {h_cu_on_0, h_cu_on_1, h_cu_on_2, h_cu_on_a};
	u32 (*foff[4])(void) = {h_cu_off_0, h_cu_off_1, h_cu_off_2, h_cu_off_a};
	static const char *nm[4] = {"mtc1 n0", "mtc1 n1", "mtc1 n2", "add.s n0"};
	char b[LB];
	int n, k, it, on;
	for (on = 1; on >= 0; on--) {
		n = sprintf(b, "21f CU1 %s,N nops,FP insn ran/exc(code):", on ? "0->1" : "1->0");
		for (k = 0; k < 4; k++) {
			u32 ran = 0, ex = 0, code = 0;
			FOR_N {
				prep(ACT_RESUME);
				u32 r = (on ? fon[k] : foff[k])();
				if (exc_ctl.n) {
					ex++;
					code = (exc_ctl.log[0].cause >> 2) & 31;
				} else if (r == 1)
					ran++;
			}
			n += sprintf(b + n, " %s=%u/%u", nm[k], ran, ex);
			if (ex)
				n += sprintf(b + n, "(c%u)", code);
		}
		out("%s", b);
	}
}

static void case21_user(void)
{
	struct hist h;
	char b[LB];
	int it, n;
	u32 code = 0;
	if (!(MFC0(12) & ST_CU0)) {
		out("21g KSU->user: skipped (CU0=0)");
		return;
	}
	memset(&h, 0, sizeof(h));
	FOR_N {
		prep(ACT_RESUME);
		h_user();
		if (exc_ctl.n) {
			hist_add(&h, epc_off(h_user_m));
			code = (exc_ctl.log[0].cause >> 2) & 31;
		} else
			h.none++;
	}
	n = sprintf(b, "21g mtc0 Status KSU=user, then 6x lw 0x80000000: faulting insn (EPC-mtc0)/4, code c%u:", code);
	hist_s(b + n, &h);
	out("%s", b);
}

static void case21_nt(void)
{
	u32 L0 = lo_of(pa[0], FL), L1 = lo_of(pa[1], FL), L2 = lo_of(pa[2], FL);
	int it;
	u32 e[4];
	fill_pages();
	SUB("21h") {
		/* tlbwi path: VA_A already in entry 47; Wired=47, so a TLBWR also lands at 47 (no duplicate) */
		u32 ok = 0, bad = 0, ex = 0, at = 0;
		u32 pre[4] = {0, VA_A, L2, L1};
		erase();
		MTC0(6, 47);
		tlb_write(47, pre);
		FOR_N {
			int odd = it & 1;
			nt_pte[0] = odd ? L2 : L0;
			nt_pte[1] = L1;
			MTC0(10, VA_C);
			MTC0(5, 0);
			prep(ACT_RESUME);
			u32 v = K0(h_nt_fill)(nt_pte, VA_A);
			if (exc_ctl.n)
				ex++;
			else if (v == (odd ? pages[2][4] : pages[0][4]))
				ok++;
			else
				bad++;
			tlb_read(47, e);
			if ((e[1] & ~0x1fffu) == VA_A && e[2] == nt_pte[0])
				at++;
		}
		out("21h NT KeFillEntryTb copy, entry present at 47 (TLBP hit, TLBWI), lw after return: ok=%u bad=%u exc=%u; "
		    "entry 47 updated %u/%d",
		    ok, bad, ex, at, HAZ_N);
		/* tlbwr path: VA_A not mapped, Wired=47 */
		ok = bad = ex = at = 0;
		u32 other = 0;
		FOR_N {
			erase();
			erase_idx(47);
			nt_pte[0] = (it & 1) ? L2 : L0;
			nt_pte[1] = L1;
			MTC0(10, VA_C);
			MTC0(5, 0);
			prep(ACT_RESUME);
			u32 v = K0(h_nt_fill)(nt_pte, VA_A);
			if (exc_ctl.n)
				ex++;
			else if (v == ((it & 1) ? pages[2][4] : pages[0][4]))
				ok++;
			else
				bad++;
			tlb_read(47, e);
			if ((e[1] & ~0x1fffu) == VA_A)
				at++;
			else
				other++;
		}
		erase_idx(47);
		tlb_write(47, save_tlb[47]);
		MTC0(6, save_wired);
		out("21h NT KeFillEntryTb copy, entry absent (TLBP miss, TLBWR, Wired=47): ok=%u bad=%u exc=%u; at 47: %u, "
		    "elsewhere: %u",
		    ok, bad, ex, at, other);
		erase();
		MTC0(10, save_ehi);
	}
	SUB("21i") {
		u32 refill = 0, inval = 0, none = 0, oth = 0, cleared = 0;
		FOR_N {
			map(VA_A, L0, L1);
			MTC0(10, VA_C);
			prep(ACT_RESUME);
			K0(h_nt_flush)(VA_A);
			struct exc_rec *r = &exc_ctl.log[0];
			u32 ec = (r->cause >> 2) & 31;
			if (!exc_ctl.n)
				none++;
			else if (r->vec == 0 && ec == 2)
				refill++;
			else if (r->vec == 0x180 && ec == 2)
				inval++;
			else
				oth++;
			tlb_read(tA, e);
			if (e[1] >= 0x80000000 && !((e[2] | e[3]) & LO_V))
				cleared++;
		}
		out("21i NT KiFlushSingleTb copy, then lw: refill(want)=%u invalid=%u no-exc=%u other=%u; entry cleared %u/%d",
		    refill, inval, none, oth, cleared, HAZ_N);
		erase();
		MTC0(5, 0);
		MTC0(10, save_ehi);
	}
	SUB("21j") {
		u32 B = (u32)nt_pt, VT = B << 10;
		if (B >= 0x200000 || (B & 7) || tlb_find(save_tlb, VT, 0) >= 0 || tlb_find(save_tlb, VT + 0x1000, 0) >= 0) {
			out("21j NT TB miss handler: skipped (page table at %08x gives VA %08x, not usable)", B, VT);
		} else {
			u32 ok = 0, bad = 0, ex = 0, i, wd = 0;
			u32 base = base_status();
			nt_pt[0] = L0;
			nt_pt[1] = L1;
			volatile u32 *v0 = (volatile u32 *)0xa0000000;
			for (i = 0; i < (u32)(nt_tbmiss_end - nt_tbmiss); i++)
				v0[i] = nt_tbmiss[i];
			flush_all();
			MTC0(4, 0);
			MTC0(6, 47);
			FOR_N {
				int odd = it & 1;
				erase_idx(47);
				prep(ACT_IRQRESUME);
				MTC0(11, MFC0(9) + 30000000);
				MTC0(12, base | ST_IM7 | ST_IE | ST_EIE);
				u32 v = s_lw(VT + (odd ? 0x1010 : 0x10));
				MTC0(12, base);
				if (exc_ctl.n) {
					ex++;
					if (exc_ctl.log[0].vec == 0x200) {
						wd++;
						break;
					}
				} else if (v == (odd ? pages[1][4] : pages[0][4]))
					ok++;
				else
					bad++;
			}
			MTC0(11, MFC0(9) - 1);
			u32 taglo = MFC0(28);
			erase_idx(47);
			tlb_write(47, save_tlb[47]);
			MTC0(6, save_wired);
			MTC0(4, PTEBASE);
			install_vec(0, (u32)exc_entry);
			flush_all();
			out("21j NT KiTbMissStartAddress3.x copy at 0x80000000 (Context base 0, PTEs at %08x, VA %08x): "
			    "ok=%u bad=%u exc=%u watchdog=%u; TagLo after=%08x",
			    B, VT, ok, bad, ex, wd, taglo);
		}
	}
}

static void case21(void)
{
	SUB("21a") case21_status();
	SUB("21b") case21_tlbload();
	SUB("21c") case21_tlbins();
	SUB("21d") case21_irq();
	SUB("21e") case21_eret();
	SUB("21f") case21_cu1();
	SUB("21g") case21_user();
	case21_nt();
}

/* ---- case 22: CACHE without barriers (separate build, may hang) ---- */
#ifdef CASE22
static u8 c22_line[64] __attribute__((aligned(64)));

static void progress(const char *fmt, ...)
{
	char line[200];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(line, sizeof(line), fmt, ap);
	va_end(ap);
	leave();
	printf("%s\n", line);
	enter();
}

static void case22(void)
{
	static const struct {
		char id;
		const char *what;
		c22_fn f;
		int arg; /* 0: none, 1: data line, 2: code line */
	} v[] = {
	    {'a', "D index WBINV 0x14, sync.l after each op (control)", c_dx_sync, 0},
	    {'b', "D index WBINV 0x14, sync.l once before each pass", c_dx_before, 0},
	    {'c', "D index WBINV 0x14, no sync", c_dx_none, 0},
	    {'d', "I index INV 0x07, sync.p after each op (control)", c_ix_sync, 0},
	    {'e', "I index INV 0x07, no sync", c_ix_none, 0},
	    {'f', "DHWBIN 0x18 on one line, no sync", c_hit_18, 1},
	    {'g', "DHIN 0x1a on one line, no sync", c_hit_1a, 1},
	    {'h', "IHIN 0x0b on one code line, no sync", c_hit_0b, 2},
	};
	int i, k1;
	for (k1 = 0; k1 < 2; k1++)
		for (i = 0; i < 8; i++) {
			char id[4] = {'2', '2', (char)(v[i].id + 8 * k1), 0};
			if (skip(id))
				continue;
			u32 fa = (u32)v[i].f;
			if (k1)
				fa = va2pa(fa) | 0xa0000000;
			u32 arg = v[i].arg == 1 ? (u32)c22_line : v[i].arg == 2 ? (u32)c_iline : 0;
			progress("%s start: %s, from %s, %d runs", id, v[i].what, k1 ? "kseg1 (uncached)" : "cached code",
			         C22_RUNS);
			prep(ACT_RESUME);
			u32 t0 = MFC0(9);
			((c22_fn)fa)(C22_RUNS, arg);
			u32 t1 = MFC0(9);
			flush_all();
			out("%s %s, from %s: done, %u runs, %u cycles; %s", id, v[i].what, k1 ? "kseg1" : "cached", C22_RUNS,
			    t1 - t0, exc_ctl.n ? "EXCEPTION" : "no exc");
			checkpoint();
		}
}
#else
static void case22(void) { out("22 skipped: build with CASE22=1 (cp0probe2-cache.elf)"); }
#endif

/* ---- case 23: BEV and ROM vectors ---- */
static void case23(void)
{
	u32 r = K0(s_bev)();
	out("23a Status |= BEV: reads %08x, BEV sticks: %s; BEV at entry: %u", r, (r & ST_BEV) ? "yes" : "no",
	    (save_kstatus & ST_BEV) ? 1 : 0);
	static const struct {
		u32 a;
		const char *what;
	} rv[] = {
	    {0xbfc00200, "TLB refill"}, {0xbfc00280, "counter"}, {0xbfc00300, "debug"},
	    {0xbfc00380, "common"},     {0xbfc00400, "interrupt"},
	};
	int i;
	for (i = 0; i < 5; i++) {
		volatile u32 *p = (volatile u32 *)rv[i].a;
		out("23b ROM %08x (BEV %s): %08x %08x %08x %08x", rv[i].a, rv[i].what, p[0], p[1], p[2], p[3]);
	}
	out("23d EE kernel words at 80000000/080/100/180/200: %08x %08x %08x %08x %08x", save_vec[0], save_vec[0x80 / 4],
	    save_vec[0x100 / 4], save_vec[0x180 / 4], save_vec[0x200 / 4]);
}

/* ---- case 24: 128-bit register state ---- */
static u32 r_in[48] __attribute__((aligned(16)));
static u32 r_ex[48] __attribute__((aligned(16)));
static u32 r_nx[48] __attribute__((aligned(16)));
static const char *rnames[10] = {"t0", "t1", "t4", "t5", "s0", "s1", "k0", "k1", "HI", "LO"};

static void r128_line(const char *id, const char *what)
{
	char b[LB];
	int n = sprintf(b, "%s %s:", id, what), i;
	for (i = 0; i < 10; i++) {
		u32 *x = r_ex + 4 * i, *y = r_nx + 4 * i;
		int lo = x[0] == y[0] && x[1] == y[1], hi = x[2] == y[2] && x[3] == y[3];
		n += sprintf(b + n, " %s%s", rnames[i], lo && hi ? "=" : !lo && !hi ? ":LU" : !hi ? ":U" : ":L");
	}
	n += sprintf(b + n, " SA%s(%x/%x)", r_ex[40] == r_nx[40] ? "=" : ":X", r_nx[40], r_ex[40]);
	out("%s", b);
	for (i = 0; i < 10; i++) {
		u32 *x = r_ex + 4 * i, *y = r_nx + 4 * i;
		if (memcmp(x, y, 16))
			out("%s  %s no-exc %08x_%08x_%08x_%08x after break %08x_%08x_%08x_%08x", id, rnames[i], y[3], y[2], y[1],
			    y[0], x[3], x[2], x[1], x[0]);
	}
}

static const char *up_class(const u32 *r, const u32 *old, const u32 *src)
{
	if (r[2] == old[2] && r[3] == old[3])
		return "upper kept";
	if (r[2] == 0 && r[3] == 0)
		return "upper zeroed";
	if (src && r[2] == src[2] && r[3] == src[3])
		return "upper from rs";
	if (r[2] == 0xffffffff && r[3] == 0xffffffff)
		return "upper all ones";
	return "upper other";
}

static void case24(void)
{
	int i;
	for (i = 0; i < 40; i++)
		r_in[i] = ((0xa0 + i / 4) << 24) | ((i & 3) << 16) | 0x5a5a;
	r_in[40] = 0x48;
	SUB("24a") {
		prep(ACT_RESUME);
		s_r128_noexc(r_in, r_nx);
		u32 same = !memcmp(r_in, r_nx, 160);
		out("24a no exception: 10 regs read back as written: %s; SA wrote %x reads %x", same ? "yes" : "NO", r_in[40],
		    r_nx[40]);
		if (!same)
			for (i = 0; i < 10; i++)
				if (memcmp(r_in + 4 * i, r_nx + 4 * i, 16))
					out("24a  %s wrote %08x_%08x_%08x_%08x read %08x_%08x_%08x_%08x", rnames[i], r_in[4 * i + 3],
					    r_in[4 * i + 2], r_in[4 * i + 1], r_in[4 * i], r_nx[4 * i + 3], r_nx[4 * i + 2],
					    r_nx[4 * i + 1], r_nx[4 * i]);
	}
	SUB("24b") {
		prep(ACT_RESUME);
		s_r128_exc(r_in, r_ex);
		char e[96];
		out("24b break: %s", exc_s(e, 0, (u32)s_r128_exc_i));
		r128_line("24b", "break, handler saves t0-t3 with sq/lq (= kept, U upper64 changed, L lower64)");
	}
	SUB("24c") {
		set_handler(exc_entry64);
		prep(ACT_RESUME);
		s_r128_exc(r_in, r_ex);
		set_handler(exc_entry);
		r128_line("24c", "break, handler saves t0-t3 with sd/ld (NT style)");
	}
	SUB("24d") {
		static u32 in[20] __attribute__((aligned(16))) = {
		    0x12121212, 0x34343434, 0x56565656, 0x78787878, /* $12 */
		    0x40000000, 0x9abcdef0, 0xaaaa5555, 0xbbbb6666, /* $13 */
		    0x11112222, 0x33334444, 0x55556666, 0x77778888, /* HI, HI1 */
		    0x9999aaaa, 0xbbbbcccc, 0xddddeeee, 0xffff0000, /* LO, LO1 */
		    0x87654321, 0x0fedcba9, 0xcccccccc, 0xdddddddd, /* mem */
		};
		static u32 o[4] __attribute__((aligned(16)));
		static const struct {
			const char *nm;
			ins_fn f;
			int src;
		} t[] = {
		    {"ld $12,mem", s_ins_ld, 0},        {"lw $12,mem", s_ins_lw, 0},
		    {"lui $12,0x8000", s_ins_lui, 0},   {"addiu $12,$0,-1", s_ins_addiu, 0},
		    {"addu $12,$13,$13 (=80000000)", s_ins_addu, 1}, {"daddu $12,$13,$0", s_ins_daddu, 1},
		    {"or $12,$13,$0", s_ins_or, 1},     {"sll $12,$13,1", s_ins_sll, 1},
		    {"dsll32 $12,$13,0", s_ins_dsll32, 1}, {"mfhi $12", s_ins_mfhi, 0},
		    {"mfc0 $12,PRId", s_ins_mfc0, 0},   {"lq $12,mem (control)", s_ins_lq, 0},
		    {"addu $12,$12,$0", s_ins_addu1, 0},
		};
		for (i = 0; i < (int)(sizeof(t) / sizeof(t[0])); i++) {
			t[i].f(in, o);
			out("24d %s: $12=%08x_%08x_%08x_%08x %s", t[i].nm, o[3], o[2], o[1], o[0],
			    up_class(o, in, t[i].src ? in + 4 : 0));
		}
	}
	SUB("24e") {
		static u32 in[20] __attribute__((aligned(16))) = {
		    0x12121212, 0x34343434, 0x56565656, 0x78787878, /* $12 */
		    0, 0, 0, 0,
		    0x11112222, 0x33334444, 0x55556666, 0x77778888, /* HI, HI1 */
		    0x9999aaaa, 0xbbbbcccc, 0xddddeeee, 0xffff0000, /* LO, LO1 */
		    0x12345678, 9, 0, 0,                            /* $5, $6 */
		};
		static u32 o[12] __attribute__((aligned(16)));
		static const struct {
			const char *nm;
			mul_fn f;
		} t[] = {
		    {"mult $5,$6", s_mul_mult},   {"mult $12,$5,$6", s_mul_mult3}, {"multu $5,$6", s_mul_multu},
		    {"mult1 $5,$6", s_mul_mult1}, {"div $5,$6", s_mul_div},        {"div1 $5,$6", s_mul_div1},
		    {"mthi $5", s_mul_mthi},      {"madd $5,$6", s_mul_madd},
		};
		out("24e before: HI=%08x%08x HI1=%08x%08x LO=%08x%08x LO1=%08x%08x; $5=%08x $6=%08x", in[9], in[8], in[11],
		    in[10], in[13], in[12], in[15], in[14], in[16], in[17]);
		for (i = 0; i < (int)(sizeof(t) / sizeof(t[0])); i++) {
			t[i].f(in, 0, 0, o);
			out("24e %s: HI=%08x%08x HI1=%08x%08x LO=%08x%08x LO1=%08x%08x $12=%08x%08x", t[i].nm, o[1], o[0], o[3], o[2],
			    o[5], o[4], o[7], o[6], o[9], o[8]);
		}
	}
}

/* ---- case 25: timers ---- */
#define T_REG(t, r) ((volatile u32 *)(0x10000000 + 0x800 * (t) + 0x10 * (r)))
#define T_COUNT 0
#define T_MODE  1
#define T_COMP  2
#define T_HOLD  3

static void case25(void)
{
	u32 base = base_status();
	int i;
	SUB("25a") {
		int got = 0, dmin = 0x7fffffff, dmax = -0x7fffffff;
		u32 vec = 0;
		for (i = 0; i < 8; i++) {
			prep(ACT_RESUME);
			u32 cmp = MFC0(9) + 100000;
			MTC0(11, cmp);
			MTC0(12, base | ST_IM7 | ST_IE | ST_EIE);
			spin(3000000);
			MTC0(12, base);
			if (exc_ctl.n) {
				int d = (int)(exc_ctl.cnt - cmp);
				got++;
				vec = exc_ctl.log[0].vec;
				if (d < dmin)
					dmin = d;
				if (d > dmax)
					dmax = d;
			}
		}
		MTC0(11, MFC0(9) - 1);
		if (got)
			out("25a timer IRQ taken %d/8 at v%03x; Count at handler entry - Compare = %d..%d cycles "
			    "(after 9 stub + 6 handler insns)",
			    got, vec, dmin, dmax);
		else
			out("25a timer IRQ: not taken in 8 runs");
	}
	SUB("25b") {
		u32 c1, c2, c3, c4, c5;
		MTC0(11, MFC0(9) + 1000);
		int ok1 = wait_cause(ST_IM7, 1000000);
		c1 = MFC0(13);
		MTC0(9, MFC0(9));
		c2 = MFC0(13);
		MTC0(11, MFC0(11));
		c3 = MFC0(13);
		MTC0(11, MFC0(9) + 1000);
		int ok2 = wait_cause(ST_IM7, 1000000);
		c4 = MFC0(13);
		MTC0(11, MFC0(9) + 0x40000000);
		c5 = MFC0(13);
		out("25b IP7 after match=%u%s; after Count write=%u; after Compare rewrite same value=%u; "
		    "match again=%u%s; after Compare write new value=%u",
		    (c1 >> 15) & 1, ok1 ? "" : "(timeout)", (c2 >> 15) & 1, (c3 >> 15) & 1, (c4 >> 15) & 1,
		    ok2 ? "" : "(timeout)", (c5 >> 15) & 1);
	}
	SUB("25c") {
		u32 c0 = MFC0(9);
		u32 r = K0(s_count_wr)(0x12345678);
		u32 c1 = MFC0(9);
		for (i = 0; i < 1000; i++)
			__asm__ volatile("nop");
		u32 r2 = MFC0(9);
		MTC0(9, c0 + (r2 - 0x12345678) + 40);
		out("25c Count write 12345678: reads %08x at once, %08x next, +%u after 1000-nop loop; restored", r, c1,
		    r2 - c1);
	}
	SUB("25d") {
		for (i = 0; i < 4; i++) {
			u32 md = *T_REG(i, T_MODE), cp = *T_REG(i, T_COMP), hd = i < 2 ? *T_REG(i, T_HOLD) : 0;
			u32 k0 = *T_REG(i, T_COUNT), c = MFC0(9);
			while (MFC0(9) - c < 300000)
				;
			u32 k1 = *T_REG(i, T_COUNT);
			out("25d T%d: MODE=%08x COMP=%08x HOLD=%08x COUNT %u -> %u in 300000 CPU cycles", i, md, cp, hd, k0, k1);
		}
	}
	SUB("25e") {
		int t = -1;
		for (i = 0; i < 2; i++)
			if (!(*T_REG(i, T_MODE) & 0x80)) {
				t = i;
				break;
			}
		if (t < 0) {
			out("25e skipped: T0 and T1 both counting (in use)");
			return;
		}
		u32 b = 9 + t, bit = 1u << b, mfull = *INTC_MASK;
		u32 m0 = (*INTC_MASK >> b) & 1;
		*INTC_MASK = bit;
		u32 m1 = (*INTC_MASK >> b) & 1;
		*INTC_MASK = bit;
		u32 m2 = (*INTC_MASK >> b) & 1;
		out("25e INTC_MASK write 1<<%u: bit %u -> %u -> %u (%s)", b, m0, m1, m2,
		    m1 != m0 && m2 == m0 ? "toggles on write 1" : "no toggle");
		u32 smode = *T_REG(t, T_MODE), scomp = *T_REG(t, T_COMP), scount = *T_REG(t, T_COUNT);
		*T_REG(t, T_MODE) = 0xc00;
		*T_REG(t, T_COUNT) = 0;
		*T_REG(t, T_COMP) = 0x4000;
		*INTC_STAT = bit;
		*INTC_MASK = *INTC_MASK ^ bit; /* mask = only bit b */
		u32 monly = *INTC_MASK;
		prep(ACT_RESUME);
		*T_REG(t, T_MODE) = 0xc00 | 0x100 | 0x80; /* clear flags, CMPE, CUE, BUSCLK */
		MTC0(12, base | ST_IM2 | ST_IE | ST_EIE);
		spin(10000000);
		MTC0(12, base);
		u32 md1 = *T_REG(t, T_MODE);
		*T_REG(t, T_MODE) = md1 & ~(0x80u | 0xc00u); /* stop, keep flags */
		u32 md1b = *T_REG(t, T_MODE);
		u32 s1 = (*INTC_STAT >> b) & 1;
		char id[48];
		sprintf(id, "T%d COMP=0x4000 IRQ, INTC_MASK=%04x, IM2 IE+EIE", t, monly);
		irq_line("25e", id, MFC0(13));
		*INTC_STAT = 0;
		u32 s_w0 = (*INTC_STAT >> b) & 1;
		*INTC_STAT = bit;
		u32 s2 = (*INTC_STAT >> b) & 1;
		u32 c = MFC0(9);
		while (MFC0(9) - c < 1000)
			;
		u32 s2b = (*INTC_STAT >> b) & 1;
		*T_REG(t, T_MODE) = (md1b & ~0xc00u) | 0x400;
		u32 md2 = *T_REG(t, T_MODE);
		u32 s3 = (*INTC_STAT >> b) & 1;
		out("25e after IRQ: INTC_STAT bit=%u MODE=%08x (stopped %08x, EQUF=%u); write 0 to INTC_STAT -> bit %u; "
		    "write 1 -> %u, 1000 cycles later %u; MODE write EQUF=1 -> MODE=%08x EQUF=%u, INTC_STAT bit %u",
		    s1, md1, md1b, (md1b >> 10) & 1, s_w0, s2, s2b, md2, (md2 >> 10) & 1, s3);
		*T_REG(t, T_MODE) = 0xc00;
		*T_REG(t, T_COMP) = scomp;
		*T_REG(t, T_COUNT) = scount;
		*T_REG(t, T_MODE) = smode & ~0xc00u;
		*INTC_STAT = bit;
		*INTC_MASK = *INTC_MASK ^ mfull;
	}
}

/* ---- case 26: memory layout ---- */
static void case26(void)
{
	char map_s[40];
	int mb, nfail = 0;
	u32 first = 0, fv = 0;
	SUB("26a") {
		for (mb = 0; mb < 32; mb++) {
			volatile u32 *p = (volatile u32 *)(0xa0000000 + (mb << 20) + 0x80000);
			if (mb < 2) {
				(void)*p;
				map_s[mb] = 'r';
				continue;
			}
			u32 v = *p, w1 = 0x5aa5c33c ^ mb, w2 = ~w1;
			*p = w1;
			u32 r1 = *p;
			*p = w2;
			u32 r2 = *p;
			*p = v;
			u32 r3 = *p;
			int ok = r1 == w1 && r2 == w2 && r3 == v;
			map_s[mb] = ok ? 'w' : 'X';
			if (!ok && !nfail++) {
				first = (u32)p;
				fv = r1;
			}
		}
		map_s[32] = 0;
		out("26a RAM via kseg1, word at +0x80000 of each MB 0-31 (r=read only, w=rw ok, X=fail): %s", map_s);
		if (nfail)
			out("26a %d fails, first at %08x read %08x", nfail, first, fv);
	}
	SUB("26c") {
		volatile u32 *r = (volatile u32 *)0xbfc00000;
		out("26c BIOS ROM bfc00000: %08x %08x %08x %08x", r[0], r[1], r[2], r[3]);
	}
	SUB("26b") {
		checkpoint();
		volatile u32 *lo = (volatile u32 *)0xa0480000;
		u32 hi = 0xa2480000, v = *lo;
		char e1[96], e2[96];
		*lo = 0x13572468;
		prep(ACT_RESUME);
		u32 h1 = s_lw(hi);
		exc_s(e1, 0, (u32)s_lw_i);
		*lo = 0x8642aced;
		prep(ACT_RESUME);
		u32 h2 = s_lw(hi);
		exc_s(e2, 0, (u32)s_lw_i);
		*lo = v;
		out("26b 32 MB mirror: wrote 13572468/8642aced at %08x, read %08x/%08x at %08x (%s; %s): %s", (u32)lo, h1, h2,
		    hi, e1, e2, h1 == 0x13572468 && h2 == 0x8642aced ? "mirror" : "no mirror");
	}
}

/* ---- case 27: other cheap checks ---- */
static void case27(void)
{
	char b[LB];
	out("27a TagLo write ffffffff/12345678/c0123458 reads %08x/%08x/%08x; TagHi reads %08x/%08x/%08x",
	    K0(s_taglo_wr)(0xffffffff), K0(s_taglo_wr)(0x12345678), K0(s_taglo_wr)(0xc0123458), K0(s_taghi_wr)(0xffffffff),
	    K0(s_taghi_wr)(0x12345678), K0(s_taghi_wr)(0xc0123458));
	static const struct {
		int reg;
		void (*f)(u32 *);
		char *ip;
	} d[] = {{12, s_dmfc0_12, s_dmfc0_12_i}, {14, s_dmfc0_14, s_dmfc0_14_i}, {20, s_dmfc0_20, s_dmfc0_20_i}};
	int n = sprintf(b, "27b dmfc0 (NT KiXTbMiss reads XContext with it):"), i;
	for (i = 0; i < 3; i++) {
		u32 o[2];
		prep(ACT_RESUME);
		d[i].f(o);
		if (exc_ctl.n)
			n += sprintf(b + n, " $%d:c%u%s", d[i].reg, (exc_ctl.log[0].cause >> 2) & 31,
			             exc_ctl.log[0].epc == (u32)d[i].ip ? "" : "?");
		else
			n += sprintf(b + n, " $%d:%08x_%08x", d[i].reg, o[1], o[0]);
	}
	out("%s", b);
#ifdef RESREG
	{
		void (*f[3])(u32 *) = {K0(s_resreg_17), K0(s_resreg_18), K0(s_resreg_19)};
		for (i = 0; i < 3; i++) {
			u32 o[3];
			f[i](o);
			out("27c write Config^0x1000 (%08x) to reg %d: Config after=%08x, reg %d reads %08x; Config now %08x",
			    o[0] ^ 0x1000, 17 + i, o[1], 17 + i, o[2], MFC0(16));
		}
	}
#else
	out("27c skipped: build RESREG=1 (writes CP0 regs 17-19, which NT uses as LLAddr/WatchLo/WatchHi)");
#endif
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
	scr_printf("cp0probe2 page %d/%d", pg + 1, pages);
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
static const struct {
	int n;
	case_fn f;
} cases[] = {{20, case20}, {21, case21}, {23, case23}, {24, case24},
             {25, case25}, {27, case27}, {26, case26}, {22, case22}};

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
	sio_puts("CP0PROBE2 PREFLIGHT 0123456789012345678901234567890123456789\n");
	t1 = MFC0(9);
	pf_out();
	printf("PF 8 sio ok, 60 chars took %u counts\n", t1 - t0);
	enter();
	leave();
	printf("PF 9 enter+leave ok\n");
}
#endif

int main(void)
{
	int k, row = ROW0 + 1, pg = 0, pages;
	user_status = MFC0(12);
	init_scr();
	scr_setCursor(0);
	scr_setXY(COL0, ROW0);
	scr_printf("cp0probe2: running cases");
#ifdef PREFLIGHT
	preflight();
#endif
	enter();
	kernel_status = save_kstatus;
	choose_index();
	out("CP0PROBE2 BEGIN mask=%08x test index %d, pages PA %08x %08x %08x %08x", CASE_MASK, tA, pa[0], pa[1], pa[2],
	    pa[3]);
	out("20s Status user=%08x kernel=%08x", user_status, kernel_status);
	leave();
	flush_text();
	for (k = 0; k < (int)(sizeof(cases) / sizeof(cases[0])); k++) {
		int c = cases[k].n;
		if (!(CASE_MASK & (1u << c)))
			continue;
		scr_setXY(COL0, row);
		scr_printf("case %d...", c);
		printf("CP0PROBE2 CASE %d\n", c);
		enter();
		outs("CP0PROBE2 CASE %d", c);
		cases[k].f();
		leave();
		scr_printf(" done");
		row++;
		flush_text();
	}
	enter();
	out("23c vector entries over all cases: 080=%u 100=%u (000=%u 180=%u 200=%u)", tot_hits[1], tot_hits[2], tot_hits[0],
	    tot_hits[3], tot_hits[4]);
	out("CP0PROBE2 END");
	leave();
	flush_text();
	pad_start();
	wrap_rows();
	pages = (nrows + ROWS - 2) / (ROWS - 1);
	/* pages of the result text, forever */
	for (;;) {
		sio_puts("CP0PROBE2 PAGE\n");
		show_page(pg, pages);
		pg = (pg + wait_page() + pages) % pages;
	}
	return 0;
}
