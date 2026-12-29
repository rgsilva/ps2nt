/* Network adapter for the NT miniport (common/ps2nt.h VV_NET*, drivers/ps2net): Ethernet frames
 * through the bridge ops NTB_NETINFO / NTB_NETIO / NTB_NETCTL to ntnet.irx on the IOP
 * (../../iop/ntnet). Frames wait in a transmit queue and a receive queue here (frame records of
 * ntnet.h). One NETIO call carries the queued transmit frames out and the received frames back.
 * A call starts when NT sends (engine idle), when NT polls (VV_NETRECV, every 10 ms from the
 * miniport timer) and the last call is POLL_MS old, at once while the IOP has more frames, or as
 * the bridge's input poll (protocol 5: a receive call carries the mouse state, net_input_turn).
 * While frames come, VV_NETRECV waits up to PS2NETSPIN ms (default 2) for the call it started,
 * so the miniport indicates them in the same timer tick.
 * The receive window of a call adapts: 4 KB when quiet, up to 14 KB while frames come. The
 * queues are small (16 + 16 KB): the firmware image + bss must end below the stack at 0x81fe0000. */
#include "fw.h"
#include "sif.h"
#include "../common/ps2nt.h"
#include "../../iop/ntbridge/ntbridge.h"
#include "../../iop/ntnet/ntnet.h"

#define COUNT_MS 294912u
#define TXQ 16384u
#define RXQ 16384u
#define POLL_MS 8u
#define INFO_MS 2000u
#define WIN_MIN 4096u
#define WIN_MAX 14336u

static uint8_t txq[TXQ] __attribute__((aligned(16)));
static uint8_t rxq[RXQ] __attribute__((aligned(16)));
static uint32_t tx_len, tx_sent;    /* bytes queued; of them in the running call */
static uint32_t rx_pos, rx_end;     /* receive records rxq[rx_pos..rx_end) */
static int present;
static struct ntnet_info info;
static uint32_t inflight;           /* op of the running call, 0 = none */
static uint64_t call_t0, last_t, info_t;
static uint32_t rx_left, iop_txfree = 16384, rxwin = WIN_MIN, win_now;
static uint32_t filter, filter_pending, reset_pending;
static struct ps2nt_netmcast mc;
static struct ps2nt_netstats ns;
static uint32_t link_seen;
static uint32_t active, spin_ms = 2, ns_spins; /* active: the last call brought frames or more wait */
static uint32_t rtt_n, rtt_max, win_calls, win_max; /* STAT window: replies seen while spinning (us); call time max */
static uint64_t rtt_sum;

static uint16_t rd16(const uint8_t *p)
{
	return (uint16_t)(p[0] | p[1] << 8);
}

static void wr16(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
}

/* ---- engine ---- */

static uint32_t ms(uint64_t since)
{
	return (uint32_t)((fw_now64() - since) / COUNT_MS);
}

/* bytes of whole transmit records that fit max */
static uint32_t tx_fit(uint32_t max)
{
	uint32_t off = 0, n;
	while (off < tx_len) {
		n = NTNET_REC(rd16(txq + off));
		if (off + n > max)
			break;
		off += n;
	}
	return off;
}

/* drops the first k records of the transmit queue */
static void tx_drop(uint32_t k)
{
	uint32_t off = 0;
	while (k-- && off < tx_len)
		off += NTNET_REC(rd16(txq + off));
	if (off > tx_len)
		off = tx_len;
	memmove(txq, txq + off, tx_len - off);
	tx_len -= off;
}

static void lost_check(void)
{
	if (inflight && !br_net_busy()) { /* the bridge gave the call up: no net_done */
		inflight = 0;
		tx_sent = 0;
		ns.calls_lost++;
	}
}

static int want_call(void)
{
	lost_check();
	if (!present || inflight)
		return 0;
	if (filter_pending || reset_pending || tx_len)
		return 1;
	if (rx_pos != rx_end)
		return 0; /* NT has not taken the last frames yet */
	if (rx_left)
		return 1;
	return ms(last_t) >= POLL_MS;
}

/* starts the call that is due; 0 = started. input: only a receive call (it carries the input poll) */
static int go(int force, int input)
{
	uint32_t op, len_in = 0, len_out = 0, flags = 0, space;
	uint64_t off = 0;
	const void *data = 0;
	int r;
	if (filter_pending || reset_pending) {
		if (input)
			return 1;
		op = NTB_NETCTL;
		flags = (filter_pending ? NTB_NET_FILTER : 0) | (reset_pending ? NTB_NET_RESET : 0);
		off = filter;
		data = mc.addr;
		len_in = 6 * (mc.count > PS2NT_NET_MAXMCAST ? PS2NT_NET_MAXMCAST : mc.count);
	} else if (!tx_len && ms(info_t) >= INFO_MS && rx_pos == rx_end) {
		if (input)
			return 1;
		op = NTB_NETINFO;
		len_out = sizeof(struct ntnet_info);
	} else {
		op = NTB_NETIO;
		if (rx_pos == rx_end)
			rx_pos = rx_end = 0;
		space = RXQ - rx_end;
		win_now = rx_left ? WIN_MAX : rxwin;
		if (win_now > space)
			win_now = space & ~15u;
		if (win_now < NTNET_REC(NTNET_MTU_FRAME) && !tx_len)
			return 1;
		len_in = tx_fit(iop_txfree < WIN_MAX ? iop_txfree : WIN_MAX);
		data = txq;
		len_out = win_now;
		off = win_now;
	}
	r = br_net_start(op, data, len_in, len_out, off, flags, force);
	if (r)
		return r;
	if (op == NTB_NETCTL)
		filter_pending = reset_pending = 0;
	inflight = op;
	tx_sent = op == NTB_NETIO ? len_in : 0;
	call_t0 = last_t = fw_now64();
	ns.calls++;
	return 0;
}

int net_turn(void)
{
	return want_call() ? go(1, 0) : 1;
}

/* the bridge has an input poll due and the engine free: a receive call that is due takes it
   (vblank / timer 1 path too: net.c state changes only in VV calls, which run with interrupts off) */
int net_input_turn(void)
{
	if (!present || !filter)
		return 1;
	return want_call() ? go(1, 1) : 1;
}

static void poll(void)
{
	br_service();
	if (want_call())
		go(0, 0);
}

void net_done(const struct ntb_rep *r, const uint8_t *data)
{
	uint32_t op = inflight, n, us = (uint32_t)((fw_now64() - call_t0) / 295);
	inflight = 0;
	if (us > ns.call_us_max)
		ns.call_us_max = us;
	if (us > win_max)
		win_max = us;
	win_calls++;
	if (r->magic != NTB_MAGIC || r->status != NTB_OK) {
		ns.call_errors++;
		if (r->status == NTB_EOPEN || r->status == NTB_EBADOP)
			present = 0;
		tx_sent = 0;
		return;
	}
	if (op == NTB_NETINFO) {
		memcpy(&info, data, sizeof(info));
		info_t = fw_now64();
		return;
	}
	if (op != NTB_NETIO)
		return;
	tx_drop(r->size_lo & 0xffffu);
	tx_sent = 0;
	rx_left = r->size_lo >> 16;
	iop_txfree = r->size_hi;
	n = r->result;
	if (n > win_now || rx_end + n > RXQ) {
		ns.call_errors++;
		return;
	}
	memcpy(rxq + rx_end, data, n);
	rx_end += n;
	active = n || rx_left;
	if (n > rxwin / 2 && rxwin < WIN_MAX)
		rxwin = rxwin * 2 > WIN_MAX ? WIN_MAX : rxwin * 2;
	else if (n < rxwin / 4 && rxwin > WIN_MIN)
		rxwin /= 2;
}

/* ---- vendor vector services ---- */

int net_vv_info(struct ps2nt_netinfo *ni)
{
	if (!present || !ni)
		return -1;
	memset(ni, 0, sizeof(*ni));
	memcpy(ni->mac, info.mac, 6);
	ni->link = info.link == NTNET_LINK_UP ? PS2NT_LINK_UP : info.link == NTNET_LINK_DOWN ? PS2NT_LINK_DOWN
											: PS2NT_LINK_UNKNOWN;
	ni->speed = info.speed ? info.speed : 100;
	ni->max_frame = NTNET_MTU_FRAME;
	ni->tx_queue = TXQ;
	ni->rx_queue = RXQ;
	strlcpy_(ni->name, "PS2 network adapter", sizeof(ni->name));
	if (info.link != link_seen) {
		link_seen = info.link;
		sio_printf("ARC: net: link %s\n", info.link == NTNET_LINK_UP ? "up" : info.link == NTNET_LINK_DOWN ? "down"
														 : "unknown");
	}
	return 0;
}

int net_vv_send(const void *frame, uint32_t len)
{
	uint32_t need = NTNET_REC(len);
	if (!present || len < NTNET_MIN_FRAME || len > NTNET_MTU_FRAME)
		return -1;
	if (tx_len + need > TXQ)
		poll();
	if (tx_len + need > TXQ) {
		ns.tx_full++;
		return 1;
	}
	wr16(txq + tx_len, len);
	wr16(txq + tx_len + 2, 0);
	memcpy(txq + tx_len + NTNET_REC_HDR, frame, len);
	if (need > NTNET_REC_HDR + len)
		memset(txq + tx_len + NTNET_REC_HDR + len, 0, need - NTNET_REC_HDR - len);
	tx_len += need;
	ns.tx_frames++;
	ns.tx_bytes += len;
	poll();
	return 0;
}

int net_vv_recv(void *buf, uint32_t max)
{
	uint32_t len, n;
	if (!present)
		return 0;
	if (rx_pos == rx_end) {
		poll();
		if (inflight == NTB_NETIO && active && spin_ms) {
			/* frames come: wait for this call (as the block path does) so NT gets them in this tick */
			uint64_t t0 = fw_now64();
			while (inflight && fw_now64() - t0 < (uint64_t)spin_ms * COUNT_MS) {
				br_service();
				lost_check();
			}
			if (!inflight) {
				uint32_t us = (uint32_t)((fw_now64() - call_t0) / 295);
				rtt_n++;
				rtt_sum += us;
				if (us > rtt_max)
					rtt_max = us;
			}
			ns_spins++;
		}
	}
	if (rx_pos == rx_end)
		return 0;
	len = rd16(rxq + rx_pos);
	n = len < max ? len : max;
	if (n < len)
		ns.rx_short++;
	memcpy(buf, rxq + rx_pos + NTNET_REC_HDR, n);
	rx_pos += NTNET_REC(len);
	if (rx_pos > rx_end)
		rx_pos = rx_end;
	ns.rx_frames++;
	ns.rx_bytes += n;
	if (rx_pos == rx_end)
		poll();
	return (int)n;
}

int net_vv_ctl(uint32_t op, uint32_t arg)
{
	if (!present)
		return -1;
	switch (op) {
	case PS2NT_NET_FILTER:
		if (arg != filter)
			sio_printf("ARC: net: receive filter %02x\n", arg);
		filter = arg;
		filter_pending = 1;
		break;
	case PS2NT_NET_MCAST: {
		const struct ps2nt_netmcast *m = PTR(arg);
		mc.count = m->count > PS2NT_NET_MAXMCAST ? PS2NT_NET_MAXMCAST : m->count;
		memcpy(mc.addr, m->addr, 6 * mc.count);
		filter_pending = 1;
		break;
	}
	case PS2NT_NET_POLL:
		break;
	case PS2NT_NET_RESET: /* received frames only: queued transmit frames still go out */
		rx_pos = rx_end = 0;
		reset_pending = 1;
		break;
	default:
		return -1;
	}
	poll();
	return 0;
}

int net_vv_stats(struct ps2nt_netstats *st)
{
	if (!st)
		return -1;
	ns.turns = br_net_turns();
	ns.rx_window = rxwin;
	ns.iop_rx_frames = info.st.rx_frames;
	ns.iop_rx_drop_full = info.st.rx_drop_full;
	ns.iop_rx_drop_filter = info.st.rx_drop_filter;
	ns.iop_rx_drop_alloc = info.st.rx_drop_alloc;
	ns.iop_tx_frames = info.st.tx_frames;
	ns.iop_tx_drop_full = info.st.tx_drop_full;
	ns.iop_tx_bad = info.st.tx_bad;
	ns.smap_rx_dropped = info.st.smap_rx_dropped;
	ns.smap_rx_errors = info.st.smap_rx_errors;
	ns.smap_tx_dropped = info.st.smap_tx_dropped;
	ns.smap_tx_errors = info.st.smap_tx_errors;
	ns.link_ups = info.st.link_ups;
	ns.link_downs = info.st.link_downs;
	ns.iop_free = info.iop_free;
	memcpy(st, &ns, sizeof(ns));
	return 0;
}

/* "STAT| net" line (stats.c, with the STAT line) */
void net_stat_line(void)
{
	char b[448];
	if (!present)
		return;
	snprintf_(b, sizeof(b), "STAT| net tx %u full %u rx %u short %u | calls %u err %u lost %u turns %u spins %u max %u us win %u | "
		  "iop rx %u drop full %u filter %u alloc %u tx %u closed %u | smap drop rx %u nobuf %u tx %u | "
		  "now: calls %u max %u us, spin replies %u avg %u max %u us\n",
		  ns.tx_frames, ns.tx_full, ns.rx_frames, ns.rx_short, ns.calls, ns.call_errors, ns.calls_lost,
		  br_net_turns(), ns_spins, ns.call_us_max, rxwin, info.st.rx_frames, info.st.rx_drop_full, info.st.rx_drop_filter,
		  info.st.rx_drop_alloc, info.st.tx_frames, info.st.rx_closed, info.st.smap_rx_dropped, info.st.smap_rx_nobuf,
		  info.st.smap_tx_dropped, win_calls, win_max, rtt_n, rtt_n ? (uint32_t)(rtt_sum / rtt_n) : 0, rtt_max);
	sio_puts(b);
	br_log_async(b);
	win_calls = win_max = rtt_n = rtt_max = 0;
	rtt_sum = 0;
}

/* ---- init and diagnostics ---- */

static const char *link_name(uint32_t l)
{
	return l == NTNET_LINK_UP ? "up" : l == NTNET_LINK_DOWN ? "DOWN" : "unknown (never reported)";
}

void net_init(void)
{
	struct ntb_rep rep;
	int s;
	present = 0;
	spin_ms = fw_opt_u("PS2NETSPIN", 2);
	inflight = tx_len = tx_sent = rx_pos = rx_end = rx_left = 0;
	filter = filter_pending = reset_pending = 0;
	memset(&ns, 0, sizeof(ns));
	memset(&info, 0, sizeof(info));
	if (!br_present())
		return;
	if (br_version() < 4) { /* network ops: ntbridge protocol 4 */
		sio_printf("ARC: net: no network for NT (ntbridge protocol %u: older IOP module)\n", br_version());
		br_log_async("ARC: net: no network for NT (older ntbridge)\n");
		return;
	}
	s = br_call_sync(NTB_NETINFO, 0, 0, 0, &info, sizeof(info), 0, &rep);
	if (s != NTB_OK) {
		sio_printf("ARC: net: no network for NT (%s)\n",
			   s == NTB_EOPEN ? "ntnet.irx not loaded: Mode A, NET=0 or no adapter; see the launcher line"
					  : "older ntbridge");
		br_log_async("ARC: net: no network adapter for NT (see the launcher's \"network for NT\" line)\n");
		return;
	}
	if (!(info.flags & NTNET_IF_ADAPTER)) {
		sio_printf("ARC: net: ntnet loaded, but no adapter answered (smap)\n");
		br_log_async("ARC: net: ntnet loaded, no network adapter (smap not running)\n");
		return;
	}
	present = 1;
	info_t = last_t = fw_now64();
	{
		char m[160];
		snprintf_(m, sizeof(m), "ARC: net: adapter %02x:%02x:%02x:%02x:%02x:%02x, link %s, %u Mbit/s, IOP free %u KB "
			  "(largest %u KB)\n", info.mac[0], info.mac[1], info.mac[2], info.mac[3], info.mac[4], info.mac[5],
			  link_name(info.link), info.speed, info.iop_free >> 10, info.iop_maxfree >> 10);
		sio_puts(m);
		br_log_async(m);
	}
}

void net_diag_line(void)
{
	if (!present) {
		fw_diag("network: none for NT (Mode A, NET=0, or no adapter)\r\n");
		return;
	}
	fw_diag("network: MAC %02x:%02x:%02x:%02x:%02x:%02x, link %s, mode %u, %u Mbit/s; IOP free %u KB (largest %u KB)\r\n",
		info.mac[0], info.mac[1], info.mac[2], info.mac[3], info.mac[4], info.mac[5], link_name(info.link),
		info.mode, info.speed, info.iop_free >> 10, info.iop_maxfree >> 10);
}

static uint32_t ip_parse(const char *s)
{
	uint32_t ip = 0, i;
	for (i = 0; i < 4; i++) {
		uint32_t v = strtou_(s, &s, 10);
		ip = ip << 8 | (v & 255);
		if (i < 3) {
			if (*s != '.')
				return 0;
			s++;
		}
	}
	return ip;
}

static void put32be(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v >> 24);
	p[1] = (uint8_t)(v >> 16);
	p[2] = (uint8_t)(v >> 8);
	p[3] = (uint8_t)v;
}

static uint32_t get32be(const uint8_t *p)
{
	return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static uint32_t csum(const uint8_t *p, uint32_t n)
{
	uint32_t s = 0, i;
	for (i = 0; i + 1 < n; i += 2)
		s += (uint32_t)p[i] << 8 | p[i + 1];
	if (n & 1)
		s += (uint32_t)p[n - 1] << 8;
	while (s >> 16)
		s = (s & 0xffff) + (s >> 16);
	return ~s & 0xffff;
}

#define IPS(ip) (ip) >> 24, ((ip) >> 16) & 255, ((ip) >> 8) & 255, (ip) & 255

static uint32_t dhcp_frame(uint8_t *f, uint32_t xid)
{
	uint8_t *ip = f + 14, *udp = ip + 20, *b = udp + 8;
	uint32_t blen = 300, ulen = 8 + blen, tlen = 20 + ulen;
	memset(f, 0, 14 + tlen);
	memset(f, 0xff, 6);
	memcpy(f + 6, info.mac, 6);
	f[12] = 0x08;
	ip[0] = 0x45;
	ip[2] = (uint8_t)(tlen >> 8);
	ip[3] = (uint8_t)tlen;
	ip[8] = 64;
	ip[9] = 17;
	memset(ip + 16, 0xff, 4);
	ip[10] = (uint8_t)(csum(ip, 20) >> 8);
	ip[11] = (uint8_t)csum(ip, 20);
	udp[1] = 68;
	udp[3] = 67;
	udp[4] = (uint8_t)(ulen >> 8);
	udp[5] = (uint8_t)ulen;
	b[0] = 1;
	b[1] = 1;
	b[2] = 6;
	put32be(b + 4, xid);
	b[10] = 0x80; /* broadcast reply */
	memcpy(b + 28, info.mac, 6);
	put32be(b + 236, 0x63825363u);
	b[240] = 53;
	b[241] = 1;
	b[242] = 1; /* DISCOVER */
	b[243] = 55;
	b[244] = 3;
	b[245] = 1;
	b[246] = 3;
	b[247] = 6;
	b[248] = 255;
	return 14 + tlen;
}

static uint32_t arp_frame(uint8_t *f, uint32_t spa, uint32_t tpa)
{
	memset(f, 0, 60);
	memset(f, 0xff, 6);
	memcpy(f + 6, info.mac, 6);
	f[12] = 0x08;
	f[13] = 0x06;
	f[15] = 1;
	f[16] = 0x08;
	f[18] = 6;
	f[19] = 4;
	f[21] = 1;
	memcpy(f + 22, info.mac, 6);
	put32be(f + 28, spa);
	put32be(f + 38, tpa);
	return 60;
}

static uint32_t udp_frame(uint8_t *f, const uint8_t *dmac, uint32_t sip, uint32_t dip, uint32_t dport, uint32_t id,
			  uint32_t plen)
{
	uint8_t *ip = f + 14, *udp = ip + 20;
	uint32_t ulen = 8 + plen, tlen = 20 + ulen, c, i;
	memcpy(f, dmac, 6);
	memcpy(f + 6, info.mac, 6);
	f[12] = 0x08;
	f[13] = 0;
	memset(ip, 0, 20);
	ip[0] = 0x45;
	ip[2] = (uint8_t)(tlen >> 8);
	ip[3] = (uint8_t)tlen;
	ip[4] = (uint8_t)(id >> 8);
	ip[5] = (uint8_t)id;
	ip[8] = 64;
	ip[9] = 17;
	put32be(ip + 12, sip);
	put32be(ip + 16, dip);
	c = csum(ip, 20);
	ip[10] = (uint8_t)(c >> 8);
	ip[11] = (uint8_t)c;
	udp[0] = 0x9c; /* source port 40000 */
	udp[1] = 0x40;
	udp[2] = (uint8_t)(dport >> 8);
	udp[3] = (uint8_t)dport;
	udp[4] = (uint8_t)(ulen >> 8);
	udp[5] = (uint8_t)ulen;
	udp[6] = udp[7] = 0;
	put32be(udp + 8, id);
	for (i = 4; i < plen; i++)
		udp[8 + i] = (uint8_t)(id + i);
	return 14 + tlen;
}

/* UDP echo through the whole path (bridge, IOP, adapter, network) to PS2NETECHO=a.b.c.d:port
   (iop/tools/nethost.py answers on 18082): 256 datagrams of 1400 bytes, at most 32 in flight;
   the source address is the DHCP offer (not leased: test only) */
static void echo_test(uint8_t *f, uint32_t sip, uint32_t mask, uint32_t gw, const uint8_t *gw_mac)
{
	char v[40];
	const char *c;
	uint32_t dip, port, sent = 0, got = 0, s0, n, plen = 1400, total = 256;
	uint64_t t0;
	uint8_t dmac[6];
	if (!fw_opt("PS2NETECHO", v, sizeof(v)) || !(c = strchr(v, ':'))) {
		fw_diag("NET: PS2NETECHO=host:port not set: UDP echo test skipped\r\n");
		return;
	}
	dip = ip_parse(v);
	port = strtou_(c + 1, 0, 10);
	memcpy(dmac, gw_mac, 6);
	if (mask && (dip & mask) == (sip & mask) && dip != gw) {
		int ok = 0;
		net_vv_send(f, arp_frame(f, sip, dip));
		s0 = fw_reltime();
		while (fw_reltime() - s0 < 3 && !ok) {
			n = (uint32_t)net_vv_recv(f, 1536);
			if (n >= 42 && f[12] == 8 && f[13] == 6 && f[21] == 2 && get32be(f + 28) == dip) {
				memcpy(dmac, f + 22, 6);
				ok = 1;
			}
		}
		if (!ok) {
			fw_diag("NET: no ARP reply from the echo host %u.%u.%u.%u\r\n", IPS(dip));
			return;
		}
	}
	fw_diag("NET: UDP echo test to %u.%u.%u.%u:%u from %u.%u.%u.%u: %u datagrams of %u bytes\r\n", IPS(dip), port,
		IPS(sip), total, plen);
	t0 = fw_now64();
	s0 = fw_reltime();
	while (got < total && fw_reltime() - s0 < 10) {
		while (sent < total && sent - got < 32) {
			if (net_vv_send(f, udp_frame(f, dmac, sip, dip, port, sent, plen)))
				break;
			sent++;
		}
		n = (uint32_t)net_vv_recv(f, 1536);
		if (n >= 42 + plen && f[12] == 8 && f[13] == 0 && f[23] == 17 && get32be(f + 26) == dip)
			got++;
	}
	n = ms(t0);
	fw_diag("NET: UDP echo: %u sent, %u back in %u ms = %u KB/s each way\r\n", sent, got, n,
		n ? (uint32_t)((uint64_t)got * plen * 1000 / n / 1024) : 0);
}

/* diagnostics build: DHCP discover, then an ARP request for the gateway (PS2NETGW in PS2NT.CFG,
   else the router of the DHCP offer); replies shown on the TV and in the log */
void net_diag(void)
{
	static uint8_t f[1536];
	char v[32];
	uint32_t xid = 0x50533200u | (read_count() & 0xff), gw = 0, offer_ip = 0, mask = 0, n, frames = 0, s0;
	uint64_t t0;
	uint8_t gw_mac[6];
	int got_offer = 0, got_arp = 0;
	if (!present) {
		fw_diag("NET: no adapter: test skipped\r\n");
		return;
	}
	if (fw_opt("PS2NETGW", v, sizeof(v)) && v[0])
		gw = ip_parse(v);
	net_vv_ctl(PS2NT_NET_FILTER, PS2NT_NETF_RX_DIRECTED | PS2NT_NETF_RX_BROADCAST);
	fw_diag("NET: DHCP discover (xid %08x), waiting 5 s for an offer\r\n", xid);
	net_vv_send(f, dhcp_frame(f, xid));
	t0 = fw_now64();
	s0 = fw_reltime();
	while (fw_reltime() - s0 < 5 && !got_offer) {
		n = (uint32_t)net_vv_recv(f, sizeof(f));
		if (!n)
			continue;
		frames++;
		if (n >= 14 + 20 + 8 + 240 && f[12] == 8 && f[13] == 0 && f[23] == 17 && f[36] == 0 && f[37] == 68) {
			const uint8_t *b = f + 14 + (f[14] & 15) * 4 + 8, *o = b + 240;
			uint32_t srv = 0, router = 0, msk = 0, dns = 0;
			if (b[0] != 2 || get32be(b + 4) != xid)
				continue;
			offer_ip = get32be(b + 16);
			while (o < f + n && *o != 255) {
				if (*o == 0) {
					o++;
					continue;
				}
				if (o[1] >= 4 && o[0] == 54)
					srv = get32be(o + 2);
				if (o[1] >= 4 && o[0] == 3)
					router = get32be(o + 2);
				if (o[1] >= 4 && o[0] == 1)
					msk = get32be(o + 2);
				if (o[1] >= 4 && o[0] == 6)
					dns = get32be(o + 2);
				o += 2 + o[1];
			}
			got_offer = 1;
			mask = msk;
			fw_diag("NET: DHCP offer after %u ms: address %u.%u.%u.%u mask %u.%u.%u.%u router %u.%u.%u.%u DNS "
				"%u.%u.%u.%u from server %u.%u.%u.%u\r\n", ms(t0), IPS(offer_ip), IPS(msk), IPS(router),
				IPS(dns), IPS(srv));
			if (!gw)
				gw = router;
		}
	}
	if (!got_offer)
		fw_diag("NET: no DHCP offer in 5 s (%u other frames received)\r\n", frames);
	if (!gw) {
		fw_diag("NET: no gateway address (PS2NETGW=a.b.c.d in PS2NT.CFG): ARP test skipped\r\n");
	} else {
		fw_diag("NET: ARP request for %u.%u.%u.%u (sender 0.0.0.0), waiting 3 s\r\n", IPS(gw));
		net_vv_send(f, arp_frame(f, 0, gw));
		t0 = fw_now64();
		s0 = fw_reltime();
		while (fw_reltime() - s0 < 3 && !got_arp) {
			n = (uint32_t)net_vv_recv(f, sizeof(f));
			if (n >= 42 && f[12] == 8 && f[13] == 6 && f[21] == 2 && get32be(f + 28) == gw) {
				got_arp = 1;
				memcpy(gw_mac, f + 22, 6);
				fw_diag("NET: ARP reply after %u ms: %u.%u.%u.%u is at %02x:%02x:%02x:%02x:%02x:%02x\r\n", ms(t0),
					IPS(gw), f[22], f[23], f[24], f[25], f[26], f[27]);
			}
		}
		if (!got_arp)
			fw_diag("NET: no ARP reply in 3 s\r\n");
	}
	if (got_offer && got_arp)
		echo_test(f, offer_ip, mask, gw, gw_mac);
	net_vv_ctl(PS2NT_NET_FILTER, 0);
	{
		struct ntb_rep rep;
		if (br_call_sync(NTB_NETINFO, 0, 0, 0, &info, sizeof(info), 0, &rep) == NTB_OK)
			info_t = fw_now64();
	}
	fw_diag("NET: %s; link %s; frames out %u in %u; IOP rx %u (drop full %u filter %u alloc %u; closed %u) tx %u; "
		"smap rx dropped %u errors %u nobuf %u, tx dropped %u; calls %u\r\n", got_offer && (got_arp || !gw) ?
		"frames flow" : got_offer || got_arp ? "frames flow (partly)" : "NO REPLY", link_name(info.link),
		ns.tx_frames, ns.rx_frames, info.st.rx_frames, info.st.rx_drop_full, info.st.rx_drop_filter,
		info.st.rx_drop_alloc, info.st.rx_closed, info.st.tx_frames, info.st.smap_rx_dropped, info.st.smap_rx_errors,
		info.st.smap_rx_nobuf, info.st.smap_tx_dropped, ns.calls);
}
