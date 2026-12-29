/* Sample driver in the style of NULL.SYS: \Device\PsNull, reads return end of file, writes
 * are accepted and dropped. Toolchain test. */
#include <ntio.h>

static const WCHAR DeviceNameText[] = { '\\', 'D', 'e', 'v', 'i', 'c', 'e', '\\',
					'P', 's', 'N', 'u', 'l', 'l', 0 };
static PDEVICE_OBJECT NullDevice;

static NTSTATUS NullDispatch(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
	PUCHAR stack = IRP_STACK(Irp);
	NTSTATUS status = STATUS_SUCCESS;

	(void)DeviceObject;
	IRP_INFORMATION(Irp) = 0;
	switch (STACK_MAJOR(stack)) {
	case IRP_MJ_CREATE:
	case IRP_MJ_CLOSE:
	case IRP_MJ_READ:
		break;
	case IRP_MJ_WRITE:
		IRP_INFORMATION(Irp) = STACK_LENGTH(stack);
		break;
	default:
		status = STATUS_INVALID_DEVICE_REQUEST;
		break;
	}
	IRP_STATUS(Irp) = status;
	IofCompleteRequest(Irp, IO_NO_INCREMENT);
	return status;
}

static VOID NullUnload(PDRIVER_OBJECT DriverObject)
{
	(void)DriverObject;
	if (NullDevice)
		IoDeleteDevice(NullDevice);
}

__attribute__((section("INIT")))
NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
	UNICODE_STRING name;
	NTSTATUS status;

	(void)RegistryPath;
	RtlInitUnicodeString(&name, DeviceNameText);
	status = IoCreateDevice(DriverObject, 0, &name, FILE_DEVICE_NULL, 0, FALSE, &NullDevice);
	if (!NT_SUCCESS(status)) {
		DbgPrint("psnull: IoCreateDevice failed 0x%08lx\n", status);
		return status;
	}
	DRIVER_MAJOR_FUNCTION(DriverObject, IRP_MJ_CREATE) = NullDispatch;
	DRIVER_MAJOR_FUNCTION(DriverObject, IRP_MJ_CLOSE) = NullDispatch;
	DRIVER_MAJOR_FUNCTION(DriverObject, IRP_MJ_READ) = NullDispatch;
	DRIVER_MAJOR_FUNCTION(DriverObject, IRP_MJ_WRITE) = NullDispatch;
	DRIVER_UNLOAD_ROUTINE(DriverObject) = NullUnload;
	return STATUS_SUCCESS;
}
