/* Merged keyboard and mouse port driver (i8042prt.sys): shared declarations. */
#ifndef PS2KBD_H
#define PS2KBD_H

#define POLL_MS 10 /* keyboard and mouse poll period of the timer DPC */

NTSTATUS Ps2Complete(PIRP Irp, NTSTATUS st, ULONG info);
BOOLEAN Ps2MouIsDevice(PDEVICE_OBJECT DeviceObject);
VOID Ps2MouPoll(VOID);
NTSTATUS Ps2MouInternalIoctl(PDEVICE_OBJECT DeviceObject, PIRP Irp);
NTSTATUS Ps2MouCreate(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath);

#endif
