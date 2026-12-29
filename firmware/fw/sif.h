/* Firmware SIF layer (sif.c) and IOP bridge client (bridge.c). */
#ifndef SIF_H
#define SIF_H

#include <stdint.h>

struct sif_state {
	uint32_t ready, busy, done;
	uint32_t iopbuf;             /* IOP command receive buffer (IOP address) */
	uint32_t client_token, rpc_id;
	uint32_t server, server_buf; /* from the bind: IOP server data, server receive buffer */
	uint32_t t0;
	uint32_t sent, received, calls, timeouts, rx_other, rx_empty, err_d6, d5_arms;
	uint32_t d5_entry, stat_entry, bind_tries;
};
extern struct sif_state sif;

/* send/receive variants (probes/sifprobe); 0 = default */
#define SIF_OPT_D6DIR   1u /* D6 CHCR with DIR = 1 (0x185) */
#define SIF_OPT_NORMAL  2u /* D6 normal mode, IOP tag + data in one copy buffer, one DMA each (Linux) */
#define SIF_OPT_SPLIT   4u /* IOP tag by a REF of its own (the first form; fails on the console) */
#define SIF_OPT_D5RESET 8u /* sif_init: stop and re-arm D5 even if running (CHCR 0, QWC 0, MADR 0) */
extern uint32_t sif_opt;
#define SIF_STRESS_SLOW 16u /* PS2NT_STRESS_SIFSLOW (../common/ps2nt.h) */
int sif_set_saddr(uint32_t ee_addr); /* SIF_CMD_CHANGE_SADDR with any EE address */

int sif_init(uint32_t iopbuf);
int sif_bind(uint32_t sid, uint32_t ms);
int sif_call_start(uint32_t fno, uint32_t src, uint32_t ssize, uint32_t recv, uint32_t rsize);
int sif_bind_to(uint32_t sid, uint32_t ms, uint32_t *server, uint32_t *server_buf);
int sif_call_start_to(uint32_t server, uint32_t server_buf, uint32_t fno, uint32_t src, uint32_t ssize, uint32_t recv,
		      uint32_t rsize);
int sif_rpc_poll(void);
int sif_rpc_wait(uint32_t ms);
void sif_service(void);
void sif_dcache_wbinv(const void *p, uint32_t len);
void sif_regdump(void (*pr)(const char *fmt, ...)); /* DMA/SBUS/INTC registers, lines < 78 chars */

/* bridge.c */
struct ps2nt_blkreq;
struct ps2nt_mouse;
struct blkdev;
int br_init(void);
void br_configure(void); /* environment options (PS2BRSPIN) */
void br_push_init(void); /* input push by the IOP (after PS2NT.CFG is read) */
void br_push_off(void);  /* before a restart */
void br_stats(void);
int br_present(void);
uint32_t br_version(void); /* ntbridge protocol from the ping, 0 = no bridge */
int br_slot_size(uint32_t slot, uint64_t *size);
int br_read(uint32_t slot, uint64_t off, void *buf, uint32_t len);
int br_write(uint32_t slot, uint64_t off, const void *buf, uint32_t len);
int br_put(uint32_t slot, const void *buf, uint32_t len);
int br_sync(uint32_t slot);
int br_open_slot(uint32_t slot, const char *path, uint32_t flags, uint32_t off, uint64_t *size, uint32_t *result,
		 int *raw);
int br_close(uint32_t slot, int remove);
void br_log(const char *s);
struct blkdev *br_blkdev(uint32_t slot, uint32_t sector_size, int readonly, const char *name);
/* asynchronous block requests (NT drivers): 1 = done (status set), 0 = pending */
int br_blk_start(struct blkdev *d, struct ps2nt_blkreq *r);
int br_blk_poll(struct blkdev *d, struct ps2nt_blkreq *r);
int br_kbd_byte(void);   /* next scan code byte from the USB keyboard, -1 = none */
void br_kbd_leds(uint32_t hid_leds);   /* bit 0 Num, 1 Caps, 2 Scroll */
void br_kbd_typematic(uint32_t delay_ms, uint32_t period_ms);
void br_idle(void);      /* completes a running call (before restart) */
extern uint32_t br_kbd_flags;
int br_pad_open(uint32_t area_phys); /* NTB_PAD open: 0 = done */
void br_pad_request(uint32_t flags);  /* NTB_PAD flags with the next keyboard poll */
void br_mouse_service(void);         /* USB mouse: starts or completes a ps2mouse read */
int br_mouse_present(void);
int br_mouse_bind(void);         /* loader phase: 0 = ps2mouse server bound */
void br_log_async(const char *s); /* queued for the IOP log, sent by the next poll (any level) */
void br_tick(uint32_t idle_ms);  /* watchdog tick: replies, log text, keyboard while NT is idle */
void br_input_tick(void);        /* vblank / timer 1: input poll replies and starts (EXL = 1) */
void br_inp_read(void);          /* NT's mouse read: input poll freshness */
void br_inp_line(void);          /* "STAT| inp" line */
struct br_state {
	uint32_t kind, age_ms, op, queued, kbd_calls, blk_calls, abandoned, logq, loglost;
	uint32_t token, ntb_ms, turns, started[5], done[5]; /* kinds: none, sync, block, kbd/log, mouse; turns: kbd | mouse << 16 */
	uint32_t stale_ms, late; /* given-up call waiting for its late reply (ms since the give-up); late replies dropped */
};
void br_state(struct br_state *b);
/* network calls for net.c */
struct ntb_rep;
int br_net_start(uint32_t op, const void *data, uint32_t len_in, uint32_t len_out, uint64_t off, uint32_t flags,
		 int force);
int br_net_busy(void);
uint32_t br_net_turns(void);
void br_service(void);
int br_call_sync(uint32_t op, uint64_t off, const void *in, uint32_t len_in, void *out, uint32_t len_out, uint32_t flags,
		 struct ntb_rep *rep);

/* sound calls for snd.c */
int br_snd_start(uint32_t op, const void *data, uint32_t len_in, uint32_t len_out, uint64_t off, uint32_t flags,
		 int force);
int br_snd_busy(void);
uint32_t br_snd_holds(void); /* urgent sound calls that held back a block request */

/* snd.c */
struct ps2nt_sndinfo;
void snd_init(void);
void snd_done(const struct ntb_rep *r, const uint8_t *data); /* bridge: a sound call ended */
int snd_turn(void);           /* bridge: control flags that waited for a turn; 0 = started */
void snd_diag_line(void);
void snd_diag(void);          /* diagnostics: test tones */
void snd_stat_line(void);     /* "STAT| snd" line */
int snd_vv_info(struct ps2nt_sndinfo *si);
int snd_vv_write(const void *pcm, uint32_t len, uint32_t fmt, uint32_t flags);
int snd_vv_ctl(uint32_t op, uint32_t arg);

/* net.c */
void net_init(void);
void net_done(const struct ntb_rep *r, const uint8_t *data); /* bridge: a network call ended */
int net_turn(void);           /* bridge: the network call that waited for a turn; 0 = started */
int net_input_turn(void);     /* bridge: input poll as a receive call (engine free); 0 = started */
void net_diag_line(void);     /* diagnostics: one line (adapter, MAC, link) */
void net_diag(void);          /* diagnostics build: DHCP discover + ARP request, replies shown */
void net_stat_line(void);     /* "STAT| net" line */
struct ps2nt_netinfo;
struct ps2nt_netmcast;
struct ps2nt_netstats;
int net_vv_info(struct ps2nt_netinfo *ni);
int net_vv_send(const void *frame, uint32_t len);
int net_vv_recv(void *buf, uint32_t max);
int net_vv_ctl(uint32_t op, uint32_t arg);
int net_vv_stats(struct ps2nt_netstats *st);

/* mouse.c */
void mouse_init(void);
void mouse_usb_report(int32_t dx, int32_t dy, int32_t wheel, uint32_t buttons);
int mouse_read(struct ps2nt_mouse *m, int with_wheel);
void mouse_stats(void);

#endif
