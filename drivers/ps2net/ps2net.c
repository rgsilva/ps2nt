/* ps2net: NDIS 4.0 Ethernet miniport for the PS2 network adapter through the ps2arc firmware
 * (common/ps2nt.h VV_NET*, firmware/fw/net.c). One adapter. No interrupt: a periodic miniport
 * timer (10 ms) takes the received frames from the firmware and indicates them (NDIS runs it
 * with the miniport lock held [seen NDIS.SYS ndisMTimerDpc 0x29838-0x29994]); a send is copied
 * to the firmware queue and completes at once. Receive indications use the NDIS 3.0 path
 * (EthFilterDprIndicateReceive with the whole frame as lookahead; TransferData copies from it).
 * No interrupt handlers at all: NDIS's wake-up timer calls the DisableInterrupt handler through
 * KeSynchronizeExecution on the (absent) interrupt object when one is set [seen NDIS.SYS
 * ndisMDpcTimer 0x2698c-0x269b0; STOP 0xA there in PCSX2 with dummy handlers]. */
#include <ndis.h>
#include "../common/ps2fw.h"

#define POLL_MS 10
#define MAXFRAME 1514
#define MAXLOOKAHEAD 1500
#define HDR 14
#define RX_PER_TICK 64
#define MAXMCAST PS2NT_NET_MAXMCAST
#define FILTERS (NDIS_PACKET_TYPE_DIRECTED | NDIS_PACKET_TYPE_MULTICAST | NDIS_PACKET_TYPE_ALL_MULTICAST | \
		 NDIS_PACKET_TYPE_BROADCAST | NDIS_PACKET_TYPE_PROMISCUOUS)

typedef struct {
	NDIS_HANDLE Handle;
	NDIS_MINIPORT_TIMER Timer;
	BOOLEAN TimerOn, Refused;
	UCHAR Mac[8];
	ULONG Filter, Lookahead, Link, Speed, Ticks, FrameLen;
	struct ps2nt_netmcast Mc;
	ULONG TxOk, TxErr, RxOk, RxErr, RxNoBuf;
	UCHAR Frame[1536] __attribute__((aligned(8)));
	UCHAR Tx[1536] __attribute__((aligned(8)));
} ADAPTER;

static ADAPTER Ad;
static NDIS_HANDLE Wrapper;

static const NDIS_OID Supported[] = {
	OID_GEN_SUPPORTED_LIST, OID_GEN_HARDWARE_STATUS, OID_GEN_MEDIA_SUPPORTED, OID_GEN_MEDIA_IN_USE,
	OID_GEN_MAXIMUM_LOOKAHEAD, OID_GEN_MAXIMUM_FRAME_SIZE, OID_GEN_LINK_SPEED, OID_GEN_TRANSMIT_BUFFER_SPACE,
	OID_GEN_RECEIVE_BUFFER_SPACE, OID_GEN_TRANSMIT_BLOCK_SIZE, OID_GEN_RECEIVE_BLOCK_SIZE, OID_GEN_VENDOR_ID,
	OID_GEN_VENDOR_DESCRIPTION, OID_GEN_CURRENT_PACKET_FILTER, OID_GEN_CURRENT_LOOKAHEAD, OID_GEN_DRIVER_VERSION,
	OID_GEN_MAXIMUM_TOTAL_SIZE, OID_GEN_PROTOCOL_OPTIONS, OID_GEN_MAC_OPTIONS, OID_GEN_MEDIA_CONNECT_STATUS,
	OID_GEN_MAXIMUM_SEND_PACKETS, OID_GEN_VENDOR_DRIVER_VERSION, OID_GEN_XMIT_OK, OID_GEN_RCV_OK,
	OID_GEN_XMIT_ERROR, OID_GEN_RCV_ERROR, OID_GEN_RCV_NO_BUFFER, OID_802_3_PERMANENT_ADDRESS,
	OID_802_3_CURRENT_ADDRESS, OID_802_3_MULTICAST_LIST, OID_802_3_MAXIMUM_LIST_SIZE, OID_802_3_MAC_OPTIONS,
	OID_802_3_RCV_ERROR_ALIGNMENT, OID_802_3_XMIT_ONE_COLLISION, OID_802_3_XMIT_MORE_COLLISIONS,
};

static const char Description[] = "PS2 network adapter (ps2net)";

/* connected unless the firmware saw the link go down (PCSX2 never reports the link) */
static ULONG MediaState(void)
{
	return Ad.Link == PS2NT_LINK_DOWN ? NdisMediaStateDisconnected : NdisMediaStateConnected;
}

static VOID LinkCheck(VOID)
{
	struct ps2nt_netinfo ni;
	if (Ps2Fw1(VV_NETINFO, (ULONG)&ni) != 0 || ni.link == Ad.Link)
		return;
	Ps2Print("PS2NET: link %s\n", ni.link == PS2NT_LINK_UP ? "up" : ni.link == PS2NT_LINK_DOWN ? "down" : "unknown");
	if ((ni.link == PS2NT_LINK_DOWN) != (Ad.Link == PS2NT_LINK_DOWN)) {
		Ad.Link = ni.link;
		NdisMIndicateStatus(Ad.Handle, ni.link == PS2NT_LINK_DOWN ? NDIS_STATUS_MEDIA_DISCONNECT :
					    NDIS_STATUS_MEDIA_CONNECT, NULL, 0);
		NdisMIndicateStatusComplete(Ad.Handle);
	}
	Ad.Link = ni.link;
	Ad.Speed = ni.speed;
}

static VOID Ps2NetTimer(PVOID s1, PVOID ctx, PVOID s2, PVOID s3)
{
	ULONG n = 0;
	LONG len;
	(void)s1;
	(void)ctx;
	(void)s2;
	(void)s3;
	while (n < RX_PER_TICK && (len = (LONG)Ps2Fw2(VV_NETRECV, (ULONG)Ad.Frame, sizeof(Ad.Frame))) > 0) {
		if (len < HDR) {
			Ad.RxErr++;
			continue;
		}
		Ad.FrameLen = (ULONG)len;
		NdisMEthIndicateReceive(Ad.Handle, Ad.Frame, Ad.Frame, HDR, Ad.Frame + HDR, (UINT)len - HDR, (UINT)len - HDR);
		Ad.RxOk++;
		n++;
	}
	if (n)
		NdisMEthIndicateReceiveComplete(Ad.Handle);
	if (Ad.Refused) {
		Ad.Refused = FALSE;
		NdisMSendResourcesAvailable(Ad.Handle);
	}
	if (++Ad.Ticks % 100 == 0)
		LinkCheck();
}

static NDIS_STATUS Ps2NetSend(NDIS_HANDLE ctx, PNDIS_PACKET p, UINT flags)
{
	PNDIS_BUFFER b;
	ULONG len = 0, r;
	(void)ctx;
	(void)flags;
	for (b = p->Private.Head; b; b = b->Next) {
		ULONG n = b->ByteCount;
		if (!n)
			continue;
		if (len + n > MAXFRAME) {
			Ad.TxErr++;
			return NDIS_STATUS_INVALID_PACKET;
		}
		memcpy(Ad.Tx + len, NdisBufferVa(b), n);
		len += n;
	}
	if (len < HDR) {
		Ad.TxErr++;
		return NDIS_STATUS_INVALID_PACKET;
	}
	r = Ps2Fw2(VV_NETSEND, (ULONG)Ad.Tx, len);
	if (r == 0) {
		Ad.TxOk++;
		return NDIS_STATUS_SUCCESS;
	}
	if (r == 1) {
		Ad.Refused = TRUE;
		return NDIS_STATUS_RESOURCES;
	}
	Ad.TxErr++;
	return NDIS_STATUS_FAILURE;
}

static NDIS_STATUS Ps2NetTransferData(PNDIS_PACKET p, PUINT done, NDIS_HANDLE ctx, NDIS_HANDLE rctx, UINT off,
				      UINT want)
{
	PUCHAR src = (PUCHAR)rctx + HDR + off;
	PNDIS_BUFFER b;
	UINT got = 0, avail;
	(void)ctx;
	*done = 0;
	if (rctx != Ad.Frame || HDR + off > Ad.FrameLen)
		return NDIS_STATUS_FAILURE;
	avail = Ad.FrameLen - HDR - off;
	if (want > avail)
		want = avail;
	for (b = p->Private.Head; b && got < want; b = b->Next) {
		UINT n = b->ByteCount < want - got ? b->ByteCount : want - got;
		if (!n)
			continue;
		memcpy(NdisBufferVa(b), src + got, n);
		got += n;
	}
	*done = got;
	return NDIS_STATUS_SUCCESS;
}

static NDIS_STATUS Ps2NetQuery(NDIS_HANDLE ctx, NDIS_OID oid, PVOID buf, ULONG len, PULONG written, PULONG needed)
{
	ULONG v = 0, n = sizeof(ULONG);
	USHORT us;
	const VOID *src = &v;
	(void)ctx;
	switch (oid) {
	case OID_GEN_SUPPORTED_LIST:
		src = Supported;
		n = sizeof(Supported);
		break;
	case OID_GEN_HARDWARE_STATUS:
		v = NdisHardwareStatusReady;
		break;
	case OID_GEN_MEDIA_SUPPORTED:
	case OID_GEN_MEDIA_IN_USE:
		v = NdisMedium802_3;
		break;
	case OID_GEN_MAXIMUM_LOOKAHEAD:
	case OID_GEN_MAXIMUM_FRAME_SIZE:
		v = MAXLOOKAHEAD;
		break;
	case OID_GEN_LINK_SPEED: /* 100 bit/s units */
		v = (Ad.Speed ? Ad.Speed : 100) * 10000;
		break;
	case OID_GEN_TRANSMIT_BUFFER_SPACE:
		v = 16384;
		break;
	case OID_GEN_RECEIVE_BUFFER_SPACE:
		v = 32768;
		break;
	case OID_GEN_TRANSMIT_BLOCK_SIZE:
	case OID_GEN_RECEIVE_BLOCK_SIZE:
	case OID_GEN_MAXIMUM_TOTAL_SIZE:
		v = MAXFRAME;
		break;
	case OID_GEN_VENDOR_ID:
		memcpy(&v, Ad.Mac, 3);
		break;
	case OID_GEN_VENDOR_DESCRIPTION:
		src = Description;
		n = sizeof(Description);
		break;
	case OID_GEN_CURRENT_PACKET_FILTER:
		v = Ad.Filter;
		break;
	case OID_GEN_CURRENT_LOOKAHEAD:
		v = Ad.Lookahead;
		break;
	case OID_GEN_DRIVER_VERSION:
		us = 0x0400;
		src = &us;
		n = sizeof(us);
		break;
	case OID_GEN_VENDOR_DRIVER_VERSION:
		v = 0x00010000;
		break;
	case OID_GEN_MAC_OPTIONS:
		v = NDIS_MAC_OPTION_COPY_LOOKAHEAD_DATA | NDIS_MAC_OPTION_RECEIVE_SERIALIZED |
		    NDIS_MAC_OPTION_TRANSFERS_NOT_PEND | NDIS_MAC_OPTION_NO_LOOPBACK;
		break;
	case OID_GEN_MEDIA_CONNECT_STATUS:
		v = MediaState();
		break;
	case OID_GEN_MAXIMUM_SEND_PACKETS:
		v = 1;
		break;
	case OID_GEN_XMIT_OK:
		v = Ad.TxOk;
		break;
	case OID_GEN_RCV_OK:
		v = Ad.RxOk;
		break;
	case OID_GEN_XMIT_ERROR:
		v = Ad.TxErr;
		break;
	case OID_GEN_RCV_ERROR:
		v = Ad.RxErr;
		break;
	case OID_GEN_RCV_NO_BUFFER:
		v = Ad.RxNoBuf;
		break;
	case OID_802_3_PERMANENT_ADDRESS:
	case OID_802_3_CURRENT_ADDRESS:
		src = Ad.Mac;
		n = 6;
		break;
	case OID_802_3_MULTICAST_LIST:
		src = Ad.Mc.addr;
		n = 6 * Ad.Mc.count;
		break;
	case OID_802_3_MAXIMUM_LIST_SIZE:
		v = MAXMCAST;
		break;
	case OID_802_3_MAC_OPTIONS:
	case OID_802_3_RCV_ERROR_ALIGNMENT:
	case OID_802_3_XMIT_ONE_COLLISION:
	case OID_802_3_XMIT_MORE_COLLISIONS:
		v = 0;
		break;
	default:
		*written = 0;
		*needed = 0;
		return NDIS_STATUS_INVALID_OID;
	}
	if (len < n) {
		*written = 0;
		*needed = n;
		return NDIS_STATUS_INVALID_LENGTH;
	}
	memcpy(buf, src, n);
	*written = n;
	*needed = 0;
	return NDIS_STATUS_SUCCESS;
}

static NDIS_STATUS Ps2NetSet(NDIS_HANDLE ctx, NDIS_OID oid, PVOID buf, ULONG len, PULONG read, PULONG needed)
{
	ULONG v;
	(void)ctx;
	*read = 0;
	*needed = 0;
	switch (oid) {
	case OID_GEN_CURRENT_PACKET_FILTER:
	case OID_GEN_CURRENT_LOOKAHEAD:
	case OID_GEN_PROTOCOL_OPTIONS:
		if (len != 4) {
			*needed = 4;
			return NDIS_STATUS_INVALID_LENGTH;
		}
		memcpy(&v, buf, 4);
		*read = 4;
		if (oid == OID_GEN_CURRENT_PACKET_FILTER) {
			if (v & ~FILTERS)
				return NDIS_STATUS_NOT_SUPPORTED;
			if (v != Ad.Filter)
				Ps2Print("PS2NET: packet filter %x\n", v);
			Ad.Filter = v;
			Ps2Fw2(VV_NETCTL, PS2NT_NET_FILTER, v);
		} else if (oid == OID_GEN_CURRENT_LOOKAHEAD) {
			if (v > MAXLOOKAHEAD)
				return NDIS_STATUS_INVALID_DATA;
			Ad.Lookahead = v;
		}
		return NDIS_STATUS_SUCCESS;
	case OID_802_3_MULTICAST_LIST:
		if (len % 6) {
			*needed = (len / 6 + 1) * 6;
			return NDIS_STATUS_INVALID_LENGTH;
		}
		if (len / 6 > MAXMCAST)
			return NDIS_STATUS_MULTICAST_FULL;
		Ad.Mc.count = len / 6;
		memcpy(Ad.Mc.addr, buf, len);
		*read = len;
		Ps2Fw2(VV_NETCTL, PS2NT_NET_MCAST, (ULONG)&Ad.Mc);
		return NDIS_STATUS_SUCCESS;
	}
	return NDIS_STATUS_INVALID_OID;
}

static NDIS_STATUS Ps2NetReset(PBOOLEAN addressing, NDIS_HANDLE ctx)
{
	(void)ctx;
	*addressing = FALSE;
	Ps2Fw2(VV_NETCTL, PS2NT_NET_RESET, 0);
	Ps2Print("PS2NET: reset\n");
	return NDIS_STATUS_SUCCESS;
}

static BOOLEAN Ps2NetCheckForHang(NDIS_HANDLE ctx)
{
	(void)ctx;
	return FALSE;
}

static VOID Ps2NetStop(VOID)
{
	BOOLEAN c;
	if (Ad.TimerOn) {
		NdisMCancelTimer(&Ad.Timer, &c);
		Ad.TimerOn = FALSE;
	}
	Ps2Fw2(VV_NETCTL, PS2NT_NET_FILTER, 0);
}

static VOID Ps2NetHalt(NDIS_HANDLE ctx)
{
	(void)ctx;
	Ps2NetStop();
	NdisMDeregisterAdapterShutdownHandler(Ad.Handle);
	Ps2Print("PS2NET: halted\n");
}

static VOID Ps2NetShutdown(PVOID ctx)
{
	(void)ctx;
	Ps2Fw2(VV_NETCTL, PS2NT_NET_FILTER, 0);
}

static NDIS_STATUS Ps2NetInitialize(PNDIS_STATUS open_err, PUINT medium, PNDIS_MEDIUM media, UINT nmedia,
				    NDIS_HANDLE handle, NDIS_HANDLE config)
{
	struct ps2nt_netinfo ni;
	UINT i;
	(void)open_err;
	(void)config;
	for (i = 0; i < nmedia && media[i] != NdisMedium802_3; i++)
		;
	if (i == nmedia)
		return NDIS_STATUS_UNSUPPORTED_MEDIA;
	if (!Ps2FwHas(VV_NETSTATS)) {
		Ps2Print("PS2NET: firmware without the network entries\n");
		return NDIS_STATUS_ADAPTER_NOT_FOUND;
	}
	if (Ps2Fw1(VV_NETINFO, (ULONG)&ni) != 0) {
		Ps2Print("PS2NET: no network adapter (Mode A, NET=0 or no adapter)\n");
		return NDIS_STATUS_ADAPTER_NOT_FOUND;
	}
	memset(&Ad, 0, sizeof(Ad));
	Ad.Handle = handle;
	memcpy(Ad.Mac, ni.mac, 6);
	Ad.Link = ni.link;
	Ad.Speed = ni.speed;
	Ad.Lookahead = MAXLOOKAHEAD;
	*medium = i;
	NdisMSetAttributes(handle, &Ad, FALSE, NdisInterfaceInternal);
	NdisMInitializeTimer(&Ad.Timer, handle, Ps2NetTimer, &Ad);
	NdisMSetPeriodicTimer(&Ad.Timer, POLL_MS);
	Ad.TimerOn = TRUE;
	NdisMRegisterAdapterShutdownHandler(handle, &Ad, Ps2NetShutdown);
	Ps2Print("PS2NET: adapter %02x:%02x:%02x:%02x:%02x:%02x, link %u, %u Mbit/s, poll %u ms\n", ni.mac[0],
		 ni.mac[1], ni.mac[2], ni.mac[3], ni.mac[4], ni.mac[5], ni.link, ni.speed, POLL_MS);
	return NDIS_STATUS_SUCCESS;
}

__attribute__((section("INIT")))
NTSTATUS DriverEntry(PVOID DriverObject, PVOID RegistryPath)
{
	NDIS40_MINIPORT_CHARACTERISTICS c;
	NDIS_STATUS s;
	NdisInitializeWrapper(&Wrapper, DriverObject, RegistryPath, NULL);
	memset(&c, 0, sizeof(c));
	c.Ndis30Chars.MajorNdisVersion = 4;
	c.Ndis30Chars.MinorNdisVersion = 0;
	c.Ndis30Chars.CheckForHangHandler = Ps2NetCheckForHang;
	c.Ndis30Chars.HaltHandler = Ps2NetHalt;
	c.Ndis30Chars.InitializeHandler = Ps2NetInitialize;
	c.Ndis30Chars.QueryInformationHandler = Ps2NetQuery;
	c.Ndis30Chars.ResetHandler = Ps2NetReset;
	c.Ndis30Chars.SendHandler = Ps2NetSend;
	c.Ndis30Chars.SetInformationHandler = Ps2NetSet;
	c.Ndis30Chars.TransferDataHandler = Ps2NetTransferData;
	s = NdisMRegisterMiniport(Wrapper, &c, sizeof(c));
	Ps2Print("PS2NET: NdisMRegisterMiniport (NDIS 4.0, %u bytes) = %08x\n", (ULONG)sizeof(c), (ULONG)s);
	if (s != NDIS_STATUS_SUCCESS) {
		NdisTerminateWrapper(Wrapper, NULL);
		return STATUS_UNSUCCESSFUL;
	}
	return STATUS_SUCCESS;
}
