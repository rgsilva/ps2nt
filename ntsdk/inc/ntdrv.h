/* NT 4.0 MIPS driver interface: I/O manager objects, DPC and timer objects, registry write.
 * Layouts checked against the DDK header (NTDDK.H, build 1381): field order and types; offsets
 * for the 32-bit MIPS compiler (LARGE_INTEGER 8-aligned; IO_STACK_LOCATION packed to 4).
 * Offsets also seen in stock drivers where marked [seen IMAGE ADDR]. Our own text. */
#ifndef NTSDK_NTDRV_H
#define NTSDK_NTDRV_H

#include <ntio.h>

typedef struct _FILE_OBJECT *PFILE_OBJECT;
typedef VOID (*PDRIVER_STARTIO)(PDEVICE_OBJECT DeviceObject, PIRP Irp);
typedef VOID (*PDRIVER_CANCEL)(PDEVICE_OBJECT DeviceObject, PIRP Irp);

#define IRP_MJ_DEVICE_CONTROL          0x0e
#define IRP_MJ_INTERNAL_DEVICE_CONTROL 0x0f
#define IRP_MJ_FLUSH_BUFFERS           0x09

/* DRIVER_OBJECT: checked against the DDK header (NTDDK.H) */
typedef struct _DRIVER_OBJECT {
	CSHORT Type;
	CSHORT Size;
	PDEVICE_OBJECT DeviceObject;
	ULONG Flags;
	PVOID DriverStart;
	ULONG DriverSize;
	PVOID DriverSection;
	PVOID DriverExtension;
	UNICODE_STRING DriverName;
	PUNICODE_STRING HardwareDatabase;
	PVOID FastIoDispatch;
	PVOID DriverInit;
	PDRIVER_STARTIO DriverStartIo;
	PDRIVER_UNLOAD DriverUnload;
	PDRIVER_DISPATCH MajorFunction[IRP_MJ_MAXIMUM_FUNCTION + 1];
} DRIVER_OBJECT;
NT_ASSERT_OFFSET(DRIVER_OBJECT, FastIoDispatch, 0x28); /* [seen null.sys 0x1065c] */
NT_ASSERT_OFFSET(DRIVER_OBJECT, DriverUnload, 0x34);
NT_ASSERT_OFFSET(DRIVER_OBJECT, MajorFunction, 0x38); /* [seen null.sys 0x105c0] */

/* DEVICE_OBJECT: checked against the DDK header (NTDDK.H); only the head is declared, the
 * object is always allocated by IoCreateDevice. */
typedef struct _DEVICE_OBJECT {
	CSHORT Type;
	USHORT Size;
	LONG ReferenceCount;
	PDRIVER_OBJECT DriverObject;
	PDEVICE_OBJECT NextDevice;
	PDEVICE_OBJECT AttachedDevice;
	PIRP CurrentIrp;
	PVOID Timer;
	ULONG Flags;
	ULONG Characteristics;
	PVOID Vpb;
	PVOID DeviceExtension;
	ULONG DeviceType;
	CCHAR StackSize;
} DEVICE_OBJECT;
NT_ASSERT_OFFSET(DEVICE_OBJECT, Flags, 0x1c);
NT_ASSERT_OFFSET(DEVICE_OBJECT, DeviceExtension, 0x28);
NT_ASSERT_OFFSET(DEVICE_OBJECT, StackSize, 0x30);

#define DO_BUFFERED_IO       0x00000004
#define DO_DEVICE_INITIALIZING 0x00000080

typedef struct _IO_STATUS_BLOCK {
	NTSTATUS Status;
	ULONG Information;
} IO_STATUS_BLOCK, *PIO_STATUS_BLOCK;

/* IRP: checked against the DDK header (NTDDK.H); head and Tail.Overlay only */
typedef struct _IRP {
	CSHORT Type;
	USHORT Size;
	PMDL MdlAddress;
	ULONG Flags;
	union {
		struct _IRP *MasterIrp;
		LONG IrpCount;
		PVOID SystemBuffer;
	} AssociatedIrp;
	LIST_ENTRY ThreadListEntry;
	IO_STATUS_BLOCK IoStatus;
	KPROCESSOR_MODE RequestorMode;
	BOOLEAN PendingReturned;
	CHAR StackCount;
	CHAR CurrentLocation;
	BOOLEAN Cancel;
	KIRQL CancelIrql;
	CCHAR ApcEnvironment;
	UCHAR AllocationFlags;
	PIO_STATUS_BLOCK UserIosb;
	PKEVENT UserEvent;
	union {
		struct {
			PVOID UserApcRoutine;
			PVOID UserApcContext;
		} AsynchronousParameters;
		LARGE_INTEGER AllocationSize;
	} Overlay;
	PDRIVER_CANCEL CancelRoutine;
	PVOID UserBuffer;
	union {
		struct {
			PVOID DriverContext[4]; /* = KDEVICE_QUEUE_ENTRY */
			PVOID Thread;
			PCHAR AuxiliaryBuffer;
			LIST_ENTRY ListEntry;
			struct _IO_STACK_LOCATION *CurrentStackLocation;
			PFILE_OBJECT OriginalFileObject;
		} Overlay;
	} Tail;
} IRP;
NT_ASSERT_OFFSET(IRP, AssociatedIrp, 0x0c);  /* [seen null.sys 0x10450] */
NT_ASSERT_OFFSET(IRP, IoStatus, 0x18);       /* [seen null.sys 0x10410] */
NT_ASSERT_OFFSET(IRP, Overlay, 0x30);
NT_ASSERT_OFFSET(IRP, UserBuffer, 0x3c);
NT_ASSERT_OFFSET(IRP, Tail.Overlay.CurrentStackLocation, 0x60); /* [seen null.sys 0x103d0] */

/* IO_STACK_LOCATION: checked against the DDK header (NTDDK.H, pshpack4 around it) */
typedef struct _IO_STACK_LOCATION {
	UCHAR MajorFunction;
	UCHAR MinorFunction;
	UCHAR Flags;
	UCHAR Control;
	union {
		struct {
			ULONG Length;
			ULONG Key;
			ULONG ByteOffsetLow, ByteOffsetHigh; /* LARGE_INTEGER at 4-byte packing */
		} Read;
		struct {
			ULONG OutputBufferLength;
			ULONG InputBufferLength;
			ULONG IoControlCode;
			PVOID Type3InputBuffer;
		} DeviceIoControl;
		struct {
			PVOID Argument1, Argument2, Argument3, Argument4;
		} Others;
	} Parameters;
	PDEVICE_OBJECT DeviceObject;
	PFILE_OBJECT FileObject;
	PVOID CompletionRoutine;
	PVOID Context;
} IO_STACK_LOCATION, *PIO_STACK_LOCATION;
NT_ASSERT_OFFSET(IO_STACK_LOCATION, Parameters, 4); /* [seen null.sys 0x10434] */
NT_ASSERT_OFFSET(IO_STACK_LOCATION, DeviceObject, 0x14);
NT_ASSERT_SIZE(IO_STACK_LOCATION, 0x24);

static inline PIO_STACK_LOCATION IoGetCurrentIrpStackLocation(PIRP Irp)
{
	return Irp->Tail.Overlay.CurrentStackLocation;
}

/* KDPC 0x20 bytes, KTIMER 0x28 bytes (DueTime 8-aligned): checked against the DDK header
 * (NTDDK.H). Opaque storage; initialised by KeInitializeDpc / KeInitializeTimer. */
typedef struct _KDPC {
	ULONG Opaque[8];
} KDPC, *PKDPC;
typedef struct _KTIMER {
	ULONGLONG Opaque[5];
} KTIMER, *PKTIMER;
NT_ASSERT_SIZE(KDPC, 0x20);
NT_ASSERT_SIZE(KTIMER, 0x28);

typedef VOID (*PKDEFERRED_ROUTINE)(PKDPC Dpc, PVOID DeferredContext, PVOID SystemArgument1,
				   PVOID SystemArgument2);

/* prototypes: checked against the DDK header (NTDDK.H) */
VOID KeInitializeDpc(PKDPC Dpc, PKDEFERRED_ROUTINE DeferredRoutine, PVOID DeferredContext);
BOOLEAN KeInsertQueueDpc(PKDPC Dpc, PVOID SystemArgument1, PVOID SystemArgument2);
VOID KeInitializeTimer(PKTIMER Timer);
/* DueTime by value: aligned register pair a2/a3 (see ntdef.h) */
BOOLEAN KeSetTimerEx(PKTIMER Timer, LARGE_INTEGER DueTime, LONG Period, PKDPC Dpc);
BOOLEAN KeCancelTimer(PKTIMER Timer);

#define RTL_REGISTRY_ABSOLUTE  0
#define RTL_REGISTRY_DEVICEMAP 4
#define REG_SZ 1
#define REG_DWORD 4
NTSTATUS RtlWriteRegistryValue(ULONG RelativeTo, PCWSTR Path, PCWSTR ValueName, ULONG ValueType,
			       PVOID ValueData, ULONG ValueLength);
/* direct: the value goes to EntryContext (REG_DWORD: 4 bytes), or DefaultData when it is missing */
#define RTL_QUERY_REGISTRY_DIRECT 0x20
typedef struct _RTL_QUERY_REGISTRY_TABLE {
	PVOID QueryRoutine;
	ULONG Flags;
	PCWSTR Name;
	PVOID EntryContext;
	ULONG DefaultType;
	PVOID DefaultData;
	ULONG DefaultLength;
} RTL_QUERY_REGISTRY_TABLE;
NTSTATUS RtlQueryRegistryValues(ULONG RelativeTo, PCWSTR Path, RTL_QUERY_REGISTRY_TABLE *QueryTable, PVOID Context,
				PVOID Environment);

#define CTL_CODE(dev, fn, method, access) (((dev) << 16) | ((access) << 14) | ((fn) << 2) | (method))
#define METHOD_BUFFERED 0
#define METHOD_NEITHER 3
#define FILE_ANY_ACCESS 0

#endif
