/* ps2mou: mouse port part of the merged keyboard/mouse port driver (i8042prt.sys). Device
 * \Device\PointerPort0 for mouclass, registered in HARDWARE\DEVICEMAP\PointerPort like i8042prt.
 * Input: the firmware service VV_MOUSEREADW (VV_MOUSEREAD on an older firmware: no wheel; USB mouse
 * and gamepad merged by ps2arc), polled by the keyboard driver's timer DPC while the class is
 * connected and enabled. The wheel goes to mouclass as MOUSE_WHEEL with 120 per notch, as the
 * DDK i8042prt does for a wheel mouse. */
#include <mou.h>
#include "../common/ps2fw.h"
#include "ps2kbd.h"

typedef struct _PS2MOU_EXTENSION {
	CONNECT_DATA Connect;
	LONG Enabled;
	ULONG Buttons;
	ULONG Packets;
} PS2MOU_EXTENSION, *PPS2MOU_EXTENSION;

static PDEVICE_OBJECT MouDevice;

static const WCHAR PortName[] = {'\\', 'D', 'e', 'v', 'i', 'c', 'e', '\\', 'P', 'o', 'i', 'n', 't', 'e', 'r',
				 'P', 'o', 'r', 't', '0', 0};
static const WCHAR BaseName[] = {'P', 'o', 'i', 'n', 't', 'e', 'r', 'P', 'o', 'r', 't', 0};

BOOLEAN Ps2MouIsDevice(PDEVICE_OBJECT DeviceObject)
{
	return MouDevice && DeviceObject == MouDevice;
}

/* DISPATCH_LEVEL (keyboard timer DPC) */
VOID Ps2MouPoll(VOID)
{
	PPS2MOU_EXTENSION x;
	struct ps2nt_mouse m;
	MOUSE_INPUT_DATA in;
	ULONG used = 0, b, chg;
	if (!MouDevice)
		return;
	x = MouDevice->DeviceExtension;
	if (!x->Connect.ClassService || x->Enabled <= 0)
		return;
	m.wheel = 0;
	if (!Ps2Fw1(Ps2FwHas(VV_MOUSEREADW) ? VV_MOUSEREADW : VV_MOUSEREAD, (ULONG)&m))
		return;
	b = m.buttons;
	chg = b ^ x->Buttons;
	memset(&in, 0, sizeof(in));
	in.Flags = MOUSE_MOVE_RELATIVE;
	if (chg & PS2NT_MB_LEFT)
		in.ButtonFlags |= (b & PS2NT_MB_LEFT) ? MOUSE_LEFT_BUTTON_DOWN : MOUSE_LEFT_BUTTON_UP;
	if (chg & PS2NT_MB_RIGHT)
		in.ButtonFlags |= (b & PS2NT_MB_RIGHT) ? MOUSE_RIGHT_BUTTON_DOWN : MOUSE_RIGHT_BUTTON_UP;
	if (chg & PS2NT_MB_MIDDLE)
		in.ButtonFlags |= (b & PS2NT_MB_MIDDLE) ? MOUSE_MIDDLE_BUTTON_DOWN : MOUSE_MIDDLE_BUTTON_UP;
	if (m.wheel) {
		in.ButtonFlags |= MOUSE_WHEEL;
		in.ButtonData = (USHORT)(m.wheel * 120); /* + = away from the user (WHEEL_DELTA 120) */
	}
	in.RawButtons = b;
	in.LastX = m.dx;
	in.LastY = m.dy;
	x->Buttons = b;
	x->Packets++;
	((PMOUSE_CLASS_SERVICE)x->Connect.ClassService)(x->Connect.ClassDeviceObject, &in, &in + 1, &used);
	if (!used)
		Ps2Print("PS2MOU: class took no input record\n");
}

NTSTATUS Ps2MouInternalIoctl(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
	PPS2MOU_EXTENSION x = DeviceObject->DeviceExtension;
	PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(Irp);
	ULONG inLen = sp->Parameters.DeviceIoControl.InputBufferLength;
	ULONG outLen = sp->Parameters.DeviceIoControl.OutputBufferLength;
	switch (sp->Parameters.DeviceIoControl.IoControlCode) {
	case IOCTL_INTERNAL_MOUSE_CONNECT: {
		PCONNECT_DATA c = sp->Parameters.DeviceIoControl.Type3InputBuffer;
		if (x->Connect.ClassService)
			return Ps2Complete(Irp, STATUS_SHARING_VIOLATION, 0);
		if (inLen < sizeof(CONNECT_DATA) || !c)
			return Ps2Complete(Irp, STATUS_INVALID_PARAMETER, 0);
		x->Connect = *c;
		Ps2Print("PS2MOU: class connected\n");
		return Ps2Complete(Irp, STATUS_SUCCESS, 0);
	}
	case IOCTL_INTERNAL_MOUSE_DISCONNECT:
		return Ps2Complete(Irp, STATUS_NOT_IMPLEMENTED, 0);
	case IOCTL_INTERNAL_MOUSE_ENABLE:
		x->Enabled++;
		Ps2Print("PS2MOU: enabled (%d)\n", x->Enabled);
		return Ps2Complete(Irp, STATUS_SUCCESS, 0);
	case IOCTL_INTERNAL_MOUSE_DISABLE:
		if (x->Enabled <= 0)
			return Ps2Complete(Irp, STATUS_DEVICE_DATA_ERROR, 0);
		x->Enabled--;
		return Ps2Complete(Irp, STATUS_SUCCESS, 0);
	case IOCTL_MOUSE_QUERY_ATTRIBUTES: {
		PMOUSE_ATTRIBUTES a = Irp->AssociatedIrp.SystemBuffer;
		if (outLen < sizeof(*a))
			return Ps2Complete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
		memset(a, 0, sizeof(*a));
		a->MouseIdentifier = Ps2FwHas(VV_MOUSEREADW) ? WHEELMOUSE_I8042_HARDWARE : MOUSE_I8042_HARDWARE;
		a->NumberOfButtons = 3;
		a->SampleRate = 1000 / POLL_MS;
		a->InputDataQueueLength = 100 * sizeof(MOUSE_INPUT_DATA);
		return Ps2Complete(Irp, STATUS_SUCCESS, sizeof(*a));
	}
	default:
		return Ps2Complete(Irp, STATUS_INVALID_DEVICE_REQUEST, 0);
	}
}

__attribute__((section("INIT")))
NTSTATUS Ps2MouCreate(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
	UNICODE_STRING name;
	PDEVICE_OBJECT dev;
	NTSTATUS st;
	WCHAR path[128];
	ULONG n;
	RtlInitUnicodeString(&name, PortName);
	st = IoCreateDevice(DriverObject, sizeof(PS2MOU_EXTENSION), &name, 0x27 /* FILE_DEVICE_8042_PORT */, 0, FALSE,
			    &dev);
	if (!NT_SUCCESS(st)) {
		Ps2Print("PS2MOU: IoCreateDevice failed %08x\n", st);
		return st;
	}
	dev->Flags |= DO_BUFFERED_IO;
	memset(dev->DeviceExtension, 0, sizeof(PS2MOU_EXTENSION));
	n = RegistryPath->Length / 2 < 127 ? RegistryPath->Length / 2 : 127;
	memcpy(path, RegistryPath->Buffer, n * 2);
	path[n] = 0;
	st = RtlWriteRegistryValue(RTL_REGISTRY_DEVICEMAP, BaseName, PortName, REG_SZ, path, (n + 1) * 2);
	if (!NT_SUCCESS(st))
		Ps2Print("PS2MOU: DEVICEMAP entry failed %08x\n", st);
	MouDevice = dev;
	Ps2Print("PS2MOU: \\Device\\PointerPort0\n");
	return STATUS_SUCCESS;
}
