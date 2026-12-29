/* USB HID parsing for nthid. See hid.h. */
#include <stdarg.h>
#ifdef _IOP
#include <sysclib.h>
#else
#include <string.h>
#endif
#include "hid.h"

/* ---- text ---- */

int hvfmt(char *b, int max, const char *f, va_list ap)
{
	int n = 0;
	if (max <= 0)
		return 0;
#define PUT(c) do { if (n < max - 1) b[n++] = (char)(c); } while (0)
	for (; *f; f++) {
		char tmp[12];
		const char *s;
		int zero = 0, width = 0, left = 0, len = 0, i, neg = 0;
		unsigned int v, base = 10;
		if (*f != '%') {
			PUT(*f);
			continue;
		}
		f++;
		if (*f == '-') {
			left = 1;
			f++;
		}
		if (*f == '0') {
			zero = 1;
			f++;
		}
		while (*f >= '0' && *f <= '9')
			width = width * 10 + *f++ - '0';
		while (*f == 'l')
			f++;
		switch (*f) {
		case 'd': {
			int x = va_arg(ap, int);
			neg = x < 0;
			v = neg ? 0u - (unsigned int)x : (unsigned int)x;
			goto num;
		}
		case 'x':
		case 'X':
			base = 16;
			/* fall through */
		case 'u':
			v = va_arg(ap, unsigned int);
		num:
			do {
				unsigned int dgt = v % base;
				tmp[len++] = (char)(dgt < 10 ? '0' + dgt : (*f == 'X' ? 'A' : 'a') + dgt - 10);
				v /= base;
			} while (v);
			i = len + neg;
			if (neg && zero)
				PUT('-');
			if (!left)
				for (; i < width; i++)
					PUT(zero ? '0' : ' ');
			if (neg && !zero)
				PUT('-');
			while (len)
				PUT(tmp[--len]);
			if (left)
				for (; i < width; i++)
					PUT(' ');
			break;
		case 's':
			s = va_arg(ap, const char *);
			if (!s)
				s = "(null)";
			for (len = 0; s[len]; len++)
				;
			if (!left)
				for (i = len; i < width; i++)
					PUT(' ');
			for (i = 0; i < len; i++)
				PUT(s[i]);
			if (left)
				for (i = len; i < width; i++)
					PUT(' ');
			break;
		case 'c':
			PUT(va_arg(ap, int));
			break;
		case 0:
			f--;
			break;
		default:
			PUT(*f);
			break;
		}
	}
#undef PUT
	b[n] = 0;
	return n;
}

int hfmt(char *buf, int max, const char *fmt, ...)
{
	va_list ap;
	int n;
	va_start(ap, fmt);
	n = hvfmt(buf, max, fmt, ap);
	va_end(ap);
	return n;
}

int hid_hex(char *buf, int max, const unsigned char *d, int n)
{
	static const char hx[] = "0123456789abcdef";
	int i, o = 0;
	if (max <= 0)
		return 0;
	for (i = 0; i < n && o + 3 < max; i++) {
		if (i)
			buf[o++] = ' ';
		buf[o++] = hx[d[i] >> 4];
		buf[o++] = hx[d[i] & 15];
	}
	buf[o] = 0;
	return o;
}

static unsigned int le16(const unsigned char *p)
{
	return p[0] | (unsigned int)p[1] << 8;
}

/* ---- configuration descriptor ---- */

int hid_walk_config(const unsigned char *c, int len, struct hid_cfginfo *o)
{
	struct hid_ifinfo *cur = 0;
	int p, total;
	memset(o, 0, sizeof(*o));
	if (!c || len < 9 || c[0] < 9 || c[1] != 2)
		return -1;
	total = (int)le16(c + 2);
	if (total > len)
		total = len;
	o->total = (unsigned short)total;
	o->cfgval = c[5];
	for (p = c[0]; p + 2 <= total; p += c[p]) {
		const unsigned char *x = c + p;
		int bl = x[0];
		if (bl < 2 || p + bl > total)
			break;
		switch (x[1]) {
		case 4:
			cur = 0;
			if (bl < 9 || x[3] != 0)
				break;
			o->nif++;
			if (x[5] != 3)
				break;
			if (o->nhid >= HID_MAXIF) {
				o->skipped++;
				break;
			}
			cur = &o->ifs[o->nhid++];
			memset(cur, 0, sizeof(*cur));
			cur->ifnum = x[2];
			cur->nep = x[4];
			cur->cls = x[5];
			cur->sub = x[6];
			cur->proto = x[7];
			cur->ep_off = -1;
			cur->out_off = -1;
			break;
		case 0x21:
			if (!cur || bl < 6)
				break;
			{
				int i, nd = x[5];
				cur->has_hid = 1;
				cur->bcd_hid = (unsigned short)le16(x + 2);
				cur->country = x[4];
				for (i = 0; i < nd && 6 + 3 * i + 2 < bl; i++)
					if (x[6 + 3 * i] == 0x22 && !cur->rdesc_len)
						cur->rdesc_len = (unsigned short)le16(x + 7 + 3 * i);
			}
			break;
		case 5:
			if (!cur || bl < 7 || (x[3] & 3) != 3)
				break;
			if ((x[2] & 0x80) && cur->ep_off < 0) {
				cur->ep_off = p;
				cur->ep_addr = x[2];
				cur->ep_attr = x[3];
				cur->ep_mps = (unsigned short)(le16(x + 4) & 0x7ff);
				cur->ep_interval = x[6];
			} else if (!(x[2] & 0x80) && cur->out_off < 0)
				cur->out_off = p;
			break;
		default:
			break;
		}
	}
	return o->nhid;
}

/* ---- names ---- */

static const char *page_name(unsigned int pg)
{
	switch (pg) {
	case 0x01: return "Generic Desktop";
	case 0x02: return "Simulation";
	case 0x06: return "Generic Device";
	case 0x07: return "Keyboard/Keypad";
	case 0x08: return "LED";
	case 0x09: return "Button";
	case 0x0c: return "Consumer";
	case 0x0d: return "Digitizer";
	case 0x0f: return "PID";
	case 0x84: return "Power Device";
	}
	return pg >= 0xff00 ? "Vendor" : "?";
}

static const char *gd_name(unsigned int u)
{
	switch (u) {
	case 0x01: return "Pointer";
	case 0x02: return "Mouse";
	case 0x04: return "Joystick";
	case 0x05: return "Gamepad";
	case 0x06: return "Keyboard";
	case 0x07: return "Keypad";
	case 0x30: return "X";
	case 0x31: return "Y";
	case 0x32: return "Z";
	case 0x38: return "Wheel";
	case 0x80: return "System Control";
	case 0x81: return "System Power Down";
	case 0x82: return "System Sleep";
	case 0x83: return "System Wake Up";
	}
	return 0;
}

static const char *cons_name(unsigned int u)
{
	switch (u) {
	case 0x001: return "Consumer Control";
	case 0x0b5: return "Scan Next Track";
	case 0x0b6: return "Scan Previous Track";
	case 0x0b7: return "Stop";
	case 0x0cd: return "Play/Pause";
	case 0x0e2: return "Mute";
	case 0x0e9: return "Volume Increment";
	case 0x0ea: return "Volume Decrement";
	case 0x183: return "AL Consumer Control Configuration";
	case 0x18a: return "AL Email Reader";
	case 0x192: return "AL Calculator";
	case 0x194: return "AL Local Machine Browser";
	case 0x221: return "AC Search";
	case 0x223: return "AC Home";
	case 0x224: return "AC Back";
	case 0x225: return "AC Forward";
	case 0x226: return "AC Stop";
	case 0x227: return "AC Refresh";
	case 0x22a: return "AC Bookmarks";
	case 0x238: return "AC Pan";
	}
	return 0;
}

const char *hid_kind_name(int kind)
{
	static const char *const n[HF_COUNT] = {"none", "X", "Y", "wheel", "pan", "buttons", "keys(bitmap)",
						 "keys(array)", "consumer(bitmap)", "consumer(array)",
						 "system(bitmap)", "system(array)", "LEDs"};
	return kind >= 0 && kind < HF_COUNT ? n[kind] : "?";
}

/* ---- report descriptor parser ---- */

#define MAXUSE 16
#define MAXSTACK 4

struct gstate {
	unsigned int page, size, count, rid, lmax_raw, lmax_sz;
	int lmin;
};

struct use {
	unsigned int lo, hi;
	unsigned char lo_short, hi_short;
};

struct parser {
	struct hid_layout *L;
	struct gstate g, stack[MAXSTACK];
	int sp, depth;
	struct use u[MAXUSE];
	int nu, have_min;
	unsigned int umin;
	unsigned char umin_short;
};

static unsigned int full_usage(const struct parser *P, unsigned int v, int is_short)
{
	return is_short ? (P->g.page << 16) | (v & 0xffff) : v;
}

/* i-th usage of the local usage list (last one repeats), 0 if none */
static unsigned int usage_at(const struct parser *P, unsigned int i)
{
	int k;
	unsigned int lo = 0, hi = 0;
	for (k = 0; k < P->nu; k++) {
		lo = full_usage(P, P->u[k].lo, P->u[k].lo_short);
		hi = full_usage(P, P->u[k].hi, P->u[k].hi_short);
		if (hi < lo)
			hi = lo;
		if (i <= hi - lo)
			return lo + i;
		i -= hi - lo + 1;
	}
	return P->nu ? hi : 0;
}

static struct hid_report *report(struct hid_layout *L, unsigned int rid)
{
	int i;
	for (i = 0; i < L->nreports; i++)
		if (L->r[i].id == rid)
			return &L->r[i];
	if (L->nreports >= HID_MAXREPORTS) {
		L->truncated++;
		return 0;
	}
	memset(&L->r[L->nreports], 0, sizeof(L->r[0]));
	L->r[L->nreports].id = (unsigned char)rid;
	return &L->r[L->nreports++];
}

static int lmax_of(const struct gstate *g)
{
	unsigned int v = g->lmax_raw;
	if (g->lmin < 0) {
		if (g->lmax_sz == 1 && (v & 0x80))
			return (int)(v | 0xffffff00u);
		if (g->lmax_sz == 2 && (v & 0x8000))
			return (int)(v | 0xffff0000u);
	}
	return (int)v;
}

static int var_kind(unsigned int pg, unsigned int id)
{
	if (pg == 1) {
		if (id == 0x30)
			return HF_X;
		if (id == 0x31)
			return HF_Y;
		if (id == 0x38)
			return HF_WHEEL;
		if (id >= 0x81 && id <= 0x83)
			return HF_SYSVAR;
		return HF_NONE;
	}
	if (pg == 9)
		return HF_BUTTONS;
	if (pg == 7)
		return HF_KEYVAR;
	if (pg == 0x0c)
		return id == 0x238 ? HF_PAN : HF_CONSVAR;
	return HF_NONE;
}

static struct hid_field *add_field(struct parser *P, int kind, unsigned int off, unsigned int pg, unsigned int id)
{
	struct hid_layout *L = P->L;
	struct hid_field *f;
	if (L->nfields >= HID_MAXFIELDS) {
		L->truncated++;
		return 0;
	}
	f = &L->f[L->nfields++];
	memset(f, 0, sizeof(*f));
	f->rid = (unsigned char)P->g.rid;
	f->kind = (unsigned char)kind;
	f->size = (unsigned char)P->g.size;
	f->count = 1;
	f->bitoff = (unsigned short)off;
	f->page = (unsigned short)pg;
	f->umin = f->umax = (unsigned short)id;
	f->lmin = P->g.lmin;
	f->lmax = lmax_of(&P->g);
	if (f->lmin < 0)
		f->flags |= HFF_SIGNED;
	return f;
}

static void main_var(struct parser *P, unsigned int off, unsigned int data, int out)
{
	struct hid_field *last = 0;
	unsigned int i;
	for (i = 0; i < P->g.count; i++) {
		unsigned int u = usage_at(P, i), pg = u >> 16, id = u & 0xffff, bo = off + i * P->g.size;
		int kind = out ? (pg == 8 ? HF_LED : HF_NONE) : var_kind(pg, id);
		if (kind == HF_NONE)
			continue;
		if (kind != HF_X && kind != HF_Y && kind != HF_WHEEL && kind != HF_PAN && last && last->kind == kind &&
		    last->page == pg && last->umax + 1u == id && last->bitoff + (unsigned int)last->count * last->size == bo) {
			last->count++;
			last->umax = (unsigned short)id;
			continue;
		}
		last = add_field(P, kind, bo, pg, id);
		if (last && (data & 4))
			last->flags |= HFF_REL;
		if (last && kind == HF_LED)
			P->L->has |= HL_LED;
	}
}

static void main_array(struct parser *P, unsigned int off)
{
	struct hid_layout *L = P->L;
	struct hid_field *f;
	unsigned int u0 = P->nu ? full_usage(P, P->u[0].lo, P->u[0].lo_short) : 0;
	unsigned int pg = P->nu ? u0 >> 16 : P->g.page, lo, hi;
	int kind = HF_NONE;
	if (!P->nu)
		return;
	lo = u0 & 0xffff;
	hi = full_usage(P, P->u[P->nu - 1].hi, P->u[P->nu - 1].hi_short) & 0xffff;
	if (pg == 7)
		kind = HF_KEYARR;
	else if (pg == 0x0c)
		kind = HF_CONSARR;
	else if (pg == 1 && lo <= 0x83 && hi >= 0x81)
		kind = HF_SYSARR;
	if (kind == HF_NONE)
		return;
	f = add_field(P, kind, off, pg, lo);
	if (!f)
		return;
	f->count = (unsigned short)P->g.count;
	f->umax = (unsigned short)hi;
	if (P->nu > 1) {
		unsigned int n = 0, i;
		f->flags |= HFF_LIST;
		f->list = (unsigned short)L->nlist;
		for (i = 0; L->nlist < HID_MAXLIST && i < 256; i++) {
			unsigned int u = usage_at(P, i);
			if (i && u == usage_at(P, i - 1))
				break;
			L->ulist[L->nlist++] = (unsigned short)(u & 0xffff);
			n++;
		}
		f->nlist = (unsigned short)n;
	}
}

static void collection(struct parser *P, unsigned int type)
{
	struct hid_layout *L = P->L;
	if (P->depth == 0 && type == 1) {
		unsigned int u = usage_at(P, 0), pg = u >> 16, id = u & 0xffff;
		if (L->napps < HID_MAXAPPS)
			L->apps[L->napps++] = u;
		if (pg == 1 && (id == 6 || id == 7))
			L->has |= HL_KBD;
		else if (pg == 1 && (id == 1 || id == 2))
			L->has |= HL_MOUSE;
		else if (pg == 0x0c && id == 1)
			L->has |= HL_CONS;
		else if (pg == 1 && id == 0x80)
			L->has |= HL_SYS;
		else if (pg >= 0xff00)
			L->has |= HL_VENDOR;
	}
	P->depth++;
}

static void item_text(struct parser *P, const unsigned char *it, int n, unsigned int tag, unsigned int v, int sv,
		      hid_line_fn line, void *ctx)
{
	char b[160], hx[20];
	const char *name = "?", *extra = 0;
	char val[64];
	int ind = P->depth * 2;
	val[0] = 0;
	hid_hex(hx, sizeof(hx), it, n > 5 ? 5 : n);
	switch (tag) {
	case 0x80: case 0x90: case 0xb0:
		name = tag == 0x80 ? "Input" : tag == 0x90 ? "Output" : "Feature";
		hfmt(val, sizeof(val), "%s,%s,%s%s", (v & 1) ? "Const" : "Data", (v & 2) ? "Var" : "Array",
		     (v & 4) ? "Rel" : "Abs", (v & 0x40) ? ",Null" : "");
		break;
	case 0xa0:
		name = "Collection";
		extra = v == 0 ? "Physical" : v == 1 ? "Application" : v == 2 ? "Logical" : v == 3 ? "Report" : "?";
		break;
	case 0xc0: name = "End Collection"; ind -= 2; break;
	case 0x04: name = "Usage Page"; extra = page_name(v); break;
	case 0x14: name = "Logical Minimum"; hfmt(val, sizeof(val), "%d", sv); break;
	case 0x24: name = "Logical Maximum"; hfmt(val, sizeof(val), "%d (raw %u)", sv, v); break;
	case 0x34: name = "Physical Minimum"; hfmt(val, sizeof(val), "%d", sv); break;
	case 0x44: name = "Physical Maximum"; hfmt(val, sizeof(val), "%d", sv); break;
	case 0x54: name = "Unit Exponent"; hfmt(val, sizeof(val), "%u", v); break;
	case 0x64: name = "Unit"; hfmt(val, sizeof(val), "%x", v); break;
	case 0x74: name = "Report Size"; hfmt(val, sizeof(val), "%u", v); break;
	case 0x84: name = "Report ID"; hfmt(val, sizeof(val), "%u", v); break;
	case 0x94: name = "Report Count"; hfmt(val, sizeof(val), "%u", v); break;
	case 0xa4: name = "Push"; break;
	case 0xb4: name = "Pop"; break;
	case 0x08: case 0x18: case 0x28: {
		unsigned int pg = n == 5 ? v >> 16 : P->g.page, id = v & 0xffff;
		name = tag == 0x08 ? "Usage" : tag == 0x18 ? "Usage Minimum" : "Usage Maximum";
		extra = pg == 1 ? gd_name(id) : pg == 0x0c ? cons_name(id) : pg == 7 ? hk_usage_name(id) : 0;
		if (n == 5)
			hfmt(val, sizeof(val), "%04x:%04x", pg, id);
		else
			hfmt(val, sizeof(val), "%x", id);
		break;
	}
	case 0x38: name = "Designator Index"; break;
	case 0x78: name = "String Index"; break;
	case 0xa8: name = "Delimiter"; break;
	default:
		hfmt(val, sizeof(val), "tag %02x value %x", tag, v);
		break;
	}
	if (ind < 0)
		ind = 0;
	hfmt(b, sizeof(b), "%-15s%s%s%s%s%s%s%s", hx, "                    " + (ind > 20 ? 0 : 20 - ind), name,
	     val[0] || extra ? " (" : "", val, val[0] && extra ? " " : "", extra ? extra : "", val[0] || extra ? ")" : "");
	line(ctx, b);
}

int hid_parse(const unsigned char *d, int len, struct hid_layout *L, hid_line_fn line, void *ctx)
{
	struct parser P;
	int p = 0;
	memset(L, 0, sizeof(*L));
	memset(&P, 0, sizeof(P));
	P.L = L;
	while (p < len) {
		unsigned int b = d[p], sz, tag, v = 0;
		int sv, n;
		if (b == 0xfe) { /* long item */
			if (p + 1 >= len) {
				L->errors++;
				break;
			}
			p += 3 + d[p + 1];
			continue;
		}
		sz = (b & 3) == 3 ? 4 : (b & 3);
		n = (int)sz + 1;
		if (p + n > len) {
			L->errors++;
			break;
		}
		tag = b & 0xfc;
		if (sz >= 1)
			v = d[p + 1];
		if (sz >= 2)
			v |= (unsigned int)d[p + 2] << 8;
		if (sz == 4)
			v |= (unsigned int)d[p + 3] << 16 | (unsigned int)d[p + 4] << 24;
		sv = sz == 1 ? (int)(signed char)v : sz == 2 ? (int)(short)v : (int)v;
		if (line)
			item_text(&P, d + p, n, tag, v, sv, line, ctx);
		switch (tag) {
		/* main */
		case 0x80: case 0x90: case 0xb0: {
			struct hid_report *r = report(L, P.g.rid);
			unsigned int bits = P.g.size * P.g.count, off = 0;
			if (r) {
				unsigned short *cur = tag == 0x80 ? &r->in_bits : tag == 0x90 ? &r->out_bits : &r->feat_bits;
				off = *cur;
				*cur = (unsigned short)(*cur + bits);
			}
			if (r && tag != 0xb0 && !(v & 1) && P.g.size && P.g.count && P.g.size <= 32) {
				if (v & 2)
					main_var(&P, off, v, tag == 0x90);
				else if (tag == 0x80)
					main_array(&P, off);
			}
			P.nu = 0;
			P.have_min = 0;
			break;
		}
		case 0xa0:
			collection(&P, v);
			P.nu = 0;
			P.have_min = 0;
			break;
		case 0xc0:
			if (P.depth > 0)
				P.depth--;
			else
				L->errors++;
			P.nu = 0;
			P.have_min = 0;
			break;
		/* global */
		case 0x04: P.g.page = v; break;
		case 0x14: P.g.lmin = sv; break;
		case 0x24: P.g.lmax_raw = v; P.g.lmax_sz = sz; break;
		case 0x74: P.g.size = v; break;
		case 0x84:
			P.g.rid = v & 0xff;
			L->uses_ids = 1;
			report(L, P.g.rid);
			break;
		case 0x94: P.g.count = v; break;
		case 0xa4:
			if (P.sp < MAXSTACK)
				P.stack[P.sp++] = P.g;
			else
				L->errors++;
			break;
		case 0xb4:
			if (P.sp > 0)
				P.g = P.stack[--P.sp];
			else
				L->errors++;
			break;
		/* local */
		case 0x08:
			if (P.nu < MAXUSE) {
				P.u[P.nu].lo = P.u[P.nu].hi = v;
				P.u[P.nu].lo_short = P.u[P.nu].hi_short = sz < 4;
				P.nu++;
			}
			break;
		case 0x18:
			P.umin = v;
			P.umin_short = sz < 4;
			P.have_min = 1;
			break;
		case 0x28:
			if (P.have_min && P.nu < MAXUSE) {
				P.u[P.nu].lo = P.umin;
				P.u[P.nu].lo_short = P.umin_short;
				P.u[P.nu].hi = v;
				P.u[P.nu].hi_short = sz < 4;
				P.nu++;
			}
			P.have_min = 0;
			break;
		default:
			break;
		}
		p += n;
	}
	if (P.depth)
		L->errors++;
	{
		int i;
		for (i = 0; i < L->nfields; i++) {
			int k = L->f[i].kind;
			if (k == HF_X || k == HF_Y || k == HF_WHEEL || k == HF_BUTTONS)
				L->has |= HL_MOUSE;
			else if (k == HF_KEYVAR || k == HF_KEYARR)
				L->has |= HL_KBD;
			else if (k == HF_CONSVAR || k == HF_CONSARR)
				L->has |= HL_CONS;
			else if (k == HF_SYSVAR || k == HF_SYSARR)
				L->has |= HL_SYS;
		}
	}
	return L->errors ? -1 : 0;
}

int hid_input_bytes(const struct hid_layout *L, int rid)
{
	int i;
	for (i = 0; i < L->nreports; i++)
		if (L->r[i].id == rid)
			return (L->r[i].in_bits + 7) / 8 + (L->uses_ids ? 1 : 0);
	return 0;
}

int hid_output_bytes(const struct hid_layout *L, int rid)
{
	int i;
	for (i = 0; i < L->nreports; i++)
		if (L->r[i].id == rid)
			return (L->r[i].out_bits + 7) / 8;
	return 0;
}

const struct hid_field *hid_led_field(const struct hid_layout *L)
{
	int i;
	for (i = 0; i < L->nfields; i++)
		if (L->f[i].kind == HF_LED)
			return &L->f[i];
	return 0;
}

/* ---- decoding ---- */

static unsigned int bits(const unsigned char *p, int n, unsigned int off, unsigned int size)
{
	unsigned int v = 0, i;
	if (!(off & 7) && !(size & 7) && size && size <= 32 && (int)((off + size) >> 3) <= n) {
		for (i = 0; i < size / 8; i++)
			v |= (unsigned int)p[(off >> 3) + i] << (8 * i);
		return v;
	}
	for (i = 0; i < size && i < 32; i++) {
		unsigned int b = off + i;
		if ((int)(b >> 3) >= n)
			break;
		if ((p[b >> 3] >> (b & 7)) & 1)
			v |= 1u << i;
	}
	return v;
}

static int sext(unsigned int v, unsigned int size)
{
	if (size && size < 32 && (v & (1u << (size - 1))))
		v |= ~((1u << size) - 1);
	return (int)v;
}

static void setk(struct hid_event *e, unsigned int u)
{
	if (u < 256)
		e->keys[u >> 3] |= (unsigned char)(1u << (u & 7));
}

struct slotmap {
	unsigned short usage;
	unsigned char slot;
};
static const struct slotmap cons_map[] = {
	{0x0e2, 0xe8}, {0x0e9, 0xe9}, {0x0ea, 0xea}, {0x0cd, 0xeb}, {0x0b7, 0xec}, {0x0b5, 0xed},
	{0x0b6, 0xee}, {0x18a, 0xef}, {0x192, 0xf0}, {0x194, 0xf1}, {0x221, 0xf2}, {0x223, 0xf3},
	{0x224, 0xf4}, {0x225, 0xf5}, {0x226, 0xf6}, {0x227, 0xf7}, {0x22a, 0xf8}, {0x183, 0xf9},
};

int hid_consumer_slot(unsigned int usage)
{
	unsigned int i;
	for (i = 0; i < sizeof(cons_map) / sizeof(cons_map[0]); i++)
		if (cons_map[i].usage == usage)
			return cons_map[i].slot;
	return 0;
}

int hid_system_slot(unsigned int usage)
{
	return usage >= 0x81 && usage <= 0x83 ? (int)(0xfa + usage - 0x81) : 0;
}

static unsigned int array_usage(const struct hid_layout *L, const struct hid_field *f, unsigned int raw)
{
	int v = (f->flags & HFF_SIGNED) ? sext(raw, f->size) : (int)raw;
	unsigned int idx;
	if (v < f->lmin || v > f->lmax)
		return 0;
	idx = (unsigned int)(v - f->lmin);
	if (f->flags & HFF_LIST)
		return idx < f->nlist ? L->ulist[f->list + idx] : 0;
	return f->umin + idx;
}

int hid_decode_report(const struct hid_layout *L, const unsigned char *d, int len, struct hid_event *e)
{
	const unsigned char *p = d;
	int n = len, i, rid = 0;
	memset(e, 0, sizeof(*e));
	if (!L || len <= 0)
		return -1;
	if (L->uses_ids) {
		rid = d[0];
		p++;
		n--;
		if (!hid_input_bytes(L, rid))
			return -1;
	}
	e->rid = rid;
	for (i = 0; i < L->nfields; i++) {
		const struct hid_field *f = &L->f[i];
		unsigned int k, v, u;
		if (f->rid != rid || f->kind == HF_LED)
			continue;
		switch (f->kind) {
		case HF_X: case HF_Y: case HF_WHEEL: case HF_PAN: {
			int s;
			if (!(f->flags & HFF_REL))
				break;
			v = bits(p, n, f->bitoff, f->size);
			s = (f->flags & HFF_SIGNED) ? sext(v, f->size) : (int)v;
			if (f->kind == HF_X)
				e->dx = s;
			else if (f->kind == HF_Y)
				e->dy = s;
			else if (f->kind == HF_WHEEL)
				e->wheel = s;
			else
				e->pan = s;
			e->mouse = 1;
			break;
		}
		case HF_BUTTONS:
			e->btn_valid = 1;
			for (k = 0; k < f->count; k++) {
				unsigned int bn = f->umin + k;
				if (bits(p, n, f->bitoff + k * f->size, f->size) && bn >= 1 && bn <= 32)
					e->buttons |= 1u << (bn - 1);
			}
			break;
		case HF_KEYVAR:
			e->dom |= HD_KBD;
			for (k = 0; k < f->count; k++)
				if (bits(p, n, f->bitoff + k * f->size, f->size) && f->umin + k <= 0xe7)
					setk(e, f->umin + k);
			break;
		case HF_KEYARR:
			e->dom |= HD_KBD;
			for (k = 0; k < f->count; k++) {
				u = array_usage(L, f, bits(p, n, f->bitoff + k * f->size, f->size));
				if (u == 1)
					e->rollover = 1;
				else if (u >= 4 && u <= 0xe7)
					setk(e, u);
			}
			break;
		case HF_CONSVAR: case HF_SYSVAR:
			e->dom |= f->kind == HF_CONSVAR ? HD_CONS : HD_SYS;
			for (k = 0; k < f->count; k++)
				if (bits(p, n, f->bitoff + k * f->size, f->size)) {
					u = f->kind == HF_CONSVAR ? (unsigned int)hid_consumer_slot(f->umin + k)
								 : (unsigned int)hid_system_slot(f->umin + k);
					if (u)
						setk(e, u);
				}
			break;
		case HF_CONSARR: case HF_SYSARR:
			e->dom |= f->kind == HF_CONSARR ? HD_CONS : HD_SYS;
			for (k = 0; k < f->count; k++) {
				u = array_usage(L, f, bits(p, n, f->bitoff + k * f->size, f->size));
				u = f->kind == HF_CONSARR ? (unsigned int)hid_consumer_slot(u) : (unsigned int)hid_system_slot(u);
				if (u)
					setk(e, u);
			}
			break;
		default:
			break;
		}
	}
	return 0;
}

int hid_decode_boot(int proto, const unsigned char *d, int len, struct hid_event *e)
{
	int i;
	memset(e, 0, sizeof(*e));
	if (len < 3)
		return -1;
	if (proto == 1) {
		e->dom = HD_KBD;
		for (i = 0; i < 8; i++)
			if (d[0] & (1u << i))
				setk(e, 0xe0 + (unsigned int)i);
		for (i = 2; i < len && i < 8; i++) {
			if (d[i] == 1)
				e->rollover = 1;
			else if (d[i] >= 4 && d[i] <= 0xe7)
				setk(e, d[i]);
		}
		return 0;
	}
	if (proto == 2) {
		e->mouse = 1;
		e->btn_valid = 1;
		e->buttons = d[0] & 0x1fu;
		e->dx = (signed char)d[1];
		e->dy = (signed char)d[2];
		e->wheel = len >= 4 ? (signed char)d[3] : 0;
		return 0;
	}
	return -1;
}

int hid_looks_like_report(const struct hid_layout *L, int proto, const unsigned char *d, int len)
{
	if (!L || !L->uses_ids || len < 1 || hid_input_bytes(L, d[0]) != len)
		return 0;
	if (proto == 2)
		return len >= 5;
	if (proto == 1)
		return len != 8;
	return 1;
}

int hid_report_fits(const struct hid_layout *L, const unsigned char *d, int len)
{
	int n;
	if (!L || len < 1)
		return 0;
	n = hid_input_bytes(L, L->uses_ids ? d[0] : 0);
	return n > 0 && len >= n;
}

int hid_decode(const struct hid_layout *L, int layout_ok, int proto, int automode, int *mode, int *switched,
	       const unsigned char *d, int len, struct hid_event *e)
{
	if (*mode == HID_MODE_BOOT && automode && layout_ok && hid_looks_like_report(L, proto, d, len)) {
		*mode = HID_MODE_REPORT;
		*switched = 1;
	}
	if (*mode == HID_MODE_BOOT)
		return hid_decode_boot(proto, d, len, e);
	if (*mode != HID_MODE_REPORT)
		return -1;
	if (*switched && (proto == 1 || proto == 2) && !hid_report_fits(L, d, len))
		return hid_decode_boot(proto, d, len, e);
	return layout_ok ? hid_decode_report(L, d, len, e) : -1;
}

/* ---- key engine ---- */

/* virtual usage -> set 1 make code; bit 7 = 0xe0 prefix. 0x00-0x67 as ntbridge's table. */
static const unsigned char set1[256] = {
	0, 0, 0, 0, 0x1e, 0x30, 0x2e, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26,
	0x32, 0x31, 0x18, 0x19, 0x10, 0x13, 0x1f, 0x14, 0x16, 0x2f, 0x11, 0x2d, 0x15, 0x2c, 0x02, 0x03,
	0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x1c, 0x01, 0x0e, 0x0f, 0x39, 0x0c, 0x0d, 0x1a,
	0x1b, 0x2b, 0x2b, 0x27, 0x28, 0x29, 0x33, 0x34, 0x35, 0x3a, 0x3b, 0x3c, 0x3d, 0x3e, 0x3f, 0x40,
	0x41, 0x42, 0x43, 0x44, 0x57, 0x58, 0xb7, 0x46, 0, 0xd2, 0xc7, 0xc9, 0xd3, 0xcf, 0xd1, 0xcd,
	0xcb, 0xd0, 0xc8, 0x45, 0xb5, 0x37, 0x4a, 0x4e, 0x9c, 0x4f, 0x50, 0x51, 0x4b, 0x4c, 0x4d, 0x47,
	0x48, 0x49, 0x52, 0x53, 0x56, 0xdd, 0, 0,
	/* 0x68-0x73 F13-F24 */
	0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x6b, 0x6c, 0x6d, 0x6e, 0x76,
	[0x85] = 0x7e, /* keypad comma (ABNT2 keypad .) */
	[0x87] = 0x73, /* International1: Ro, ABNT2 "/?" */
	[0x88] = 0x70, [0x89] = 0x7d, [0x8a] = 0x79, [0x8b] = 0x7b,
	/* modifiers: LCtrl LShift LAlt LGUI RCtrl RShift RAlt RGUI */
	[0xe0] = 0x1d, [0xe1] = 0x2a, [0xe2] = 0x38, [0xe3] = 0xdb, [0xe4] = 0x9d, [0xe5] = 0x36, [0xe6] = 0xb8,
	[0xe7] = 0xdc,
	/* consumer: mute, vol+, vol-, play, stop, next, prev, mail, calc, my computer, search, home,
	   back, forward, stop, refresh, favorites, media select; system: power, sleep, wake */
	[0xe8] = 0xa0, [0xe9] = 0xb0, [0xea] = 0xae, [0xeb] = 0xa2, [0xec] = 0xa4, [0xed] = 0x99,
	[0xee] = 0x90, [0xef] = 0xec, [0xf0] = 0xa1, [0xf1] = 0xeb, [0xf2] = 0xe5, [0xf3] = 0xb2,
	[0xf4] = 0xea, [0xf5] = 0xe9, [0xf6] = 0xe8, [0xf7] = 0xe7, [0xf8] = 0xe6, [0xf9] = 0xed,
	[0xfa] = 0xde, [0xfb] = 0xdf, [0xfc] = 0xe3,
};

unsigned int hk_set1(unsigned int u)
{
	return u < 256 ? set1[u] : 0;
}

static const char *const knames[0x68] = {
	0, 0, 0, 0, "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L",
	"M", "N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z", "1", "2",
	"3", "4", "5", "6", "7", "8", "9", "0", "Enter", "Esc", "Backspace", "Tab", "Space", "-", "=", "[",
	"]", "\\", "NonUS#", ";", "'", "`", ",", ".", "/", "CapsLock", "F1", "F2", "F3", "F4", "F5", "F6",
	"F7", "F8", "F9", "F10", "F11", "F12", "PrintScreen", "ScrollLock", "Pause", "Insert", "Home", "PageUp",
	"Delete", "End", "PageDown", "Right",
	"Left", "Down", "Up", "NumLock", "KP/", "KP*", "KP-", "KP+", "KPEnter", "KP1", "KP2", "KP3", "KP4", "KP5",
	"KP6", "KP7",
	"KP8", "KP9", "KP0", "KP.", "NonUS\\", "Application", "Power", "KP=",
};
static const char *const mnames[8] = {"LCtrl", "LShift", "LAlt", "LGUI", "RCtrl", "RShift", "RAlt", "RGUI"};
static const char *const xnames[0xfd - 0xe8] = {
	"Mute", "VolumeUp", "VolumeDown", "PlayPause", "MediaStop", "NextTrack", "PrevTrack", "Mail", "Calculator",
	"MyComputer", "WWWSearch", "WWWHome", "WWWBack", "WWWForward", "WWWStop", "WWWRefresh", "WWWFavorites",
	"MediaSelect", "SysPower", "SysSleep", "SysWake",
};

const char *hk_usage_name(unsigned int u)
{
	if (u < 0x68)
		return knames[u];
	if (u >= 0x68 && u <= 0x73)
		return "F13-F24";
	if (u == 0x85)
		return "KP,";
	if (u == 0x87)
		return "Intl1(/?)";
	if (u >= 0xe0 && u <= 0xe7)
		return mnames[u - 0xe0];
	if (u >= 0xe8 && u <= 0xfc)
		return xnames[u - 0xe8];
	return 0;
}

void hk_init(struct hid_keys *k, unsigned int delay_ms, unsigned int period_ms)
{
	memset(k, 0, sizeof(*k));
	k->delay_us = delay_ms * 1000u;
	k->period_us = (period_ms ? period_ms : 50) * 1000u;
}

static void put(struct hid_keys *k, unsigned char b)
{
	if (((k->head + 1) % HK_QUEUE) == k->tail) {
		k->lost++;
		return;
	}
	k->q[k->head] = b;
	k->head = (k->head + 1) % HK_QUEUE;
	k->bytes++;
}

static void emit(struct hid_keys *k, unsigned int u, int down)
{
	unsigned int sc;
	if (u == 0x48) { /* Pause: make sequence only */
		if (down) {
			put(k, 0xe1); put(k, 0x1d); put(k, 0x45);
			put(k, 0xe1); put(k, 0x9d); put(k, 0xc5);
		}
		return;
	}
	sc = hk_set1(u);
	if (!sc)
		return;
	if (sc & 0x80)
		put(k, 0xe0);
	put(k, (unsigned char)((sc & 0x7f) | (down ? 0 : 0x80)));
}

static void release(struct hid_keys *k, unsigned int u)
{
	if (!k->cnt[u])
		return;
	if (--k->cnt[u])
		return;
	emit(k, u, 0);
	if (k->rep_key == u)
		k->rep_key = 0;
}

static void press(struct hid_keys *k, unsigned int u, unsigned int now)
{
	if (k->cnt[u]) {
		if (k->cnt[u] < 255)
			k->cnt[u]++;
		return;
	}
	k->cnt[u] = 1;
	emit(k, u, 1);
	if (u != 0x48 && k->delay_us && hk_set1(u)) {
		k->rep_key = u;
		k->rep_due = now + k->delay_us;
	}
}

static int ismod(unsigned int u)
{
	return u >= 0xe0 && u <= 0xe7;
}

static void diff(struct hid_keys *k, const unsigned char *old, const unsigned char *nw, unsigned int now)
{
	unsigned int i, b, pass;
	for (pass = 0; pass < 2; pass++) /* releases: other keys, then modifiers */
		for (i = 0; i < 32; i++) {
			unsigned int m = old[i] & ~nw[i] & 0xffu;
			for (b = 0; m; b++, m >>= 1)
				if ((m & 1) && ismod(i * 8 + b) == (int)pass && i * 8 + b)
					release(k, i * 8 + b);
		}
	for (pass = 0; pass < 2; pass++) /* presses: modifiers, then other keys */
		for (i = 0; i < 32; i++) {
			unsigned int m = nw[i] & ~old[i] & 0xffu;
			for (b = 0; m; b++, m >>= 1)
				if ((m & 1) && ismod(i * 8 + b) != (int)pass && i * 8 + b)
					press(k, i * 8 + b, now);
		}
}

int hk_update(struct hid_keys *k, unsigned char *cur, const struct hid_event *e, unsigned int now_us)
{
	unsigned char m[32], nw[32];
	unsigned int dom = e->dom, b0 = k->bytes, i;
	if (e->rollover)
		dom &= ~HD_KBD;
	if (!dom)
		return 0;
	memset(m, 0, sizeof(m));
	if (dom & HD_KBD)
		memset(m, 0xff, 29); /* 0x00-0xe7 */
	if (dom & HD_CONS) {
		m[29] = 0xff;     /* 0xe8-0xef */
		m[30] = 0xff;     /* 0xf0-0xf7 */
		m[31] |= 0x03;    /* 0xf8-0xf9 */
	}
	if (dom & HD_SYS)
		m[31] |= 0x1c;    /* 0xfa-0xfc */
	for (i = 0; i < 32; i++)
		nw[i] = (unsigned char)((cur[i] & ~m[i]) | (e->keys[i] & m[i]));
	diff(k, cur, nw, now_us);
	memcpy(cur, nw, 32);
	return (int)(k->bytes - b0);
}

void hk_release_all(struct hid_keys *k, unsigned char *cur)
{
	unsigned char z[32];
	memset(z, 0, sizeof(z));
	diff(k, cur, z, 0);
	memset(cur, 0, 32);
}

int hk_tick(struct hid_keys *k, unsigned int now_us)
{
	unsigned int b0 = k->bytes;
	if (!k->rep_key || !k->cnt[k->rep_key] || (int)(now_us - k->rep_due) < 0)
		return 0;
	emit(k, k->rep_key, 1);
	k->rep_due += k->period_us;
	if ((int)(now_us - k->rep_due) >= 0)
		k->rep_due = now_us + k->period_us;
	return (int)(k->bytes - b0);
}

int hk_read(struct hid_keys *k, unsigned char *buf, int max)
{
	int n = 0;
	while (n < max && k->tail != k->head) {
		buf[n++] = k->q[k->tail];
		k->tail = (k->tail + 1) % HK_QUEUE;
	}
	return n;
}

int hk_pending(const struct hid_keys *k)
{
	return (int)((k->head + HK_QUEUE - k->tail) % HK_QUEUE);
}

/* ---- dumps ---- */

void hid_dump_device(const unsigned char *d, hid_line_fn line, void *ctx)
{
	char b[160];
	if (!d || d[0] < 18 || d[1] != 1) {
		line(ctx, "device descriptor: missing or short");
		return;
	}
	hfmt(b, sizeof(b), "device: USB %x.%02x, class %02x/%02x/%02x, ep0 %u bytes, id %04x:%04x, release %x.%02x, "
	     "strings %u/%u/%u, %u configuration(s)", d[3], d[2], d[4], d[5], d[6], d[7], le16(d + 8), le16(d + 10),
	     d[13], d[12], d[14], d[15], d[16], d[17]);
	line(ctx, b);
}

static const char *if_kind(unsigned int c, unsigned int s, unsigned int p)
{
	if (c == 3 && s == 1 && p == 1)
		return "HID boot keyboard";
	if (c == 3 && s == 1 && p == 2)
		return "HID boot mouse";
	if (c == 3)
		return s == 1 ? "HID boot (other)" : "HID (no boot protocol)";
	if (c == 8)
		return "mass storage";
	if (c == 9)
		return "hub";
	if (c == 0xff)
		return "vendor";
	return "other";
}

void hid_dump_config(const unsigned char *c, int len, hid_line_fn line, void *ctx)
{
	char b[200], hx[100];
	int p, total;
	if (!c || len < 9 || c[1] != 2) {
		line(ctx, "config descriptor: missing or short");
		return;
	}
	total = (int)le16(c + 2);
	if (total > len)
		total = len;
	for (p = 0; p + 2 <= total; p += c[p]) {
		const unsigned char *x = c + p;
		int bl = x[0];
		if (bl < 2 || p + bl > total) {
			hfmt(b, sizeof(b), "  bad descriptor length %u at offset %u", bl, p);
			line(ctx, b);
			break;
		}
		hid_hex(hx, sizeof(hx), x, bl > 30 ? 30 : bl);
		switch (x[1]) {
		case 2:
			hfmt(b, sizeof(b), "config: total %u bytes, %u interface(s), value %u, attributes %02x, %u mA [%s]",
			     le16(x + 2), x[4], x[5], x[7], x[8] * 2u, hx);
			break;
		case 4:
			hfmt(b, sizeof(b), "  interface %u alt %u: %u endpoint(s), class %02x/%02x/%02x %s, string %u [%s]",
			     x[2], x[3], x[4], x[5], x[6], x[7], if_kind(x[5], x[6], x[7]), x[8], hx);
			break;
		case 0x21:
			if (bl >= 9)
				hfmt(b, sizeof(b), "    HID %x.%02x, country %u, %u class descriptor(s), type %02x length %u [%s]",
				     x[3], x[2], x[4], x[5], x[6], le16(x + 7), hx);
			else
				hfmt(b, sizeof(b), "    HID descriptor (short) [%s]", hx);
			break;
		case 5:
			hfmt(b, sizeof(b), "    endpoint %02x %s %s, max packet %u, interval %u [%s]", x[2],
			     (x[2] & 0x80) ? "IN" : "OUT",
			     (x[3] & 3) == 3 ? "interrupt" : (x[3] & 3) == 2 ? "bulk" : (x[3] & 3) == 1 ? "isochronous" : "control",
			     le16(x + 4) & 0x7ff, x[6], hx);
			break;
		case 0x0b:
			hfmt(b, sizeof(b), "  interface association: first %u, %u interface(s), class %02x/%02x/%02x [%s]", x[2],
			     x[3], x[4], x[5], x[6], hx);
			break;
		default:
			hfmt(b, sizeof(b), "    descriptor type %02x, %u bytes [%s]", x[1], bl, hx);
			break;
		}
		line(ctx, b);
	}
}

void hid_dump_layout(const struct hid_layout *L, hid_line_fn line, void *ctx)
{
	char b[200];
	int i;
	hfmt(b, sizeof(b), "layout: %d field(s), %d report(s), report IDs %s, applications %d, has%s%s%s%s%s%s%s",
	     L->nfields, L->nreports, L->uses_ids ? "yes" : "no", L->napps, (L->has & HL_KBD) ? " keyboard" : "",
	     (L->has & HL_MOUSE) ? " mouse" : "", (L->has & HL_CONS) ? " consumer" : "", (L->has & HL_SYS) ? " system" : "",
	     (L->has & HL_LED) ? " leds" : "", (L->has & HL_VENDOR) ? " vendor" : "",
	     L->errors || L->truncated ? " (ERRORS or TRUNCATED)" : "");
	line(ctx, b);
	for (i = 0; i < L->napps; i++) {
		hfmt(b, sizeof(b), "  application %04x:%04x", L->apps[i] >> 16, L->apps[i] & 0xffff);
		line(ctx, b);
	}
	for (i = 0; i < L->nreports; i++) {
		hfmt(b, sizeof(b), "  report id %u: input %u bits (%d bytes with ID), output %u bits, feature %u bits",
		     L->r[i].id, L->r[i].in_bits, hid_input_bytes(L, L->r[i].id), L->r[i].out_bits, L->r[i].feat_bits);
		line(ctx, b);
	}
	for (i = 0; i < L->nfields; i++) {
		const struct hid_field *f = &L->f[i];
		hfmt(b, sizeof(b), "  field %d: id %u %s: bit %u, %u x %u bits, page %x usage %x-%x, logical %d..%d%s%s%s",
		     i, f->rid, hid_kind_name(f->kind), f->bitoff, f->count, f->size, f->page, f->umin, f->umax, f->lmin,
		     f->lmax, (f->flags & HFF_REL) ? " rel" : "", (f->flags & HFF_SIGNED) ? " signed" : "",
		     (f->flags & HFF_LIST) ? " list" : "");
		line(ctx, b);
	}
}

void hid_dump_event(const struct hid_event *e, char *buf, int max)
{
	int n = 0, u;
	if (e->dom) {
		n += hfmt(buf + n, max - n, "keys%s%s%s:", (e->dom & HD_KBD) ? " kbd" : "", (e->dom & HD_CONS) ? " cons" : "",
			  (e->dom & HD_SYS) ? " sys" : "");
		for (u = 1; u < 256; u++)
			if (e->keys[u >> 3] >> (u & 7) & 1) {
				const char *nm = hk_usage_name((unsigned int)u);
				n += hfmt(buf + n, max - n, " %02x%s%s", u, nm ? "=" : "", nm ? nm : "");
			}
		if (e->rollover)
			n += hfmt(buf + n, max - n, " ROLLOVER");
		n += hfmt(buf + n, max - n, "; ");
	}
	if (e->mouse || e->btn_valid)
		n += hfmt(buf + n, max - n, "mouse dx %d dy %d wheel %d pan %d buttons %x", e->dx, e->dy, e->wheel, e->pan,
			  e->buttons);
	if (!n)
		hfmt(buf, max, "(no keyboard or mouse fields)");
}
