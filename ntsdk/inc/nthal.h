/* NT 4.0 MIPS HAL interface: the 69 exports of HAL.dll (names and ordinals as in the export
 * table of HALFXS.DLL, see ntsdk/lib/hal.def) and the ntoskrnl.exe exports that the stock
 * MIPS HALs import (ntsdk/lib/hal-imports.txt).
 * Prototypes: from public NT 4.0 DDK knowledge [memory], unless marked [seen ADDR]
 * (argument use read in the disassembly). Calling convention: o32 (see ntsdk/README.md). */
#ifndef NTSDK_NTHAL_H
#define NTSDK_NTHAL_H

#include <ntdef.h>
#include <ntstatus.h>
#include <ntmips.h>
#include <arc.h>

/* Opaque kernel objects (only pointers are used here). */
typedef struct _ADAPTER_OBJECT *PADAPTER_OBJECT;
typedef struct _DEVICE_OBJECT *PDEVICE_OBJECT;
typedef struct _DRIVER_OBJECT *PDRIVER_OBJECT;
typedef struct _KINTERRUPT *PKINTERRUPT;
typedef struct _IRP *PIRP;
typedef struct _WAIT_CONTEXT_BLOCK *PWAIT_CONTEXT_BLOCK;
typedef struct _DEVICE_DESCRIPTION *PDEVICE_DESCRIPTION;
typedef struct _IO_RESOURCE_REQUIREMENTS_LIST *PIO_RESOURCE_REQUIREMENTS_LIST;
typedef struct _CM_RESOURCE_LIST *PCM_RESOURCE_LIST;
typedef struct _DRIVE_LAYOUT_INFORMATION *PDRIVE_LAYOUT_INFORMATION;
typedef struct _DEBUG_PARAMETERS *PDEBUG_PARAMETERS;
typedef struct _KPROCESSOR_STATE *PKPROCESSOR_STATE;
typedef struct _KTRAP_FRAME *PKTRAP_FRAME;
typedef struct _KDEVICE_QUEUE *PKDEVICE_QUEUE;
typedef struct _KDEVICE_QUEUE_ENTRY *PKDEVICE_QUEUE_ENTRY;
typedef struct _KEVENT *PKEVENT;
typedef struct _OBJECT_TYPE *POBJECT_TYPE;
typedef struct _OBJECT_ATTRIBUTES *POBJECT_ATTRIBUTES;
typedef struct _KBUGCHECK_CALLBACK_RECORD *PKBUGCHECK_CALLBACK_RECORD;
typedef struct _RTL_BITMAP *PRTL_BITMAP;

/* MDL header: checked against the DDK header (NTDDK.H); IoMapTransfer reads Mdl+0x10 [seen HALFXS 0x8001463c] */
typedef struct _MDL {
	struct _MDL *Next;
	CSHORT Size;
	CSHORT MdlFlags;
	PVOID Process;
	PVOID MappedSystemVa;
	PVOID StartVa;
	ULONG ByteCount;
	ULONG ByteOffset;
} MDL, *PMDL;
NT_ASSERT_OFFSET(MDL, StartVa, 0x10);

typedef enum _INTERFACE_TYPE {
	InterfaceTypeUndefined = -1, Internal, Isa, Eisa, MicroChannel, TurboChannel, PCIBus,
	VMEBus, NuBus, PCMCIABus, CBus, MPIBus, MPSABus, ProcessorInternal, InternalPowerBus,
	PNPISABus, MaximumInterfaceType
} INTERFACE_TYPE, *PINTERFACE_TYPE;

typedef enum _BUS_DATA_TYPE {
	ConfigurationSpaceUndefined = -1, Cmos, EisaConfiguration, Pos, CbusConfiguration,
	PCIConfiguration, VMEConfiguration, NuBusConfiguration, PCMCIAConfiguration,
	MPIConfiguration, MPSAConfiguration, PNPISAConfiguration, MaximumBusDataType
} BUS_DATA_TYPE, *PBUS_DATA_TYPE;

typedef enum _KINTERRUPT_MODE { LevelSensitive, Latched } KINTERRUPT_MODE;

typedef enum _KPROFILE_SOURCE {
	ProfileTime, ProfileAlignmentFixup, ProfileTotalIssues, ProfilePipelineDry,
	ProfileLoadInstructions, ProfilePipelineFrozen, ProfileBranchInstructions,
	ProfileTotalNonissues, ProfileDcacheMisses, ProfileIcacheMisses, ProfileCacheMisses,
	ProfileBranchMispredictions, ProfileStoreInstructions, ProfileFpInstructions,
	ProfileIntegerInstructions, Profile2Issue, Profile3Issue, Profile4Issue,
	ProfileSpecialInstructions, ProfileTotalCycles, ProfileIcacheIssues, ProfileDcacheAccesses,
	ProfileMemoryBarrierCycles, ProfileLoadLinkedIssues, ProfileMaximum
} KPROFILE_SOURCE;

typedef enum _POOL_TYPE {
	NonPagedPool, PagedPool, NonPagedPoolMustSucceed, DontUseThisType, NonPagedPoolCacheAligned,
	PagedPoolCacheAligned, NonPagedPoolCacheAlignedMustS, MaxPoolType
} POOL_TYPE;

typedef enum _EVENT_TYPE { NotificationEvent, SynchronizationEvent } EVENT_TYPE;
typedef enum _KWAIT_REASON { Executive = 0 } KWAIT_REASON;
typedef CCHAR KPROCESSOR_MODE;
#define KernelMode 0
#define UserMode 1

typedef enum _IO_ALLOCATION_ACTION {
	KeepObject = 1, DeallocateObject, DeallocateObjectKeepRegisters
} IO_ALLOCATION_ACTION;
typedef IO_ALLOCATION_ACTION (*PDRIVER_CONTROL)(PDEVICE_OBJECT DeviceObject, PIRP Irp,
						 PVOID MapRegisterBase, PVOID Context);
typedef BOOLEAN (*PKSERVICE_ROUTINE)(PKINTERRUPT Interrupt, PVOID ServiceContext);
/* returns BOOLEAN: checked against the DDK header (NTDDK.H) */
typedef BOOLEAN (*PHAL_RESET_DISPLAY_PARAMETERS)(ULONG Columns, ULONG Rows);
typedef VOID (*PKBUGCHECK_CALLBACK_ROUTINE)(PVOID Buffer, ULONG Length);
typedef BOOLEAN (*PKBUS_ERROR_ROUTINE_T)(PVOID, PVOID, PVOID);

/* MIPS PTE as the kernel builds it [memory]; bits 30/31 are NT software bits
 * (see docs/kernel-patches.md group E). */
typedef struct _HARDWARE_PTE {
	ULONG Global : 1;
	ULONG Valid : 1;
	ULONG Dirty : 1;
	ULONG CachePolicy : 3;
	ULONG PageFrameNumber : 24;
	ULONG Write : 1;
	ULONG CopyOnWrite : 1;
} HARDWARE_PTE, *PHARDWARE_PTE;
NT_ASSERT_SIZE(HARDWARE_PTE, 4);

/* ------------------------------------------------------------------------------------------
 * HAL.dll exports, ordinal = position in the sorted name list (HALFXS.DLL export table).
 * "K" = imported by NTOSKRNL.EXE (43 names). */
VOID HalAcquireDisplayOwnership(PHAL_RESET_DISPLAY_PARAMETERS ResetDisplayParameters); /* @1 */
NTSTATUS HalAdjustResourceList(PIO_RESOURCE_REQUIREMENTS_LIST *pResourceList);       /* @2 K */
BOOLEAN HalAllProcessorsStarted(VOID);                                                /* @3 K */
NTSTATUS HalAllocateAdapterChannel(PADAPTER_OBJECT AdapterObject, PWAIT_CONTEXT_BLOCK Wcb,
				   ULONG NumberOfMapRegisters,
				   PDRIVER_CONTROL ExecutionRoutine);                /* @4 K */
PVOID HalAllocateCommonBuffer(PADAPTER_OBJECT AdapterObject, ULONG Length,
			      PPHYSICAL_ADDRESS LogicalAddress, BOOLEAN CacheEnabled); /* @5 K */
PVOID HalAllocateCrashDumpRegisters(PADAPTER_OBJECT AdapterObject,
				    PULONG NumberOfMapRegisters);                     /* @6 */
NTSTATUS HalAssignSlotResources(PUNICODE_STRING RegistryPath, PUNICODE_STRING DriverClassName,
				PDRIVER_OBJECT DriverObject, PDEVICE_OBJECT DeviceObject,
				INTERFACE_TYPE BusType, ULONG BusNumber, ULONG SlotNumber,
				PCM_RESOURCE_LIST *AllocatedResources);              /* @7 */
VOID HalCalibratePerformanceCounter(volatile PLONG Number);                          /* @8 */
BOOLEAN HalCallBios(ULONG BiosCommand, PULONG Eax, PULONG Ebx, PULONG Ecx, PULONG Edx,
		    PULONG Esi, PULONG Edi, PULONG Ebp);                              /* @9 */
VOID HalChangeColorPage(PVOID NewColor, PVOID OldColor, ULONG PageFrame);           /* @10 K */
VOID HalDisableSystemInterrupt(ULONG Vector, KIRQL Irql);                            /* @11 K */
VOID HalDisplayString(PUCHAR String);                                                /* @12 K */
/* [seen HALFXS 0x80015604: a0 Vector, a1 Irql, a2 InterruptMode] */
BOOLEAN HalEnableSystemInterrupt(ULONG Vector, KIRQL Irql, KINTERRUPT_MODE InterruptMode); /* @13 K */
/* PHYSICAL_ADDRESS by value goes in a2/a3 */
BOOLEAN HalFlushCommonBuffer(PADAPTER_OBJECT AdapterObject, ULONG Length,
			     PHYSICAL_ADDRESS LogicalAddress, PVOID VirtualAddress);  /* @14 */
VOID HalFlushDcachePage(PVOID Color, ULONG PageFrame, ULONG Length);                /* @15 */
VOID HalFlushIoBuffers(PMDL Mdl, BOOLEAN ReadOperation, BOOLEAN DmaOperation);       /* @16 K */
/* [seen HALFXS 0x80013bcc: a1 Length, a2/a3 LogicalAddress, 16(sp) VirtualAddress] */
VOID HalFreeCommonBuffer(PADAPTER_OBJECT AdapterObject, ULONG Length,
			 PHYSICAL_ADDRESS LogicalAddress, PVOID VirtualAddress,
			 BOOLEAN CacheEnabled);                                       /* @17 */
PADAPTER_OBJECT HalGetAdapter(PDEVICE_DESCRIPTION DeviceDescription,
			      PULONG NumberOfMapRegisters);                           /* @18 */
ULONG HalGetBusData(BUS_DATA_TYPE BusDataType, ULONG BusNumber, ULONG SlotNumber, PVOID Buffer,
		    ULONG Length);                                                    /* @19 */
ULONG HalGetBusDataByOffset(BUS_DATA_TYPE BusDataType, ULONG BusNumber, ULONG SlotNumber,
			    PVOID Buffer, ULONG Offset, ULONG Length);               /* @20 */
ULONG HalGetDmaAlignmentRequirement(VOID);                                           /* @21 K */
/* [seen NTOSKRNL 0x6f1b8: a1 = 1024 (buffer length)] */
ARC_STATUS HalGetEnvironmentVariable(PCHAR Variable, USHORT Length, PCHAR Buffer);   /* @22 K */
/* checked against the DDK header (NTDDK.H) */
ULONG HalGetInterruptVector(INTERFACE_TYPE InterfaceType, ULONG BusNumber,
			    ULONG BusInterruptLevel, ULONG BusInterruptVector, PKIRQL Irql,
			    PKAFFINITY Affinity);                                     /* @23 K */
BOOLEAN HalInitSystem(ULONG Phase, PLOADER_PARAMETER_BLOCK LoaderBlock);            /* @24 K */
/* [seen NTOSKRNL 0x123a68: one argument, the processor number (lb)] */
VOID HalInitializeProcessor(ULONG Number);                                           /* @25 K */
BOOLEAN HalMakeBeep(ULONG Frequency);                                                /* @26 */
VOID HalProcessorIdle(VOID);                                                         /* @27 K */
VOID HalPurgeDcachePage(PVOID Color, ULONG PageFrame, ULONG Length);                /* @28 */
VOID HalPurgeIcachePage(PVOID Color, ULONG PageFrame, ULONG Length);                /* @29 */
VOID HalQueryDisplayParameters(PULONG WidthInCharacters, PULONG HeightInLines,
			       PULONG CursorColumn, PULONG CursorRow);                /* @30 K */
BOOLEAN HalQueryRealTimeClock(PTIME_FIELDS TimeFields);                              /* @31 K */
ULONG HalReadDmaCounter(PADAPTER_OBJECT AdapterObject);                              /* @32 */
VOID HalReportResourceUsage(VOID);                                                   /* @33 K */
VOID HalRequestIpi(ULONG Mask);                                                      /* @34 */
/* [seen NTOSKRNL 0x5f9fc: a0 = 3] */
VOID HalReturnToFirmware(FIRMWARE_REENTRY Routine);                                  /* @35 K */
ULONG HalSetBusData(BUS_DATA_TYPE BusDataType, ULONG BusNumber, ULONG SlotNumber, PVOID Buffer,
		    ULONG Length);                                                    /* @36 */
ULONG HalSetBusDataByOffset(BUS_DATA_TYPE BusDataType, ULONG BusNumber, ULONG SlotNumber,
			    PVOID Buffer, ULONG Offset, ULONG Length);               /* @37 */
VOID HalSetDisplayParameters(ULONG CursorColumn, ULONG CursorRow);                  /* @38 K */
ARC_STATUS HalSetEnvironmentVariable(PCHAR Variable, PCHAR Value);                   /* @39 K */
ULONG HalSetProfileInterval(ULONG Interval);                                         /* @40 K */
BOOLEAN HalSetRealTimeClock(PTIME_FIELDS TimeFields);                                /* @41 K */
ULONG HalSetTimeIncrement(ULONG DesiredIncrement);                                   /* @42 K */
BOOLEAN HalStartNextProcessor(PLOADER_PARAMETER_BLOCK LoaderBlock,
			      PKPROCESSOR_STATE ProcessorState);                      /* @43 */
VOID HalStartProfileInterrupt(KPROFILE_SOURCE ProfileSource);                        /* @44 K */
VOID HalStopProfileInterrupt(KPROFILE_SOURCE ProfileSource);                         /* @45 K */
VOID HalSweepDcache(VOID);                                                           /* @46 K */
VOID HalSweepDcacheRange(PVOID BaseAddress, ULONG Length);                           /* @47 K */
VOID HalSweepIcache(VOID);                                                           /* @48 K */
VOID HalSweepIcacheRange(PVOID BaseAddress, ULONG Length);                           /* @49 K */
/* [seen HALFXS 0x80013df4: a0 InterfaceType, a2/a3 BusAddress, 16(sp) AddressSpace,
 * 20(sp) TranslatedAddress] */
BOOLEAN HalTranslateBusAddress(INTERFACE_TYPE InterfaceType, ULONG BusNumber,
			       PHYSICAL_ADDRESS BusAddress, PULONG AddressSpace,
			       PPHYSICAL_ADDRESS TranslatedAddress);                  /* @50 K */
VOID HalZeroPage(PVOID NewColor, PVOID OldColor, ULONG PageFrame);                  /* @51 K */
VOID IoAssignDriveLetters(PLOADER_PARAMETER_BLOCK LoaderBlock, PSTRING NtDeviceName,
			  PUCHAR NtSystemPath, PSTRING NtSystemPathString);           /* @52 K */
BOOLEAN IoFlushAdapterBuffers(PADAPTER_OBJECT AdapterObject, PMDL Mdl, PVOID MapRegisterBase,
			      PVOID CurrentVa, ULONG Length, BOOLEAN WriteToDevice);  /* @53 */
VOID IoFreeAdapterChannel(PADAPTER_OBJECT AdapterObject);                            /* @54 */
VOID IoFreeMapRegisters(PADAPTER_OBJECT AdapterObject, PVOID MapRegisterBase,
			ULONG NumberOfMapRegisters);                                  /* @55 */
/* Returns a union: hidden result pointer in a0, then a1 AdapterObject, a2 Mdl, a3
 * MapRegisterBase, 16(sp) CurrentVa ... [seen HALFXS 0x8001461c] */
PHYSICAL_ADDRESS IoMapTransfer(PADAPTER_OBJECT AdapterObject, PMDL Mdl, PVOID MapRegisterBase,
			       PVOID CurrentVa, PULONG Length, BOOLEAN WriteToDevice); /* @56 */
NTSTATUS IoReadPartitionTable(PDEVICE_OBJECT DeviceObject, ULONG SectorSize,
			      BOOLEAN ReturnRecognizedPartitions,
			      PDRIVE_LAYOUT_INFORMATION *PartitionBuffer);            /* @57 K */
NTSTATUS IoSetPartitionInformation(PDEVICE_OBJECT DeviceObject, ULONG SectorSize,
				   ULONG PartitionNumber, ULONG PartitionType);      /* @58 */
NTSTATUS IoWritePartitionTable(PDEVICE_OBJECT DeviceObject, ULONG SectorSize,
			       ULONG SectorsPerTrack, ULONG NumberOfHeads,
			       PDRIVE_LAYOUT_INFORMATION PartitionBuffer);            /* @59 */
extern PUCHAR KdComPortInUse;                                                        /* @60 DATA */
ULONG KdPortGetByte(PUCHAR Input);                                                   /* @61 K */
/* [seen HALFXS 0x80014c50: a1 = LoaderBlock (reads +0x30), a2 = Initialize] */
BOOLEAN KdPortInitialize(PDEBUG_PARAMETERS DebugParameters, PLOADER_PARAMETER_BLOCK LoaderBlock,
			 BOOLEAN Initialize);                                         /* @62 K */
ULONG KdPortPollByte(PUCHAR Input);                                                  /* @63 K */
VOID KdPortPutByte(UCHAR Output);                                                    /* @64 K */
VOID KdPortRestore(VOID);                                                            /* @65 K */
VOID KdPortSave(VOID);                                                               /* @66 K */
VOID KeFlushWriteBuffer(VOID);                                                       /* @67 K */
/* [seen NTOSKRNL 0x21af8: a0 = hidden result pointer, a1 = Frequency] */
LARGE_INTEGER KeQueryPerformanceCounter(PLARGE_INTEGER Frequency);                   /* @68 K */
VOID KeStallExecutionProcessor(ULONG MicroSeconds);                                  /* @69 K */

/* ------------------------------------------------------------------------------------------
 * ntoskrnl.exe exports imported by the stock MIPS HALs (HALFXS, HALACR, HALR94A). */
VOID DbgBreakPoint(VOID);
VOID DbgBreakPointWithStatus(ULONG Status);
ULONG DbgPrint(PCSTR Format, ...);
PVOID ExAllocatePool(POOL_TYPE PoolType, ULONG NumberOfBytes);
PVOID ExAllocatePoolWithTag(POOL_TYPE PoolType, ULONG NumberOfBytes, ULONG Tag);
VOID ExFreePool(PVOID P);
LONG ExMipsInterlockedDecrementLong(PLONG Addend);  /* name seen in the export table; prototype [memory, unsure] */
PMDL IoAllocateMdl(PVOID VirtualAddress, ULONG Length, BOOLEAN SecondaryBuffer,
		   BOOLEAN ChargeQuota, PIRP Irp);
VOID IoFreeMdl(PMDL Mdl);
NTSTATUS IoReportHalResourceUsage(PUNICODE_STRING HalName, PCM_RESOURCE_LIST RawResourceList,
				  PCM_RESOURCE_LIST TranslatedResourceList,
				  ULONG ResourceListSize);
BOOLEAN KdPollBreakIn(VOID);
KIRQL KeAcquireSpinLockRaiseToDpc(PKSPIN_LOCK SpinLock);
VOID KeReleaseSpinLock(PKSPIN_LOCK SpinLock, KIRQL NewIrql);
VOID KeAcquireSpinLock(PKSPIN_LOCK SpinLock, PKIRQL OldIrql);
VOID KiAcquireSpinLock(PKSPIN_LOCK SpinLock);
VOID KiReleaseSpinLock(PKSPIN_LOCK SpinLock);
VOID KeInitializeSpinLock(PKSPIN_LOCK SpinLock);
/* [seen HALFXS 0x800107b8, 0x8001561c: KeSwapIrql(8) returns the old IRQL] */
KIRQL KeSwapIrql(KIRQL NewIrql);
VOID KeRaiseIrql(KIRQL NewIrql, PKIRQL OldIrql);
VOID KeLowerIrql(KIRQL NewIrql);
VOID KeBugCheck(ULONG BugCheckCode);
VOID KeBugCheckEx(ULONG BugCheckCode, ULONG P1, ULONG P2, ULONG P3, ULONG P4);
VOID KeChangeColorPage(PVOID NewColor, PVOID OldColor, ULONG PageFrame);
BOOLEAN KeConnectInterrupt(PKINTERRUPT Interrupt);
/* [seen HALFXS 0x800107d0: a0 = PTE pair on the stack, a1 = 0xffff8000 (virtual address)] */
VOID KeFillFixedEntryTb(HARDWARE_PTE Pte[2], PVOID Virtual, ULONG Index);
PCONFIGURATION_COMPONENT_DATA KeFindConfigurationEntry(PCONFIGURATION_COMPONENT_DATA Child,
						       CONFIGURATION_CLASS Class,
						       CONFIGURATION_TYPE Type, PULONG Key);
VOID KeFlushCurrentTb(VOID);
VOID KeInitializeDeviceQueue(PKDEVICE_QUEUE DeviceQueue);
BOOLEAN KeInsertDeviceQueue(PKDEVICE_QUEUE DeviceQueue, PKDEVICE_QUEUE_ENTRY DeviceQueueEntry);
PKDEVICE_QUEUE_ENTRY KeRemoveDeviceQueue(PKDEVICE_QUEUE DeviceQueue);
VOID KeInitializeEvent(PKEVENT Event, EVENT_TYPE Type, BOOLEAN State);
LONG KeSetEvent(PKEVENT Event, LONG Increment, BOOLEAN Wait);
NTSTATUS KeWaitForSingleObject(PVOID Object, KWAIT_REASON WaitReason, KPROCESSOR_MODE WaitMode,
			       BOOLEAN Alertable, PLARGE_INTEGER Timeout);
VOID KeInitializeInterrupt(PKINTERRUPT Interrupt, PKSERVICE_ROUTINE ServiceRoutine,
			   PVOID ServiceContext, PKSPIN_LOCK SpinLock, ULONG Vector, KIRQL Irql,
			   KIRQL SynchronizeIrql, KINTERRUPT_MODE InterruptMode,
			   BOOLEAN ShareVector, CCHAR ProcessorNumber, BOOLEAN FloatingSave);
VOID KeIpiInterrupt(PKTRAP_FRAME TrapFrame);
/* Called from assembly with the trap frame in a0 (from s8) [seen HALFXS 0x80016250] */
VOID KeProfileInterrupt(PKTRAP_FRAME TrapFrame);
/* checked against the DDK header (NTDDK.H); record: Entry, CallbackRoutine, Buffer, Length,
 * Component, Checksum, State (byte at 0x1c, BufferEmpty = 0) */
BOOLEAN KeRegisterBugCheckCallback(PKBUGCHECK_CALLBACK_RECORD CallbackRecord,
				   PKBUGCHECK_CALLBACK_ROUTINE CallbackRoutine, PVOID Buffer,
				   ULONG Length, PUCHAR Component);
/* [seen HALFXS 0x80018800: a0 = HAL routine address] */
VOID KeSetCacheErrorRoutine(PVOID Routine);
VOID KeSetDmaIoCoherency(ULONG Attributes);
/* [seen HALFXS 0x800187d0-0x800187ec: a0 = maximum, a1 = 10000 minimum] */
VOID KeSetTimeIncrement(ULONG MaximumIncrement, ULONG MinimumIncrement);
VOID KeUpdateRunTime(PKTRAP_FRAME TrapFrame);
/* Called from assembly: a0 = trap frame (from s8), a1 = time increment [seen HALFXS 0x80016124] */
VOID KeUpdateSystemTime(PKTRAP_FRAME TrapFrame, ULONG TimeIncrement);
PVOID MmAllocateNonCachedMemory(ULONG NumberOfBytes);
VOID MmFreeNonCachedMemory(PVOID BaseAddress, ULONG NumberOfBytes);
VOID MmBuildMdlForNonPagedPool(PMDL MemoryDescriptorList);
PVOID MmLockPagableDataSection(PVOID AddressWithinSection);
VOID MmUnlockPagableImageSection(PVOID ImageSectionHandle);
/* PHYSICAL_ADDRESS by value in a0/a1 */
PVOID MmMapIoSpace(PHYSICAL_ADDRESS PhysicalAddress, ULONG NumberOfBytes, BOOLEAN CacheEnable);
NTSTATUS ObCreateObject(KPROCESSOR_MODE ProbeMode, POBJECT_TYPE ObjectType,
			POBJECT_ATTRIBUTES ObjectAttributes, KPROCESSOR_MODE OwnershipMode,
			PVOID ParseContext, ULONG ObjectBodySize, ULONG PagedPoolCharge,
			ULONG NonPagedPoolCharge, PVOID *Object);
NTSTATUS ObInsertObject(PVOID Object, PVOID PassedAccessState, ACCESS_MASK DesiredAccess,
			ULONG ObjectPointerBias, PVOID *NewObject, PHANDLE Handle);
NTSTATUS ObReferenceObjectByPointer(PVOID Object, ACCESS_MASK DesiredAccess,
				    POBJECT_TYPE ObjectType, KPROCESSOR_MODE AccessMode);
LONG ObfDereferenceObject(PVOID Object);
NTSTATUS RtlAnsiStringToUnicodeString(PUNICODE_STRING Destination, PANSI_STRING Source,
				      BOOLEAN AllocateDestinationString);
VOID RtlFreeUnicodeString(PUNICODE_STRING UnicodeString);
VOID RtlInitAnsiString(PANSI_STRING DestinationString, PCSTR SourceString);
VOID RtlInitUnicodeString(PUNICODE_STRING DestinationString, PCWSTR SourceString);
VOID RtlInitializeBitMap(PRTL_BITMAP BitMapHeader, PULONG BitMapBuffer, ULONG SizeOfBitMap);
VOID RtlClearAllBits(PRTL_BITMAP BitMapHeader);
VOID RtlClearBits(PRTL_BITMAP BitMapHeader, ULONG StartingIndex, ULONG NumberToClear);
VOID RtlSetBits(PRTL_BITMAP BitMapHeader, ULONG StartingIndex, ULONG NumberToSet);
ULONG RtlFindClearBitsAndSet(PRTL_BITMAP BitMapHeader, ULONG NumberToFind, ULONG HintIndex);
LARGE_INTEGER RtlConvertUlongToLargeInteger(ULONG UnsignedInteger);
LARGE_INTEGER RtlExtendedLargeIntegerDivide(LARGE_INTEGER Dividend, ULONG Divisor,
					    PULONG Remainder);
VOID RtlUnwind(PVOID TargetFrame, PVOID TargetIp, PVOID ExceptionRecord, PVOID ReturnValue);
NTSTATUS ZwClose(HANDLE Handle);
NTSTATUS ZwOpenKey(PHANDLE KeyHandle, ACCESS_MASK DesiredAccess,
		   POBJECT_ATTRIBUTES ObjectAttributes);
NTSTATUS ZwQueryValueKey(HANDLE KeyHandle, PUNICODE_STRING ValueName, ULONG KeyValueInformationClass,
			 PVOID KeyValueInformation, ULONG Length, PULONG ResultLength);
PCHAR _strupr(PCHAR String);
INT memcmp(const void *a, const void *b, SIZE_T n);
PVOID memcpy(void *d, const void *s, SIZE_T n);
PVOID memmove(void *d, const void *s, SIZE_T n);
PVOID memset(void *d, INT c, SIZE_T n);
INT sprintf(PCHAR Buffer, PCSTR Format, ...);
SIZE_T strlen(PCSTR s);
PCHAR strstr(PCSTR s, PCSTR find);
VOID RtlMoveMemory(PVOID Destination, const VOID *Source, ULONG Length);
VOID RtlZeroMemory(PVOID Destination, ULONG Length);
VOID RtlFillMemory(PVOID Destination, ULONG Length, UCHAR Fill);

/* Data exports of ntoskrnl.exe used by the stock HALs: reach them through the IAT slot. */
NTIMPORT_DATA(PVOID, HalDispatchTable);          /* table of HAL routines the kernel calls */
NTIMPORT_DATA(PVOID, HalPrivateDispatchTable);
NTIMPORT_DATA(POBJECT_TYPE, IoAdapterObjectType);
NTIMPORT_DATA(BOOLEAN, KdDebuggerEnabled);
NTIMPORT_DATA(ULONG, KeNumberProcessIds);
NTIMPORT_DATA(CCHAR, KeNumberProcessors);
NTIMPORT_DATA(ULONG, KeNumberTbEntries);

/* Bug check codes used by HALs [memory] */
#define HAL_INITIALIZATION_FAILED 0x5C
#define MISMATCHED_HAL            0x79
#define NMI_HARDWARE_FAILURE      0x80

#endif
