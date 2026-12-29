/* ps2snd: wave output device for the stock user-mode driver mmdrv.dll (design: README.md).
 * \Device\WaveOut0 with the IOCTL_WAVE_* interface of ntddwave.h; the PCM goes to the firmware
 * sound service (VV_SNDWRITE: bridge -> ntbridge on the IOP -> audsrv -> SPU2). Writes are
 * queued (cancel spin lock) and handed over by a 10 ms periodic timer DPC; a write completes
 * when all its whole sample frames are on the IOP. */
#include <sound.h>
#include "../common/ps2fw.h"
#include "ps2mix.h"

#define POLL_MS 10
#define IO_SOUND_INCREMENT 8 /* priority boost for the thread waiting on a write (as the DDK sound drivers) */
#define NAMES 10

typedef struct _PS2SND {
	LIST_ENTRY Queue;          /* write IRPs; Tail.Overlay.DriverContext[0] = bytes handed over, [1] = format */
	PFILE_OBJECT Owner;        /* the open for write (one at a time) */
	ULONG State;               /* WAVE_DD_PLAYING / WAVE_DD_STOPPED */
	ULONG Fmt, Block;          /* PS2NT_SNDFMT, bytes per sample frame */
	ULONG Base, Accepted;      /* firmware byte counter at open/reset; bytes handed over since */
	WAVE_DD_VOLUME Volume;
	ULONG Mute, MixCount;
	KTIMER Timer;
	KDPC Dpc;
	ULONG Writes, Bytes, Cancels, Opens, Dropped;
	UNICODE_STRING Link;
	WCHAR LinkBuf[32];
	WCHAR Key[160];            /* service key: values Volume (left | right << 16), Mute */
} PS2SND, *PPS2SND;

static ULONG SndWrite(const void *p, ULONG n, ULONG fmt, ULONG flags)
{
	return ((ULONG(*)(const void *, ULONG, ULONG, ULONG))Ps2FwVendor()[VV_SNDWRITE])(p, n, fmt, flags);
}

static VOID SndStatus(struct ps2nt_sndstatus *s)
{
	Ps2Fw2(VV_SNDCTL, PS2NT_SND_STATUS, (ULONG)s);
}

static NTSTATUS Done(PIRP Irp, NTSTATUS st, ULONG info)
{
	Irp->IoStatus.Status = st;
	Irp->IoStatus.Information = info;
	IofCompleteRequest(Irp, IO_NO_INCREMENT);
	return st;
}

/* a write handed over: the waiting thread (mmdrv's wave thread) gets the sound boost */
static VOID DoneWrite(PIRP Irp, NTSTATUS st, ULONG info)
{
	Irp->IoStatus.Status = st;
	Irp->IoStatus.Information = info;
	IofCompleteRequest(Irp, IO_SOUND_INCREMENT);
}

/* completes the IRPs of a local list (no lock held) */
static VOID CompleteList(PLIST_ENTRY l, NTSTATUS st)
{
	while (!IsListEmpty(l)) {
		PLIST_ENTRY e = l->Flink;
		PIRP irp = CONTAINING_RECORD(e, IRP, Tail.Overlay.ListEntry);
		RemoveEntryList(e);
		DoneWrite(irp, st, st == STATUS_SUCCESS ? IoGetCurrentIrpStackLocation(irp)->Parameters.Read.Length : 0);
	}
}

/* moves all queued IRPs to l (cancel spin lock held) */
static VOID TakeAll(PPS2SND x, PLIST_ENTRY l)
{
	while (!IsListEmpty(&x->Queue)) {
		PLIST_ENTRY e = x->Queue.Flink;
		PIRP irp = CONTAINING_RECORD(e, IRP, Tail.Overlay.ListEntry);
		RemoveEntryList(e);
		irp->CancelRoutine = NULL;
		InsertTailList(l, e);
	}
}

static VOID Cancel(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
	PPS2SND x = DeviceObject->DeviceExtension;
	RemoveEntryList(&Irp->Tail.Overlay.ListEntry);
	x->Cancels++;
	IoReleaseCancelSpinLock(Irp->CancelIrql);
	Done(Irp, STATUS_CANCELLED, 0);
}

/* bytes per sample frame of a PS2NT_SNDFMT */
static ULONG Frame(ULONG fmt)
{
	return ((fmt & PS2NT_SNDFMT(0, 16, 1)) ? 2 : 1) * ((fmt & PS2NT_SNDFMT(0, 8, 2)) ? 2 : 1);
}

/* timer DPC: queued data to the firmware while playing; the firmware takes whole frames only, so
   the rest of a write that is smaller than one frame is dropped */
static VOID Pump(PKDPC Dpc, PVOID Context, PVOID A1, PVOID A2)
{
	PDEVICE_OBJECT dev = Context;
	PPS2SND x = dev->DeviceExtension;
	LIST_ENTRY done;
	KIRQL irql;
	(void)Dpc;
	(void)A1;
	(void)A2;
	InitializeListHead(&done);
	IoAcquireCancelSpinLock(&irql);
	if (x->State == WAVE_DD_PLAYING) {
		while (!IsListEmpty(&x->Queue)) {
			PLIST_ENTRY e = x->Queue.Flink;
			PIRP irp = CONTAINING_RECORD(e, IRP, Tail.Overlay.ListEntry);
			ULONG len = IoGetCurrentIrpStackLocation(irp)->Parameters.Read.Length;
			ULONG off = (ULONG)irp->Tail.Overlay.DriverContext[0];
			ULONG fmt = (ULONG)irp->Tail.Overlay.DriverContext[1], frame = Frame(fmt);
			len -= len % frame;
			if (off < len) {
				ULONG more = (e->Flink != &x->Queue) ? PS2NT_SNDW_MORE : 0;
				LONG n = (LONG)SndWrite((PUCHAR)irp->AssociatedIrp.SystemBuffer + off, len - off, fmt, more);
				if (n < 0) {
					x->Dropped += len - off; /* no sound any more: the data is dropped */
					n = (LONG)(len - off);
				}
				off += (ULONG)n;
				x->Accepted += (ULONG)n;
				irp->Tail.Overlay.DriverContext[0] = (PVOID)off;
				if (off < len)
					break;
			}
			RemoveEntryList(e);
			irp->CancelRoutine = NULL;
			InsertTailList(&done, e);
		}
		if (IsListEmpty(&x->Queue) && x->Owner)
			Ps2Fw2(VV_SNDCTL, PS2NT_SND_POLL, 0); /* fresh position while the IOP plays the rest */
	} else if (x->Owner) {
		Ps2Fw2(VV_SNDCTL, PS2NT_SND_POLL, 0); /* paused: the pause request reaches the IOP */
	}
	IoReleaseCancelSpinLock(irql);
	CompleteList(&done, STATUS_SUCCESS);
}

static ULONG FormatOf(const WAVEFORMATEX *f, ULONG len)
{
	ULONG r;
	if (len < PCMWAVEFORMAT_SIZE || f->wFormatTag != WAVE_FORMAT_PCM)
		return 0;
	r = f->nSamplesPerSec;
	if (r != 11025 && r != 22050 && r != 44100 && r != 32000 && r != 48000)
		return 0;
	if ((f->wBitsPerSample != 8 && f->wBitsPerSample != 16) || (f->nChannels != 1 && f->nChannels != 2))
		return 0;
	if (f->nBlockAlign != f->nChannels * f->wBitsPerSample / 8)
		return 0;
	return PS2NT_SNDFMT(r, f->wBitsPerSample, f->nChannels);
}

static ULONG Played(PPS2SND x)
{
	struct ps2nt_sndstatus s;
	LONG p;
	SndStatus(&s);
	p = (LONG)(s.played - x->Base);
	if (p < 0)
		p = 0;
	if ((ULONG)p > x->Accepted)
		p = (LONG)x->Accepted;
	return (ULONG)p;
}

static const WCHAR VolumeName[] = {'V', 'o', 'l', 'u', 'm', 'e', 0};
static const WCHAR MuteName[] = {'M', 'u', 't', 'e', 0};

static VOID SetVolume(PPS2SND x)
{
	Ps2Fw2(VV_SNDCTL, PS2NT_SND_VOLUME, x->Mute ? 0 : (x->Volume.Left >> 16) | (x->Volume.Right & 0xffff0000u));
}

/* new volume (Left, Right: 0..0xffffffff) and mute: to the SPU2 and into the registry (PASSIVE_LEVEL) */
static VOID ChangeMix(PPS2SND x, ULONG left, ULONG right, ULONG mute)
{
	ULONG v = (left >> 16) | (right & 0xffff0000u);
	x->Volume.Left = left;
	x->Volume.Right = right;
	x->Mute = mute ? 1 : 0;
	x->MixCount++;
	SetVolume(x);
	RtlWriteRegistryValue(RTL_REGISTRY_ABSOLUTE, x->Key, VolumeName, REG_DWORD, &v, sizeof(v));
	RtlWriteRegistryValue(RTL_REGISTRY_ABSOLUTE, x->Key, MuteName, REG_DWORD, &x->Mute, sizeof(x->Mute));
}

/* RESET: queued IRPs out (cancelled), the IOP drops what it has, position 0 (lock held) */
static VOID Reset(PPS2SND x, PLIST_ENTRY l)
{
	struct ps2nt_sndstatus s;
	TakeAll(x, l);
	Ps2Fw2(VV_SNDCTL, PS2NT_SND_RESET, 0);
	SndStatus(&s);
	x->Base = s.sent;
	x->Accepted = 0;
	x->State = WAVE_DD_PLAYING;
}

static NTSTATUS Create(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
	PPS2SND x = DeviceObject->DeviceExtension;
	PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(Irp);
	PIO_SECURITY_CONTEXT sc = sp->Parameters.Others.Argument1;
	struct ps2nt_sndstatus s;
	KIRQL irql;
	if (!sc || !(sc->DesiredAccess & FILE_WRITE_DATA))
		return Done(Irp, STATUS_SUCCESS, 0); /* read opens: capabilities, format query, volume */
	IoAcquireCancelSpinLock(&irql);
	if (x->Owner) {
		IoReleaseCancelSpinLock(irql);
		Ps2Print("PS2SND: second open for playing refused (busy)\n");
		return Done(Irp, STATUS_DEVICE_BUSY, 0);
	}
	x->Owner = sp->FileObject;
	x->State = WAVE_DD_PLAYING;
	x->Fmt = PS2NT_SNDFMT(11025, 8, 1);
	x->Block = 1;
	SndStatus(&s);
	x->Base = s.sent;
	x->Accepted = 0;
	x->Opens++;
	Ps2Fw2(VV_SNDCTL, PS2NT_SND_RESUME, 0);
	IoReleaseCancelSpinLock(irql);
	return Done(Irp, STATUS_SUCCESS, 0);
}

static NTSTATUS Cleanup(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
	PPS2SND x = DeviceObject->DeviceExtension;
	PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(Irp);
	LIST_ENTRY l;
	KIRQL irql;
	BOOLEAN drop;
	InitializeListHead(&l);
	IoAcquireCancelSpinLock(&irql);
	if (x->Owner && sp->FileObject == x->Owner) {
		drop = !IsListEmpty(&x->Queue) || x->State != WAVE_DD_PLAYING;
		if (drop)
			Reset(x, &l); /* closed while paused or with data still queued: the IOP drops it too */
		x->Owner = NULL;
		Ps2Print("PS2SND: close: %u writes, %u bytes, %u cancelled%s (opens %u)\n", x->Writes, x->Bytes, x->Cancels,
			 drop ? ", rest dropped" : "", x->Opens);
	}
	IoReleaseCancelSpinLock(irql);
	CompleteList(&l, STATUS_CANCELLED);
	return Done(Irp, STATUS_SUCCESS, 0);
}

static NTSTATUS Close(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
	(void)DeviceObject;
	return Done(Irp, STATUS_SUCCESS, 0);
}

static NTSTATUS Write(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
	PPS2SND x = DeviceObject->DeviceExtension;
	PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(Irp);
	KIRQL irql;
	if (!x->Owner || sp->FileObject != x->Owner)
		return Done(Irp, STATUS_ACCESS_DENIED, 0);
	Irp->Tail.Overlay.DriverContext[0] = 0;
	IoAcquireCancelSpinLock(&irql);
	if (Irp->Cancel) {
		IoReleaseCancelSpinLock(irql);
		return Done(Irp, STATUS_CANCELLED, 0);
	}
	Irp->Tail.Overlay.DriverContext[1] = (PVOID)x->Fmt;
	x->Writes++;
	x->Bytes += sp->Parameters.Read.Length;
	Irp->CancelRoutine = Cancel;
	IoMarkIrpPending(Irp);
	InsertTailList(&x->Queue, &Irp->Tail.Overlay.ListEntry);
	IoReleaseCancelSpinLock(irql);
	KeInsertQueueDpc(&x->Dpc, NULL, NULL); /* start at once, not at the next tick */
	return STATUS_PENDING;
}

static const WCHAR PName[] = {'P', 'S', '2', ' ', 'S', 'P', 'U', '2', ' ', 'w', 'a', 'v', 'e', ' ', 'o', 'u', 't', 0};

static NTSTATUS Ioctl(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
	PPS2SND x = DeviceObject->DeviceExtension;
	PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(Irp);
	ULONG in = sp->Parameters.DeviceIoControl.InputBufferLength;
	ULONG out = sp->Parameters.DeviceIoControl.OutputBufferLength;
	PVOID buf = Irp->AssociatedIrp.SystemBuffer;
	BOOLEAN owner = sp->FileObject == x->Owner && x->Owner;
	LIST_ENTRY l;
	KIRQL irql;
	switch (sp->Parameters.DeviceIoControl.IoControlCode) {
	case IOCTL_WAVE_GET_CAPABILITIES: {
		WAVEOUTCAPSW c;
		ULONG n = out < sizeof(c) ? out : sizeof(c);
		memset(&c, 0, sizeof(c));
		c.wMid = MM_UNMAPPED;
		c.wPid = MM_PID_UNMAPPED;
		c.vDriverVersion = 0x0100;
		memcpy(c.szPname, PName, sizeof(PName));
		c.dwFormats = 0xfff; /* 1M08 .. 4S16 */
		c.wChannels = 2;
		c.dwSupport = WAVECAPS_VOLUME;
		memcpy(buf, &c, n);
		return Done(Irp, STATUS_SUCCESS, n);
	}
	case IOCTL_WAVE_QUERY_FORMAT:
		return Done(Irp, FormatOf(buf, in) ? STATUS_SUCCESS : STATUS_NOT_SUPPORTED, 0);
	case IOCTL_WAVE_SET_FORMAT: {
		ULONG f = FormatOf(buf, in);
		if (!owner)
			return Done(Irp, STATUS_ACCESS_DENIED, 0);
		if (!f)
			return Done(Irp, STATUS_NOT_SUPPORTED, 0);
		IoAcquireCancelSpinLock(&irql);
		x->Fmt = f;
		x->Block = ((const WAVEFORMATEX *)buf)->nBlockAlign;
		IoReleaseCancelSpinLock(irql);
		Ps2Print("PS2SND: format %u Hz, %u bit, %u channel(s)\n", ((const WAVEFORMATEX *)buf)->nSamplesPerSec,
			 ((const WAVEFORMATEX *)buf)->wBitsPerSample, ((const WAVEFORMATEX *)buf)->nChannels);
		return Done(Irp, STATUS_SUCCESS, 0);
	}
	case IOCTL_WAVE_SET_STATE: {
		ULONG s;
		if (!owner)
			return Done(Irp, STATUS_ACCESS_DENIED, 0);
		if (in < sizeof(ULONG))
			return Done(Irp, STATUS_BUFFER_TOO_SMALL, 0);
		s = *(PULONG)buf;
		InitializeListHead(&l);
		IoAcquireCancelSpinLock(&irql);
		if (s == WAVE_DD_RESET) {
			Reset(x, &l);
		} else if (s == WAVE_DD_STOP) {
			x->State = WAVE_DD_STOPPED;
			Ps2Fw2(VV_SNDCTL, PS2NT_SND_PAUSE, 0);
		} else if (s == WAVE_DD_PLAY) {
			x->State = WAVE_DD_PLAYING;
			Ps2Fw2(VV_SNDCTL, PS2NT_SND_RESUME, 0);
		} else {
			IoReleaseCancelSpinLock(irql);
			return Done(Irp, STATUS_INVALID_PARAMETER, 0);
		}
		IoReleaseCancelSpinLock(irql);
		CompleteList(&l, STATUS_CANCELLED);
		if (s == WAVE_DD_PLAY)
			KeInsertQueueDpc(&x->Dpc, NULL, NULL);
		return Done(Irp, STATUS_SUCCESS, 0);
	}
	case IOCTL_WAVE_GET_STATE: {
		struct ps2nt_sndstatus s;
		if (out < sizeof(ULONG))
			return Done(Irp, STATUS_BUFFER_TOO_SMALL, 0);
		SndStatus(&s);
		*(PULONG)buf = x->State == WAVE_DD_STOPPED ? WAVE_DD_STOPPED
			       : (IsListEmpty(&x->Queue) && s.state == PS2NT_SNDS_IDLE) ? WAVE_DD_IDLE : WAVE_DD_PLAYING;
		return Done(Irp, STATUS_SUCCESS, sizeof(ULONG));
	}
	case IOCTL_WAVE_GET_POSITION: {
		PWAVE_DD_POSITION p = buf;
		if (out < sizeof(*p))
			return Done(Irp, STATUS_BUFFER_TOO_SMALL, 0);
		IoAcquireCancelSpinLock(&irql);
		p->ByteCount = Played(x);
		p->SampleCount = x->Block ? p->ByteCount / x->Block : p->ByteCount;
		IoReleaseCancelSpinLock(irql);
		return Done(Irp, STATUS_SUCCESS, sizeof(*p));
	}
	case IOCTL_WAVE_SET_VOLUME:
		if (in < sizeof(WAVE_DD_VOLUME))
			return Done(Irp, STATUS_BUFFER_TOO_SMALL, 0);
		ChangeMix(x, ((PWAVE_DD_VOLUME)buf)->Left, ((PWAVE_DD_VOLUME)buf)->Right, x->Mute);
		return Done(Irp, STATUS_SUCCESS, 0);
	case IOCTL_WAVE_GET_VOLUME:
		if (out < sizeof(WAVE_DD_VOLUME))
			return Done(Irp, STATUS_BUFFER_TOO_SMALL, 0);
		*(PWAVE_DD_VOLUME)buf = x->Volume;
		return Done(Irp, STATUS_SUCCESS, sizeof(WAVE_DD_VOLUME));
	case IOCTL_PS2SND_SET_MIX: {
		PS2SND_MIX *m = buf;
		if (in < sizeof(*m))
			return Done(Irp, STATUS_BUFFER_TOO_SMALL, 0);
		if (m->Left > 0xffff || m->Right > 0xffff)
			return Done(Irp, STATUS_INVALID_PARAMETER, 0);
		ChangeMix(x, m->Left * 0x10001u, m->Right * 0x10001u, m->Mute);
		return Done(Irp, STATUS_SUCCESS, 0);
	}
	case IOCTL_PS2SND_GET_MIX: {
		PS2SND_MIX *m = buf;
		if (out < sizeof(*m))
			return Done(Irp, STATUS_BUFFER_TOO_SMALL, 0);
		m->Left = x->Volume.Left >> 16;
		m->Right = x->Volume.Right >> 16;
		m->Mute = x->Mute;
		m->Count = x->MixCount;
		return Done(Irp, STATUS_SUCCESS, sizeof(*m));
	}
	default:
		return Done(Irp, STATUS_NOT_SUPPORTED, 0);
	}
}

static VOID Unload(PDRIVER_OBJECT DriverObject)
{
	PDEVICE_OBJECT dev = DriverObject->DeviceObject;
	if (dev) {
		PPS2SND x = dev->DeviceExtension;
		KeCancelTimer(&x->Timer);
		IoDeleteSymbolicLink(&x->Link);
		IoDeleteDevice(dev);
	}
	Ps2Print("PS2SND: unloaded\n");
}

static VOID Num(PWCHAR p, ULONG n)
{
	p[0] = (WCHAR)('0' + n);
	p[1] = 0;
}

/* the volume of the last session (default: full) */
__attribute__((section("INIT")))
static VOID LoadMix(PPS2SND x, PUNICODE_STRING RegistryPath)
{
	RTL_QUERY_REGISTRY_TABLE t[3];
	ULONG v = 0xffffffffu, mute = 0, n = RegistryPath->Length;
	if (n > sizeof(x->Key) - sizeof(WCHAR))
		n = 0;
	memcpy(x->Key, RegistryPath->Buffer, n);
	x->Key[n / sizeof(WCHAR)] = 0;
	memset(t, 0, sizeof(t));
	t[0].Flags = t[1].Flags = RTL_QUERY_REGISTRY_DIRECT;
	t[0].Name = VolumeName;
	t[0].EntryContext = &v;
	t[1].Name = MuteName;
	t[1].EntryContext = &mute;
	if (n)
		RtlQueryRegistryValues(RTL_REGISTRY_ABSOLUTE, x->Key, t, NULL, NULL);
	x->Volume.Left = (v & 0xffff) * 0x10001u;
	x->Volume.Right = (v >> 16) * 0x10001u;
	x->Mute = mute ? 1 : 0;
	SetVolume(x);
}

__attribute__((section("INIT")))
NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
	static const WCHAR dn[] = {'\\', 'D', 'e', 'v', 'i', 'c', 'e', '\\', 'W', 'a', 'v', 'e', 'O', 'u', 't', 0};
	static const WCHAR ln[] = {'\\', 'D', 'o', 's', 'D', 'e', 'v', 'i', 'c', 'e', 's', '\\', 'W', 'a', 'v', 'e', 'O',
				   'u', 't', 0};
	WCHAR name[24];
	UNICODE_STRING us;
	PDEVICE_OBJECT dev = NULL;
	PPS2SND x;
	struct ps2nt_sndinfo si;
	LARGE_INTEGER due;
	NTSTATUS st = STATUS_UNSUCCESSFUL;
	ULONG i;
	DriverObject->DriverUnload = Unload;
	if (!Ps2FwVendor() || !Ps2FwHas(VV_SNDCTL) || (LONG)Ps2Fw1(VV_SNDINFO, (ULONG)&si) != 0) {
		/* success without a device: no "service failed" message, mmdrv finds no WaveOut device */
		Ps2Print("PS2SND: no sound in the firmware (SOUND=0, no audsrv, or an older ps2arc): no device\n");
		return STATUS_SUCCESS;
	}
	for (i = 0; i < NAMES; i++) {
		memcpy(name, dn, sizeof(dn));
		Num(name + ARRAYSIZE(dn) - 1, i);
		RtlInitUnicodeString(&us, name);
		st = IoCreateDevice(DriverObject, sizeof(PS2SND), &us, FILE_DEVICE_SOUND, 0, FALSE, &dev);
		if (NT_SUCCESS(st))
			break;
	}
	if (!NT_SUCCESS(st)) {
		Ps2Print("PS2SND: IoCreateDevice failed %08x\n", st);
		return st;
	}
	dev->Flags |= DO_BUFFERED_IO;
	x = dev->DeviceExtension;
	memset(x, 0, sizeof(*x));
	InitializeListHead(&x->Queue);
	x->State = WAVE_DD_PLAYING;
	x->Fmt = PS2NT_SNDFMT(11025, 8, 1);
	x->Block = 1;
	LoadMix(x, RegistryPath);
	memcpy(x->LinkBuf, ln, sizeof(ln));
	Num(x->LinkBuf + ARRAYSIZE(ln) - 1, i);
	RtlInitUnicodeString(&x->Link, x->LinkBuf);
	st = IoCreateSymbolicLink(&x->Link, &us);
	if (!NT_SUCCESS(st)) {
		Ps2Print("PS2SND: IoCreateSymbolicLink failed %08x\n", st);
		IoDeleteDevice(dev);
		return st;
	}
	DriverObject->MajorFunction[IRP_MJ_CREATE] = Create;
	DriverObject->MajorFunction[IRP_MJ_CLOSE] = Close;
	DriverObject->MajorFunction[IRP_MJ_CLEANUP] = Cleanup;
	DriverObject->MajorFunction[IRP_MJ_WRITE] = Write;
	DriverObject->MajorFunction[IRP_MJ_DEVICE_CONTROL] = Ioctl;
	KeInitializeDpc(&x->Dpc, Pump, dev);
	KeInitializeTimer(&x->Timer);
	due.QuadPart = -(LONGLONG)POLL_MS * 10000;
	KeSetTimerEx(&x->Timer, due, POLL_MS, &x->Dpc);
	Ps2Print("PS2SND: \\Device\\WaveOut%u (%s, IOP ring %u KB), polling every %u ms, volume %04x %04x mute %u\n", i,
		 si.name, si.ring >> 10, POLL_MS, x->Volume.Left >> 16, x->Volume.Right >> 16, x->Mute);
	return STATUS_SUCCESS;
}
