/* NT 4.0 MIPS processor control region (KPCR) and IRQL levels, as far as a HAL needs them.
 * Offsets: [seen IMAGE ADDR] = an access at that address (zero-based PCR addressing,
 * tools/ntpe/pcrscan.py, or docs/kernel-analysis.md); [memory] = name or meaning from public
 * NT/MIPS knowledge, not verified. Only the offsets are checked by _Static_assert below. */
#ifndef NTSDK_NTMIPS_H
#define NTSDK_NTMIPS_H

#include <ntdef.h>

/* The PCR is a wired TLB entry at 0xFFFFF000; NT code addresses it as `lw x,-N(zero)`.
 * [seen docs/kernel-analysis.md Q5: TLB entries 0/1 map 0xFFFFF000] */
#define KIPCR 0xFFFFF000UL
#define PCR ((volatile KPCR *)KIPCR)

/* IRQL levels: PASSIVE..HIGH and SYNCH_LEVEL checked against the DDK header (NTDDK.H, MIPS part).
 * CLOCK2_LEVEL 7 is the HALFXS use (clock routine in [7]), not a DDK MIPS define. Also: the HAL table PCR->IrqlTable has 9 entries,
 * IRQL 0..8 [seen HALFXS 0x8001864c, docs/kernel-analysis.md Q4]; KiInterruptException runs
 * IRQL >= 3 on the interrupt stack and IRQL 1/2 (APC/DPC) on the thread stack
 * [seen 0xb0978-0xb09f4]; HALFXS puts its clock routine in InterruptRoutine[7] and the profile
 * routine in [8] [seen 0x800184d4, 0x800184e8]. */
#define PASSIVE_LEVEL  0
#define LOW_LEVEL      0
#define APC_LEVEL      1
#define DISPATCH_LEVEL 2
#define IPI_LEVEL      7
#define POWER_LEVEL    7
#define PROFILE_LEVEL  8
#define HIGH_LEVEL     8
#define SYNCH_LEVEL    (IPI_LEVEL - 1)
#define CLOCK2_LEVEL   7

#define MAXIMUM_VECTOR 256

typedef VOID (*PKINTERRUPT_ROUTINE)(VOID);
typedef BOOLEAN (*PKBUS_ERROR_ROUTINE)(PVOID ExceptionRecord, PVOID ExceptionFrame,
				       PVOID TrapFrame);

/* Field order 0x000..0x51c (to NotMember) checked against the DDK header (NTDDK.H, MIPS KPCR).
 * The DDK names 0x520..0x55b SystemReserved[15], 0x55c DcacheAlignment, 0x560..0x59f HalReserved[16];
 * the rest is not architected. Offsets above 0x5a0 below are from the kernel code. */
typedef struct _KPCR {
	USHORT MinorVersion;                         /* 0x000 [memory] */
	USHORT MajorVersion;                         /* 0x002 [memory] */
	/* indexed by IRQL for the CPU interrupt lines, then by vector [seen kernel 0xb09xx call
	 * PCR+0x4[irql]; HALFXS writes [4] 0x800180bc, [5] 0x80012954, [7] [8] 0x800184d4] */
	PKINTERRUPT_ROUTINE InterruptRoutine[MAXIMUM_VECTOR];   /* 0x004 */
	PVOID XcodeDispatch[32];                     /* 0x404 [seen kernel 0x122860-0x12296c] */
	ULONG FirstLevelDcacheSize;                  /* 0x484 [seen HALFXS 0x80015ee0 HalSweepDcache] */
	ULONG FirstLevelDcacheFillSize;              /* 0x488 [seen HALFXS 0x80015c3c] */
	ULONG FirstLevelIcacheSize;                  /* 0x48c [seen HALFXS 0x80015f7c] */
	ULONG FirstLevelIcacheFillSize;              /* 0x490 [seen HALFXS 0x80015e24] */
	ULONG SecondLevelDcacheSize;                 /* 0x494 [seen HALFXS 0x80015f04] */
	ULONG SecondLevelDcacheFillSize;             /* 0x498 [seen HALFXS 0x80015c38] */
	ULONG SecondLevelIcacheSize;                 /* 0x49c [seen HALFXS 0x80015f5c] */
	ULONG SecondLevelIcacheFillSize;             /* 0x4a0 [seen HALFXS 0x80015e20] */
	PVOID Prcb;                                  /* 0x4a4 [seen HALFXS 0x800150d4, kernel 0x9dd68] */
	PVOID Teb;                                   /* 0x4a8 [seen kernel 0x109c0; name memory] */
	PVOID TlsArray;                              /* 0x4ac [seen kernel 0x3c7f8; name memory] */
	ULONG DcacheFillSize;                        /* 0x4b0 [seen HALFXS 0x80010fbc HalGetDmaAlignmentRequirement] */
	ULONG IcacheAlignment;                       /* 0x4b4 [memory] */
	ULONG IcacheFillSize;                        /* 0x4b8 [seen docs/kernel-analysis.md Q6; name memory] */
	ULONG ProcessorId;                           /* 0x4bc [seen kernel 0x120c38; PRId copy, docs Q6] */
	ULONG ProfileInterval;                       /* 0x4c0 [memory] */
	ULONG ProfileCount;                          /* 0x4c4 [memory] */
	ULONG StallExecutionCount;                   /* 0x4c8 [seen HALFXS 0x80018424 HalpCalibrateStall] */
	ULONG StallScaleFactor;                      /* 0x4cc [seen HALFXS 0x80018420; kernel default 50] */
	CCHAR Number;                                /* 0x4d0 [seen HALFXS 0x800105bc lb] */
	CCHAR Spare0[3];                             /* 0x4d1 */
	PKBUS_ERROR_ROUTINE DataBusError;            /* 0x4d4 [seen HALFXS 0x8001874c HalInitSystem] */
	PKBUS_ERROR_ROUTINE InstructionBusError;     /* 0x4d8 [seen HALFXS 0x80018754; kernel 0xae85c KiInstructionBusError] */
	ULONG CachePolicy;                           /* 0x4dc [seen kernel 0xd9958; Config.K0, docs Q6] */
	UCHAR IrqlMask[32];                          /* 0x4e0 [seen HALFXS 0x800185e4-0x8001864c] */
	UCHAR IrqlTable[9];                          /* 0x500 [seen HALFXS 0x8001864c] */
	KIRQL CurrentIrql;                           /* 0x509 [seen kernel 0x14e3c and 41 more] */
	UCHAR Spare1[2];                             /* 0x50a */
	KAFFINITY SetMember;                         /* 0x50c [seen HALFXS 0x80012a8c, kernel 0xb1890 KiProcessProfileList] */
	ULONG ReservedVectors;                       /* 0x510 [seen HALFXS 0x80018718, kernel 0xedbb0 KeConnectInterrupt; name memory] */
	PVOID CurrentThread;                         /* 0x514 [seen kernel 0x9d4b0, docs Q2] */
	ULONG AlignedCachePolicy;                    /* 0x518 [seen HALFXS 0x80015c04; Config.K0 << 3, docs Q6] */
	ULONG NotMember;                             /* 0x51c [memory] */
	ULONG Config[2];                             /* 0x520 [seen kernel 0xeb440 (raw Config, docs Q6)] */
	ULONG Reserved0[34];                         /* 0x528..0x5af: kernel use [seen kernel 0xf4ff8, 0xb07c4, 0xa2618 (ASID 0x5a8)] */
	ULONG Reserved1[4];                          /* 0x5b0 [seen kernel 0xa6718] */
	PVOID InterruptStack;                        /* 0x5c0 [seen kernel 0xa6714, docs Q10] */
	PVOID PanicStack;                            /* 0x5c4 [seen kernel 0xeb448, docs Q10] */
	ULONG BadVaddr;                              /* 0x5c8 [seen kernel 0xaf358, docs Q2] */
	PVOID InitialStack;                          /* 0x5cc [seen kernel 0xa2600, docs Q10] */
	PVOID StackLimit;                            /* 0x5d0 [seen kernel 0xa2604, docs Q10] */
	ULONG SavedEpc;                              /* 0x5d4 [seen kernel 0xa6790, docs Q2] */
	ULONGLONG SavedT7;                           /* 0x5d8 [seen kernel 0xa6788, docs Q2] */
	ULONGLONG SavedT8;                           /* 0x5e0 [seen kernel 0xeb3f4] */
	ULONGLONG SavedT9;                           /* 0x5e8 [seen kernel 0xeb3f8] */
	PVOID SystemGp;                              /* 0x5f0 [seen kernel 0xeb480, docs Q2] */
	ULONG QuantumEnd;                            /* 0x5f4 [seen kernel 0xb2720 KiDispatchInterrupt; name memory] */
} KPCR, *PKPCR;

NT_ASSERT_OFFSET(KPCR, InterruptRoutine, 0x004);
NT_ASSERT_OFFSET(KPCR, XcodeDispatch, 0x404);
NT_ASSERT_OFFSET(KPCR, FirstLevelDcacheSize, 0x484);
NT_ASSERT_OFFSET(KPCR, SecondLevelIcacheFillSize, 0x4a0);
NT_ASSERT_OFFSET(KPCR, Prcb, 0x4a4);
NT_ASSERT_OFFSET(KPCR, DcacheFillSize, 0x4b0);
NT_ASSERT_OFFSET(KPCR, ProcessorId, 0x4bc);
NT_ASSERT_OFFSET(KPCR, StallExecutionCount, 0x4c8);
NT_ASSERT_OFFSET(KPCR, StallScaleFactor, 0x4cc);
NT_ASSERT_OFFSET(KPCR, Number, 0x4d0);
NT_ASSERT_OFFSET(KPCR, DataBusError, 0x4d4);
NT_ASSERT_OFFSET(KPCR, InstructionBusError, 0x4d8);
NT_ASSERT_OFFSET(KPCR, CachePolicy, 0x4dc);
NT_ASSERT_OFFSET(KPCR, IrqlMask, 0x4e0);
NT_ASSERT_OFFSET(KPCR, IrqlTable, 0x500);
NT_ASSERT_OFFSET(KPCR, CurrentIrql, 0x509);
NT_ASSERT_OFFSET(KPCR, SetMember, 0x50c);
NT_ASSERT_OFFSET(KPCR, ReservedVectors, 0x510);
NT_ASSERT_OFFSET(KPCR, CurrentThread, 0x514);
NT_ASSERT_OFFSET(KPCR, AlignedCachePolicy, 0x518);
NT_ASSERT_OFFSET(KPCR, Config, 0x520);
NT_ASSERT_OFFSET(KPCR, InterruptStack, 0x5c0);
NT_ASSERT_OFFSET(KPCR, PanicStack, 0x5c4);
NT_ASSERT_OFFSET(KPCR, InitialStack, 0x5cc);
NT_ASSERT_OFFSET(KPCR, StackLimit, 0x5d0);
NT_ASSERT_OFFSET(KPCR, SavedT7, 0x5d8);
NT_ASSERT_OFFSET(KPCR, SystemGp, 0x5f0);
NT_ASSERT_OFFSET(KPCR, QuantumEnd, 0x5f4);

/* HAL interrupt routines in InterruptRoutine[] are entered from KiInterruptException with the
 * trap frame in s8: HALFXS HalpClockInterrupt0 passes s8 to KeUpdateSystemTime [seen 0x80016124]
 * and tail-jumps to KeProfileInterrupt with a0 = s8 [seen 0x80016230-0x80016250]. Such routines
 * are written in assembly. */

#endif
