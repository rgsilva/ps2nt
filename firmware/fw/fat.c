/* Read-only FAT12/16/32 reader (8.3 names). Used to load the OS loader and the environment file. */
#include "fw.h"

static uint32_t le16(const uint8_t *p) { return p[0] | p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static arc_status rd(struct fatfs *fs, uint64_t off, void *buf, uint32_t len)
{
	return blk_rw(fs->dev, fs->base + off, buf, len, 0);
}

arc_status fat_mount(struct fatfs *fs, struct blkdev *dev, uint64_t base, uint64_t size)
{
	uint8_t b[512];
	uint32_t datasec;
	memset(fs, 0, sizeof(*fs));
	fs->dev = dev;
	fs->base = base;
	if (rd(fs, 0, b, 512) || b[510] != 0x55 || b[511] != 0xaa)
		return EIO;
	fs->bps = le16(b + 11);
	fs->spc = b[13];
	fs->rsvd = le16(b + 14);
	fs->nfats = b[16];
	fs->rootents = le16(b + 17);
	fs->totsec = le16(b + 19) ? le16(b + 19) : le32(b + 32);
	fs->fatsz = le16(b + 22) ? le16(b + 22) : le32(b + 36);
	if (fs->bps != 512 || !fs->spc || !fs->nfats || (uint64_t)fs->totsec * 512 > size)
		return EIO;
	fs->fatstart = fs->rsvd;
	fs->rootstart = fs->fatstart + fs->nfats * fs->fatsz;
	fs->datastart = fs->rootstart + (fs->rootents * 32 + 511) / 512;
	datasec = fs->totsec - fs->datastart;
	fs->nclusters = datasec / fs->spc;
	fs->type = fs->nclusters < 4085 ? 12 : fs->nclusters < 65525 ? 16 : 32;
	if (fs->type == 32)
		fs->root_clus = le32(b + 44);
	return ESUCCESS;
}

static uint32_t next_clus(struct fatfs *fs, uint32_t c)
{
	uint8_t v[4] = {0, 0, 0, 0};
	uint64_t fat = (uint64_t)fs->fatstart * 512;
	if (fs->type == 12) {
		uint32_t o = c + c / 2, x;
		if (rd(fs, fat + o, v, 2))
			return 0xfffffff;
		x = le16(v);
		x = (c & 1) ? x >> 4 : x & 0xfff;
		return x >= 0xff8 ? 0xfffffff : x;
	}
	if (fs->type == 16) {
		if (rd(fs, fat + c * 2, v, 2))
			return 0xfffffff;
		return le16(v) >= 0xfff8 ? 0xfffffff : le16(v);
	}
	if (rd(fs, fat + c * 4, v, 4))
		return 0xfffffff;
	c = le32(v) & 0x0fffffff;
	return c >= 0x0ffffff8 ? 0xfffffff : c;
}

static uint64_t clus_off(struct fatfs *fs, uint32_t c)
{
	return ((uint64_t)fs->datastart + (uint64_t)(c - 2) * fs->spc) * 512;
}

arc_status fat_read(struct fatfile *f, uint32_t off, void *buf, uint32_t len, uint32_t *got)
{
	struct fatfs *fs = f->fs;
	uint32_t cs = fs->spc * 512, done = 0;
	uint8_t *p = buf;
	*got = 0;
	if (off >= f->size)
		return ESUCCESS;
	if (len > f->size - off)
		len = f->size - off;
	if (f->first_clus == 0) /* FAT12/16 root directory */
		return EINVAL;
	if (f->cur_idx > off / cs || f->cur_clus == 0) {
		f->cur_clus = f->first_clus;
		f->cur_idx = 0;
	}
	while (f->cur_idx < off / cs) {
		f->cur_clus = next_clus(fs, f->cur_clus);
		f->cur_idx++;
		if (f->cur_clus < 2 || f->cur_clus >= 0xffffff0)
			return EIO;
	}
	while (done < len) {
		uint32_t in = (off + done) % cs, n = cs - in;
		if (n > len - done)
			n = len - done;
		if (rd(fs, clus_off(fs, f->cur_clus) + in, p + done, n))
			return EIO;
		done += n;
		if (in + n == cs && done < len) {
			f->cur_clus = next_clus(fs, f->cur_clus);
			f->cur_idx++;
			if (f->cur_clus < 2 || f->cur_clus >= 0xffffff0)
				return EIO;
		}
	}
	*got = done;
	return ESUCCESS;
}

/* "name.ext" -> 11-byte directory form; 0 if not a valid 8.3 name */
static int to83(const char *s, uint32_t len, char out[11])
{
	uint32_t i = 0, o = 0;
	memset(out, ' ', 11);
	for (; i < len && s[i] != '.'; i++) {
		if (o >= 8)
			return 0;
		out[o++] = (char)toupper_(s[i]);
	}
	if (i < len) {
		o = 8;
		for (i++; i < len; i++) {
			if (o >= 11)
				return 0;
			out[o++] = (char)toupper_(s[i]);
		}
	}
	return 1;
}

/* finds name in directory dir (cluster, 0 = FAT12/16 root) */
static arc_status lookup(struct fatfs *fs, uint32_t dir, const char n83[11], uint8_t ent[32])
{
	uint32_t i;
	if (dir == 0) {
		for (i = 0; i < fs->rootents; i++) {
			if (rd(fs, (uint64_t)fs->rootstart * 512 + i * 32, ent, 32))
				return EIO;
			if (ent[0] == 0)
				return ENOENT;
			if (ent[0] != 0xe5 && !(ent[11] & 0x08) && !memcmp(ent, n83, 11))
				return ESUCCESS;
		}
		return ENOENT;
	}
	while (dir >= 2 && dir < 0xffffff0) {
		uint32_t per = fs->spc * 512 / 32;
		for (i = 0; i < per; i++) {
			if (rd(fs, clus_off(fs, dir) + i * 32, ent, 32))
				return EIO;
			if (ent[0] == 0)
				return ENOENT;
			if (ent[0] != 0xe5 && !(ent[11] & 0x08) && !memcmp(ent, n83, 11))
				return ESUCCESS;
		}
		dir = next_clus(fs, dir);
	}
	return ENOENT;
}

arc_status fat_open(struct fatfs *fs, const char *path, struct fatfile *f)
{
	uint32_t dir = fs->type == 32 ? fs->root_clus : 0;
	uint8_t ent[32];
	const char *p = path;
	memset(f, 0, sizeof(*f));
	f->fs = fs;
	while (*p == '\\' || *p == '/')
		p++;
	if (!*p)
		return EISDIR;
	for (;;) {
		const char *q = p;
		char n83[11];
		arc_status s;
		while (*q && *q != '\\' && *q != '/')
			q++;
		if (!to83(p, (uint32_t)(q - p), n83))
			return ENOENT;
		s = lookup(fs, dir, n83, ent);
		if (s)
			return s;
		dir = le16(ent + 26) | (fs->type == 32 ? le16(ent + 20) << 16 : 0);
		while (*q == '\\' || *q == '/')
			q++;
		if (!*q)
			break;
		if (!(ent[11] & 0x10))
			return ENOTDIR;
		p = q;
	}
	if (ent[11] & 0x10)
		return EISDIR;
	f->first_clus = dir;
	f->size = le32(ent + 28);
	f->attr = ent[11];
	return ESUCCESS;
}
