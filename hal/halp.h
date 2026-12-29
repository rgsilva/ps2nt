/* halps2: internal definitions. */
#ifndef HALP_H
#define HALP_H

#include <nthal.h>
/* fixed-size types for the shared firmware header */
typedef ULONG uint32_t;
typedef UCHAR uint8_t;
typedef LONG int32_t;
#define PS2NT_HAVE_TYPES
#include "../firmware/common/ps2nt.h"

#define INIT_CODE __attribute__((section("INIT")))
#define PAGE_CODE __attribute__((section("PAGE")))

/* KSEG1 addresses of EE registers */
#define EE_T0_COUNT 0xb0000000u
#define EE_T0_MODE  0xb0000010u
#define EE_T0_COMP  0xb0000020u
#define EE_T1_MODE  0xb0000810u
#define EE_INTC_STAT 0xb000f000u
#define EE_INTC_MASK 0xb000f010u
#define EE_SIO_ISR  0xb000f130u
#define EE_SIO_TX   0xb000f180u

/* EE timer mode: CLKS 2 = BUSCLK/256, ZRET, CUE, CMPE, EQUF (write 1 clears) */
#define TMODE_CLOCK 0x5c2u
#define TMODE_EQUF  0x400u

/* clock: BUSCLK 147.456 MHz (ps2sdk timer.h kBUSCLK) / 256 = 576000 Hz; 10 ms = 5760 counts */
#define HALP_TIMER_HZ    576000u
#define HALP_CLOCK_COUNT 5760u
#define HALP_TIME_INCREMENT 100000u /* 100 ns units */
#define HALP_COUNT_HZ    294912000u /* CP0 Count, measured on the console */

#define CLOCK_LEVEL   7
#define PROFILE_LEVEL 8

/* SPB vendor vector (firmware services) */
#define SPB_VENDOR_LEN 0x80001024u
#define SPB_VENDOR     0x80001028u
#define SPB_FV         0x80001020u

/* ARC firmware vector indexes used here */
#define FV_HALT    3
#define FV_REBOOT  6
#define FV_GETTIME 20
#define FV_GETENV  30
#define FV_SETENV  31

/* cache.S */
ULONG HalpDisableInterrupts(VOID);           /* returns the old Status */
VOID HalpRestoreInterrupts(ULONG Status);
ULONG HalpReadCount(VOID);
ULONG HalpReadStatus(VOID);
VOID HalpSetStatusBits(ULONG Bits);
VOID HalpClockInterrupt(VOID);
VOID HalpProfileInterrupt(VOID);
VOID HalpLevelInterrupt(VOID);
VOID HalpCallIsr(PVOID Routine, PVOID TrapFrame);
VOID HalpCacheErrorRoutine(VOID);
VOID HalpDcacheHitRange(ULONG Va, ULONG Length);    /* hit writeback + invalidate */
VOID HalpIcacheHitRange(ULONG Va, ULONG Length);    /* hit invalidate */
VOID HalpDispatchLevel(PVOID TrapFrame);

/* fw.c */
extern PULONG HalpVendor;
BOOLEAN HalpFirmwareInit(VOID);
VOID HalpConWrite(const char *s, ULONG n);
VOID HalpSioWrite(const char *s, ULONG n);
VOID HalpPrint(const char *fmt, ...);
int HalpFormat(char *buf, ULONG size, const char *fmt, __builtin_va_list ap);
int HalpNtInstall(struct ps2nt_install *p);
struct ps2nt_shared *HalpShared(VOID);
VOID HalpIntEnable(ULONG Vector, ULONG Level);
VOID HalpEoi(ULONG Vector);
VOID HalpFbConsole(VOID);
VOID HalpHalt(const char *why) __attribute__((noreturn));
ULONG HalpArc(ULONG Index, ULONG a0, ULONG a1, ULONG a2, ULONG a3);

/* trace.c: one counter per export; first calls print the name */
enum {
#define X(n) T_##n,
#include "traceids.h"
#undef X
	T_COUNT
};
extern ULONG HalpCalls[T_COUNT];
VOID HalpTraceFirst(ULONG Id);
VOID HalpTraceDump(const char *why);
#define HT(n) do { if (HalpCalls[T_##n]++ == 0) HalpTraceFirst(T_##n); } while (0)
#define HTQ(n) (HalpCalls[T_##n]++) /* count only */

/* stub that prints its name and fails */
#define HAL_STUB_PRINT(n) HalpPrint("HAL: %s: not implemented\n", #n)

/* display.c */
VOID HalpInitializeDisplay(VOID);

/* intr.c */
VOID HalpInitializeInterrupts(VOID);
VOID HalpStartClock(VOID);
VOID HalpClockAck(VOID);
extern ULONG HalpClockTicks;

/* selftest.c */
VOID HalpSelfTest(VOID);

/* time.c */
VOID HalpUpdatePerformanceCounter(VOID);

#endif
