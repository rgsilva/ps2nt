/* ntnet.irx: raw Ethernet frames of the built-in network adapter (SMAP through ps2sdk netman) for
 * ps2nt. ntnet registers as the netman network stack: every received frame goes into its receive
 * ring, every frame from ntbridge goes out through its transmit ring. Library "ntnet": ntbridge
 * finds it at run time (QueryLibraryEntryTable; NTNET_X_* = index into the function table).
 * Shared by the IRX (mipsel), ntbridge and the firmware (mips64r5900el): 32-bit fields only.
 *
 * Frame records (receive and transmit areas of ntnet_xfer and of the bridge NTB_NETIO op):
 * u16 len, u16 flags, len bytes of the frame (destination MAC first, no FCS), zero bytes up to
 * the next multiple of 4. An area is a sequence of records. */
#ifndef NTNET_H
#define NTNET_H

#define NTNET_VERSION 2

#define NTNET_REC_HDR 4
#define NTNET_REC(len) (NTNET_REC_HDR + (((len) + 3u) & ~3u))
#define NTNET_MTU_FRAME 1514u /* largest frame without FCS */
#define NTNET_MIN_FRAME 14u

/* record flags */
#define NTNET_RF_ROUNDED 1u /* receive: length rounded up to 4 by smap (up to 3 extra bytes) */

/* receive filter (NDIS packet filter bits, OID_GEN_CURRENT_PACKET_FILTER) */
#define NTNET_F_DIRECTED      0x01u
#define NTNET_F_MULTICAST     0x02u
#define NTNET_F_ALL_MULTICAST 0x04u
#define NTNET_F_BROADCAST     0x08u
#define NTNET_F_PROMISCUOUS   0x20u
#define NTNET_MAXMCAST 32

/* link: NTNET_LINK_UNKNOWN = the adapter never reported a link change (PCSX2 never does):
   frames are sent and received anyway */
#define NTNET_LINK_DOWN    0
#define NTNET_LINK_UP      1
#define NTNET_LINK_UNKNOWN 2

/* info.flags */
#define NTNET_IF_NETMAN  1u /* netman found */
#define NTNET_IF_ADAPTER 2u /* MAC address read: smap registered an interface */
#define NTNET_IF_STACK   4u /* registered as the netman network stack */

struct ntnet_stats {
	unsigned int rx_frames, rx_bytes, rx_drop_full, rx_drop_filter, rx_drop_alloc;
	unsigned int tx_frames, tx_bytes, tx_drop_full, tx_bad;
	unsigned int xfers, link_ups, link_downs;
	unsigned int rx_peak; /* most bytes waiting in the receive ring */
	unsigned int smap_rx_dropped, smap_rx_errors, smap_tx_dropped, smap_tx_errors; /* NETMAN_NETIF_IOCTL_ETH_GET_STATUS */
	/* version 2 */
	unsigned int rx_closed;   /* frames that came while NT had no receive filter (adapter not open): not taken */
	unsigned int smap_rx_nobuf; /* smap RxAllocFail (16 bits): = rx_closed + rx_drop_alloc */
};

struct ntnet_info {
	unsigned int version;   /* NTNET_VERSION */
	unsigned int flags;     /* NTNET_IF_* */
	unsigned char mac[8];   /* 6 bytes used */
	unsigned int link;      /* NTNET_LINK_* */
	unsigned int mode;      /* netman link mode: 1 10M HDX, 2 10M FDX, 3 100M HDX, 4 100M FDX; 0 unknown */
	unsigned int speed;     /* Mbit/s (100 when unknown) */
	unsigned int filter;    /* NTNET_F_* now */
	unsigned int rx_ring, tx_ring; /* ring sizes in bytes */
	unsigned int rx_used, tx_used; /* bytes in the rings now */
	unsigned int iop_free, iop_maxfree; /* IOP memory (sysmem), bytes */
	struct ntnet_stats st;
};

/* result of ntnet_xfer */
struct ntnet_xres {
	unsigned int rx_bytes;   /* bytes of records written to rx */
	unsigned int rx_frames;  /* records written */
	unsigned int rx_left;    /* complete frames still waiting */
	unsigned int tx_taken;   /* transmit records accepted (the rest did not fit: send again) */
	unsigned int tx_free;    /* free bytes in the transmit ring after this call */
};

/* library functions (index into the "ntnet" export table) */
#define NTNET_X_INFO   4 /* int ntnet_info(struct ntnet_info *): 0 */
#define NTNET_X_XFER   5 /* int ntnet_xfer(const void *tx, unsigned int txlen, void *rx, unsigned int rxmax,
                            struct ntnet_xres *): 0; < 0 = bad transmit area */
#define NTNET_X_FILTER 6 /* int ntnet_filter(unsigned int flags, const unsigned char *mcast, unsigned int n): 0 */
#define NTNET_X_RESET  7 /* void ntnet_reset(void): both rings emptied */
#define NTNET_X_LOG    8 /* void ntnet_set_log_hook(void (*)(const char *line)) */

#endif
