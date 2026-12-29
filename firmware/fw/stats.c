/* Emulation statistics: r59emu classes and trapping PCs, exceptions given to NT, interrupts and
 * the software interrupt carrier. Printed as "STAT| " lines on SIO: on request (VV_STATS, the
 * Ctrl + Scroll Lock keys, the stats_request word), every PS2STATS seconds (clock ticks) and at restart/halt. */
#include "fw.h"
#include "../common/ps2nt.h"
#include "../../emu/r59emu.h"
#include "sif.h"

extern struct r59emu_state fw_emu_state;
extern struct ps2nt_shared nt_sh;
extern uint32_t nt_exc_counts[32];
extern uint32_t nt_low_n, nt_low_ring[16];
static uint32_t low_last, nm_last;

static struct r59emu_stats es;
static const char *const cname[R59EMU_NCLASS] = {"llsc", "muldiv", "ldsd", "darith", "dother", "cvt",
						 "cmp", "dmove", "single", "bc1", "other"};
static uint32_t period_ticks, ticks;
static uint32_t watch_va, watch_val, watch_lines;
static struct {
	uint32_t cls[2][R59EMU_NCLASS], exc[32], ints, deliver, carrier, teq, apc, dpc, raise, fast, full, fault;
	uint32_t t;
} last;
static uint32_t kbd_state;
volatile uint32_t stats_request; /* test tools: 1 = full dump at the next clock tick, 2 = watchdog report */

void stats_init(void)
{
	const char *e;
	memset(&es, 0, sizeof(es));
	memset(&last, 0, sizeof(last));
	low_last = nt_low_n = 0;
	nm_last = 0;
	fw_emu_state.stats = &es;
	period_ticks = fw_opt_u("PS2STATS", 0) * 100u; /* environment or PS2NT.CFG */
	ticks = 0;
	e = env_get("PS2WATCH");
	watch_va = e ? strtou_(e, 0, 16) & ~3u : 0;
	if ((watch_va & 0xe0000000u) != 0x80000000u || PHYS(watch_va) >= PS2_RAM_SIZE)
		watch_va = 0;
	watch_lines = 0;
	if (watch_va)
		watch_val = *(volatile uint32_t *)PTR(watch_va);
}

/* emulated instructions per class: full path (r59emu.c) + fast path (r59fast.S) */
static uint32_t cls_n[2][R59EMU_NCLASS];
static void collect(void)
{
	static const uint8_t c[][2] = R59FAST_COUNTERS;
	uint32_t i;
	memcpy(cls_n, es.cls, sizeof(cls_n));
	for (i = 0; i < sizeof(c) / sizeof(c[0]); i++) {
		cls_n[0][c[i][1]] += r59fast_area[c[i][0] / 4];
		cls_n[1][c[i][1]] += r59fast_area[c[i][0] / 4 + 1];
	}
}

static uint32_t sum(const uint32_t *v, uint32_t n)
{
	uint32_t i, s = 0;
	for (i = 0; i < n; i++)
		s += v[i];
	return s;
}

/* TLB exceptions given to NT below 0x10000 (ntvec.S): count and the newest 4 (EPC/BadVAddr) */
static void low_line(void)
{
	uint32_t i, n = nt_low_n, m;
	char b[200];
	if (n == low_last)
		return;
	m = (uint32_t)snprintf_(b, sizeof(b), "STAT| low address faults %u (+%u), newest:", n, n - low_last);
	for (i = 0; i < 4 && i < n && m < sizeof(b) - 24; i++) {
		uint32_t e = ((n - i) & 7) * 2;
		m += (uint32_t)snprintf_(b + m, sizeof(b) - m, " %08x/%x", nt_low_ring[e], nt_low_ring[e + 1]);
	}
	b[m++] = '\n';
	b[m] = 0;
	sio_puts(b);
	br_log_async(b);
	low_last = n;
}

/* RI/CpU traps that r59emu did not emulate (NT gets them: illegal instruction): count and the
   newest 4 (EPC/instruction word, 0 = not read/ExcCode) */
static void notmine_line(void)
{
	uint32_t i, n = es.notmine, m;
	char b[200];
	if (n == nm_last)
		return;
	m = (uint32_t)snprintf_(b, sizeof(b), "STAT| not emulated (to NT) %u (+%u), newest:", n, n - nm_last);
	for (i = 0; i < 4 && i < n && m < sizeof(b) - 32; i++) {
		uint32_t e = (n - i) & 7;
		m += (uint32_t)snprintf_(b + m, sizeof(b) - m, " %08x/%08x/%u", es.nm_pc[e], es.nm_insn[e],
					 (es.nm_cause[e] >> 2) & 31);
	}
	b[m++] = '\n';
	b[m] = 0;
	sio_puts(b);
	br_log_async(b);
	nm_last = n;
}

/* indices of the n PC table entries with the most traps, side 0 = kernel PCs, 1 = user PCs, 2 = all */
static uint32_t pc_top(uint32_t side, uint32_t *top, uint32_t max)
{
	uint32_t i, j, k, n = 0;
	for (i = 0; i < R59EMU_PCSLOTS; i++) {
		if (!es.pc_n[i] || (side < 2 && (es.pc_va[i] < 0x80000000u) != side))
			continue;
		for (j = n; j > 0 && es.pc_n[top[j - 1]] < es.pc_n[i]; j--)
			;
		if (j >= max)
			continue;
		for (k = n < max ? n : max - 1; k > j; k--)
			top[k] = top[k - 1];
		top[j] = i;
		if (n < max)
			n++;
	}
	return n;
}

/* "STAT| top k|u N traps: PC/instruction count ...": the hottest PCs of this window (traps, not
   instructions; fast path: 1 of 127 traps is recorded and counts for 127); then the table starts empty
   (PS2STATS on). First "STAT| trap fast N full N (after a fault N)": how the RI/CpU traps were done. */
#define TOP_LINE 8u
static void top_lines(void)
{
	uint32_t side, i, n, m, top[TOP_LINE], all[2] = {0, 0};
	uint32_t fast = r59fast_area[R59FAST_TRAPS / 4], fault = r59fast_area[R59FAST_FAULTS / 4], ful = es.full;
	char b[260];
	snprintf_(b, sizeof(b), "STAT| trap fast %u full %u (after a fault %u)\n", fast - last.fast, ful - last.full,
		  fault - last.fault);
	sio_puts(b);
	br_log_async(b);
	last.fast = fast;
	last.full = ful;
	last.fault = fault;
	for (i = 0; i < R59EMU_PCSLOTS; i++)
		all[es.pc_va[i] < 0x80000000u] += es.pc_n[i];
	for (side = 0; side < 2; side++) {
		n = pc_top(side, top, TOP_LINE);
		if (!n)
			continue;
		m = (uint32_t)snprintf_(b, sizeof(b), "STAT| top %c %u:", side ? 'u' : 'k', all[side]);
		for (i = 0; i < n && m < sizeof(b) - 32; i++)
			m += (uint32_t)snprintf_(b + m, sizeof(b) - m, " %08x/%08x %u", es.pc_va[top[i]],
						 es.pc_w[top[i]], es.pc_n[top[i]]);
		b[m++] = '\n';
		b[m] = 0;
		sio_puts(b);
		br_log_async(b);
	}
	if (period_ticks) {
		memset(es.pc_va, 0, sizeof(es.pc_va));
		memset(es.pc_n, 0, sizeof(es.pc_n));
	}
}

/* deltas since the last line, per emulated second of clock ticks */
static void line(void)
{
	uint32_t i, k, u, dt = ticks - last.t;
	char b[512];
	uint32_t n;
	collect();
	k = sum(cls_n[0], R59EMU_NCLASS) - sum(last.cls[0], R59EMU_NCLASS);
	u = sum(cls_n[1], R59EMU_NCLASS) - sum(last.cls[1], R59EMU_NCLASS);
	n = (uint32_t)snprintf_(b, sizeof(b), "STAT| t %u.%02u s dt %u ticks: emu k %u u %u |", ticks / 100, ticks % 100,
				dt, k, u);
	for (i = 0; i < R59EMU_NCLASS && n < sizeof(b) - 40; i++) {
		uint32_t d = cls_n[0][i] + cls_n[1][i] - last.cls[0][i] - last.cls[1][i];
		if (d)
			n += (uint32_t)snprintf_(b + n, sizeof(b) - n, " %s %u", cname[i], d);
	}
	n += (uint32_t)snprintf_(b + n, sizeof(b) - n, " | sys %u tlb %u | int %u nt %u car %u teq %u apc %u dpc %u raise %u",
				 nt_exc_counts[8] - last.exc[8],
				 nt_exc_counts[1] + nt_exc_counts[2] + nt_exc_counts[3] - last.exc[1] - last.exc[2] - last.exc[3],
				 nt_sh.st.ints - last.ints, nt_sh.st.deliver - last.deliver, nt_sh.st.carrier - last.carrier,
				 nt_sh.st.teq - last.teq, nt_sh.st.soft_apc - last.apc, nt_sh.st.soft_dpc - last.dpc,
				 nt_sh.st.raise - last.raise);
	if (n < sizeof(b) - 2)
		wd_stat(b + n, (uint32_t)(sizeof(b) - 1 - n));
	n = (uint32_t)strlen(b);
	b[n++] = '\n';
	b[n] = 0;
	sio_puts(b);
	br_log_async(b); /* to the IOP log with the next keyboard poll */
	top_lines();
	low_line();
	notmine_line();
	net_stat_line();
	br_inp_line();
	snd_stat_line();
	memcpy(last.cls, cls_n, sizeof(cls_n));
	memcpy(last.exc, nt_exc_counts, sizeof(last.exc));
	last.ints = nt_sh.st.ints;
	last.deliver = nt_sh.st.deliver;
	last.carrier = nt_sh.st.carrier;
	last.teq = nt_sh.st.teq;
	last.apc = nt_sh.st.soft_apc;
	last.dpc = nt_sh.st.soft_dpc;
	last.raise = nt_sh.st.raise;
	last.t = ticks;
}

static void full(void)
{
	static const char *const ecode[32] = {"int", "mod", "tlbl", "tlbs", "adel", "ades", "ibe", "dbe", "sys",
					      "bp", "ri", "cpu", "ov", "tr", "14", "fpe"};
	uint32_t i, top[20], ntop;
	collect();
	sio_printf("STAT| totals after %u.%02u s (%u clock ticks), Count %08x\n", ticks / 100, ticks % 100, ticks,
		   read_count());
	for (i = 0; i < R59EMU_NCLASS; i++)
		sio_printf("STAT| emulated %-6s kernel %10u user %10u\n", cname[i], cls_n[0][i], cls_n[1][i]);
	sio_printf("STAT| emulated total %u (kernel %u, user %u), in delay slots %u, not emulated %u, with an "
		   "exception %u, PCs not recorded %u\n",
		   exc_emulated(), sum(cls_n[0], R59EMU_NCLASS), sum(cls_n[1], R59EMU_NCLASS), es.slot, es.notmine,
		   es.raise, es.pc_lost);
	for (i = 0; i < 16; i++)
		if (nt_exc_counts[i])
			sio_printf("STAT| exceptions to NT: %-4s %u\n", ecode[i], nt_exc_counts[i]);
	low_line();
	notmine_line();
	sio_printf("STAT| interrupts: %u entries, %u to NT (clock %u, level 1 %u, level 2 %u), spurious %u, deferred %u\n",
		   nt_sh.st.ints, nt_sh.st.deliver, nt_sh.st.level[7], nt_sh.st.level[1], nt_sh.st.level[2],
		   nt_sh.st.spurious, nt_sh.st.deferred);
	sio_printf("STAT| carrier: %u entries, %u APC and %u DPC deliveries, %u teq writes, %u IM7 off\n",
		   nt_sh.st.carrier, nt_sh.st.soft_apc, nt_sh.st.soft_dpc, nt_sh.st.teq, nt_sh.st.im7off);
	sio_printf("STAT| RAISE deliveries: %u (refill %u, TLB invalid %u, TLB modified %u, other %u)\n", nt_sh.st.raise,
		   nt_sh.st.refill, nt_sh.st.invalid, nt_sh.st.modified,
		   nt_sh.st.raise - nt_sh.st.refill - nt_sh.st.invalid - nt_sh.st.modified);
	ntop = pc_top(2, top, 20);
	for (i = 0; i < ntop; i++)
		sio_printf("STAT| top pc %2u: %08x %10u %08x\n", i + 1, es.pc_va[top[i]], es.pc_n[top[i]], es.pc_w[top[i]]);
}

void stats_print(uint32_t what)
{
	if (!fw_emu_state.stats)
		return;
	if (what == PS2NT_STATS_FULL)
		full();
	line();
}

/* clock interrupt (every 10 ms). PS2WATCH=kseg0 address (hex): a changed word is logged with
   the tick and the interrupted EPC (debug aid: memory corruption search). */
void stats_tick(void)
{
	ticks++;
	if (stats_request == 2) { /* test tools: watchdog report by hand */
		stats_request = 0;
		wd_manual();
	} else if (stats_request) {
		stats_request = 0;
		stats_print(PS2NT_STATS_FULL);
	}
	if (watch_va) {
		uint32_t v = *(volatile uint32_t *)PTR(watch_va), epc;
		if (v != watch_val && watch_lines < 50) {
			__asm__ volatile("mfc0 %0, $14" : "=r"(epc));
			watch_lines++;
			sio_printf("ARC: watch %08x: %08x -> %08x at tick %u, epc %08x\n", watch_va, watch_val, v, ticks, epc);
		}
		watch_val = v;
	}
	if (period_ticks && ticks - last.t >= period_ticks)
		line();
}

/* scan code bytes from the USB keyboard: Ctrl (1d, e0 1d) held + Scroll Lock (46) */
void stats_key(int b)
{
	if (b == 0xe0)
		return;
	if ((b & 0x7f) == 0x1d)
		kbd_state = !(b & 0x80);
	else if (b == 0x46 && kbd_state) {
		stats_print(PS2NT_STATS_FULL);
		wd_manual();
	}
}
