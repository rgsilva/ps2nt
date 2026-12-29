/* ntbridge protocol: one SIF RPC server on the IOP (ntbridge.irx), called by the EE launcher (ps2sdk
 * SifCallRpc) and by the resident firmware (own SIF layer, firmware/fw/sif.c). Shared by the IRX
 * (mipsel), the launcher and the firmware (mips64r5900el): 32-bit fields only.
 *
 * One call = one request header (64 bytes) + request data, sent into the server buffer; the reply
 * is one reply header (64 bytes) + reply data, written by the IOP to the caller's receive buffer.
 * All sizes are multiples of 16 bytes on the wire. */
#ifndef NTBRIDGE_H
#define NTBRIDGE_H

#define NTB_SID       0x4e544252u /* RPC server id "RBTN" */
#define NTB_MAGIC     0x3142544eu /* "NTB1" */
/* Version rules: NTB_PING reports NTB_VERSION. The EE side uses a feature only when the IOP reports
   a version that has it. The IOP ignores request bits that it does not know, so an older EE side
   gets the old replies. 2: base. 3: NTB_RQ_MOUSE. 4: NTB_NETINFO, NTB_NETIO, NTB_NETCTL. 5: NTB_RQ_MOUSE
   on NTB_NETIO. 6: NTB_INPUT, NTB_TESTDELAY. */
#define NTB_VERSION   6
#define NTB_HDR       64
#define NTB_MAXDATA   65536       /* data bytes per call, both directions */
#define NTB_BUFSIZE   (NTB_HDR + NTB_MAXDATA)
#define NTB_SLOTS     8
#define NTB_PATHMAX   192
#define NTB_MAXKEYS   32          /* scan code bytes per reply */

/* RPC function numbers */
#define NTB_PING    0  /* reply: result = NTB_VERSION, data = 64-byte build/feature text */
#define NTB_OPEN    1  /* slot, flags NTB_O_*, data = path (NUL-terminated); reply: size */
#define NTB_CLOSE   2  /* slot; flags NTB_CLOSE_REMOVE: also remove the file */
#define NTB_READ    3  /* slot, offset, len -> data */
#define NTB_WRITE   4  /* slot, offset, len, data */
#define NTB_SIZE    5  /* slot -> size; result bit 0: raw sector I/O */
#define NTB_SYNC    6  /* slot (or NTB_ALL): data to the device: file slots are closed and opened again
                       (FatFs f_sync), raw slots get the block device flush; NTB_ALL also writes the
                       log file now */
#define NTB_KBD     7  /* only the keyboard bytes of the reply; flags = LED bits + NTB_KBD_SETLED */
#define NTB_LOG     8  /* data = text lines, printed by the IOP (ps2link sends it to the host) and
                       put into the log file; flags NTB_LOG_* */
#define NTB_STATS   9  /* reply data = struct ntb_stats */
#define NTB_PUT     10 /* slot, data: replaces the whole file (open O_TRUNC, write, close, open) */
#define NTB_PAD     11 /* gamepad through padman: off_lo = EE physical address of a 128-byte area that
                       padman fills by SIF DMA every frame (libpad "old" format, two 64-byte
                       records), flags NTB_PAD_*; reply result: 0 = done, else NTB_E* */
#define NTB_LOGFILE 12 /* data = log file path; off_lo = size cap in bytes (0: 4 MB). The old file
                       becomes PATH.old (without its extension: ps2nt-log.old); reply result = boot
                       number (first line "PS2NT log, boot N") */
#define NTB_DIAG    13 /* USB/pendrive report for the launcher's wait: off_lo = last line number seen;
                       reply data = text (NUL-terminated, lines < 79 columns): the state table
                       (NTB_DIAG_TABLE) and the new IOP lines of usbd/bdm/usbmass_bd; result =
                       newest line number; size_lo = mounted FAT volumes (mass0: ...) */

/* network, version 4 (net.c on ../ntnet/ntnet.irx, found at run time). Without ntnet.irx (Mode A:
   ps2link owns the adapter; NET=0) every network op answers NTB_EOPEN. An older ntbridge answers
   NTB_EBADOP. */
#define NTB_NETINFO 14 /* reply data = struct ntnet_info (../ntnet/ntnet.h) */
#define NTB_NETIO   15 /* request data = transmit frame records (ntnet.h); off_lo = receive bytes wanted
                       (<= NTB_MAXDATA; reply data of that size); reply: result = receive record bytes,
                       size_lo = transmit records taken | receive frames still waiting << 16, size_hi =
                       free transmit ring bytes. Records not taken did not fit: send them again. */
#define NTB_NETCTL  16 /* flags NTB_NET_*; FILTER: off_lo = NTNET_F_* bits, data = multicast addresses
                       (6 bytes each, up to NTNET_MAXMCAST) */

/* version 6 */
#define NTB_INPUT   17 /* input push: off_lo = EE physical address of a struct ntb_inp (64-byte aligned, used
                       only uncached by the EE; 0 = push off), off_hi = token, copied into every push. The
                       IOP writes the area by SIF DMA (no IRQ tag) when keys or the mouse changed (at most
                       every NTB_INP_US) and at least every NTB_INP_BEAT_US. While the push is on, replies
                       carry no key bytes and NTB_RQ_MOUSE / the ps2mouse server give no motion.
                       Reply result = NTB_INP_US. */
#define NTB_TESTDELAY 18 /* test: off_lo = min ms, off_hi = max ms (0 0 = off), slot = every Nth call
                       (0 = 1): NTB_READ, NTB_WRITE and NTB_SYNC calls made while NT runs wait a random time
                       in min..max first (a slow USB stick) */

/* sound (snd.c on audsrv.irx, found at run time; ntbsnd.h). No version: an older ntbridge answers
   NTB_EBADOP. */
#define NTB_SNDINFO 20 /* off_lo = NTB_SNDI_*; reply data = struct ntb_sndinfo */
#define NTB_SNDIO   21 /* PCM in, struct ntb_sndstat out; result = bytes taken */

#define NTB_ALL     0xffu

#define NTB_O_READ   1u /* read-only */
#define NTB_O_RDWR   2u /* read/write, never truncating; refused if the device fails a test file */
#define NTB_O_CREATE 4u /* create if missing (RDWR: at open; PUT: at the first PUT) */
#define NTB_O_BLOCK  8u /* sector image: refused if its size is 0 or not a multiple of 512 */
#define NTB_O_PUT   16u /* read-only handle; PUT replaces the whole file (no read/write open) */
#define NTB_O_NORAW 32u /* never raw sector I/O (file I/O through the file system) */
#define NTB_O_SCRATCH 64u /* make the file new with off_lo zero bytes first (speed test); reply
                       result = microseconds of that write */

#define NTB_CLOSE_REMOVE 1u

#define NTB_LOG_FILEONLY 1u /* log file only, no printf (lines the host has seen already) */
#define NTB_LOG_FLUSH    2u /* write the log file now */

#define NTB_KBD_SETLED    0x100u /* flags & 7: LEDs, bit 0 Num, 1 Caps, 2 Scroll (HID order) */
#define NTB_KBD_TYPEMATIC 0x200u /* off_lo = delay ms (0 = no repeat), off_hi = period ms */

#define NTB_DIAG_TABLE 1u /* NTB_DIAG flags: also the USB/block device/volume table */

/* request flags in ntb_req.pad[NTB_RQ_WORD] (pad[0..2]: firmware watch words) */
#define NTB_RQ_WORD  3
#define NTB_RQ_MOUSE 1u /* version 3; ops NTB_KBD, NTB_LOG, NTB_PAD: the reply data is a struct ntb_mouse
                       (len_out >= its size): the USB mouse state, read as the ps2mouse server does.
                       Version 5, op NTB_NETIO: the struct ntb_mouse follows the receive area, at reply
                       data + off_lo (off_lo a multiple of 16, off_lo + 32 <= NTB_MAXDATA) */

#define NTB_NET_FILTER 1u /* NTB_NETCTL flags */
#define NTB_NET_RESET  2u /* received frames waiting on the IOP are dropped */

#define NTB_PAD_OPEN   1u /* padInit + padPortOpen(port 0, slot 0) */
#define NTB_PAD_ANALOG 2u /* padSetMainMode(DualShock, locked) */

/* status */
#define NTB_OK       0
#define NTB_EBADOP   1
#define NTB_EBADSLOT 2
#define NTB_EOPEN    3
#define NTB_EIO      4
#define NTB_ERANGE   5
#define NTB_ERO      6
#define NTB_EREFUSED 7 /* OPEN: result = NTB_R_* */

/* OPEN refused: reasons */
#define NTB_R_EMPTY     1 /* BLOCK: size 0 */
#define NTB_R_ALIGN     2 /* BLOCK: size not a multiple of 512 */
#define NTB_R_TRUNCATES 3 /* the device empties files opened read/write (test file) */
#define NTB_R_PROBE     4 /* the test file could not be written or read */
#define NTB_R_CHANGED   5 /* the size changed on the read/write open */

struct ntb_req {
	unsigned int magic;   /* NTB_MAGIC */
	unsigned int op;      /* also the RPC function number */
	unsigned int slot;
	unsigned int off_lo, off_hi;
	unsigned int len;     /* data bytes (request data for WRITE/OPEN/LOG/PUT, wanted bytes for READ) */
	unsigned int flags;
	unsigned int seq;     /* echoed */
	unsigned int pad[8];
};

struct ntb_rep {
	unsigned int magic;   /* NTB_MAGIC */
	unsigned int status;  /* NTB_OK, NTB_E* */
	unsigned int result;  /* op specific: bytes done, version, ioman error */
	unsigned int seq;
	unsigned int size_lo, size_hi;
	unsigned int nkeys;   /* valid bytes in keys[] */
	unsigned int kbdflags; /* bit 0: keyboard driver open, bit 1: keys lost (queue full) */
	unsigned char keys[NTB_MAXKEYS]; /* PC scan codes set 1 (make/break, 0xe0 / 0xe1 prefixes) */
};

#define NTB_MOUSE_MAGIC 0x3155434du /* "MOU1" */
struct ntb_mouse {
	unsigned int magic;   /* NTB_MOUSE_MAGIC */
	int dx, dy, wheel;    /* motion and wheel notches since the last read */
	unsigned int buttons; /* bit 0 left, 1 right, 2 middle */
	unsigned int flags;   /* bit 0: nthid present */
	unsigned int pad[2];
};

/* NTB_INPUT area. The DMA writes it in address order: seq first, seq_end last; the EE reads seq_end,
   then the data, then seq, and uses the data only when both are equal. */
#define NTB_INP_MAGIC 0x31504e49u /* "INP1" */
#define NTB_INP_KEYS  256
#define NTB_INP_US      4000u  /* IOP poll of nthid */
#define NTB_INP_BEAT_US 20000u /* push without a change after this */
struct ntb_inph {
	unsigned int seq;       /* push number, from 1 */
	unsigned int magic;     /* NTB_INP_MAGIC */
	unsigned int token;     /* off_hi of NTB_INPUT */
	unsigned int key_head;  /* key bytes since NTB_INPUT; byte n is keys[n % NTB_INP_KEYS] */
	int mx, my, mwheel;     /* sums of the mouse motion since NTB_INPUT */
	unsigned int buttons;   /* bit 0 left, 1 right, 2 middle */
	unsigned int kbdflags;  /* as ntb_rep.kbdflags */
	unsigned int iop_us;    /* IOP clock of this push */
	/* counters since NTB_INPUT; *_max: largest in this and the last second (us) */
	unsigned int pushes, push_gap_max; /* push_gap: time between two pushes */
	unsigned int dma_busy;  /* the IOP poll found the last push still in the SIF queue (EE channel stopped) */
	unsigned int dma_fail;  /* sceSifSetDma refused (queue full) */
	unsigned int dma_wait_max; /* how long a push that was found busy stayed in the queue */
	/* nthid_counters (../nthid/nthid.h) */
	unsigned int hid_reports, hid_motion, hid_gaps, hid_gap_max;
	unsigned int pad[13];
};
struct ntb_inp {
	struct ntb_inph h;      /* 128 bytes */
	unsigned char keys[NTB_INP_KEYS];
	unsigned int pad[15];
	unsigned int seq_end;   /* = h.seq */
};

struct ntb_stats {
	unsigned int calls, reads, writes, read_bytes, write_bytes, errors, keys, keys_lost;
	unsigned int read_us, write_us; /* time inside the device read/write, microseconds (IOP clock) */
	unsigned int raw_ops;           /* of reads + writes: raw sector I/O */
	unsigned int log_bytes, log_lost, log_flushes, log_us; /* log file: bytes written, bytes lost, writes, time */
	unsigned int mouse_polls; /* version 3: polls with NTB_RQ_MOUSE (was pad) */
};

#endif
