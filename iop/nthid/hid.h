/* USB HID parsing for nthid: configuration descriptor walk, report descriptor parser, report
 * decoder, key engine (HID usages -> PC scan codes set 1, typematic). No IOP dependencies: also
 * built on the host for the unit tests (test/). */
#ifndef NTHID_HID_H
#define NTHID_HID_H
#include <stdarg.h>

#define HID_MAXIF      4   /* HID interfaces kept per device */
#define HID_MAXFIELDS  32
#define HID_MAXREPORTS 16
#define HID_MAXLIST    32  /* usages of array fields that use a usage list */
#define HID_MAXAPPS    8

/* ---- configuration descriptor ---- */

struct hid_ifinfo {
	unsigned char ifnum, cls, sub, proto;
	unsigned char has_hid, country, ep_addr, ep_attr;
	unsigned char ep_interval, nep;
	unsigned short ep_mps, rdesc_len, bcd_hid;
	int ep_off;  /* offset of the interrupt IN endpoint descriptor in the config descriptor, -1 none */
	int out_off; /* interrupt OUT endpoint, -1 none */
};

struct hid_cfginfo {
	unsigned char cfgval, nif, nhid, skipped; /* nif: interfaces (alt 0); skipped: HID ones over HID_MAXIF */
	unsigned short total;
	struct hid_ifinfo ifs[HID_MAXIF];
};

/* walks one configuration descriptor (len bytes); returns the number of HID interfaces, < 0 bad */
int hid_walk_config(const unsigned char *c, int len, struct hid_cfginfo *o);

/* ---- report descriptor ---- */

enum {
	HF_NONE, HF_X, HF_Y, HF_WHEEL, HF_PAN, HF_BUTTONS, HF_KEYVAR, HF_KEYARR,
	HF_CONSVAR, HF_CONSARR, HF_SYSVAR, HF_SYSARR, HF_LED, HF_COUNT
};
#define HFF_REL    1u
#define HFF_SIGNED 2u
#define HFF_LIST   4u /* array: value - lmin indexes ulist[list..list+nlist) */

struct hid_field {
	unsigned char rid, kind, flags, size;
	unsigned short count, bitoff; /* bit offset after the report ID byte */
	unsigned short page, umin, umax, list, nlist;
	int lmin, lmax;
};

struct hid_report {
	unsigned char id;
	unsigned short in_bits, out_bits, feat_bits;
};

#define HL_KBD   1u
#define HL_MOUSE 2u
#define HL_CONS  4u
#define HL_SYS   8u
#define HL_LED   16u
#define HL_VENDOR 32u

struct hid_layout {
	int nfields, nreports, uses_ids, errors, napps, truncated;
	unsigned int has;               /* HL_* from the application collections and fields */
	unsigned int apps[HID_MAXAPPS]; /* page << 16 | usage of each top-level application collection */
	struct hid_field f[HID_MAXFIELDS];
	struct hid_report r[HID_MAXREPORTS];
	unsigned short ulist[HID_MAXLIST];
	int nlist;
};

/* parses a report descriptor; line (if not 0) gets one text line per item (debug) */
typedef void (*hid_line_fn)(void *ctx, const char *line);
int hid_parse(const unsigned char *d, int len, struct hid_layout *L, hid_line_fn line, void *ctx);
/* input report size in bytes, report ID byte included; 0 = report ID not known */
int hid_input_bytes(const struct hid_layout *L, int rid);
const struct hid_field *hid_led_field(const struct hid_layout *L);
int hid_output_bytes(const struct hid_layout *L, int rid); /* without the ID byte */
const char *hid_kind_name(int kind);

/* ---- reports -> events ---- */

/* virtual key usages 0..255: 0x00-0xe7 keyboard page (0xe0-0xe7 modifiers),
   0xe8-0xf9 consumer keys, 0xfa-0xfc system control (power, sleep, wake) */
#define HD_KBD  1u
#define HD_CONS 2u
#define HD_SYS  4u

struct hid_event {
	unsigned char dom;       /* key domains this report sets (HD_*) */
	unsigned char mouse;     /* 1: motion/wheel fields present */
	unsigned char btn_valid; /* 1: buttons field present */
	unsigned char rollover;  /* 1: keyboard reports ErrorRollOver (keep the old keys) */
	unsigned char keys[32];  /* bitmap of virtual usages down (only the domains in dom) */
	int dx, dy, wheel, pan;
	unsigned int buttons;    /* bit 0 = button 1 (left), 1 right, 2 middle, 3/4 back/forward */
	int rid;
};

enum { HID_MODE_NONE, HID_MODE_BOOT, HID_MODE_REPORT };

/* returns 0 = decoded, -1 = not usable (unknown report ID, too short) */
int hid_decode_report(const struct hid_layout *L, const unsigned char *d, int len, struct hid_event *e);
/* boot protocol: proto 1 keyboard (8 bytes), 2 mouse (3+ bytes) */
int hid_decode_boot(int proto, const unsigned char *d, int len, struct hid_event *e);
/* 1 if a report on a boot interface is really a report protocol report (ID byte + known size) */
int hid_looks_like_report(const struct hid_layout *L, int proto, const unsigned char *d, int len);
/* 1 if a report protocol report has a known report ID and at least its size */
int hid_report_fits(const struct hid_layout *L, const unsigned char *d, int len);
/* one input report of an interface in *mode (HID_MODE_*). proto: boot protocol of the interface
   (1 kbd, 2 mouse, 0 none). automode: a boot interface that sends report protocol reports (report
   ID + exact size) is switched to HID_MODE_REPORT and *switched set; after that, reports that do
   not fit a report ID are decoded as boot reports. Returns 0 = decoded into e, -1 = not. */
int hid_decode(const struct hid_layout *L, int layout_ok, int proto, int automode, int *mode, int *switched,
	       const unsigned char *d, int len, struct hid_event *e);
int hid_consumer_slot(unsigned int usage); /* consumer usage -> virtual usage, 0 = none */
int hid_system_slot(unsigned int usage);   /* GD system control usage -> virtual usage, 0 = none */

/* ---- key engine: virtual usage state of all keyboards -> set 1 scan code bytes ---- */

#define HK_QUEUE 512

struct hid_keys {
	unsigned char cnt[256];          /* sources that hold each usage down */
	unsigned char q[HK_QUEUE];
	unsigned int head, tail, lost, bytes;
	unsigned int rep_key, rep_due, delay_us, period_us;
};

void hk_init(struct hid_keys *k, unsigned int delay_ms, unsigned int period_ms);
/* applies event e to one source's key bitmap cur (32 bytes); returns the number of bytes queued */
int hk_update(struct hid_keys *k, unsigned char *cur, const struct hid_event *e, unsigned int now_us);
void hk_release_all(struct hid_keys *k, unsigned char *cur);
int hk_tick(struct hid_keys *k, unsigned int now_us); /* typematic; returns bytes queued */
int hk_read(struct hid_keys *k, unsigned char *buf, int max);
int hk_pending(const struct hid_keys *k);
unsigned int hk_set1(unsigned int u); /* set 1 make code, bit 7 = 0xe0 prefix, 0 = none */
const char *hk_usage_name(unsigned int u);

/* ---- text ---- */

int hfmt(char *buf, int max, const char *fmt, ...);
int hvfmt(char *buf, int max, const char *fmt, va_list ap);
int hid_hex(char *buf, int max, const unsigned char *d, int n);
/* one text line per descriptor of a configuration descriptor */
void hid_dump_config(const unsigned char *c, int len, hid_line_fn line, void *ctx);
void hid_dump_device(const unsigned char *d, hid_line_fn line, void *ctx);
void hid_dump_layout(const struct hid_layout *L, hid_line_fn line, void *ctx);
void hid_dump_event(const struct hid_event *e, char *buf, int max);

#endif
