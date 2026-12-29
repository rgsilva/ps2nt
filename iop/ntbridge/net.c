/* ntbridge: network ops (NTB_NETINFO, NTB_NETIO, NTB_NETCTL) on ntnet.irx, found at run time:
 * without ntnet (Mode A: ps2link owns the adapter, or NET=0) the ops answer NTB_EOPEN. */
#include "irx_imports.h"
#include "ntbridge.h"
#include "../ntnet/ntnet.h"
#include "net.h"

static void **netx;
static unsigned int n_io, n_rx, n_tx, shown;

static void net_log(const char *line)
{
	say("%s", line);
}

static void **net_lib(void)
{
	static iop_library_t lib;
	if (netx)
		return netx;
	memset(&lib, 0, sizeof(lib));
	lib.version = 0x0101;
	strncpy(lib.name, "ntnet", sizeof(lib.name));
	netx = QueryLibraryEntryTable(&lib);
	if (netx) {
		((void (*)(void (*)(const char *)))netx[NTNET_X_LOG])(net_log);
		say("ntbridge: network: ntnet found, all frames go to NT");
	}
	return netx;
}

int net_op(struct ntb_req *q, struct ntb_rep *r, unsigned char *data)
{
	void **x = net_lib();
	struct ntnet_xres res;
	unsigned int max;
	if (!x) {
		r->result = 1;
		return NTB_EOPEN;
	}
	switch (q->op) {
	case NTB_NETINFO:
		((int (*)(struct ntnet_info *))x[NTNET_X_INFO])((struct ntnet_info *)data);
		return NTB_OK;
	case NTB_NETIO:
		if (q->len > NTB_MAXDATA)
			return NTB_ERANGE;
		max = q->off_lo > NTB_MAXDATA ? NTB_MAXDATA : q->off_lo;
		/* the transmit records are copied out before the receive records are written */
		if (((int (*)(const void *, unsigned int, void *, unsigned int, struct ntnet_xres *))x[NTNET_X_XFER])(
			    data, q->len, data, max, &res) < 0)
			say("ntbridge: network: bad transmit record after %u frames", res.tx_taken);
		r->result = res.rx_bytes;
		r->size_lo = (res.tx_taken & 0xffffu) | (res.rx_left << 16);
		r->size_hi = res.tx_free;
		n_io++;
		n_rx += res.rx_frames;
		n_tx += res.tx_taken;
		if (shown < 2 && (res.rx_frames || res.tx_taken)) {
			shown++;
			say("ntbridge: network: call %u: %u frames out, %u frames in (%u bytes)", n_io, res.tx_taken,
			    res.rx_frames, res.rx_bytes);
		}
		return NTB_OK;
	case NTB_NETCTL:
		if (q->flags & NTB_NET_RESET)
			((void (*)(void))x[NTNET_X_RESET])();
		if (q->flags & NTB_NET_FILTER) {
			if (q->len > 6 * NTNET_MAXMCAST)
				return NTB_ERANGE;
			((int (*)(unsigned int, const unsigned char *, unsigned int))x[NTNET_X_FILTER])(q->off_lo, data,
													q->len / 6);
		}
		return NTB_OK;
	}
	return NTB_EBADOP;
}
