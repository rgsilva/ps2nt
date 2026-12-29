/* ARC memory descriptors: a sorted list of page ranges that covers all RAM. */
#include "fw.h"

#define NDESC 32

static struct arc_memdesc desc[NDESC];
static uint32_t ndesc;

static const char *const type_name[] = {
	"ExceptionBlock", "SystemBlock", "Free", "Bad", "LoadedProgram",
	"FirmwareTemporary", "FirmwarePermanent", "FreeContiguous", "SpecialMemory",
};

static void merge(void)
{
	uint32_t i = 0;
	while (i + 1 < ndesc) {
		struct arc_memdesc *a = &desc[i], *b = &desc[i + 1];
		if (b->page_count == 0) {
			memmove(b, b + 1, (ndesc - i - 2) * sizeof(*b));
			ndesc--;
		} else if (a->type == b->type && a->type != MemoryExceptionBlock && a->type != MemorySystemBlock &&
			   a->base_page + a->page_count == b->base_page) {
			a->page_count += b->page_count;
			memmove(b, b + 1, (ndesc - i - 2) * sizeof(*b));
			ndesc--;
		} else {
			i++;
		}
	}
}

/* gives pages [p0, p1) the type; the range must be inside RAM */
static void set_range(uint32_t p0, uint32_t p1, uint32_t type)
{
	uint32_t i;
	for (i = 0; i < ndesc && p0 < p1; i++) {
		struct arc_memdesc *d = &desc[i];
		uint32_t d0 = d->base_page, d1 = d0 + d->page_count;
		if (p0 >= d1 || p0 < d0)
			continue;
		if (ndesc + 2 > NDESC)
			return;
		if (p0 > d0) { /* split off the head */
			memmove(d + 1, d, (ndesc - i) * sizeof(*d));
			ndesc++;
			d->page_count = p0 - d0;
			d++;
			i++;
			d->base_page = p0;
			d->page_count = d1 - p0;
			d0 = p0;
		}
		if (p1 < d1) { /* split off the tail */
			memmove(d + 1, d, (ndesc - i) * sizeof(*d));
			ndesc++;
			d->page_count = p1 - d0;
			d[1].base_page = p1;
			d[1].page_count = d1 - p1;
			d1 = p1;
		}
		d->type = type;
		p0 = d1;
	}
	merge();
}

void mem_mark(uint32_t phys, uint32_t size, uint32_t type)
{
	uint32_t p0 = phys / PAGE, p1 = (phys + size + PAGE - 1) / PAGE;
	if (p1 > PS2_RAM_SIZE / PAGE)
		p1 = PS2_RAM_SIZE / PAGE;
	set_range(p0, p1, type);
}

void mem_init(void)
{
	ndesc = 1;
	desc[0].type = MemoryFree;
	desc[0].base_page = 0;
	desc[0].page_count = PS2_RAM_SIZE / PAGE;
	mem_mark(0, PAGE, MemoryExceptionBlock);
	mem_mark(PAGE, PAGE, MemorySystemBlock);
	mem_mark(FB_PHYS, FB_RESERVE, MemoryFirmwarePermanent);
	mem_mark(FW_PHYS, PS2_RAM_SIZE - FW_PHYS, MemoryFirmwarePermanent);
}

struct arc_memdesc *mem_next(struct arc_memdesc *cur)
{
	uint32_t i;
	if (!cur)
		return ndesc ? &desc[0] : 0;
	i = (uint32_t)(cur - desc) + 1;
	if (cur < desc || i > ndesc)
		return 0;
	return i < ndesc ? &desc[i] : 0;
}

void mem_dump(void)
{
	uint32_t i;
	for (i = 0; i < ndesc; i++)
		sio_printf("ARC: mem %08x-%08x %s\n", desc[i].base_page * PAGE,
			   (desc[i].base_page + desc[i].page_count) * PAGE - 1,
			   desc[i].type < 9 ? type_name[desc[i].type] : "?");
}
