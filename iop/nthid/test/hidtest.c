/* Host unit test of hid.c: descriptor walk, report descriptor parser, report decoder, key engine.
 *   make -C iop/nthid test        (VERBOSE=1: also the decoded descriptors) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../hid.h"
#include "fixtures.h"

static int fails, checks, verbose;

#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
	printf(__VA_ARGS__); printf("\n"); } } while (0)

static void pr(void *ctx, const char *l)
{
	if (verbose)
		printf("%s%s\n", (const char *)ctx, l);
}

static const struct fixture *fx(const char *key)
{
	unsigned int i;
	for (i = 0; i < sizeof(fixtures) / sizeof(fixtures[0]); i++)
		if (!strcmp(fixtures[i].key, key))
			return &fixtures[i];
	printf("no fixture %s\n", key);
	exit(2);
}

static void layout(const char *key, int i, struct hid_layout *L)
{
	const struct fixture *f = fx(key);
	int r = hid_parse(f->rd[i], f->rdlen[i], L, verbose ? pr : 0, "    rdesc: ");
	CHECK(r == 0 && !L->truncated, "%s rd%d parse %d errors %d truncated %d", key, i, r, L->errors, L->truncated);
	if (verbose)
		hid_dump_layout(L, pr, "    ");
}

static const struct hid_field *field(const struct hid_layout *L, int rid, int kind)
{
	int i;
	for (i = 0; i < L->nfields; i++)
		if (L->f[i].rid == rid && L->f[i].kind == kind)
			return &L->f[i];
	return 0;
}

static int key(const struct hid_event *e, unsigned int u)
{
	return e->keys[u >> 3] >> (u & 7) & 1;
}

/* every fixture: walk + parse, interfaces as written in the fixture */
static void test_walk_all(void)
{
	unsigned int i;
	for (i = 0; i < sizeof(fixtures) / sizeof(fixtures[0]); i++) {
		const struct fixture *f = &fixtures[i];
		struct hid_cfginfo ci;
		int n = hid_walk_config(f->cfg, f->cfglen, &ci), k;
		if (verbose) {
			printf("== %s: %s\n", f->key, f->name);
			hid_dump_device(f->dev, pr, "  ");
			hid_dump_config(f->cfg, f->cfglen, pr, "  ");
		}
		CHECK(n == f->nrd, "%s: %d HID interfaces, want %d", f->key, n, f->nrd);
		CHECK(ci.total == f->cfglen, "%s: total %u", f->key, ci.total);
		for (k = 0; k < n && k < f->nrd; k++) {
			struct hid_layout L;
			CHECK(ci.ifs[k].ifnum == k, "%s: if %d number %u", f->key, k, ci.ifs[k].ifnum);
			CHECK(ci.ifs[k].has_hid && ci.ifs[k].rdesc_len == f->rdlen[k], "%s: if %d rdesc_len %u want %d", f->key, k,
			      ci.ifs[k].rdesc_len, f->rdlen[k]);
			CHECK(ci.ifs[k].ep_off > 0 && (ci.ifs[k].ep_addr & 0x80) && ci.ifs[k].ep_mps > 0,
			      "%s: if %d endpoint off %d addr %02x", f->key, k, ci.ifs[k].ep_off, ci.ifs[k].ep_addr);
			CHECK(f->cfg[ci.ifs[k].ep_off + 1] == 5, "%s: if %d ep_off does not point at an endpoint", f->key, k);
			layout(f->key, k, &L);
		}
	}
}

static void test_walk_odd(void)
{
	struct hid_cfginfo ci;
	/* hub + mass storage only: no HID */
	static const unsigned char ms[] = {9, 2, 32, 0, 1, 1, 0, 0x80, 50, 9, 4, 0, 0, 2, 8, 6, 0x50, 0,
					   7, 5, 0x81, 2, 64, 0, 0, 7, 5, 0x02, 2, 64, 0, 0};
	/* alt setting 1 is skipped; endpoint before the HID descriptor; bad length stops the walk */
	static const unsigned char alt[] = {9, 2, 50, 0, 1, 1, 0, 0x80, 50,
					    9, 4, 0, 0, 1, 3, 1, 1, 0,
					    7, 5, 0x81, 3, 8, 0, 10,
					    9, 0x21, 0x11, 1, 0, 1, 0x22, 63, 0,
					    9, 4, 0, 1, 1, 3, 0, 0, 0,
					    7, 5, 0x82, 3, 8, 0, 10, 0};
	CHECK(hid_walk_config(ms, sizeof(ms), &ci) == 0 && ci.nif == 1, "mass storage: HID %d", ci.nhid);
	CHECK(hid_walk_config(alt, sizeof(alt), &ci) == 1, "alt: %d", ci.nhid);
	CHECK(ci.ifs[0].ep_addr == 0x81 && ci.ifs[0].rdesc_len == 63, "alt: ep %02x len %u", ci.ifs[0].ep_addr,
	      ci.ifs[0].rdesc_len);
	CHECK(hid_walk_config(alt, 5, &ci) < 0, "short config accepted");
}

static void test_unifying(void)
{
	struct hid_layout L;
	struct hid_event e;
	const struct hid_field *f;
	static const unsigned char rep_mouse[8] = {0x02, 0x01, 0x00, 0x05, 0xd0, 0xff, 0xff, 0x00};
	static const unsigned char rep_cons[5] = {0x03, 0xe9, 0x00, 0x00, 0x00};
	static const unsigned char rep_sys[2] = {0x04, 0x01};
	static const unsigned char boot_mouse[4] = {0x02, 0x05, 0xfd, 0x01};
	static const unsigned char boot_kbd[8] = {0x02, 0x00, 0x04, 0x00, 0, 0, 0, 0};

	layout("unifying", 1, &L);
	CHECK(L.uses_ids && (L.has & HL_MOUSE) && (L.has & HL_CONS) && (L.has & HL_SYS), "uni if1 has %x", L.has);
	CHECK(hid_input_bytes(&L, 2) == 8 && hid_input_bytes(&L, 3) == 5 && hid_input_bytes(&L, 4) == 2,
	      "uni report sizes %d %d %d", hid_input_bytes(&L, 2), hid_input_bytes(&L, 3), hid_input_bytes(&L, 4));
	f = field(&L, 2, HF_X);
	CHECK(f && f->bitoff == 16 && f->size == 12 && (f->flags & HFF_REL) && (f->flags & HFF_SIGNED), "uni X");
	f = field(&L, 2, HF_BUTTONS);
	CHECK(f && f->count == 16 && f->umin == 1 && f->umax == 16, "uni buttons");
	f = field(&L, 4, HF_SYSARR);
	CHECK(f && (f->flags & HFF_LIST) && f->nlist == 3 && L.ulist[f->list] == 0x82, "uni system list");
	CHECK(!field(&L, 8, HF_KEYARR) && !field(&L, 8, HF_CONSARR), "vendor report 8 kept as a field");

	CHECK(hid_decode_report(&L, rep_mouse, 8, &e) == 0 && e.mouse && e.btn_valid, "uni mouse decode");
	CHECK(e.dx == 5 && e.dy == -3 && e.wheel == -1 && e.buttons == 1 && e.rid == 2, "uni mouse %d %d %d %x", e.dx, e.dy,
	      e.wheel, e.buttons);
	CHECK(hid_decode_report(&L, rep_cons, 5, &e) == 0 && e.dom == HD_CONS && key(&e, 0xe9) && !e.mouse, "uni vol+");
	CHECK(hid_decode_report(&L, rep_sys, 2, &e) == 0 && e.dom == HD_SYS && key(&e, 0xfb), "uni sleep");
	CHECK(hid_decode_report(&L, (const unsigned char *)"\x09\x00", 2, &e) < 0, "unknown report id accepted");

	CHECK(hid_looks_like_report(&L, 2, rep_mouse, 8), "uni: report-ID mouse report not detected");
	CHECK(!hid_looks_like_report(&L, 2, boot_mouse, 4), "uni: boot mouse report taken as report protocol");
	CHECK(!hid_looks_like_report(&L, 2, rep_sys, 2), "uni: 2-byte report must not switch");
	CHECK(hid_report_fits(&L, rep_mouse, 8) && hid_report_fits(&L, rep_cons, 5) && !hid_report_fits(&L, boot_mouse, 4),
	      "uni: report_fits");
	CHECK(hid_decode_boot(2, boot_mouse, 4, &e) == 0 && e.dx == 5 && e.dy == -3 && e.wheel == 1 && e.buttons == 2,
	      "boot mouse");
	CHECK(hid_decode_boot(2, boot_mouse, 3, &e) == 0 && e.wheel == 0, "boot mouse 3 bytes");

	layout("unifying", 0, &L);
	CHECK(!L.uses_ids && (L.has & HL_KBD) && (L.has & HL_LED), "uni kbd has %x", L.has);
	f = hid_led_field(&L);
	CHECK(f && f->umin == 1 && f->umax == 5 && f->bitoff == 0 && hid_output_bytes(&L, 0) == 1, "uni leds");
	CHECK(hid_decode_report(&L, boot_kbd, 8, &e) == 0 && key(&e, 0xe1) && key(&e, 0x04) && e.dom == HD_KBD,
	      "uni kbd report");
	CHECK(hid_decode_boot(1, boot_kbd, 8, &e) == 0 && key(&e, 0xe1) && key(&e, 0x04), "boot kbd");
	CHECK(!hid_looks_like_report(&L, 1, boot_kbd, 8), "kbd without IDs taken as report protocol");

	layout("unifying", 2, &L);
	CHECK((L.has & HL_VENDOR) && !(L.has & (HL_KBD | HL_MOUSE)), "uni hid++ has %x", L.has);
	CHECK(hid_decode_report(&L, (const unsigned char *)"\x10\x01\x02\x03\x04\x05\x06", 7, &e) == 0 && !e.dom && !e.mouse,
	      "hid++ report gives events");
}

/* the user's case: Logitech receiver interface 1 (boot mouse) in mode auto */
static void test_receiver_flow(void)
{
	struct hid_layout L, K;
	struct hid_event e;
	int mode = HID_MODE_BOOT, sw = 0;
	static const unsigned char boot4[4] = {0x00, 0x05, 0xfd, 0x00};
	static const unsigned char rep2[8] = {0x02, 0x02, 0x00, 0xfe, 0x0f, 0x00, 0x00, 0x00};
	static const unsigned char rep3[5] = {0x03, 0xea, 0x00, 0x00, 0x00};
	static const unsigned char kbd[8] = {0x01, 0x00, 0x06, 0x00, 0, 0, 0, 0};
	layout("unifying", 1, &L);
	CHECK(hid_decode(&L, 1, 2, 1, &mode, &sw, boot4, 4, &e) == 0 && mode == HID_MODE_BOOT && !sw && e.dx == 5 &&
	      e.dy == -3, "flow 1: boot report");
	CHECK(hid_decode(&L, 1, 2, 1, &mode, &sw, rep2, 8, &e) == 0 && mode == HID_MODE_REPORT && sw && e.dx == -2 &&
	      e.dy == 0 && e.buttons == 2, "flow 2: report-ID report switches: mode %d dx %d dy %d b %x", mode, e.dx, e.dy,
	      e.buttons);
	CHECK(hid_decode(&L, 1, 2, 1, &mode, &sw, boot4, 4, &e) == 0 && e.dx == 5 && e.dy == -3 && e.mouse,
	      "flow 3: boot report after the switch");
	CHECK(hid_decode(&L, 1, 2, 1, &mode, &sw, rep3, 5, &e) == 0 && e.dom == HD_CONS && key(&e, 0xea) && !e.mouse,
	      "flow 4: consumer report");
	mode = HID_MODE_BOOT;
	sw = 0;
	CHECK(hid_decode(&L, 1, 2, 0, &mode, &sw, rep2, 8, &e) == 0 && mode == HID_MODE_BOOT && !sw,
	      "mode boot: no switch");
	mode = HID_MODE_BOOT;
	sw = 0;
	CHECK(hid_decode(&L, 0, 2, 1, &mode, &sw, rep2, 8, &e) == 0 && mode == HID_MODE_BOOT, "no layout: no switch");
	mode = HID_MODE_NONE;
	CHECK(hid_decode(&L, 1, 0, 1, &mode, &sw, rep2, 8, &e) < 0, "mode none decodes");
	layout("unifying", 0, &K);
	mode = HID_MODE_BOOT;
	sw = 0;
	CHECK(hid_decode(&K, 1, 1, 1, &mode, &sw, kbd, 8, &e) == 0 && mode == HID_MODE_BOOT && key(&e, 0xe0) &&
	      key(&e, 0x06), "receiver keyboard stays boot");
}

static void test_bolt_nano(void)
{
	struct hid_layout L;
	struct hid_event e;
	static const unsigned char m[9] = {0x02, 0x04, 0x00, 0x00, 0x01, 0x10, 0xff, 0x00, 0x00};
	layout("bolt", 1, &L);
	CHECK(hid_input_bytes(&L, 2) == 9, "bolt mouse %d bytes", hid_input_bytes(&L, 2));
	CHECK(hid_decode_report(&L, m, 9, &e) == 0 && e.dx == 256 && e.dy == -240 && e.buttons == 4, "bolt %d %d %x", e.dx,
	      e.dy, e.buttons);
	layout("nano", 1, &L);
	CHECK(hid_input_bytes(&L, 0x10) == 7 && hid_input_bytes(&L, 0x11) == 20, "nano hid++ sizes");
	CHECK(hid_input_bytes(&L, 2) == 8, "nano mouse");
}

static void test_others(void)
{
	struct hid_layout L;
	struct hid_event e;
	static const unsigned char cons[3] = {0x01, 0xe2, 0x00};
	static const unsigned char sys[2] = {0x03, 0x02};
	unsigned char nk[17];
	static const unsigned char gm[7] = {0x01, 0x18, 0xfe, 0xff, 0x02, 0x00, 0x01};
	static const unsigned char pm[4] = {0x01, 0x7f, 0x81, 0xff};

	layout("mskbd", 1, &L);
	CHECK(hid_decode_report(&L, cons, 3, &e) == 0 && e.dom == HD_CONS && key(&e, 0xe8), "ms mute");
	CHECK(hid_decode_report(&L, sys, 2, &e) == 0 && e.dom == HD_SYS && key(&e, 0xfb), "ms sleep");

	layout("nkro", 1, &L);
	memset(nk, 0, sizeof(nk));
	nk[0] = 1;
	nk[1] = 0x02;              /* LShift */
	nk[2] = 1u << 4;           /* usage 4 (A) */
	nk[2 + 0x4f / 8] |= (unsigned char)(1u << (0x4f % 8)); /* Right */
	CHECK(hid_input_bytes(&L, 1) == 17, "nkro %d bytes", hid_input_bytes(&L, 1));
	CHECK(hid_decode_report(&L, nk, 17, &e) == 0 && key(&e, 0xe1) && key(&e, 4) && key(&e, 0x4f) && !key(&e, 5),
	      "nkro bitmap");

	layout("gamemouse", 0, &L);
	CHECK(hid_decode_report(&L, gm, 7, &e) == 0 && e.buttons == 0x18 && e.dx == -2 && e.dy == 2 && e.wheel == 1,
	      "game mouse %x %d %d %d", e.buttons, e.dx, e.dy, e.wheel);
	CHECK(hid_looks_like_report(&L, 2, gm, 7), "game mouse report-ID detection");

	layout("plainmouse", 0, &L);
	CHECK(hid_decode_report(&L, pm, 4, &e) == 0 && e.buttons == 1 && e.dx == 127 && e.dy == -127 && e.wheel == -1,
	      "plain mouse");
	layout("pcsx2mouse", 0, &L);
	CHECK(hid_decode_report(&L, pm, 4, &e) == 0 && e.dx == 127 && e.wheel == -1, "pcsx2 mouse");
	layout("pcsx2kbd", 0, &L);
	CHECK(hid_led_field(&L) && hid_output_bytes(&L, 0) == 1, "pcsx2 kbd leds");
	layout("plainkbd", 0, &L);
	{
		static const unsigned char r[8] = {0, 0, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01};
		CHECK(hid_decode_report(&L, r, 8, &e) == 0 && e.rollover, "rollover");
	}
}

/* ---- key engine ---- */

static struct hid_keys K;

static int drain(unsigned char *b)
{
	return hk_read(&K, b, 64);
}

static int expect(const char *what, const unsigned char *want, int n)
{
	unsigned char b[64];
	int m = drain(b), i, ok = m == n && (!n || !memcmp(b, want, (size_t)n));
	checks++;
	if (!ok) {
		fails++;
		printf("FAIL %s: got", what);
		for (i = 0; i < m; i++)
			printf(" %02x", b[i]);
		printf(", want");
		for (i = 0; i < n; i++)
			printf(" %02x", want[i]);
		printf("\n");
	}
	return ok;
}
#define EXPECT(what, ...) do { static const unsigned char w_[] = {__VA_ARGS__}; expect(what, w_, sizeof(w_)); } while (0)
#define EXPECT_NONE(what) expect(what, 0, 0)

static void boot(unsigned char *cur, unsigned int t, unsigned char mods, unsigned char k1, unsigned char k2)
{
	unsigned char r[8] = {mods, 0, k1, k2, 0, 0, 0, 0};
	struct hid_event e;
	hid_decode_boot(1, r, 8, &e);
	hk_update(&K, cur, &e, t * 1000u);
}

static void test_keys(void)
{
	unsigned char a[32], b[32];
	struct hid_event e;
	memset(a, 0, 32);
	memset(b, 0, 32);
	hk_init(&K, 500, 50);

	boot(a, 0, 0, 0x04, 0);
	EXPECT("A make", 0x1e);
	boot(a, 10, 0, 0, 0);
	EXPECT("A break", 0x9e);

	boot(a, 20, 0x02, 0x04, 0);
	EXPECT("Shift+A", 0x2a, 0x1e);
	boot(a, 30, 0, 0, 0);
	EXPECT("Shift+A release", 0x9e, 0xaa);

	boot(a, 40, 0x10, 0x4f, 0);
	EXPECT("RCtrl+Right", 0xe0, 0x1d, 0xe0, 0x4d);
	boot(a, 50, 0, 0, 0);
	EXPECT("RCtrl+Right release", 0xe0, 0xcd, 0xe0, 0x9d);

	boot(a, 60, 0, 0x48, 0);
	EXPECT("Pause", 0xe1, 0x1d, 0x45, 0xe1, 0x9d, 0xc5);
	boot(a, 70, 0, 0, 0);
	EXPECT_NONE("Pause release");

	boot(a, 80, 0, 0x46, 0x87);
	EXPECT("PrintScreen + ABNT2 /?", 0xe0, 0x37, 0x73);
	boot(a, 90, 0, 0, 0);
	EXPECT("PrintScreen + /? release", 0xe0, 0xb7, 0xf3);

	boot(a, 100, 0, 0x52, 0x58);
	EXPECT("Up + KPEnter", 0xe0, 0x48, 0xe0, 0x1c);
	boot(a, 110, 0, 0, 0);
	EXPECT("Up + KPEnter release", 0xe0, 0xc8, 0xe0, 0x9c);

	/* typematic: last key pressed repeats after 500 ms, every 50 ms */
	boot(a, 1000, 0, 0x04, 0);
	EXPECT("A make (typematic)", 0x1e);
	hk_tick(&K, 1499000);
	EXPECT_NONE("no repeat before 500 ms");
	hk_tick(&K, 1500000);
	EXPECT("repeat 1", 0x1e);
	hk_tick(&K, 1549000);
	EXPECT_NONE("no repeat before 50 ms");
	hk_tick(&K, 1550000);
	EXPECT("repeat 2", 0x1e);
	boot(a, 1560, 0, 0x04, 0x05);
	EXPECT("B make while A held", 0x30);
	hk_tick(&K, 1600000);
	EXPECT_NONE("B: delay again");
	hk_tick(&K, 2060000);
	EXPECT("B repeats", 0x30);
	boot(a, 2070, 0, 0x04, 0);
	EXPECT("B release", 0xb0);
	hk_tick(&K, 3000000);
	EXPECT_NONE("A does not repeat after B was released");
	hk_tick(&K, 9000000); /* long gap: one repeat, no burst */
	EXPECT_NONE("still none");
	boot(a, 3100, 0, 0, 0);
	EXPECT("A release", 0x9e);
	hk_tick(&K, 4000000);
	EXPECT_NONE("no repeat after release");

	/* two keyboards: one make, one break */
	boot(a, 5000, 0, 0x04, 0);
	boot(b, 5001, 0, 0x04, 0);
	EXPECT("A on two keyboards", 0x1e);
	boot(a, 5002, 0, 0, 0);
	EXPECT_NONE("first keyboard releases A");
	boot(b, 5003, 0, 0, 0);
	EXPECT("second keyboard releases A", 0x9e);

	/* rollover keeps the old state */
	boot(a, 6000, 0, 0x04, 0);
	EXPECT("A again", 0x1e);
	{
		unsigned char r[8] = {0, 0, 1, 1, 1, 1, 1, 1};
		hid_decode_boot(1, r, 8, &e);
		hk_update(&K, a, &e, 6010000);
		EXPECT_NONE("rollover report");
	}
	/* a consumer report does not release keyboard keys */
	memset(&e, 0, sizeof(e));
	e.dom = HD_CONS;
	e.keys[0xe9 >> 3] |= 1u << (0xe9 & 7);
	hk_update(&K, a, &e, 6020000);
	EXPECT("Vol+ make with A held", 0xe0, 0x30);
	e.keys[0xe9 >> 3] = 0;
	hk_update(&K, a, &e, 6030000);
	EXPECT("Vol+ break", 0xe0, 0xb0);
	hk_release_all(&K, a);
	EXPECT("detach releases A", 0x9e);

	/* no typematic when the delay is 0 */
	hk_init(&K, 0, 50);
	memset(a, 0, 32);
	boot(a, 0, 0, 0x04, 0);
	EXPECT("A (no typematic)", 0x1e);
	hk_tick(&K, 2000000);
	EXPECT_NONE("no typematic");

	/* queue overflow counts lost bytes */
	hk_init(&K, 500, 50);
	memset(a, 0, 32);
	{
		int i;
		for (i = 0; i < 400; i++) {
			boot(a, (unsigned int)i * 2, 0, 0x04, 0);
			boot(a, (unsigned int)i * 2 + 1, 0, 0, 0);
		}
		CHECK(hk_pending(&K) == HK_QUEUE - 1 && K.lost == 800 - (HK_QUEUE - 1), "queue: pending %d lost %u",
		      hk_pending(&K), K.lost);
	}
}

static void test_fmt(void)
{
	char b[64];
	hfmt(b, sizeof(b), "%02x|%4d|%-4s|%s|%d|%04X|%u", 5, -12, "ab", "cd", -7, 0xbeef, 42u);
	CHECK(!strcmp(b, "05| -12|ab  |cd|-7|BEEF|42"), "hfmt: %s", b);
	hfmt(b, 6, "%s", "123456789");
	CHECK(!strcmp(b, "12345"), "hfmt bound: %s", b);
}

int main(int argc, char **argv)
{
	verbose = argc > 1 && !strcmp(argv[1], "-v");
	test_fmt();
	test_walk_all();
	test_walk_odd();
	test_unifying();
	test_receiver_flow();
	test_bolt_nano();
	test_others();
	test_keys();
	printf("hidtest: %d checks, %d failed\n", checks, fails);
	return fails ? 1 : 0;
}
