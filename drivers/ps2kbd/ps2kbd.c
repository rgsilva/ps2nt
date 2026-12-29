/* ps2kbd: keyboard and mouse port driver for kbdclass and mouclass, shipped as i8042prt.sys
 * (one stock service for both, as on a PC). \Device\KeyboardPort0, registered in
 * HARDWARE\DEVICEMAP\KeyboardPort like i8042prt; the mouse part is ps2mou.c. Input: the firmware
 * services VV_KBDREAD (set 1 scan code bytes: USB keyboard or the scripted input of ps2arc) and
 * VV_MOUSEREAD, polled by one periodic timer DPC. */
#include <mou.h>
#include "../common/ps2fw.h"
#include "ps2kbd.h"

#define MAX_BYTES 32

typedef struct _PS2KBD_EXTENSION {
	CONNECT_DATA Connect;
	LONG Enabled;
	KTIMER Timer;
	KDPC Dpc;
	BOOLEAN E0;
	USHORT Leds;
	KEYBOARD_TYPEMATIC_PARAMETERS Typematic;
	ULONG Keys;
} PS2KBD_EXTENSION, *PPS2KBD_EXTENSION;

static const WCHAR PortName[] = {'\\', 'D', 'e', 'v', 'i', 'c', 'e', '\\', 'K', 'e', 'y', 'b', 'o', 'a', 'r', 'd',
				 'P', 'o', 'r', 't', '0', 0};
static const WCHAR BaseName[] = {'K', 'e', 'y', 'b', 'o', 'a', 'r', 'd', 'P', 'o', 'r', 't', 0};

/* timer DPC (DISPATCH_LEVEL): firmware bytes -> KEYBOARD_INPUT_DATA -> class service */
static VOID Ps2KbdDpc(PKDPC Dpc, PVOID Context, PVOID A1, PVOID A2)
{
	PDEVICE_OBJECT dev = Context;
	PPS2KBD_EXTENSION x = dev->DeviceExtension;
	KEYBOARD_INPUT_DATA in[MAX_BYTES];
	ULONG n = 0, i, used = 0;
	(void)Dpc;
	(void)A1;
	(void)A2;
	Ps2MouPoll();
	if (!x->Connect.ClassService || x->Enabled <= 0)
		return;
	for (i = 0; i < MAX_BYTES; i++) {
		LONG b = (LONG)Ps2Fw0(VV_KBDREAD);
		if (b < 0)
			break;
		if (b == PS2NT_KBD_BUGCHECK)
			KeBugCheckEx(0xe2 /* test code, no NT 4.0 name */, 0x50533200, 0, 0, 0);
		if (b == 0xe0) {
			x->E0 = TRUE;
			continue;
		}
		in[n].UnitId = 0;
		in[n].MakeCode = (USHORT)(b & 0x7f);
		in[n].Flags = (USHORT)(((b & 0x80) ? KEY_BREAK : KEY_MAKE) | (x->E0 ? KEY_E0 : 0));
		in[n].Reserved = 0;
		in[n].ExtraInformation = 0;
		x->E0 = FALSE;
		n++;
	}
	if (!n)
		return;
	x->Keys += n;
	((PKEYBOARD_CLASS_SERVICE)x->Connect.ClassService)(x->Connect.ClassDeviceObject, &in[0], &in[n], &used);
	if (used < n)
		Ps2Print("PS2KBD: class took %u of %u input records\n", used, n);
}

NTSTATUS Ps2Complete(PIRP Irp, NTSTATUS st, ULONG info)
{
	Irp->IoStatus.Status = st;
	Irp->IoStatus.Information = info;
	IofCompleteRequest(Irp, IO_NO_INCREMENT);
	return st;
}

static NTSTATUS Ps2KbdCreateClose(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
	(void)DeviceObject;
	return Ps2Complete(Irp, STATUS_SUCCESS, 0);
}

static NTSTATUS Ps2KbdInternalIoctl(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
	PPS2KBD_EXTENSION x = DeviceObject->DeviceExtension;
	PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(Irp);
	ULONG inLen = sp->Parameters.DeviceIoControl.InputBufferLength;
	ULONG outLen = sp->Parameters.DeviceIoControl.OutputBufferLength;
	PVOID buf = Irp->AssociatedIrp.SystemBuffer;
	if (Ps2MouIsDevice(DeviceObject))
		return Ps2MouInternalIoctl(DeviceObject, Irp);
	switch (sp->Parameters.DeviceIoControl.IoControlCode) {
	case IOCTL_INTERNAL_KEYBOARD_CONNECT: {
		PCONNECT_DATA c = sp->Parameters.DeviceIoControl.Type3InputBuffer;
		if (x->Connect.ClassService)
			return Ps2Complete(Irp, STATUS_SHARING_VIOLATION, 0);
		if (inLen < sizeof(CONNECT_DATA) || !c)
			return Ps2Complete(Irp, STATUS_INVALID_PARAMETER, 0);
		x->Connect = *c;
		Ps2Print("PS2KBD: class connected\n");
		return Ps2Complete(Irp, STATUS_SUCCESS, 0);
	}
	case IOCTL_INTERNAL_KEYBOARD_DISCONNECT:
		return Ps2Complete(Irp, STATUS_NOT_IMPLEMENTED, 0);
	case IOCTL_INTERNAL_KEYBOARD_ENABLE:
		x->Enabled++;
		Ps2Print("PS2KBD: enabled (%d)\n", x->Enabled);
		return Ps2Complete(Irp, STATUS_SUCCESS, 0);
	case IOCTL_INTERNAL_KEYBOARD_DISABLE:
		if (x->Enabled <= 0)
			return Ps2Complete(Irp, STATUS_DEVICE_DATA_ERROR, 0);
		x->Enabled--;
		return Ps2Complete(Irp, STATUS_SUCCESS, 0);
	case IOCTL_KEYBOARD_QUERY_ATTRIBUTES: {
		PKEYBOARD_ATTRIBUTES a = buf;
		if (outLen < sizeof(*a))
			return Ps2Complete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
		memset(a, 0, sizeof(*a));
		a->KeyboardIdentifier.Type = 4; /* 101/102-key enhanced */
		a->KeyboardMode = 1;            /* scan code set 1 */
		a->NumberOfFunctionKeys = 12;
		a->NumberOfIndicators = 3;
		a->NumberOfKeysTotal = 101;
		a->InputDataQueueLength = 100 * sizeof(KEYBOARD_INPUT_DATA);
		a->KeyRepeatMinimum.Rate = 2;
		a->KeyRepeatMinimum.Delay = 250;
		a->KeyRepeatMaximum.Rate = 30;
		a->KeyRepeatMaximum.Delay = 1000;
		return Ps2Complete(Irp, STATUS_SUCCESS, sizeof(*a));
	}
	case IOCTL_KEYBOARD_QUERY_INDICATORS: {
		PKEYBOARD_INDICATOR_PARAMETERS p = buf;
		if (outLen < sizeof(*p))
			return Ps2Complete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
		p->UnitId = 0;
		p->LedFlags = x->Leds;
		return Ps2Complete(Irp, STATUS_SUCCESS, sizeof(*p));
	}
	case IOCTL_KEYBOARD_SET_INDICATORS: {
		PKEYBOARD_INDICATOR_PARAMETERS p = buf;
		if (inLen < sizeof(*p))
			return Ps2Complete(Irp, STATUS_INVALID_PARAMETER, 0);
		x->Leds = p->LedFlags;
		if (Ps2FwHas(VV_KBDCTL))
			Ps2Fw2(VV_KBDCTL, PS2NT_KBDCTL_LEDS, p->LedFlags & 7);
		return Ps2Complete(Irp, STATUS_SUCCESS, 0);
	}
	case IOCTL_KEYBOARD_QUERY_TYPEMATIC: {
		PKEYBOARD_TYPEMATIC_PARAMETERS p = buf;
		if (outLen < sizeof(*p))
			return Ps2Complete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
		*p = x->Typematic;
		return Ps2Complete(Irp, STATUS_SUCCESS, sizeof(*p));
	}
	case IOCTL_KEYBOARD_SET_TYPEMATIC: {
		PKEYBOARD_TYPEMATIC_PARAMETERS p = buf;
		if (inLen < sizeof(*p))
			return Ps2Complete(Irp, STATUS_INVALID_PARAMETER, 0);
		/* range of QUERY_ATTRIBUTES, as the stock i8042prt checks it (DDK I8042CMN.C) */
		if (p->Rate < 2 || p->Rate > 30 || p->Delay < 250 || p->Delay > 1000)
			return Ps2Complete(Irp, STATUS_INVALID_PARAMETER, 0);
		x->Typematic = *p;
		/* the USB keyboards repeat in nthid.irx, as a PC keyboard does for i8042prt */
		if (Ps2FwHas(VV_KBDCTL))
			Ps2Fw2(VV_KBDCTL, PS2NT_KBDCTL_TYPEMATIC, (ULONG)p->Delay << 16 | p->Rate);
		return Ps2Complete(Irp, STATUS_SUCCESS, 0);
	}
	case IOCTL_KEYBOARD_QUERY_INDICATOR_TRANSLATION: {
		PKEYBOARD_INDICATOR_TRANSLATION t = buf;
		ULONG need = 2 + 3 * sizeof(INDICATOR_LIST);
		if (outLen < need)
			return Ps2Complete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
		t->NumberOfIndicatorKeys = 3;
		t->IndicatorList[0].MakeCode = 0x3a;
		t->IndicatorList[0].IndicatorFlags = 4;
		(&t->IndicatorList[0])[1].MakeCode = 0x45;
		(&t->IndicatorList[0])[1].IndicatorFlags = 2;
		(&t->IndicatorList[0])[2].MakeCode = 0x46;
		(&t->IndicatorList[0])[2].IndicatorFlags = 1;
		return Ps2Complete(Irp, STATUS_SUCCESS, need);
	}
	default:
		return Ps2Complete(Irp, STATUS_INVALID_DEVICE_REQUEST, 0);
	}
}

__attribute__((section("INIT")))
NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
	UNICODE_STRING name;
	PDEVICE_OBJECT dev;
	PPS2KBD_EXTENSION x;
	LARGE_INTEGER due;
	NTSTATUS st;
	WCHAR path[128];
	ULONG n;
	if (!Ps2FwVendor())
		return STATUS_NO_SUCH_DEVICE;
	RtlInitUnicodeString(&name, PortName);
	st = IoCreateDevice(DriverObject, sizeof(PS2KBD_EXTENSION), &name, 0x27 /* FILE_DEVICE_8042_PORT */, 0,
			    FALSE, &dev);
	if (!NT_SUCCESS(st)) {
		Ps2Print("PS2KBD: IoCreateDevice failed %08x\n", st);
		return st;
	}
	dev->Flags |= DO_BUFFERED_IO;
	x = dev->DeviceExtension;
	memset(x, 0, sizeof(*x));
	x->Typematic.Rate = 30;
	x->Typematic.Delay = 250;
	n = RegistryPath->Length / 2 < 127 ? RegistryPath->Length / 2 : 127;
	memcpy(path, RegistryPath->Buffer, n * 2);
	path[n] = 0;
	st = RtlWriteRegistryValue(RTL_REGISTRY_DEVICEMAP, BaseName, PortName, REG_SZ, path, (n + 1) * 2);
	if (!NT_SUCCESS(st))
		Ps2Print("PS2KBD: DEVICEMAP entry failed %08x\n", st);
	DriverObject->MajorFunction[IRP_MJ_CREATE] = Ps2KbdCreateClose;
	DriverObject->MajorFunction[IRP_MJ_CLOSE] = Ps2KbdCreateClose;
	DriverObject->MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = Ps2KbdInternalIoctl;
	Ps2MouCreate(DriverObject, RegistryPath);
	KeInitializeDpc(&x->Dpc, Ps2KbdDpc, dev);
	KeInitializeTimer(&x->Timer);
	due.QuadPart = -(LONGLONG)POLL_MS * 10000;
	KeSetTimerEx(&x->Timer, due, POLL_MS, &x->Dpc);
	Ps2Print("PS2KBD: \\Device\\KeyboardPort0, polling every %u ms\n", POLL_MS);
	return STATUS_SUCCESS;
}
