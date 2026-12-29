/* NT support for the HAL: vector install, r59emu memory checks for mapped addresses, interrupt
 * decision at 0x200, the virtual software interrupts (teq traps, Count/Compare carrier), and the
 * vendor vector services (common/ps2nt.h). Design and IRQL tables: ../../hal/README.md. */
#include "fw.h"
#include "../common/ps2nt.h"
#include "../common/gscons.h"
#include "../../emu/r59emu.h"
#include "sif.h"

extern struct r59emu_frame r59emu_frame0;
extern uint32_t r59emu_next;
extern struct r59emu_state fw_emu_state;
extern uint32_t nt_genexc[];
#define NT_GENEXC_MAX 0x240u /* size of nt_genexc (ntvec.S) */
extern char nt_v000[], nt_v000_end[], nt_v080[], nt_v080_end[], nt_v100[], nt_v100_end[];
extern char nt_v180[], nt_v180_ri[], nt_v180_end[], nt_v200[], nt_v200_end[];
extern void nt_after_emu(void), r59emu_vector(void);
uint32_t nt_tlbprobe(uint32_t ehi);
void nt_tlbread(uint32_t out[4]);
void nt_tlbrestore(uint32_t ehi, uint32_t pagemask, uint32_t lo0, uint32_t lo1);

int fw_ntmode;
void fb_tick(void);
int ntdev_blkinfo(uint32_t unit, struct ps2nt_blkinfo *bi);
int ntdev_blkio(struct ps2nt_blkreq *r);
int ntdev_blkpoll(struct ps2nt_blkreq *r);
int ntdev_fbinfo(struct ps2nt_fbinfo *fi);
int ntdev_fbctl(uint32_t op, uint32_t arg);
void ntdev_fbclut(uint32_t first, uint32_t count, const uint32_t *rgb);
int cons_scancode(void);
struct ps2nt_shared nt_sh;

#define INTC_STAT KSEG1(0x1000f000)
#define INTC_MASK KSEG1(0x1000f010)
#define D_STAT    KSEG1(0x1000e010)
#define T0_COUNT  KSEG1(0x10000000)
#define T1_MODE   KSEG1(0x10000810)
#define T1BIT (1u << PS2NT_INTC_TIM1)
#define VBBIT (1u << 2) /* INTC VBON */
#define IP2 0x0400u
#define IP3 0x0800u
#define IP7 0x8000u
#define SOFT_BITS 0x300u

#define PCRB(a) (*(volatile uint8_t *)PTR(a))
#define PCRW(a) (*(volatile uint32_t *)PTR(a))
static inline uint32_t rd32(uint32_t a) { return *(volatile uint32_t *)PTR(a); }
static inline void wr32(uint32_t a, uint32_t v) { *(volatile uint32_t *)PTR(a) = v; }

#define MFC0(r) ({ uint32_t v_; __asm__ volatile("mfc0 %0, $" #r : "=r"(v_)); v_; })
#define MTC0(r, v) __asm__ volatile("mtc0 %0, $" #r "\n\tsync.p" :: "r"((uint32_t)(v)) : "memory")

static uint32_t di(void)
{
	uint32_t s = MFC0(12);
	MTC0(12, s & ~1u);
	return s;
}

static void ei(uint32_t s)
{
	if (s & 1u)
		MTC0(12, MFC0(12) | 1u);
}

/* vendor vector entry and exit: interrupts off, watchdog check, call time */
#define VV_IN(n) uint32_t f = di(), t_ = wd_vv_in(n)
#define VV_OUT(n) (wd_vv_out(n, t_), ei(f))

/* ---- source masks: hardware mask = enabled & ~deferred & ~inservice ---- */

/* the masks are written from these software values only (interrupts off or EXL = 1), so a
   repeated update writes 0 and cannot flip a bit the wrong way */
uint32_t nt_intc_want(void)
{
	return ((nt_sh.intc_enabled & ~nt_sh.intc_deferred & ~nt_sh.intc_inservice) | wd_intc_own() | fb_intc_own()) &
	       0x7fffu;
}

uint32_t nt_dmac_want(void)
{
	return nt_sh.dmac_enabled & ~nt_sh.dmac_deferred & ~nt_sh.dmac_inservice & 0x3ffu;
}

static void intc_apply(void)
{
	uint32_t want = nt_intc_want();
	uint32_t cur = rd32(INTC_MASK) & 0x7fffu;
	if (cur ^ want)
		wr32(INTC_MASK, cur ^ want); /* a 1 toggles the mask bit */
}

static void dmac_apply(void)
{
	uint32_t want = nt_dmac_want();
	uint32_t cur = (rd32(D_STAT) >> 16) & 0x3ffu;
	if (cur ^ want)
		wr32(D_STAT, (cur ^ want) << 16); /* CIM bits toggle; CIS bits untouched (0 written) */
}

void nt_masks_apply(void)
{
	intc_apply();
	dmac_apply();
}

/* ---- carrier: Count/Compare, IP7 ---- */

/* Compare = Count + d (d doubled until the write is seen in time). The teq path uses a short
   delay: NT requests a software interrupt and then returns (eret) at once; the interrupt must be
   pending at that eret, as Cause.IP0/IP1 would be on an R4000 (else user code runs before a
   user APC: seen with the first thread of smss). */
static void carrier_arm_d(uint32_t d)
{
	uint32_t c;
	for (;;) {
		c = MFC0(9) + d;
		MTC0(11, c);
		if ((int32_t)(MFC0(9) - c) < 0 || (MFC0(13) & IP7))
			return;
		d <<= 1; /* Count passed Compare before the write took effect */
	}
}

static void carrier_arm(void)
{
	carrier_arm_d(64);
}

static void carrier_disarm(void)
{
	MTC0(11, MFC0(9) + 0x80000000u); /* clears IP7 */
}

static uint32_t pending_any(void)
{
	return nt_sh.intc_deferred | nt_sh.dmac_deferred | (PCRW(PS2NT_PCR_SOFT) & SOFT_BITS);
}

uint32_t nt_pending(void)
{
	return fw_ntmode ? pending_any() : 0;
}

void nt_carrier_rearm(void)
{
	carrier_arm();
}

/* sources in pend whose level is above irql: the ones of the highest level -> *best/return;
   the ones not above irql -> *defer */
static uint32_t pick(uint32_t pend, const uint8_t *lvl, uint32_t irql, uint32_t *defer, uint32_t *best)
{
	uint32_t s, bl = 0, bm = 0, d = 0;
	for (s = 0; s < 16; s++) {
		uint32_t L;
		if (!(pend & (1u << s)))
			continue;
		L = lvl[s];
		if (L > irql) {
			if (L > bl) {
				bl = L;
				bm = 0;
			}
			if (L == bl)
				bm |= 1u << s;
		} else
			d |= 1u << s;
	}
	*defer = d;
	*best = bl;
	return bm;
}

static uint32_t above(uint32_t set, const uint8_t *lvl, uint32_t irql)
{
	uint32_t s, r = 0;
	for (s = 0; s < 16; s++)
		if ((set & (1u << s)) && lvl[s] > irql)
			r |= 1u << s;
	return r;
}

/* IP7 entry: deferred sources that are deliverable now go back into the masks; APC/DPC
   requests that are deliverable go into the image. If something stays pending that this IRQL
   blocks, IP7 stays pending and Status.IM7 is cleared: NT's next IRQL change writes IM7 again
   from the IRQL table. */
static uint32_t carrier(uint32_t irql)
{
	uint32_t img = 0, v = PCRW(PS2NT_PCR_SOFT) & SOFT_BITS, d;
	nt_sh.st.carrier++;
	wd_carrier();
	d = above(nt_sh.intc_deferred, nt_sh.intc_level, irql);
	if (d) {
		nt_sh.intc_deferred &= ~d;
		intc_apply();
	}
	d = above(nt_sh.dmac_deferred, nt_sh.dmac_level, irql);
	if (d) {
		nt_sh.dmac_deferred &= ~d;
		dmac_apply();
	}
	if ((v & 0x200u) && irql < 2) {
		img |= 0x200u;
		nt_sh.st.soft_dpc++;
	}
	if ((v & 0x100u) && irql < 1) {
		img |= 0x100u;
		nt_sh.st.soft_apc++;
	}
	if (img || !(nt_sh.intc_deferred | nt_sh.dmac_deferred | (v & ~img))) {
		carrier_disarm(); /* NT acknowledges a delivery with a teq, which re-arms if needed */
		return img;
	}
	MTC0(12, MFC0(12) & ~IP7);
	nt_sh.st.im7off++;
	return 0;
}

/* Timer 1 tick (100 ms, EXL = 1): deferred sources that the current IRQL allows go back into
   the masks. Normally the carrier does it when the IRQL drops; but an interrupt exit restores the
   Status saved at entry: if IM7 was off then (a DPC request blocked at IRQL 2) and the clock came
   in at IRQL 7 meanwhile (an ISR longer than one tick), no carrier entry follows and the clock
   stays deferred for good (seen in PCSX2: manual watchdog report inside the clock EOI). */
static uint32_t recheck_n;

static void recheck(uint32_t irql)
{
	uint32_t di_ = above(nt_sh.intc_deferred, nt_sh.intc_level, irql);
	uint32_t dd_ = above(nt_sh.dmac_deferred, nt_sh.dmac_level, irql);
	if (!(di_ | dd_))
		return;
	nt_sh.intc_deferred &= ~di_;
	nt_sh.dmac_deferred &= ~dd_;
	intc_apply();
	dmac_apply();
	if (++recheck_n <= 10) {
		char m[120];
		snprintf_(m, sizeof(m), "ARC: NT: deferred INTC %x DMAC %x given back at IRQL %u by the timer 1 tick (%u)\n",
			  di_, dd_, irql, recheck_n);
		sio_puts(m);
		br_log_async(m);
	}
}

uint32_t nt_recheck_count(void)
{
	return recheck_n;
}

uint32_t nt_im7fix; /* carrier taken with Status.IM7 off (IRQL table has it on) */

/* 0x200 entry (EXL = 1). Returns 1 with the Cause image in PCR+0xff0 to enter NT's handler:
   virtual IP(L-1) for the highest deliverable level L, as an R4000 with 8 lines would show. */
uint32_t nt_intr(void)
{
	uint32_t cause = MFC0(13), status = MFC0(12);
	uint32_t pend = cause & status & (IP2 | IP3 | IP7);
	uint32_t irql = PCRB(PS2NT_PCR_IRQL), img = 0, ib = 0, db = 0, im = 0, dm = 0, d, best, top;
	int defer = 0;

	/* IP7 pending with IM7 off although NT's mask for this IRQL has it: a carrier entry cleared
	   IM7 and the Status was kept that way (KiIdleLoop takes its Status once at boot, right after
	   KeLowerIrql(2); an interrupt exit restores the Status of its entry); deferred sources and
	   APC/DPC would wait for ever. Any entry (timer 1 every 100 ms) takes the carrier then.
	   recheck() covers deferred sources with no carrier pending. */
	if ((cause & IP7) && !(status & IP7) && irql < 8 && (PCRB(0xfffff500u + irql) & 0x80u)) {
		pend |= IP7;
		nt_im7fix++;
	}

	fw_emu_state.llbit = 0;
	nt_sh.st.ints++;
	wd_check(0);
	if (pend & IP2) {
		uint32_t p = rd32(INTC_STAT) & rd32(INTC_MASK) & 0x7fffu, own = p & (T1BIT | VBBIT);
		if (p & VBBIT) { /* GS vblank: frame buffer upload, never given to NT */
			wr32(INTC_STAT, VBBIT);
			p &= ~VBBIT;
			fb_vblank();
			br_input_tick();
		}
		if (p & T1BIT) { /* firmware watchdog timer: never given to NT */
			wr32(INTC_STAT, T1BIT);
			wr32(T1_MODE, (rd32(T1_MODE) & 0x3ffu) | 0x400u);
			p &= ~T1BIT;
			wd_t1();
			recheck(irql);
		}
		if (own && !p && !(pend & (IP3 | IP7)))
			return 0;
		if ((p & (1u << PS2NT_INTC_TIM0)) && (wd_stress & PS2NT_STRESS_LATE)) {
			static uint32_t n;
			if (++n % 97 == 0) { /* test: handler late by 0-12 ms */
				uint32_t t = MFC0(9), w = (MFC0(9) * 2654435761u >> 8) % 3538944u;
				while (MFC0(9) - t < w)
					;
			}
		}
		im = pick(p, nt_sh.intc_level, irql, &d, &ib);
		if (im & (1u << PS2NT_INTC_TIM0)) {
			wd_clock();
			fb_tick();
			stats_tick();
			cpu_tick();
		}
		if (d) {
			nt_sh.intc_deferred |= d;
			nt_sh.st.deferred++;
			defer = 1;
		}
	}
	if (pend & IP3) {
		uint32_t s = rd32(D_STAT), p = s & (s >> 16) & 0x3ffu;
		dm = pick(p, nt_sh.dmac_level, irql, &d, &db);
		if (d) {
			nt_sh.dmac_deferred |= d;
			nt_sh.st.deferred++;
			defer = 1;
		}
	}
	best = ib > db ? ib : db;
	if (best) {
		if (ib == best)
			nt_sh.intc_inservice |= im;
		if (db == best)
			nt_sh.dmac_inservice |= dm;
		img |= 1u << (7 + best);
	}
	if (pend & IP2)
		intc_apply();
	if (pend & IP3)
		dmac_apply();
	if (pend & IP7) {
		img |= carrier(irql);
		/* APC or DPC together with a device or clock interrupt: NT handles only the higher one and
		   returns; the carrier enters again at that return */
		if (best && (img & SOFT_BITS))
			carrier_arm();
	} else if (defer)
		carrier_arm();
	wd_ring(1, MFC0(14), (cause & 0xff00u) | irql << 16, img >> 8);
	if (!img) {
		nt_sh.st.spurious++;
		return 0;
	}
	PCRW(PS2NT_PCR_CAUSE) = (cause & ~0x0000ff7cu) | img;
	nt_sh.st.deliver++;
	for (top = 8; top > 0 && !(img & (1u << (7 + top))); top--)
		;
	nt_sh.st.level[top]++;
	return 1;
}

/* 0x180 Trap entry (EXL = 1). A kernel teq zero,zero,0x3c0+r (patch group D) writes the virtual
   Cause bits: PCR+0xff8 = r & 0x300. Returns 0 (eret, EPC moved) or 1 (NT's handler). */
int nt_mem_check(uint32_t va, unsigned size, int store);

/* NT debug services seen as breakpoints (no debugger attached): DbgPrint (break 0x14: a0 text,
   a1 length) and image loads (break 0x17: a0 STRING of the name) go to SIO as "NT| " lines.
   Only memory that is mapped now is read. */
static uint32_t nt_break_lines;

/* n > 0; a range that wraps is not readable */
static int readable(uint32_t va, uint32_t n)
{
	uint32_t last = va + n - 1;
	if (last < va)
		return 0;
	for (;; va = (va | 0xfffu) + 1) {
		if (nt_mem_check(va, 1, 0))
			return 0;
		if ((va | 0xfffu) >= last)
			return 1;
	}
}

/* byte copy from guest memory (any alignment); 0 = not readable */
static int guest_read(void *d, uint32_t va, uint32_t n)
{
	volatile const uint8_t *s = PTR(va);
	uint8_t *p = d;
	if (!readable(va, n))
		return 0;
	while (n--)
		*p++ = *s++;
	return 1;
}

static void nt_break_log(uint64_t *gpr, uint32_t epc, uint32_t cause)
{
	uint32_t insn, code, a0 = (uint32_t)gpr[4], a1 = (uint32_t)gpr[5], len, i, str[2], si[4];
	char line[160];
	const char *txt;
	if (cause & 0x80000000u)
		epc += 4;
	if (nt_break_lines >= 2000 || !guest_read(&insn, epc, 4))
		return;
	if ((insn & 0xfc00003fu) != 0x0000000du)
		return;
	code = (insn >> 16) & 0x3ffu;
	if (code == 0x17 || code == 0x18) {
		if (!guest_read(str, a0, 8))
			return;
		a1 = str[0] & 0xffffu;
		txt = (const char *)PTR(str[1]);
	} else if (code == 0x14) {
		txt = (const char *)PTR(a0);
	} else {
		/* 6 overflow, 7 divide by zero (compiler checks): which code raised it */
		static uint32_t n67;
		if ((code == 6 || code == 7) && n67 < 20) {
			snprintf_(line, sizeof(line), "NT| %sbreak %u (%s) at %08x\n", epc < 0x80000000u ? "(user) " : "",
				  code, code == 7 ? "divide by zero" : "overflow", epc);
			sio_puts(line);
			br_log_async(line);
			n67++;
		}
		return;
	}
	if (a1 > sizeof(line) - 56)
		a1 = sizeof(line) - 56;
	if (!a1 || !readable(U32(txt), a1))
		return;
	len = (uint32_t)snprintf_(line, sizeof(line), "NT| %s%s ", code == 0x14 ? "" : code == 0x17 ? "load " : "unload ",
				  epc < 0x80000000u ? "(user)" : "");
	for (i = 0; i < a1 && len < sizeof(line) - 2; i++) {
		char c = txt[i];
		if (c == '\n' || c == '\r') {
			if (i + 1 < a1)
				c = ' ';
			else
				continue;
		}
		line[len++] = (c >= 0x20 && c < 0x7f) ? c : '.';
	}
	/* a1 = KD_SYMBOLS_INFO: BaseOfDll, ProcessId, CheckSum, SizeOfImage */
	if (code == 0x17 && len < sizeof(line) - 40 && guest_read(si, (uint32_t)gpr[5], 16))
		len += (uint32_t)snprintf_(line + len, sizeof(line) - len, " at %08x size %x pid %x", si[0], si[3], si[1]);
	line[len++] = '\n';
	line[len] = 0;
	sio_puts(line);
	nt_break_lines++;
	/* image loads also go to the log file, without the directory (iop/tools/trapmap.py) */
	if (code == 0x17) {
		char m[80];
		const char *p = line, *q;
		for (q = line; *q && *q != '\n' && !(q[0] == ' ' && q[1] == 'a' && q[2] == 't' && q[3] == ' '); q++)
			if (*q == '/' || *q == '\\')
				p = q + 1;
		if (p != line) {
			snprintf_(m, sizeof(m), "NT| load %s", p);
			br_log_async(m);
		} else
			br_log_async(line);
	}
}

/* PCSX2 only (PRId 0x2e20; the console reads 0x2e43): the interpreter tests interrupts at
   branches, so after NT's eret to user mode a user APC (carrier pending at the eret) is taken
   only after the first branch of the user code; the APC context then holds the effects of
   those instructions (seen: smss read its IAT before the loader APC snapped it). At the three
   exit-to-user sites (teq 0x3cc, t0 = user PSR, t3 = UserApcPending << 8, t1 = return PC) the
   return PC becomes a user stub in the free end of the user shared data page
   (user view 0x7fffef00, wired TLB entry 1): "lui k1; ori k1; jr k1": its branch lets PCSX2 take the interrupt with EPC = the
   real return PC and no user register changed (k1 is not preserved for user code). */
#define APC_STUB_VA 0x7fffef00u
static int apc_stub = -1;
static uint32_t apc_exits[3]; /* from the HAL */

static int apc_exit_site(uint32_t epc)
{
	static int told;
	if (epc == apc_exits[0] || epc == apc_exits[1] || epc == apc_exits[2])
		return 1;
	if (!told++)
		sio_printf("ARC: nt: teq 0x3cc at %08x is not an exit site: no APC stub\n", epc);
	return 0;
}

static void apc_stub_redirect(uint64_t *gpr, uint32_t epc)
{
	uint32_t t[4], ehi = MFC0(10), pm = MFC0(5), lo0 = MFC0(2), lo1 = MFC0(3), idx, pa, fir, i;
	volatile uint32_t *st;
	if (apc_stub < 0) {
		const char *e = env_get("PS2APCSTUB");
		apc_stub = e ? (int)strtou_(e, 0, 10) : (MFC0(15) & 0xffffu) == 0x2e20u;
		sio_printf("ARC: nt: user APC stub for the PCSX2 interrupt timing: %s\n", apc_stub ? "on" : "off");
	}
	if (!apc_stub || !apc_exit_site(epc))
		return;
	idx = nt_tlbprobe(0xffffe000u | (ehi & 0xffu));
	if (idx & 0x80000000u) {
		MTC0(10, ehi);
		return;
	}
	nt_tlbread(t);
	MTC0(10, ehi);
	MTC0(5, pm);
	MTC0(2, lo0);
	MTC0(3, lo1);
	pa = ((t[0] >> 6) & 0x00ffffffu) << 12;
	if (!(t[0] & 2) || pa >= PS2_RAM_SIZE)
		return;
	fir = (uint32_t)gpr[9];
	st = (volatile uint32_t *)PTR(KSEG0(pa + (APC_STUB_VA & 0xfffu)));
	st[0] = 0x3c1b0000u | (fir >> 16);    /* lui k1, hi */
	st[1] = 0x377b0000u | (fir & 0xffffu); /* ori k1, k1, lo */
	st[2] = 0x03600008u;                   /* jr k1 */
	st[3] = 0;                             /* nop */
	i = 0x80000000u | (APC_STUB_VA & 0x1fc0u); /* I cache index of the stub line, both ways */
	__asm__ volatile("sync.l\n\tcache 0x18, 0(%0)\n\tsync.l\n\tsync.p\n\tcache 0x07, 0(%1)\n\tsync.p\n\t"
			 "cache 0x07, 1(%1)\n\tsync.p" ::"r"(st), "r"(i) : "memory");
	gpr[9] = APC_STUB_VA;
}

uint32_t nt_teq(uint64_t *gpr)
{
	uint32_t epc = MFC0(14), cause = MFC0(13), insn, code, v;
	if (!(cause & 0x80000000u) && (epc & 0xe0000003u) == 0x80000000u && PHYS(epc) < PS2_RAM_SIZE) {
		insn = *(volatile uint32_t *)PTR(epc);
		code = (insn >> 6) & 0x3ffu;
		if ((insn & 0xffff003fu) == 0x34u && code >= 0x3c0u && code <= 0x3dfu) {
			v = (uint32_t)gpr[code - 0x3c0u] & SOFT_BITS;
			PCRW(PS2NT_PCR_SOFT) = v;
			wd_ring(2, epc, code, v >> 8);
			wd_check(1);
			if (code == 0x3cc && (gpr[8] & 0x10) && (gpr[11] & 0x100) && (gpr[9] >> 31) == 0)
				apc_stub_redirect(gpr, epc);
			nt_sh.st.teq++;
			MTC0(14, epc + 4);
			if (pending_any()) {
				static uint32_t n;
				if (!(wd_stress & PS2NT_STRESS_NOARM) || ++n % 64)
					carrier_arm_d(8);
			} else
				carrier_disarm();
			return 0;
		}
	}
	if (((cause >> 2) & 0x1f) == 9)
		nt_break_log(gpr, epc, cause);
	fw_emu_state.llbit = 0;
	return 1;
}

/* ---- r59emu memory check for NT (EXL = 1): never faults. kseg0/kseg1: RAM only. Mapped
   addresses: tlbp with the current ASID; no entry = refill, V = 0 = invalid, store with D = 0 =
   modified. CP0 state is restored. */
int nt_mem_check(uint32_t va, unsigned size, int store)
{
	uint32_t seg = va & 0xe0000000u, ehi, pm, lo0, lo1, idx, t[4], half, lo;
	int r = 0;
	if (seg == 0x80000000u || seg == 0xa0000000u)
		return PHYS(va) + size <= PS2_RAM_SIZE ? 0 : R59EMU_EXC_DBE;
	ehi = MFC0(10);
	pm = MFC0(5);
	lo0 = MFC0(2);
	lo1 = MFC0(3);
	idx = nt_tlbprobe((va & ~0x1fffu) | (ehi & 0xffu));
	if (idx & 0x80000000u)
		r = (store ? R59EMU_EXC_TLBS : R59EMU_EXC_TLBL) | R59EMU_HOOK_REFILL;
	else {
		nt_tlbread(t);
		half = ((t[2] | 0x1fffu) + 1) >> 1;
		lo = (va & half) ? t[1] : t[0];
		if (!(lo & 2u))
			r = store ? R59EMU_EXC_TLBS : R59EMU_EXC_TLBL;
		else if (store && !(lo & 4u))
			r = R59EMU_EXC_MOD;
	}
	nt_tlbrestore(ehi, pm, lo0, lo1);
	if (r) {
		nt_sh.st.raise++;
		if (r & R59EMU_HOOK_REFILL)
			nt_sh.st.refill++;
		else if (r == R59EMU_EXC_MOD)
			nt_sh.st.modified++;
		else
			nt_sh.st.invalid++;
	}
	return r;
}

/* ---- install ---- */

static void put(uint32_t off, const char *b, const char *e)
{
	memcpy(PTR(KSEG0(off)), b, (size_t)(e - b));
}

static int nt_install(const struct ps2nt_install *p)
{
	const volatile uint32_t *src;
	uint32_t i, co, fast;
	if (!p || p->magic != PS2NT_MAGIC || (p->genexc & 0xe0000003u) != 0x80000000u)
		return 1;
	co = p->cause_off;
	if (!(p->flags & PS2NT_INSTF_LAYOUT) || p->size > NT_GENEXC_MAX || (p->size & 3) || co >= p->size || (co & 3))
		return 1;
	for (i = 0; i < 3; i++)
		apc_exits[i] = p->exits[i];
	src = PTR(p->genexc);
	if (src[co / 4] != 0x400f6800u) {
		sio_printf("ARC: NT install: KiGeneralException at %08x: word %08x at %x is not mfc0 t7,Cause\n",
			   p->genexc, src[co / 4], co);
		return 2;
	}
	for (i = 0; i < p->size / 4; i++)
		nt_genexc[i] = src[i];
	nt_genexc[co / 4] = 0x8c0ffff0u; /* lw t7,-16(zero): Cause image from PCR+0xff0 */
	memset(&nt_sh, 0, sizeof(nt_sh));
	nt_sh.magic = PS2NT_MAGIC;
	nt_sh.stress = wd_stress;
	PCRW(PS2NT_PCR_SOFT) = 0;
	PCRW(PS2NT_PCR_CAUSE) = 0;
	fw_emu_state.llbit = 0;
	r59emu_next = U32(nt_after_emu);
	/* NT runs user threads with Status.UX = 1 (user PSR 0x...cb3, seen) and ntdll uses 64-bit
	   ops (DDIVU in user mode, seen at ntdll 0x77f7c33c); the R5900 has no UX bit */
	fw_emu_state.opts |= R59EMU_OPT_USER64;
	fast = fw_opt_u("PS2FAST", 1);
	if (fw_emu_state.stats)
		fw_emu_state.stats->sampled = fast;
	fw_ntmode = 1;
	put(0x000, nt_v000, nt_v000_end);
	put(0x080, nt_v080, nt_v080_end);
	put(0x100, nt_v100, nt_v100_end);
	put(0x180, nt_v180, nt_v180_end);
	if (!fast) /* PS2FAST=0: all RI traps take the full path */
		*(volatile uint32_t *)PTR(KSEG0(0x180 + (uint32_t)(nt_v180_ri - nt_v180))) =
			0x08000000u | ((U32(r59emu_vector) >> 2) & 0x3ffffffu);
	put(0x200, nt_v200, nt_v200_end);
	carrier_disarm();
	flush_all();
	{
		/* the 0x200 path for an interrupt that came in after a disable (never happens in PCSX2) */
		extern uint32_t nt_late_ie[2];
		extern char nt_late_test_ret[];
		void nt_late_test(void);
		uint32_t c0 = nt_late_ie[0];
		char m[96];
		nt_late_test();
		snprintf_(m, sizeof(m), "ARC: NT: late-interrupt entry test: %s (count +%u, EPC %08x)\n",
			  nt_late_ie[0] == c0 + 1 && nt_late_ie[1] == U32(nt_late_test_ret) ? "ok" : "FAILED",
			  nt_late_ie[0] - c0, nt_late_ie[1]);
		nt_late_ie[0] = c0;
		nt_late_ie[1] = 0;
		sio_puts(m);
		br_log_async(m);
	}
	wd_nt_start();
	intc_apply();
	sio_printf("ARC: NT vectors installed (000 %u, 180 %u, 200 %u bytes), handler copy %08x from %08x, emulator fast path %s\n",
		   (uint32_t)(nt_v000_end - nt_v000), (uint32_t)(nt_v180_end - nt_v180),
		   (uint32_t)(nt_v200_end - nt_v200), U32(nt_genexc), p->genexc, fast ? "on" : "off (PS2FAST=0)");
	return 0;
}

/* ---- vendor vector services (o32 thunks vv_N in start.S) ---- */

uint32_t arc_vv_0(void)
{
	return PS2NT_MAGIC;
}

void arc_vv_1(const char *s, uint32_t n)
{
	VV_IN(1);
	gscons_write(s, n);
	VV_OUT(1);
}

void arc_vv_2(const char *s, uint32_t n)
{
	uint32_t i;
	VV_IN(2);
	for (i = 0; i < n; i++)
		sio_putc(s[i]);
	if (n > 5 && n < 256 && !memcmp(s, "STAT|", 5)) { /* a driver's statistics line: also to the IOP log */
		char b[256];
		memcpy(b, s, n);
		b[n] = 0;
		br_log_async(b);
	}
	VV_OUT(2);
}

int arc_vv_3(const struct ps2nt_install *p)
{
	VV_IN(3);
	int r = nt_install(p);
	VV_OUT(3);
	return r;
}

struct ps2nt_shared *arc_vv_4(void)
{
	nt_sh.emulated = exc_emulated();
	return &nt_sh;
}

void arc_vv_5(uint32_t vec, uint32_t level)
{
	uint32_t b;
	VV_IN(5);
	if (vec >= PS2NT_VEC_INTC && vec < PS2NT_VEC_INTC + 15) {
		b = 1u << (vec - PS2NT_VEC_INTC);
		nt_sh.intc_level[vec - PS2NT_VEC_INTC] = (uint8_t)level;
		nt_sh.intc_deferred &= ~b;
		nt_sh.intc_inservice &= ~b;
		if (level)
			nt_sh.intc_enabled |= b;
		else
			nt_sh.intc_enabled &= ~b;
		intc_apply();
	} else if (vec >= PS2NT_VEC_DMAC && vec < PS2NT_VEC_DMAC + 10) {
		b = 1u << (vec - PS2NT_VEC_DMAC);
		nt_sh.dmac_level[vec - PS2NT_VEC_DMAC] = (uint8_t)level;
		nt_sh.dmac_deferred &= ~b;
		nt_sh.dmac_inservice &= ~b;
		if (level)
			nt_sh.dmac_enabled |= b;
		else
			nt_sh.dmac_enabled &= ~b;
		dmac_apply();
	}
	VV_OUT(5);
}

void arc_vv_6(uint32_t vec)
{
	VV_IN(6);
	if (vec >= PS2NT_VEC_INTC && vec < PS2NT_VEC_INTC + 15) {
		nt_sh.intc_inservice &= ~(1u << (vec - PS2NT_VEC_INTC));
		intc_apply();
	} else if (vec >= PS2NT_VEC_DMAC && vec < PS2NT_VEC_DMAC + 10) {
		nt_sh.dmac_inservice &= ~(1u << (vec - PS2NT_VEC_DMAC));
		dmac_apply();
	}
	VV_OUT(6);
	if ((wd_stress & PS2NT_STRESS_LONGCLK) && vec == PS2NT_VEC_INTC + PS2NT_INTC_TIM0) {
		static uint32_t n;
		if (++n % 200 == 0) { /* test: clock routine 12 ms long, interrupts on: the next tick is deferred */
			uint32_t t = MFC0(9);
			while (MFC0(9) - t < 3538944u)
				;
		}
	}
}

void arc_vv_7(const char *why)
{
	di();
	if (why && !strcmp(why, "HalReturnToFirmware")) /* NT: halt or power down */
		fw_halt_black(why);
	fw_halt(why ? why : "HAL");
}

/* ---- device services for the NT drivers (ntdev.c, cons.c) ---- */

int arc_vv_8(uint32_t unit, struct ps2nt_blkinfo *bi)
{
	VV_IN(8);
	int r = ntdev_blkinfo(unit, bi);
	VV_OUT(8);
	return r;
}

int arc_vv_9(struct ps2nt_blkreq *r)
{
	VV_IN(9);
	int v = ntdev_blkio(r);
	VV_OUT(9);
	return v;
}

int arc_vv_10(struct ps2nt_blkreq *r)
{
	VV_IN(10);
	int v = ntdev_blkpoll(r);
	VV_OUT(10);
	return v;
}

int arc_vv_11(struct ps2nt_fbinfo *fi)
{
	VV_IN(11);
	int r = ntdev_fbinfo(fi);
	VV_OUT(11);
	return r;
}

int arc_vv_12(uint32_t op, uint32_t arg)
{
	VV_IN(12);
	int r = ntdev_fbctl(op, arg);
	VV_OUT(12);
	return r;
}

void arc_vv_13(uint32_t first, uint32_t count, const uint32_t *rgb)
{
	VV_IN(13);
	ntdev_fbclut(first, count, rgb);
	VV_OUT(13);
}

int arc_vv_14(void)
{
	VV_IN(14);
	int r = cons_scancode();
	VV_OUT(14);
	return r;
}

int arc_vv_15(struct ps2nt_mouse *m)
{
	VV_IN(15);
	int r = mouse_read(m, 0);
	VV_OUT(15);
	return r;
}

int arc_vv_17(struct ps2nt_mouse *m)
{
	VV_IN(17);
	int r = mouse_read(m, 1);
	VV_OUT(17);
	return r;
}

void arc_vv_18(uint32_t op, uint32_t arg)
{
	VV_IN(18);
	if (op == PS2NT_KBDCTL_LEDS) /* NT Scroll 1 / Num 2 / Caps 4 -> HID Num 1 / Caps 2 / Scroll 4 */
		br_kbd_leds(((arg & 2) ? 1u : 0) | ((arg & 4) ? 2u : 0) | ((arg & 1) ? 4u : 0));
	else if (op == PS2NT_KBDCTL_TYPEMATIC)
		br_kbd_typematic(arg >> 16, (arg & 0xffff) ? 1000u / (arg & 0xffff) : 0);
	VV_OUT(18);
}

/* network adapter (net.c) */
int arc_vv_19(struct ps2nt_netinfo *ni)
{
	VV_IN(19);
	int r = net_vv_info(ni);
	VV_OUT(19);
	return r;
}

int arc_vv_20(const void *frame, uint32_t len)
{
	VV_IN(20);
	int r = net_vv_send(frame, len);
	VV_OUT(20);
	return r;
}

int arc_vv_21(void *buf, uint32_t max)
{
	VV_IN(21);
	int r = net_vv_recv(buf, max);
	VV_OUT(21);
	return r;
}

int arc_vv_22(uint32_t op, uint32_t arg)
{
	VV_IN(22);
	int r = net_vv_ctl(op, arg);
	VV_OUT(22);
	return r;
}

int arc_vv_23(struct ps2nt_netstats *st)
{
	VV_IN(23);
	int r = net_vv_stats(st);
	VV_OUT(23);
	return r;
}

/* 24, 25: free; return -1 */
int arc_vv_24(void)
{
	return -1;
}

int arc_vv_25(void)
{
	return -1;
}

/* sound (snd.c) */
int arc_vv_26(struct ps2nt_sndinfo *si)
{
	VV_IN(26);
	int r = snd_vv_info(si);
	VV_OUT(26);
	return r;
}

int arc_vv_27(const void *pcm, uint32_t len, uint32_t fmt, uint32_t flags)
{
	VV_IN(27);
	int r = snd_vv_write(pcm, len, fmt, flags);
	VV_OUT(27);
	return r;
}

int arc_vv_28(uint32_t op, uint32_t arg)
{
	VV_IN(28);
	int r = snd_vv_ctl(op, arg);
	VV_OUT(28);
	return r;
}

void arc_vv_16(uint32_t what)
{
	VV_IN(16);
	stats_print(what);
	VV_OUT(16);
}
