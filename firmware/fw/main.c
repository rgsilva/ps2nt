/* ps2arc firmware main: takes over from the launcher, sets up SIF and the IOP bridge, ARC, the
 * diagnostics, and boots OSLOADER. fw_restart() runs it again in place (ARC Reboot/Restart). */
#include "fw.h"
#include "sif.h"
#include "../../iop/ntbridge/ntbridge.h"
#include "../common/ps2nt.h"

struct bootinfo fw_bi;

#ifndef PS2ARC_PAUSE
#define PS2ARC_PAUSE 0
#endif
#ifndef PS2ARC_DIAG
#define PS2ARC_DIAG 0
#endif

#define NVRAM_SLOT 2
#define RESTART_MAGIC 0x54525352u /* "RSRT" */
#define DATA_MAX 0x8000

extern char _data_start[], _data_end[], _start[];

static struct {
	uint32_t magic, restarts;
	struct bootinfo bi;
	uint8_t data[DATA_MAX];
} persist __attribute__((section(".persist"), aligned(64)));

/* no NVRAM file: text-mode setup from the CD (as on an ARC machine) */
static const char env_default[] =
	"CONSOLEIN=multi(0)key(0)keyboard(0)\n"
	"CONSOLEOUT=multi(0)video(0)monitor(0)\n"
	"SYSTEMPARTITION=scsi(0)disk(0)rdisk(0)partition(1)\n"
	"OSLOADER=scsi(0)cdrom(1)fdisk(0)\\mips\\setupldr\n"
	"OSLOADPARTITION=scsi(0)cdrom(1)fdisk(0)\n"
	"OSLOADFILENAME=\\mips\n"
	"OSLOADOPTIONS=\n"
	"AUTOLOAD=YES\n"
	"COUNTDOWN=0\n"
	"FWSEARCHPATH=scsi(0)cdrom(1)fdisk(0)\n";

/* NVRAM file (bridge slot 2) */
static void load_nvram(void)
{
	static char buf[8192];
	uint64_t size;
	if (!br_present() || br_slot_size(NVRAM_SLOT, &size))
		return;
	if (size == 0 || size >= sizeof(buf)) {
		fw_diag("NVRAM: file has %u bytes: not used\r\n", (uint32_t)size);
		return;
	}
	if (br_read(NVRAM_SLOT, 0, buf, (uint32_t)size))
		return;
	env_load(buf, (uint32_t)size);
	fw_diag("NVRAM: %u bytes of environment from the NVRAM file\r\n", (uint32_t)size);
}

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static void diag_unit(const char *path, uint32_t unit)
{
	static uint8_t s[2048] __attribute__((aligned(64)));
	struct cfgnode *n = cfg_walk(path, 0);
	struct blkdev *d = n ? n->dev : 0;
	uint32_t mb, i;
	if (!d) {
		fw_diag("unit %u: none\r\n", unit);
		return;
	}
	mb = (uint32_t)((d->nsectors * d->sector_size) >> 20);
	if (d->sector_size == 2048) {
		if (d->read(d, 16, 1, s) || s[0] != 1 || memcmp(s + 1, "CD001", 5)) {
			fw_diag("unit %u: %s, %u MB, %u sectors of 2048: no ISO 9660 volume\r\n", unit, path, mb,
				(uint32_t)d->nsectors);
			return;
		}
		for (i = 71; i > 40 && s[i] == ' '; i--)
			;
		s[i + 1] = 0;
		fw_diag("unit %u: %s, CD-ROM %u MB, volume \"%s\"\r\n", unit, path, mb, (char *)s + 40);
		return;
	}
	if (d->read(d, 0, 1, s)) {
		fw_diag("unit %u: %s, %u MB: read of sector 0 FAILED\r\n", unit, path, mb);
		return;
	}
	fw_diag("unit %u: %s, disk %u MB (%u sectors), MBR %s signature %08x\r\n", unit, path, mb,
		(uint32_t)d->nsectors, s[510] == 0x55 && s[511] == 0xaa ? "ok" : "none", le32(s + 440));
	for (i = 0; i < 4 && s[510] == 0x55; i++) {
		const uint8_t *e = s + 446 + 16 * i;
		if (e[4])
			fw_diag("  partition %u: type %02x, start %u, %u MB\r\n", i + 1, e[4], le32(e + 8), le32(e + 12) >> 11);
	}
}

/* read throughput of one unit: len bytes from the start */
static void diag_speed(const char *path, uint32_t len)
{
	static uint8_t buf[0x10000] __attribute__((aligned(64)));
	struct cfgnode *n = cfg_walk(path, 0);
	struct blkdev *d = n ? n->dev : 0;
	uint32_t done = 0, dt, ss;
	uint64_t t0;
	if (!d)
		return;
	ss = d->sector_size;
	if ((uint64_t)len > d->nsectors * ss)
		len = (uint32_t)(d->nsectors * ss);
	t0 = fw_now64();
	while (done < len) {
		uint32_t k = len - done > sizeof(buf) ? sizeof(buf) : len - done;
		if (d->read(d, done / ss, k / ss, buf)) {
			fw_diag("speed %s: read error at %u\r\n", path, done);
			return;
		}
		done += k;
	}
	dt = fw_ms_since(t0);
	fw_diag("speed %s: %u KB in %u ms = %u KB/s (64 KB reads)\r\n", path, done >> 10, dt,
		dt ? (uint32_t)((uint64_t)(done >> 10) * 1000 / dt) : 0);
}

static void diagnostics(void)
{
	const char *v;
	fw_diag("ps2arc " __DATE__ " " __TIME__ "%s, launcher dir \"%s\", restart %u\r\n",
		PS2ARC_DIAG ? " (diagnostics build)" : "", fw_bi.bootdir, persist.restarts);
	cpu_bpe_report();
	video_report();
	if (sif.ready)
		fw_diag("SIF: IOP command buffer %08x, %u packets sent, %u received, server %08x buffer %08x\r\n",
			sif.iopbuf, sif.sent, sif.received, sif.server, sif.server_buf);
	else
		fw_diag("SIF: not set up (IOP command buffer %08x)\r\n", fw_bi.iop_cmdbuf);
	if (fw_bi.bflags & BI_F_DISKBAD)
		fw_diag("unit 0: DISK image refused by the bridge (see the launcher lines)\r\n");
	diag_unit("scsi(0)disk(0)rdisk(0)", 0);
	diag_unit("scsi(0)cdrom(1)fdisk(0)", 1);
	if (cfg_walk("scsi(0)cdrom(3)fdisk(0)", 0))
		diag_unit("scsi(0)cdrom(3)fdisk(0)", 3);
	if (cfg_walk("scsi(0)disk(4)fdisk(0)", 0))
		diag_unit("scsi(0)disk(4)fdisk(0)", 4);
	net_diag_line();
	snd_diag_line();
	fw_diag("keyboard: %s\r\n", !br_present() ? "no bridge: scripted input only" :
		(br_kbd_flags & 1) ? "USB keyboard driver open (nthid.irx)" : "USB keyboard driver not open");
	v = env_get("OSLOADER");
	fw_diag("boot: OSLOADER=%s\r\n", v ? v : "(none)");
}

static uint32_t kbps(uint32_t bytes, uint32_t ms)
{
	return ms ? (uint32_t)((uint64_t)(bytes >> 10) * 1000 / ms) : 0;
}

/* write and read speed in a scratch file next to the launcher (not inside the NT disk image).
   The file is made by 64 KB writes (each call short: a slow stick cannot time out one call);
   then pass 0 as the disk image goes (raw sectors when the bridge can), pass 1 file I/O. The data
   is checked; key bytes that came in meanwhile are counted (USB keyboard while the disk is busy). */
static void diag_write_speed(void)
{
	static uint8_t buf[0x10000] __attribute__((aligned(64)));
	uint32_t *w = (uint32_t *)buf, size = 4u << 20, pass, res, off, i, keys = 0, tm;
	uint64_t t0;
	uint64_t sz;
	int raw;
	char path[96];
	snprintf_(path, sizeof(path), "%sps2nt-speed.tmp", fw_bi.bootdir);
	if (br_open_slot(4, path, NTB_O_RDWR | NTB_O_CREATE | NTB_O_SCRATCH | NTB_O_NORAW, 0, &sz, &res, &raw)) {
		fw_diag("speed %s: cannot make the scratch file\r\n", path);
		return;
	}
	memset(buf, 0, sizeof(buf));
	t0 = fw_now64();
	for (off = 0; off < size; off += sizeof(buf)) {
		if (br_write(4, off, buf, sizeof(buf))) {
			fw_diag("speed %s: write error at %u KB while making it\r\n", path, off >> 10);
			br_close(4, 1);
			return;
		}
		while (br_kbd_byte() >= 0)
			keys++;
		if (fw_ms_since(t0) > 30000u) {
			/* new clusters through FatFs can be very slow on a stick (FAT updates over USB 1.1) */
			tm = fw_ms_since(t0);
			fw_diag("speed %s: made only %u KB in %u ms = %u KB/s (file I/O, new clusters): too slow, "
				"raw test skipped\r\n", path, (off + (uint32_t)sizeof(buf)) >> 10, tm,
				kbps(off + (uint32_t)sizeof(buf), tm));
			br_close(4, 1);
			return;
		}
		if (((off + sizeof(buf)) & 0xfffff) == 0)
			fw_printf("\r  making the scratch file: %u of %u KB", (off + (uint32_t)sizeof(buf)) >> 10, size >> 10);
	}
	tm = fw_ms_since(t0);
	fw_printf("\r");
	fw_diag("speed %s: made %u KB in %u ms = %u KB/s (file I/O, 64 KB calls), %u key bytes\r\n", path,
		size >> 10, tm, kbps(size, tm), keys);
	br_close(4, 0);
	for (pass = 0; pass < 2; pass++) {
		uint64_t tw = 0, tr = 0;
		uint32_t bad = 0;
		keys = 0;
		if (br_open_slot(4, path, NTB_O_RDWR | (pass ? NTB_O_NORAW : 0), 0, &sz, &res, &raw) || sz != size) {
			fw_diag("speed %s: cannot open the scratch file again\r\n", path);
			break;
		}
		for (off = 0; off < size && !bad; off += sizeof(buf)) {
			for (i = 0; i < sizeof(buf) / 4; i++)
				w[i] = off + i * 4 + pass;
			t0 = fw_now64();
			if (br_write(4, off, buf, sizeof(buf)))
				bad = 1;
			tw += fw_now64() - t0;
			while (br_kbd_byte() >= 0)
				keys++;
		}
		for (off = 0; off < size && !bad; off += sizeof(buf)) {
			t0 = fw_now64();
			if (br_read(4, off, buf, sizeof(buf)))
				bad = 2;
			tr += fw_now64() - t0;
			for (i = 0; i < sizeof(buf) / 4 && !bad; i++)
				if (w[i] != off + i * 4 + pass)
					bad = 3;
			while (br_kbd_byte() >= 0)
				keys++;
		}
		tw /= FW_COUNT_MS;
		tr /= FW_COUNT_MS;
		fw_diag("speed %s (%s): write %u KB/s, read %u KB/s (%u KB, 64 KB calls), data %s; "
			"%u key bytes meanwhile\r\n", path, raw ? "raw sectors" : "file I/O", kbps(size, tw), kbps(size, tr),
			size >> 10, bad == 0 ? "ok" : bad == 1 ? "WRITE ERROR" : bad == 2 ? "READ ERROR" : "DIFFERENT", keys);
		br_close(4, 0);
		if (!raw)
			break; /* no raw sectors on this device: pass 1 would be the same */
	}
	br_close(4, 1);
}

static void diag_mode(void)
{
	uint32_t s0, n = 0;
	diag_speed("scsi(0)cdrom(1)fdisk(0)", 4u << 20);
	diag_speed("scsi(0)disk(0)rdisk(0)", 1u << 20);
	diag_write_speed();
	net_diag();
	snd_diag();
	fb_bench();
	fw_diag("DIAG: video calibration screen (up to 120 s without input)\r\n");
	video_calibrate(120);
	fw_diag("DIAG: press keys on the USB keyboard: scan codes shown for 30 s\r\n");
	s0 = fw_reltime();
	while (fw_reltime() - s0 < 30) {
		int b = br_kbd_byte();
		if (b >= 0) {
			fw_printf("%02x ", b);
			if (++n % 16 == 0)
				fw_printf("\r\n");
		}
	}
	fw_diag("DIAG: %u key bytes; diagnostics done\r\n", n);
	br_stats();
	fw_halt("diagnostics build: NT not started");
}

/* the first entry of a multi-value ARC variable ("a;b;c") */
static void boot_selection(void)
{
	static const char *const vars[] = {"OSLOADER", "SYSTEMPARTITION", "OSLOADPARTITION", "OSLOADFILENAME",
					   "OSLOADOPTIONS", "LOADIDENTIFIER"};
	static char vals[6][256];
	uint32_t i;
	for (i = 0; i < 6; i++) {
		const char *v = env_get(vars[i]);
		const char *semi = v ? strchr(v, ';') : 0;
		uint32_t n;
		if (!semi)
			continue;
		n = (uint32_t)(semi - v);
		if (n >= sizeof(vals[0]))
			n = sizeof(vals[0]) - 1;
		memcpy(vals[i], v, n);
		vals[i][n] = 0;
		arc_boot_override(vars[i], vals[i]);
	}
}

static void set_script(void)
{
	static const char *const sk[] = {"PS2KEYS", "PS2KEYS2", "PS2KEYS3", "PS2KEYS4", "PS2KEYS5", "PS2KEYS6",
					 "PS2KEYS7", "PS2KEYS8", "PS2KEYS9"};
	static const char *const ok[] = {"PS2OSKEYS", "PS2OSKEYS2", "PS2OSKEYS3", "PS2OSKEYS4", "PS2OSKEYS5",
					 "PS2OSKEYS6", "PS2OSKEYS7", "PS2OSKEYS8", "PS2OSKEYS9"};
	const char *ldr = arc_boot_var("OSLOADER"), *k;
	const char *const *names = sk;
	uint32_t i, n;
	if (ldr) {
		n = (uint32_t)strlen(ldr);
		if (n >= 12 && !stricmp_(ldr + n - 12, "osloader.exe"))
			names = ok;
	}
	for (i = 0; i < 9 && (k = env_get(names[i])) != 0; i++)
		cons_set_keys(k);
}

void fw_main(const struct bootinfo *bi)
{
	uint32_t dlen = (uint32_t)(_data_end - _data_start);
	int restart = bi == &persist.bi && persist.magic == RESTART_MAGIC;
	cpu_bpe_off();
	if (!restart) {
		if (dlen <= DATA_MAX)
			memcpy(persist.data, _data_start, dlen);
		persist.magic = dlen <= DATA_MAX ? RESTART_MAGIC : 0;
		persist.restarts = 0;
	}
	if (bi && bi->magic == BOOTINFO_MAGIC && bi->size <= sizeof(fw_bi))
		memcpy(&fw_bi, bi, bi->size);
	sio_puts("\nARC: ps2arc firmware " __DATE__ " " __TIME__ "\n");
	if (fw_bi.magic != BOOTINFO_MAGIC) {
		sio_puts("ARC: bad boot info from the launcher\n");
		for (;;)
			;
	}
	if (!restart)
		memcpy(&persist.bi, &fw_bi, sizeof(fw_bi));
	else
		persist.restarts++;
	tlb_clear();
	exc_init();
	cons_init();
	fw_printf("\x9b" "1mps2arc\x9b" "0m ARC firmware for the PlayStation 2\r\n");
	sio_printf("ARC: firmware end %08x, Status %08x (launcher %08x), restart %u\n", U32(_end), read_status(),
		   fw_bi.ee_status, persist.restarts);
#if PS2ARC_PAUSE
	{
		uint32_t t0 = read_count(), n = 0;
		while (n < PS2ARC_PAUSE) /* screenshot pause */
			if (read_count() - t0 >= 294912000u) {
				t0 += 294912000u;
				n++;
			}
	}
#endif
#ifdef PS2ARC_TEST_PANIC
	__asm__ volatile("li $8, 0x12345678\n\tbreak 0x55");
#endif
	env_init();
	if (fw_bi.iop_cmdbuf) {
		if (sif_init(fw_bi.iop_cmdbuf))
			fw_diag("SIF: setup FAILED (IOP command buffer %08x)\r\n", fw_bi.iop_cmdbuf);
		else if (fw_bi.bflags & BI_F_BRIDGE)
			br_init();
	}
	mem_init();
	cfg_init();
	dev_init();
	env_load(env_default, sizeof(env_default) - 1);
	arc_init();
	load_nvram();
	br_configure();
	mouse_init();
	br_push_init();
	wd_init();
	stats_init();
	ntdev_init();
	net_init();
	snd_init();
	diagnostics();
	if (PS2ARC_DIAG || (fw_bi.bflags & BI_F_DIAG) || env_get("PS2DIAG"))
		diag_mode();
	if (fw_bi.bflags & BI_F_DISKBAD)
		fw_halt("the DISK image is unusable: NT not started");
	boot_selection();
	set_script();
	env_persist(br_present() && fw_bi.slot_size[NVRAM_SLOT] != 0xffffffffu);
	arc_boot();
}

/* ARC Reboot/Restart: quiet the devices, restore the initial .data, run the firmware again */
void fw_restart(const char *why)
{
	uint32_t dlen = (uint32_t)(_data_end - _data_start);
	write_status(read_status() & ~1u);
	fw_printf("\r\nARC: restart (%s)\r\n", why);
	sio_printf("ARC: restart (%s), restart %u\n", why, persist.restarts + 1);
	if (persist.magic != RESTART_MAGIC)
		fw_halt("restart: no copy of the initial data");
	stats_print(1);
	br_idle();
	cpu_restart_note();
	if (br_present()) {
		mouse_stats();
		br_stats();
		br_sync(0xff);
	}
	br_push_off();
	ntdev_quiesce();
	memcpy(_data_start, persist.data, dlen);
	flush_all();
	__asm__ volatile("move $4, %0\n\tjr %1\n\tnop" ::"r"(&persist.bi), "r"(_start) : "memory");
	for (;;)
		;
}
