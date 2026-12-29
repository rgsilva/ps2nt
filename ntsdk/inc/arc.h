/* Loader parameter block and ARC firmware types used by an NT 4.0 MIPS HAL.
 * [seen ADDR] = read at that NTOSKRNL.EXE address (docs/kernel-analysis.md Q10) unless another
 * image is named; [memory] = from public NT 4.0 knowledge, not verified. */
#ifndef NTSDK_ARC_H
#define NTSDK_ARC_H

#include <ntdef.h>

typedef enum _CONFIGURATION_CLASS {
	SystemClass, ProcessorClass, CacheClass, AdapterClass, ControllerClass, PeripheralClass,
	MemoryClass, MaximumClass
} CONFIGURATION_CLASS;                              /* [memory, ARC spec order] */

typedef ULONG CONFIGURATION_TYPE;                   /* enum in the ARC spec [memory] */

typedef struct _CONFIGURATION_COMPONENT {
	CONFIGURATION_CLASS Class;
	CONFIGURATION_TYPE Type;
	ULONG Flags;
	USHORT Version;
	USHORT Revision;
	ULONG Key;
	ULONG AffinityMask;
	ULONG ConfigurationDataLength;
	ULONG IdentifierLength;
	PCHAR Identifier;
} CONFIGURATION_COMPONENT, *PCONFIGURATION_COMPONENT;  /* [memory] */

typedef struct _CONFIGURATION_COMPONENT_DATA {
	struct _CONFIGURATION_COMPONENT_DATA *Parent;
	struct _CONFIGURATION_COMPONENT_DATA *Child;
	struct _CONFIGURATION_COMPONENT_DATA *Sibling;
	CONFIGURATION_COMPONENT ComponentEntry;
	PVOID ConfigurationData;
} CONFIGURATION_COMPONENT_DATA, *PCONFIGURATION_COMPONENT_DATA;  /* [memory] */

typedef enum _TYPE_OF_MEMORY {
	LoaderExceptionBlock, LoaderSystemBlock, LoaderFree, LoaderBad, LoaderLoadedProgram,
	LoaderFirmwareTemporary, LoaderFirmwarePermanent, LoaderOsloaderHeap, LoaderOsloaderStack,
	LoaderSystemCode, LoaderHalCode, LoaderBootDriver, LoaderConsoleInDriver,
	LoaderConsoleOutDriver, LoaderStartupDpcStack, LoaderStartupKernelStack,
	LoaderStartupPanicStack, LoaderStartupPcrPage, LoaderStartupPdrPage, LoaderRegistryData,
	LoaderMemoryData, LoaderNlsData, LoaderSpecialMemory, LoaderMaximum
} TYPE_OF_MEMORY;                                   /* [memory] */

typedef struct _MEMORY_ALLOCATION_DESCRIPTOR {
	LIST_ENTRY ListEntry;
	TYPE_OF_MEMORY MemoryType;
	ULONG BasePage;
	ULONG PageCount;
} MEMORY_ALLOCATION_DESCRIPTOR, *PMEMORY_ALLOCATION_DESCRIPTOR;  /* [memory] */

typedef struct _MIPS_LOADER_BLOCK {
	ULONG InterruptStack;                       /* 0x5c [seen, -> PCR+0x5c0] */
	ULONG FirstLevelDcacheSize;                 /* 0x60 [seen, -> PCR+0x484] */
	ULONG FirstLevelDcacheFillSize;             /* 0x64 [seen] */
	ULONG FirstLevelIcacheSize;                 /* 0x68 [seen] */
	ULONG FirstLevelIcacheFillSize;             /* 0x6c [seen] */
	ULONG GpBase;                               /* 0x70 [seen, boot gp, PCR+0x5f0] */
	ULONG PanicStack;                           /* 0x74 [seen, -> PCR+0x5c4] */
	ULONG PcrPage;                              /* 0x78 [seen, PFN] */
	ULONG PdrPage;                              /* 0x7c [seen, PFN] */
	ULONG SecondLevelDcacheSize;                /* 0x80 [seen, 0 = none] */
	ULONG SecondLevelDcacheFillSize;            /* 0x84 [seen] */
	ULONG SecondLevelIcacheSize;                /* 0x88 [seen] */
	ULONG SecondLevelIcacheFillSize;            /* 0x8c [seen] */
	ULONG PcrPage2;                             /* 0x90 [seen, PFN] */
} MIPS_LOADER_BLOCK;

typedef struct _LOADER_PARAMETER_BLOCK {
	LIST_ENTRY LoadOrderListHead;               /* 0x00 [memory] */
	LIST_ENTRY MemoryDescriptorListHead;        /* 0x08 [memory] */
	LIST_ENTRY BootDriverListHead;              /* 0x10 [memory] */
	ULONG KernelStack;                          /* 0x18 [seen] */
	ULONG Prcb;                                 /* 0x1c [seen] */
	ULONG Process;                              /* 0x20 [seen] */
	ULONG Thread;                               /* 0x24 [seen] */
	ULONG RegistryLength;                       /* 0x28 [memory] */
	PVOID RegistryBase;                         /* 0x2c [memory] */
	PCONFIGURATION_COMPONENT_DATA ConfigurationRoot; /* 0x30 [seen HALFXS 0x80014c78] */
	PCHAR ArcBootDeviceName;                    /* 0x34 [memory] */
	PCHAR ArcHalDeviceName;                     /* 0x38 [memory] */
	PCHAR NtBootPathName;                       /* 0x3c [memory] */
	PCHAR NtHalPathName;                        /* 0x40 [memory] */
	PCHAR LoadOptions;                          /* 0x44 [seen 0x783f4 KdInitSystem, _strupr/strstr] */
	PVOID NlsData;                              /* 0x48 [memory] */
	PVOID ArcDiskInformation;                   /* 0x4c [memory] */
	PVOID OemFontFile;                          /* 0x50 [memory] */
	PVOID SetupLoaderBlock;                     /* 0x54 [memory] */
	ULONG Spare1;                               /* 0x58 [memory] */
	union {
		MIPS_LOADER_BLOCK Mips;
	} u;                                        /* 0x5c */
} LOADER_PARAMETER_BLOCK, *PLOADER_PARAMETER_BLOCK;

NT_ASSERT_OFFSET(LOADER_PARAMETER_BLOCK, KernelStack, 0x18);
NT_ASSERT_OFFSET(LOADER_PARAMETER_BLOCK, ConfigurationRoot, 0x30);
NT_ASSERT_OFFSET(LOADER_PARAMETER_BLOCK, LoadOptions, 0x44);
NT_ASSERT_OFFSET(LOADER_PARAMETER_BLOCK, u.Mips.InterruptStack, 0x5c);
NT_ASSERT_OFFSET(LOADER_PARAMETER_BLOCK, u.Mips.GpBase, 0x70);
NT_ASSERT_OFFSET(LOADER_PARAMETER_BLOCK, u.Mips.PcrPage2, 0x90);

/* The ARC SYSTEM_PARAMETER_BLOCK is at 0x80001000; the kernel reads its RestartBlock (+0xc)
 * [seen 0x123cac-0x123ce8]. */
#define SYSTEM_BLOCK_ADDRESS 0x80001000UL

typedef enum _FIRMWARE_REENTRY {
	HalHaltRoutine, HalPowerDownRoutine, HalRestartRoutine, HalRebootRoutine,
	HalInteractiveModeRoutine, HalMaximumRoutine
} FIRMWARE_REENTRY, *PFIRMWARE_REENTRY;            /* [memory]; the kernel passes 3 [seen 0x5f9fc] */

#endif
