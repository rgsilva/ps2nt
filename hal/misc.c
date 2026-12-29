/* Cache page routines, buses, DMA adapters, partitions, kernel debugger port, firmware
 * environment, processors, beep, return to firmware. No bus and no DMA device exists yet:
 * these fail cleanly. */
#include "halp.h"

PUCHAR KdComPortInUse = NULL;

NTIMPORT_DATA(PVOID, HalDispatchTable);

/* ---- caches: R5900 D cache has no aliases (4 KB per way = page size); I cache 8 KB per way
   can alias, so I purges sweep the whole I cache. ---- */

static ULONG HalpPageVa(PVOID Color, ULONG PageFrame)
{
	return 0x80000000u | (PageFrame << 12) | ((ULONG)Color & 0xfffu);
}

VOID HalFlushDcachePage(PVOID Color, ULONG PageFrame, ULONG Length)
{
	HTQ(HalFlushDcachePage);
	HalpDcacheHitRange(HalpPageVa(Color, PageFrame), Length);
}

/* purge = write back and invalidate: safe before a DMA read into memory */
VOID HalPurgeDcachePage(PVOID Color, ULONG PageFrame, ULONG Length)
{
	HTQ(HalPurgeDcachePage);
	HalpDcacheHitRange(HalpPageVa(Color, PageFrame), Length);
}

VOID HalPurgeIcachePage(PVOID Color, ULONG PageFrame, ULONG Length)
{
	HTQ(HalPurgeIcachePage);
	(void)Color, (void)PageFrame, (void)Length;
	HalSweepIcache();
}

VOID HalChangeColorPage(PVOID NewColor, PVOID OldColor, ULONG PageFrame)
{
	HTQ(HalChangeColorPage);
	(void)NewColor, (void)OldColor, (void)PageFrame;
}

VOID HalSweepDcacheRange(PVOID BaseAddress, ULONG Length)
{
	HTQ(HalSweepDcacheRange);
	if (Length >= 0x2000u)
		HalSweepDcache();
	else
		HalpDcacheHitRange((ULONG)BaseAddress, Length);
}

VOID HalSweepIcacheRange(PVOID BaseAddress, ULONG Length)
{
	HTQ(HalSweepIcacheRange);
	if (Length >= 0x4000u)
		HalSweepIcache();
	else
		HalpIcacheHitRange((ULONG)BaseAddress, Length);
}

/* MDL pages (PFN array after the 0x1c-byte header): D cache written back and invalidated;
   after a read, the I cache too (the data can be code) */
VOID HalFlushIoBuffers(PMDL Mdl, BOOLEAN ReadOperation, BOOLEAN DmaOperation)
{
	ULONG off, left, i, n;
	PULONG pfn = (PULONG)(Mdl + 1);
	HTQ(HalFlushIoBuffers);
	(void)DmaOperation;
	off = ((ULONG)Mdl->StartVa + Mdl->ByteOffset) & 0xfffu;
	left = Mdl->ByteCount;
	n = (off + left + 0xfffu) >> 12;
	for (i = 0; i < n && left; i++) {
		ULONG len = 0x1000u - off;
		if (len > left)
			len = left;
		HalpDcacheHitRange(0x80000000u | (pfn[i] << 12) | off, len);
		left -= len;
		off = 0;
	}
	if (ReadOperation)
		HalSweepIcache();
}

ULONG HalGetDmaAlignmentRequirement(VOID)
{
	HT(HalGetDmaAlignmentRequirement);
	return PCR->DcacheFillSize;
}

/* ---- buses ---- */

BOOLEAN HalTranslateBusAddress(INTERFACE_TYPE InterfaceType, ULONG BusNumber, PHYSICAL_ADDRESS BusAddress,
			       PULONG AddressSpace, PPHYSICAL_ADDRESS TranslatedAddress)
{
	HT(HalTranslateBusAddress);
	HalpPrint("HAL: HalTranslateBusAddress(bus %d, %08x, space %u)\n", (ULONG)InterfaceType,
		  BusAddress.u.LowPart, *AddressSpace);
	/* page 0 = exception vectors: the stock i8042prt.sys asks for ports 0 and 1 when the firmware gives
	   no resources and would write to them */
	if (InterfaceType != Internal || BusNumber != 0 || BusAddress.u.HighPart ||
	    BusAddress.u.LowPart >= 0x20000000u || BusAddress.u.LowPart < 0x1000u) {
		TranslatedAddress->u.LowPart = 0;
		TranslatedAddress->u.HighPart = 0;
		return FALSE;
	}
	*TranslatedAddress = BusAddress;
	*AddressSpace = 0;
	return TRUE;
}

ULONG HalGetBusDataByOffset(BUS_DATA_TYPE BusDataType, ULONG BusNumber, ULONG SlotNumber, PVOID Buffer,
			    ULONG Offset, ULONG Length)
{
	HT(HalGetBusDataByOffset);
	(void)BusDataType, (void)BusNumber, (void)SlotNumber, (void)Buffer, (void)Offset, (void)Length;
	return 0;
}

ULONG HalGetBusData(BUS_DATA_TYPE BusDataType, ULONG BusNumber, ULONG SlotNumber, PVOID Buffer, ULONG Length)
{
	HT(HalGetBusData);
	(void)BusDataType, (void)BusNumber, (void)SlotNumber, (void)Buffer, (void)Length;
	return 0;
}

ULONG HalSetBusDataByOffset(BUS_DATA_TYPE BusDataType, ULONG BusNumber, ULONG SlotNumber, PVOID Buffer,
			    ULONG Offset, ULONG Length)
{
	HT(HalSetBusDataByOffset);
	(void)BusDataType, (void)BusNumber, (void)SlotNumber, (void)Buffer, (void)Offset, (void)Length;
	return 0;
}

ULONG HalSetBusData(BUS_DATA_TYPE BusDataType, ULONG BusNumber, ULONG SlotNumber, PVOID Buffer, ULONG Length)
{
	HT(HalSetBusData);
	(void)BusDataType, (void)BusNumber, (void)SlotNumber, (void)Buffer, (void)Length;
	return 0;
}

NTSTATUS HalAssignSlotResources(PUNICODE_STRING RegistryPath, PUNICODE_STRING DriverClassName,
				PDRIVER_OBJECT DriverObject, PDEVICE_OBJECT DeviceObject, INTERFACE_TYPE BusType,
				ULONG BusNumber, ULONG SlotNumber, PCM_RESOURCE_LIST *AllocatedResources)
{
	HT(HalAssignSlotResources);
	(void)RegistryPath, (void)DriverClassName, (void)DriverObject, (void)DeviceObject;
	(void)BusType, (void)BusNumber, (void)SlotNumber;
	*AllocatedResources = NULL;
	return STATUS_NOT_SUPPORTED;
}

NTSTATUS HalAdjustResourceList(PIO_RESOURCE_REQUIREMENTS_LIST *pResourceList)
{
	HT(HalAdjustResourceList);
	(void)pResourceList;
	return STATUS_SUCCESS;
}

VOID HalReportResourceUsage(VOID)
{
	HT(HalReportResourceUsage);
	HalpTraceDump("HalReportResourceUsage");
}

BOOLEAN HalCallBios(ULONG BiosCommand, PULONG Eax, PULONG Ebx, PULONG Ecx, PULONG Edx, PULONG Esi, PULONG Edi,
		    PULONG Ebp)
{
	HT(HalCallBios);
	(void)BiosCommand, (void)Eax, (void)Ebx, (void)Ecx, (void)Edx, (void)Esi, (void)Edi, (void)Ebp;
	return FALSE;
}

/* ---- DMA adapters: none ---- */

PADAPTER_OBJECT HalGetAdapter(PDEVICE_DESCRIPTION DeviceDescription, PULONG NumberOfMapRegisters)
{
	HT(HalGetAdapter);
	(void)DeviceDescription;
	*NumberOfMapRegisters = 0;
	HalpPrint("HAL: HalGetAdapter: no DMA adapters\n");
	return NULL;
}

NTSTATUS HalAllocateAdapterChannel(PADAPTER_OBJECT AdapterObject, PWAIT_CONTEXT_BLOCK Wcb,
				   ULONG NumberOfMapRegisters, PDRIVER_CONTROL ExecutionRoutine)
{
	HT(HalAllocateAdapterChannel);
	(void)AdapterObject, (void)Wcb, (void)NumberOfMapRegisters, (void)ExecutionRoutine;
	return STATUS_INSUFFICIENT_RESOURCES;
}

PVOID HalAllocateCommonBuffer(PADAPTER_OBJECT AdapterObject, ULONG Length, PPHYSICAL_ADDRESS LogicalAddress,
			      BOOLEAN CacheEnabled)
{
	HT(HalAllocateCommonBuffer);
	(void)AdapterObject, (void)Length, (void)LogicalAddress, (void)CacheEnabled;
	return NULL;
}

PVOID HalAllocateCrashDumpRegisters(PADAPTER_OBJECT AdapterObject, PULONG NumberOfMapRegisters)
{
	HT(HalAllocateCrashDumpRegisters);
	(void)AdapterObject;
	*NumberOfMapRegisters = 0;
	return NULL;
}

BOOLEAN HalFlushCommonBuffer(PADAPTER_OBJECT AdapterObject, ULONG Length, PHYSICAL_ADDRESS LogicalAddress,
			     PVOID VirtualAddress)
{
	HT(HalFlushCommonBuffer);
	(void)AdapterObject, (void)Length, (void)LogicalAddress, (void)VirtualAddress;
	return FALSE;
}

VOID HalFreeCommonBuffer(PADAPTER_OBJECT AdapterObject, ULONG Length, PHYSICAL_ADDRESS LogicalAddress,
			 PVOID VirtualAddress, BOOLEAN CacheEnabled)
{
	HT(HalFreeCommonBuffer);
	(void)AdapterObject, (void)Length, (void)LogicalAddress, (void)VirtualAddress, (void)CacheEnabled;
}

ULONG HalReadDmaCounter(PADAPTER_OBJECT AdapterObject)
{
	HT(HalReadDmaCounter);
	(void)AdapterObject;
	return 0;
}

BOOLEAN IoFlushAdapterBuffers(PADAPTER_OBJECT AdapterObject, PMDL Mdl, PVOID MapRegisterBase, PVOID CurrentVa,
			      ULONG Length, BOOLEAN WriteToDevice)
{
	HT(IoFlushAdapterBuffers);
	(void)AdapterObject, (void)Mdl, (void)MapRegisterBase, (void)CurrentVa, (void)Length, (void)WriteToDevice;
	return FALSE;
}

VOID IoFreeAdapterChannel(PADAPTER_OBJECT AdapterObject)
{
	HT(IoFreeAdapterChannel);
	(void)AdapterObject;
}

VOID IoFreeMapRegisters(PADAPTER_OBJECT AdapterObject, PVOID MapRegisterBase, ULONG NumberOfMapRegisters)
{
	HT(IoFreeMapRegisters);
	(void)AdapterObject, (void)MapRegisterBase, (void)NumberOfMapRegisters;
}

PHYSICAL_ADDRESS IoMapTransfer(PADAPTER_OBJECT AdapterObject, PMDL Mdl, PVOID MapRegisterBase, PVOID CurrentVa,
			       PULONG Length, BOOLEAN WriteToDevice)
{
	PHYSICAL_ADDRESS pa;
	HT(IoMapTransfer);
	(void)AdapterObject, (void)Mdl, (void)MapRegisterBase, (void)CurrentVa, (void)WriteToDevice;
	*Length = 0;
	pa.u.LowPart = 0;
	pa.u.HighPart = 0;
	HalpPrint("HAL: IoMapTransfer: no DMA adapters\n");
	return pa;
}

/* ---- partitions: the kernel's routines through HalDispatchTable (as HALFXS does,
   seen HALFXS 0x80016fa0-0x8001704c: offsets 0x18, 0x1c, 0x20, 0x24) ---- */

typedef VOID (*ASSIGN)(PLOADER_PARAMETER_BLOCK, PSTRING, PUCHAR, PSTRING);
typedef NTSTATUS (*READPT)(PDEVICE_OBJECT, ULONG, BOOLEAN, PDRIVE_LAYOUT_INFORMATION *);
typedef NTSTATUS (*SETPI)(PDEVICE_OBJECT, ULONG, ULONG, ULONG);
typedef NTSTATUS (*WRITEPT)(PDEVICE_OBJECT, ULONG, ULONG, ULONG, PDRIVE_LAYOUT_INFORMATION);
#define HDT(off) (((PVOID *)__imp_HalDispatchTable)[(off) / 4])

VOID IoAssignDriveLetters(PLOADER_PARAMETER_BLOCK LoaderBlock, PSTRING NtDeviceName, PUCHAR NtSystemPath,
			  PSTRING NtSystemPathString)
{
	HT(IoAssignDriveLetters);
	((ASSIGN)HDT(0x18))(LoaderBlock, NtDeviceName, NtSystemPath, NtSystemPathString);
}

NTSTATUS IoReadPartitionTable(PDEVICE_OBJECT DeviceObject, ULONG SectorSize, BOOLEAN ReturnRecognizedPartitions,
			      PDRIVE_LAYOUT_INFORMATION *PartitionBuffer)
{
	HT(IoReadPartitionTable);
	return ((READPT)HDT(0x1c))(DeviceObject, SectorSize, ReturnRecognizedPartitions, PartitionBuffer);
}

NTSTATUS IoSetPartitionInformation(PDEVICE_OBJECT DeviceObject, ULONG SectorSize, ULONG PartitionNumber,
				   ULONG PartitionType)
{
	HT(IoSetPartitionInformation);
	return ((SETPI)HDT(0x20))(DeviceObject, SectorSize, PartitionNumber, PartitionType);
}

NTSTATUS IoWritePartitionTable(PDEVICE_OBJECT DeviceObject, ULONG SectorSize, ULONG SectorsPerTrack,
			       ULONG NumberOfHeads, PDRIVE_LAYOUT_INFORMATION PartitionBuffer)
{
	HT(IoWritePartitionTable);
	return ((WRITEPT)HDT(0x24))(DeviceObject, SectorSize, SectorsPerTrack, NumberOfHeads, PartitionBuffer);
}

/* ---- kernel debugger port: none; output bytes go to the EE SIO ---- */

BOOLEAN KdPortInitialize(PDEBUG_PARAMETERS DebugParameters, PLOADER_PARAMETER_BLOCK LoaderBlock,
			 BOOLEAN Initialize)
{
	HT(KdPortInitialize);
	(void)DebugParameters, (void)LoaderBlock, (void)Initialize;
	return FALSE;
}

ULONG KdPortGetByte(PUCHAR Input)
{
	HT(KdPortGetByte);
	*Input = 0;
	return 1; /* CP_GET_NODATA */
}

ULONG KdPortPollByte(PUCHAR Input)
{
	HT(KdPortPollByte);
	*Input = 0;
	return 1;
}

VOID KdPortPutByte(UCHAR Output)
{
	char c = (char)Output;
	HTQ(KdPortPutByte);
	HalpSioWrite(&c, 1);
}

VOID KdPortRestore(VOID)
{
	HT(KdPortRestore);
}

VOID KdPortSave(VOID)
{
	HT(KdPortSave);
}

/* ---- firmware environment (ARC GetEnvironmentVariable / SetEnvironmentVariable) ---- */

ARC_STATUS HalGetEnvironmentVariable(PCHAR Variable, USHORT Length, PCHAR Buffer)
{
	const char *v;
	ULONG i, s;
	HT(HalGetEnvironmentVariable);
	s = HalpDisableInterrupts();
	v = (const char *)HalpArc(FV_GETENV, (ULONG)Variable, 0, 0, 0);
	HalpRestoreInterrupts(s);
	if (!v)
		return ENOENT;
	for (i = 0; v[i]; i++)
		if (i + 1 >= Length)
			return ENOMEM;
		else
			Buffer[i] = v[i];
	if (i >= Length)
		return ENOMEM;
	Buffer[i] = 0;
	return ESUCCESS;
}

ARC_STATUS HalSetEnvironmentVariable(PCHAR Variable, PCHAR Value)
{
	ULONG s, r;
	HT(HalSetEnvironmentVariable);
	s = HalpDisableInterrupts();
	r = HalpArc(FV_SETENV, (ULONG)Variable, (ULONG)Value, 0, 0);
	HalpRestoreInterrupts(s);
	return (ARC_STATUS)r;
}

/* ---- processors, beep, firmware ---- */

BOOLEAN HalAllProcessorsStarted(VOID)
{
	HT(HalAllProcessorsStarted);
	return TRUE;
}

BOOLEAN HalStartNextProcessor(PLOADER_PARAMETER_BLOCK LoaderBlock, PKPROCESSOR_STATE ProcessorState)
{
	HT(HalStartNextProcessor);
	(void)LoaderBlock, (void)ProcessorState;
	return FALSE;
}

BOOLEAN HalMakeBeep(ULONG Frequency)
{
	HT(HalMakeBeep);
	(void)Frequency;
	return FALSE;
}

VOID HalReturnToFirmware(FIRMWARE_REENTRY Routine)
{
	HT(HalReturnToFirmware);
	HalpPrint("HAL: HalReturnToFirmware(%u)\n", (ULONG)Routine);
	HalpTraceDump("HalReturnToFirmware");
	if (Routine == HalRestartRoutine || Routine == HalRebootRoutine) {
		HalpDisableInterrupts();
		HalpArc(FV_REBOOT, 0, 0, 0, 0); /* firmware restart: does not return */
	}
	HalpHalt("HalReturnToFirmware");
}
