/* Loader for raw MIPS COFF executables (machine 0x166, a.out optional header), plus their symbols. */
#include "fw.h"

#define NSYMS 4096
#define SYMPOOL 65536

struct sym {
	uint32_t addr, name;
};
static struct sym syms[NSYMS];
static uint32_t nsyms;
static char sympool[SYMPOOL];
static uint32_t sympool_used;
static uint32_t text_lo, text_hi;

static uint32_t le16(const uint8_t *p) { return p[0] | p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static arc_status readat(uint32_t fid, uint32_t off, void *buf, uint32_t len)
{
	struct arc_large o = {off, 0};
	uint32_t got;
	arc_status s = dev_seek(fid, &o, 0);
	if (s)
		return s;
	s = dev_read(fid, buf, len, &got);
	if (s)
		return s;
	return got == len ? ESUCCESS : EIO;
}

static int ram_range_ok(uint32_t va, uint32_t len)
{
	uint32_t p = PHYS(va);
	if ((va & 0xe0000000u) != 0x80000000u || p < 2 * PAGE || p + len > PS2_RAM_SIZE || p + len < p)
		return 0;
	return p + len <= FB_PHYS;
}

static int symcmp(const struct sym *a, const struct sym *b) { return a->addr < b->addr ? -1 : a->addr > b->addr; }

static void sym_sort(void)
{
	uint32_t i, j;
	for (i = 1; i < nsyms; i++) { /* insertion sort */
		struct sym t = syms[i];
		for (j = i; j > 0 && symcmp(&syms[j - 1], &t) > 0; j--)
			syms[j] = syms[j - 1];
		syms[j] = t;
	}
}

static uint8_t symbuf[0x18000] __attribute__((aligned(4)));

static void load_symbols(uint32_t fid, uint32_t off, uint32_t n, uint32_t filesize)
{
	uint32_t stroff = off + n * 18, i, strsz;
	nsyms = 0;
	sympool_used = 0;
	if (!off || stroff + 4 > filesize || filesize - off > sizeof(symbuf))
		return;
	if (readat(fid, off, symbuf, filesize - off))
		return;
	strsz = le32(symbuf + n * 18);
	if (n * 18 + strsz > filesize - off)
		return;
	for (i = 0; i < n; i += 1 + symbuf[i * 18 + 17]) {
		const uint8_t *e = symbuf + i * 18;
		uint32_t val = le32(e + 8), sect = le16(e + 12), scl = e[16], len;
		char name[64];
		if (!(sect > 0 && sect < 0x8000 && (scl == 2 || scl == 3 || scl == 6)))
			continue;
		if (le32(e) == 0) {
			uint32_t so = le32(e + 4);
			if (so >= strsz)
				continue;
			strlcpy_(name, (const char *)symbuf + n * 18 + so, sizeof(name));
		} else {
			memcpy(name, e, 8);
			name[8] = 0;
		}
		len = (uint32_t)strlen(name);
		if (name[0] && name[0] != '.' && name[0] != '$' &&
		    ((val >= text_lo && val < text_hi) || !strcmp(name, "BlLoaderBlock")) && nsyms < NSYMS &&
		    sympool_used + len + 1 <= SYMPOOL) {
			syms[nsyms].addr = val;
			syms[nsyms].name = sympool_used;
			memcpy(sympool + sympool_used, name, len + 1);
			sympool_used += len + 1;
			nsyms++;
		}
	}
	sym_sort();
}

const char *sym_lookup(uint32_t addr, uint32_t *off)
{
	uint32_t lo = 0, hi = nsyms;
	if (!nsyms || addr < text_lo || addr >= text_hi || addr < syms[0].addr)
		return 0;
	while (hi - lo > 1) {
		uint32_t m = (lo + hi) / 2;
		if (syms[m].addr <= addr)
			lo = m;
		else
			hi = m;
	}
	*off = addr - syms[lo].addr;
	return sympool + syms[lo].name;
}

uint32_t sym_find(const char *name)
{
	uint32_t i;
	for (i = 0; i < nsyms; i++)
		if (!strcmp(sympool + syms[i].name, name))
			return syms[i].addr;
	return 0;
}

arc_status coff_load(const char *path, struct coff_image *img)
{
	uint8_t fh[20], oh[56], sh[40];
	struct arc_fileinfo fi;
	uint32_t fid, nsec, ohsz, i, symoff, nsym, fsize;
	arc_status s = dev_open(path, 0, &fid);
	if (s)
		return s;
	dev_fileinfo(fid, &fi);
	fsize = fi.end.lo;
	s = readat(fid, 0, fh, 20);
	if (s)
		goto out;
	nsec = le16(fh + 2);
	symoff = le32(fh + 8);
	nsym = le32(fh + 12);
	ohsz = le16(fh + 16);
	if (le16(fh) != 0x166 || ohsz < 56 || nsec == 0 || nsec > 16) {
		s = ENOEXEC;
		goto out;
	}
	s = readat(fid, 20, oh, 56);
	if (s)
		goto out;
	if (le16(oh) != 0x107 && le16(oh) != 0x10b && le16(oh) != 0x108) {
		s = ENOEXEC;
		goto out;
	}
	img->entry = le32(oh + 16);
	img->gp = le32(oh + 52);
	img->low = 0xffffffffu;
	img->high = 0;
	text_lo = text_hi = 0;
	for (i = 0; i < nsec; i++) {
		uint32_t vsz, va, rsz, rptr, flags, msz;
		s = readat(fid, 20 + ohsz + 40 * i, sh, 40);
		if (s)
			goto out;
		vsz = le32(sh + 8);
		va = le32(sh + 12);
		rsz = le32(sh + 16);
		rptr = le32(sh + 20);
		flags = le32(sh + 36);
		msz = vsz > rsz ? vsz : rsz;
		if (!msz)
			continue;
		if (!ram_range_ok(va, msz)) {
			fw_printf("ARC: section %.8s at %08x size %x is outside free RAM\r\n", (const char *)sh, va, msz);
			s = ENOMEM;
			goto out;
		}
		if (rsz && rptr && !(flags & 0x80)) {
			s = readat(fid, rptr, PTR(va), rsz);
			if (s)
				goto out;
			if (msz > rsz)
				memset(PTR(va + rsz), 0, msz - rsz);
		} else {
			memset(PTR(va), 0, msz);
		}
		if (flags & 0x20) {
			text_lo = va;
			text_hi = va + msz;
		}
		if (va < img->low)
			img->low = va;
		if (va + msz > img->high)
			img->high = va + msz;
		TRACE("ARC: coff section %.8s va %08x size %x file %x+%x flags %x\n", (const char *)sh, va, msz, rptr,
		      rsz, flags);
	}
	load_symbols(fid, symoff, nsym, fsize);
	TRACE("ARC: coff %s entry %08x range %08x-%08x gp %08x, %u symbols\n", path, img->entry, img->low, img->high,
	      img->gp, nsyms);
	s = ESUCCESS;
out:
	dev_close(fid);
	return s;
}
