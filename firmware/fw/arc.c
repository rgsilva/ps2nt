/* ARC firmware interface: System Parameter Block, firmware vector entries, program loading. */
#include "fw.h"
#include "sif.h"
#include "../common/ps2nt.h"

static const char *const fv_name[FV_COUNT] = {
	"Load", "Invoke", "Execute", "Halt", "PowerDown", "Restart", "Reboot", "EnterInteractiveMode",
	"Reserved1", "GetPeer", "GetChild", "GetParent", "GetConfigurationData", "AddChild", "DeleteComponent",
	"GetComponent", "SaveConfiguration", "GetSystemId", "GetMemoryDescriptor", "Reserved2", "GetTime",
	"GetRelativeTime", "GetDirectoryEntry", "Open", "Close", "Read", "GetReadStatus", "Write", "Seek",
	"Mount", "GetEnvironmentVariable", "SetEnvironmentVariable", "GetFileInformation",
	"SetFileInformation", "FlushAllCaches", "TestUnicodeCharacter", "GetDisplayStatus",
};

static uint32_t ncalls[FV_COUNT];
static uint64_t ticks;
static uint32_t last_count;

#define COUNT_HZ 294912000u

uint64_t fw_now64(void)
{
	uint32_t s, c;
	uint64_t t;
	/* interrupts off: an interrupt between the read and the update would count a wrap */
	__asm__ volatile("mfc0 %0, $12" : "=r"(s));
	__asm__ volatile("mtc0 %0, $12\n\tsync.p" ::"r"(s & ~1u) : "memory");
	c = read_count();
	ticks += (uint32_t)(c - last_count);
	last_count = c;
	t = ticks;
	if (s & 1u) {
		__asm__ volatile("mfc0 %0, $12" : "=r"(c));
		__asm__ volatile("mtc0 %0, $12\n\tsync.p" ::"r"(c | 1u) : "memory");
	}
	return t;
}

static uint64_t now_ticks(void)
{
	return fw_now64();
}

uint32_t fw_reltime(void)
{
	return (uint32_t)(now_ticks() / COUNT_HZ);
}

void fw_halt(const char *why)
{
	static int in;
	if (!in && br_present()) {
		in = 1;
		stats_print(1);
		br_idle();
		mouse_stats();
		br_stats();
		br_sync(0xff);
	}
	fw_printf("\r\nARC: system halted (%s).\r\n", why);
	sio_printf("ARC: STOP: halt (%s)\n", why);
	write_status(read_status() & ~1u);
	for (;;)
		;
}

/* the normal ends (Halt, PowerDown, EnterInteractiveMode): with the NT picture on, GS memory
   black and the halt message on a new console; else (loader text on the screen) as fw_halt */
void fw_halt_black(const char *why)
{
	if (fb_on) {
		ntdev_gs_black();
		video_width(640);
		cons_init();
	}
	fw_halt(why);
}

static __attribute__((unused)) const char *cname(struct arc_component *c)
{
	static char buf[4][48];
	static int k;
	struct cfgnode *n = c ? cfg_node(c) : 0;
	char *b = buf[k++ & 3];
	if (!c)
		return "NULL";
	if (!n)
		snprintf_(b, 48, "%p(?)", c);
	else
		snprintf_(b, 48, "%s(%u)\"%s\"", cfg_mnemonic(n->c.type), n->c.key, n->c.ident ? (char *)PTR(n->c.ident) : "");
	return b;
}

static arc_status unimpl(uint32_t idx)
{
	ncalls[idx]++;
	sio_printf("ARC> [%u] %s: not implemented, returns EINVAL\n", idx, fv_name[idx]);
	return EINVAL;
}

/* ---- program loading ---- */

static uint32_t loaded_low, loaded_high;

static arc_status do_load(const char *path, struct coff_image *img)
{
	arc_status s = coff_load(path, img);
	if (s)
		return s;
	if (loaded_high > loaded_low)
		mem_mark(PHYS(loaded_low), loaded_high - loaded_low, MemoryFree);
	loaded_low = img->low;
	loaded_high = img->high;
	mem_mark(PHYS(img->low), img->high - img->low, MemoryLoadedProgram);
	flush_all();
	return ESUCCESS;
}

static arc_status do_invoke(uint32_t entry, uint32_t sp, uint32_t argc, uint32_t argv, uint32_t envp)
{
	uint32_t r;
	TRACE("ARC: invoke %08x sp %08x argc %u\n", entry, sp, argc);
	r = call_o32(entry, sp, argc, argv, envp);
	sio_printf("ARC: program at %08x returned %u\n", entry, r);
	return r;
}

arc_status arc_fv_0(const char *path, uint32_t top, uint32_t *entry, uint32_t *low)
{
	struct coff_image img;
	arc_status s;
	(void)top;
	ncalls[0]++;
	s = do_load(path, &img);
	if (!s) {
		*entry = img.entry;
		*low = img.low;
	}
	TRACE("ARC> [0] Load(\"%s\", %08x) = %u entry %08x\n", path, top, s, s ? 0 : img.entry);
	return s;
}

arc_status arc_fv_1(uint32_t entry, uint32_t sp, uint32_t argc, uint32_t argv, uint32_t envp)
{
	ncalls[1]++;
	TRACE("ARC> [1] Invoke(%08x, %08x, %u, %08x, %08x)\n", entry, sp, argc, argv, envp);
	return do_invoke(entry, sp, argc, argv, envp);
}

arc_status arc_fv_2(const char *path, uint32_t argc, uint32_t argv, uint32_t envp)
{
	struct coff_image img;
	arc_status s;
	ncalls[2]++;
	TRACE("ARC> [2] Execute(\"%s\", %u)\n", path, argc);
	s = do_load(path, &img);
	if (s)
		return s;
	return do_invoke(img.entry, 0, argc, argv, envp);
}

void arc_fv_3(void) { ncalls[3]++; sio_puts("ARC> [3] Halt()\n"); fw_halt_black("Halt"); }
void arc_fv_4(void) { ncalls[4]++; sio_puts("ARC> [4] PowerDown()\n"); fw_halt_black("PowerDown"); }
void arc_fv_5(void) { ncalls[5]++; sio_puts("ARC> [5] Restart()\n"); fw_restart("Restart"); }
void arc_fv_6(void) { ncalls[6]++; sio_puts("ARC> [6] Reboot()\n"); fw_restart("Reboot"); }
void arc_fv_7(void) { ncalls[7]++; sio_puts("ARC> [7] EnterInteractiveMode()\n"); fw_halt_black("EnterInteractiveMode"); }
arc_status arc_fv_8(void) { return unimpl(8); }

struct arc_component *arc_fv_9(struct arc_component *c)
{
	struct cfgnode *n = cfg_node(c);
	struct arc_component *r = n && n->peer ? &n->peer->c : 0;
	ncalls[9]++;
	TRACE("ARC> [9] GetPeer(%s) = %s\n", cname(c), cname(r));
	return r;
}

struct arc_component *arc_fv_10(struct arc_component *c)
{
	struct cfgnode *n = c ? cfg_node(c) : 0;
	struct arc_component *r;
	ncalls[10]++;
	if (!c)
		r = &cfg_root()->c;
	else
		r = n && n->child ? &n->child->c : 0;
	TRACE("ARC> [10] GetChild(%s) = %s\n", cname(c), cname(r));
	return r;
}

struct arc_component *arc_fv_11(struct arc_component *c)
{
	struct cfgnode *n = cfg_node(c);
	struct arc_component *r = n && n->parent ? &n->parent->c : 0;
	ncalls[11]++;
	TRACE("ARC> [11] GetParent(%s) = %s\n", cname(c), cname(r));
	return r;
}

arc_status arc_fv_12(void *buf, struct arc_component *c)
{
	struct cfgnode *n = cfg_node(c);
	arc_status s = EINVAL;
	ncalls[12]++;
	if (n && n->data && n->c.config_len) {
		memcpy(buf, n->data, n->c.config_len);
		s = ESUCCESS;
	}
	TRACE("ARC> [12] GetConfigurationData(%p, %s) = %u\n", buf, cname(c), s);
	return s;
}

struct arc_component *arc_fv_13(struct arc_component *c, struct arc_component *tmpl, void *data)
{
	(void)c; (void)tmpl; (void)data;
	unimpl(13);
	return 0;
}

arc_status arc_fv_14(struct arc_component *c) { (void)c; return unimpl(14); }

struct arc_component *arc_fv_15(const char *path)
{
	struct cfgnode *n = cfg_walk(path, 0);
	ncalls[15]++;
	TRACE("ARC> [15] GetComponent(\"%s\") = %s\n", path, cname(n ? &n->c : 0));
	return n ? &n->c : 0;
}

arc_status arc_fv_16(void) { ncalls[16]++; TRACE("ARC> [16] SaveConfiguration() = 0\n"); return ESUCCESS; }

struct arc_system_id *arc_fv_17(void)
{
	static struct arc_system_id id = {{'S', 'O', 'N', 'Y', 0, 0, 0, 0}, {'P', 'S', '2', 0, 0, 0, 0, 0}};
	ncalls[17]++;
	TRACE("ARC> [17] GetSystemId()\n");
	return &id;
}

struct arc_memdesc *arc_fv_18(struct arc_memdesc *cur)
{
	struct arc_memdesc *r = mem_next(cur);
	ncalls[18]++;
	if (r)
		TRACE("ARC> [18] GetMemoryDescriptor(%p) = %p {type %u, page %x, count %x}\n", cur, r, r->type,
		      r->base_page, r->page_count);
	else
		TRACE("ARC> [18] GetMemoryDescriptor(%p) = NULL\n", cur);
	return r;
}

arc_status arc_fv_19(void) { return unimpl(19); }

struct arc_time *arc_fv_20(void)
{
	static struct arc_time t;
	uint32_t s = fw_reltime();
	t.year = 2026;
	t.month = 12;
	t.day = 24;
	t.hour = 12 + (int16_t)(s / 3600 % 12);
	t.minute = (int16_t)(s / 60 % 60);
	t.second = (int16_t)(s % 60);
	t.ms = 0;
	t.weekday = 4;
	ncalls[20]++;
	TRACE("ARC> [20] GetTime() = %d-%02d-%02d %02d:%02d:%02d\n", t.year, t.month, t.day, t.hour, t.minute,
	      t.second);
	return &t;
}

uint32_t arc_fv_21(void)
{
	static uint32_t last = 0xffffffffu;
	uint32_t s = fw_reltime();
	ncalls[21]++;
	if (s != last) /* trace only changes */
		TRACE("ARC> [21] GetRelativeTime() = %u (call %u)\n", s, ncalls[21]);
	last = s;
	return s;
}

arc_status arc_fv_22(uint32_t fid, void *buf, uint32_t n, uint32_t *count)
{
	(void)fid; (void)buf; (void)n;
	*count = 0;
	return unimpl(22);
}

arc_status arc_fv_23(const char *path, uint32_t mode, uint32_t *fid)
{
	arc_status s = dev_open(path, mode, fid);
	ncalls[23]++;
	TRACE("ARC> [23] Open(\"%s\", %u) = %u fid %u\n", path, mode, s, s ? 0xffffffffu : *fid);
	return s;
}

arc_status arc_fv_24(uint32_t fid)
{
	arc_status s;
	ncalls[24]++;
	TRACE("ARC> [24] Close(%u %s)", fid, dev_name(fid));
	s = dev_close(fid);
	TRACE(" = %u\n", s);
	return s;
}

static uint32_t read_trace_count;

arc_status arc_fv_25(uint32_t fid, void *buf, uint32_t n, uint32_t *count)
{
	arc_status s = dev_read(fid, buf, n, count);
	ncalls[25]++;
	if (fid > 1 || ARCTRACE > 1)
		TRACE("ARC> [25] Read(%u, %p, %x) = %u count %x\n", fid, buf, n, s, *count);
	else if (read_trace_count++ < 64)
		TRACE("ARC> [25] Read(%u, %p, %x) = %u count %x\n", fid, buf, n, s, *count);
	return s;
}

arc_status arc_fv_26(uint32_t fid)
{
	static uint32_t last_fid = 0xffffffffu, last_s, reps;
	arc_status s = dev_readstatus(fid);
	ncalls[26]++;
	if (fid != last_fid || s != last_s || reps < 4)
		TRACE("ARC> [26] GetReadStatus(%u) = %u\n", fid, s);
	reps = (fid == last_fid && s == last_s) ? reps + 1 : 0;
	last_fid = fid;
	last_s = s;
	return s;
}

arc_status arc_fv_27(uint32_t fid, const void *buf, uint32_t n, uint32_t *count)
{
	arc_status s = dev_write(fid, buf, n, count);
	ncalls[27]++;
#if ARCTRACE
	if (fid <= 1 || dev_name(fid)[0] == 'm') {
		char tmp[72];
		uint32_t i, k = 0;
		for (i = 0; i < n && k < sizeof(tmp) - 5; i++) {
			uint8_t c = ((const uint8_t *)buf)[i];
			if (c >= 0x20 && c < 0x7f && c != '\\') {
				tmp[k++] = (char)c;
			} else {
				k += (uint32_t)snprintf_(tmp + k, sizeof(tmp) - k, "\\%02x", c);
			}
		}
		tmp[k] = 0;
		TRACE("ARC> [27] Write(%u, \"%s\"%s, %x) = %u\n", fid, tmp, i < n ? "..." : "", n, s);
	} else {
		TRACE("ARC> [27] Write(%u, %p, %x) = %u count %x\n", fid, buf, n, s, *count);
	}
#endif
	return s;
}

arc_status arc_fv_28(uint32_t fid, struct arc_large *off, uint32_t mode)
{
	arc_status s = dev_seek(fid, off, mode);
	ncalls[28]++;
	TRACE("ARC> [28] Seek(%u, %08x%08x, %u) = %u\n", fid, off->hi, off->lo, mode, s);
	return s;
}

arc_status arc_fv_29(const char *path, uint32_t op)
{
	ncalls[29]++;
	TRACE("ARC> [29] Mount(\"%s\", %u) = EINVAL\n", path, op);
	return EINVAL;
}

const char *arc_fv_30(const char *name)
{
	static char cv[64];
	const char *v = env_get(name);
	/* PS2* options: PS2NT.CFG when not in the environment (fw_opt order) */
	if (!v && name && name[0] == 'P' && name[1] == 'S' && name[2] == '2' && cfg_value(fw_cfg, name, cv, sizeof(cv)))
		v = cv;
	ncalls[30]++;
	TRACE("ARC> [30] GetEnvironmentVariable(\"%s\") = %s%s%s\n", name, v ? "\"" : "", v ? v : "NULL", v ? "\"" : "");
	return v;
}

arc_status arc_fv_31(const char *name, const char *value)
{
	arc_status s = env_set(name, value);
	ncalls[31]++;
	TRACE("ARC> [31] SetEnvironmentVariable(\"%s\", \"%s\") = %u\n", name, value ? value : "", s);
	return s;
}

arc_status arc_fv_32(uint32_t fid, struct arc_fileinfo *fi)
{
	arc_status s = dev_fileinfo(fid, fi);
	ncalls[32]++;
	TRACE("ARC> [32] GetFileInformation(%u) = %u start %08x end %08x\n", fid, s, fi->start.lo, fi->end.lo);
	return s;
}

arc_status arc_fv_33(uint32_t fid, uint32_t attr, uint32_t mask)
{
	ncalls[33]++;
	TRACE("ARC> [33] SetFileInformation(%u, %x, %x) = EACCES\n", fid, attr, mask);
	return EACCES;
}

static void dump_loader_block(void);

void arc_fv_34(void)
{
	ncalls[34]++;
	TRACE("ARC> [34] FlushAllCaches()\n");
	flush_all();
	dump_loader_block();
}

arc_status arc_fv_35(uint32_t fid, uint32_t ch)
{
	arc_status s = (ch >= 0x20 && ch < 0x7f) || (ch >= 0x2500 && ch < 0x25a0) ? ESUCCESS : EINVAL;
	ncalls[35]++;
	TRACE("ARC> [35] TestUnicodeCharacter(%u, %04x) = %u\n", fid, ch, s);
	return s;
}

struct arc_display_status *arc_fv_36(uint32_t fid)
{
	static struct arc_display_status st;
	ncalls[36]++;
	cons_display_status(&st);
	TRACE("ARC> [36] GetDisplayStatus(%u) = x %u y %u max %u,%u\n", fid, st.x, st.y, st.max_x, st.max_y);
	return &st;
}

/* ---- SPB and boot ---- */

extern uint32_t fw_vendor[VV_TOTAL]; /* start.S: NT HAL and driver services, common/ps2nt.h */

void arc_init(void)
{
	struct arc_spb *spb = PTR(SPB_ADDR);
	memset(spb, 0, PAGE);
	spb->signature = SPB_SIGNATURE;
	spb->length = sizeof(*spb);
	spb->version = 1;
	spb->revision = 2;
	spb->restart_block = 0;
	spb->debug_block = 0;
	spb->fv_length = FV_COUNT * 4;
	spb->fv = U32(fw_vector);
	spb->vendor_length = sizeof(fw_vendor);
	spb->vendor = U32(fw_vendor);
	spb->adapter_count = 0;
	flush_all();
}

/* LOADER_PARAMETER_BLOCK fields (NT 4.0); the loader keeps a pointer in its global BlLoaderBlock */
static void dump_loader_block(void)
{
	uint32_t pblk = sym_find("BlLoaderBlock"), lb, e, n;
	if (!pblk)
		return;
	lb = *(uint32_t *)PTR(pblk);
	if ((lb & 0xe0000000u) != 0x80000000u || PHYS(lb) >= PS2_RAM_SIZE)
		return;
	sio_printf("ARC: loader block at %08x\n", lb);
#define LW(o) (*(uint32_t *)PTR(lb + (o)))
#define STR(o) ((LW(o) & 0xe0000000u) == 0x80000000u ? (const char *)PTR(LW(o)) : "?")
	sio_printf("ARC: LB KernelStack %08x Prcb %08x Process %08x Thread %08x\n", LW(0x18), LW(0x1c), LW(0x20),
		   LW(0x24));
	sio_printf("ARC: LB Registry %08x len %x ConfigurationRoot %08x NlsData %08x ArcDiskInfo %08x OemFont %08x Setup %08x\n",
		   LW(0x2c), LW(0x28), LW(0x30), LW(0x48), LW(0x4c), LW(0x50), LW(0x54));
	sio_printf("ARC: LB ArcBootDevice \"%s\" ArcHalDevice \"%s\"\n", STR(0x34), STR(0x38));
	sio_printf("ARC: LB NtBootPath \"%s\" NtHalPath \"%s\" LoadOptions \"%s\"\n", STR(0x3c), STR(0x40), STR(0x44));
	sio_printf("ARC: LB Mips InterruptStack %08x FirstLevelD %x/%x I %x/%x GpBase %08x PanicStack %08x\n", LW(0x5c),
		   LW(0x60), LW(0x64), LW(0x68), LW(0x6c), LW(0x70), LW(0x74));
	sio_printf("ARC: LB PcrPage %x PdrPage %x SecondLevel D %x/%x I %x/%x PcrPage2 %x\n", LW(0x78), LW(0x7c),
		   LW(0x80), LW(0x84), LW(0x88), LW(0x8c), LW(0x90));
	for (e = LW(0), n = 0; e != lb && n < 64 && (e & 0xe0000000u) == 0x80000000u; e = *(uint32_t *)PTR(e), n++) {
		char name[40], m[120];
		uint32_t k, len = *(uint16_t *)PTR(e + 0x2c), buf = *(uint32_t *)PTR(e + 0x30);
		for (k = 0; k < len / 2 && k < sizeof(name) - 1; k++)
			name[k] = (char)*(uint16_t *)PTR(buf + 2 * k);
		name[k] = 0;
		snprintf_(m, sizeof(m), "ARC: LB module %-14s base %08x entry %08x size %08x\n", name,
			  *(uint32_t *)PTR(e + 0x18), *(uint32_t *)PTR(e + 0x1c), *(uint32_t *)PTR(e + 0x20));
		sio_puts(m);
		br_log_async(m);
	}
	for (e = LW(8), n = 0; e != lb + 8 && n < 64 && (e & 0xe0000000u) == 0x80000000u; e = *(uint32_t *)PTR(e), n++)
		sio_printf("ARC: LB memory type %2u pages %05x-%05x\n", *(uint32_t *)PTR(e + 8), *(uint32_t *)PTR(e + 12),
			   *(uint32_t *)PTR(e + 12) + *(uint32_t *)PTR(e + 16) - 1);
	for (e = LW(0x10), n = 0; e != lb + 0x10 && n < 128 && (e & 0xe0000000u) == 0x80000000u;
	     e = *(uint32_t *)PTR(e), n++) {
		uint32_t le = *(uint32_t *)PTR(e + 0x18);
		char name[40];
		uint32_t k, len = *(uint16_t *)PTR(e + 8), buf = *(uint32_t *)PTR(e + 12);
		for (k = 0; k < len / 2 && k < sizeof(name) - 1; k++)
			name[k] = (char)*(uint16_t *)PTR(buf + 2 * k);
		name[k] = 0;
		sio_printf("ARC: LB boot driver %s ldr %08x\n", name, le);
	}
#undef LW
#undef STR
	{
		uint32_t i;
		sio_puts("ARC: call counts:");
		for (i = 0; i < FV_COUNT; i++)
			if (ncalls[i])
				sio_printf(" %s=%u", fv_name[i], ncalls[i]);
		sio_printf("\nARC: instructions emulated by r59emu so far: %u\n", exc_emulated());
	}
	sio_puts("ARC: FlushAllCaches done, the loader jumps to the kernel next\n");
}

static struct {
	const char *name, *value;
} ovr[8];
static uint32_t novr;

void arc_boot_override(const char *name, const char *value)
{
	if (novr < 8) {
		ovr[novr].name = name;
		ovr[novr].value = value;
		novr++;
	}
}

const char *arc_boot_var(const char *name)
{
	uint32_t i;
	for (i = 0; i < novr; i++)
		if (!stricmp_(ovr[i].name, name))
			return ovr[i].value;
	return env_get(name);
}

/* SETUPLDR in memory: file name ntkrnlmp.exe -> ntoskrnl.exe (same length), so text-mode setup runs
   the uniprocessor kernel of the CD. The name is there three times: error text, load path and (last)
   the key looked up in TXTSETUP.SIF [SourceDisksFiles], which stays. */
static void up_kernel(const struct coff_image *img)
{
	static const char mp[] = "ntkrnlmp.exe";
	char *p = PTR(img->low), *e = (char *)PTR(img->high) - sizeof(mp), *at[3];
	uint32_t n = 0;
	for (; p < e; p++)
		if (*p == 'n' && !memcmp(p, mp, sizeof(mp))) {
			if (n < 3)
				at[n] = p;
			n++;
		}
	if (n == 3) {
		memcpy(at[0], "ntoskrnl.exe", sizeof(mp));
		memcpy(at[1], "ntoskrnl.exe", sizeof(mp));
		flush_all();
	}
	if (n)
		sio_printf("ARC: SETUPLDR has the name ntkrnlmp.exe %u times: %s\n", n,
			   n == 3 ? "it loads ntoskrnl.exe" : "UNKNOWN LOADER, not changed");
}

void arc_boot(void)
{
	static const char *const bootvars[] = {
		"OSLOADER", "SYSTEMPARTITION", "OSLOADPARTITION", "OSLOADFILENAME", "OSLOADOPTIONS",
		"CONSOLEIN", "CONSOLEOUT",
	};
	static uint32_t argv[16], envp[40];
	static char args[16][160];
	const char *loader = arc_boot_var("OSLOADER");
	struct coff_image img;
	uint32_t argc = 0, i;
	arc_status s;
	last_count = read_count();
	if (!loader) {
		fw_printf("ARC: no OSLOADER variable\r\n");
		fw_halt("nothing to boot");
	}
	argv[argc++] = U32(loader);
	for (i = 0; i < sizeof(bootvars) / sizeof(bootvars[0]); i++) {
		const char *v = arc_boot_var(bootvars[i]);
		if (v) {
			snprintf_(args[argc], sizeof(args[0]), "%s=%s", bootvars[i], v);
			argv[argc] = U32(args[argc]);
			argc++;
		}
	}
	argv[argc] = 0;
	i = env_envp(envp, 39);
	envp[i] = 0;
	for (i = 0; i < argc; i++)
		sio_printf("ARC: argv[%u] = \"%s\"\n", i, (const char *)PTR(argv[i]));
	fw_printf("Loading %s\r\n", loader);
	s = do_load(loader, &img);
	if (s) {
		fw_printf("ARC: cannot load %s: error %u\r\n", loader, s);
		fw_halt("load failed");
	}
	up_kernel(&img);
	mem_dump();
	sio_printf("ARC: starting %s at %08x\n", loader, img.entry);
	s = do_invoke(img.entry, 0, argc, U32(argv), U32(envp));
	fw_printf("\r\nARC: %s returned %u\r\n", loader, s);
	fw_halt("loader returned");
}
