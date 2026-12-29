/* HalInitializeProcessor, HalInitSystem: vector install through the firmware, Status.EIE,
 * IRQL tables, interrupt routines, clock, display, bug check callback. */
#include "halp.h"

/* kernel builds (tools/ntpatch/kcatalog.py); table made by tools/ntpatch/mkhaltab.py */
typedef struct {
	ULONG Rva, Old, New;
	UCHAR Group;
} HALP_KWORD;
typedef struct {
	ULONG TimeDateStamp, SizeOfImage, CheckSum;
	const char *Name;
	ULONG KgeRva, KgeSize, CauseOff; /* KiGeneralException, its mfc0 t7,Cause */
	ULONG ExitRva[3];                /* teq 0x3cc in KiAlternateExit, KiSystemServiceExit, KiInterruptExit */
	ULONG Count;
	const HALP_KWORD *Words;         /* groups A-E */
} HALP_KBUILD;
#include "kbuilds.h"

ULONG HalpKernelBase;
static UCHAR HalpBugCheckRecord[32] __attribute__((aligned(8)));
static UCHAR HalpBugCheckBuffer[16];

NTIMPORT_DATA(PVOID, KeBugCheckEx);

/* image base of ntoskrnl: page-aligned MZ/PE header below one of its exports */
static ULONG HalpFindKernel(VOID)
{
	ULONG a = ((ULONG)__imp_KeBugCheckEx) & ~0xfffu, n;
	for (n = 0; n < 1024 && a >= 0x80000000u; n++, a -= 0x1000u) {
		ULONG lfa;
		if (*(volatile USHORT *)a != 0x5a4d)
			continue;
		lfa = *(volatile ULONG *)(a + 0x3c);
		if (lfa < 0x1000u && *(volatile ULONG *)(a + lfa) == 0x00004550u &&
		    *(volatile USHORT *)(a + lfa + 4) == 0x166)
			return a;
	}
	return 0;
}

static VOID HalpKernelStop(const char *fmt, ...) __attribute__((noreturn));
static VOID HalpKernelStop(const char *fmt, ...)
{
	static char buf[192];
	__builtin_va_list ap;
	int n;
	__builtin_va_start(ap, fmt);
	n = HalpFormat(buf, sizeof(buf), fmt, ap);
	__builtin_va_end(ap);
	if (n > (int)sizeof(buf) - 1)
		n = sizeof(buf) - 1;
	HalpSioWrite(buf, (ULONG)n);
	HalpSioWrite("\n", 1);
	HalpHalt(buf);
}

/* SizeOfImage of the file: the loader cuts the header field to the loaded sections (seen:
   0x123000 for 0x135380), so it is taken from the section table */
static ULONG HalpImageSize(ULONG base, ULONG lfa)
{
	ULONG n = *(volatile USHORT *)(base + lfa + 6), sh = base + lfa + 24 + *(volatile USHORT *)(base + lfa + 20);
	ULONG al = *(volatile ULONG *)(base + lfa + 24 + 32), end = 0, i, e;
	for (i = 0; i < n && i < 32; i++, sh += 40) {
		e = *(volatile ULONG *)(sh + 12) + *(volatile ULONG *)(sh + 8);
		if (e > end)
			end = e;
	}
	return al ? (end + al - 1) & ~(al - 1) : end;
}

/* selects the build by TimeDateStamp + SizeOfImage, checks every A-E word and puts the new word in
   place in memory (group B: left, it ran already) */
static const HALP_KBUILD *HalpCheckKernel(ULONG base)
{
	ULONG lfa = *(volatile ULONG *)(base + 0x3c), ts, soi, i, done = 0, set = 0, left = 0;
	const HALP_KBUILD *kb = 0;
	ts = *(volatile ULONG *)(base + lfa + 8);
	soi = HalpImageSize(base, lfa);
	for (i = 0; i < ARRAYSIZE(HalpKBuilds); i++)
		if (HalpKBuilds[i].TimeDateStamp == ts && HalpKBuilds[i].SizeOfImage == soi)
			kb = &HalpKBuilds[i];
	if (!kb)
		HalpKernelStop("HAL: unknown kernel build (TimeDateStamp %08x, SizeOfImage %08x); known builds: tools/ntpatch",
			       ts, soi);
	for (i = 0; i < kb->Count; i++) {
		const HALP_KWORD *w = &kb->Words[i];
		volatile ULONG *a = (volatile ULONG *)(base + w->Rva);
		ULONG v = *a;
		if (v == w->New) {
			done++;
		} else if (v == w->Old) {
			if (w->Group == 'B') {
				left++;
			} else {
				*a = w->New;
				set++;
			}
		} else {
			HalpKernelStop("HAL: kernel %s: group %c word at %08x is %08x, expected %08x", kb->Name,
				       (ULONG)w->Group, (ULONG)a, v, w->Old);
		}
	}
	if (set) {
		HalSweepDcache();
		HalSweepIcache();
	}
	HalpPrint("HAL: kernel %s, TimeDateStamp %08x, base %08x: %u words patched in memory, %u already patched, "
		  "%u group B words left stock\n", kb->Name, ts, base, set, done, left);
	return kb;
}

/* Boot drivers of the stock TXTSETUP.SIF for PC hardware: atdisk writes to its ports even when
   HalTranslateBusAddress fails; pcmcia finds nothing by itself. Their entry point becomes
   HalpNoDevice and the kernel marks them as failed, so setupdd gives neither a boot start in the
   installed system. */
static NTSTATUS HalpNoDevice(PVOID DriverObject, PVOID RegistryPath)
{
	(void)DriverObject, (void)RegistryPath;
	return 0xc000000e; /* STATUS_NO_SUCH_DEVICE */
}

typedef struct {
	LIST_ENTRY Link;
	ULONG Pad08[5];
	PVOID EntryPoint;       /* 0x1c */
	ULONG SizeOfImage;
	UNICODE_STRING FullDllName, BaseDllName; /* 0x24, 0x2c */
} HALP_LDR_ENTRY;
typedef struct {
	LIST_ENTRY Link;
	UNICODE_STRING FilePath, RegistryPath;
	HALP_LDR_ENTRY *Ldr;    /* 0x18 */
} HALP_BOOT_DRIVER;

static BOOLEAN HalpNameIs(const UNICODE_STRING *u, const char *s)
{
	ULONG i, n = u->Length / 2;
	for (i = 0; i < n && s[i]; i++) {
		USHORT c = u->Buffer[i];
		if ((c >= 'A' && c <= 'Z' ? c + 32 : c) != (UCHAR)s[i])
			return FALSE;
	}
	return i == n && !s[i];
}

INIT_CODE static VOID HalpStopPcDrivers(PLOADER_PARAMETER_BLOCK LoaderBlock)
{
	static const char *const names[] = {"atdisk.sys", "pcmcia.sys"};
	PLIST_ENTRY e, head = &LoaderBlock->BootDriverListHead;
	ULONG i;
	for (e = head->Flink; e != head; e = e->Flink) {
		HALP_LDR_ENTRY *l = ((HALP_BOOT_DRIVER *)e)->Ldr;
		for (i = 0; i < ARRAYSIZE(names); i++)
			if (HalpNameIs(&l->BaseDllName, names[i])) {
				l->EntryPoint = (PVOID)HalpNoDevice;
				HalpPrint("HAL: boot driver %s: PC hardware only, not started\n", names[i]);
			}
	}
}

static VOID HalpBugCheckCallback(PVOID Buffer, ULONG Length)
{
	(void)Buffer, (void)Length;
	HalpTraceDump("bug check");
	HalpPrint("HAL: STOP: bug check\n");
}

INIT_CODE VOID HalInitializeProcessor(ULONG Number)
{
	struct ps2nt_install in;
	const HALP_KBUILD *kb;
	ULONG i, base;
	int r;
	HT(HalInitializeProcessor);
	if (Number != 0 || !HalpFirmwareInit())
		HalpHalt("HAL: no ps2arc firmware services");
	base = HalpFindKernel();
	if (!base)
		HalpHalt("HAL: kernel image not found");
	kb = HalpCheckKernel(base);
	HalpKernelBase = base;
	in.magic = PS2NT_MAGIC;
	in.genexc = base + kb->KgeRva;
	in.size = kb->KgeSize;
	in.flags = PS2NT_INSTF_LAYOUT;
	in.cause_off = kb->CauseOff;
	for (i = 0; i < 3; i++)
		in.exits[i] = base + kb->ExitRva[i];
	r = HalpNtInstall(&in);
	if (r) {
		HalpPrint("HAL: vector install failed (%d)\n", r);
		HalpHalt("HAL: vector install failed");
	}
	HalpSetStatusBits(0x10000u); /* EIE: kept by all later kernel Status writes */
	HalpPrint("HAL: halps2 processor %u: kernel %08x, vectors installed, Status %08x\n", Number, base,
		  HalpReadStatus());
}

/* IRQL tables (docs: hal/README.md "Interrupts").
   IrqlMask: pending Cause nibble -> IRQL, IPn -> n + 1 (as HALFXS).
   IrqlTable: IRQL -> Status IM byte; only IM2 (INTC), IM3 (DMAC), IM7 (carrier) exist. */
static const UCHAR HalpIrqlMask[32] = {
	4, 5, 6, 6, 7, 7, 7, 7, 8, 8, 8, 8, 8, 8, 8, 8,
	0, 1, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 4, 4, 4, 4,
};
static const UCHAR HalpIrqlTable[9] = {
	0x8c, 0x8c, 0x8c, 0x8c, 0x8c, 0x8c, 0x84, 0x84, 0x00,
};

INIT_CODE static VOID HalpInitializeTables(VOID)
{
	volatile UCHAR *m = (volatile UCHAR *)(KIPCR + 0x4e0), *t = (volatile UCHAR *)(KIPCR + 0x500);
	ULONG i;
	for (i = 0; i < 32; i++)
		m[i] = HalpIrqlMask[i];
	for (i = 0; i < 9; i++)
		t[i] = HalpIrqlTable[i];
	for (i = 3; i <= 8; i++)
		PCR->InterruptRoutine[i] = HalpLevelInterrupt;
	PCR->InterruptRoutine[CLOCK_LEVEL] = HalpClockInterrupt;
	PCR->ReservedVectors |= 0x1f8u; /* CPU-level vectors 3..8 belong to the HAL */
}

static BOOLEAN HalpBusError(PVOID ExceptionRecord, PVOID ExceptionFrame, PVOID TrapFrame)
{
	HalpPrint("HAL: bus error (exception record %p, trap frame %p)\n", (ULONG)ExceptionRecord, (ULONG)TrapFrame);
	(void)ExceptionFrame;
	return FALSE;
}

INIT_CODE BOOLEAN HalInitSystem(ULONG Phase, PLOADER_PARAMETER_BLOCK LoaderBlock)
{
	HT(HalInitSystem);
	(void)LoaderBlock;
	if (Phase == 0) {
		USHORT major = *(volatile USHORT *)((ULONG)PCR->Prcb + 2);
		PCR->DataBusError = HalpBusError;
		PCR->InstructionBusError = HalpBusError;
		if (major != 1)
			KeBugCheck(MISMATCHED_HAL);
		PCR->StallScaleFactor = HALP_COUNT_HZ / 1000000u + 1;
		KeSetTimeIncrement(HALP_TIME_INCREMENT, HALP_TIME_INCREMENT);
		KeSetCacheErrorRoutine((PVOID)HalpCacheErrorRoutine);
		HalpInitializeDisplay();
		KeRegisterBugCheckCallback((PKBUGCHECK_CALLBACK_RECORD)HalpBugCheckRecord,
					   HalpBugCheckCallback, HalpBugCheckBuffer, sizeof(HalpBugCheckBuffer),
					   (PUCHAR)"halps2");
		HalpInitializeTables();
		HalpInitializeInterrupts();
		HalpStartClock();
		HalpPrint("HAL: phase 0 done: Status %08x, IRQL %u, memory %08x\n", HalpReadStatus(),
			  (ULONG)PCR->CurrentIrql, (ULONG)LoaderBlock);
		return TRUE;
	}
	HalpPrint("HAL: phase 1 (clock ticks %u)\n", HalpClockTicks);
	HalpStopPcDrivers(LoaderBlock);
#ifdef HALPS2_SELFTEST
	HalpSelfTest();
#endif
	HalpTraceDump("phase 1");
	return TRUE;
}
