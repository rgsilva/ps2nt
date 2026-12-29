/* ntnet.irx: raw Ethernet frames for ps2nt (ntnet.h). Registered as the netman network stack:
 * smap gives every received frame to the receive ring (AllocRxPacket/EnQRxPacket) and takes
 * frames to send from the transmit ring (NextTxPacket/DeQTxPacket). ntbridge moves frames
 * between the rings and the firmware (ntnet_xfer). Both rings hold frame records (ntnet.h) in
 * one contiguous byte area each; a record never crosses the end of its ring. */
#include "irx_imports.h"
#include "ntnet.h"
#include <netman.h>
#include <speedregs.h>
#include <smapregs.h>

IRX_ID("ntnet", 1, 1);

extern struct irx_export_table _exp_ntnet;

#define RXRING 65536u
#define TXRING 32768u

/* record states (second u16 of a record in a ring) */
#define R_FILL  0 /* receive: smap is copying the frame */
#define R_READY 1
#define R_DEAD  2 /* skipped */
#define R_WRAP  3 /* the rest of the ring up to its end is unused */

struct rec {
	unsigned short len, state;
};

static unsigned char rxr[RXRING] __attribute__((aligned(64)));
static unsigned char txr[TXRING] __attribute__((aligned(64)));
static volatile unsigned int rx_head, rx_tail, rx_count; /* free-running byte offsets; READY records */
static volatile unsigned int tx_head, tx_tail;
static struct ntnet_stats st;
static unsigned char mac[6], have_mac, mcast[NTNET_MAXMCAST][6];
static unsigned int filter, nmcast, link_state = NTNET_LINK_UNKNOWN, rxmode_base, rxmode_read, registered;
static void (*log_hook)(const char *line);

/* one line: through ntbridge's hook (printf + log file) once it is set, else printf */
static void say(const char *s)
{
	if (log_hook)
		log_hook(s);
	else
		printf("%s\n", s);
}

static void hex2(char *p, unsigned int v)
{
	p[0] = "0123456789abcdef"[(v >> 4) & 15];
	p[1] = "0123456789abcdef"[v & 15];
}

/* ---- receive ring (smap's thread fills, the RPC thread empties) ---- */

/* L2 demux hook: 1 = the frame goes to NT. Frames for the IOP itself (a disk protocol) would be
   taken here; today every frame goes to NT. */
static int for_nt(const unsigned char *f, unsigned int len)
{
	(void)f;
	(void)len;
	return 1;
}

static int wanted(const unsigned char *f)
{
	unsigned int i;
	if (filter & NTNET_F_PROMISCUOUS)
		return 1;
	if (f[0] & 1) {
		if ((f[0] & f[1] & f[2] & f[3] & f[4] & f[5]) == 0xff)
			return (filter & NTNET_F_BROADCAST) != 0;
		if (filter & NTNET_F_ALL_MULTICAST)
			return 1;
		if (filter & NTNET_F_MULTICAST)
			for (i = 0; i < nmcast; i++)
				if (!memcmp(f, mcast[i], 6))
					return 1;
		return 0;
	}
	return (filter & NTNET_F_DIRECTED) && (!have_mac || !memcmp(f, mac, 6));
}

static void *rx_alloc(unsigned int size, void **payload)
{
	unsigned int need = NTNET_REC(size), off, room, waste;
	struct rec *r;
	int x;
	*payload = 0;
	if (!filter) {
		st.rx_closed++;
		return 0;
	}
	if (size > 2048) {
		st.rx_drop_alloc++;
		return 0;
	}
	CpuSuspendIntr(&x);
	off = rx_head & (RXRING - 1);
	room = RXRING - (rx_head - rx_tail);
	waste = RXRING - off < need ? RXRING - off : 0;
	if (room < waste + need) {
		st.rx_drop_full++;
		CpuResumeIntr(x);
		return 0;
	}
	if (waste) {
		((struct rec *)(rxr + off))->state = R_WRAP;
		rx_head += waste;
		off = 0;
	}
	r = (struct rec *)(rxr + off);
	r->len = (unsigned short)size;
	r->state = R_FILL;
	rx_head += need;
	if (rx_head - rx_tail > st.rx_peak)
		st.rx_peak = rx_head - rx_tail;
	CpuResumeIntr(x);
	*payload = r + 1;
	return r;
}

static void rx_free(void *p)
{
	if (p)
		((struct rec *)p)->state = R_DEAD;
}

static void rx_enq(void *p)
{
	struct rec *r = p;
	const unsigned char *f = (const unsigned char *)(r + 1);
	int x;
	if (!r)
		return;
	if (r->len < NTNET_MIN_FRAME || !wanted(f) || !for_nt(f, r->len)) {
		st.rx_drop_filter++;
		r->state = R_DEAD;
		return;
	}
	CpuSuspendIntr(&x);
	st.rx_frames++;
	st.rx_bytes += r->len;
	rx_count++;
	r->state = R_READY;
	CpuResumeIntr(x);
}

/* copies READY records to out (up to max bytes); returns bytes, *n = records */
static unsigned int rx_take(unsigned char *out, unsigned int max, unsigned int *n)
{
	unsigned int done = 0, off, len;
	struct rec *r;
	int x;
	*n = 0;
	while (rx_tail != rx_head) {
		off = rx_tail & (RXRING - 1);
		r = (struct rec *)(rxr + off);
		if (r->state == R_WRAP) {
			rx_tail += RXRING - off;
			continue;
		}
		if (r->state == R_FILL)
			break;
		len = NTNET_REC(r->len);
		if (r->state == R_READY) {
			struct rec *o = (struct rec *)(out + done);
			if (done + len > max)
				break;
			o->len = r->len;
			o->state = NTNET_RF_ROUNDED;
			memcpy(o + 1, r + 1, len - NTNET_REC_HDR);
			done += len;
			(*n)++;
			CpuSuspendIntr(&x);
			rx_count--;
			CpuResumeIntr(x);
		}
		rx_tail += len;
	}
	return done;
}

/* ---- transmit ring (the RPC thread fills, smap's thread empties) ---- */

static int tx_put(const unsigned char *f, unsigned int len)
{
	unsigned int need = NTNET_REC(len), off, room, waste;
	struct rec *r;
	off = tx_head & (TXRING - 1);
	room = TXRING - (tx_head - tx_tail);
	waste = TXRING - off < need ? TXRING - off : 0;
	if (room < waste + need)
		return -1;
	if (waste) {
		((struct rec *)(txr + off))->state = R_WRAP;
		tx_head += waste;
		off = 0;
	}
	r = (struct rec *)(txr + off);
	r->len = (unsigned short)len;
	r->state = R_READY;
	memcpy(r + 1, f, len);
	tx_head += need; /* after the data: smap's thread sees a complete record */
	return 0;
}

static int tx_next(void **payload)
{
	struct rec *r;
	unsigned int off;
	while (tx_tail != tx_head) {
		off = tx_tail & (TXRING - 1);
		r = (struct rec *)(txr + off);
		if (r->state == R_WRAP) {
			tx_tail += TXRING - off;
			continue;
		}
		*payload = r + 1;
		return r->len;
	}
	return 0;
}

static void tx_deq(void)
{
	struct rec *r;
	if (tx_tail == tx_head)
		return;
	r = (struct rec *)(txr + (tx_tail & (TXRING - 1)));
	st.tx_frames++;
	st.tx_bytes += r->len;
	tx_tail += NTNET_REC(r->len);
}

/* ---- netman callbacks (link changes come with netman's semaphore held: no NetManIoctl here) ---- */

static void link_up(void)
{
	if (link_state != NTNET_LINK_UP)
		st.link_ups++;
	link_state = NTNET_LINK_UP;
	say("ntnet: link up");
}

static void link_down(void)
{
	if (link_state == NTNET_LINK_UP) {
		st.link_downs++;
		link_state = NTNET_LINK_DOWN;
		say("ntnet: link down");
	}
}

static const struct NetManNetProtStack stack = {link_up, link_down, rx_alloc, rx_free, rx_enq, tx_next, tx_deq, 0, 0};

static void get_mac(void)
{
	char b[64];
	unsigned int i;
	if (have_mac)
		return;
	if (NetManIoctl(NETMAN_NETIF_IOCTL_ETH_GET_MAC, 0, 0, mac, 6) != 0)
		return;
	have_mac = 1;
	strcpy(b, "ntnet: adapter MAC ");
	for (i = 0; i < 6; i++) {
		hex2(b + 19 + 3 * i, mac[i]);
		b[21 + 3 * i] = i < 5 ? ':' : 0;
	}
	say(b);
}

/* ---- library ---- */

int ntnet_info(struct ntnet_info *in)
{
	struct NetManEthStatus es;
	int m;
	memset(in, 0, sizeof(*in));
	get_mac();
	in->version = NTNET_VERSION;
	in->flags = NTNET_IF_NETMAN | (have_mac ? NTNET_IF_ADAPTER : 0) | (registered ? NTNET_IF_STACK : 0);
	memcpy(in->mac, mac, 6);
	in->link = link_state;
	m = have_mac ? NetManIoctl(NETMAN_NETIF_IOCTL_ETH_GET_LINK_MODE, 0, 0, 0, 0) : -1;
	in->mode = m > 0 && m < NETMAN_NETIF_ETH_LINK_MODE_COUNT ? (unsigned int)m : 0;
	in->speed = in->mode == 1 || in->mode == 2 ? 10 : 100;
	in->filter = filter;
	in->rx_ring = RXRING;
	in->tx_ring = TXRING;
	in->rx_used = rx_head - rx_tail;
	in->tx_used = tx_head - tx_tail;
	in->iop_free = QueryTotalFreeMemSize();
	in->iop_maxfree = QueryMaxFreeMemSize();
	if (have_mac && NetManIoctl(NETMAN_NETIF_IOCTL_ETH_GET_STATUS, 0, 0, &es, sizeof(es)) == 0) {
		st.smap_rx_dropped = es.stats.RxDroppedFrameCount;
		st.smap_rx_nobuf = es.stats.RxAllocFail;
		st.smap_rx_errors = es.stats.RxErrorCount;
		st.smap_tx_dropped = es.stats.TxDroppedFrameCount;
		st.smap_tx_errors = es.stats.TxErrorCount;
	}
	memcpy(&in->st, &st, sizeof(st));
	return 0;
}

int ntnet_xfer(const void *tx, unsigned int txlen, void *rx, unsigned int rxmax, struct ntnet_xres *res)
{
	const unsigned char *p = tx;
	unsigned int off = 0, sent = 0;
	int bad = 0;
	memset(res, 0, sizeof(*res));
	st.xfers++;
	get_mac();
	while (off + NTNET_REC_HDR <= txlen) {
		const struct rec *r = (const struct rec *)(p + off);
		if (r->len < NTNET_MIN_FRAME || r->len > NTNET_MTU_FRAME || off + NTNET_REC(r->len) > txlen) {
			st.tx_bad++;
			bad = -1;
			break;
		}
		if (tx_put((const unsigned char *)(r + 1), r->len)) {
			st.tx_drop_full++;
			break;
		}
		sent++;
		off += NTNET_REC(r->len);
	}
	if (sent)
		NetManNetIFXmit();
	res->tx_taken = sent;
	res->tx_free = TXRING - (tx_head - tx_tail);
	res->rx_bytes = rx_take(rx, rxmax, &res->rx_frames);
	res->rx_left = rx_count;
	return bad;
}

int ntnet_filter(unsigned int flags, const unsigned char *list, unsigned int n)
{
	USE_SMAP_EMAC3_REGS;
	unsigned int mode;
	int x;
	char b[80];
	if (n > NTNET_MAXMCAST)
		n = NTNET_MAXMCAST;
	if (list)
		memcpy(mcast, list, 6 * n);
	nmcast = n;
	if (flags != filter) {
		strcpy(b, "ntnet: receive filter xx");
		hex2(b + 22, flags);
		if (!filter)
			sprintf(b + 24, " (%u frames came while closed)", st.rx_closed);
		say(b);
	}
	filter = flags;
	if (!have_mac)
		return 0;
	/* hardware: smap's mode (own address, broadcast) plus promiscuous / all multicast */
	CpuSuspendIntr(&x);
	if (!rxmode_read) {
		rxmode_base = SMAP_EMAC3_GET32(SMAP_R_EMAC3_RxMODE) & ~(SMAP_E3_RX_PROMISC | SMAP_E3_RX_PROMISC_MCAST);
		rxmode_read = 1;
	}
	mode = rxmode_base;
	if (flags & NTNET_F_PROMISCUOUS)
		mode |= SMAP_E3_RX_PROMISC;
	if ((flags & NTNET_F_ALL_MULTICAST) || ((flags & NTNET_F_MULTICAST) && n))
		mode |= SMAP_E3_RX_PROMISC_MCAST;
	if (mode != (unsigned int)SMAP_EMAC3_GET32(SMAP_R_EMAC3_RxMODE)) {
		SMAP_EMAC3_SET32(SMAP_R_EMAC3_RxMODE, mode);
	}
	CpuResumeIntr(x);
	return 0;
}

void ntnet_reset(void)
{
	unsigned int t;
	int x;
	CpuSuspendIntr(&x);
	for (t = rx_tail; t != rx_head;) {
		unsigned int off = t & (RXRING - 1);
		struct rec *r = (struct rec *)(rxr + off);
		if (r->state == R_WRAP) {
			t += RXRING - off;
			continue;
		}
		if (r->state == R_READY) {
			r->state = R_DEAD;
			rx_count--;
		}
		t += NTNET_REC(r->len);
	}
	CpuResumeIntr(x);
}

void ntnet_set_log_hook(void (*fn)(const char *))
{
	log_hook = fn;
}

int _start(int argc, char *argv[])
{
	(void)argc;
	(void)argv;
	if (RegisterLibraryEntries(&_exp_ntnet) != 0)
		return MODULE_NO_RESIDENT_END;
	NetManRegisterNetworkStack(&stack);
	registered = 1;
	printf("ntnet: network stack registered (receive ring %u KB, transmit ring %u KB), IOP free %u KB\n",
	       RXRING >> 10, TXRING >> 10, QueryTotalFreeMemSize() >> 10);
	return MODULE_RESIDENT_END;
}
