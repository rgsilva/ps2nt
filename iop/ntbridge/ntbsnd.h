/* ntbridge sound ops (snd.c, design: ../../drivers/ps2snd/README.md): PCM wave output through
 * audsrv.irx (found at run time). Shared by the IRX (mipsel), the launcher and the firmware
 * (mips64r5900el): 32-bit fields only.
 *
 * NTB_SNDINFO: off_lo = NTB_SNDI_* flags; reply data = struct ntb_sndinfo. Without audsrv the
 *   reply has status NTB_OK and flags without NTB_SNDF_READY.
 * NTB_SNDIO: request data = PCM bytes in format off_lo (NTB_SND_FMT), flags = NTB_SND_*,
 *   off_hi = volume (NTB_SND_VOLUME); reply: result = bytes taken (0: ring full, or another
 *   format still playing), data = struct ntb_sndstat. NTB_EOPEN when sound is not ready. */
#ifndef NTBSND_H
#define NTBSND_H

/* format word: rate in Hz, 16-bit flag, stereo flag */
#define NTB_SND_FMT(rate, bits, ch) ((rate) | ((bits) == 16 ? 0x100000u : 0) | ((ch) == 2 ? 0x200000u : 0))
#define NTB_SND_RATE(f) ((f) & 0xfffffu)
#define NTB_SND_BITS(f) (((f) & 0x100000u) ? 16u : 8u)
#define NTB_SND_CH(f)   (((f) & 0x200000u) ? 2u : 1u)
#define NTB_SND_FRAME(f) (NTB_SND_BITS(f) / 8u * NTB_SND_CH(f)) /* bytes per sample frame */

#define NTB_SNDI_INIT 1u /* find libsd and audsrv, audsrv_init, start the feeder (once) */
#define NTB_SNDI_CAPTURE 2u /* test aid: request data = a host: path; every PCM byte given to audsrv
                               (16-bit, after the conversion) is also written there (PS2SNDCAP=) */

#define NTB_SND_MORE   1u  /* NT has more data queued after these bytes */
#define NTB_SND_PAUSE  2u
#define NTB_SND_RESUME 4u
#define NTB_SND_RESET  8u  /* before the data: ring dropped, old audsrv data played muted */
#define NTB_SND_VOLUME 16u /* off_hi = 0..0x3fff (audsrv units, both channels) */

#define NTB_SNDF_LIBSD  1u /* library "libsd" registered */
#define NTB_SNDF_AUDSRV 2u /* library "audsrv" registered */
#define NTB_SNDF_INIT   4u /* audsrv_init was called (result in init_rc) */
#define NTB_SNDF_READY  8u /* feeder running: NTB_SNDIO works */

#define NTB_SNDINFO_MAGIC 0x31444e53u /* "SND1" */
#define NTB_SNDSPU 12                 /* SPU2 registers in a snapshot (ntb_sndinfo.spu_names) */
struct ntb_sndinfo {
	unsigned int magic, flags;
	int init_rc, fmt_rc, vol_rc, thread_id; /* audsrv_init, audsrv_set_format, audsrv_set_volume, feeder */
	unsigned int ring_size;                 /* our ring, bytes */
	unsigned int iop_free, iop_maxfree;     /* IOP memory now */
	unsigned int ssbus[4];                  /* bf801404 bf80140c bf801014 bf801414 (SPU2 bus setup) */
	unsigned int dma[4];                    /* IOP DMA ch4 CHCR, ch7 CHCR, DPCR, DPCR2 (after init) */
	unsigned short spu_before[NTB_SNDSPU];  /* SPU2 registers before audsrv_init (0: libsd missing) */
	unsigned short spu_after[NTB_SNDSPU];   /* and after */
	unsigned int pad[4];
};

#define NTB_SNDST_IDLE   0 /* audsrv stopped, its ring holds silence */
#define NTB_SNDST_RUN    1
#define NTB_SNDST_PAUSE  2
#define NTB_SNDSTAT_MAGIC 0x32444e53u /* "SND2" */
struct ntb_sndstat {
	unsigned int magic, state, fmt;  /* fmt: format of the data in the ring (0 = none yet) */
	unsigned int ring_used, ring_free;
	unsigned int in_total, played;   /* bytes taken ever, bytes played ever (estimate, input format) */
	unsigned int underruns, dry, silence; /* underrun events; chunks fed short or with silence only */
	unsigned int fed, refused, switches, resets, errors; /* chunks fed; writes refused (other format
	                                    playing); format changes; resets; audsrv short writes */
	unsigned int muted;              /* 1 = after a reset, old audsrv data still playing silently */
};

#endif
