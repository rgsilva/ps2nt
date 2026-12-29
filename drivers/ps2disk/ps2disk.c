/* ps2disk: SCSI miniport for the ps2arc firmware block units (VV_BLKINFO/VV_BLKIO/VV_BLKPOLL).
 * One bus; firmware unit N is target N, LUN 0. No interrupt: a request that the firmware
 * finishes at once completes inside HwStartIo; a pending one is polled from the miniport timer.
 * Buffers are mapped (MapBuffers): Srb->DataBuffer is a system virtual address.
 * Hard-disk data goes through the FP filter (fpfilter.h) unless PS2FPFILTER=0. */
#include <scsi.h>
#include "../common/ps2fw.h"
#include "fpfilter.h"

#define MAX_UNITS 5
#ifndef SCSIOP_MODE_SELECT10
#define SCSIOP_MODE_SELECT10 0x55
#endif
#define POLL_US 1000

typedef struct _PS2DISK_EXTENSION {
	BOOLEAN Present[MAX_UNITS];
	struct ps2nt_blkinfo Info[MAX_UNITS];
	UCHAR SenseKey[MAX_UNITS], Asc[MAX_UNITS];
	PSCSI_REQUEST_BLOCK Pending;
	struct ps2nt_blkreq Req;
	/* rest of a write that the FP filter splits: a corrected sector goes out alone from Bounce */
	ULONG Lba, Left;
	PUCHAR Buf;
	ULONG Requests, Pendings;
	ULONG CycLo, CycK, LogAt, LogSum; /* FP filter: CPU cycles (rest, thousands), last log line */
} PS2DISK_EXTENSION, *PPS2DISK_EXTENSION;

static BOOLEAN AdapterFound, Filter;
static ULONG Bounce[128] __attribute__((aligned(64)));

static inline ULONG Count(VOID)
{
	ULONG v;
	__asm__ volatile("mfc0 %0, $9" : "=r"(v));
	return v;
}

static ULONG Be32(const UCHAR *p)
{
	return (ULONG)p[0] << 24 | (ULONG)p[1] << 16 | (ULONG)p[2] << 8 | p[3];
}

static VOID PutBe32(UCHAR *p, ULONG v)
{
	p[0] = (UCHAR)(v >> 24);
	p[1] = (UCHAR)(v >> 16);
	p[2] = (UCHAR)(v >> 8);
	p[3] = (UCHAR)v;
}

static VOID Copy(UCHAR *d, const char *s, ULONG n)
{
	ULONG i;
	for (i = 0; i < n; i++)
		d[i] = (UCHAR)(*s ? *s++ : ' ');
}

/* CHECK CONDITION with sense; autosense data when the class driver gave a buffer */
static UCHAR Fail(PPS2DISK_EXTENSION x, PSCSI_REQUEST_BLOCK Srb, UCHAR key, UCHAR asc)
{
	ULONG t = Srb->TargetId;
	UCHAR st = SRB_STATUS_ERROR;
	x->SenseKey[t] = key;
	x->Asc[t] = asc;
	Srb->ScsiStatus = SCSISTAT_CHECK_CONDITION;
	Srb->DataTransferLength = 0;
	if (Srb->SenseInfoBuffer && Srb->SenseInfoBufferLength && !(Srb->SrbFlags & SRB_FLAGS_DISABLE_AUTOSENSE)) {
		PSENSE_DATA s = Srb->SenseInfoBuffer;
		ULONG n = Srb->SenseInfoBufferLength < sizeof(SENSE_DATA) ? Srb->SenseInfoBufferLength : sizeof(SENSE_DATA);
		memset(s, 0, n);
		s->ErrorCode = 0x70;
		if (n > 2)
			s->SenseKey = key;
		if (n > 7)
			s->AdditionalSenseLength = sizeof(SENSE_DATA) - 8;
		if (n > 12)
			s->AdditionalSenseCode = asc;
		Srb->SenseInfoBufferLength = (UCHAR)n;
		st |= SRB_STATUS_AUTOSENSE_VALID;
		x->SenseKey[t] = 0;
		x->Asc[t] = 0;
	}
	return st;
}

/* data-in command: zero-filled buffer, then the data */
static PUCHAR DataIn(PSCSI_REQUEST_BLOCK Srb)
{
	if (Srb->DataBuffer && Srb->DataTransferLength)
		memset(Srb->DataBuffer, 0, Srb->DataTransferLength);
	return Srb->DataBuffer;
}

static UCHAR FinishIo(PPS2DISK_EXTENSION x, PSCSI_REQUEST_BLOCK Srb)
{
	switch (x->Req.status) {
	case PS2NT_BLKS_OK:
		Srb->ScsiStatus = SCSISTAT_GOOD;
		return SRB_STATUS_SUCCESS;
	case PS2NT_BLKS_RANGE:
		return Fail(x, Srb, SCSI_SENSE_ILLEGAL_REQUEST, SCSI_ADSENSE_ILLEGAL_BLOCK);
	case PS2NT_BLKS_RO:
		return Fail(x, Srb, SCSI_SENSE_DATA_PROTECT, SCSI_ADSENSE_WRITE_PROTECT);
	case PS2NT_BLKS_NOTREADY:
		return Fail(x, Srb, SCSI_SENSE_NOT_READY, SCSI_ADSENSE_LUN_NOT_READY);
	default:
		return Fail(x, Srb, SCSI_SENSE_MEDIUM_ERROR, 0);
	}
}

/* flexible disk page (5) of a 1.44 MB drive: disk.sys leaves such a unit to sfloppy.sys, which makes
   \Device\FloppyN of it */
static const UCHAR FlexPage[32] = {5, 30, 0x01, 0xf4, 2, 18, 0x02, 0x00, 0, 80, [28] = 0x01, [29] = 0x2c};

/* MODE SENSE(6/10): header; for the CD-ROM also a block descriptor (2048) and the read error
   recovery page 1 that cdrom.sys asks for at init */
static UCHAR ModeSense(PPS2DISK_EXTENSION x, PSCSI_REQUEST_BLOCK Srb, struct ps2nt_blkinfo *bi, BOOLEAN ten)
{
	UCHAR buf[8 + 8 + 32], *p, *d;
	PUCHAR cdb = Srb->Cdb;
	ULONG hl = ten ? 8 : 4, n, page = cdb[2] & 0x3f;
	BOOLEAN cd = bi->type == PS2NT_BLK_CDROM, dbd = (cdb[1] & 8) != 0;
	d = DataIn(Srb);
	if (!d || Srb->DataTransferLength < hl)
		return Fail(x, Srb, SCSI_SENSE_ILLEGAL_REQUEST, SCSI_ADSENSE_INVALID_CDB);
	memset(buf, 0, sizeof(buf));
	p = buf + hl;
	if (cd && !dbd) {
		p[5] = (UCHAR)(bi->sector_size >> 16);
		p[6] = (UCHAR)(bi->sector_size >> 8);
		p[7] = (UCHAR)bi->sector_size;
		p += 8;
	}
	if (cd && (page == 1 || page == 0x3f)) {
		p[0] = 1;
		p[1] = 10;
		p += 12;
	}
	if ((bi->flags & PS2NT_BLKF_FLOPPY) && (page == 5 || page == 0x3f)) {
		memcpy(p, FlexPage, sizeof(FlexPage));
		p += sizeof(FlexPage);
	}
	n = (ULONG)(p - buf);
	if (ten) {
		buf[1] = (UCHAR)(n - 2);
		buf[3] = (bi->flags & PS2NT_BLKF_RO) ? 0x80 : 0;
		buf[7] = cd && !dbd ? 8 : 0;
	} else {
		buf[0] = (UCHAR)(n - 1);
		buf[2] = (bi->flags & PS2NT_BLKF_RO) ? 0x80 : 0;
		buf[3] = cd && !dbd ? 8 : 0;
	}
	if (n > Srb->DataTransferLength)
		n = Srb->DataTransferLength;
	memcpy(d, buf, n);
	Srb->DataTransferLength = n;
	return SRB_STATUS_SUCCESS;
}

static VOID PutAddr(UCHAR *a, ULONG lba, BOOLEAN msf)
{
	if (msf) {
		lba += 150;
		a[0] = 0;
		a[1] = (UCHAR)(lba / (75 * 60));
		a[2] = (UCHAR)(lba / 75 % 60);
		a[3] = (UCHAR)(lba % 75);
	} else {
		PutBe32(a, lba);
	}
}

/* READ TOC: one data track (1) and the lead-out; format 1 = last session (session 1, track 1) */
static UCHAR ReadToc(PPS2DISK_EXTENSION x, PSCSI_REQUEST_BLOCK Srb, struct ps2nt_blkinfo *bi)
{
	PUCHAR cdb = Srb->Cdb, d = DataIn(Srb);
	UCHAR buf[20];
	BOOLEAN msf = (cdb[1] & 2) != 0;
	ULONG format = cdb[9] >> 6, n;
	if (!d)
		return Fail(x, Srb, SCSI_SENSE_ILLEGAL_REQUEST, SCSI_ADSENSE_INVALID_CDB);
	memset(buf, 0, sizeof(buf));
	buf[2] = 1;
	buf[3] = 1;
	buf[5] = 0x14; /* ADR 1, control 4: data track */
	buf[6] = 1;
	PutAddr(buf + 8, 0, msf);
	if (format == 1) {
		buf[1] = 10;
		n = 12;
	} else {
		buf[1] = 18;
		buf[13] = 0x14;
		buf[14] = 0xaa;
		PutAddr(buf + 16, bi->sectors_lo, msf);
		n = 20;
	}
	if (n > Srb->DataTransferLength)
		n = Srb->DataTransferLength;
	memcpy(d, buf, n);
	Srb->DataTransferLength = n;
	return SRB_STATUS_SUCCESS;
}

static VOID AddCycles(PPS2DISK_EXTENSION x, ULONG n)
{
	x->CycLo += n;
	x->CycK += x->CycLo / 1000;
	x->CycLo %= 1000;
}

/* "STAT|" lines go to the firmware's log file too */
static VOID FilterLog(PPS2DISK_EXTENSION x, BOOLEAN last)
{
	ULONG sum = FpStats.Corrected + FpStats.Stored;
	if (!Filter || sum == x->LogSum || (!last && x->LogSum && x->Requests - x->LogAt < 256))
		return;
	x->LogSum = sum;
	x->LogAt = x->Requests;
	Ps2Print("STAT| fp filter: corrected %u, stored as stock %u, compared %u of %u sectors, files %x, cpu %u k cycles\n",
		 FpStats.Corrected, FpStats.Stored, FpStats.Compared, FpStats.Sectors, FpStats.Files, x->CycK);
}

static BOOLEAN Filtered(PPS2DISK_EXTENSION x, ULONG t)
{
	return Filter && x->Info[t].type == PS2NT_BLK_DISK && x->Info[t].sector_size == 512 &&
	       !(x->Info[t].flags & PS2NT_BLKF_FLOPPY);
}

/* a read or write request is done on the firmware side: corrects read data */
static UCHAR FinishData(PPS2DISK_EXTENSION x, PSCSI_REQUEST_BLOCK Srb)
{
	if (x->Req.status == PS2NT_BLKS_OK && x->Req.op == PS2NT_BLK_READ && Filtered(x, Srb->TargetId)) {
		ULONG c = Count();
		FpFilterRead((PUCHAR)x->Req.buf, x->Req.count);
		AddCycles(x, Count() - c);
		FilterLog(x, FALSE);
	}
	return FinishIo(x, Srb);
}

/* gives x->Req to the firmware, which keeps the pointer until VV_BLKIO or VV_BLKPOLL returns
   PS2NT_BLK_DONE; returns SRB_STATUS_PENDING when the firmware has not finished */
static UCHAR Submit(PPS2DISK_EXTENSION x, PSCSI_REQUEST_BLOCK Srb, ULONG op, ULONG lba, ULONG count, ULONG buf)
{
	x->Req.op = op;
	x->Req.unit = Srb->TargetId;
	x->Req.lba_lo = lba;
	x->Req.lba_hi = 0;
	x->Req.count = count;
	x->Req.buf = buf;
	x->Req.status = PS2NT_BLKS_IO;
	x->Requests++;
	if (Ps2Fw1(VV_BLKIO, (ULONG)&x->Req) == PS2NT_BLK_PENDING) {
		x->Pendings++;
		return SRB_STATUS_PENDING;
	}
	return FinishData(x, Srb);
}

/* next part of a write */
static UCHAR NextWrite(PPS2DISK_EXTENSION x, PSCSI_REQUEST_BLOCK Srb)
{
	UCHAR st = SRB_STATUS_SUCCESS;
	while (x->Left) {
		ULONG c = Count(), n = FpFilterFindWrite(x->Buf, x->Left);
		PUCHAR p = x->Buf;
		if (!n) {
			memcpy(Bounce, x->Buf, 512);
			FpFilterRestore((PUCHAR)Bounce);
			p = (PUCHAR)Bounce;
			n = 1;
		}
		AddCycles(x, Count() - c);
		x->Lba += n;
		x->Left -= n;
		x->Buf += n * 512;
		st = Submit(x, Srb, PS2NT_BLK_WRITE, x->Lba - n, n, (ULONG)p);
		if (st != SRB_STATUS_SUCCESS)
			return st;
	}
	FilterLog(x, FALSE);
	return st;
}

static UCHAR ReadWrite(PPS2DISK_EXTENSION x, PSCSI_REQUEST_BLOCK Srb, ULONG op, ULONG lba, ULONG count)
{
	ULONG t = Srb->TargetId, ss = x->Info[t].sector_size;
	if ((x->Info[t].flags & PS2NT_BLKF_RO) && op == PS2NT_BLK_WRITE)
		return Fail(x, Srb, SCSI_SENSE_DATA_PROTECT, SCSI_ADSENSE_WRITE_PROTECT);
	if (count == 0) {
		Srb->ScsiStatus = SCSISTAT_GOOD;
		return SRB_STATUS_SUCCESS;
	}
	if (Srb->DataTransferLength < count * ss || !Srb->DataBuffer)
		return Fail(x, Srb, SCSI_SENSE_ILLEGAL_REQUEST, SCSI_ADSENSE_INVALID_CDB);
	x->Left = 0;
	if (op == PS2NT_BLK_WRITE && Filtered(x, t)) {
		x->Lba = lba;
		x->Left = count;
		x->Buf = Srb->DataBuffer;
		FpStats.Sectors += count;
		return NextWrite(x, Srb);
	}
	return Submit(x, Srb, op, lba, count, (ULONG)Srb->DataBuffer);
}

static UCHAR ExecuteScsi(PPS2DISK_EXTENSION x, PSCSI_REQUEST_BLOCK Srb)
{
	PUCHAR cdb = Srb->Cdb, d;
	ULONG t = Srb->TargetId, n;
	struct ps2nt_blkinfo *bi;
	if (Srb->PathId != 0 || t >= MAX_UNITS || !x->Present[t])
		return SRB_STATUS_SELECTION_TIMEOUT;
	if (Srb->Lun != 0)
		return SRB_STATUS_SELECTION_TIMEOUT;
	bi = &x->Info[t];
	Srb->ScsiStatus = SCSISTAT_GOOD;
	switch (cdb[0]) {
	case SCSIOP_TEST_UNIT_READY:
	case SCSIOP_REZERO_UNIT:
	case SCSIOP_SEEK6:
	case SCSIOP_SEEK:
	case SCSIOP_START_STOP_UNIT:
	case SCSIOP_MEDIUM_REMOVAL:
	case SCSIOP_RESERVE_UNIT:
	case SCSIOP_RELEASE_UNIT:
	case SCSIOP_VERIFY6:
		Srb->DataTransferLength = 0;
		return SRB_STATUS_SUCCESS;
	case SCSIOP_VERIFY: {
		ULONG lba = Be32(cdb + 2), cnt = (ULONG)cdb[7] << 8 | cdb[8];
		Srb->DataTransferLength = 0;
		if (lba >= bi->sectors_lo || cnt > bi->sectors_lo - lba)
			return Fail(x, Srb, SCSI_SENSE_ILLEGAL_REQUEST, SCSI_ADSENSE_ILLEGAL_BLOCK);
		return SRB_STATUS_SUCCESS;
	}
	case SCSIOP_SYNCHRONIZE_CACHE:
		Srb->DataTransferLength = 0;
		return Submit(x, Srb, PS2NT_BLK_FLUSH, 0, 0, 0);
	case SCSIOP_REQUEST_SENSE: {
		PSENSE_DATA s = (PSENSE_DATA)DataIn(Srb);
		if (!s || Srb->DataTransferLength < 14)
			return Fail(x, Srb, SCSI_SENSE_ILLEGAL_REQUEST, SCSI_ADSENSE_INVALID_CDB);
		s->ErrorCode = 0x70;
		s->SenseKey = x->SenseKey[t];
		s->AdditionalSenseLength = sizeof(SENSE_DATA) - 8;
		s->AdditionalSenseCode = x->Asc[t];
		x->SenseKey[t] = 0;
		x->Asc[t] = 0;
		if (Srb->DataTransferLength > sizeof(SENSE_DATA))
			Srb->DataTransferLength = sizeof(SENSE_DATA);
		return SRB_STATUS_SUCCESS;
	}
	case SCSIOP_INQUIRY: {
		PINQUIRYDATA q = (PINQUIRYDATA)DataIn(Srb);
		UCHAR tmp[sizeof(INQUIRYDATA)];
		PINQUIRYDATA p = (PINQUIRYDATA)tmp;
		if (!q || (cdb[1] & 1))
			return Fail(x, Srb, SCSI_SENSE_ILLEGAL_REQUEST, SCSI_ADSENSE_INVALID_CDB);
		memset(tmp, 0, sizeof(tmp));
		p->DeviceType = bi->type == PS2NT_BLK_CDROM ? READ_ONLY_DIRECT_ACCESS_DEVICE : DIRECT_ACCESS_DEVICE;
		p->RemovableMedia = (bi->flags & PS2NT_BLKF_REMOVABLE) ? 0x80 : 0;
		p->Versions = 2;
		p->ResponseDataFormat = 2;
		p->AdditionalLength = sizeof(INQUIRYDATA) - 5;
		Copy(p->VendorId, "PS2", 8);
		Copy(p->ProductId, bi->name, 16);
		/* "FP1": filter on (HKLM\HARDWARE\DEVICEMAP\Scsi, Identifier) */
		Copy(p->ProductRevisionLevel, Filtered(x, t) ? "FP1" : "1.0", 4);
		n = Srb->DataTransferLength < sizeof(tmp) ? Srb->DataTransferLength : sizeof(tmp);
		memcpy(q, tmp, n);
		return SRB_STATUS_SUCCESS;
	}
	case SCSIOP_READ_CAPACITY:
		d = DataIn(Srb);
		if (!d || Srb->DataTransferLength < 8)
			return Fail(x, Srb, SCSI_SENSE_ILLEGAL_REQUEST, SCSI_ADSENSE_INVALID_CDB);
		PutBe32(d, bi->sectors_hi ? 0xffffffffu : bi->sectors_lo - 1);
		PutBe32(d + 4, bi->sector_size);
		Srb->DataTransferLength = 8;
		return SRB_STATUS_SUCCESS;
	case SCSIOP_MODE_SENSE:
	case SCSIOP_MODE_SENSE10:
		return ModeSense(x, Srb, bi, cdb[0] == SCSIOP_MODE_SENSE10);
	case SCSIOP_MODE_SELECT:
	case SCSIOP_MODE_SELECT10:
		Srb->DataTransferLength = 0;
		return SRB_STATUS_SUCCESS;
	case SCSIOP_READ_TOC:
		if (bi->type != PS2NT_BLK_CDROM)
			return Fail(x, Srb, SCSI_SENSE_ILLEGAL_REQUEST, SCSI_ADSENSE_ILLEGAL_COMMAND);
		return ReadToc(x, Srb, bi);
	case SCSIOP_READ6:
	case SCSIOP_WRITE6:
		n = cdb[4] ? cdb[4] : 256;
		return ReadWrite(x, Srb, cdb[0] == SCSIOP_READ6 ? PS2NT_BLK_READ : PS2NT_BLK_WRITE,
				 (ULONG)(cdb[1] & 0x1f) << 16 | (ULONG)cdb[2] << 8 | cdb[3], n);
	case SCSIOP_READ:
	case SCSIOP_WRITE:
		return ReadWrite(x, Srb, cdb[0] == SCSIOP_READ ? PS2NT_BLK_READ : PS2NT_BLK_WRITE, Be32(cdb + 2),
				 (ULONG)cdb[7] << 8 | cdb[8]);
	default:
		return Fail(x, Srb, SCSI_SENSE_ILLEGAL_REQUEST, SCSI_ADSENSE_ILLEGAL_COMMAND);
	}
}

static VOID Complete(PPS2DISK_EXTENSION x, PSCSI_REQUEST_BLOCK Srb, UCHAR status)
{
	Srb->SrbStatus = status;
	ScsiPortNotification(RequestComplete, x, Srb);
	ScsiPortNotification(NextRequest, x, NULL);
}

static VOID Ps2DiskTimer(PVOID DeviceExtension)
{
	PPS2DISK_EXTENSION x = DeviceExtension;
	PSCSI_REQUEST_BLOCK Srb = x->Pending;
	UCHAR status;
	if (!Srb)
		return;
	if (Ps2Fw1(VV_BLKPOLL, (ULONG)&x->Req) == PS2NT_BLK_PENDING) {
		ScsiPortNotification(RequestTimerCall, x, Ps2DiskTimer, POLL_US);
		return;
	}
	status = FinishData(x, Srb);
	if (status == SRB_STATUS_SUCCESS && x->Req.op == PS2NT_BLK_WRITE && x->Left)
		status = NextWrite(x, Srb);
	if (status == SRB_STATUS_PENDING) {
		ScsiPortNotification(RequestTimerCall, x, Ps2DiskTimer, POLL_US);
		return;
	}
	x->Pending = NULL;
	Complete(x, Srb, status);
}

static BOOLEAN Ps2DiskStartIo(PVOID DeviceExtension, PSCSI_REQUEST_BLOCK Srb)
{
	PPS2DISK_EXTENSION x = DeviceExtension;
	UCHAR status;
	switch (Srb->Function) {
	case SRB_FUNCTION_EXECUTE_SCSI:
		status = ExecuteScsi(x, Srb);
		if (status == SRB_STATUS_PENDING) {
			x->Pending = Srb;
			ScsiPortNotification(RequestTimerCall, x, Ps2DiskTimer, POLL_US);
			return TRUE;
		}
		break;
	case SRB_FUNCTION_SHUTDOWN:
	case SRB_FUNCTION_FLUSH:
		FilterLog(x, TRUE);
		status = SRB_STATUS_SUCCESS;
		break;
	case SRB_FUNCTION_RESET_BUS:
	case SRB_FUNCTION_RESET_DEVICE:
		status = SRB_STATUS_SUCCESS;
		break;
	case SRB_FUNCTION_ABORT_COMMAND:
		status = SRB_STATUS_ABORT_FAILED;
		break;
	default:
		status = SRB_STATUS_INVALID_REQUEST;
		break;
	}
	Complete(x, Srb, status);
	return TRUE;
}

static BOOLEAN Ps2DiskInitialize(PVOID DeviceExtension)
{
	(void)DeviceExtension;
	return TRUE;
}

static BOOLEAN Ps2DiskResetBus(PVOID DeviceExtension, ULONG PathId)
{
	(void)PathId;
	ScsiPortNotification(ResetDetected, DeviceExtension, NULL);
	return TRUE;
}

static ULONG Ps2DiskFindAdapter(PVOID DeviceExtension, PVOID HwContext, PVOID BusInformation,
				PCHAR ArgumentString, PPORT_CONFIGURATION_INFORMATION ConfigInfo, PBOOLEAN Again)
{
	PPS2DISK_EXTENSION x = DeviceExtension;
	ULONG i, n = 0;
	char v[8];
	(void)HwContext;
	(void)BusInformation;
	(void)ArgumentString;
	*Again = FALSE;
	if (AdapterFound || !Ps2FwVendor())
		return SP_RETURN_NOT_FOUND;
	for (i = 0; i < MAX_UNITS; i++) {
		x->Present[i] = Ps2Fw2(VV_BLKINFO, i, (ULONG)&x->Info[i]) == 0 && x->Info[i].sector_size;
		if (x->Present[i]) {
			n++;
			Ps2Print("PS2DISK: target %u: %s, type %u, %u sectors of %u bytes\n", i, x->Info[i].name,
				 x->Info[i].type, x->Info[i].sectors_lo, x->Info[i].sector_size);
		}
	}
	if (!n)
		return SP_RETURN_NOT_FOUND;
	AdapterFound = TRUE;
	Filter = HalGetEnvironmentVariable("PS2FPFILTER", sizeof(v), v) != ESUCCESS || v[0] != '0';
	Ps2Print("STAT| fp filter: %s, %u sectors in the table\n", Filter ? "on" : "off (PS2FPFILTER=0)", FpFilterTable());
	ConfigInfo->NumberOfBuses = 1;
	ConfigInfo->InitiatorBusId[0] = 7;
	ConfigInfo->MaximumTransferLength = 0x10000;
	ConfigInfo->NumberOfPhysicalBreaks = 17;
	ConfigInfo->BusInterruptLevel = 0;
	ConfigInfo->BusInterruptVector = 0;
	ConfigInfo->ScatterGather = FALSE;
	ConfigInfo->Master = FALSE;
	ConfigInfo->CachesData = FALSE;
	ConfigInfo->AlignmentMask = 0;
	ConfigInfo->MaximumNumberOfTargets = MAX_UNITS;
	return SP_RETURN_FOUND;
}

__attribute__((section("INIT")))
ULONG DriverEntry(PVOID DriverObject, PVOID Argument2)
{
	HW_INITIALIZATION_DATA h;
	ULONG r;
	memset(&h, 0, sizeof(h));
	h.HwInitializationDataSize = sizeof(h);
	h.AdapterInterfaceType = Internal;
	h.HwInitialize = Ps2DiskInitialize;
	h.HwStartIo = Ps2DiskStartIo;
	h.HwInterrupt = NULL;
	h.HwFindAdapter = Ps2DiskFindAdapter;
	h.HwResetBus = Ps2DiskResetBus;
	h.DeviceExtensionSize = sizeof(PS2DISK_EXTENSION);
	h.NumberOfAccessRanges = 0;
	h.MapBuffers = TRUE;
	h.NeedPhysicalAddresses = FALSE;
	h.AutoRequestSense = TRUE;
	r = ScsiPortInitialize(DriverObject, Argument2, &h, NULL);
	Ps2Print("PS2DISK: ScsiPortInitialize = %08x\n", r);
	return r;
}
