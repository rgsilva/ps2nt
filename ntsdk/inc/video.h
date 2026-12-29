/* NT 4.0 video miniport interface (VIDEOPRT.SYS) and the IOCTL data of the display drivers.
 * Checked against the DDK headers (src/video/inc/VIDEO.H, inc/NTDDVDEO.H, inc/DDERROR.H,
 * build 1381): field order, types, constants. Offsets for the 32-bit MIPS compiler. Own text. */
#ifndef NTSDK_VIDEO_H
#define NTSDK_VIDEO_H

#include <nthal.h>

typedef LONG VP_STATUS;
#define NO_ERROR                0
#define ERROR_INVALID_FUNCTION  1
#define ERROR_NOT_ENOUGH_MEMORY 8
#define ERROR_INVALID_PARAMETER 87
#define ERROR_INSUFFICIENT_BUFFER 122
#define ERROR_DEV_NOT_EXIST     55

typedef struct _STATUS_BLOCK {
	VP_STATUS Status;
	ULONG Information;
} STATUS_BLOCK, *PSTATUS_BLOCK;

typedef struct _VIDEO_REQUEST_PACKET {
	ULONG IoControlCode;
	PSTATUS_BLOCK StatusBlock;
	PVOID InputBuffer;
	ULONG InputBufferLength;
	PVOID OutputBuffer;
	ULONG OutputBufferLength;
} VIDEO_REQUEST_PACKET, *PVIDEO_REQUEST_PACKET;

typedef struct _VIDEO_ACCESS_RANGE {
	PHYSICAL_ADDRESS RangeStart;
	ULONG RangeLength;
	UCHAR RangeInIoSpace;
	UCHAR RangeVisible;
	UCHAR RangeShareable;
} VIDEO_ACCESS_RANGE, *PVIDEO_ACCESS_RANGE;
NT_ASSERT_SIZE(VIDEO_ACCESS_RANGE, 16);

typedef struct _VIDEO_PORT_CONFIG_INFO {
	ULONG Length;
	ULONG SystemIoBusNumber;
	INTERFACE_TYPE AdapterInterfaceType;
	ULONG BusInterruptLevel;
	ULONG BusInterruptVector;
	KINTERRUPT_MODE InterruptMode;
	ULONG NumEmulatorAccessEntries;
	PVOID EmulatorAccessEntries;
	ULONG EmulatorAccessEntriesContext;
	PHYSICAL_ADDRESS VdmPhysicalVideoMemoryAddress;
	ULONG VdmPhysicalVideoMemoryLength;
	ULONG HardwareStateSize;
	ULONG DmaChannel;
	ULONG DmaPort;
	UCHAR DmaShareable;
	UCHAR InterruptShareable;
} VIDEO_PORT_CONFIG_INFO, *PVIDEO_PORT_CONFIG_INFO;
NT_ASSERT_OFFSET(VIDEO_PORT_CONFIG_INFO, VdmPhysicalVideoMemoryAddress, 0x28);
NT_ASSERT_OFFSET(VIDEO_PORT_CONFIG_INFO, HardwareStateSize, 0x34);

typedef VP_STATUS (*PVIDEO_HW_FIND_ADAPTER)(PVOID HwDeviceExtension, PVOID HwContext,
					    PWSTR ArgumentString, PVIDEO_PORT_CONFIG_INFO ConfigInfo,
					    PUCHAR Again);
typedef BOOLEAN (*PVIDEO_HW_INITIALIZE)(PVOID HwDeviceExtension);
typedef BOOLEAN (*PVIDEO_HW_INTERRUPT)(PVOID HwDeviceExtension);
typedef BOOLEAN (*PVIDEO_HW_START_IO)(PVOID HwDeviceExtension, PVIDEO_REQUEST_PACKET RequestPacket);
typedef BOOLEAN (*PVIDEO_HW_RESET_HW)(PVOID HwDeviceExtension, ULONG Columns, ULONG Rows);
typedef VOID (*PVIDEO_HW_TIMER)(PVOID HwDeviceExtension);

typedef struct _VIDEO_HW_INITIALIZATION_DATA {
	ULONG HwInitDataSize;
	INTERFACE_TYPE AdapterInterfaceType;
	PVIDEO_HW_FIND_ADAPTER HwFindAdapter;
	PVIDEO_HW_INITIALIZE HwInitialize;
	PVIDEO_HW_INTERRUPT HwInterrupt;
	PVIDEO_HW_START_IO HwStartIO;
	ULONG HwDeviceExtensionSize;
	ULONG StartingDeviceNumber;
	PVIDEO_HW_RESET_HW HwResetHw;
	PVIDEO_HW_TIMER HwTimer;
} VIDEO_HW_INITIALIZATION_DATA, *PVIDEO_HW_INITIALIZATION_DATA;
NT_ASSERT_SIZE(VIDEO_HW_INITIALIZATION_DATA, 0x28);

/* VIDEOPRT.SYS exports (ntsdk/lib/videoprt.def) */
ULONG VideoPortInitialize(PVOID Argument1, PVOID Argument2,
			  PVIDEO_HW_INITIALIZATION_DATA HwInitializationData, PVOID HwContext);
/* PhysicalAddress by value: aligned register pair a2/a3; Length at 16(sp) */
VP_STATUS VideoPortMapMemory(PVOID HwDeviceExtension, PHYSICAL_ADDRESS PhysicalAddress,
			     PULONG Length, PULONG InIoSpace, PVOID *VirtualAddress);
VP_STATUS VideoPortUnmapMemory(PVOID HwDeviceExtension, PVOID VirtualAddress, HANDLE ProcessHandle);
VOID VideoPortDebugPrint(ULONG DebugPrintLevel, const char *DebugMessage, ...);
/* writes a value under the device key (...\Services\<driver>\Device0), DDK VIDEO.H */
VP_STATUS VideoPortSetRegistryParameters(PVOID HwDeviceExtension, PWSTR ValueName, PVOID ValueData, ULONG ValueLength);
/* reads a value of the device key: the routine gets its data; error if the value is missing */
typedef VP_STATUS (*PMINIPORT_GET_REGISTRY_ROUTINE)(PVOID HwDeviceExtension, PVOID Context, PWSTR ValueName,
						    PVOID ValueData, ULONG ValueLength);
VP_STATUS VideoPortGetRegistryParameters(PVOID HwDeviceExtension, PWSTR ParameterName, UCHAR IsParameterFileName,
					 PMINIPORT_GET_REGISTRY_ROUTINE GetRegistryRoutine, PVOID Context);

/* NTDDVDEO.H: FILE_DEVICE_VIDEO 0x23, METHOD_BUFFERED */
#define VIDEO_IOCTL(fn) ((0x23u << 16) | ((fn) << 2))
#define IOCTL_VIDEO_QUERY_AVAIL_MODES          VIDEO_IOCTL(0x100)
#define IOCTL_VIDEO_QUERY_NUM_AVAIL_MODES      VIDEO_IOCTL(0x101)
#define IOCTL_VIDEO_QUERY_CURRENT_MODE         VIDEO_IOCTL(0x102)
#define IOCTL_VIDEO_SET_CURRENT_MODE           VIDEO_IOCTL(0x103)
#define IOCTL_VIDEO_RESET_DEVICE               VIDEO_IOCTL(0x104)
#define IOCTL_VIDEO_SET_COLOR_REGISTERS        VIDEO_IOCTL(0x107)
#define IOCTL_VIDEO_MAP_VIDEO_MEMORY           VIDEO_IOCTL(0x116)
#define IOCTL_VIDEO_UNMAP_VIDEO_MEMORY         VIDEO_IOCTL(0x117)
#define IOCTL_VIDEO_ENABLE_POINTER             VIDEO_IOCTL(0x10e)
#define IOCTL_VIDEO_DISABLE_POINTER            VIDEO_IOCTL(0x10f)
#define IOCTL_VIDEO_SET_POINTER_ATTR           VIDEO_IOCTL(0x110)
#define IOCTL_VIDEO_QUERY_POINTER_ATTR         VIDEO_IOCTL(0x111)
#define IOCTL_VIDEO_SET_POINTER_POSITION       VIDEO_IOCTL(0x112)
#define IOCTL_VIDEO_QUERY_POINTER_POSITION     VIDEO_IOCTL(0x113)
#define IOCTL_VIDEO_QUERY_POINTER_CAPABILITIES VIDEO_IOCTL(0x114)
#define IOCTL_VIDEO_QUERY_PUBLIC_ACCESS_RANGES VIDEO_IOCTL(0x118)
#define IOCTL_VIDEO_FREE_PUBLIC_ACCESS_RANGES  VIDEO_IOCTL(0x119)

typedef struct _VIDEO_POINTER_POSITION {
	SHORT Column;
	SHORT Row;
} VIDEO_POINTER_POSITION, *PVIDEO_POINTER_POSITION;

typedef struct _VIDEO_POINTER_ATTRIBUTES {
	ULONG Flags;
	ULONG Width;
	ULONG Height;
	ULONG WidthInBytes;
	ULONG Enable;
	SHORT Column;
	SHORT Row;
	UCHAR Pixels[1]; /* mono: AND mask, then XOR mask, Height rows of WidthInBytes */
} VIDEO_POINTER_ATTRIBUTES, *PVIDEO_POINTER_ATTRIBUTES;

typedef struct _VIDEO_POINTER_CAPABILITIES {
	ULONG Flags;
	ULONG MaxWidth;
	ULONG MaxHeight;
	ULONG HWPtrBitmapStart;
	ULONG HWPtrBitmapEnd;
} VIDEO_POINTER_CAPABILITIES, *PVIDEO_POINTER_CAPABILITIES;
#define VIDEO_MODE_ASYNC_POINTER 0x01
#define VIDEO_MODE_MONO_POINTER  0x02
#define VIDEO_MODE_COLOR_POINTER 0x04

typedef struct _VIDEO_NUM_MODES {
	ULONG NumModes;
	ULONG ModeInformationLength;
} VIDEO_NUM_MODES, *PVIDEO_NUM_MODES;

typedef struct _VIDEO_MODE {
	ULONG RequestedMode;
} VIDEO_MODE, *PVIDEO_MODE;
#define VIDEO_MODE_NO_ZERO_MEMORY 0x80000000u
#define VIDEO_MODE_MAP_MEM_LINEAR 0x40000000u

typedef struct _VIDEO_MODE_INFORMATION {
	ULONG Length;
	ULONG ModeIndex;
	ULONG VisScreenWidth;
	ULONG VisScreenHeight;
	ULONG ScreenStride;
	ULONG NumberOfPlanes;
	ULONG BitsPerPlane;
	ULONG Frequency;
	ULONG XMillimeter;
	ULONG YMillimeter;
	ULONG NumberRedBits;
	ULONG NumberGreenBits;
	ULONG NumberBlueBits;
	ULONG RedMask;
	ULONG GreenMask;
	ULONG BlueMask;
	ULONG AttributeFlags;
	ULONG VideoMemoryBitmapWidth;
	ULONG VideoMemoryBitmapHeight;
	ULONG DriverSpecificAttributeFlags;
} VIDEO_MODE_INFORMATION, *PVIDEO_MODE_INFORMATION;
/* setupdd copies 0x50 bytes per mode, reads +0x18 BitsPerPlane, +0x40 AttributeFlags
 * [seen SETUPDD.SYS 0x3d904-0x3d954, 0x3ddb8-0x3de10] */
NT_ASSERT_OFFSET(VIDEO_MODE_INFORMATION, BitsPerPlane, 0x18);
NT_ASSERT_OFFSET(VIDEO_MODE_INFORMATION, AttributeFlags, 0x40);
NT_ASSERT_SIZE(VIDEO_MODE_INFORMATION, 0x50);

#define VIDEO_MODE_COLOR           0x0001
#define VIDEO_MODE_GRAPHICS        0x0002
#define VIDEO_MODE_PALETTE_DRIVEN  0x0004
#define VIDEO_MODE_MANAGED_PALETTE 0x0008
#define VIDEO_MODE_INTERLACED      0x0010

typedef struct _VIDEO_MEMORY {
	PVOID RequestedVirtualAddress;
} VIDEO_MEMORY, *PVIDEO_MEMORY;

typedef struct _VIDEO_MEMORY_INFORMATION {
	PVOID VideoRamBase;
	ULONG VideoRamLength;
	PVOID FrameBufferBase;
	ULONG FrameBufferLength;
} VIDEO_MEMORY_INFORMATION, *PVIDEO_MEMORY_INFORMATION;

typedef struct _VIDEO_CLUTDATA {
	UCHAR Red;
	UCHAR Green;
	UCHAR Blue;
	UCHAR Unused;
} VIDEO_CLUTDATA;

typedef struct _VIDEO_CLUT {
	USHORT NumEntries;
	USHORT FirstEntry;
	union {
		VIDEO_CLUTDATA RgbArray;
		ULONG RgbLong;
	} LookupTable[1];
} VIDEO_CLUT, *PVIDEO_CLUT;
NT_ASSERT_OFFSET(VIDEO_CLUT, LookupTable, 4);

typedef struct _VIDEO_PUBLIC_ACCESS_RANGES {
	ULONG InIoSpace;
	ULONG MappedInIoSpace;
	PVOID VirtualAddress;
} VIDEO_PUBLIC_ACCESS_RANGES, *PVIDEO_PUBLIC_ACCESS_RANGES;

#endif
