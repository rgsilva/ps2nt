/* nthid.irx: USB HID keyboards and mice for ps2nt (IOP). Library "nthid" (export table, see
 * exports.tab). Import it statically (I_nthid_* below, in imports.lst between nthid_IMPORTS_start
 * and nthid_IMPORTS_end) or at run time with QueryLibraryEntryTable (NTHID_X_* = index into the
 * returned function table). Only 32-bit fields in the structs: also read by the EE. */
#ifndef NTHID_H
#define NTHID_H

#define NTHID_VERSION 1

/* mouse buttons: bit 0 left, 1 right, 2 middle, 3 back, 4 forward (HID button n = bit n-1) */
#define NTHID_MB_LEFT   1u
#define NTHID_MB_RIGHT  2u
#define NTHID_MB_MIDDLE 4u

/* keyboard LEDs (HID order, as ntbridge NTB_KBD flags) */
#define NTHID_LED_NUM    1u
#define NTHID_LED_CAPS   2u
#define NTHID_LED_SCROLL 4u

/* protocol modes */
#define NTHID_MODE_AUTO   0 /* boot where offered, report protocol otherwise and on report-ID data */
#define NTHID_MODE_BOOT   1 /* boot where offered, never switch */
#define NTHID_MODE_REPORT 2 /* report protocol everywhere (SET_PROTOCOL(1) on boot interfaces) */

#define NTHID_MAXIFS 16

struct nthid_ifstat {
	unsigned int dev;     /* device slot + 1 */
	unsigned int devid;   /* usbd device id */
	unsigned int vidpid;  /* vendor << 16 | product */
	unsigned int ifnum, cls_sub_proto; /* class << 16 | subclass << 8 | protocol */
	unsigned int mode;    /* 0 none, 1 boot, 2 report */
	unsigned int has;     /* HL_* bits of hid.h: 1 kbd 2 mouse 4 consumer 8 system 16 leds 32 vendor */
	unsigned int state;   /* 0 setup, 1 running, 2 failed, 3 gone */
	unsigned int reports, errors, rdesc_len, uses_ids;
	unsigned int ep, mps, switched, port;  /* port: hub path, one nibble per level, root first */
};

struct nthid_info {
	unsigned int version, ndev, nif, attaches, detaches;
	unsigned int kbd_bytes, kbd_lost, mouse_reports, mode;
	unsigned int delay_ms, period_ms, leds, pad[4];
	struct nthid_ifstat ifs[NTHID_MAXIFS];
};

/* exported functions (index in the export table) */
#define NTHID_X_KBD_READ     4
#define NTHID_X_MOUSE_READ   5
#define NTHID_X_KBD_SETLEDS  6
#define NTHID_X_KBD_CONFIG   7
#define NTHID_X_GET_INFO     8
#define NTHID_X_SET_MODE     9
#define NTHID_X_GET_NAME     10
#define NTHID_X_SET_LOG_HOOK 11
#define NTHID_X_GET_COUNTERS 12

/* report timing (nthid_get_counters): totals since load; gap_max_us = longest gap under 1 s between
   two mouse reports with motion, in this or the last second (see wmax_* below) */
struct nthid_counters {
	unsigned int reports;    /* interrupt IN reports of all interfaces */
	unsigned int motion;     /* mouse reports with motion */
	unsigned int gaps;       /* gaps of 30-1000 ms between two motion reports */
	unsigned int gap_max_us;
};

/* PC scan codes set 1 (make/break, 0xe0/0xe1 prefixes) of all keyboards, typematic included;
   returns the bytes copied (0..max) */
int nthid_kbd_read(unsigned char *buf, int max);
/* relative motion and wheel since the last call, buttons now down; returns 1 if anything
   changed since the last call, else 0 */
int nthid_mouse_read(int *dx, int *dy, int *wheel, unsigned int *buttons);
/* NTHID_LED_* to every keyboard (SET_REPORT) */
void nthid_kbd_setleds(unsigned int leds);
/* typematic: delay before the first repeat and repeat period, in ms; delay 0 = no typematic */
void nthid_kbd_config(unsigned int delay_ms, unsigned int period_ms);
int nthid_get_info(struct nthid_info *out);
/* NTHID_MODE_*: SET_PROTOCOL to every boot interface now, then decodes in the new mode */
void nthid_set_mode(int mode);
/* "manufacturer product" of a device slot (nthid_ifstat.dev) into buf; returns length */
int nthid_get_name(unsigned int dev, char *buf, int max);
/* fn(line) for each log line, called by the log thread after its printf (NULL = off) */
void nthid_set_log_hook(void (*fn)(const char *line));
void nthid_get_counters(struct nthid_counters *c);

#ifdef _IOP
/* largest value in this and the last second of a microsecond clock */
struct wmax {
	unsigned int cur, prev, sec;
};

static inline void wmax_roll(struct wmax *w, unsigned int t)
{
	unsigned int s = t / 1000000u;
	if (s != w->sec) {
		w->prev = s == w->sec + 1 ? w->cur : 0;
		w->cur = 0;
		w->sec = s;
	}
}

static inline void wmax_put(struct wmax *w, unsigned int v, unsigned int t)
{
	wmax_roll(w, t);
	if (v > w->cur)
		w->cur = v;
}

static inline unsigned int wmax_get(struct wmax *w, unsigned int t)
{
	wmax_roll(w, t);
	return w->cur > w->prev ? w->cur : w->prev;
}
#endif

#ifdef _IOP
#include <irx.h>
#define nthid_IMPORTS_start DECLARE_IMPORT_TABLE(nthid, 1, 1)
#define nthid_IMPORTS_end END_IMPORT_TABLE
#define I_nthid_kbd_read    DECLARE_IMPORT(4, nthid_kbd_read)
#define I_nthid_mouse_read  DECLARE_IMPORT(5, nthid_mouse_read)
#define I_nthid_kbd_setleds DECLARE_IMPORT(6, nthid_kbd_setleds)
#define I_nthid_kbd_config  DECLARE_IMPORT(7, nthid_kbd_config)
#define I_nthid_get_info    DECLARE_IMPORT(8, nthid_get_info)
#define I_nthid_set_mode    DECLARE_IMPORT(9, nthid_set_mode)
#define I_nthid_get_name    DECLARE_IMPORT(10, nthid_get_name)
#define I_nthid_set_log_hook DECLARE_IMPORT(11, nthid_set_log_hook)
#define I_nthid_get_counters DECLARE_IMPORT(12, nthid_get_counters)
#endif

#endif
