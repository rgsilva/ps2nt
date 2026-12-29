/* ARC file table: console, disk/partition devices, read-only FAT files. */
#include "fw.h"
#include "sif.h"

#define NFILES 16
enum { F_FREE, F_CONIN, F_CONOUT, F_DISK, F_FILE };

struct file {
	uint32_t kind, mode;
	struct cfgnode *node;
	struct blkdev *dev;
	uint64_t base, size, pos;
	struct fatfs fs;
	struct fatfile ff;
	uint32_t iso;   /* F_FILE: contiguous ISO 9660 extent at base */
	char name[96];
};

static struct file files[NFILES];

void dev_init(void)
{
	memset(files, 0, sizeof(files));
	files[0].kind = F_CONIN;
	strlcpy_(files[0].name, "(console in)", sizeof(files[0].name));
	files[1].kind = F_CONOUT;
	strlcpy_(files[1].name, "(console out)", sizeof(files[1].name));
}

static struct file *get(uint32_t fid)
{
	if (fid >= NFILES || files[fid].kind == F_FREE)
		return 0;
	return &files[fid];
}

const char *dev_name(uint32_t fid)
{
	struct file *f = get(fid);
	return f ? f->name : "(bad fid)";
}

arc_status dev_open(const char *path, uint32_t mode, uint32_t *fid)
{
	const char *rest;
	struct cfgnode *n = cfg_walk(path, &rest);
	struct file *f = 0;
	uint32_t i, t;
	arc_status s;
	if (!n)
		return ENODEV;
	for (i = 2; i < NFILES; i++)
		if (files[i].kind == F_FREE) {
			f = &files[i];
			break;
		}
	if (!f)
		return EMFILE;
	memset(f, 0, sizeof(*f));
	f->node = n;
	f->mode = mode;
	strlcpy_(f->name, path, sizeof(f->name));
	t = n->c.type;
	if (t == MonitorPeripheral || t == DisplayController) {
		f->kind = F_CONOUT;
	} else if (t == KeyboardPeripheral || t == KeyboardController) {
		f->kind = F_CONIN;
	} else if ((t == DiskPeripheral || t == FloppyDiskPeripheral) && n->dev) {
		uint32_t part = 0;
		f->dev = n->dev;
		if (!strnicmp_(rest, "partition(", 10)) {
			part = strtou_(rest + 10, &rest, 10);
			if (*rest != ')')
				return ENODEV;
			rest++;
		}
		s = blk_partition(f->dev, part, &f->base, &f->size);
		if (s)
			return s;
		if ((*rest == '\\' || *rest == '/') && f->dev->sector_size == 2048) {
			uint32_t sz;
			if (mode != 0 && mode != 7)
				return EROFS;
			s = iso_open(f->dev, rest, &f->base, &sz);
			if (s)
				return s;
			f->kind = F_FILE;
			f->iso = 1;
			f->size = sz;
		} else if (*rest == '\\' || *rest == '/') {
			if (mode != 0 && mode != 7)
				return EROFS;
			s = fat_mount(&f->fs, f->dev, f->base, f->size);
			if (s)
				return s;
			s = fat_open(&f->fs, rest, &f->ff);
			if (s)
				return s;
			f->kind = F_FILE;
			f->base = 0;
			f->size = f->ff.size;
		} else if (*rest) {
			return ENODEV;
		} else {
			f->kind = F_DISK;
		}
	} else {
		return ENODEV;
	}
	*fid = (uint32_t)(f - files);
	return ESUCCESS;
}

arc_status dev_close(uint32_t fid)
{
	struct file *f = get(fid);
	if (!f)
		return EBADF;
	if (fid > 1)
		f->kind = F_FREE;
	return ESUCCESS;
}

arc_status dev_read(uint32_t fid, void *buf, uint32_t len, uint32_t *count)
{
	struct file *f = get(fid);
	arc_status s;
	*count = 0;
	if (!f)
		return EBADF;
	switch (f->kind) {
	case F_CONIN: {
		static int warned;
		uint32_t n = 0;
		while (n < len) {
			n += cons_read((char *)buf + n, len - n);
			if (n < len && !warned && cons_script_done() && !br_present()) {
				warned = 1;
				fw_printf("\r\nARC: the loader waits for keyboard input; no keyboard in this firmware stage.\r\n");
				sio_puts("ARC: STOP: console input wanted, scripted input is empty: waiting forever\n");
			}
		}
		*count = n;
		return ESUCCESS;
	}
	case F_DISK:
	case F_FILE: {
		uint32_t n = len, got = 0;
		if (f->pos >= f->size)
			return ESUCCESS;
		if (f->pos + n > f->size)
			n = (uint32_t)(f->size - f->pos);
		if (f->kind == F_DISK || f->iso) {
			s = blk_rw(f->dev, f->base + f->pos, buf, n, 0);
			got = s ? 0 : n;
		} else {
			s = fat_read(&f->ff, (uint32_t)f->pos, buf, n, &got);
		}
		f->pos += got;
		*count = got;
		return s;
	}
	default:
		return EACCES;
	}
}

arc_status dev_write(uint32_t fid, const void *buf, uint32_t len, uint32_t *count)
{
	struct file *f = get(fid);
	arc_status s;
	*count = 0;
	if (!f)
		return EBADF;
	switch (f->kind) {
	case F_CONOUT:
		cons_write(buf, len);
		*count = len;
		return ESUCCESS;
	case F_DISK: {
		uint32_t n = len;
		if (f->pos >= f->size)
			return ENOSPC;
		if (f->pos + n > f->size)
			n = (uint32_t)(f->size - f->pos);
		s = blk_rw(f->dev, f->base + f->pos, (void *)buf, n, 1);
		if (s)
			return s;
		f->pos += n;
		*count = n;
		return ESUCCESS;
	}
	default:
		return EACCES;
	}
}

arc_status dev_seek(uint32_t fid, struct arc_large *off, uint32_t mode)
{
	struct file *f = get(fid);
	uint64_t o = (uint64_t)off->hi << 32 | off->lo;
	if (!f)
		return EBADF;
	if (f->kind != F_DISK && f->kind != F_FILE)
		return ESUCCESS;
	if (mode == 0)
		f->pos = o;
	else if (mode == 1)
		f->pos += o;
	else
		return EINVAL;
	return ESUCCESS;
}

arc_status dev_readstatus(uint32_t fid)
{
	struct file *f = get(fid);
	if (!f)
		return EBADF;
	if (f->kind == F_CONIN)
		return cons_avail() ? ESUCCESS : EAGAIN;
	if (f->kind == F_DISK || f->kind == F_FILE)
		return f->pos < f->size ? ESUCCESS : EAGAIN;
	return EACCES;
}

arc_status dev_fileinfo(uint32_t fid, struct arc_fileinfo *fi)
{
	struct file *f = get(fid);
	uint64_t a, b;
	if (!f)
		return EBADF;
	memset(fi, 0, sizeof(*fi));
	if (f->kind == F_DISK) {
		a = f->base;
		b = f->base + f->size;
		fi->type = DiskPeripheral;
	} else if (f->kind == F_FILE) {
		a = 0;
		b = f->size;
		fi->type = DiskPeripheral;
		fi->attributes = 0x01; /* read-only */
		{
			const char *p = strrchr(f->name, '\\');
			strlcpy_(fi->name, p ? p + 1 : f->name, sizeof(fi->name));
			fi->name_len = (uint32_t)strlen(fi->name);
		}
	} else {
		return EINVAL;
	}
	fi->start.lo = (uint32_t)a;
	fi->start.hi = (uint32_t)(a >> 32);
	fi->end.lo = (uint32_t)b;
	fi->end.hi = (uint32_t)(b >> 32);
	fi->pos.lo = (uint32_t)f->pos;
	fi->pos.hi = (uint32_t)(f->pos >> 32);
	return ESUCCESS;
}
