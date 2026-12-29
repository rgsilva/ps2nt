/* ARC configuration tree of the PS2. */
#include "fw.h"
#include "sif.h"

#define NNODES 24

static struct cfgnode nodes[NNODES];
static uint32_t nnodes;

static const char *const mnem[ArcTypeMax] = {
	"arc", "cpu", "fpu", "pic", "pdc", "sic", "sdc", "sc", "eisa", "tc", "scsi", "dti", "multi",
	"disk", "tape", "cdrom", "worm", "serial", "net", "video", "par", "point", "key", "audio", "other",
	"rdisk", "fdisk", "tape", "modem", "monitor", "print", "pointer", "keyboard", "term", "other",
	"line", "network", "memory",
};

const char *cfg_mnemonic(uint32_t type)
{
	return type < ArcTypeMax ? mnem[type] : "?";
}

/* R5900: 64-byte lines, one line per fill; Key = lines/fill << 24 | log2(line) << 16 | log2(size / 4 KB) */
#define CACHE_KEY(size_log2) ((1u << 24) | (6u << 16) | ((size_log2) - 12))

static struct cfgnode *add(struct cfgnode *parent, uint32_t cls, uint32_t type, uint32_t flags, uint32_t key,
			   const char *ident)
{
	struct cfgnode *n = &nodes[nnodes++];
	memset(n, 0, sizeof(*n));
	n->c.class_ = cls;
	n->c.type = type;
	n->c.flags = flags;
	n->c.key = key;
	n->c.affinity = 0xffffffffu;
	if (ident) {
		n->c.ident = U32(ident);
		n->c.ident_len = (uint32_t)strlen(ident) + 1;
	}
	n->parent = parent;
	if (parent) {
		struct cfgnode **pp = &parent->child;
		while (*pp)
			pp = &(*pp)->peer;
		*pp = n;
	}
	return n;
}

void cfg_init(void)
{
	struct cfgnode *sys, *cpu, *multi, *n;
	struct blkdev *oem = br_blkdev(6, 512, 1, "OEM disk"); /* OEMDISK=, slot 6 */
	nnodes = 0;
	/* names that no stock TXTSETUP.SIF knows: setup asks for the choice and offers "Other"
	   (docs/clean-port.md) */
	sys = add(0, SystemClass, ArcSystem, 0, 0, "SONY-PS2");
	cpu = add(sys, ProcessorClass, CentralProcessor, 0, 0, "MIPS-R4000");
	cpu->c.affinity = 1;
	add(cpu, ProcessorClass, FloatingPointProcessor, 0, 0, "MIPS-R4000FPC");
	add(cpu, CacheClass, PrimaryIcache, 0, CACHE_KEY(14), 0);
	add(cpu, CacheClass, PrimaryDcache, 0, CACHE_KEY(13), 0);
	add(sys, MemoryClass, SystemMemory, 0, 0, 0);
	multi = add(sys, AdapterClass, MultiFunctionAdapter, 0, 0, "PS2");
	n = add(multi, ControllerClass, DisplayController, DF_CONSOLEOUT | DF_OUTPUT, 0, "PS2-GS");
	add(n, PeripheralClass, MonitorPeripheral, DF_CONSOLEOUT | DF_OUTPUT, 0, "640x448");
	n = add(multi, ControllerClass, KeyboardController, DF_CONSOLEIN | DF_INPUT, 0, "PS2-KBD");
	add(n, PeripheralClass, KeyboardPeripheral, DF_CONSOLEIN | DF_INPUT, 0, "PS2-USB-KEYBOARD");
	n = add(multi, ControllerClass, PointerController, DF_INPUT, 0, "PS2-MOUSE");
	add(n, PeripheralClass, PointerPeripheral, DF_INPUT, 0, "PS2-USB-POINTER");
	{
		/* SCSI target N = firmware unit N: 0 disk, 1 CD-ROM, 3 second CD-ROM, 4 setup disk */
		struct blkdev *d0 = br_blkdev(0, 512, 0, "bridge disk");
		struct blkdev *d1 = br_blkdev(1, 2048, 1, "bridge CD-ROM");
		struct blkdev *d3 = br_blkdev(5, 2048, 1, "bridge CD-ROM 2"); /* CDROM2=, slot 5 */
		struct cfgnode *scsi = add(sys, AdapterClass, ScsiAdapter, 0, 0, "PS2-DISK");
		if (d0) {
			n = add(scsi, ControllerClass, DiskController, DF_INPUT | DF_OUTPUT, 0, "PS2BRIDGE");
			n = add(n, PeripheralClass, DiskPeripheral, DF_INPUT | DF_OUTPUT, 0, d0->name);
			n->dev = d0;
		}
		if (d1) {
			n = add(scsi, ControllerClass, CdromController, DF_INPUT | DF_READONLY | DF_REMOVABLE, 1, "PS2BRIDGE CD");
			n = add(n, PeripheralClass, FloppyDiskPeripheral, DF_INPUT | DF_READONLY | DF_REMOVABLE, 0, d1->name);
			n->dev = d1;
		}
		if (d3) {
			n = add(scsi, ControllerClass, CdromController, DF_INPUT | DF_READONLY | DF_REMOVABLE, 3, "PS2BRIDGE CD2");
			n = add(n, PeripheralClass, FloppyDiskPeripheral, DF_INPUT | DF_READONLY | DF_REMOVABLE, 0, d3->name);
			n->dev = d3;
		}
		if (oem) {
			/* SETUPLDR takes the first FloppyDiskPeripheral under a DiskController as its floppy drive */
			n = add(scsi, ControllerClass, DiskController, DF_INPUT | DF_READONLY | DF_REMOVABLE, 4, "PS2BRIDGE OEM");
			n = add(n, PeripheralClass, FloppyDiskPeripheral, DF_INPUT | DF_READONLY | DF_REMOVABLE, 0, oem->name);
			n->dev = oem;
		}
	}
}

struct cfgnode *cfg_root(void)
{
	return nnodes ? &nodes[0] : 0;
}

struct cfgnode *cfg_node(struct arc_component *c)
{
	struct cfgnode *n = (struct cfgnode *)c;
	if (n < nodes || n >= nodes + nnodes)
		return 0;
	return n;
}

struct cfgnode *cfg_walk(const char *path, const char **rest)
{
	struct cfgnode *cur = cfg_root(), *n;
	const char *p = path;
	for (;;) {
		char name[16];
		uint32_t len = 0, key;
		const char *q = p;
		while (*q && *q != '(' && len < sizeof(name) - 1)
			name[len++] = (char)tolower_(*q++);
		name[len] = 0;
		if (*q != '(' || !strcmp(name, "partition") || !strcmp(name, "console"))
			break;
		key = strtou_(q + 1, &q, 10);
		if (*q != ')')
			break;
		for (n = cur->child; n; n = n->peer)
			if (n->c.key == key && !strcmp(cfg_mnemonic(n->c.type), name))
				break;
		if (!n)
			return 0;
		cur = n;
		p = q + 1;
	}
	if (rest)
		*rest = p;
	return cur == cfg_root() ? 0 : cur;
}
