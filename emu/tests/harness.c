/* Host hooks for r59emu and test counting. */
#include <stdarg.h>
#include <string.h>
#include "harness.h"

#define NREG 8
#define NCODE 64
static struct hregion reg[NREG];
static int nreg;
static struct {
	uint32_t a, w;
} code[NCODE];
static int ncode;
uint32_t h_fpr[32], h_fcsr;
unsigned h_nload, h_nstore;
unsigned t_total_fail;

void h_reset(void)
{
	nreg = 0;
	ncode = 0;
	h_nload = h_nstore = 0;
}

void h_region(uint32_t base, uint32_t size, unsigned flags, uint8_t *buf)
{
	reg[nreg].base = base;
	reg[nreg].size = size;
	reg[nreg].flags = flags;
	reg[nreg].buf = buf;
	nreg++;
}

void h_code(uint32_t addr, uint32_t w)
{
	int i;
	for (i = 0; i < ncode; i++)
		if (code[i].a == addr) {
			code[i].w = w;
			return;
		}
	code[ncode].a = addr;
	code[ncode].w = w;
	ncode++;
}

int r59emu_fetch(struct r59emu_frame *f, uint32_t va, uint32_t *w)
{
	int i;
	(void)f;
	for (i = 0; i < ncode; i++)
		if (code[i].a == va) {
			*w = code[i].w;
			return 0;
		}
	return R59EMU_EXC_TLBL | R59EMU_HOOK_REFILL;
}

static struct hregion *find(uint32_t va, unsigned size)
{
	int i;
	for (i = 0; i < nreg; i++)
		if (va >= reg[i].base && va - reg[i].base + size <= reg[i].size)
			return &reg[i];
	return 0;
}

static int err(struct hregion *r, int store)
{
	unsigned tl = store ? R59EMU_EXC_TLBS : R59EMU_EXC_TLBL;
	if (!r || (r->flags & HM_REFILL))
		return tl | R59EMU_HOOK_REFILL;
	if (r->flags & HM_INVAL)
		return tl;
	if (r->flags & HM_BUS)
		return R59EMU_EXC_DBE;
	if (store && (r->flags & HM_RO))
		return R59EMU_EXC_MOD;
	return 0;
}

int r59emu_load(struct r59emu_frame *f, uint32_t va, unsigned size, uint64_t *v)
{
	struct hregion *r = find(va, size);
	int e = err(r, 0);
	uint64_t x = 0;
	unsigned i;
	(void)f;
	if (va & (size - 1)) {
		fprintf(stderr, "hook got unaligned load %08x/%u\n", va, size);
		return R59EMU_EXC_ADEL;
	}
	if (e)
		return e;
	for (i = 0; i < size; i++)
		x |= (uint64_t)r->buf[va - r->base + i] << (8 * i);
	*v = x;
	h_nload++;
	return 0;
}

int r59emu_store(struct r59emu_frame *f, uint32_t va, unsigned size, uint64_t v)
{
	struct hregion *r = find(va, size);
	int e = err(r, 1);
	unsigned i;
	(void)f;
	if (va & (size - 1)) {
		fprintf(stderr, "hook got unaligned store %08x/%u\n", va, size);
		return R59EMU_EXC_ADES;
	}
	if (e)
		return e;
	for (i = 0; i < size; i++)
		r->buf[va - r->base + i] = (uint8_t)(v >> (8 * i));
	h_nstore++;
	return 0;
}

uint32_t r59emu_hw_getfpr(unsigned n)
{
	return h_fpr[n];
}

void r59emu_hw_setfpr(unsigned n, uint32_t v)
{
	h_fpr[n] = v;
}

uint32_t r59emu_hw_getfcsr(void)
{
	return h_fcsr;
}

void r59emu_hw_setfcsr(uint32_t v)
{
	h_fcsr = v;
}

void h_frame(struct hctx *c, uint32_t pc, int bd, uint32_t code)
{
	memset(c, 0, sizeof(*c));
	c->f.st = &c->st;
	c->f.fpu = &c->fpu;
	c->fpu.fcr0 = 0x0500;
	c->f.epc = pc;
	c->f.cause = (code << 2) | (bd ? 0x80000000u : 0) | (code == R59EMU_EXC_CPU ? 0x10000000u : 0);
	c->f.status = 0x20000002u; /* CU1, EXL, kernel */
}

void t_check(struct tgroup *g, int ok, const char *fmt, ...)
{
	va_list ap;
	if (ok) {
		g->pass++;
		return;
	}
	g->fail++;
	t_total_fail++;
	if (g->shown++ < 10) {
		printf("  FAIL %s: ", g->name);
		va_start(ap, fmt);
		vprintf(fmt, ap);
		va_end(ap);
		printf("\n");
	}
}

void t_report(struct tgroup *g)
{
	printf("HOST %-12s pass=%u fail=%u\n", g->name, g->pass, g->fail);
}
