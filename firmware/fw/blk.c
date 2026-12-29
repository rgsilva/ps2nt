/* Block devices: sector interface, byte access, MBR partitions. */
#include "fw.h"

static uint8_t bounce[2048] __attribute__((aligned(64)));

arc_status blk_rw(struct blkdev *d, uint64_t off, void *buf, uint32_t len, int write)
{
	uint8_t *p = buf;
	uint32_t ss = d->sector_size;
	while (len) {
		uint64_t lba = off / ss;
		uint32_t in = (uint32_t)(off % ss), n;
		if (in == 0 && len >= ss && (U32(p) & 3) == 0) {
			n = len / ss;
			if (n * ss > 0x10000)
				n = 0x10000 / ss;
			if ((write ? d->write(d, lba, n, p) : d->read(d, lba, n, p)) != 0)
				return EIO;
			n *= ss;
		} else {
			n = ss - in;
			if (n > len)
				n = len;
			if (d->read(d, lba, 1, bounce) != 0)
				return EIO;
			if (write) {
				memcpy(bounce + in, p, n);
				if (d->write(d, lba, 1, bounce) != 0)
					return EIO;
			} else {
				memcpy(p, bounce + in, n);
			}
		}
		p += n;
		off += n;
		len -= n;
	}
	return ESUCCESS;
}

static uint32_t le32(const uint8_t *p)
{
	return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

/* ARC/NT partition numbering: 1.. = the used primary entries in table order (extended entries
   not counted), then the logical partitions of the extended chain; 0 = whole disk */
arc_status blk_partition(struct blkdev *d, uint32_t n, uint64_t *off, uint64_t *size)
{
	uint8_t mbr[512];
	uint32_t i, ext = 0, idx = 0, k = 0, cur;
	if (n == 0) {
		*off = 0;
		*size = d->nsectors * d->sector_size;
		return ESUCCESS;
	}
	if (d->sector_size != 512 || d->read(d, 0, 1, mbr) || mbr[510] != 0x55 || mbr[511] != 0xaa)
		return ENODEV;
	for (i = 0; i < 4; i++) {
		const uint8_t *e = mbr + 446 + 16 * i;
		if (e[4] == 0x05 || e[4] == 0x0f) {
			ext = ext ? ext : le32(e + 8);
			continue;
		}
		if (e[4] == 0)
			continue;
		if (++k == n) {
			*off = (uint64_t)le32(e + 8) * 512;
			*size = (uint64_t)le32(e + 12) * 512;
			return ESUCCESS;
		}
	}
	/* logical partitions in the extended chain (EBR: entry 0 = the partition, relative to the
	   EBR; entry 1 = the next EBR, relative to the extended partition) */
	for (cur = ext; ext && idx < 64; idx++) {
		const uint8_t *e;
		if (d->read(d, cur, 1, mbr) || mbr[510] != 0x55 || mbr[511] != 0xaa)
			return ENODEV;
		e = mbr + 446;
		if (e[4] && ++k == n) {
			*off = ((uint64_t)cur + le32(e + 8)) * 512;
			*size = (uint64_t)le32(e + 12) * 512;
			return ESUCCESS;
		}
		if (mbr[446 + 16 + 4] == 0)
			break;
		cur = ext + le32(mbr + 446 + 16 + 8);
	}
	return ENODEV;
}
