/* Interrupt sources: EE timer 0 clock, system interrupt enable/disable, vectors, level dispatch.
 * Vector numbers: INTC source s = 16 + s, DMAC channel c = 32 + c (firmware/common/ps2nt.h). */
#include "halp.h"

ULONG HalpClockTicks;
static ULONG HalpNextDump;
static struct ps2nt_shared *HalpSh;

INIT_CODE VOID HalpInitializeInterrupts(VOID)
{
	*(volatile ULONG *)EE_T0_MODE = 0;
	*(volatile ULONG *)EE_INTC_STAT = 1u << PS2NT_INTC_TIM0;
}

/* EE timer 0: BUSCLK/256 (576 kHz), compare 5760 = 10 ms, interrupt on compare, count reset */
INIT_CODE VOID HalpStartClock(VOID)
{
	*(volatile ULONG *)EE_T0_MODE = 0;
	*(volatile ULONG *)EE_T0_COUNT = 0;
	*(volatile ULONG *)EE_T0_COMP = HALP_CLOCK_COUNT;
	*(volatile ULONG *)EE_T0_MODE = TMODE_CLOCK;
	*(volatile ULONG *)EE_INTC_STAT = 1u << PS2NT_INTC_TIM0;
	HalpSh = HalpShared();
	HalpIntEnable(PS2NT_VEC_INTC + PS2NT_INTC_TIM0, CLOCK_LEVEL);
	HalpNextDump = 500;
}

#define T0BIT (1u << PS2NT_INTC_TIM0)
#define REG(a) (*(volatile ULONG *)(a))

/* PS2NT_STRESS_ACKGAP: waits until the timer passes its compare value (next 10 ms edge) */
static VOID HalpAckGap(VOID)
{
	ULONG c0 = REG(EE_T0_COUNT), t = HalpReadCount();
	while (REG(EE_T0_COUNT) >= c0 && HalpReadCount() - t < 4000000u)
		;
}

/* called by HalpClockInterrupt before KeUpdateSystemTime. The INTC bit is set by the rising
   edge of EQUF (cp0probe2 25e), so the INTC bit is cleared first and EQUF second: a compare
   between the two writes then leaves EQUF clear and the next compare makes a new edge. */
VOID HalpClockAck(VOID)
{
	ULONG st = HalpSh ? HalpSh->stress : 0;
	BOOLEAN gap = (st & PS2NT_STRESS_ACKGAP) && HalpClockTicks % 500 == 499;
	if (st & PS2NT_STRESS_ACKOLD) {
		REG(EE_T0_MODE) = TMODE_CLOCK;
		if (gap)
			HalpAckGap();
		REG(EE_INTC_STAT) = T0BIT;
	} else {
		REG(EE_INTC_STAT) = T0BIT;
		if (gap)
			HalpAckGap();
		REG(EE_T0_MODE) = TMODE_CLOCK; /* EQUF written 1: cleared */
		if ((REG(EE_T0_MODE) & TMODE_EQUF) && !(REG(EE_INTC_STAT) & T0BIT)) {
			REG(EE_T0_MODE) = TMODE_CLOCK; /* flag set without its edge: clear it again */
			if (HalpSh)
				HalpSh->clock_heals++;
		}
	}
	HalpEoi(PS2NT_VEC_INTC + PS2NT_INTC_TIM0);
	HalpClockTicks++;
	HalpUpdatePerformanceCounter();
	if (HalpClockTicks == HalpNextDump) {
		HalpNextDump += 500;
		HalpTraceDump("clock");
	}
}

/* sources of the current level (in service): their connected routines, then EOI */
VOID HalpDispatchLevel(PVOID TrapFrame)
{
	struct ps2nt_shared *sh = HalpShared();
	ULONG irql = PCR->CurrentIrql, s;
	for (s = 0; s < 15; s++)
		if ((sh->intc_inservice & (1u << s)) && sh->intc_level[s] == irql) {
			HalpCallIsr((PVOID)PCR->InterruptRoutine[PS2NT_VEC_INTC + s], TrapFrame);
			HalpEoi(PS2NT_VEC_INTC + s);
		}
	for (s = 0; s < 10; s++)
		if ((sh->dmac_inservice & (1u << s)) && sh->dmac_level[s] == irql) {
			HalpCallIsr((PVOID)PCR->InterruptRoutine[PS2NT_VEC_DMAC + s], TrapFrame);
			HalpEoi(PS2NT_VEC_DMAC + s);
		}
}

static BOOLEAN HalpDeviceVector(ULONG Vector)
{
	return (Vector >= PS2NT_VEC_INTC && Vector < PS2NT_VEC_INTC + 15 && Vector != PS2NT_VEC_INTC + PS2NT_INTC_TIM0) ||
	       (Vector >= PS2NT_VEC_DMAC && Vector < PS2NT_VEC_DMAC + 10);
}

BOOLEAN HalEnableSystemInterrupt(ULONG Vector, KIRQL Irql, KINTERRUPT_MODE InterruptMode)
{
	HT(HalEnableSystemInterrupt);
	(void)InterruptMode;
	HalpPrint("HAL: HalEnableSystemInterrupt(%u, %u)\n", Vector, (ULONG)Irql);
	if (!HalpDeviceVector(Vector) || Irql < 3 || Irql > 6)
		return FALSE;
	HalpIntEnable(Vector, Irql);
	return TRUE;
}

VOID HalDisableSystemInterrupt(ULONG Vector, KIRQL Irql)
{
	HT(HalDisableSystemInterrupt);
	(void)Irql;
	if (HalpDeviceVector(Vector))
		HalpIntEnable(Vector, 0);
}

/* No device has an interrupt yet: no vector, affinity 0 (IoConnectInterrupt then fails). */
ULONG HalGetInterruptVector(INTERFACE_TYPE InterfaceType, ULONG BusNumber, ULONG BusInterruptLevel,
			    ULONG BusInterruptVector, PKIRQL Irql, PKAFFINITY Affinity)
{
	HT(HalGetInterruptVector);
	HalpPrint("HAL: HalGetInterruptVector(bus %d, level %u, vector %u): none\n", (ULONG)InterfaceType,
		  BusInterruptLevel, BusInterruptVector);
	(void)BusNumber;
	*Irql = 0;
	*Affinity = 0;
	return 0;
}

/* Profiling: not implemented (EE timer 1 is free for it). */
ULONG HalSetProfileInterval(ULONG Interval)
{
	HT(HalSetProfileInterval);
	return Interval;
}

VOID HalStartProfileInterrupt(KPROFILE_SOURCE ProfileSource)
{
	HT(HalStartProfileInterrupt);
	(void)ProfileSource;
	HAL_STUB_PRINT(HalStartProfileInterrupt);
}

VOID HalStopProfileInterrupt(KPROFILE_SOURCE ProfileSource)
{
	HT(HalStopProfileInterrupt);
	(void)ProfileSource;
}

VOID HalRequestIpi(ULONG Mask)
{
	HT(HalRequestIpi);
	(void)Mask;
}
