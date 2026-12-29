/* Minimal I/O manager interface for NT 4.0 MIPS drivers.
 * Structure offsets are given as accessors with the offset [seen NULL.SYS ADDR]
 * (stock NULL.SYS with its .DBG file); the full structures are not declared. */
#ifndef NTSDK_NTIO_H
#define NTSDK_NTIO_H

#include <nthal.h>

typedef NTSTATUS (*PDRIVER_DISPATCH)(PDEVICE_OBJECT DeviceObject, PIRP Irp);
typedef VOID (*PDRIVER_UNLOAD)(PDRIVER_OBJECT DriverObject);

#define IRP_MJ_CREATE            0x00
#define IRP_MJ_CLOSE             0x02
#define IRP_MJ_READ              0x03
#define IRP_MJ_WRITE             0x04
#define IRP_MJ_QUERY_INFORMATION 0x05
#define IRP_MJ_LOCK_CONTROL      0x11
#define IRP_MJ_CLEANUP           0x12
#define IRP_MJ_MAXIMUM_FUNCTION  0x1b

#define FILE_DEVICE_NULL 0x15    /* IoCreateDevice a3 = 21 [seen null.sys 0x10598] */
#define IO_NO_INCREMENT 0

/* DRIVER_OBJECT: FastIoDispatch +0x28 [seen null.sys 0x1065c], DriverUnload +0x34 [memory],
 * MajorFunction[] +0x38 (CREATE 0x38, CLOSE 0x40, READ 0x44, WRITE 0x48, QUERY_INFO 0x4c,
 * LOCK_CONTROL 0x7c) [seen null.sys 0x105c0-0x105d4] */
#define DRIVER_FAST_IO_DISPATCH(d) (*(PVOID *)((PUCHAR)(d) + 0x28))
#define DRIVER_UNLOAD_ROUTINE(d)   (*(PDRIVER_UNLOAD *)((PUCHAR)(d) + 0x34))
#define DRIVER_MAJOR_FUNCTION(d, i) (((PDRIVER_DISPATCH *)((PUCHAR)(d) + 0x38))[i])

/* IRP: AssociatedIrp.SystemBuffer +0x0c [seen null.sys 0x10450], IoStatus.Status +0x18,
 * IoStatus.Information +0x1c [seen 0x10410-0x10418], Tail.Overlay.CurrentStackLocation +0x60
 * [seen 0x103d0] */
#define IRP_SYSTEM_BUFFER(i)  (*(PVOID *)((PUCHAR)(i) + 0x0c))
#define IRP_STATUS(i)         (*(NTSTATUS *)((PUCHAR)(i) + 0x18))
#define IRP_INFORMATION(i)    (*(ULONG *)((PUCHAR)(i) + 0x1c))
#define IRP_STACK(i)          (*(PUCHAR *)((PUCHAR)(i) + 0x60))

/* IO_STACK_LOCATION: MajorFunction +0 (byte) [seen 0x103d4], Parameters.Read/Write.Length +4
 * [seen 0x10434] */
#define STACK_MAJOR(s)        (*(PUCHAR)(s))
#define STACK_LENGTH(s)       (*(ULONG *)((PUCHAR)(s) + 4))

/* [seen null.sys 0x1057c-0x105a4: a0 DriverObject, a1 extension size, a2 name, a3 type,
 * 16(sp) characteristics, 20(sp) exclusive, 24(sp) &DeviceObject] */
NTSTATUS IoCreateDevice(PDRIVER_OBJECT DriverObject, ULONG DeviceExtensionSize,
			PUNICODE_STRING DeviceName, ULONG DeviceType, ULONG DeviceCharacteristics,
			BOOLEAN Exclusive, PDEVICE_OBJECT *DeviceObject);
VOID IoDeleteDevice(PDEVICE_OBJECT DeviceObject);
/* [seen null.sys 0x10478-0x1048c: a0 Irp, a1 priority boost] */
VOID IofCompleteRequest(PIRP Irp, CCHAR PriorityBoost);
NTSTATUS IoCreateSymbolicLink(PUNICODE_STRING SymbolicLinkName, PUNICODE_STRING DeviceName);
NTSTATUS IoDeleteSymbolicLink(PUNICODE_STRING SymbolicLinkName);
/* [seen null.sys 0x1054c: a0 = an address inside the driver] */
PVOID MmPageEntireDriver(PVOID AddressWithinSection);

#endif
