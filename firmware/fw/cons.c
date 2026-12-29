/* Console: GS output, EE SIO mirror, scripted keyboard input. */
#include "fw.h"
#include "sif.h"
#include "../common/gscons.h"

#define SIO_ISR KSEG1(0x1000f130)
#define SIO_TXFIFO KSEG1(0x1000f180)

#ifndef PS2ARC_KEYS
#define PS2ARC_KEYS ""
#endif

/* Scripted input (README.md "Keyboard input"). Items: a character, or <NAME> (a key: ENTER, ESC,
   TAB, BS, SPACE, F1-F12, UP, DOWN, LEFT, RIGHT, PGUP, PGDN, HOME, END, INS, DEL; BUGCHECK =
   value 0x100 to the NT keyboard driver, which then stops NT: test of the bug check display). Gates:
   "{text}" waits until the screen shows text (the console text since the last gate, or in the
   frame buffer mode the recognised screen), "~" waits one second, "<WAIT n>" waits n seconds.
   ARC console reads get characters (ENTER = CR); the NT keyboard (VV_KBDREAD) gets set 1 scan
   codes, make and break, with 0xe0 for the extended keys and left shift where needed. */
static const char keys_default[] = PS2ARC_KEYS;
static const char *keys = keys_default;
static uint32_t keys_len = sizeof(keys_default) - 1, keys_pos;
static char seen[1024];
static uint32_t nseen;

static void seen_add(char c)
{
	if (nseen == sizeof(seen)) {
		memmove(seen, seen + sizeof(seen) / 2, sizeof(seen) / 2);
		nseen = sizeof(seen) / 2;
	}
	seen[nseen++] = c;
}

static uint64_t wait_start;
static uint32_t wait_on;

/* 1 when n seconds have passed since the gate was first reached */
static int waited(uint32_t n)
{
	uint64_t t = fw_now64();
	if (!wait_on) {
		wait_on = 1;
		wait_start = t;
	}
	if (n && (t - wait_start) / 294912u < (uint64_t)n * 1000u)
		return 0;
	wait_on = 0;
	return 1;
}

static int is_wait(uint32_t pos, uint32_t *secs, uint32_t *next)
{
	const char *e;
	if (pos + 6 > keys_len || strncmp(keys + pos, "<WAIT ", 6))
		return 0;
	*secs = strtou_(keys + pos + 6, &e, 10);
	if (*e != '>')
		return 0;
	*next = (uint32_t)(e - keys) + 1;
	return 1;
}

/* passes satisfied gates; returns 1 if a key item is at keys_pos */
static int keys_ready(void)
{
	while (keys_pos < keys_len) {
		char c = keys[keys_pos];
		uint32_t secs, next;
		if (c == '~') {
			if (!waited(1))
				return 0;
			keys_pos++;
			continue;
		}
		if (c == '<' && is_wait(keys_pos, &secs, &next)) {
			if (!waited(secs))
				return 0;
			keys_pos = next;
			continue;
		}
		if (c == '{') {
			const char *end = strchr(keys + keys_pos, '}');
			uint32_t n, i;
			int found = 0;
			if (!end)
				return 0;
			n = (uint32_t)(end - (keys + keys_pos + 1));
			if (fb_on) {
				ocr_poll();
				found = ocr_find(keys + keys_pos + 1, n);
			} else {
				for (i = 0; i + n <= nseen && !found; i++)
					found = !memcmp(seen + i, keys + keys_pos + 1, n);
			}
			if (!found)
				return 0;
			sio_printf("ARC: scripted input: \"%.*s\" seen\n", (int)n, keys + keys_pos + 1);
			nseen = 0;
			keys_pos += n + 2;
			continue;
		}
		return 1;
	}
	return 0;
}

struct keyname {
	const char *name;
	uint8_t scan, ext;
	char arc;
};
static const struct keyname keynames[] = {
	{"ENTER", 0x1c, 0, '\r'}, {"ESC", 0x01, 0, 0x1b}, {"TAB", 0x0f, 0, '\t'}, {"BS", 0x0e, 0, 8},
	{"SPACE", 0x39, 0, ' '}, {"F1", 0x3b, 0, 0}, {"F2", 0x3c, 0, 0}, {"F3", 0x3d, 0, 0},
	{"F4", 0x3e, 0, 0}, {"F5", 0x3f, 0, 0}, {"F6", 0x40, 0, 0}, {"F7", 0x41, 0, 0}, {"F8", 0x42, 0, 0},
	{"F9", 0x43, 0, 0}, {"F10", 0x44, 0, 0}, {"F11", 0x57, 0, 0}, {"F12", 0x58, 0, 0},
	{"UP", 0x48, 1, 0}, {"DOWN", 0x50, 1, 0}, {"LEFT", 0x4b, 1, 0}, {"RIGHT", 0x4d, 1, 0},
	{"PGUP", 0x49, 1, 0}, {"PGDN", 0x51, 1, 0}, {"HOME", 0x47, 1, 0}, {"END", 0x4f, 1, 0},
	{"INS", 0x52, 1, 0}, {"DEL", 0x53, 1, 0}, {"BUGCHECK", 0, 0, 0},
};

/* US layout, ASCII 0x20-0x7e: scan code, 0x80 = with shift */
static const uint8_t ascii_scan[95] = {
	0x39, 0x82, 0xa8, 0x84, 0x85, 0x86, 0x88, 0x28, 0x8a, 0x8b, 0x89, 0x8d, 0x33, 0x0c, 0x34, 0x35,
	0x0b, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0xa7, 0x27, 0xb3, 0x0d, 0xb4, 0xb5,
	0x83, 0x9e, 0xb0, 0xae, 0xa0, 0x92, 0xa1, 0xa2, 0xa3, 0x97, 0xa4, 0xa5, 0xa6, 0xb2, 0xb1, 0x98,
	0x99, 0x90, 0x93, 0x9f, 0x94, 0x96, 0xaf, 0x91, 0xad, 0x95, 0xac, 0x1a, 0x2b, 0x1b, 0x87, 0x8c,
	0x29, 0x1e, 0x30, 0x2e, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32, 0x31, 0x18,
	0x19, 0x10, 0x13, 0x1f, 0x14, 0x16, 0x2f, 0x11, 0x2d, 0x15, 0x2c, 0x9a, 0xab, 0x9b, 0xa9,
};

/* the item at keys_pos: one key; moves keys_pos past it */
static void next_item(struct keyname *k)
{
	char c = keys[keys_pos];
	uint32_t i;
	if (c == '<') {
		const char *e = strchr(keys + keys_pos, '>');
		uint32_t n = e ? (uint32_t)(e - (keys + keys_pos + 1)) : 0;
		for (i = 0; e && i < sizeof(keynames) / sizeof(keynames[0]); i++)
			if (strlen(keynames[i].name) == n && !strncmp(keynames[i].name, keys + keys_pos + 1, n)) {
				*k = keynames[i];
				keys_pos += n + 2;
				return;
			}
	}
	keys_pos++;
	k->name = 0;
	k->ext = 0;
	k->arc = c;
	if (c == '\r' || c == '\n')
		k->scan = 0x1c;
	else if (c == '\t')
		k->scan = 0x0f;
	else if (c == 0x1b)
		k->scan = 0x01;
	else if (c == 8)
		k->scan = 0x0e;
	else if (c >= 0x20 && c <= 0x7e)
		k->scan = ascii_scan[c - 0x20];
	else
		k->scan = 0;
}

static uint8_t scq[8];
static uint32_t scn, scp, kbd_log;

/* USB keyboard (set 1 bytes from the bridge) -> ARC console characters (US layout) */
static const char sc_lo[0x3b] = "\0\x1b" "1234567890-=\b\tqwertyuiop[]\r\0asdfghjkl;'`\0\\zxcvbnm,./\0*\0 ";
static const char sc_hi[0x3b] = "\0\x1b" "!@#$%^&*()_+\b\tQWERTYUIOP{}\r\0ASDFGHJKL:\"~\0|ZXCVBNM<>?\0*\0 ";
static char kq[32];
static uint32_t kqn, kshift, ke0;

static void kq_add(char c)
{
	if (kqn < sizeof(kq))
		kq[kqn++] = c;
}

static void kbd_pump(void)
{
	int b;
	while (kqn + 3 < sizeof(kq) && (b = br_kbd_byte()) >= 0) {
		uint32_t code = (uint32_t)b & 0x7f, brk = (uint32_t)b & 0x80;
		if (b == 0xe0 || b == 0xe1) {
			ke0 = 1;
			continue;
		}
		if (code == 0x2a || code == 0x36) {
			kshift = !brk;
			ke0 = 0;
			continue;
		}
		if (!brk) {
			if (ke0 && (code == 0x48 || code == 0x50 || code == 0x4d || code == 0x4b)) {
				kq_add((char)0x9b);
				kq_add(code == 0x48 ? 'A' : code == 0x50 ? 'B' : code == 0x4d ? 'C' : 'D');
			} else if (code < sizeof(sc_lo) && sc_lo[code]) {
				kq_add(kshift ? sc_hi[code] : sc_lo[code]);
			}
		}
		ke0 = 0;
	}
}

int cons_scancode(void)
{
	struct keyname k;
	uint8_t sc;
	if (fb_on)
		ocr_poll();
	if (scp < scn)
		return scq[scp++];
	if (!keys_ready()) {
		int b = br_kbd_byte(); /* Ctrl + Scroll Lock: bridge.c reply_keys */
		if (b >= 0 && kbd_log < 64) {
			kbd_log++;
			sio_printf("ARC: usb key %02x\n", b);
		}
		return b;
	}
	next_item(&k);
	sc = k.scan & 0x7f;
	scn = scp = 0;
	if (k.name && !strcmp(k.name, "BUGCHECK")) {
		sio_puts("ARC: scripted key <BUGCHECK>: test bug check request to the keyboard driver\n");
		return 0x100;
	}
	if (!sc) {
		sio_printf("ARC: scripted key %02x: no scan code, dropped\n", (uint8_t)k.arc);
		return -1;
	}
	if (k.scan & 0x80)
		scq[scn++] = 0x2a;
	if (k.ext)
		scq[scn++] = 0xe0;
	scq[scn++] = sc;
	if (k.ext)
		scq[scn++] = 0xe0;
	scq[scn++] = sc | 0x80;
	if (k.scan & 0x80)
		scq[scn++] = 0xaa;
	if (k.name)
		sio_printf("ARC: scripted key <%s> (scan %02x%s)\n", k.name, sc, k.ext ? " e0" : "");
	else
		sio_printf("ARC: scripted key '%c' (scan %02x%s)\n", k.arc, sc, k.scan & 0x80 ? " shift" : "");
	return scq[scp++];
}

uint32_t sio_dropped; /* NT mode: characters not sent (TX FIFO full, or SIO off: PS2SIO) */
int sio_nt_on = 1;    /* NT mode: SIO output on (wd.c: PS2SIO, default off on the console) */

/* '\\' goes out as '/' (see README). Under NT (fw_ntmode) a full TX FIFO drops the character:
   the firmware often prints with interrupts off, and no wait may hold them off. */
static void sio_raw(char c)
{
	uint32_t t = 200000;
	if (c == '\\')
		c = '/';
	if (fw_ntmode && !sio_nt_on) {
		sio_dropped++;
		return;
	}
	while ((*(volatile uint32_t *)PTR(SIO_ISR) & 0xf000) == 0x8000 && --t)
		if (fw_ntmode) {
			sio_dropped++;
			return;
		}
	*(volatile uint8_t *)PTR(SIO_TXFIFO) = (uint8_t)c;
}

/* console text goes to SIO as whole lines "CON| text" */
static char eline[160];
static uint32_t elen, mirror_off; /* mirror_off: fw_diag sends its own DIAG| line */

static void echo_flush(void)
{
	uint32_t i;
	while (elen && eline[elen - 1] == ' ')
		elen--;
	if (elen) {
		char l[sizeof(eline) + 8];
		for (i = 0; i < 5; i++)
			sio_raw("CON| "[i]);
		for (i = 0; i < elen; i++)
			sio_raw(eline[i]);
		sio_raw('\n');
		/* the same line for the IOP log and the log file (sent with the next bridge call) */
		memcpy(l, "CON| ", 5);
		for (i = 0; i < elen; i++)
			l[5 + i] = eline[i] == '\r' ? ' ' : eline[i];
		l[5 + elen] = '\n';
		l[6 + elen] = 0;
		if (!mirror_off)
			br_log_async(l);
	}
	elen = 0;
}

static void echo(char c)
{
	seen_add(c);
	if (c == '\n')
		echo_flush();
	else if (elen < sizeof(eline))
		eline[elen++] = c;
}

void sio_putc(char c)
{
	if (elen)
		echo_flush();
	sio_raw(c);
}

void sio_puts(const char *s)
{
	if (elen)
		echo_flush();
	while (*s)
		sio_raw(*s++);
}

void sio_printf(const char *fmt, ...)
{
	char buf[512];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf_(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	sio_puts(buf);
}

void cons_init(void)
{
	struct gscons_env e = {0xb0000000u, 0xa0000000u, fw_bi.fbp, 0, 0, 0, 0, 0, 0};
	video_apply(&e);
	gscons_init(&e);
	gscons_set_echo(echo);
}

void cons_write(const char *s, uint32_t n)
{
	gscons_write(s, n);
}

/* text into the GS area at fbp (not the display; PSMCT32 640 wide, rows from 0), no SIO echo; the
   console state is reused */
void cons_overlay(const char *s, uint32_t n, uint32_t fbp)
{
	const struct gscons_area a = {fbp, 640 / 64, 0, 0, 0}; /* PSMCT32 640 wide, text from row 0 */
	struct gscons_area old;
	gscons_set_area(&a, &old);
	gscons_set_echo(0);
	gscons_write(s, n);
	gscons_set_area(&old, 0);
	gscons_set_echo(echo);
}

void fw_printf(const char *fmt, ...)
{
	char buf[512];
	va_list ap;
	int n;
	va_start(ap, fmt);
	n = vsnprintf_(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	if (n > (int)sizeof(buf) - 1)
		n = sizeof(buf) - 1;
	gscons_write(buf, (uint32_t)n);
}

void fw_diag(const char *fmt, ...)
{
	char buf[512];
	va_list ap;
	int n;
	va_start(ap, fmt);
	n = vsnprintf_(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	if (n > (int)sizeof(buf) - 1)
		n = sizeof(buf) - 1;
	mirror_off = 1;
	gscons_write(buf, (uint32_t)n);
	mirror_off = 0;
	{
		/* SIO and IOP log: one line per call, "DIAG| " prefix, no CR */
		char line[520];
		int i, k = 6;
		memcpy(line, "DIAG| ", 6);
		for (i = 0; i < n && k < (int)sizeof(line) - 2; i++)
			if (buf[i] != '\r' && buf[i] != '\n')
				line[k++] = buf[i];
		line[k++] = '\n';
		line[k] = 0;
		sio_puts(line);
		br_log(line);
	}
}

int cons_script_done(void)
{
	return keys_pos >= keys_len;
}

int cons_avail(void)
{
	if (keys_ready())
		return 1;
	kbd_pump();
	return kqn != 0;
}

/* appends to the scripted input; understands \r \n \e \\ \xHH */
void cons_set_keys(const char *s)
{
	static char buf[4096];
	uint32_t n = keys == buf ? keys_len : 0;
	while (*s && n < sizeof(buf)) {
		char c = *s++;
		if (c == '\\' && *s) {
			c = *s++;
			if (c == 'r')
				c = '\r';
			else if (c == 'n')
				c = '\n';
			else if (c == 'e')
				c = 0x1b;
			else if (c == 'x') {
				c = (char)strtou_(s, &s, 16);
			}
		}
		buf[n++] = c;
	}
	if (keys != buf)
		keys_pos = 0;
	keys = buf;
	keys_len = n;
}

uint32_t cons_read(char *buf, uint32_t n)
{
	uint32_t i = 0;
	kbd_pump();
	while (i < n && kqn) {
		buf[i++] = kq[0];
		memmove(kq, kq + 1, --kqn);
		sio_printf("ARC: usb key char %02x\n", (uint8_t)buf[i - 1]);
	}
	while (i < n && keys_ready()) {
		struct keyname k;
		next_item(&k);
		if (k.ext && (k.scan == 0x48 || k.scan == 0x50)) { /* <UP>, <DOWN> */
			kq_add((char)0x9b);
			kq_add(k.scan == 0x48 ? 'A' : 'B');
			return i + cons_read(buf + i, n - i);
		}
		if (!k.arc) {
			sio_printf("ARC: scripted key <%s>: no console character, dropped\n", k.name);
			continue;
		}
		buf[i++] = k.arc;
		sio_printf("ARC: scripted key %02x\n", (uint8_t)buf[i - 1]);
	}
	return i;
}

void cons_display_status(struct arc_display_status *st)
{
	struct gscons_status s;
	gscons_status(&s);
	st->x = (uint16_t)(s.x + 1);
	st->y = (uint16_t)(s.y + 1);
	st->max_x = GSCONS_COLS;
	st->max_y = GSCONS_ROWS;
	st->fg = s.fg;
	st->bg = s.bg;
	st->high = s.bold;
	st->uline = s.uline;
	st->reverse = s.reverse;
}
