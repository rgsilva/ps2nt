/* sifprobe: runs the firmware's own SIF layer (../../firmware/fw/sif.c, compiled in unchanged)
 * while the Sony EE kernel is still installed, with interrupts off, against ntbridge.irx. One
 * variant per raw section; after each one the Sony/ps2sdk SIF state is put back and the result
 * lines go to the screen first, then to printf (ps2link). Output format: README.md. */
#include <kernel.h>
#include <sifrpc.h>
#include <loadfile.h>
#include <sbv_patches.h>
#include <debug.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "../../firmware/fw/sif.h"
#include "../../iop/ntbridge/ntbridge.h"

#define BUILD "sifprobe " __DATE__ " " __TIME__
#define K1(a) (*(volatile u32 *)(0xa0000000u | (a)))
#define D5_CHCR 0x1000c000u
#define D5_QWC 0x1000c020u
#define D6_CHCR 0x1000c400u
#define D6_MADR 0x1000c410u
#define D6_TADR 0x1000c430u
#define D_STAT 0x1000e010u
#define INTC_MASK 0x1000f010u
#define ST_IE 1u
#define ST_EIE 0x10000u
#define COUNT_MS 294912u

extern unsigned char irx_ntbridge[], irx_ntbridge_end[];
extern u32 read_count(void);
extern u32 status_get(void);
extern void status_set(u32 v);

struct cmd_data_hdr {
	void *pktbuf, *unused, *iopbuf;
};
extern struct cmd_data_hdr _sif_cmd_data;

/* ---- output: lines kept in a buffer, shown on screen, then printf ---- */
static char outbuf[24 * 1024];
static unsigned outlen, shown;
static int sif_ok = 1;

static void out(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void out(const char *fmt, ...)
{
	va_list ap;
	int n;
	if (outlen > sizeof(outbuf) - 200)
		return;
	va_start(ap, fmt);
	n = vsnprintf(outbuf + outlen, sizeof(outbuf) - outlen - 2, fmt, ap);
	va_end(ap);
	if (n < 0)
		return;
	if (n > (int)(sizeof(outbuf) - outlen - 2))
		n = sizeof(outbuf) - outlen - 2;
	outlen += n;
	while (outlen && (outbuf[outlen - 1] == '\n' || outbuf[outlen - 1] == '\r'))
		outlen--;
	outbuf[outlen++] = '\n';
	outbuf[outlen] = 0;
}

/* new lines to the screen, then (if SIF works) one printf per line */
static void flush_out(void)
{
	unsigned i = shown, s;
	while (i < outlen) {
		s = i;
		while (i < outlen && outbuf[i] != '\n')
			i++;
		scr_printf("%.*s\n", (int)(i - s > 79 ? 79 : i - s), outbuf + s);
		i++;
	}
	if (sif_ok) {
		i = shown;
		while (i < outlen) {
			s = i;
			while (i < outlen && outbuf[i] != '\n')
				i++;
			printf("%.*s\n", (int)(i - s), outbuf + s);
			i++;
		}
	}
	shown = outlen;
}

/* fw.h services used by sif.c */
static char tag[8];
void sio_puts(const char *s)
{
	out("%s sio: %s", tag, s);
}

void sio_printf(const char *fmt, ...)
{
	char b[200];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(b, sizeof(b), fmt, ap);
	va_end(ap);
	out("%s sio: %s", tag, b);
}

static void dump_pr(const char *fmt, ...)
{
	char b[200];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(b, sizeof(b), fmt, ap);
	va_end(ap);
	out("%s %s", tag, b);
}

static void delay_ms(u32 ms)
{
	u32 t0 = read_count();
	while (read_count() - t0 < ms * COUNT_MS)
		;
}

/* ---- the variants ---- */
struct variant {
	const char *name;
	u32 opt;
	int masks; /* clear INTC and D_STAT masks as takeover.S does */
	u32 gap_ms; /* pause between CHANGE_SADDR and the bind */
};
static const struct variant vars[] = {
	{"default (Sony form: IOP tag + data in one REF)", 0, 0, 0},
	{"masks cleared as at the takeover", 0, 1, 0},
	{"D6 CHCR DIR=1 (0x185)", SIF_OPT_D6DIR, 0, 0},
	{"D5 stopped and re-armed at init", SIF_OPT_D5RESET, 0, 0},
	{"normal mode, one DMA each (Linux)", SIF_OPT_NORMAL, 0, 0},
#ifdef PROBE_SPLIT
	{"old split form (IOP tag by its own REF)", SIF_OPT_SPLIT, 0, 0},
#endif
};
#define NVARS (sizeof(vars) / sizeof(vars[0]))

static unsigned char xbuf[1024] __attribute__((aligned(64)));
static int works[NVARS];

static int raw_ping(void)
{
	volatile struct ntb_req *q = (volatile struct ntb_req *)(0xa0000000u | ((u32)xbuf & 0x1fffffffu));
	volatile struct ntb_rep *r = (volatile struct ntb_rep *)q;
	u32 i;
	for (i = 0; i < sizeof(xbuf) / 4; i++)
		((volatile u32 *)q)[i] = 0;
	q->magic = NTB_MAGIC;
	q->op = NTB_PING;
	q->seq = 77;
	__asm__ volatile("sync.l" ::: "memory");
	if (sif_call_start(NTB_PING, (u32)xbuf & 0x1fffffffu, NTB_HDR, (u32)xbuf & 0x1fffffffu, NTB_HDR + 64))
		return -1;
	if (sif_rpc_wait(1000))
		return -2;
	if (r->magic != NTB_MAGIC || r->seq != 77)
		return -3;
	return (int)r->result;
}

/* RPC call with 448 bytes of data (more than 7 qwords: the split part of the Sony form):
   the IOP prints the text; NTB_OK = done */
static int raw_log(unsigned v)
{
	volatile struct ntb_req *q = (volatile struct ntb_req *)(0xa0000000u | ((u32)xbuf & 0x1fffffffu));
	volatile struct ntb_rep *r = (volatile struct ntb_rep *)q;
	volatile char *t = (volatile char *)q + NTB_HDR;
	u32 i, n = 448;
	char line[80];
	for (i = 0; i < NTB_HDR / 4; i++)
		((volatile u32 *)q)[i] = 0;
	snprintf(line, sizeof(line), "SIFPROBE V%u raw LOG call, 448 bytes of data: ", v);
	for (i = 0; line[i]; i++)
		t[i] = line[i];
	for (; i < n - 2; i++)
		t[i] = (char)('a' + i % 26);
	t[n - 2] = '\n';
	t[n - 1] = 0;
	q->magic = NTB_MAGIC;
	q->op = NTB_LOG;
	q->len = n - 1;
	q->seq = 78;
	__asm__ volatile("sync.l" ::: "memory");
	if (sif_call_start(NTB_LOG, (u32)xbuf & 0x1fffffffu, NTB_HDR + n, (u32)xbuf & 0x1fffffffu, NTB_HDR))
		return -1;
	if (sif_rpc_wait(1000))
		return -2;
	if (r->magic != NTB_MAGIC || r->seq != 78)
		return -3;
	return (int)r->status;
}

/* ps2sdk RPC after a restore, with a timeout: 0 = works */
static SifRpcClientData_t cd __attribute__((aligned(64)));
static unsigned char cbuf[256] __attribute__((aligned(64)));
static int sony_ping(u32 ms)
{
	struct ntb_req *q = (struct ntb_req *)cbuf;
	u32 t0 = read_count();
	memset(cbuf, 0, sizeof(cbuf));
	q->magic = NTB_MAGIC;
	q->op = NTB_PING;
	if (SifCallRpc(&cd, NTB_PING, SIF_RPC_M_NOWAIT, cbuf, NTB_HDR, cbuf, NTB_HDR + 64, NULL, NULL) < 0)
		return -1;
	while (SifCheckStatRpc(&cd))
		if (read_count() - t0 > ms * COUNT_MS)
			return -2;
	FlushCache(0);
	return ((struct ntb_rep *)cbuf)->magic == NTB_MAGIC ? 0 : -3;
}

static void run(unsigned v, u32 iopbuf, u32 pktbuf)
{
	const struct variant *x = &vars[v];
	u32 st, d5, dstat, imask, t0, t_bind, d6madr, d6tadr;
	int r_init, r_bind = -9, r_ping = -9, r_log = -9, r_rest, d5_rearmed = 0;
	snprintf(tag, sizeof(tag), "V%u", v);
	scr_printf("V%u %s: running (a hang here = this variant)\n", v, x->name);
	FlushCache(0);
	ee_kmode_enter();
	st = status_get();
	status_set(st & ~(ST_IE | ST_EIE));
	d5 = K1(D5_CHCR);
	d6madr = K1(D6_MADR);
	d6tadr = K1(D6_TADR);
	dstat = K1(D_STAT);
	imask = K1(INTC_MASK);
	if (x->masks) {
		K1(INTC_MASK) = imask;
		K1(D_STAT) = dstat & 0x03ff0000u;
	}
	sif_opt = x->opt;
	sif_regdump(dump_pr);
	r_init = sif_init(iopbuf);
	sif_regdump(dump_pr);
	if (x->gap_ms)
		delay_ms(x->gap_ms);
	t0 = read_count();
	if (!r_init) {
		r_bind = sif_bind(NTB_SID, 1500);
		t_bind = (read_count() - t0) / 295;
		if (!r_bind)
			r_ping = raw_ping();
		if (r_ping == NTB_VERSION)
			r_log = raw_log(v);
		sif_regdump(dump_pr);
	} else {
		t_bind = 0;
	}
	/* restore: late replies drained into our buffer, then (in the form that works on the
	   console: the default) the IOP sends to the ps2sdk buffer again, D5 armed, masks as found */
	t0 = read_count();
	while (read_count() - t0 < (sif.busy ? 1000u : 100u) * COUNT_MS)
		sif_service();
	sif_opt = 0;
	K1(D_STAT) = 0x60u; /* CIS5, CIS6 from our transfers */
	r_rest = sif_set_saddr(pktbuf);
	K1(D_STAT) = 0x40u;
	/* the Sony kernel continues its D6 chain from MADR/TADR */
	K1(D6_MADR) = d6madr;
	K1(D6_TADR) = d6tadr;
	if (!(K1(D5_CHCR) & 0x100u)) {
		K1(D5_CHCR) = 0;
		K1(D5_QWC) = 0;
		K1(D5_CHCR) = 0x184u;
		d5_rearmed = 1;
	}
	if (x->masks) {
		K1(INTC_MASK) = imask;
		K1(D_STAT) = dstat & 0x03ff0000u;
	}
	status_set(st);
	ee_kmode_exit();
	works[v] = !r_init && !r_bind && r_ping == NTB_VERSION && r_log == NTB_OK;
	out("V%u %s: init %d bind %d ping %d log %d (%u tries, %u us) %s", v, works[v] ? "WORKS" : "FAILS", r_init,
	    r_bind, r_ping, r_log, (unsigned)sif.bind_tries, (unsigned)t_bind, x->name);
	out("V%u entry D5_CHCR %08x D6 MADR %08x TADR %08x D_STAT %08x INTC_MASK %08x", v, d5, d6madr, d6tadr, dstat,
	    imask);
	out("V%u restore: saddr %d, D5 %s", v, r_rest,
	    d5_rearmed ? "re-armed" : "was running");
	flush_out();
	if (sony_ping(2000)) {
		sif_ok = 0;
		out("V%u RESTORE FAILED: ps2sdk RPC does not answer; output on screen only", v);
		flush_out();
		for (;;)
			SleepThread();
	}
}

int main(void)
{
	int id, res = 0, i;
	u32 iopbuf, pktbuf;
	SifInitRpc(0);
	init_scr();
	out("SIFPROBE %s", BUILD);
	flush_out();
	sbv_patch_enable_lmb();
	id = SifExecModuleBuffer(irx_ntbridge, (u32)(irx_ntbridge_end - irx_ntbridge), 0, NULL, &res);
	out("SIFPROBE ntbridge.irx (debug build) %u bytes: id %d, result %d", (unsigned)(irx_ntbridge_end - irx_ntbridge),
	    id, res);
	for (i = 0; i < 200 && !cd.server; i++) {
		if (SifBindRpc(&cd, NTB_SID, 0) < 0)
			break;
		if (!cd.server)
			delay_ms(5);
	}
	iopbuf = SifGetReg(SIF_SYSREG_SUBADDR);
	pktbuf = (u32)_sif_cmd_data.pktbuf;
	out("SIFPROBE ps2sdk bind %s, ping %d; IOP buffer %08x, ps2sdk receive buffer %08x", cd.server ? "ok" : "FAILED",
	    cd.server ? sony_ping(2000) : -9, iopbuf, pktbuf);
	snprintf(tag, sizeof(tag), "S");
	ee_kmode_enter();
	sif_regdump(dump_pr);
	ee_kmode_exit();
	flush_out();
	if (!cd.server || !iopbuf) {
		out("SIFPROBE no bridge: stop");
		flush_out();
		SleepThread();
	}
	for (i = 0; i < (int)NVARS; i++)
		run((unsigned)i, iopbuf, pktbuf);
	{
		char b[64] = "";
		for (i = 0; i < (int)NVARS; i++)
			if (works[i])
				snprintf(b + strlen(b), sizeof(b) - strlen(b), " V%d", i);
		out("SIFPROBE working variants:%s", b[0] ? b : " none");
	}
	out("SIFPROBE END");
	flush_out();
	SleepThread();
	return 0;
}
