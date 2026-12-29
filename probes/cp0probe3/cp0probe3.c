/* cp0probe3: third set of R5900 measurements for the NT port (cases 30-37). */
#include <kernel.h>
#include <sifrpc.h>
#include <loadfile.h>
#include <libpad.h>
#include <debug.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "probe.h"
#include "loopgen.h"

#ifndef CASE_MASK
#define CASE_MASK 0xff /* bit (case - 30) */
#endif
#define LB 512 /* line buffer */

#ifndef PAGE_SECS
#define PAGE_SECS 15
#endif
#ifndef FAIL_CAP
#define FAIL_CAP 12 /* failing configurations printed per group */
#endif

struct exc_ctl exc_ctl __attribute__((aligned(64)));
_Static_assert(__builtin_offsetof(struct exc_ctl, hits) == CTL_HITS, "CTL_HITS");
_Static_assert(__builtin_offsetof(struct exc_ctl, cnt) == CTL_CNT, "CTL_CNT");
_Static_assert(__builtin_offsetof(struct exc_ctl, log) == CTL_LOG, "CTL_LOG");
_Static_assert(__builtin_offsetof(struct exc_ctl, wd) == CTL_WD, "CTL_WD");
_Static_assert(__builtin_offsetof(struct exc_ctl, intcack) == CTL_INTCACK, "CTL_INTCACK");

#define MFC0(r) ({ u32 _v; __asm__ volatile("mfc0 %0, $" #r : "=r"(_v)); _v; })
#define MTC0(r, v) __asm__ volatile("mtc0 %0, $" #r "\n\tsync.p" ::"r"((u32)(v)))

#define ST_IE   0x00000001
#define ST_EXL  0x00000002
#define ST_KSU_USER 0x00000010
#define ST_EIE  0x00010000
#define ST_EDI  0x00020000
#define ST_TS   0x00200000
#define ST_BEV  0x00400000
#define ST_CU0  0x10000000
#define ST_CU1  0x20000000
#define ST_CU2  0x40000000
#define ST_CU3  0x80000000
#define ST_IM2  0x00000400
#define ST_IM7  0x00008000
#define CFG_BPE 0x00001000 /* R5900 Config bit 12 (frno7 Linux mipsregs.h: R5900_CONF_BPE) */

#define INTC_STAT ((volatile u32 *)0x1000f000)
#define INTC_MASK ((volatile u32 *)0x1000f010)
#define SIO_ISR   ((volatile u32 *)0x1000f130)
#define SIO_TX    ((volatile u8 *)0x1000f180)

#define VA_A 0x40000000u /* test mapping */
#define PTEBASE 0xff800000u

/* asm */
extern void flush_all(void), s_bfh(void);
extern void tlb_read(int idx, u32 *e);
extern void tlb_write(int idx, const u32 *e);
extern void exc_entry(void);
extern u32 s_lw(u32 a), s_sw(u32 a, u32 v);
extern u32 s_status_wr(u32), s_config_wr(u32);
extern void lt_run(void);
extern u32 lt_in[32], lt_out[32], lt_par[4];
extern void s_rd16_19(u32 *);
extern u32 s_resw_17(u32, u32 *), s_resw_18(u32, u32 *), s_resw_19(u32, u32 *);
extern u32 s_cp0_wr(u32), s_cp1_wr(u32), s_cp2_wr(u32), s_cp3_wr(u32), s_cp4_wr(u32), s_cp5_wr(u32), s_cp6_wr(u32);
extern u32 s_cp8_wr(u32), s_cp10_wr(u32), s_cp11_wr(u32), s_cp14_wr(u32), s_cp15_wr(u32), s_cp28_wr(u32);
extern u32 s_cp29_wr(u32), s_cp30_wr(u32), s_wired_rand(u32);
extern void s_pcr_rd(u32 *), s_cmp0(u32 *);
extern u32 s_ei(u32), s_di(u32);
extern u32 s_fcr31_wr(u32), s_fcr0(void);
extern u32 s_fp_add(u32 *), s_fp_mul(u32 *), s_fp_div(u32 *), s_fp_sqrt(u32 *), s_fp_cvtw(u32 *), s_fp_cvts(u32 *);
extern u32 s_cop_qmfc2(u32, u32 *), s_cop_cfc2(u32, u32 *), s_cop_vnop(u32, u32 *), s_cop_sqc2(u32, u32 *);
#ifdef RISKY
extern u32 s_cop_cop3(u32, u32 *);
#endif
extern u32 s_mmi(u32, u32 *);
extern u32 s_tlbp(u32);

#define K0(f) ((typeof(&(f)))((u32)(f) | 0x80000000))
#define K1(f) ((typeof(&(f)))(va2pa((u32)(f)) | 0xa0000000))

static u32 pages[4][1024] __attribute__((aligned(4096)));
static u32 pa[4];
static u32 cbuf[4096] __attribute__((aligned(64))); /* 16 KB code buffer for generated and copied code */
static u8 win[WIN_SIZE] __attribute__((aligned(4096))); /* backs the test window WIN_VA */
static u32 wpa[2];
static u8 win0[WIN_SIZE] __attribute__((aligned(16))); /* initial window image */
static u8 wexp[WIN_SIZE] __attribute__((aligned(16))); /* expected window image */

/* ---- output ---- */
static char outbuf[160 * 1024];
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
static u32 user_status, kernel_status, cfg0, want_cfg;
static int tA = -1;
static const u32 vec_off[5] = {0x000, 0x080, 0x100, 0x180, 0x200};
static u32 tot_hits[5];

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

static void add_hits(void)
{
	int i;
	for (i = 0; i < 5; i++) {
		tot_hits[i] += exc_ctl.hits[i];
		exc_ctl.hits[i] = 0;
	}
}

static u32 va2pa(u32 va);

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
	for (i = 0; i < 5; i++)
		install_vec(i, (u32)exc_entry);
	flush_all();
	MTC0(4, PTEBASE);
	exc_ctl.limit = 4;
}

static void leave(void)
{
	int i;
	add_hits();
	if (cfg0 && MFC0(16) != cfg0)
		K1(s_config_wr)(cfg0);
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

static void checkpoint(void)
{
	leave();
	flush_text();
	enter();
}

u32 panic_regs[3];
u8 panic_stack[0x4000] __attribute__((aligned(16)));
void c_panic(void)
{
	static struct exc_ctl copy;
	u32 i;
	copy = exc_ctl;
	leave();
	printf("CP0PROBE3 PANIC n=%u ra=%08x sp=%08x vec=%03x\n", copy.n, panic_regs[0], panic_regs[1], panic_regs[2]);
	for (i = 0; i < copy.n && i < NLOG; i++) {
		struct exc_rec *r = &copy.log[i];
		printf("CP0PROBE3 PANIC %u: vec=%03x cause=%08x epc=%08x badv=%08x ehi=%08x ctx=%08x status=%08x eepc=%08x\n",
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

static char *exc_s(char *b, int i, u32 want_epc)
{
	if (exc_ctl.n == 0) {
		strcpy(b, "no exc");
		return b;
	}
	struct exc_rec *r = &exc_ctl.log[i];
	u32 ec = (r->cause >> 2) & 31, bd = r->cause >> 31;
	int n = sprintf(b, "v%03x c%u bd%u epc=", r->vec, ec, bd);
	if (want_epc && r->epc == want_epc)
		n += sprintf(b + n, "ok");
	else
		n += sprintf(b + n, "%08x", r->epc);
	if (ec == 11)
		n += sprintf(b + n, " ce%u", (r->cause >> 28) & 3);
	if (exc_ctl.n > 1)
		sprintf(b + n, " n=%u", exc_ctl.n);
	return b;
}

static u32 base_status(void) { return MFC0(12) & ~(0xff00 | ST_IE | ST_EIE); }

static void cfg_apply(void)
{
	if (want_cfg && MFC0(16) != want_cfg)
		K1(s_config_wr)(want_cfg);
}

/* ======================= case 30: short loops ======================= */
enum { M_KUSEG, M_KSEG0, M_KSEG1 };
static const char *const m_name[3] = {"kuseg", "kseg0", "kseg1"};
enum { R_OK, R_BAD, R_EXC, R_WD };
static const char *const reg_nm[32] = {"0",  "at", "v0", "v1", "a0", "a1", "a2", "a3", "t0", "t1", "t2",
                                       "t3", "t4", "t5", "t6", "t7", "s0", "s1", "s2", "s3", "s4", "s5",
                                       "s6", "s7", "t8", "t9", "k0", "k1", "gp", "sp", "s8", "ra"};
#define WD_CYC 3000000u /* watchdog per run: about 10 ms */
#define AREA_SYN 0x0000 /* byte offsets in cbuf */
#define AREA_NTX 0x0800
#define AREA_FN  0x1000
#define AREA_SZ  0x0800


/* maps WIN_VA -> win[] (G,V,D,C3) at entry tA; checks that the pages around it are unmapped */
static int win_setup(void)
{
	if (tlb_find(save_tlb, WIN_VA - 0x1000, 0) >= 0 || tlb_find(save_tlb, WIN_VA + WIN_SIZE, 0) >= 0 ||
	    tlb_find(save_tlb, WIN_VA, 0) >= 0)
		return 0;
	wpa[0] = va2pa((u32)win);
	wpa[1] = va2pa((u32)win + 0x1000);
	map(WIN_VA, lo_of(wpa[0], FL), lo_of(wpa[1], FL));
	return 1;
}

/* writes n words at the byte address area + 64 + top_mod64 - 4*top (cbuf is filled with `break` first).
   Returns the cached (kuseg) entry address. */
static u32 place(const u32 *w, int n, int top, u32 top_mod64, u32 area)
{
	u32 *a = cbuf + area / 4, i;
	for (i = 0; i < AREA_SZ / 4; i++)
		a[i] = 0x03ff000d; /* break 0x3ff */
	u32 topb = (u32)a + 64 + (top_mod64 & 63);
	u32 *e = (u32 *)(topb - 4 * top);
	for (i = 0; i < (u32)n; i++)
		e[i] = w[i];
	flush_all();
	return (u32)e;
}

static u32 call_addr(u32 entry, int mode)
{
	if (mode == M_KSEG0)
		return entry | 0x80000000;
	if (mode == M_KSEG1)
		return va2pa(entry) | 0xa0000000;
	return entry;
}

static u32 irq_taken, irq_inloop, irq_bd;
static u32 last_epc;

/* one run through lt_run. wd: Compare = Count + wd before the call; action ACT_IRQRESUME or ACT_IRQONCE */
static int run1(u32 call, const u32 *in, u32 wd, u32 action, u32 wd2)
{
	u32 i, nirq = 0, nexc = 0;
	memcpy(lt_in, in, 128);
	lt_par[0] = call;
	lt_par[1] = base_status() | ST_IM7 | ST_IE | ST_EIE;
	lt_par[2] = wd;
	prep(action);
	exc_ctl.wd = wd2;
	lt_run();
	MTC0(11, MFC0(9) - 1);
	for (i = 0; i < exc_ctl.n && i < NLOG; i++) {
		if (((exc_ctl.log[i].cause >> 2) & 31) == 0)
			nirq++;
		else
			nexc++;
	}
	last_epc = exc_ctl.n ? exc_ctl.log[0].epc : 0;
	if (nexc)
		return R_EXC;
	if (nirq > (action == ACT_IRQONCE ? 1u : 0u))
		return R_WD;
	return R_OK;
}

static void win_load(u32 lo, u32 hi, const u8 *img)
{
	memcpy(win + lo, img + lo, hi - lo);
}

/* compares the window with wexp over [lo, hi); returns diff count, first diff offset in *f */
static u32 win_cmp(u32 lo, u32 hi, u32 *f)
{
	u32 o, n = 0;
	for (o = lo & ~3u; o < hi; o += 4)
		if (*(u32 *)(win + o) != *(u32 *)(wexp + o)) {
			if (!n++)
				*f = o;
		}
	return n;
}

static u32 regdiff(const u32 *exp)
{
	u32 m = 0, i;
	for (i = 1; i <= 24; i++)
		if (lt_out[i] != exp[i])
			m |= 1u << i;
	if (lt_out[30] != exp[30])
		m |= 1u << 30;
	return m;
}

static void region(const struct simr *s, u32 *lo, u32 *hi)
{
	u32 a = s->hi ? s->lo : 0x40, b = s->hi ? s->hi : 0x140;
	*lo = a >= 64 ? (a - 64) & ~3u : 0;
	*hi = b + 64 < WIN_SIZE ? (b + 64 + 3) & ~3u : WIN_SIZE;
}

/* group statistics */
struct gstat {
	char id[4];
	u32 cfgs, runs, fails, cfg_fail, nbad, nexc, nwd, printed, simerr;
	u32 byL[9], byK[K_NUM], byS[S_NUM], byN[8], byR[8], byO[16], byX[40];
};
static struct gstat gs;

static void gs_begin(const char *id)
{
	memset(&gs, 0, sizeof(gs));
	strcpy(gs.id, id);
}

static int bfh_done;

/* detail string for a failed run */
static int fail_detail(char *b, int st, const u32 *exp, u32 lo, u32 hi, u32 topva, int has_cnt, u32 want_n)
{
	int n = 0, k = 0;
	u32 i, m, f = 0, md;
	if (st == R_EXC || st == R_WD) {
		u32 last = exc_ctl.n < NLOG ? exc_ctl.n - 1 : NLOG - 1;
		struct exc_rec *r = &exc_ctl.log[last];
		if (st == R_EXC)
			for (i = 0; i <= last; i++)
				if ((exc_ctl.log[i].cause >> 2) & 31) {
					r = &exc_ctl.log[i];
					break;
				}
		n += sprintf(b + n, " %s v%03x c%u epc=top%+d badv=%08x;", st == R_WD ? "watchdog" : "exc", r->vec,
		             (r->cause >> 2) & 31, (int)((r->epc & 0x1fffffff) - (topva & 0x1fffffff)) / 4, r->badv);
	}
	if (has_cnt)
		n += sprintf(b + n, " iters want %u got %u;", want_n, lt_out[16]);
	m = regdiff(exp);
	for (i = 1; i < 31 && k < 4; i++)
		if (m & (1u << i)) {
			n += sprintf(b + n, " %s want %08x got %08x", reg_nm[i], exp[i], lt_out[i]);
			k++;
		}
	md = win_cmp(lo, hi, &f);
	if (md)
		n += sprintf(b + n, "; mem %u diffs, first +%04x want %08x got %08x", md, f, *(u32 *)(wexp + f),
		             *(u32 *)(win + f));
	return n;
}

/* runs a placed config R times (run index r == bfh_at: BTAC flush before it). Returns run fail mask. */
static u32 run_cfg(u32 call, const u32 *in, const u32 *exp, u32 lo, u32 hi, int R, int bfh_at, u32 wd, u32 action,
                   u32 wd2, char *detail, u32 topva, int has_cnt, u32 want_n)
{
	u32 mask = 0, f;
	int r;
	detail[0] = 0;
	for (r = 0; r < R; r++) {
		if (r == bfh_at)
			s_bfh();
		win_load(lo, hi, win0);
		int st = run1(call, in, wd, action, wd2);
		if (st == R_OK && (regdiff(exp) || win_cmp(lo, hi, &f)))
			st = R_BAD;
		gs.runs++;
		if (action == ACT_IRQONCE && exc_ctl.n) {
			u32 c = exc_ctl.log[0].cause;
			irq_taken++;
			if ((last_epc & 0x1fffffff) >= (topva & 0x1fffffff) && (last_epc & 0x1fffffff) < (topva & 0x1fffffff) + 32)
				irq_inloop++;
			if (c >> 31)
				irq_bd++;
		}
		if (st != R_OK) {
			gs.fails++;
			gs.byR[r]++;
			if (st == R_BAD)
				gs.nbad++;
			else if (st == R_EXC)
				gs.nexc++;
			else
				gs.nwd++;
			if (!mask)
				fail_detail(detail, st, exp, lo, hi, topva, has_cnt, want_n);
			mask |= 1u << r;
		}
	}
	return mask;
}

static void runmask_s(char *b, u32 mask, int R)
{
	int r;
	for (r = 0; r < R; r++)
		b[r] = (mask >> r) & 1 ? 'X' : '.';
	b[R] = 0;
}

/* ---- synthetic groups ---- */
struct sgrp {
	const char *what;
	const int *Ls, *ks, *ss, *ns, *offs, *irqk;
	int nL, nk, nss, nn, noff, nirq;
	int mode, R, bfh_at;
};

static const int ns_all[8] = {1, 2, 3, 4, 5, 8, 100, 1000};
static int n_index(int n)
{
	int i;
	for (i = 0; i < 8; i++)
		if (ns_all[i] == n)
			return i;
	return 7;
}

static void g_synth(const char *id, const struct sgrp *g)
{
	static u32 w[64], in[32], exp[32];
	char det[LB], rm[12];
	int a, b, c, d, e, q, top, has_cnt;
	struct simr sr;
	gs_begin(id);
	irq_taken = irq_inloop = irq_bd = 0;
	cfg_apply();
	if (!win_setup()) {
		out("%s skipped: test window %08x not usable", id, WIN_VA);
		return;
	}
	for (e = 0; e < g->noff; e++)
		for (a = 0; a < g->nL; a++)
			for (b = 0; b < g->nk; b++)
				for (c = 0; c < g->nss; c++) {
					if (!sc_valid(g->Ls[a], g->ks[b], g->ss[c]))
						continue;
					for (d = 0; d < g->nn; d++)
						for (q = 0; q < (g->nirq ? g->nirq : 1); q++) {
							struct sconf sc = {g->Ls[a], g->ks[b], g->ss[c], g->ns[d]};
							int nw = sc_build(&sc, w, &top, in, &has_cnt);
							u32 entry = place(w, nw, top, g->offs[e], AREA_SYN);
							u32 call = call_addr(entry, g->mode), lo, hi, topva = call + 4 * top;
							in[25] = call;
							memcpy(exp, in, 128);
							memcpy(wexp, win0, WIN_SIZE);
							sim_run(w, call, nw, call, exp, wexp, topva, 200000, &sr);
							gs.cfgs++;
							if (sr.status) {
								gs.simerr++;
								continue;
							}
							region(&sr, &lo, &hi);
							u32 wd = g->nirq ? (u32)g->irqk[q] : WD_CYC;
							u32 mask = run_cfg(call, in, exp, lo, hi, g->R, g->bfh_at, wd,
							                   g->nirq ? ACT_IRQONCE : ACT_IRQRESUME, WD_CYC, det, topva,
							                   has_cnt, sc.n);
							if (!mask)
								continue;
							gs.cfg_fail++;
							gs.byL[sc.L]++;
							gs.byK[sc.kind]++;
							gs.byS[sc.slot]++;
							gs.byN[n_index(sc.n)]++;
							gs.byO[(g->offs[e] >> 2) & 15]++;
							if (gs.printed++ < FAIL_CAP) {
								runmask_s(rm, mask, g->R);
								if (g->nirq)
									out("%s FAIL L%d %s/%s n=%d top%%64=%d %s irq@%d runs %s:%s", id, sc.L,
									    k_name[sc.kind], s_name[sc.slot], sc.n, g->offs[e], m_name[g->mode],
									    g->irqk[q], rm, det);
								else
									out("%s FAIL L%d %s/%s n=%d top%%64=%d %s runs %s:%s", id, sc.L, k_name[sc.kind],
									    s_name[sc.slot], sc.n, g->offs[e], m_name[g->mode], rm, det);
							}
						}
				}
	erase();
	{
		char b2[LB];
		int n = sprintf(b2, "%s total (%s, %s, Config=%08x): %u configs, %u runs, %u failed runs (bad %u, exc %u, watchdog "
		                    "%u), %u failed configs",
		                id, g->what, m_name[g->mode], MFC0(16), gs.cfgs, gs.runs, gs.fails, gs.nbad, gs.nexc, gs.nwd,
		                gs.cfg_fail);
		if (gs.simerr)
			n += sprintf(b2 + n, ", %u sim errors (probe bug)", gs.simerr);
		if (g->nirq)
			n += sprintf(b2 + n, "; irq taken %u, EPC in loop %u, BD=1 %u", irq_taken, irq_inloop, irq_bd);
		out("%s", b2);
	}
	if (gs.cfg_fail) {
		char b2[LB];
		int n = sprintf(b2, "%s failed configs by L:", id), i;
		for (i = 2; i <= 8; i++)
			if (gs.byL[i])
				n += sprintf(b2 + n, " %d:%u", i, gs.byL[i]);
		n += sprintf(b2 + n, "; branch:");
		for (i = 0; i < K_NUM; i++)
			if (gs.byK[i])
				n += sprintf(b2 + n, " %s:%u", k_name[i], gs.byK[i]);
		n += sprintf(b2 + n, "; slot:");
		for (i = 0; i < S_NUM; i++)
			if (gs.byS[i])
				n += sprintf(b2 + n, " %s:%u", s_name[i], gs.byS[i]);
		n += sprintf(b2 + n, "; n:");
		for (i = 0; i < 8; i++)
			if (gs.byN[i])
				n += sprintf(b2 + n, " %d:%u", ns_all[i], gs.byN[i]);
		out("%s", b2);
		n = sprintf(b2, "%s failed runs by run index (r%d after BTAC flush):", id, g->bfh_at);
		for (i = 0; i < g->R; i++)
			n += sprintf(b2 + n, " r%d:%u", i, gs.byR[i]);
		if (g->noff > 1) {
			n += sprintf(b2 + n, "; failed configs by top%%64:");
			for (i = 0; i < 16; i++)
				if (gs.byO[i])
					n += sprintf(b2 + n, " %d:%u", 4 * i, gs.byO[i]);
		}
		out("%s", b2);
	}
}

static const int L_all[7] = {2, 3, 4, 5, 6, 7, 8};
static const int L_short[5] = {2, 3, 4, 5, 6};
static const int k_all[K_NUM] = {K_BNE, K_BNEZ, K_BEQ, K_BGTZ, K_BLTZ, K_BGEZ, K_BNEL, K_BNEZL, K_BEQL};
static const int k_3[3] = {K_BNE, K_BNEZ, K_BNEL};
static const int k_4[4] = {K_BNE, K_BNEZ, K_BNEL, K_BNEZL};
static const int k_6[6] = {K_BNE, K_BNEZ, K_BGTZ, K_BNEL, K_BEQL, K_BNEZL};
static const int s_all[S_NUM] = {S_NOP, S_UPD, S_LOAD, S_STORE, S_UNREL};
static const int s_us[2] = {S_UPD, S_STORE};
static const int s_3[3] = {S_UPD, S_STORE, S_LOAD};
static const int s_3i[3] = {S_UPD, S_STORE, S_UNREL};
static const int n_123k[3] = {2, 3, 1000};
static const int n_4[4] = {1, 2, 3, 1000};
static const int n_unc[5] = {1, 2, 3, 5, 100};
static const int n_1000[1] = {1000};
static const int off16[1] = {16};
static const int off_all[16] = {0, 4, 8, 12, 16, 20, 24, 28, 32, 36, 40, 44, 48, 52, 56, 60};
static const int irq_k[4] = {150, 400, 1000, 2500};

static const struct sgrp grp_a = {"matrix L2-8 x 9 branches x 5 slots x n 1..1000",
                                  L_all, k_all, s_all, ns_all, off16, 0, 7, K_NUM, S_NUM, 8, 1, 0, M_KUSEG, 5, 4};
static const struct sgrp grp_b = {"alignment sweep top%64 0..60",
                                  L_short, k_3, s_us, n_123k, off_all, 0, 5, 3, 2, 3, 16, 0, M_KUSEG, 3, 2};
static const struct sgrp grp_c = {"kseg0 L2-6 x 9 branches x 5 slots",
                                  L_short, k_all, s_all, n_4, off16, 0, 5, K_NUM, S_NUM, 4, 1, 0, M_KSEG0, 3, 2};
static const struct sgrp grp_d = {"uncached L2-6", L_short, k_6, s_3, n_unc, off16, 0, 5, 6, 3, 5, 1, 0, M_KSEG1, 2, 1};
static const struct sgrp grp_e = {"timer interrupt inside a 1000-iteration loop",
                                  L_short, k_4, s_3i, n_1000, off16, irq_k, 5, 4, 3, 1, 1, 4, M_KUSEG, 1, -1};

/* ---- NT loop extracts ---- */
static void g_ntloops(const char *id)
{
	static u32 w[64], in[32], exp[32];
	static const int shifts[4] = {0, 4, 12, 36};
	char det[LB], rm[8];
	int i, k, s, top;
	struct simr sr;
	gs_begin(id);
	cfg_apply();
	if (!win_setup()) {
		out("%s skipped: test window not usable", id);
		return;
	}
	for (i = 0; i < nt_nloops; i++) {
		const struct ntx *x = &nt_loops[i];
		for (k = 0; k < x->np; k++)
			for (s = 0; s < 4; s++) {
				u32 mod = (x->b->va + shifts[s]) & 63, lo, hi;
				int nw = nx_build(x, w, &top);
				u32 entry = place(w, nw, top, mod, AREA_NTX), topva = entry + 4 * top;
				reg_markers(in);
				memcpy(wexp, win0, WIN_SIZE);
				x->setup(x->p[k], in, wexp);
				in[25] = entry;
				memcpy(exp, in, 128);
				/* the setup image is the initial image for this run */
				static u8 init[WIN_SIZE] __attribute__((aligned(16)));
				memcpy(init, wexp, WIN_SIZE);
				sim_run(w, entry, nw, entry, exp, wexp, topva, 200000, &sr);
				gs.cfgs++;
				if (sr.status) {
					gs.simerr++;
					continue;
				}
				region(&sr, &lo, &hi);
				/* region from the setup too: compare everything the setup changed */
				{
					u32 o;
					for (o = 0; o < WIN_SIZE; o += 4)
						if (*(u32 *)(init + o) != *(u32 *)(win0 + o)) {
							if (o < lo)
								lo = o;
							if (o + 4 > hi)
								hi = o + 4;
						}
				}
				u32 mask = 0, f;
				int r;
				det[0] = 0;
				for (r = 0; r < 3; r++) {
					if (r == 2)
						s_bfh();
					win_load(lo, hi, init);
					int st = run1(entry, in, WD_CYC, ACT_IRQRESUME, 0);
					if (st == R_OK && (regdiff(exp) || win_cmp(lo, hi, &f)))
						st = R_BAD;
					gs.runs++;
					if (st != R_OK) {
						gs.fails++;
						gs.byR[r]++;
						if (st == R_BAD)
							gs.nbad++;
						else if (st == R_EXC)
							gs.nexc++;
						else
							gs.nwd++;
						if (!mask)
							fail_detail(det, st, exp, lo, hi, topva, 0, 0);
						mask |= 1u << r;
					}
				}
				if (!mask)
					continue;
				gs.cfg_fail++;
				gs.byX[i]++;
				if (gs.printed++ < FAIL_CAP) {
					runmask_s(rm, mask, 3);
					out("%s FAIL %s (%u words) p=%d iters %u top%%64=%u runs %s:%s", id, x->b->name, x->b->n, x->p[k],
					    sr.hits, mod, rm, det);
				}
			}
	}
	erase();
	out("%s total (NT loop extracts, %d loops x params x 4 alignments, Config=%08x): %u configs, %u runs, %u failed runs "
	    "(bad %u, exc %u, watchdog %u), %u failed configs%s",
	    id, nt_nloops, MFC0(16), gs.cfgs, gs.runs, gs.fails, gs.nbad, gs.nexc, gs.nwd, gs.cfg_fail,
	    gs.simerr ? ", SIM ERRORS (probe bug)" : "");
	if (gs.cfg_fail) {
		char b2[LB];
		int n = sprintf(b2, "%s failed configs by loop:", id);
		for (i = 0; i < nt_nloops; i++)
			if (gs.byX[i] && n < LB - 64)
				n += sprintf(b2 + n, " %s:%u", nt_loops[i].b->name, gs.byX[i]);
		out("%s", b2);
		out("%s failed runs by run index (r2 after BTAC flush): r0:%u r1:%u r2:%u", id, gs.byR[0], gs.byR[1], gs.byR[2]);
	}
}

/* ---- NT functions ---- */
static u32 fn_place(const struct ntblk *b, u32 area_off, int shift)
{
	u32 *a = cbuf + area_off / 4, i;
	u32 dst = (u32)a + ((b->va + shift) & 63);
	for (i = 0; i < b->n; i++)
		((u32 *)dst)[i] = b->w[i];
	return dst;
}

enum { F_ZERO, F_FILL, F_MOVE, F_MOVEOV, F_ULONG, F_CKSUM, F_NUM };
static const char *const f_name[F_NUM] = {"RtlZeroMemory", "RtlFillMemory", "RtlMoveMemory", "RtlMoveMemory(overlap)",
                                          "RtlFillMemoryUlong", "KdpComputeChecksum"};

static u32 fn_entry[F_NUM];

static void fn_setup(int shift)
{
	u32 i;
	for (i = 0; i < AREA_SZ * 2 / 4; i++)
		cbuf[AREA_FN / 4 + i] = 0x03ff000d;
	u32 rtl = fn_place(&nt_funcs[0], AREA_FN, shift);
	u32 ul = fn_place(&nt_funcs[1], AREA_FN + 0x600, shift);
	u32 ck = fn_place(&nt_funcs[2], AREA_FN + 0x700, shift);
	fn_entry[F_ZERO] = rtl;
	fn_entry[F_FILL] = rtl + (0xa8724 - 0xa8710);
	fn_entry[F_MOVE] = fn_entry[F_MOVEOV] = rtl + (0xa8824 - 0xa8710);
	fn_entry[F_ULONG] = ul;
	fn_entry[F_CKSUM] = ck;
	flush_all();
}

static const int f_lens[] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23,
                             24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47,
                             48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63, 64, 100, 255, 1000};
#define NLENS ((int)(sizeof(f_lens) / sizeof(f_lens[0])))
static const int ov_d[10] = {-13, -8, -4, -3, -1, 1, 3, 4, 8, 13};

static void g_ntfuncs(const char *id)
{
	static u32 in[32];
	int sh, f, li, x, y;
	static const int shifts[2] = {0, 32};
	u32 fails[F_NUM] = {0}, calls[F_NUM] = {0};
	gs_begin(id);
	cfg_apply();
	if (!win_setup()) {
		out("%s skipped: test window not usable", id);
		return;
	}
	for (sh = 0; sh < 2; sh++) {
		fn_setup(shifts[sh]);
		for (f = 0; f < F_NUM; f++)
			for (li = 0; li < NLENS; li++) {
				int len = f_lens[li], nx = 8, ny = 1;
				if (f == F_MOVE)
					ny = 8;
				if (f == F_MOVEOV) {
					if (len > 64)
						continue;
					nx = 4;
					ny = 10;
				}
				if (f == F_ULONG) {
					if (len & 3)
						continue;
					nx = 2;
				}
				for (x = 0; x < nx; x++)
					for (y = 0; y < ny; y++) {
						u32 dst = 0, src = 0, lo, hi, want_v0, ff = 0, md;
						reg_markers(in);
						switch (f) {
						case F_ZERO:
						case F_FILL:
							dst = WIN_VA + 0x100 + x;
							in[4] = dst;
							in[5] = len;
							in[6] = 0xa5 + x;
							break;
						case F_MOVE:
							dst = WIN_VA + 0x1000 + x;
							src = WIN_VA + 0x100 + y;
							in[4] = dst;
							in[5] = src;
							in[6] = len;
							break;
						case F_MOVEOV:
							src = WIN_VA + 0x800 + x;
							dst = src + ov_d[y];
							in[4] = dst;
							in[5] = src;
							in[6] = len;
							break;
						case F_ULONG:
							dst = WIN_VA + 0x100 + 4 * x;
							in[4] = dst;
							in[5] = len;
							in[6] = 0x12345678;
							break;
						default:
							src = WIN_VA + 0x100 + x;
							in[4] = src;
							in[5] = len;
							break;
						}
						u32 a0 = dst ? dst : src, a1 = (src > dst ? src : dst) + len;
						if (src && src < a0)
							a0 = src;
						lo = (a0 - WIN_VA - 32) & ~3u;
						hi = (a1 - WIN_VA + 35) & ~3u;
						memcpy(wexp + lo, win0 + lo, hi - lo);
						u8 *ed = wexp + (dst - WIN_VA), *es = wexp + (src - WIN_VA);
						want_v0 = dst;
						switch (f) {
						case F_ZERO: memset(ed, 0, len); break;
						case F_FILL: memset(ed, 0xa5 + x, len); break;
						case F_MOVE:
						case F_MOVEOV: memmove(ed, es, len); break;
						case F_ULONG: {
							int i;
							for (i = 0; i < len / 4; i++)
								((u32 *)ed)[i] = 0x12345678;
							break;
						}
						default: {
							int i;
							u32 sum = 0;
							for (i = 0; i < len; i++)
								sum += es[i];
							want_v0 = sum;
						}
						}
						in[25] = fn_entry[f];
						win_load(lo, hi, win0);
						int st = run1(fn_entry[f], in, WD_CYC, ACT_IRQRESUME, 0);
						md = win_cmp(lo, hi, &ff);
						int v0bad = f != F_ZERO && lt_out[2] != want_v0;
						calls[f]++;
						gs.runs++;
						if (st == R_OK && !md && !v0bad)
							continue;
						fails[f]++;
						gs.fails++;
						if (gs.printed++ < FAIL_CAP) {
							char e1[96];
							exc_s(e1, 0, 0);
							out("%s FAIL %s dst=%08x src=%08x len=%d fn%%64=%u: %s; v0 want %08x got %08x; mem %u diffs "
							    "(first +%04x want %08x got %08x)",
							    id, f_name[f], dst, src, len, (nt_funcs[0].va + shifts[sh]) & 63,
							    st == R_OK ? "returned" : st == R_WD ? "watchdog" : e1, want_v0, lt_out[2], md, ff,
							    *(u32 *)(wexp + ff), *(u32 *)(win + ff));
						}
					}
			}
	}
	erase();
	{
		char b2[LB];
		int n = sprintf(b2, "%s total (NT functions vs C reference, 2 code alignments, Config=%08x): %u calls, %u failed;",
		                id, MFC0(16), gs.runs, gs.fails);
		for (f = 0; f < F_NUM; f++)
			n += sprintf(b2 + n, " %s %u/%u", f_name[f], fails[f], calls[f]);
		out("%s", b2);
	}
}

/* ---- benchmark ---- */
static void bench(const char *id)
{
	static u32 w[64], in[32];
	int top, has_cnt, i, j;
	u32 best[4];
	cfg_apply();
	if (!win_setup())
		return;
	memset(win, 0x11, WIN_SIZE);
	struct sconf sc = {4, K_BNEZ, S_UPD, 100000};
	int nw = sc_build(&sc, w, &top, in, &has_cnt);
	u32 loop = place(w, nw, top, 16, AREA_SYN);
	fn_setup(0);
	for (j = 0; j < 4; j++) {
		best[j] = 0xffffffff;
		for (i = 0; i < 3; i++) {
			u32 t0, t1;
			if (j == 0) {
				sc_build(&sc, w, &top, in, &has_cnt);
				in[25] = loop;
			} else {
				reg_markers(in);
				in[4] = j == 3 ? WIN_VA : WIN_VA + 0x1000;
				in[5] = j == 3 ? 4096 : WIN_VA + (j == 2);
				in[6] = 4096 - (j == 2);
				in[25] = fn_entry[j == 3 ? F_CKSUM : F_MOVE];
			}
			memcpy(lt_in, in, 128);
			lt_par[0] = in[25];
			lt_par[1] = base_status();
			lt_par[2] = 0;
			prep(ACT_RESUME);
			t0 = MFC0(9);
			lt_run();
			t1 = MFC0(9);
			if (t1 - t0 < best[j])
				best[j] = t1 - t0;
		}
	}
	erase();
	out("%s Config=%08x (BPE=%u), Count cycles (best of 3): 4-word bnez loop x100000 %u; RtlMoveMemory 4096 aligned %u; "
	    "4095 src+1 %u; KdpComputeChecksum 4096 %u",
	    id, MFC0(16), (MFC0(16) >> 12) & 1, best[0], best[1], best[2], best[3]);
}


/* checks of the checks: a wrong expectation, a register loop that never ends, a pointer that runs away */
static void controls(void)
{
	static u32 w[64], in[32], exp[32];
	char det[LB], e2[96], e3[96];
	int top, hc, st2, st3;
	u32 lo, hi, t0, t1;
	struct simr sr;
	struct sconf sc = {4, K_BNE, S_UPD, 3};
	gs_begin("30a");
	if (!win_setup())
		return;
	int nw = sc_build(&sc, w, &top, in, &hc);
	u32 e = place(w, nw, top, 16, AREA_SYN);
	in[25] = e;
	memcpy(exp, in, 128);
	memcpy(wexp, win0, WIN_SIZE);
	sim_run(w, e, nw, e, exp, wexp, e + 4 * top, 200000, &sr);
	region(&sr, &lo, &hi);
	u32 ok = run_cfg(e, in, exp, lo, hi, 1, -1, WD_CYC, ACT_IRQRESUME, 0, det, e + 4 * top, hc, 3);
	exp[16]++;
	u32 m1 = run_cfg(e, in, exp, lo, hi, 1, -1, WD_CYC, ACT_IRQRESUME, 0, det, e + 4 * top, hc, 3);
	/* top: addiu s0,s0,1; bnez s1,top; nop (s1 = 1) */
	static const u32 w2[6] = {0, 0x26100001, 0x1620fffe, 0, 0x03e00008, 0};
	e = place(w2, 6, 1, 16, AREA_SYN);
	reg_markers(in);
	in[16] = 0;
	in[17] = 1;
	in[25] = e;
	t0 = MFC0(9);
	st2 = run1(e, in, WD_CYC, ACT_IRQRESUME, 0);
	t1 = MFC0(9);
	exc_s(e2, exc_ctl.n ? exc_ctl.n - 1 : 0, 0);
	u32 it2 = lt_out[16];
	/* top: addiu s1,s1,4; bne s1,s2,top; sw s1,-4(s1) (s2 never reached) */
	static const u32 w3[6] = {0, 0x26310004, 0x1632fffe, 0xae31fffc, 0x03e00008, 0};
	e = place(w3, 6, 1, 16, AREA_SYN);
	reg_markers(in);
	in[17] = WIN_VA + 0x1f00;
	in[18] = WIN_VA;
	in[25] = e;
	st3 = run1(e, in, WD_CYC, ACT_IRQRESUME, 0);
	exc_s(e3, 0, 0);
	u32 bv3 = exc_ctl.log[0].badv;
	erase();
	out("30a control: correct expectation %s, wrong expectation %s; endless register loop: %s after %u cycles, %u "
	    "iterations (%s); runaway pointer loop: %s (%s badv=%08x)",
	    ok ? "FAILED (probe bug)" : "passed", m1 ? "detected" : "NOT detected (probe bug)",
	    st2 == R_WD ? "watchdog" : st2 == R_EXC ? "exception" : "returned", t1 - t0, it2, e2,
	    st3 == R_EXC ? "exception" : st3 == R_WD ? "watchdog" : "returned", e3, bv3);
}

static void case30(void)
{
	char ids[4] = "30x";
	int pass;
	win_pattern(win0);
	if (!win_setup()) {
		out("30 skipped: VA %08x..%08x (with guard pages) is mapped already", WIN_VA, WIN_VA + WIN_SIZE);
		return;
	}
	erase();
	out("30a BTAC flush (CACHE 0x0c BFH) first use: next line says if it returned");
	checkpoint();
	prep(ACT_RESUME);
	exc_ctl.resume = 0;
	s_bfh();
	out("30a BFH returned, exceptions %u", exc_ctl.n);
	bfh_done = 1;
	SUB("30a0") controls();
	checkpoint();
	want_cfg = cfg0;
	SUB("30h") bench("30h");
	SUB("30i") {
		u32 r_same = K1(s_config_wr)(cfg0);
		u32 r_off = K1(s_config_wr)(cfg0 & ~CFG_BPE);
		u32 r_back = K1(s_config_wr)(cfg0);
		out("30i Config=%08x; write same value reads %08x; write BPE=0 (%08x) reads %08x (BPE %s); restore reads %08x", cfg0,
		    r_same, cfg0 & ~CFG_BPE, r_off, (r_off & CFG_BPE) ? "NOT writable" : "cleared", r_back);
	}
	checkpoint();
	for (pass = 0; pass < 2; pass++) {
		if (pass == 1) {
			u32 r = K1(s_config_wr)(cfg0 & ~CFG_BPE);
			if (r & CFG_BPE) {
				out("30q-30w skipped: Config.BPE did not clear (reads %08x)", r);
				break;
			}
			want_cfg = cfg0 & ~CFG_BPE;
			SUB("30x") bench("30x");
			checkpoint();
		}
		ids[2] = pass ? 'q' : 'a';
		SUB(ids) g_synth(ids, &grp_a);
		checkpoint();
		ids[2] = pass ? 'r' : 'b';
		SUB(ids) g_synth(ids, &grp_b);
		checkpoint();
		ids[2] = pass ? 's' : 'c';
		SUB(ids) g_synth(ids, &grp_c);
		checkpoint();
		ids[2] = pass ? 't' : 'd';
		SUB(ids) g_synth(ids, &grp_d);
		checkpoint();
		ids[2] = pass ? 'u' : 'e';
		SUB(ids) g_synth(ids, &grp_e);
		checkpoint();
		ids[2] = pass ? 'v' : 'f';
		SUB(ids) g_ntloops(ids);
		checkpoint();
		ids[2] = pass ? 'w' : 'g';
		SUB(ids) g_ntfuncs(ids);
		checkpoint();
	}
	want_cfg = cfg0;
	cfg_apply();
}

/* ======================= case 31: CP0 regs 17-19 (M2) ======================= */
static void case31(void)
{
	u32 r[4], o[3], i;
	u32 (*f[3])(u32, u32 *) = {K1(s_resw_17), K1(s_resw_18), K1(s_resw_19)};
	s_rd16_19(r);
	out("31a read: Config=%08x reg17=%08x reg18=%08x reg19=%08x", r[0], r[1], r[2], r[3]);
	for (i = 0; i < 3; i++) {
		u32 v = MFC0(16);
		u32 now = f[i](v, o);
		out("31b write current Config value %08x to reg %u (kseg1 code, interrupts off): Config before %08x after %08x, "
		    "reg %u reads %08x; Config after restore %08x",
		    v, 17 + i, o[0], o[1], 17 + i, o[2], now);
	}
#ifdef RESREG
	for (i = 0; i < 3; i++) {
		u32 v = MFC0(16) ^ CFG_BPE;
		u32 now = f[i](v, o);
		out("31c write Config^BPE %08x to reg %u: Config before %08x after %08x (%s), reg %u reads %08x; restored %08x", v,
		    17 + i, o[0], o[1], o[1] == o[0] ? "unchanged" : o[1] == v ? "CHANGED to the written value" : "CHANGED",
		    17 + i, o[2], now);
	}
#else
	out("31c skipped: build RESREG=1 (cp0probe3-risky.elf) writes Config^BPE to regs 17-19");
#endif
}

/* ======================= case 32: EntryLo bits 30/31 (M4) ======================= */
static u32 find_word(const u32 *p, u32 nw, u32 v)
{
	u32 i;
	for (i = 0; i < nw; i++)
		if (p[i] == v)
			return i;
	return 0xffffffff;
}

static void case32(void)
{
	static const u32 bits[3] = {1u << 30, 1u << 31, 3u << 30};
	static const char *const bn[3] = {"bit30", "bit31", "bit31+30"};
	u32 L0 = lo_of(pa[0], FL), L1 = lo_of(pa[1], FL), i, side;
	u32 r[8];
	for (i = 0; i < 3; i++) {
		r[2 * i] = K0(s_cp2_wr)(L0 | bits[i]);
		r[2 * i + 1] = K0(s_cp3_wr)(L1 | bits[i]);
	}
	r[6] = K0(s_cp2_wr)(0xffffffff);
	r[7] = K0(s_cp3_wr)(0xffffffff);
	out("32a mtc0/mfc0 EntryLo0 %08x|bit30 %08x, |bit31 %08x, |both %08x, ffffffff %08x; EntryLo1 %08x|bit30 %08x, |bit31 %08x, "
	    "|both %08x, ffffffff %08x",
	    L0, r[0], r[2], r[4], r[6], L1, r[1], r[3], r[5], r[7]);
	for (side = 0; side < 2; side++)
		for (i = 0; i < 3; i++) {
			u32 e[4] = {0, VA_A, L0, L1}, rb[4], va = VA_A + side * 0x1000 + 0x100;
			u32 pat = 0x32a5c300 | (side << 4) | i, old, ok1, ok2, got, xold;
			char e1[96] = "", e2[96] = "", where[160];
			int n = 0;
			e[2 + side] |= bits[i];
			tlb_write(tA, e);
			tlb_read(tA, rb);
			prep(ACT_RESUME);
			old = s_lw(va);
			xold = exc_ctl.n;
			if (xold)
				exc_s(e1, 0, 0);
			prep(ACT_RESUME);
			ok1 = s_sw(va, pat);
			prep(ACT_RESUME);
			got = s_lw(va);
			ok2 = !exc_ctl.n;
			if (!ok2)
				exc_s(e2, 0, 0);
			u32 ram = find_word(pages[0], 4096, pat);
			if (ram != 0xffffffff)
				n += sprintf(where + n, " RAM page%u+%03x", ram >> 10, (ram & 1023) * 4);
			{
				u32 o, spr = 0xffffffff, unr = 0;
				for (o = 0; o < 0x4000; o += 4) {
					prep(ACT_RESUME);
					u32 v = s_lw(0x70000000 + o);
					if (exc_ctl.n)
						unr++;
					else if (v == pat && spr == 0xffffffff)
						spr = o;
				}
				if (spr != 0xffffffff)
					n += sprintf(where + n, " %08x (scratchpad view)", 0x70000000 + spr);
				n += sprintf(where + n, " [%u of 4096 words at 70000000-70003fff unreadable]", unr);
				if (spr == 0xffffffff && ram == 0xffffffff)
					n += sprintf(where + n, " nowhere");
			}
			if (!xold) {
				prep(ACT_RESUME);
				s_sw(va, old);
			}
			erase();
			out("32b EntryLo%u|%s: tlbr lo0=%08x lo1=%08x; lw %s%s; sw %s; lw back %s%s; pattern found:%s", side, bn[i],
			    rb[2], rb[3], xold ? "exc " : "ok", e1, ok1 ? "ok" : "exc", ok2 ? (got == pat ? "same" : "DIFFERENT") : "exc ",
			    e2, where);
		}
}

/* ======================= case 33: EIE across interrupts, EI/DI (M8) ======================= */
static void irq_series(const char *id, const char *what, u32 im, u32 want, u32 timeout)
{
	u32 base = base_status(), c0, st_after, n;
	prep(ACT_IRQCOUNT);
	exc_ctl.limit = 100000;
	exc_ctl.wd = 20000;
	exc_ctl.stand = 0xffffffff;
	exc_ctl.stor = 0;
	exc_ctl.intcack = im == ST_IM2 ? 4 : 0;
	MTC0(11, MFC0(9) + 20000);
	c0 = MFC0(9);
	MTC0(12, base | im | ST_IE | ST_EIE);
	while (exc_ctl.n < want && MFC0(9) - c0 < timeout)
		;
	st_after = MFC0(12);
	MTC0(12, base);
	MTC0(11, MFC0(9) - 1);
	n = exc_ctl.n;
	out("%s %s: %u interrupts (wanted %u), vector %03x; Status in handler AND=%08x OR=%08x (EIE always 1: %s, EXL always "
	    "1: %s); first handler Status=%08x; Status after the last eret=%08x (IE=%u EIE=%u)",
	    id, what, n, want, n ? exc_ctl.log[0].vec : 0, exc_ctl.stand, exc_ctl.stor,
	    n ? ((exc_ctl.stand & ST_EIE) ? "yes" : "NO") : "-", n ? ((exc_ctl.stand & ST_EXL) ? "yes" : "NO") : "-",
	    exc_ctl.log[0].status, st_after, st_after & 1, (st_after >> 16) & 1);
}

static void eidi_s(char *b, u32 (*f)(u32), u32 st)
{
	prep(ACT_RESUME);
	u32 r = f(st);
	if (exc_ctl.n)
		sprintf(b, "%08x->exc c%u", st, (exc_ctl.log[0].cause >> 2) & 31);
	else
		sprintf(b, "%08x->%08x", st, r);
}

static void case33(void)
{
	u32 base = base_status();
	SUB("33a") irq_series("33a", "timer (IM7), Compare re-armed in the handler", ST_IM7, 100, 300000000);
	SUB("33b") {
		u32 m = *INTC_MASK;
		*INTC_MASK = m ^ 4; /* write 1 toggles: mask = vblank start only */
		*INTC_STAT = 4;
		irq_series("33b", "INTC vblank (IM2), INTC_MASK=0004, INTC_STAT acked in the handler", ST_IM2, 20, 600000000);
		*INTC_STAT = 4;
		*INTC_MASK = *INTC_MASK ^ m;
	}
	SUB("33c") {
		char a[48], b[48], c[48], d[48], e[48], f[48];
		eidi_s(a, s_di, base | ST_EIE);
		eidi_s(b, s_ei, base);
		if (MFC0(12) & ST_CU0) {
			eidi_s(c, s_di, base | ST_KSU_USER | ST_EIE);
			eidi_s(d, s_ei, base | ST_KSU_USER);
			eidi_s(e, s_di, base | ST_KSU_USER | ST_EIE | ST_EDI);
			eidi_s(f, s_ei, base | ST_KSU_USER | ST_EDI);
		} else
			strcpy(c, strcpy(d, strcpy(e, strcpy(f, "skipped (CU0=0)"))));
		out("33c kernel: di %s, ei %s; user EDI=0: di %s, ei %s; user EDI=1: di %s, ei %s", a, b, c, d, e, f);
	}
}

/* ======================= case 34: FPU control (M10) ======================= */
static u32 fp_excs, fp_exc15;

static u32 fp_call(u32 (*f)(u32 *), u32 fcr, u32 a, u32 b, u32 *res, u32 *fcr_after, char *ex)
{
	u32 io[5] = {fcr, a, b, 0, 0};
	prep(ACT_RESUME);
	u32 ok = f(io);
	*res = io[3];
	*fcr_after = io[4];
	ex[0] = 0;
	if (exc_ctl.n) {
		u32 c = (exc_ctl.log[0].cause >> 2) & 31;
		fp_excs++;
		if (c == 15)
			fp_exc15++;
		sprintf(ex, "exc c%u", c);
		return 0;
	}
	return ok;
}

static void case34(void)
{
	u32 i, w0, w1, stick = 0, ones, trap = 0;
	char b[LB];
	int n;
	fp_excs = fp_exc15 = 0;
	u32 fcr0 = s_fcr0();
	prep(ACT_RESUME);
	w0 = s_fcr31_wr(0);
	u32 x0 = exc_ctl.n;
	prep(ACT_RESUME);
	w1 = s_fcr31_wr(0xffffffff);
	u32 x1 = exc_ctl.n;
	ones = w0;
	for (i = 0; i < 32; i++) {
		prep(ACT_RESUME);
		u32 r = s_fcr31_wr(1u << i);
		if (exc_ctl.n) {
			trap |= 1u << i;
			fp_excs++;
			if (((exc_ctl.log[0].cause >> 2) & 31) == 15)
				fp_exc15++;
		} else if (r & (1u << i))
			stick |= 1u << i;
	}
	out("34a FCR0=%08x; FCR31 write 0 reads %08x%s, write ffffffff reads %08x%s; single-bit writes that read back: %08x; "
	    "bits that read 1 after writing 0: %08x; single-bit writes that trapped: %08x",
	    fcr0, w0, x0 ? " (exc)" : "", w1, x1 ? " (exc)" : "", stick, ones, trap);
	/* rounding: 1 + 0.75 ulp, -1 - 0.75 ulp, cvt.w.s of 2.5 -2.5 2.7 -2.7 */
	for (i = 0; i < 4; i++) {
		u32 r1, r2, c[4], fa, fb, fx;
		static const u32 cv[4] = {0x40200000, 0xc0200000, 0x402ccccd, 0xc02ccccd};
		char ex[24];
		int k;
		fp_call(s_fp_add, i, 0x3f800000, 0x33c00000, &r1, &fa, ex);
		fp_call(s_fp_add, i, 0xbf800000, 0xb3c00000, &r2, &fb, ex);
		for (k = 0; k < 4; k++)
			fp_call(s_fp_cvtw, i, cv[k], 0, &c[k], &fx, ex);
		out("34b FCR31=%u: 1+0.75ulp=%08x -1-0.75ulp=%08x (RN gives 3f800001/bf800001, RZ 3f800000/bf800000); cvt.w.s "
		    "2.5,-2.5,2.7,-2.7 = %d,%d,%d,%d; FCR31 after %08x",
		    i, r1, r2, (int)c[0], (int)c[1], (int)c[2], (int)c[3], fx);
	}
	{
		static const struct {
			const char *nm;
			u32 (*f)(u32 *);
			u32 a, b;
		} t[] = {
		    {"div 1/0", s_fp_div, 0x3f800000, 0}, {"div 0/0", s_fp_div, 0, 0},
		    {"mul max*max", s_fp_mul, 0x7f7fffff, 0x7f7fffff}, {"mul min*min", s_fp_mul, 0x00800000, 0x00800000},
		    {"sqrt -1", s_fp_sqrt, 0, 0xbf800000}, {"add 1+1", s_fp_add, 0x3f800000, 0x3f800000},
		    {"cvt.s.w 16777217", s_fp_cvts, 16777217, 0},
		};
		n = sprintf(b, "34c FCR31=0, op: result/FCR31 after:");
		for (i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
			u32 r, fa;
			char ex[24];
			if (fp_call(t[i].f, 0, t[i].a, t[i].b, &r, &fa, ex))
				n += sprintf(b + n, " %s=%08x/%08x;", t[i].nm, r, fa);
			else
				n += sprintf(b + n, " %s=%s;", t[i].nm, ex);
		}
		out("%s", b);
		u32 en[3] = {0x00000f80, w1, stick};
		n = sprintf(b, "34d enables set, then div 1/0 and mul max*max:");
		for (i = 0; i < 3; i++) {
			u32 r, fa, r2, fa2;
			char ex[24], ex2[24];
			int ok = fp_call(s_fp_div, en[i], 0x3f800000, 0, &r, &fa, ex);
			int ok2 = fp_call(s_fp_mul, en[i], 0x7f7fffff, 0x7f7fffff, &r2, &fa2, ex2);
			n += sprintf(b + n, " FCR31=%08x: ", en[i]);
			n += ok ? sprintf(b + n, "%08x/%08x", r, fa) : sprintf(b + n, "%s", ex);
			n += ok2 ? sprintf(b + n, ", %08x/%08x;", r2, fa2) : sprintf(b + n, ", %s;", ex2);
		}
		out("%s", b);
	}
	out("34e exceptions in case 34: %u, of them FP (ExcCode 15): %u", fp_excs, fp_exc15);
}

/* ======================= case 35: CU2/CU3, COP2, MMI (M5) ======================= */
static void cop_s(char *b, u32 (*f)(u32, u32 *), u32 st, u32 *buf)
{
	prep(ACT_RESUME);
	u32 r = f(st, buf);
	if (exc_ctl.n)
		sprintf(b, "exc c%u ce%u", (exc_ctl.log[0].cause >> 2) & 31, (exc_ctl.log[0].cause >> 28) & 3);
	else
		sprintf(b, r ? "ran" : "?");
}

static void case35(void)
{
	u32 base = base_status();
	static u32 buf[16] __attribute__((aligned(16)));
	SUB("35a") {
		u32 r3 = K0(s_status_wr)(base | ST_CU3), r2 = K0(s_status_wr)(base | ST_CU2);
		u32 r23 = K0(s_status_wr)(base | ST_CU2 | ST_CU3), r0 = K0(s_status_wr)(base & ~(ST_CU1 | ST_CU2 | ST_CU3));
		out("35a Status base=%08x: |CU3 reads %08x, |CU2 reads %08x, |CU2|CU3 reads %08x, CU1-3 cleared reads %08x", base, r3,
		    r2, r23, r0);
	}
	SUB("35b") {
		char a[4][32], c[4][32];
		u32 (*f[4])(u32, u32 *) = {s_cop_qmfc2, s_cop_cfc2, s_cop_vnop, s_cop_sqc2};
		int i;
		for (i = 0; i < 4; i++) {
			cop_s(a[i], f[i], base & ~ST_CU2, buf);
			cop_s(c[i], f[i], base | ST_CU2, buf);
		}
		out("35b COP2 with CU2=0: qmfc2 %s, cfc2 %s, vnop %s, sqc2 %s; with CU2=1: qmfc2 %s, cfc2 %s, vnop %s, sqc2 %s "
		    "(sqc2 vf0 stored %08x %08x %08x %08x)",
		    a[0], a[1], a[2], a[3], c[0], c[1], c[2], c[3], buf[0], buf[1], buf[2], buf[3]);
	}
	SUB("35c") {
		static u32 io[16] __attribute__((aligned(16)));
		static const u32 x[8] = {1, 0x7fffffff, 0x80000000, 0xfffffffe, 2, 1, 0x80000000, 3};
		u32 sts[2] = {base & ~(ST_CU0 | ST_CU1 | ST_CU2 | ST_CU3),
		              (base & ~(ST_CU1 | ST_CU2 | ST_CU3)) | ST_CU0 | ST_KSU_USER};
		char res[2][64];
		int k, i;
		for (k = 0; k < 2; k++) {
			if (k == 1 && !(base & ST_CU0)) {
				strcpy(res[k], "skipped (CU0=0)");
				continue;
			}
			memset(io, 0, sizeof(io));
			memcpy(io, x, 32);
			prep(ACT_RESUME);
			u32 r = s_mmi(sts[k], io);
			int ok = 1;
			for (i = 0; i < 4; i++)
				if (io[8 + i] != x[i] + x[4 + i])
					ok = 0;
			if (io[12] != x[4] || io[13] != x[0] || io[14] != x[5] || io[15] != x[1])
				ok = 0;
			if (exc_ctl.n)
				sprintf(res[k], "exc c%u", (exc_ctl.log[0].cause >> 2) & 31);
			else
				sprintf(res[k], "%s, results %s", r ? "ran" : "?", ok ? "ok" : "WRONG");
		}
		out("35c MMI paddw/pextlw: kernel, Status %08x (CU0-3 off): %s; user, Status %08x (CU0 only): %s", sts[0], res[0],
		    sts[1], res[1]);
	}
#ifdef RISKY
	SUB("35d") {
		char a[32], c[32];
		out("35d COP3 opcode 0x4c000000 next (may hang)");
		checkpoint();
		base = base_status();
		cop_s(a, s_cop_cop3, base & ~ST_CU3, buf);
		cop_s(c, s_cop_cop3, base | ST_CU3, buf);
		out("35d COP3 opcode 0x4c000000: CU3=0 %s; CU3=1 written (reads %08x) %s", a, K0(s_status_wr)(base | ST_CU3), c);
	}
#endif
}

/* ======================= case 36: duplicate VPN2 (M9, risky ELF) ======================= */
static void case36(void)
{
	u32 asid = save_ehi & 0xff, e[4], i;
	static const int ndup[2] = {2, 4};
	int k;
	for (k = 0; k < 2; k++) {
		char id[4] = {'3', '6', (char)('a' + k), 0}, e1[96], e2[96];
		u32 hi = VA_A | asid, st0, st1, st2, st3, idx;
		if (skip(id))
			continue;
		out("%s start: %d INVALID entries (EntryLo 0) with EntryHi %08x at index 46 down", id, ndup[k], hi);
		checkpoint();
		st0 = MFC0(12);
		for (i = 0; i < (u32)ndup[k]; i++) {
			u32 d[4] = {0, hi, 0, 0};
			tlb_write(46 - i, d);
		}
		idx = K0(s_tlbp)(hi);
		st1 = MFC0(12);
		prep(ACT_RESUME);
		s_lw(VA_A + 0x10);
		exc_s(e1, 0, 0);
		st2 = MFC0(12);
		for (i = 0; i < (u32)ndup[k]; i++)
			erase_idx(46 - i);
		st3 = MFC0(12);
		prep(ACT_RESUME);
		s_lw(VA_A + 0x10);
		exc_s(e2, 0, 0);
		out("%s %d dups: tlbp Index=%08x; lw: %s; Status before %08x, after tlbp %08x, after lw %08x, after cleanup %08x "
		    "(TS=%u%u%u); lw after cleanup: %s",
		    id, ndup[k], idx, e1, st0, st1, st2, st3, (st1 >> 21) & 1, (st2 >> 21) & 1, (st3 >> 21) & 1, e2);
	}
	SUB("36c") {
		int bpe;
		const struct ntblk *b = &nt_funcs[3];
		for (bpe = 1; bpe >= 0; bpe--) {
			u32 in[32], cnt = 0, written = 0;
			out("36c start: NT KiFlushTb copy over entries 39-47 (EntryHi 80000000|ASID, EntryLo 0), BPE=%d", bpe);
			checkpoint();
			want_cfg = bpe ? cfg0 : cfg0 & ~CFG_BPE;
			cfg_apply();
			for (i = 39; i < 48; i++) {
				u32 d[4] = {0, 0x60000000 + i * 0x2000, 0x10, 0x10};
				tlb_write(i, d);
			}
			for (i = 0; i < AREA_SZ / 4; i++)
				cbuf[AREA_SYN / 4 + i] = 0x03ff000d;
			u32 entry = fn_place(b, AREA_SYN, 0);
			flush_all();
			reg_markers(in);
			in[8] = 39;
			in[11] = 48;
			in[25] = entry;
			int st = run1(entry, in, WD_CYC, ACT_IRQRESUME, 0);
			MTC0(10, save_ehi);
			want_cfg = cfg0;
			cfg_apply();
			u32 e39[4] = {0}, e47[4] = {0};
			for (i = 39; i < 48; i++) {
				tlb_read(i, e);
				if (i == 39)
					memcpy(e39, e, 16);
				if (i == 47)
					memcpy(e47, e, 16);
				if ((e[1] & ~0x1fffu) == 0x80000000 && (e[1] & 0xff) == asid) {
					cnt++;
					written |= 1u << (i - 39);
				}
			}
			out("36c KiFlushTb BPE=%d: %s; entries with the new EntryHi %u/9 (mask %03x, bit0 = entry 39); t0 after=%u (want 48); "
			    "entry 39 hi/lo0/lo1 %08x %08x %08x, entry 47 %08x %08x %08x",
			    bpe, st == R_OK ? "returned" : st == R_WD ? "watchdog" : "exception", cnt, written, lt_out[8], e39[1],
			    e39[2], e39[3], e47[1], e47[2], e47[3]);
			if (bpe == 0 && !skip("36d")) {
				out("36d start: tlbp for EntryHi %08x with %u matching entries", 0x80000000 | asid, cnt);
				checkpoint();
				u32 s0 = MFC0(12), idx = K0(s_tlbp)(0x80000000 | asid), s1 = MFC0(12);
				for (i = 39; i < 48; i++)
					erase_idx(i);
				out("36d tlbp Index=%08x; Status before %08x after %08x (TS=%u); entries erased, Status %08x", idx, s0, s1,
				    (s1 >> 21) & 1, MFC0(12));
			}
			for (i = 39; i < 48; i++)
				erase_idx(i);
		}
	}
}

/* ======================= case 37: CP0 write/read (M3 rest, M11) ======================= */
static void case37(void)
{
	static const struct {
		const char *nm;
		int reg;
		u32 (*f)(u32);
	} t[] = {
	    {"Index", 0, s_cp0_wr},    {"Random", 1, s_cp1_wr},   {"EntryLo0", 2, s_cp2_wr}, {"EntryLo1", 3, s_cp3_wr},
	    {"Context", 4, s_cp4_wr},  {"PageMask", 5, s_cp5_wr}, {"Wired", 6, s_cp6_wr},    {"BadVAddr", 8, s_cp8_wr},
	    {"EntryHi", 10, s_cp10_wr}, {"Compare", 11, s_cp11_wr}, {"EPC", 14, s_cp14_wr},  {"PRId", 15, s_cp15_wr},
	    {"TagLo", 28, s_cp28_wr},  {"TagHi", 29, s_cp29_wr},  {"ErrorEPC", 30, s_cp30_wr},
	};
	u32 i;
	SUB("37a") for (i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
		u32 (*f)(u32) = (u32(*)(u32))((u32)t[i].f | 0x80000000);
		u32 a = f(0xffffffff), b = f(0), c = f(0xc0123458), d = f(0x80001234);
		out("37a %s ($%d) write ffffffff reads %08x, 0 reads %08x, c0123458 reads %08x, 80001234 reads %08x", t[i].nm,
		    t[i].reg, a, b, c, d);
		MTC0(11, MFC0(9) - 1);
	}
	SUB("37b") {
		u32 a = K0(s_wired_rand)(0), b = K0(s_wired_rand)(20), c = K0(s_wired_rand)(47), d = K0(s_wired_rand)(63);
		out("37b Wired=0: Random %u; Wired=20: Random %u; Wired=47: Random %u; Wired=63: Random %u; Wired now %u", a, b, c, d,
		    MFC0(6));
	}
	SUB("37c") {
		u32 o[4];
		K0(s_cmp0)(o);
		MTC0(11, MFC0(9) - 1);
		out("37c Count=Compare=0 (as KiSystemBegin): Cause IP7 at once %u, after 16 nops %u, after 100 more %u; "
		    "Compare=Count+16, after 32 nops IP7 %u (Cause %08x %08x %08x %08x)",
		    (o[0] >> 15) & 1, (o[1] >> 15) & 1, (o[2] >> 15) & 1, (o[3] >> 15) & 1, o[0], o[1], o[2], o[3]);
	}
	SUB("37d") {
		u32 o[4] = {0xdeadbeef, 0xdeadbeef, 0xdeadbeef, 0xdeadbeef};
		prep(ACT_RESUME);
		s_pcr_rd(o);
		char e1[96];
		out("37d PCCR=%08x PCR0=%08x PCR1=%08x BPC=%08x (%s)", o[0], o[1], o[2], o[3], exc_s(e1, 0, 0));
	}
}

/* ---- driver ---- */
#define COL0 5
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
	int off;
	short len, indent;
};
static struct row rows[4000];
static int nrows;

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
	scr_printf("cp0probe3 page %d/%d", pg + 1, pages);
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
} cases[] = {{30, case30}, {31, case31}, {37, case37}, {32, case32}, {34, case34},
             {35, case35}, {33, case33}, {36, case36}};

int main(void)
{
	int k, row = ROW0 + 1, pg = 0, pages;
	user_status = MFC0(12);
	init_scr();
	scr_setCursor(0);
	scr_setXY(COL0, ROW0);
	scr_printf("cp0probe3: running cases");
	enter();
	kernel_status = save_kstatus;
	cfg0 = want_cfg = MFC0(16);
	choose_index();
	out("CP0PROBE3 BEGIN mask=%08x test index %d, pages PA %08x %08x, Config=%08x PRId=%08x, Status user=%08x kernel=%08x",
	    CASE_MASK, tA, pa[0], pa[1], cfg0, MFC0(15), user_status, kernel_status);
	leave();
	flush_text();
	for (k = 0; k < (int)(sizeof(cases) / sizeof(cases[0])); k++) {
		int c = cases[k].n;
		if (!(CASE_MASK & (1u << (c - 30))))
			continue;
		scr_setXY(COL0, row);
		scr_printf("case %d...", c);
		printf("CP0PROBE3 CASE %d\n", c);
		enter();
		outs("CP0PROBE3 CASE %d", c);
		cases[k].f();
		leave();
		scr_printf(" done");
		row++;
		flush_text();
	}
	enter();
	out("CP0PROBE3 vector entries over all cases: 000=%u 080=%u 100=%u 180=%u 200=%u", tot_hits[0], tot_hits[1], tot_hits[2],
	    tot_hits[3], tot_hits[4]);
	out("CP0PROBE3 END");
	leave();
	flush_text();
	pad_start();
	wrap_rows();
	pages = (nrows + ROWS - 2) / (ROWS - 1);
	for (;;) {
		sio_puts("CP0PROBE3 PAGE\n");
		show_page(pg, pages);
		pg = (pg + wait_page() + pages) % pages;
	}
	return 0;
}
