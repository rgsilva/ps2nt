/* Resident firmware services for the NT HAL ("SBIOS"): the vendor vector of the System Parameter
 * Block (SPB +0x24 length, +0x28 pointer). Each entry is an o32-callable function (up to 4
 * arguments). Shared by the firmware (n32) and the HAL (o32): only 32-bit fields. */
#ifndef PS2NT_H
#define PS2NT_H

#ifndef PS2NT_HAVE_TYPES
#include <stdint.h>
#endif

#define PS2NT_MAGIC   0x544e3250u /* "P2NT" */
#define PS2NT_VERSION 1

/* vendor vector indexes */
#define VV_VERSION   0  /* uint32_t (void): PS2NT_MAGIC */
#define VV_CONWRITE  1  /* void (const char *s, uint32_t n): GS console (ARC control sequences), echo on SIO */
#define VV_SIOWRITE  2  /* void (const char *s, uint32_t n): EE SIO; a "STAT|" line also to ps2nt-log.txt */
#define VV_NTINSTALL 3  /* int (const struct ps2nt_install *): NT vectors; 0 = done */
#define VV_SHARED    4  /* struct ps2nt_shared *(void) */
#define VV_INTENABLE 5  /* void (uint32_t vector, uint32_t level): level 0 = disable */
#define VV_EOI       6  /* void (uint32_t vector): end of interrupt (source back in the mask) */
#define VV_HALT      7  /* void (const char *why): stops, never returns */
/* devices for the NT drivers (drivers/README.md): block units, frame buffer, keyboard */
#define VV_BLKINFO   8  /* int (uint32_t unit, struct ps2nt_blkinfo *): 0 = unit present, -1 = none */
#define VV_BLKIO     9  /* int (struct ps2nt_blkreq *): PS2NT_BLK_DONE (status in req) or PS2NT_BLK_PENDING */
#define VV_BLKPOLL  10  /* int (struct ps2nt_blkreq *): the same for a pending request */
#define VV_FBINFO   11  /* int (struct ps2nt_fbinfo *): 0 = frame buffer present */
#define VV_FBCTL    12  /* int (uint32_t op, uint32_t arg): PS2NT_FB_*; 0 = done */
#define VV_FBCLUT   13  /* void (uint32_t first, uint32_t count, const uint32_t *rgb): 0x00BBGGRR each */
#define VV_KBDREAD  14  /* int (void): next scan code byte (set 1, 0xe0 prefix), -1 = none,
                           PS2NT_KBD_BUGCHECK = test request: the driver calls KeBugCheckEx */
#define PS2NT_KBD_BUGCHECK 0x100
#define VV_MOUSEREAD 15 /* int (struct ps2nt_mouse *): 1 = new data (motion since the last call and the
                           button state), 0 = nothing new; USB mouse and gamepad merged */
#define VV_STATS    16  /* void (uint32_t what): emulation statistics to the log; PS2NT_STATS_* */
#define VV_COUNT    17  /* entries every ps2arc firmware has (HAL and driver check) */
/* later entries: check the vendor vector length first (Ps2FwHas in drivers/common/ps2fw.h) */
#define VV_MOUSEREADW 17 /* int (struct ps2nt_mouse *): as VV_MOUSEREAD, also fills wheel */
#define VV_KBDCTL   18  /* void (uint32_t op, uint32_t arg): PS2NT_KBDCTL_* to the USB keyboards */
/* network adapter (firmware fw/net.c, NT miniport drivers/ps2net): Ethernet frames without FCS */
#define VV_NETINFO  19  /* int (struct ps2nt_netinfo *): 0 = adapter present, -1 = none (Mode A, NET=0,
                           no adapter, older ntbridge) */
#define VV_NETSEND  20  /* int (const void *frame, uint32_t len): 0 = queued, 1 = queue full (try again
                           later), -1 = bad length or no adapter. The frame is copied. */
#define VV_NETRECV  21  /* int (void *buf, uint32_t max): length of the next received frame (copied to
                           buf, at most max bytes), 0 = none. Runs the bridge (poll). */
#define VV_NETCTL   22  /* int (uint32_t op, uint32_t arg): PS2NT_NET_*; 0 = done */
#define VV_NETSTATS 23  /* int (struct ps2nt_netstats *): 0 */
/* 24, 25: free (no service yet; they return -1). The next new service takes 24. */
/* sound (firmware fw/snd.c, NT driver drivers/ps2snd): PCM wave output through audsrv on the IOP */
#define VV_SNDINFO  26  /* int (struct ps2nt_sndinfo *): 0 = sound present, -1 = none (SOUND=0, no audsrv,
                           older ntbridge) */
#define VV_SNDWRITE 27  /* int (const void *pcm, uint32_t len, uint32_t fmt, uint32_t flags): bytes taken
                           (copied; 0 = no room now or the IOP still plays another format), -1 = no
                           sound or a bad format. fmt = PS2NT_SNDFMT; flags PS2NT_SNDW_*. Runs the bridge. */
#define VV_SNDCTL   28  /* int (uint32_t op, uint32_t arg): PS2NT_SND_*; 0 = done, -1 = no sound */
#define VV_TOTAL    29

#define PS2NT_NET_FILTER 0 /* arg = PS2NT_NETF_RX_* bits (NDIS packet filter values) */
#define PS2NT_NET_MCAST  1 /* arg = struct ps2nt_netmcast * */
#define PS2NT_NET_POLL   2 /* runs the bridge: sends queued frames, asks for received ones */
#define PS2NT_NET_RESET  3 /* drops received frames not yet taken (firmware and IOP) */
#define PS2NT_NETF_RX_DIRECTED  0x01u
#define PS2NT_NETF_RX_MULTICAST 0x02u
#define PS2NT_NETF_RX_ALLMULTI  0x04u
#define PS2NT_NETF_RX_BROADCAST 0x08u
#define PS2NT_NETF_RX_PROMISC   0x20u
#define PS2NT_NET_MAXMCAST 32
#define PS2NT_LINK_DOWN    0
#define PS2NT_LINK_UP      1
#define PS2NT_LINK_UNKNOWN 2 /* the adapter never reported its link (PCSX2): frames flow anyway */
struct ps2nt_netinfo {
	uint32_t flags;     /* 0 */
	uint8_t mac[8];     /* 6 bytes used */
	uint32_t link;      /* PS2NT_LINK_* */
	uint32_t speed;     /* Mbit/s */
	uint32_t max_frame; /* bytes without FCS (1514) */
	uint32_t tx_queue;  /* firmware transmit queue, bytes */
	uint32_t rx_queue;  /* firmware receive queue, bytes */
	char name[24];      /* adapter name, NUL-terminated */
};
struct ps2nt_netmcast {
	uint32_t count;
	uint8_t addr[PS2NT_NET_MAXMCAST][6];
};
struct ps2nt_netstats {
	uint32_t tx_frames, tx_bytes, tx_full;   /* frames from NT, refused (queue full) */
	uint32_t rx_frames, rx_bytes, rx_short;  /* frames to NT, cut to the caller's buffer */
	uint32_t calls, call_errors, calls_lost, turns; /* bridge network calls: failed, given up, turns before a queued block request */
	uint32_t call_us_max, rx_window;         /* longest call (us), receive bytes asked for now */
	uint32_t iop_rx_frames, iop_rx_drop_full, iop_rx_drop_filter, iop_rx_drop_alloc;
	uint32_t iop_tx_frames, iop_tx_drop_full, iop_tx_bad;
	uint32_t smap_rx_dropped, smap_rx_errors, smap_tx_dropped, smap_tx_errors;
	uint32_t link_ups, link_downs, iop_free; /* IOP free memory, bytes */
};

/* sound format word (= NTB_SND_FMT of the bridge): rate in Hz, 16-bit flag, stereo flag */
#define PS2NT_SNDFMT(rate, bits, ch) ((rate) | ((bits) == 16 ? 0x100000u : 0) | ((ch) == 2 ? 0x200000u : 0))
#define PS2NT_SNDW_MORE 1u /* VV_SNDWRITE flags: the driver has more data queued after these bytes */
#define PS2NT_SND_PAUSE  0 /* VV_SNDCTL ops */
#define PS2NT_SND_RESUME 1
#define PS2NT_SND_RESET  2 /* data not yet played is dropped (the IOP plays it muted) */
#define PS2NT_SND_VOLUME 3 /* arg = left | right << 16, 0..0xffff each (one value for both) */
#define PS2NT_SND_POLL   4 /* runs the bridge; a status call when the last one is older than 50 ms */
#define PS2NT_SND_STATUS 5 /* arg = struct ps2nt_sndstatus * */
struct ps2nt_sndinfo {
	uint32_t flags;      /* 0 */
	uint32_t ring;       /* IOP ring, bytes */
	uint32_t rates;      /* bit 0 11025, 1 22050, 2 44100, 3 32000, 4 48000 (8/16 bit, mono/stereo each) */
	char name[24];       /* NUL-terminated */
};
#define PS2NT_SNDS_IDLE  0 /* status.state: nothing plays */
#define PS2NT_SNDS_RUN   1
#define PS2NT_SNDS_PAUSE 2
struct ps2nt_sndstatus {
	uint32_t state;      /* PS2NT_SNDS_* of the IOP (last reply) */
	uint32_t sent;       /* bytes taken by VV_SNDWRITE ever (all formats) */
	uint32_t played;     /* of them played (estimate, steps of one reply) */
	uint32_t underruns;  /* IOP ring empty while the driver had more data */
	uint32_t calls, errors, lost; /* bridge sound calls; failed; bytes the IOP did not take */
	uint32_t iop_fed, iop_dry;    /* chunks given to audsrv; of them short (silence added) */
};

#define PS2NT_KBDCTL_LEDS      0 /* arg = NT LedFlags: 1 Scroll Lock, 2 Num Lock, 4 Caps Lock */
#define PS2NT_KBDCTL_TYPEMATIC 1 /* arg = delay ms << 16 | rate (characters per second) */

#define PS2NT_MB_LEFT   1u
#define PS2NT_MB_RIGHT  2u
#define PS2NT_MB_MIDDLE 4u
#define PS2NT_MF_USB    1u /* flags: USB mouse driver present */
#define PS2NT_MF_PAD    2u /* gamepad as a mouse */
struct ps2nt_mouse {
	int32_t dx, dy;   /* counts; +x right, +y down */
	uint32_t buttons; /* PS2NT_MB_* now down */
	uint32_t flags;   /* PS2NT_MF_* */
	int32_t wheel;    /* VV_MOUSEREADW only (VV_MOUSEREAD writes the first 16 bytes): notches, + = away from the user */
};
#define PS2NT_STATS_LINE  0 /* one summary line */
#define PS2NT_STATS_FULL  1 /* all counters and the trapping PCs */

/* interrupt vector numbers (HAL and firmware): INTC source s = 16 + s, DMAC channel c = 32 + c */
#define PS2NT_VEC_INTC 16
#define PS2NT_VEC_DMAC 32
#define PS2NT_INTC_TIM0 9
#define PS2NT_INTC_TIM1 10

/* PCR words used by the firmware vectors (PCR = 0xfffff000) */
#define PS2NT_PCR_IRQL  0xfffff509u /* CurrentIrql (byte) */
#define PS2NT_PCR_CAUSE 0xfffffff0u /* Cause image read by the NT handler copy (+0xb4) */
#define PS2NT_PCR_SOFT  0xfffffff8u /* virtual Cause IP1:IP0 (bits 9:8), kernel patch group D */
#define PS2NT_PCR_K1    0xfffffffcu /* k1 save of KiGeneralException, kernel patch group C */

/* block units. The buffer is a kernel virtual address (kseg0 or mapped, resident and locked
   while the request runs). One request per unit at a time. */
#define PS2NT_BLK_DISK  0  /* direct-access disk */
#define PS2NT_BLK_CDROM 5  /* CD-ROM, 2048-byte sectors */
#define PS2NT_BLKF_RO        1u
#define PS2NT_BLKF_REMOVABLE 2u
#define PS2NT_BLKF_FLOPPY    4u /* floppy disk image (OEMDISK=): ps2disk answers as a SCSI floppy drive */
struct ps2nt_blkinfo {
	uint32_t type;        /* PS2NT_BLK_DISK / PS2NT_BLK_CDROM */
	uint32_t flags;       /* PS2NT_BLKF_* */
	uint32_t sector_size; /* bytes */
	uint32_t sectors_lo;  /* number of sectors */
	uint32_t sectors_hi;
	char name[24];        /* backend name, NUL-terminated */
};

#define PS2NT_BLK_READ  0
#define PS2NT_BLK_WRITE 1
#define PS2NT_BLK_FLUSH 2
#define PS2NT_BLK_DONE    0
#define PS2NT_BLK_PENDING 1
/* status */
#define PS2NT_BLKS_OK       0
#define PS2NT_BLKS_BADREQ   1  /* unknown op or unit */
#define PS2NT_BLKS_RANGE    2  /* LBA out of range */
#define PS2NT_BLKS_IO       3  /* medium or transport error */
#define PS2NT_BLKS_RO       4  /* write to a read-only unit */
#define PS2NT_BLKS_NOTREADY 5  /* no medium */
struct ps2nt_blkreq {
	uint32_t op;      /* PS2NT_BLK_READ / WRITE / FLUSH */
	uint32_t unit;
	uint32_t lba_lo;
	uint32_t lba_hi;
	uint32_t count;   /* sectors */
	uint32_t buf;     /* kernel virtual address */
	uint32_t status;  /* PS2NT_BLKS_*, set by the firmware when done */
	uint32_t fw[3];   /* firmware use */
};

/* shadow frame buffer: physical RAM reserved by the firmware (FirmwarePermanent), uploaded to
   the GS on the clock tick while the frame buffer mode is on */
struct ps2nt_fbinfo {
	uint32_t phys;    /* physical address */
	uint32_t size;    /* reserved bytes */
	uint32_t width, height, stride, bpp; /* current mode: 640x448, 640x480 or 704x480, 8 bpp indexed or
	                                        16 bpp (PS2NT_FB16_*) */
	uint32_t period;  /* upload period in clock ticks (10 ms) */
	uint32_t flags;   /* PS2NT_FBF_* */
};
#define PS2NT_FBF_MODES  1u /* PS2NT_FB_MODE works: 640x448 and 640x480 */
#define PS2NT_FBF_PREF448 2u /* the desktop should use 640x448 (shown 1:1 and in full; VIDEO_DESKTOP) */
#define PS2NT_FBF_HWPTR  4u /* PS2NT_FB_PTRSHAPE/PTRPOS work: GS sprite pointer (VIDEO_HWPOINTER=1) */
#define PS2NT_FBF_FORMATS 8u /* PS2NT_FB_FORMAT works: 640x480, 640x448 at 8 and 16 bpp */
#define PS2NT_FBF_W704   16u /* PS2NT_FB_FORMAT takes 704x480 too (8 and 16 bpp) */
#define PS2NT_FB_CONSOLE 0 /* upload off, firmware text console back (HAL display) */
#define PS2NT_FB_ON      1 /* upload on; arg = period in ticks (0: default) */
#define PS2NT_FB_UPLOAD  2 /* one upload now */
#define PS2NT_FB_CLEAR   3 /* the frame of the current mode to arg (8 bpp: palette index, 16 bpp:
                              pixel value) */
#define PS2NT_FB_MODE    4 /* arg = rows: 448 or 480; -1 = refused */
#define PS2NT_FB_PTRSHAPE 5 /* arg = 256 bytes: 32x32 AND mask, then XOR mask (PS2NT_FBF_HWPTR) */
#define PS2NT_FB_PTRPOS  6 /* arg = x | y << 16 (signed 16-bit, top left), PS2NT_PTR_HIDE = off */
#define PS2NT_PTR_HIDE   0x80008000u
#define PS2NT_FB_FORMAT  7 /* arg = PS2NT_FBFMT(width, rows, bpp): 640x448, 640x480, 704x480; 8/16; -1 = refused.
                              stride = width * bpp / 8; the frame buffer keeps its address */
#define PS2NT_FBFMT(w, h, bpp) ((w) | (h) << 12 | (bpp) << 24)
/* 16 bpp pixel = the GS PSMCT16 texel: red bits 0-4, green 5-9, blue 10-14, bit 15 not used */
#define PS2NT_FB16_RED   0x001fu
#define PS2NT_FB16_GREEN 0x03e0u
#define PS2NT_FB16_BLUE  0x7c00u

#define PS2NT_INSTF_LAYOUT 1u /* flags: cause_off and exits[] are valid (the HAL checked the build); required */

struct ps2nt_install {
	uint32_t magic;   /* PS2NT_MAGIC */
	uint32_t genexc;  /* KiGeneralException in the loaded kernel image (kseg0) */
	uint32_t size;    /* its length in bytes (0x238) */
	uint32_t flags;   /* PS2NT_INSTF_* */
	uint32_t cause_off; /* offset of its mfc0 t7,Cause */
	uint32_t exits[3];  /* exit-to-user teq 0x3cc sites (kseg0): KiAlternateExit, KiSystemServiceExit,
	                       KiInterruptExit; PCSX2 APC stub only there */
};

struct ps2nt_stats {
	uint32_t ints;      /* entries at 0x200 */
	uint32_t spurious;  /* entries at 0x200 with nothing to deliver */
	uint32_t carrier;   /* entries with IP7 (Count/Compare carrier) */
	uint32_t deliver;   /* entries passed to NT */
	uint32_t soft_apc;  /* APC deliveries by the carrier */
	uint32_t soft_dpc;  /* DPC deliveries by the carrier */
	uint32_t deferred;  /* sources masked because their level was not above the IRQL */
	uint32_t teq;       /* virtual Cause writes (teq traps) */
	uint32_t im7off;    /* carrier entries that cleared Status.IM7 */
	uint32_t raise;     /* r59emu RAISE results */
	uint32_t refill;    /* of them: refills done by the firmware */
	uint32_t invalid;   /* of them: TLB invalid (re-executed natively) */
	uint32_t modified;  /* of them: TLB modified (re-executed natively) */
	uint32_t level[9];  /* deliveries per IRQL (virtual IP line) */
};

struct ps2nt_shared {
	uint32_t magic;
	uint8_t intc_level[16]; /* IRQL of INTC source s (0 = none) */
	uint8_t dmac_level[16]; /* IRQL of DMAC channel c */
	uint32_t intc_enabled, intc_deferred, intc_inservice;
	uint32_t dmac_enabled, dmac_deferred, dmac_inservice;
	uint32_t emulated;      /* r59emu: instructions emulated */
	struct ps2nt_stats st;
	uint32_t stress;        /* PS2STRESS test bits (PS2NT_STRESS_*); 0 = normal */
	uint32_t clock_heals;   /* HAL: compare flag found set without its INTC bit after the acknowledge */
};

/* PS2STRESS (fault injection for PCSX2 tests; never set on the console) */
#define PS2NT_STRESS_ACKOLD 1u /* HAL: old clock acknowledge order (EQUF first, INTC_STAT second) */
#define PS2NT_STRESS_ACKGAP 2u /* HAL: every 500th tick waits for the next compare between the two writes */
#define PS2NT_STRESS_LATE   4u /* firmware: every 97th clock entry spins 0-12 ms before the decision */
#define PS2NT_STRESS_NOARM  8u /* firmware: every 64th teq request does not arm the carrier */
#define PS2NT_STRESS_SIFSLOW 16u /* firmware: a SIF reply is taken 1 ms after it is first seen (console latency) */
#define PS2NT_STRESS_LONGCLK 32u /* firmware: every 200th clock routine lasts 12 ms, interrupts on */

#endif
