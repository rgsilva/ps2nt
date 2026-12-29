/* Time: performance counter (CP0 Count, 294.912 MHz), stall, clock increment, real-time clock
 * (firmware GetTime: a fixed date plus the time since the firmware started). */
#include "halp.h"

static ULONG HalpPerfHigh, HalpPerfLast;

/* with interrupts off; the clock interrupt calls it every 10 ms (Count wraps in 14.5 s) */
VOID HalpUpdatePerformanceCounter(VOID)
{
	ULONG c = HalpReadCount();
	if (c < HalpPerfLast)
		HalpPerfHigh++;
	HalpPerfLast = c;
}

LARGE_INTEGER KeQueryPerformanceCounter(PLARGE_INTEGER Frequency)
{
	LARGE_INTEGER r;
	ULONG s;
	HTQ(KeQueryPerformanceCounter);
	s = HalpDisableInterrupts();
	HalpUpdatePerformanceCounter();
	r.u.LowPart = HalpPerfLast;
	r.u.HighPart = (LONG)HalpPerfHigh;
	HalpRestoreInterrupts(s);
	if (Frequency) {
		Frequency->u.LowPart = HALP_COUNT_HZ;
		Frequency->u.HighPart = 0;
	}
	return r;
}

/* Count runs at 294.912 MHz: 294912 cycles per ms, 295 per us (rounded up) */
VOID KeStallExecutionProcessor(ULONG MicroSeconds)
{
	ULONG start, chunk;
	HTQ(KeStallExecutionProcessor);
	while (MicroSeconds) {
		chunk = MicroSeconds > 1000 ? 1000 : MicroSeconds;
		MicroSeconds -= chunk;
		start = HalpReadCount();
		while (HalpReadCount() - start < chunk * 295u)
			;
	}
}

VOID HalCalibratePerformanceCounter(volatile PLONG Number)
{
	ULONG s;
	HT(HalCalibratePerformanceCounter);
	s = HalpDisableInterrupts();
	*Number = *Number - 1;
	HalpRestoreInterrupts(s);
}

ULONG HalSetTimeIncrement(ULONG DesiredIncrement)
{
	HT(HalSetTimeIncrement);
	(void)DesiredIncrement;
	return HALP_TIME_INCREMENT;
}

BOOLEAN HalQueryRealTimeClock(PTIME_FIELDS TimeFields)
{
	const TIME_FIELDS *t;
	ULONG s;
	HT(HalQueryRealTimeClock);
	s = HalpDisableInterrupts();
	t = (const TIME_FIELDS *)HalpArc(FV_GETTIME, 0, 0, 0, 0);
	if (t)
		*TimeFields = *t;
	HalpRestoreInterrupts(s);
	return t != NULL;
}

BOOLEAN HalSetRealTimeClock(PTIME_FIELDS TimeFields)
{
	HT(HalSetRealTimeClock);
	HalpPrint("HAL: HalSetRealTimeClock(%u-%u-%u %u:%u:%u): ignored\n", (ULONG)TimeFields->Year,
		  (ULONG)TimeFields->Month, (ULONG)TimeFields->Day, (ULONG)TimeFields->Hour, (ULONG)TimeFields->Minute,
		  (ULONG)TimeFields->Second);
	return FALSE;
}
