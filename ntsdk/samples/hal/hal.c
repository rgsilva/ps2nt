/* Skeleton HAL.dll: every export of the stock HALFXS.DLL (same names and ordinals, hal.def),
 * each a stub that returns a fixed value or stops. Toolchain test, not a working HAL. */
#include <nthal.h>

#define INIT_CODE __attribute__((section("INIT")))
#define PAGE_CODE __attribute__((section("PAGE")))
#define NORETURN_STOP() do { } while (1)

PUCHAR KdComPortInUse = NULL;

static UCHAR DisplayBuffer[128];
static ULONG DisplayColumn, DisplayRow;
static ULONG TimeIncrement = 100000;
static ULONG TbEntries;

VOID HalAcquireDisplayOwnership(PHAL_RESET_DISPLAY_PARAMETERS ResetDisplayParameters)
{
	(void)ResetDisplayParameters;
}

NTSTATUS HalAdjustResourceList(PIO_RESOURCE_REQUIREMENTS_LIST *pResourceList)
{
	(void)pResourceList;
	return STATUS_SUCCESS;
}

BOOLEAN HalAllProcessorsStarted(VOID)
{
	return TRUE;
}

NTSTATUS HalAllocateAdapterChannel(PADAPTER_OBJECT AdapterObject, PWAIT_CONTEXT_BLOCK Wcb,
				   ULONG NumberOfMapRegisters, PDRIVER_CONTROL ExecutionRoutine)
{
	(void)AdapterObject, (void)Wcb, (void)NumberOfMapRegisters, (void)ExecutionRoutine;
	return STATUS_INSUFFICIENT_RESOURCES;
}

PVOID HalAllocateCommonBuffer(PADAPTER_OBJECT AdapterObject, ULONG Length,
			      PPHYSICAL_ADDRESS LogicalAddress, BOOLEAN CacheEnabled)
{
	(void)AdapterObject, (void)Length, (void)LogicalAddress, (void)CacheEnabled;
	return NULL;
}

PVOID HalAllocateCrashDumpRegisters(PADAPTER_OBJECT AdapterObject, PULONG NumberOfMapRegisters)
{
	(void)AdapterObject;
	*NumberOfMapRegisters = 0;
	return NULL;
}

NTSTATUS HalAssignSlotResources(PUNICODE_STRING RegistryPath, PUNICODE_STRING DriverClassName,
				PDRIVER_OBJECT DriverObject, PDEVICE_OBJECT DeviceObject,
				INTERFACE_TYPE BusType, ULONG BusNumber, ULONG SlotNumber,
				PCM_RESOURCE_LIST *AllocatedResources)
{
	(void)RegistryPath, (void)DriverClassName, (void)DriverObject, (void)DeviceObject;
	(void)BusType, (void)BusNumber, (void)SlotNumber;
	*AllocatedResources = NULL;
	return STATUS_NOT_SUPPORTED;
}

VOID HalCalibratePerformanceCounter(volatile PLONG Number)
{
	(void)Number;
}

BOOLEAN HalCallBios(ULONG BiosCommand, PULONG Eax, PULONG Ebx, PULONG Ecx, PULONG Edx,
		    PULONG Esi, PULONG Edi, PULONG Ebp)
{
	(void)BiosCommand, (void)Eax, (void)Ebx, (void)Ecx, (void)Edx, (void)Esi, (void)Edi, (void)Ebp;
	return FALSE;
}

VOID HalChangeColorPage(PVOID NewColor, PVOID OldColor, ULONG PageFrame)
{
	(void)NewColor, (void)OldColor, (void)PageFrame;
}

VOID HalDisableSystemInterrupt(ULONG Vector, KIRQL Irql)
{
	(void)Vector, (void)Irql;
}

VOID HalDisplayString(PUCHAR String)
{
	ULONG n = strlen((PCSTR)String);

	if (n >= sizeof(DisplayBuffer))
		n = sizeof(DisplayBuffer) - 1;
	RtlMoveMemory(DisplayBuffer, String, n);
	DisplayBuffer[n] = 0;
	DbgPrint("%s", DisplayBuffer);
	DisplayColumn += n;
}

BOOLEAN HalEnableSystemInterrupt(ULONG Vector, KIRQL Irql, KINTERRUPT_MODE InterruptMode)
{
	(void)Vector, (void)Irql, (void)InterruptMode;
	return FALSE;
}

BOOLEAN HalFlushCommonBuffer(PADAPTER_OBJECT AdapterObject, ULONG Length,
			     PHYSICAL_ADDRESS LogicalAddress, PVOID VirtualAddress)
{
	(void)AdapterObject, (void)Length, (void)LogicalAddress, (void)VirtualAddress;
	return TRUE;
}

VOID HalFlushDcachePage(PVOID Color, ULONG PageFrame, ULONG Length)
{
	(void)Color, (void)PageFrame, (void)Length;
}

VOID HalFlushIoBuffers(PMDL Mdl, BOOLEAN ReadOperation, BOOLEAN DmaOperation)
{
	(void)Mdl, (void)ReadOperation, (void)DmaOperation;
}

VOID HalFreeCommonBuffer(PADAPTER_OBJECT AdapterObject, ULONG Length,
			 PHYSICAL_ADDRESS LogicalAddress, PVOID VirtualAddress, BOOLEAN CacheEnabled)
{
	(void)AdapterObject, (void)Length, (void)LogicalAddress, (void)VirtualAddress;
	(void)CacheEnabled;
}

PADAPTER_OBJECT HalGetAdapter(PDEVICE_DESCRIPTION DeviceDescription, PULONG NumberOfMapRegisters)
{
	(void)DeviceDescription;
	*NumberOfMapRegisters = 0;
	return NULL;
}

ULONG HalGetBusData(BUS_DATA_TYPE BusDataType, ULONG BusNumber, ULONG SlotNumber, PVOID Buffer,
		    ULONG Length)
{
	return HalGetBusDataByOffset(BusDataType, BusNumber, SlotNumber, Buffer, 0, Length);
}

ULONG HalGetBusDataByOffset(BUS_DATA_TYPE BusDataType, ULONG BusNumber, ULONG SlotNumber,
			    PVOID Buffer, ULONG Offset, ULONG Length)
{
	(void)BusDataType, (void)BusNumber, (void)SlotNumber, (void)Buffer, (void)Offset, (void)Length;
	return 0;
}

ULONG HalGetDmaAlignmentRequirement(VOID)
{
	return PCR->DcacheFillSize;
}

ARC_STATUS HalGetEnvironmentVariable(PCHAR Variable, USHORT Length, PCHAR Buffer)
{
	(void)Variable;
	if (Length)
		Buffer[0] = 0;
	return ENOENT;
}

ULONG HalGetInterruptVector(INTERFACE_TYPE InterfaceType, ULONG BusNumber, ULONG BusInterruptLevel,
			    ULONG BusInterruptVector, PKIRQL Irql, PKAFFINITY Affinity)
{
	(void)InterfaceType, (void)BusNumber, (void)BusInterruptLevel, (void)BusInterruptVector;
	*Irql = 0;
	*Affinity = 0;
	return 0;
}

INIT_CODE BOOLEAN HalInitSystem(ULONG Phase, PLOADER_PARAMETER_BLOCK LoaderBlock)
{
	(void)LoaderBlock;
	if (Phase == 0) {
		TbEntries = NTDATA(KeNumberTbEntries);
		DbgPrint("ps2nt skeleton HAL: phase 0, %d TB entries\n", TbEntries);
		return TRUE;
	}
	return TRUE;
}

INIT_CODE VOID HalInitializeProcessor(ULONG Number)
{
	(void)Number;
}

BOOLEAN HalMakeBeep(ULONG Frequency)
{
	(void)Frequency;
	return FALSE;
}

VOID HalProcessorIdle(VOID)
{
}

VOID HalPurgeDcachePage(PVOID Color, ULONG PageFrame, ULONG Length)
{
	(void)Color, (void)PageFrame, (void)Length;
}

VOID HalPurgeIcachePage(PVOID Color, ULONG PageFrame, ULONG Length)
{
	(void)Color, (void)PageFrame, (void)Length;
}

VOID HalQueryDisplayParameters(PULONG WidthInCharacters, PULONG HeightInLines, PULONG CursorColumn,
			       PULONG CursorRow)
{
	*WidthInCharacters = 80;
	*HeightInLines = 25;
	*CursorColumn = DisplayColumn;
	*CursorRow = DisplayRow;
}

BOOLEAN HalQueryRealTimeClock(PTIME_FIELDS TimeFields)
{
	RtlZeroMemory(TimeFields, sizeof(*TimeFields));
	TimeFields->Year = 2000;
	TimeFields->Month = 1;
	TimeFields->Day = 1;
	return TRUE;
}

ULONG HalReadDmaCounter(PADAPTER_OBJECT AdapterObject)
{
	(void)AdapterObject;
	return 0;
}

VOID HalReportResourceUsage(VOID)
{
}

VOID HalRequestIpi(ULONG Mask)
{
	(void)Mask;
}

VOID HalReturnToFirmware(FIRMWARE_REENTRY Routine)
{
	KeBugCheckEx(HAL_INITIALIZATION_FAILED, Routine, 0, 0, 0);
	NORETURN_STOP();
}

ULONG HalSetBusData(BUS_DATA_TYPE BusDataType, ULONG BusNumber, ULONG SlotNumber, PVOID Buffer,
		    ULONG Length)
{
	return HalSetBusDataByOffset(BusDataType, BusNumber, SlotNumber, Buffer, 0, Length);
}

ULONG HalSetBusDataByOffset(BUS_DATA_TYPE BusDataType, ULONG BusNumber, ULONG SlotNumber,
			    PVOID Buffer, ULONG Offset, ULONG Length)
{
	(void)BusDataType, (void)BusNumber, (void)SlotNumber, (void)Buffer, (void)Offset, (void)Length;
	return 0;
}

VOID HalSetDisplayParameters(ULONG CursorColumn, ULONG CursorRow)
{
	DisplayColumn = CursorColumn;
	DisplayRow = CursorRow;
}

ARC_STATUS HalSetEnvironmentVariable(PCHAR Variable, PCHAR Value)
{
	(void)Variable, (void)Value;
	return ENOMEM;
}

ULONG HalSetProfileInterval(ULONG Interval)
{
	return Interval;
}

BOOLEAN HalSetRealTimeClock(PTIME_FIELDS TimeFields)
{
	(void)TimeFields;
	return FALSE;
}

ULONG HalSetTimeIncrement(ULONG DesiredIncrement)
{
	ULONG old = TimeIncrement;

	if (DesiredIncrement)
		TimeIncrement = DesiredIncrement;
	return old;
}

INIT_CODE BOOLEAN HalStartNextProcessor(PLOADER_PARAMETER_BLOCK LoaderBlock,
					PKPROCESSOR_STATE ProcessorState)
{
	(void)LoaderBlock, (void)ProcessorState;
	return FALSE;
}

VOID HalStartProfileInterrupt(KPROFILE_SOURCE ProfileSource)
{
	(void)ProfileSource;
}

VOID HalStopProfileInterrupt(KPROFILE_SOURCE ProfileSource)
{
	(void)ProfileSource;
}

VOID HalSweepDcacheRange(PVOID BaseAddress, ULONG Length)
{
	(void)BaseAddress, (void)Length;
	HalSweepDcache();
}

VOID HalSweepIcacheRange(PVOID BaseAddress, ULONG Length)
{
	(void)BaseAddress, (void)Length;
	HalSweepIcache();
}

BOOLEAN HalTranslateBusAddress(INTERFACE_TYPE InterfaceType, ULONG BusNumber,
			       PHYSICAL_ADDRESS BusAddress, PULONG AddressSpace,
			       PPHYSICAL_ADDRESS TranslatedAddress)
{
	(void)InterfaceType, (void)BusNumber;
	*TranslatedAddress = BusAddress;
	*AddressSpace = 0;
	return TRUE;
}

VOID HalZeroPage(PVOID NewColor, PVOID OldColor, ULONG PageFrame)
{
	(void)NewColor, (void)OldColor;
	RtlZeroMemory((PVOID)(0x80000000UL | (PageFrame << 12)), 0x1000);
}

PAGE_CODE VOID IoAssignDriveLetters(PLOADER_PARAMETER_BLOCK LoaderBlock, PSTRING NtDeviceName,
				    PUCHAR NtSystemPath, PSTRING NtSystemPathString)
{
	(void)LoaderBlock, (void)NtDeviceName, (void)NtSystemPath, (void)NtSystemPathString;
}

BOOLEAN IoFlushAdapterBuffers(PADAPTER_OBJECT AdapterObject, PMDL Mdl, PVOID MapRegisterBase,
			      PVOID CurrentVa, ULONG Length, BOOLEAN WriteToDevice)
{
	(void)AdapterObject, (void)Mdl, (void)MapRegisterBase, (void)CurrentVa, (void)Length;
	(void)WriteToDevice;
	return TRUE;
}

VOID IoFreeAdapterChannel(PADAPTER_OBJECT AdapterObject)
{
	(void)AdapterObject;
}

VOID IoFreeMapRegisters(PADAPTER_OBJECT AdapterObject, PVOID MapRegisterBase,
			ULONG NumberOfMapRegisters)
{
	(void)AdapterObject, (void)MapRegisterBase, (void)NumberOfMapRegisters;
}

PHYSICAL_ADDRESS IoMapTransfer(PADAPTER_OBJECT AdapterObject, PMDL Mdl, PVOID MapRegisterBase,
			       PVOID CurrentVa, PULONG Length, BOOLEAN WriteToDevice)
{
	PHYSICAL_ADDRESS pa;

	(void)AdapterObject, (void)MapRegisterBase, (void)Length, (void)WriteToDevice;
	pa.QuadPart = (ULONG)CurrentVa & 0x1fffffff;
	(void)Mdl;
	return pa;
}

PAGE_CODE NTSTATUS IoReadPartitionTable(PDEVICE_OBJECT DeviceObject, ULONG SectorSize,
					BOOLEAN ReturnRecognizedPartitions,
					PDRIVE_LAYOUT_INFORMATION *PartitionBuffer)
{
	(void)DeviceObject, (void)SectorSize, (void)ReturnRecognizedPartitions;
	*PartitionBuffer = NULL;
	return STATUS_NOT_IMPLEMENTED;
}

PAGE_CODE NTSTATUS IoSetPartitionInformation(PDEVICE_OBJECT DeviceObject, ULONG SectorSize,
					     ULONG PartitionNumber, ULONG PartitionType)
{
	(void)DeviceObject, (void)SectorSize, (void)PartitionNumber, (void)PartitionType;
	return STATUS_NOT_IMPLEMENTED;
}

PAGE_CODE NTSTATUS IoWritePartitionTable(PDEVICE_OBJECT DeviceObject, ULONG SectorSize,
					 ULONG SectorsPerTrack, ULONG NumberOfHeads,
					 PDRIVE_LAYOUT_INFORMATION PartitionBuffer)
{
	(void)DeviceObject, (void)SectorSize, (void)SectorsPerTrack, (void)NumberOfHeads;
	(void)PartitionBuffer;
	return STATUS_NOT_IMPLEMENTED;
}

ULONG KdPortGetByte(PUCHAR Input)
{
	*Input = 0;
	return 1;   /* CP_GET_NODATA [memory] */
}

BOOLEAN KdPortInitialize(PDEBUG_PARAMETERS DebugParameters, PLOADER_PARAMETER_BLOCK LoaderBlock,
			 BOOLEAN Initialize)
{
	(void)DebugParameters, (void)LoaderBlock, (void)Initialize;
	return FALSE;
}

ULONG KdPortPollByte(PUCHAR Input)
{
	return KdPortGetByte(Input);
}

VOID KdPortPutByte(UCHAR Output)
{
	(void)Output;
}

VOID KdPortRestore(VOID)
{
}

VOID KdPortSave(VOID)
{
}

LARGE_INTEGER KeQueryPerformanceCounter(PLARGE_INTEGER Frequency)
{
	LARGE_INTEGER now;
	ULONG count;

	__asm__ volatile("mfc0 %0, $9" : "=r"(count));
	if (Frequency)
		Frequency->QuadPart = 294912000;   /* R5900 Count rate [docs: measured on the console] */
	now.QuadPart = count;
	return now;
}

VOID KeStallExecutionProcessor(ULONG MicroSeconds)
{
	ULONG start, now;

	__asm__ volatile("mfc0 %0, $9" : "=r"(start));
	do {
		__asm__ volatile("mfc0 %0, $9" : "=r"(now));
	} while (now - start < MicroSeconds * 295);
}
