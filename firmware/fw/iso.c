/* ISO 9660 file lookup for the firmware (loads \MIPS\SETUPLDR from the CD-ROM unit). Names are
 * compared without case and without the ";1" version; directories are read from the PVD root. */
#include "fw.h"

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static uint8_t sec[2048] __attribute__((aligned(64)));

static int name_eq(const uint8_t *id, uint32_t idlen, const char *s, uint32_t n)
{
	uint32_t i;
	for (i = 0; i < idlen; i++)
		if (id[i] == ';') {
			idlen = i;
			break;
		}
	if (idlen && id[idlen - 1] == '.')
		idlen--;
	if (idlen != n)
		return 0;
	for (i = 0; i < n; i++)
		if (toupper_(id[i]) != toupper_(s[i]))
			return 0;
	return 1;
}

/* finds s[0..n) in the directory extent (lba, size); returns the record data */
static arc_status lookup(struct blkdev *dev, uint32_t lba, uint32_t size, const char *s, uint32_t n,
			 uint32_t *rlba, uint32_t *rsize, uint32_t *isdir)
{
	uint32_t done = 0;
	while (done < size) {
		uint32_t o = 0;
		if (blk_rw(dev, (uint64_t)(lba + done / 2048) * 2048, sec, 2048, 0))
			return EIO;
		while (o < 2048) {
			const uint8_t *r = sec + o;
			uint32_t len = r[0];
			if (len == 0)
				break;
			if (len >= 34 && name_eq(r + 33, r[32], s, n)) {
				*rlba = le32(r + 2);
				*rsize = le32(r + 10);
				*isdir = (r[25] & 2) != 0;
				return ESUCCESS;
			}
			o += len;
		}
		done += 2048;
	}
	return ENOENT;
}

arc_status iso_open(struct blkdev *dev, const char *path, uint64_t *off, uint32_t *size)
{
	uint32_t lba, sz, isdir = 1;
	const char *p = path;
	arc_status s;
	if (dev->sector_size != 2048)
		return ENODEV;
	if (blk_rw(dev, 16 * 2048, sec, 2048, 0))
		return EIO;
	if (sec[0] != 1 || memcmp(sec + 1, "CD001", 5))
		return ENODEV;
	lba = le32(sec + 156 + 2);
	sz = le32(sec + 156 + 10);
	for (;;) {
		const char *q;
		while (*p == '\\' || *p == '/')
			p++;
		if (!*p)
			break;
		if (!isdir)
			return ENOTDIR;
		for (q = p; *q && *q != '\\' && *q != '/'; q++)
			;
		s = lookup(dev, lba, sz, p, (uint32_t)(q - p), &lba, &sz, &isdir);
		if (s)
			return s;
		p = q;
	}
	if (isdir)
		return EISDIR;
	*off = (uint64_t)lba * 2048;
	*size = sz;
	return ESUCCESS;
}
