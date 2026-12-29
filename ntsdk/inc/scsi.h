/* NT 4.0 SCSI miniport interface (SCSIPORT.SYS) and the SCSI-2 data the class drivers use.
 * Checked against the DDK headers (src/storage/inc/SRB.H, SCSI.H, build 1381): field order,
 * types, constants. Offsets for the 32-bit MIPS compiler. Our own text. */
#ifndef NTSDK_SCSI_H
#define NTSDK_SCSI_H

#include <nthal.h>

typedef struct _ACCESS_RANGE {
	PHYSICAL_ADDRESS RangeStart;
	ULONG RangeLength;
	BOOLEAN RangeInMemory;
} ACCESS_RANGE, *PACCESS_RANGE;
NT_ASSERT_SIZE(ACCESS_RANGE, 16);

typedef enum _DMA_WIDTH { Width8Bits, Width16Bits, Width32Bits, MaximumDmaWidth } DMA_WIDTH;
typedef enum _DMA_SPEED { Compatible, TypeA, TypeB, TypeC, MaximumDmaSpeed } DMA_SPEED;

typedef struct _PORT_CONFIGURATION_INFORMATION {
	ULONG Length;
	ULONG SystemIoBusNumber;
	INTERFACE_TYPE AdapterInterfaceType;
	ULONG BusInterruptLevel;
	ULONG BusInterruptVector;
	KINTERRUPT_MODE InterruptMode;
	ULONG MaximumTransferLength;
	ULONG NumberOfPhysicalBreaks;
	ULONG DmaChannel;
	ULONG DmaPort;
	DMA_WIDTH DmaWidth;
	DMA_SPEED DmaSpeed;
	ULONG AlignmentMask;
	ULONG NumberOfAccessRanges;
	ACCESS_RANGE (*AccessRanges)[];
	PVOID Reserved;
	UCHAR NumberOfBuses;
	CCHAR InitiatorBusId[8];
	BOOLEAN ScatterGather;
	BOOLEAN Master;
	BOOLEAN CachesData;
	BOOLEAN AdapterScansDown;
	BOOLEAN AtdiskPrimaryClaimed;
	BOOLEAN AtdiskSecondaryClaimed;
	BOOLEAN Dma32BitAddresses;
	BOOLEAN DemandMode;
	BOOLEAN MapBuffers;
	BOOLEAN NeedPhysicalAddresses;
	BOOLEAN TaggedQueuing;
	BOOLEAN AutoRequestSense;
	BOOLEAN MultipleRequestPerLu;
	BOOLEAN ReceiveEvent;
	BOOLEAN RealModeInitialized;
	BOOLEAN BufferAccessScsiPortControlled;
	UCHAR MaximumNumberOfTargets;
	UCHAR ReservedUchars[2];
	ULONG SlotNumber;
	ULONG BusInterruptLevel2;
	ULONG BusInterruptVector2;
	KINTERRUPT_MODE InterruptMode2;
	ULONG DmaChannel2;
	ULONG DmaPort2;
	DMA_WIDTH DmaWidth2;
	DMA_SPEED DmaSpeed2;
	ULONG DeviceExtensionSize;
	ULONG SpecificLuExtensionSize;
	ULONG SrbExtensionSize;
} PORT_CONFIGURATION_INFORMATION, *PPORT_CONFIGURATION_INFORMATION;
/* scsiport reads Master +0x4a, DmaChannel +0x20, MapBuffers +0x51, AutoRequestSense +0x54
 * [seen SCSIPORT.SYS 0x15dc0-0x15ebc] */
NT_ASSERT_OFFSET(PORT_CONFIGURATION_INFORMATION, DmaChannel, 0x20);
NT_ASSERT_OFFSET(PORT_CONFIGURATION_INFORMATION, AccessRanges, 0x38);
NT_ASSERT_OFFSET(PORT_CONFIGURATION_INFORMATION, InitiatorBusId, 0x41);
NT_ASSERT_OFFSET(PORT_CONFIGURATION_INFORMATION, Master, 0x4a);
NT_ASSERT_OFFSET(PORT_CONFIGURATION_INFORMATION, MapBuffers, 0x51);
NT_ASSERT_OFFSET(PORT_CONFIGURATION_INFORMATION, AutoRequestSense, 0x54);
NT_ASSERT_OFFSET(PORT_CONFIGURATION_INFORMATION, BusInterruptLevel2, 0x60);
NT_ASSERT_SIZE(PORT_CONFIGURATION_INFORMATION, 0x88);

#define SP_UNINITIALIZED_VALUE ((ULONG)~0)

typedef struct _SCSI_REQUEST_BLOCK {
	USHORT Length;
	UCHAR Function;
	UCHAR SrbStatus;
	UCHAR ScsiStatus;
	UCHAR PathId;
	UCHAR TargetId;
	UCHAR Lun;
	UCHAR QueueTag;
	UCHAR QueueAction;
	UCHAR CdbLength;
	UCHAR SenseInfoBufferLength;
	ULONG SrbFlags;
	ULONG DataTransferLength;
	ULONG TimeOutValue;
	PVOID DataBuffer;
	PVOID SenseInfoBuffer;
	struct _SCSI_REQUEST_BLOCK *NextSrb;
	PVOID OriginalRequest;
	PVOID SrbExtension;
	ULONG QueueSortKey;
	UCHAR Cdb[16];
} SCSI_REQUEST_BLOCK, *PSCSI_REQUEST_BLOCK;
NT_ASSERT_OFFSET(SCSI_REQUEST_BLOCK, SrbFlags, 0x0c);
NT_ASSERT_OFFSET(SCSI_REQUEST_BLOCK, DataBuffer, 0x18);
NT_ASSERT_OFFSET(SCSI_REQUEST_BLOCK, Cdb, 0x30);
NT_ASSERT_SIZE(SCSI_REQUEST_BLOCK, 0x40);

#define SRB_FUNCTION_EXECUTE_SCSI    0x00
#define SRB_FUNCTION_IO_CONTROL      0x02
#define SRB_FUNCTION_SHUTDOWN        0x07
#define SRB_FUNCTION_FLUSH           0x08
#define SRB_FUNCTION_ABORT_COMMAND   0x10
#define SRB_FUNCTION_RESET_BUS       0x12
#define SRB_FUNCTION_RESET_DEVICE    0x13

#define SRB_STATUS_PENDING           0x00
#define SRB_STATUS_SUCCESS           0x01
#define SRB_STATUS_ABORT_FAILED      0x03
#define SRB_STATUS_ERROR             0x04
#define SRB_STATUS_INVALID_REQUEST   0x06
#define SRB_STATUS_SELECTION_TIMEOUT 0x0a
#define SRB_STATUS_DATA_OVERRUN      0x12
#define SRB_STATUS_INVALID_LUN       0x20
#define SRB_STATUS_INVALID_TARGET_ID 0x21
#define SRB_STATUS_BAD_FUNCTION      0x22
#define SRB_STATUS_AUTOSENSE_VALID   0x80

#define SRB_FLAGS_DISABLE_AUTOSENSE  0x00000020
#define SRB_FLAGS_DATA_IN            0x00000040
#define SRB_FLAGS_DATA_OUT           0x00000080

typedef BOOLEAN (*PHW_INITIALIZE)(PVOID DeviceExtension);
typedef BOOLEAN (*PHW_STARTIO)(PVOID DeviceExtension, PSCSI_REQUEST_BLOCK Srb);
typedef BOOLEAN (*PHW_INTERRUPT)(PVOID DeviceExtension);
typedef VOID (*PHW_TIMER)(PVOID DeviceExtension);
typedef VOID (*PHW_DMA_STARTED)(PVOID DeviceExtension);
typedef ULONG (*PHW_FIND_ADAPTER)(PVOID DeviceExtension, PVOID HwContext, PVOID BusInformation,
				  PCHAR ArgumentString, PPORT_CONFIGURATION_INFORMATION ConfigInfo,
				  PBOOLEAN Again);
typedef BOOLEAN (*PHW_RESET_BUS)(PVOID DeviceExtension, ULONG PathId);
typedef BOOLEAN (*PHW_ADAPTER_STATE)(PVOID DeviceExtension, PVOID Context, BOOLEAN SaveState);

#define SP_RETURN_NOT_FOUND  0
#define SP_RETURN_FOUND      1
#define SP_RETURN_ERROR      2
#define SP_RETURN_BAD_CONFIG 3

typedef enum _SCSI_NOTIFICATION_TYPE {
	RequestComplete, NextRequest, NextLuRequest, ResetDetected, CallDisableInterrupts,
	CallEnableInterrupts, RequestTimerCall
} SCSI_NOTIFICATION_TYPE;

typedef struct _HW_INITIALIZATION_DATA {
	ULONG HwInitializationDataSize;
	INTERFACE_TYPE AdapterInterfaceType;
	PHW_INITIALIZE HwInitialize;
	PHW_STARTIO HwStartIo;
	PHW_INTERRUPT HwInterrupt;
	PHW_FIND_ADAPTER HwFindAdapter;
	PHW_RESET_BUS HwResetBus;
	PHW_DMA_STARTED HwDmaStarted;
	PHW_ADAPTER_STATE HwAdapterState;
	ULONG DeviceExtensionSize;
	ULONG SpecificLuExtensionSize;
	ULONG SrbExtensionSize;
	ULONG NumberOfAccessRanges;
	PVOID Reserved;
	BOOLEAN MapBuffers;
	BOOLEAN NeedPhysicalAddresses;
	BOOLEAN TaggedQueuing;
	BOOLEAN AutoRequestSense;
	BOOLEAN MultipleRequestPerLu;
	BOOLEAN ReceiveEvent;
	USHORT VendorIdLength;
	PVOID VendorId;
	USHORT ReservedUshort;
	USHORT DeviceIdLength;
	PVOID DeviceId;
} HW_INITIALIZATION_DATA, *PHW_INITIALIZATION_DATA;
NT_ASSERT_OFFSET(HW_INITIALIZATION_DATA, MapBuffers, 0x38);
NT_ASSERT_OFFSET(HW_INITIALIZATION_DATA, VendorId, 0x40);
NT_ASSERT_SIZE(HW_INITIALIZATION_DATA, 0x4c);

/* SCSIPORT.SYS exports (ntsdk/lib/scsiport.def) */
ULONG ScsiPortInitialize(PVOID Argument1, PVOID Argument2, PHW_INITIALIZATION_DATA HwInitializationData,
			 PVOID HwContext);
VOID ScsiPortNotification(SCSI_NOTIFICATION_TYPE NotificationType, PVOID HwDeviceExtension, ...);
VOID ScsiPortMoveMemory(PVOID WriteBuffer, PVOID ReadBuffer, ULONG Length);
VOID ScsiDebugPrint(ULONG DebugPrintLevel, const char *DebugMessage, ...);

/* SCSI-2 operation codes (SCSI.H) */
#define SCSIOP_TEST_UNIT_READY     0x00
#define SCSIOP_REZERO_UNIT         0x01
#define SCSIOP_REQUEST_SENSE       0x03
#define SCSIOP_FORMAT_UNIT         0x04
#define SCSIOP_REASSIGN_BLOCKS     0x07
#define SCSIOP_READ6               0x08
#define SCSIOP_WRITE6              0x0a
#define SCSIOP_SEEK6               0x0b
#define SCSIOP_INQUIRY             0x12
#define SCSIOP_VERIFY6             0x13
#define SCSIOP_MODE_SELECT         0x15
#define SCSIOP_RESERVE_UNIT        0x16
#define SCSIOP_RELEASE_UNIT        0x17
#define SCSIOP_MODE_SENSE          0x1a
#define SCSIOP_START_STOP_UNIT     0x1b
#define SCSIOP_MEDIUM_REMOVAL      0x1e
#define SCSIOP_READ_CAPACITY       0x25
#define SCSIOP_READ                0x28
#define SCSIOP_WRITE               0x2a
#define SCSIOP_SEEK                0x2b
#define SCSIOP_VERIFY              0x2f
#define SCSIOP_SYNCHRONIZE_CACHE   0x35
#define SCSIOP_READ_TOC            0x43
#define SCSIOP_MODE_SENSE10        0x5a

#define SCSISTAT_GOOD              0x00
#define SCSISTAT_CHECK_CONDITION   0x02

#define SCSI_SENSE_NO_SENSE        0x00
#define SCSI_SENSE_NOT_READY       0x02
#define SCSI_SENSE_MEDIUM_ERROR    0x03
#define SCSI_SENSE_ILLEGAL_REQUEST 0x05
#define SCSI_SENSE_DATA_PROTECT    0x07
#define SCSI_ADSENSE_NO_SENSE      0x00
#define SCSI_ADSENSE_LUN_NOT_READY 0x04
#define SCSI_ADSENSE_ILLEGAL_COMMAND 0x20
#define SCSI_ADSENSE_ILLEGAL_BLOCK 0x21
#define SCSI_ADSENSE_INVALID_CDB   0x24
#define SCSI_ADSENSE_WRITE_PROTECT 0x27

#define DIRECT_ACCESS_DEVICE       0x00
#define READ_ONLY_DIRECT_ACCESS_DEVICE 0x05

/* INQUIRY data (SCSI.H INQUIRYDATA, 36 bytes) */
typedef struct _INQUIRYDATA {
	UCHAR DeviceType;      /* 4:0 type, 7:5 qualifier */
	UCHAR RemovableMedia;  /* bit 7 */
	UCHAR Versions;
	UCHAR ResponseDataFormat;
	UCHAR AdditionalLength;
	UCHAR Reserved[2];
	UCHAR Capabilities;
	UCHAR VendorId[8];
	UCHAR ProductId[16];
	UCHAR ProductRevisionLevel[4];
} INQUIRYDATA, *PINQUIRYDATA;
NT_ASSERT_SIZE(INQUIRYDATA, 36);

/* fixed-format sense data (SCSI.H SENSE_DATA, 18 bytes) */
typedef struct _SENSE_DATA {
	UCHAR ErrorCode;       /* 0x70 current, bit 7 valid */
	UCHAR SegmentNumber;
	UCHAR SenseKey;        /* 3:0 */
	UCHAR Information[4];
	UCHAR AdditionalSenseLength;
	UCHAR CommandSpecificInformation[4];
	UCHAR AdditionalSenseCode;
	UCHAR AdditionalSenseCodeQualifier;
	UCHAR FieldReplaceableUnitCode;
	UCHAR SenseKeySpecific[3];
} SENSE_DATA, *PSENSE_DATA;
NT_ASSERT_SIZE(SENSE_DATA, 18);

/* READ CAPACITY data: big-endian last LBA and block length (SCSI.H READ_CAPACITY_DATA) */
typedef struct _READ_CAPACITY_DATA {
	ULONG LogicalBlockAddress;
	ULONG BytesPerBlock;
} READ_CAPACITY_DATA, *PREAD_CAPACITY_DATA;

#endif
