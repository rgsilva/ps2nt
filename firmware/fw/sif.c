/* SIF without the Sony EE kernel: SIF1 DMA (EE -> IOP, channel 6), SIF0 receive (IOP -> EE,
 * channel 5), the sifcmd packet layer and the client side of SIF RPC (bind, call), by polling.
 * Wire format as the Sony EE kernel and the ps2sdk EE sifcmd/sifrpc use it (iop/README.md):
 *   EE -> IOP: per transfer one IOP tag qword {IOP address | bit 30 INT | bit 31 ERT, words, 0, 0}
 *   and the data, sent by a DMA chain of REF tags as Sony's SifSetDma builds it: the IOP tag and
 *   the first data qwords (up to 7) copied into one buffer and sent by one REF, the rest of the
 *   data by a second REF in place. The command packet goes last with INT | ERT, REFE.
 *   (An IOP tag sent by a REF of its own works in PCSX2 only: on the console the IOP gets garbage.)
 *   IOP -> EE: the IOP sends EE DMA tags in the stream; channel 5 runs in chain mode with TIE
 *   (CHCR 0x184) and stops after the packet; it is started again after each packet.
 * Buffers that DMA reads or writes are 64-byte aligned and padded; the CPU uses them only through
 * kseg1 (packets, tags) or with explicit D cache writeback/invalidate (data buffer). */
#include "fw.h"
#include "sif.h"

#define D5_CHCR KSEG1(0x1000c000)
#define D5_MADR KSEG1(0x1000c010)
#define D5_QWC  KSEG1(0x1000c020)
#define D5_TADR KSEG1(0x1000c030)
#define D6_CHCR KSEG1(0x1000c400)
#define D6_MADR KSEG1(0x1000c410)
#define D6_QWC  KSEG1(0x1000c420)
#define D6_TADR KSEG1(0x1000c430)
#define D_CTRL  KSEG1(0x1000e000)
#define D_STAT  KSEG1(0x1000e010)
#define D_PCR   KSEG1(0x1000e020)
#define D_ENABLER KSEG1(0x1000f520)
#define SBUS(n) KSEG1(0x1000f200 + (n))
#define INTC_STAT KSEG1(0x1000f000)
#define INTC_MASK KSEG1(0x1000f010)
#define CHCR_STR 0x100u
#define CHCR_CHAIN_TIE 0x084u
#define STAT_CIS5 (1u << 5)
#define STAT_CIS6 (1u << 6)

#define SIF_CMD_CHANGE_SADDR 0x80000000u
#define SIF_CMD_RPC_END      0x80000008u
#define SIF_CMD_RPC_BIND     0x80000009u
#define SIF_CMD_RPC_CALL     0x8000000au
#define IOPTAG_INT 0x40000000u
#define IOPTAG_ERT 0x80000000u

#define COUNT_MS 294912u

static uint64_t sif_t0; /* start of the running call (fw_now64) */

static inline uint32_t rd32(uint32_t a) { return *(volatile uint32_t *)PTR(a); }
static inline void wr32(uint32_t a, uint32_t v) { *(volatile uint32_t *)PTR(a) = v; }

/* DMA memory: used only through kseg1 */
static uint32_t rx_mem[32] __attribute__((aligned(64)));     /* receive packet buffer (128 bytes) */
static uint64_t tag_mem[8] __attribute__((aligned(64)));     /* EE chain: 4 tags of one qword (2 x 64 bits) */
static uint32_t ioptag_mem[16] __attribute__((aligned(64))); /* IOP tags of SIF_OPT_SPLIT: 2 qwords (+ pad) */
static uint32_t tx_mem[16] __attribute__((aligned(64)));     /* command packet (64 bytes) */

struct sif_state sif;
uint32_t sif_opt;

/* per transfer: IOP tag + up to 7 data qwords (data, packet) */
static uint32_t cp_mem[2][32] __attribute__((aligned(64)));

static volatile uint32_t *u32k1(void *p)
{
	return (volatile uint32_t *)PTR(KSEG1(PHYS(p)));
}

static void sync_l(void)
{
	__asm__ volatile("sync.l" ::: "memory");
}

void sif_dcache_wbinv(const void *p, uint32_t len)
{
	uint32_t a = U32(p) & ~63u, e = U32(p) + len;
	for (; a < e; a += 64) {
		__asm__ volatile("sync.l\n\tcache 0x18, 0(%0)\n\tsync.l" ::"r"(a) : "memory");
	}
}

static int d6_wait(uint32_t ms)
{
	uint32_t t0 = read_count();
	while (rd32(D6_CHCR) & CHCR_STR)
		if (read_count() - t0 > ms * COUNT_MS)
			return -1;
	return 0;
}

static void d5_arm(void)
{
	wr32(D5_QWC, 0);
	wr32(D5_CHCR, CHCR_CHAIN_TIE | CHCR_STR);
	sif.d5_arms++;
}

/* IOP tag + the first data qwords into copy buffer k, REF tag(s) at tg[n]; returns the new n.
   src_k1 = the data through kseg1, src = its physical address. */
static uint32_t add_xfer(volatile uint64_t *tg, uint32_t n, int k, uint32_t iopw0, const volatile uint32_t *src_k1,
			 uint32_t src, uint32_t size, int last)
{
	volatile uint32_t *c = u32k1(cp_mem[k]);
	uint32_t q = size / 16, first = q < 8 ? q : 7, i;
	c[0] = iopw0;
	c[1] = size / 4;
	c[2] = 0;
	c[3] = 0;
	for (i = 0; i < first * 4; i++)
		c[4 + i] = src_k1[i];
	tg[2 * n++] = ((q < 8 && last) ? 0 : (3ull << 28)) | (first + 1) | ((uint64_t)PHYS(cp_mem[k]) << 32);
	if (q >= 8)
		tg[2 * n++] = (last ? 0 : (3ull << 28)) | (q - 7) | ((uint64_t)((src + 112) & 0x1fffffffu) << 32);
	return n;
}

static int d6_normal(int k, uint32_t qwc)
{
	if (d6_wait(1000)) {
		sif.err_d6++;
		return -1;
	}
	sync_l();
	wr32(D_STAT, STAT_CIS6);
	wr32(D6_MADR, PHYS(cp_mem[k]));
	wr32(D6_QWC, qwc);
	wr32(D6_CHCR, 0x181u); /* from memory, normal, TIE, STR */
	return 0;
}

/* Sends one command packet (64 bytes, the header is filled here) with optional extra data
   (physical address src, IOP address dest, size a multiple of 16). */
static int sif_send(uint32_t cid, const uint32_t *pkt, uint32_t src, uint32_t dest, uint32_t size)
{
	volatile uint32_t *tx = u32k1(tx_mem), *it = u32k1(ioptag_mem);
	volatile uint64_t *tg = (volatile uint64_t *)PTR(KSEG1(PHYS(tag_mem)));
	volatile uint32_t *sk = (volatile uint32_t *)PTR(KSEG1(src & 0x1fffffffu));
	uint32_t i, n = 0, pw0 = (sif.iopbuf & 0x00ffffffu) | IOPTAG_INT | IOPTAG_ERT;
	if (d6_wait(1000)) {
		sif.err_d6++;
		return -1;
	}
	for (i = 4; i < 16; i++)
		tx[i] = pkt[i];
	tx[0] = 64u | (size << 8); /* psize, dsize */
	tx[1] = size ? dest : 0;
	tx[2] = cid;
	tx[3] = pkt[3];
	if ((sif_opt & SIF_OPT_NORMAL) && size <= 112) {
		/* Linux: one normal-mode DMA per transfer */
		if (size) {
			add_xfer(tg, 0, 0, dest & 0x00ffffffu, sk, src, size, 0);
			if (d6_normal(0, 1 + size / 16))
				return -1;
		}
		add_xfer(tg, 0, 1, pw0, tx, PHYS(tx_mem), 64, 1);
		if (d6_normal(1, 5))
			return -1;
		sif.sent++;
		return 0;
	}
	if (sif_opt & SIF_OPT_SPLIT) {
		/* the IOP tag by a REF of its own (PCSX2 only) */
		if (size) {
			it[0] = dest & 0x00ffffffu;
			it[1] = size / 4;
			it[2] = 0;
			it[3] = 0;
			tg[2 * n++] = (3ull << 28) | 1u | ((uint64_t)PHYS(&ioptag_mem[0]) << 32);
			tg[2 * n++] = (3ull << 28) | (size / 16) | ((uint64_t)(src & 0x1fffffffu) << 32);
		}
		it[4] = pw0;
		it[5] = 64 / 4;
		it[6] = 0;
		it[7] = 0;
		tg[2 * n++] = (3ull << 28) | 1u | ((uint64_t)PHYS(&ioptag_mem[4]) << 32);
		tg[2 * n++] = (0ull << 28) | 4u | ((uint64_t)PHYS(tx_mem) << 32);
	} else {
		if (size)
			n = add_xfer(tg, n, 0, dest & 0x00ffffffu, sk, src, size, 0);
		n = add_xfer(tg, n, 1, pw0, tx, PHYS(tx_mem), 64, 1);
	}
	for (i = 0; i < n; i++)
		tg[2 * i + 1] = 0;
	sync_l();
	wr32(D_STAT, STAT_CIS6);
	wr32(D6_QWC, 0);
	wr32(D6_TADR, PHYS(tag_mem));
	wr32(D6_CHCR, CHCR_CHAIN_TIE | CHCR_STR | ((sif_opt & SIF_OPT_D6DIR) ? 1u : 0));
	sif.sent++;
	return 0;
}

/* One received packet: copies it out, starts channel 5 again. 1 = a packet in *out. */
static int sif_recv(uint32_t out[32])
{
	volatile uint32_t *rx = u32k1(rx_mem);
	uint32_t i, psize;
	if (!(rd32(D_STAT) & STAT_CIS5) || (rd32(D5_CHCR) & CHCR_STR))
		return 0;
	if (wd_stress & SIF_STRESS_SLOW) { /* test: a reply is taken 1 ms after it is first seen (console latency) */
		static uint32_t seen;
		if (!seen) {
			seen = read_count() | 1;
			return 0;
		}
		if (read_count() - seen < COUNT_MS)
			return 0;
		seen = 0;
	}
	psize = rx[0] & 0xff;
	for (i = 0; i < 32; i++)
		out[i] = rx[i];
	rx[0] = 0;
	sync_l();
	wr32(D_STAT, STAT_CIS5);
	d5_arm();
	if (!psize || psize > 128) {
		sif.rx_empty++;
		return 0;
	}
	sif.received++;
	return 1;
}

static void sif_dispatch(const uint32_t *p)
{
	/* RPC end: header(4), rec_id, pkt_addr, rpc_id, cd, cid, sd, buf, cbuf */
	if (p[2] == SIF_CMD_RPC_END && p[7] == sif.client_token && sif.busy) {
		if (p[8] == SIF_CMD_RPC_BIND) {
			sif.server = p[9];
			sif.server_buf = p[10];
		}
		sif.busy = 0;
		sif.done = 1;
		return;
	}
	sif.rx_other++;
	if (sif.rx_other <= 8)
		sio_printf("ARC: sif: packet cid %08x ignored (busy %u): %08x %08x %08x %08x %08x %08x %08x %08x\n", p[2],
			   sif.busy, p[4], p[5], p[6], p[7], p[8], p[9], p[10], p[11]);
}

void sif_service(void)
{
	uint32_t pkt[32];
	while (sif_recv(pkt))
		sif_dispatch(pkt);
}

int sif_init(uint32_t iopbuf)
{
	uint32_t chcr = rd32(D5_CHCR);
	uint32_t pkt[16];
	memset(&sif, 0, sizeof(sif));
	sif.d5_entry = chcr;
	sif.stat_entry = rd32(D_STAT);
	sif.iopbuf = iopbuf;
	sif.client_token = 0x50324e54u; /* "TN2P": opaque to the IOP, echoed in RPC end packets */
	flush_all();
	memset((void *)u32k1(rx_mem), 0, sizeof(rx_mem));
	wr32(D_CTRL, rd32(D_CTRL) | 1);
	if (sif_opt & SIF_OPT_D5RESET) {
		wr32(D5_CHCR, 0);
		wr32(D5_QWC, 0);
		wr32(D5_MADR, 0);
		wr32(D_STAT, STAT_CIS5);
		d5_arm();
	} else if (!(chcr & CHCR_STR)) {
		wr32(D_STAT, STAT_CIS5);
		d5_arm();
	}
	sio_printf("ARC: sif: IOP command buffer %08x, D5_CHCR %08x at entry, receive buffer %08x\n", iopbuf, chcr,
		   PHYS(rx_mem));
	memset(pkt, 0, sizeof(pkt));
	pkt[4] = PHYS(rx_mem); /* SIF_CMD_CHANGE_SADDR: new EE receive buffer */
	if (sif_send(SIF_CMD_CHANGE_SADDR, pkt, 0, 0, 0))
		return -1;
	if (d6_wait(1000))
		return -1;
	sif.ready = 1;
	return 0;
}

int sif_set_saddr(uint32_t ee_addr)
{
	uint32_t pkt[16];
	memset(pkt, 0, sizeof(pkt));
	pkt[4] = ee_addr;
	if (sif_send(SIF_CMD_CHANGE_SADDR, pkt, 0, 0, 0))
		return -1;
	return d6_wait(1000);
}

/* RPC call or bind, started; sif_rpc_poll() completes it */
static int rpc_start(uint32_t cid, uint32_t *pkt, uint32_t src, uint32_t dest, uint32_t size)
{
	if (!sif.ready || sif.busy)
		return -1;
	/* the IOP echoes cd (not rpc_id) in the end packet: a new token per call */
	sif.client_token = 0x50320000u | (sif.rpc_id & 0xffffu);
	pkt[7] = sif.client_token;
	sif.done = 0;
	sif.busy = 1;
	sif_t0 = fw_now64();
	if (sif_send(cid, pkt, src, dest, size)) {
		sif.busy = 0;
		return -1;
	}
	return 0;
}

int sif_bind(uint32_t sid, uint32_t ms)
{
	uint32_t pkt[16], tries = 0;
	uint64_t t0 = fw_now64();
	while (fw_now64() - t0 < (uint64_t)ms * COUNT_MS) {
		memset(pkt, 0, sizeof(pkt));
		pkt[4] = 0;                 /* rec_id */
		pkt[5] = PHYS(tx_mem);      /* pkt_addr */
		pkt[6] = ++sif.rpc_id;      /* rpc_id */
		pkt[7] = sif.client_token;  /* cd */
		pkt[8] = sid;               /* sid */
		sif.server = 0;
		tries++;
		sif.bind_tries++;
		if (rpc_start(SIF_CMD_RPC_BIND, pkt, 0, 0, 0))
			return -1;
		if (sif_rpc_wait(1000)) {
			sif.busy = 0;
			continue;
		}
		if (sif.server) {
			sio_printf("ARC: sif: bound to server %08x on try %u: IOP server data %08x, buffer %08x\n", sid,
				   tries, sif.server, sif.server_buf);
			return 0;
		}
		{
			uint32_t t1 = read_count();
			while (read_count() - t1 < 10 * COUNT_MS)
				;
		}
	}
	return -1;
}

/* binds a second server; the bridge server (sif.server) stays the default */
int sif_bind_to(uint32_t sid, uint32_t ms, uint32_t *server, uint32_t *server_buf)
{
	uint32_t s0 = sif.server, b0 = sif.server_buf;
	int r = sif_bind(sid, ms);
	*server = r ? 0 : sif.server;
	*server_buf = r ? 0 : sif.server_buf;
	sif.server = s0;
	sif.server_buf = b0;
	return r;
}

/* starts a call: send data at physical src (ssize bytes) into the server buffer, reply of rsize
   bytes to physical recv. Sizes multiples of 16. */
int sif_call_start(uint32_t fno, uint32_t src, uint32_t ssize, uint32_t recv, uint32_t rsize)
{
	return sif_call_start_to(sif.server, sif.server_buf, fno, src, ssize, recv, rsize);
}

/* the same for another bound server (sif_bind_to) */
int sif_call_start_to(uint32_t server, uint32_t server_buf, uint32_t fno, uint32_t src, uint32_t ssize, uint32_t recv,
		      uint32_t rsize)
{
	uint32_t pkt[16];
	if (!server)
		return -1;
	memset(pkt, 0, sizeof(pkt));
	pkt[4] = 0;
	pkt[5] = PHYS(tx_mem);
	pkt[6] = ++sif.rpc_id;
	pkt[7] = sif.client_token;
	pkt[8] = fno;
	pkt[9] = ssize;
	pkt[10] = recv;
	pkt[11] = rsize;
	pkt[12] = 1;               /* rmode: IOP sends an RPC end packet */
	pkt[13] = server;
	sif.calls++;
	return rpc_start(SIF_CMD_RPC_CALL, pkt, src, server_buf, ssize);
}

/* 1 = done, 0 = still running, -1 = no call */
int sif_rpc_poll(void)
{
	if (!sif.busy && !sif.done)
		return -1;
	sif_service();
	if (sif.done) {
		sif.done = 0;
		return 1;
	}
	return 0;
}

int sif_rpc_wait(uint32_t ms)
{
	int r;
	while ((r = sif_rpc_poll()) == 0)
		if (fw_now64() - sif_t0 > (uint64_t)ms * COUNT_MS) {
			sif.timeouts++;
			sio_printf("ARC: sif: call timed out after %u ms (D5_CHCR %08x D6_CHCR %08x D_STAT %08x)\n",
				   (uint32_t)((fw_now64() - sif_t0) / COUNT_MS),
				   rd32(D5_CHCR), rd32(D6_CHCR), rd32(D_STAT));
			return -1;
		}
	return r < 0 ? -1 : 0;
}

void sif_regdump(void (*pr)(const char *fmt, ...))
{
	volatile uint32_t *rx = u32k1(rx_mem);
	pr("SIF D5 CHCR %08x MADR %08x QWC %08x TADR %08x\r\n", rd32(D5_CHCR), rd32(D5_MADR), rd32(D5_QWC),
	   rd32(D5_TADR));
	pr("SIF D6 CHCR %08x MADR %08x QWC %08x TADR %08x\r\n", rd32(D6_CHCR), rd32(D6_MADR), rd32(D6_QWC),
	   rd32(D6_TADR));
	pr("SIF D_CTRL %08x D_STAT %08x D_PCR %08x ENABLER %08x\r\n", rd32(D_CTRL), rd32(D_STAT), rd32(D_PCR),
	   rd32(D_ENABLER));
	pr("SIF F200 %08x F210 %08x F220 %08x F230 %08x\r\n", rd32(SBUS(0x00)), rd32(SBUS(0x10)), rd32(SBUS(0x20)),
	   rd32(SBUS(0x30)));
	pr("SIF F240 %08x F260 %08x INTC STAT %08x MASK %08x\r\n", rd32(SBUS(0x40)), rd32(SBUS(0x60)), rd32(INTC_STAT),
	   rd32(INTC_MASK));
	pr("SIF at init D5_CHCR %08x D_STAT %08x, IOP buffer %08x\r\n", sif.d5_entry, sif.stat_entry, sif.iopbuf);
	pr("SIF sent %u recv %u empty %u other %u tmo %u d6err %u arms %u bind %u\r\n", sif.sent, sif.received,
	   sif.rx_empty, sif.rx_other, sif.timeouts, sif.err_d6, sif.d5_arms, sif.bind_tries);
	pr("SIF rx %08x %08x %08x %08x %08x %08x\r\n", rx[0], rx[1], rx[2], rx[3], rx[4], rx[5]);
}
