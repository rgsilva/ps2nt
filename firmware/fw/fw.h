/* ps2arc firmware: internal interfaces. */
#ifndef FW_H
#define FW_H

#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
#include "arc.h"
#include "../common/bootinfo.h"

#define KSEG0(p) (0x80000000u | (uint32_t)(p))
#define KSEG1(p) (0xa0000000u | (uint32_t)(p))
#define PHYS(va) ((uint32_t)(va) & 0x1fffffffu)
#define PTR(a) ((void *)(uintptr_t)(uint32_t)(a))
#define U32(p) ((uint32_t)(uintptr_t)(p))
#define PAGE 4096u

#ifndef ARCTRACE
#define ARCTRACE 0
#endif

extern struct bootinfo fw_bi;

/* lib.c */
void *memcpy(void *d, const void *s, size_t n);
void *memmove(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
int memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, size_t n);
int stricmp_(const char *a, const char *b);
int strnicmp_(const char *a, const char *b, size_t n);
char *strcpy(char *d, const char *s);
char *strchr(const char *s, int c);
char *strrchr(const char *s, int c);
int toupper_(int c);
int tolower_(int c);
size_t strlcpy_(char *d, const char *s, size_t n);
int vsnprintf_(char *buf, size_t n, const char *fmt, va_list ap);
int snprintf_(char *buf, size_t n, const char *fmt, ...);
uint32_t strtou_(const char *s, const char **end, int base);

/* sio.c / log */
void sio_putc(char c);
void sio_puts(const char *s);
void sio_printf(const char *fmt, ...);
/* to the GS console and SIO */
void fw_printf(const char *fmt, ...);
/* to the GS console, SIO and the IOP log (ps2link host console): bring-up diagnostics */
void fw_diag(const char *fmt, ...);
#if ARCTRACE
#define TRACE(...) sio_printf(__VA_ARGS__)
#else
#define TRACE(...) do { } while (0)
#endif

/* cons.c */
void cons_init(void);
void cons_write(const char *s, uint32_t n);
int cons_avail(void);
int cons_script_done(void);
uint32_t cons_read(char *buf, uint32_t n);
void cons_set_keys(const char *s);
void cons_display_status(struct arc_display_status *st);

int cons_scancode(void);

/* ntdev.c */
void ntdev_init(void);
void ntdev_quiesce(void); /* before a firmware restart: upload off, GS memory black, interrupt sources off */
void ntdev_gs_black(void); /* upload off, GS memory black */
void ocr_poll(void);
int ocr_find(const char *s, uint32_t n);
extern int fb_on;

/* mem.c */
void mem_init(void);
void mem_mark(uint32_t phys, uint32_t size, uint32_t type);
struct arc_memdesc *mem_next(struct arc_memdesc *cur);
void mem_dump(void);

/* cfg.c */
struct cfgnode {
	struct arc_component c; /* first: the ARC pointer is the node pointer */
	struct cfgnode *parent, *child, *peer;
	const void *data;
	struct blkdev *dev;     /* disk peripherals */
};
void cfg_init(void);
struct cfgnode *cfg_root(void);
struct cfgnode *cfg_node(struct arc_component *c);
/* parses device components of path; *rest = first char after them (partition(n), console(n), "\file") */
struct cfgnode *cfg_walk(const char *path, const char **rest);
const char *cfg_mnemonic(uint32_t type);

/* blk.c */
struct ps2nt_blkreq;
struct blkdev {
	const char *name;
	uint32_t sector_size;
	uint64_t nsectors;
	int (*read)(struct blkdev *d, uint64_t lba, uint32_t count, void *buf);
	int (*write)(struct blkdev *d, uint64_t lba, uint32_t count, const void *buf);
	void *priv;
	uint32_t type, flags; /* PS2NT_BLK_DISK / PS2NT_BLK_CDROM, PS2NT_BLKF_* */
	/* optional asynchronous requests (NT drivers): 1 = done, 0 = pending */
	int (*start)(struct blkdev *d, struct ps2nt_blkreq *r);
	int (*poll)(struct blkdev *d, struct ps2nt_blkreq *r);
};
/* byte access on top of the sector interface; returns ARC status */
arc_status blk_rw(struct blkdev *d, uint64_t off, void *buf, uint32_t len, int write);
/* partition n (1-4 primary, 5+ logical) of d: byte offset and size; 0 = whole disk */
arc_status blk_partition(struct blkdev *d, uint32_t n, uint64_t *off, uint64_t *size);

/* iso.c: ISO 9660 file lookup (2048-byte sectors); the extent is contiguous */
arc_status iso_open(struct blkdev *dev, const char *path, uint64_t *off, uint32_t *size);

/* fat.c */
struct fatfs {
	struct blkdev *dev;
	uint64_t base;
	uint32_t bps, spc, rsvd, nfats, rootents, fatsz, totsec, type;
	uint32_t fatstart, rootstart, datastart, nclusters, root_clus;
};
struct fatfile {
	struct fatfs *fs;
	uint32_t first_clus, size, attr;
	uint32_t cur_clus, cur_idx; /* cluster cache for sequential reads */
};
arc_status fat_mount(struct fatfs *fs, struct blkdev *dev, uint64_t base, uint64_t size);
arc_status fat_open(struct fatfs *fs, const char *path, struct fatfile *f);
arc_status fat_read(struct fatfile *f, uint32_t off, void *buf, uint32_t len, uint32_t *got);

/* dev.c */
void dev_init(void);
arc_status dev_open(const char *path, uint32_t mode, uint32_t *fid);
arc_status dev_close(uint32_t fid);
arc_status dev_read(uint32_t fid, void *buf, uint32_t len, uint32_t *count);
arc_status dev_write(uint32_t fid, const void *buf, uint32_t len, uint32_t *count);
arc_status dev_seek(uint32_t fid, struct arc_large *off, uint32_t mode);
arc_status dev_readstatus(uint32_t fid);
arc_status dev_fileinfo(uint32_t fid, struct arc_fileinfo *fi);
const char *dev_name(uint32_t fid);

/* env.c */
void env_init(void);
void env_load(const char *text, uint32_t len);
const char *env_get(const char *name);
arc_status env_set(const char *name, const char *value);
void env_persist(int on);   /* 1: every env_set rewrites the NVRAM file (bridge slot 2) */
int env_save(void);
uint32_t env_envp(uint32_t *vec, uint32_t max); /* fills "NAME=value" pointers, returns count */

/* coff.c */
struct coff_image {
	uint32_t entry, low, high; /* high: one past the end */
	uint32_t gp;
};
arc_status coff_load(const char *path, struct coff_image *img);
const char *sym_lookup(uint32_t addr, uint32_t *off);
uint32_t sym_find(const char *name);

/* arc.c */
void arc_init(void);
void arc_boot(void);
void arc_boot_override(const char *name, const char *value); /* boot selection value, not in the environment */
const char *arc_boot_var(const char *name);
void fw_halt(const char *why) __attribute__((noreturn));
void fw_halt_black(const char *why) __attribute__((noreturn)); /* NT picture on: GS memory black, then fw_halt */
/* stats.c */
void stats_init(void);
void stats_print(uint32_t what);
void stats_tick(void);
void stats_key(int b);
void fw_restart(const char *why) __attribute__((noreturn));
uint32_t fw_reltime(void);

/* cpu.c: Config.BPE (R5900 branch prediction) off for stock NT code */
void cpu_bpe_off(void);
void cpu_bpe_report(void);
void cpu_tick(void);
void cpu_restart_note(void);
uint32_t cpu_config_set(uint32_t v);

/* nt.c, wd.c: NT mode, watchdog, state report, heartbeat (wd.c) */
extern int fw_ntmode;
int nt_mem_check(uint32_t va, unsigned size, int store);
uint32_t nt_pending(void);
void nt_carrier_rearm(void);
uint32_t nt_recheck_count(void); /* deferred sources given back by the timer 1 tick */
uint32_t nt_intc_want(void);
uint32_t nt_dmac_want(void);
void nt_masks_apply(void);
void wd_init(void);
void wd_nt_start(void);
uint32_t wd_intc_own(void);
void wd_t1(void);
void wd_clock(void);
void wd_carrier(void);
void wd_check(uint32_t src);
uint32_t wd_vv_in(uint32_t n);
void wd_vv_out(uint32_t n, uint32_t t0);
void wd_ring(uint32_t kind, uint32_t epc, uint32_t a, uint32_t b);
void wd_manual(void);
void wd_fb_console(int on);
void wd_fb_on(void);
uint32_t wd_clock_ticks(void);
uint32_t wd_t1_ticks(void);
int wd_heart(uint32_t pos[4]);
int wd_overlay(uint32_t *fbp, uint32_t *src_y, uint32_t *rows);
void wd_stat(char *b, uint32_t max);
extern uint32_t wd_stress;
int fw_opt(const char *name, char *out, uint32_t max);
uint32_t fw_opt_u(const char *name, uint32_t def);
extern uint32_t sio_dropped;
extern int sio_nt_on;
void cons_overlay(const char *s, uint32_t n, uint32_t fbp);
/* video.c */
struct gscons_env;
struct gsvgeo;
void video_apply(struct gscons_env *e);
const struct gsvgeo *video_geo(void);
uint32_t video_mode(void);
int video_width(uint32_t w); /* NT desktop width; 1 = the output changed: cons_init() must follow */
uint32_t video_desktop_rows(void);
void video_report(void);
void video_calibrate(uint32_t secs);
/* ntdev.c */
uint32_t fb_intc_own(void);
void fb_vblank(void);
void fb_bench(void);
void fb_kick(uint32_t ms);
uint32_t fb_upload_count(void);
uint32_t pad_buttons(void); /* mouse.c: pad button bits (1 = down, bit 0 select, bit 3 start), 0 = no data */
extern char fw_cfg[2048];
int cfg_value(const char *txt, const char *name, char *out, uint32_t max);

/* exc.c */
void exc_init(void);
uint32_t exc_emulated(void);

/* start.S */
void flush_all(void);
void tlb_clear(void);
uint32_t call_o32(uint32_t entry, uint32_t sp, uint32_t a0, uint32_t a1, uint32_t a2);
uint32_t read_count(void);
/* arc.c: CP0 Count extended to 64 bits (Count wraps every 14.56 s: every interval that can be longer
   is measured with this; it must be read at least once per 14.5 s, the timer 1 tick does) */
uint64_t fw_now64(void);
#define FW_COUNT_MS 294912u
static inline uint32_t fw_ms_since(uint64_t t)
{
	uint64_t d = (fw_now64() - t) / FW_COUNT_MS;
	return d > 0xffffffffull ? 0xffffffffu : (uint32_t)d;
}
uint32_t read_status(void);
void write_status(uint32_t v);
uint32_t read_config(void);
uint32_t config_write(uint32_t v); /* kseg1 only: use cpu_config_set */
extern uint32_t fw_vector[FV_COUNT];
extern char _end[], _stack_top[];

#endif
