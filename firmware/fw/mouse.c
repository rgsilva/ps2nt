/* Pointing devices for NT (VV_MOUSEREAD): the USB mouse (nthid.irx through the ntbridge mouse RPC server, read by the
 * bridge engine) and the gamepad on port 1 as a mouse (padman.irx DMAs the pad state into
 * PAD_PHYS every frame; mapping table PADMAP from PS2NT.CFG). Both sources are merged. */
#include "fw.h"
#include "sif.h"
#include "../common/ps2nt.h"
#include "../../iop/ntbridge/ntbridge.h"

#define COUNT_MS 294912u

/* padman "old" format, two 64-byte records (frame parity): frame u32 @0, state u8 @4,
   data[32] @8 (data[1] mode id, data[2..3] buttons active low, data[4..7] rx ry lx ly) */
static volatile uint8_t *pad_u;

enum { A_NONE, A_B1, A_B2, A_B3, A_UP, A_DOWN, A_LEFT, A_RIGHT, A_STICK, A_SLOW, A_COUNT };
static const char *const act_names[A_COUNT] = {"none", "button1", "button2", "button3", "move-up",
					       "move-down", "move-left", "move-right", "stick", "slow"};
/* bit n of the 16-bit button word (libpad order), then the two sticks */
#define NB 18
#define B_L2 8
#define B_LSTICK 16
#define B_RSTICK 17
static const char *const btn_names[NB] = {"select", "l3", "r3", "start", "up", "right", "down", "left",
					  "l2", "r2", "l1", "r1", "triangle", "circle", "cross", "square",
					  "lstick", "rstick"};
static uint8_t map[NB];
static const char default_map[] = "cross=button1,circle=button2,square=button3,up=move-up,down=move-down,"
				  "left=move-left,right=move-right,lstick=stick,r1=slow";

static struct {
	int on, analog_tries;
	uint32_t vmin, vmax, ramp_ms;  /* d-pad speed: px/s at the start, px/s at full, ramp time */
	uint32_t t_last, t_held, t_mode, last_frame;
	int32_t fx, fy;                /* fractions, 1/65536 px */
	uint32_t buttons, seen, frames_stuck;
} pad;

static struct {
	int32_t dx, dy, wheel;
	uint32_t buttons, last_buttons, flags;
	int log;
	uint32_t packets, usb_reports;
} ms;

static int name_index(const char *s, uint32_t n, const char *const *names, uint32_t count)
{
	uint32_t i;
	for (i = 0; i < count; i++)
		if (strlen(names[i]) == n && !memcmp(names[i], s, n))
			return (int)i;
	return -1;
}

/* "button=action" pairs separated by ',' or ' ' */
static void parse_map(const char *s)
{
	while (*s) {
		const char *b = s, *eq, *a, *e;
		int bi, ai;
		while (*s && *s != ',' && *s != ' ')
			s++;
		e = s;
		if (*s)
			s++;
		for (eq = b; eq < e && *eq != '='; eq++)
			;
		if (eq >= e)
			continue;
		a = eq + 1;
		bi = name_index(b, (uint32_t)(eq - b), btn_names, NB);
		ai = name_index(a, (uint32_t)(e - a), act_names, A_COUNT);
		if (bi < 0 || ai < 0) {
			sio_printf("ARC: mouse: PADMAP entry not known: %.*s\n", (int)(e - b), b);
			continue;
		}
		if (bi == B_L2 && ai != A_NONE) {
			sio_puts("ARC: mouse: PADMAP: l2 is the ps2link boot key, kept unmapped\n");
			continue;
		}
		map[bi] = (uint8_t)ai;
	}
}

char fw_cfg[2048]; /* PS2NT.CFG text (bridge slot 7), read once by mouse_init */

/* NAME=value from PS2NT.CFG text, copied to out */
int cfg_value(const char *txt, const char *name, char *out, uint32_t max)
{
	uint32_t n = (uint32_t)strlen(name);
	const char *p = txt;
	while (*p) {
		const char *l = p, *e;
		while (*p && *p != '\n')
			p++;
		e = p;
		if (*p)
			p++;
		if ((uint32_t)(e - l) > n && !memcmp(l, name, n) && l[n] == '=') {
			uint32_t k = (uint32_t)(e - l) - n - 1;
			if (k && l[n + k] == '\r')
				k--;
			if (k >= max)
				k = max - 1;
			memcpy(out, l + n + 1, k);
			out[k] = 0;
			return 1;
		}
	}
	return 0;
}

void mouse_init(void)
{
	char *cfg = fw_cfg;
	char v[256];
	uint64_t size = 0;
	const char *e = env_get("PS2MOUSELOG");
	memset(&pad, 0, sizeof(pad));
	memset(&ms, 0, sizeof(ms));
	ms.log = e && e[0] == '1';
	pad.on = 1;
	pad.vmin = 60;
	pad.vmax = 480;
	pad.ramp_ms = 1200;
	memset(map, A_NONE, sizeof(map));
	parse_map(default_map);
	cfg[0] = 0;
	if (br_present() && !br_slot_size(7, &size) && size && size < sizeof(fw_cfg)) {
		uint32_t n = (uint32_t)size;
		if (!br_read(7, 0, cfg, n))
			cfg[n] = 0;
		else
			cfg[0] = 0;
	}
	if (cfg_value(cfg, "PADMOUSE", v, sizeof(v)))
		pad.on = v[0] != '0';
	if (cfg_value(cfg, "PADMAP", v, sizeof(v))) {
		memset(map, A_NONE, sizeof(map));
		parse_map(v);
	}
	if (cfg_value(cfg, "PADSPEED", v, sizeof(v))) {
		const char *p = v;
		pad.vmin = strtou_(p, &p, 10);
		if (*p == ',')
			pad.vmax = strtou_(p + 1, &p, 10);
		if (*p == ',')
			pad.ramp_ms = strtou_(p + 1, &p, 10);
		if (!pad.ramp_ms)
			pad.ramp_ms = 1;
	}
	pad_u = (volatile uint8_t *)PTR(KSEG1(PAD_PHYS)); /* also the launcher's area (bootinfo.h) */
	memset((void *)pad_u, 0, 128);
	if (pad.on && br_pad_open(PAD_PHYS))
		pad.on = 0;
	if (br_mouse_bind() == 0)
		ms.flags |= PS2NT_MF_USB;
	if (pad.on)
		ms.flags |= PS2NT_MF_PAD;
	{
		char line[160];
		uint32_t i, n = 0;
		for (i = 0; i < NB && n < sizeof(line) - 24; i++)
			if (map[i])
				n += (uint32_t)snprintf_(line + n, sizeof(line) - n, "%s%s=%s", n ? "," : "", btn_names[i],
							 act_names[map[i]]);
		line[n] = 0;
		fw_diag("mouse: USB mouse %s, gamepad %s (%s; %u-%u px/s in %u ms)\r\n",
			(ms.flags & PS2NT_MF_USB) ? "driver open (nthid.irx)" : "none",
			pad.on ? "as a mouse" : "off", line, pad.vmin, pad.vmax, pad.ramp_ms);
	}
}

void mouse_usb_report(int32_t dx, int32_t dy, int32_t wheel, uint32_t buttons)
{
	ms.dx += dx;
	ms.dy += dy;
	ms.wheel += wheel;
	ms.buttons = buttons;
	if (dx || dy || wheel)
		ms.usb_reports++;
}

/* newest pad record, or 0 */
static const volatile uint8_t *pad_record(void)
{
	const volatile uint8_t *r0 = pad_u, *r1 = pad_u + 64, *r;
	uint32_t f0 = r0[0] | r0[1] << 8 | r0[2] << 16 | (uint32_t)r0[3] << 24;
	uint32_t f1 = r1[0] | r1[1] << 8 | r1[2] << 16 | (uint32_t)r1[3] << 24;
	uint32_t f;
	r = (int32_t)(f1 - f0) > 0 ? r1 : r0;
	f = r == r1 ? f1 : f0;
	if (!f)
		return 0;
	if (f == pad.last_frame) {
		if (++pad.frames_stuck > 50)
			return 0; /* padman stopped sending: no pad data */
	} else
		pad.frames_stuck = 0;
	pad.last_frame = f;
	/* PAD_STATE_STABLE 6, FINDCTP1 2 (digital pads); data[0] 0 = valid; length @40 = button data ready */
	if ((r[4] != 6 && r[4] != 2) || r[8] != 0 || !(r[40] | r[41]))
		return 0;
	return r;
}

/* button bits of the newest record (1 = down; bit 0 select, bit 3 start), 0 = no pad data */
uint32_t pad_buttons(void)
{
	const volatile uint8_t *r0 = pad_u, *r1 = pad_u + 64, *r;
	uint32_t f0, f1;
	if (!pad.on || !pad_u)
		return 0;
	f0 = r0[0] | r0[1] << 8 | r0[2] << 16 | (uint32_t)r0[3] << 24;
	f1 = r1[0] | r1[1] << 8 | r1[2] << 16 | (uint32_t)r1[3] << 24;
	r = (int32_t)(f1 - f0) > 0 ? r1 : r0;
	if (!(f0 | f1) || (r[4] != 6 && r[4] != 2) || r[8] != 0 || !(r[40] | r[41]))
		return 0;
	return 0xffffu ^ (r[10] | (uint32_t)r[11] << 8);
}

static int32_t stick_speed(uint32_t v, uint32_t vmax)
{
	int32_t d = (int32_t)v - 128, a = d < 0 ? -d : d;
	if (a < 32)
		return 0;
	a = (a - 32) * 1024 / 96; /* 0..1024 */
	if (a > 1024)
		a = 1024;
	a = (int32_t)((uint32_t)a * (uint32_t)a / 1024 * vmax / 1024); /* px/s, quadratic */
	return d < 0 ? -a : a;
}

/* pad motion since the last call (px) and its buttons */
static void pad_step(int32_t *dx, int32_t *dy, uint32_t *btn)
{
	const volatile uint8_t *r;
	uint32_t now = read_count(), dt = now - pad.t_last, word, i, act[A_COUNT];
	int32_t vx = 0, vy = 0;
	pad.t_last = now;
	*dx = *dy = 0;
	*btn = 0;
	if (!pad.on || !(r = pad_record()))
		return;
	if (!pad.seen) {
		pad.seen = 1;
		sio_printf("ARC: mouse: gamepad data, mode %02x\n", r[9]);
	}
	if (r[9] == 0x41 && pad.analog_tries < 5 && now - pad.t_mode > 2000u * COUNT_MS) {
		pad.t_mode = now;
		pad.analog_tries++;
		br_pad_request(NTB_PAD_ANALOG);
	}
	if (dt > 100 * COUNT_MS)
		dt = 100 * COUNT_MS;
	word = 0xffffu ^ (r[10] | (uint32_t)r[11] << 8);
	memset(act, 0, sizeof(act));
	for (i = 0; i < 16; i++)
		if (word & (1u << i))
			act[map[i]] = 1;
	*btn = (act[A_B1] ? PS2NT_MB_LEFT : 0) | (act[A_B2] ? PS2NT_MB_RIGHT : 0) | (act[A_B3] ? PS2NT_MB_MIDDLE : 0);
	if (act[A_UP] || act[A_DOWN] || act[A_LEFT] || act[A_RIGHT]) {
		uint32_t held = pad.t_held / COUNT_MS, v;
		v = held >= pad.ramp_ms ? pad.vmax : pad.vmin + (pad.vmax - pad.vmin) * held / pad.ramp_ms;
		vx = act[A_RIGHT] ? (int32_t)v : act[A_LEFT] ? -(int32_t)v : 0;
		vy = act[A_DOWN] ? (int32_t)v : act[A_UP] ? -(int32_t)v : 0;
		pad.t_held += dt;
	} else
		pad.t_held = 0;
	if (r[9] == 0x73 || r[9] == 0x79) {
		if (map[B_LSTICK] == A_STICK) {
			vx += stick_speed(r[14], pad.vmax);
			vy += stick_speed(r[15], pad.vmax);
		}
		if (map[B_RSTICK] == A_STICK) {
			vx += stick_speed(r[12], pad.vmax);
			vy += stick_speed(r[13], pad.vmax);
		}
	}
	if (act[A_SLOW]) {
		vx /= 4;
		vy /= 4;
	}
	/* px = v * dt / Count rate, in 1/65536 px */
	pad.fx += (int32_t)(((int64_t)vx * dt << 16) / (int64_t)(COUNT_MS * 1000u));
	pad.fy += (int32_t)(((int64_t)vy * dt << 16) / (int64_t)(COUNT_MS * 1000u));
	*dx = pad.fx / 65536;
	*dy = pad.fy / 65536;
	pad.fx -= *dx * 65536;
	pad.fy -= *dy * 65536;
	pad.buttons = *btn;
}

/* with_wheel: the caller's struct has the wheel field (VV_MOUSEREADW); else the wheel is dropped */
int mouse_read(struct ps2nt_mouse *m, int with_wheel)
{
	int32_t pdx, pdy, dx, dy, w;
	uint32_t pbtn, b;
	br_mouse_service();
	br_inp_read();
	pad_step(&pdx, &pdy, &pbtn);
	dx = ms.dx + pdx;
	dy = ms.dy + pdy;
	w = with_wheel ? ms.wheel : 0;
	ms.dx = ms.dy = ms.wheel = 0;
	b = ms.buttons | pbtn;
	m->flags = ms.flags;
	if (with_wheel)
		m->wheel = w;
	if (!dx && !dy && !w && b == ms.last_buttons) {
		m->dx = m->dy = 0;
		m->buttons = b;
		return 0;
	}
	ms.last_buttons = b;
	m->dx = dx;
	m->dy = dy;
	m->buttons = b;
	ms.packets++;
	if (ms.log)
		sio_printf("MOU| %d %d %x %d\n", dx, dy, b, w);
	return 1;
}

void mouse_stats(void)
{
	sio_printf("ARC: mouse: %u packets to NT, %u USB reports with motion, pad %s\n", ms.packets, ms.usb_reports,
		   pad.seen ? "seen" : "not seen");
}
