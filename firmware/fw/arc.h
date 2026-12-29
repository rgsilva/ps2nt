/* ARC (Advanced RISC Computing Specification 1.2) structures as NT/MIPS uses them. 32-bit layout. */
#ifndef ARC_H
#define ARC_H

#include <stdint.h>

typedef uint32_t arc_status;

enum {
	ESUCCESS, E2BIG, EACCES, EAGAIN, EBADF, EBUSY, EFAULT, EINVAL, EIO, EISDIR, EMFILE, EMLINK,
	ENAMETOOLONG, ENODEV, ENOENT, ENOEXEC, ENOMEM, ENOSPC, ENOTDIR, ENOTTY, ENXIO, EROFS,
};

/* firmware vector indexes */
enum {
	FV_LOAD, FV_INVOKE, FV_EXECUTE, FV_HALT, FV_POWERDOWN, FV_RESTART, FV_REBOOT, FV_INTERACTIVE,
	FV_RESERVED1, FV_GETPEER, FV_GETCHILD, FV_GETPARENT, FV_GETDATA, FV_ADDCHILD, FV_DELETE,
	FV_GETCOMPONENT, FV_SAVECONFIG, FV_GETSYSTEMID, FV_MEMORY, FV_RESERVED2, FV_GETTIME,
	FV_GETRELTIME, FV_GETDIRENTRY, FV_OPEN, FV_CLOSE, FV_READ, FV_READSTATUS, FV_WRITE, FV_SEEK,
	FV_MOUNT, FV_GETENV, FV_SETENV, FV_GETFILEINFO, FV_SETFILEINFO, FV_FLUSHCACHES,
	FV_TESTUNICODE, FV_GETDISPLAYSTATUS, FV_COUNT
};

#define SPB_ADDR 0x80001000u
#define SPB_SIGNATURE 0x53435241u /* "ARCS" */

struct arc_spb {
	uint32_t signature;
	uint32_t length;
	uint16_t version, revision;
	uint32_t restart_block;
	uint32_t debug_block;
	uint32_t gen_exc_vector;
	uint32_t tlb_miss_vector;
	uint32_t fv_length; /* bytes */
	uint32_t fv;        /* -> uint32_t[FV_COUNT] */
	uint32_t vendor_length;
	uint32_t vendor;
	uint32_t adapter_count;
	uint32_t adapter0_type;
	uint32_t adapter0_length;
	uint32_t adapter0_vector;
};

enum { SystemClass, ProcessorClass, CacheClass, AdapterClass, ControllerClass, PeripheralClass, MemoryClass };

enum {
	ArcSystem, CentralProcessor, FloatingPointProcessor, PrimaryIcache, PrimaryDcache, SecondaryIcache,
	SecondaryDcache, SecondaryCache, EisaAdapter, TcAdapter, ScsiAdapter, DtiAdapter, MultiFunctionAdapter,
	DiskController, TapeController, CdromController, WormController, SerialController, NetworkController,
	DisplayController, ParallelController, PointerController, KeyboardController, AudioController,
	OtherController, DiskPeripheral, FloppyDiskPeripheral, TapePeripheral, ModemPeripheral,
	MonitorPeripheral, PrinterPeripheral, PointerPeripheral, KeyboardPeripheral, TerminalPeripheral,
	OtherPeripheral, LinePeripheral, NetworkPeripheral, SystemMemory, ArcTypeMax
};

/* DEVICE_FLAGS */
#define DF_FAILED     0x01
#define DF_READONLY   0x02
#define DF_REMOVABLE  0x04
#define DF_CONSOLEIN  0x08
#define DF_CONSOLEOUT 0x10
#define DF_INPUT      0x20
#define DF_OUTPUT     0x40

struct arc_component {
	uint32_t class_, type, flags;
	uint16_t version, revision;
	uint32_t key, affinity, config_len, ident_len;
	uint32_t ident; /* char * */
};

enum {
	MemoryExceptionBlock, MemorySystemBlock, MemoryFree, MemoryBad, MemoryLoadedProgram,
	MemoryFirmwareTemporary, MemoryFirmwarePermanent, MemoryFreeContiguous, MemorySpecialMemory,
};

struct arc_memdesc {
	uint32_t type, base_page, page_count;
};

struct arc_time {
	int16_t year, month, day, hour, minute, second, ms, weekday;
};

struct arc_display_status {
	uint16_t x, y, max_x, max_y;
	uint8_t fg, bg, high, uline, reverse;
};

struct arc_large { uint32_t lo, hi; };

struct arc_fileinfo {
	struct arc_large start, end, pos;
	uint32_t type;
	uint32_t name_len;
	uint8_t attributes;
	char name[32];
};

struct arc_system_id {
	char vendor[8];
	char product[8];
};

struct arc_dirent {
	uint32_t name_len;
	uint8_t attributes;
	char name[32];
};

#endif
