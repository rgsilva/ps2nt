/* ps2arc firmware services for the NT drivers: the SPB vendor vector (firmware/common/ps2nt.h).
 * The System Parameter Block stays at 0x80001000 (SystemBlock memory, kept by NT); each entry
 * is an o32 function that disables interrupts itself, callable at any IRQL. */
#ifndef PS2FW_H
#define PS2FW_H

#include <ntdrv.h>
typedef ULONG uint32_t;
typedef LONG int32_t;
typedef UCHAR uint8_t;
#define PS2NT_HAVE_TYPES
#include "../../firmware/common/ps2nt.h"

/* NULL when no ps2arc firmware with all VV_COUNT entries is there */
PULONG Ps2FwVendor(VOID);

/* the firmware has vendor vector entry i (entries from VV_COUNT on are newer) */
static inline BOOLEAN Ps2FwHas(ULONG i)
{
	return Ps2FwVendor() && *(PULONG)0x80001024u > i * 4;
}

static inline ULONG Ps2Fw0(ULONG i)
{
	return ((ULONG(*)(VOID))Ps2FwVendor()[i])();
}
static inline ULONG Ps2Fw1(ULONG i, ULONG a)
{
	return ((ULONG(*)(ULONG))Ps2FwVendor()[i])(a);
}
static inline ULONG Ps2Fw2(ULONG i, ULONG a, ULONG b)
{
	return ((ULONG(*)(ULONG, ULONG))Ps2FwVendor()[i])(a, b);
}
static inline ULONG Ps2Fw3(ULONG i, ULONG a, ULONG b, ULONG c)
{
	return ((ULONG(*)(ULONG, ULONG, ULONG))Ps2FwVendor()[i])(a, b, c);
}

/* "PREFIX: text" line on the EE SIO (PCSX2 log); %s %c %d %u %x %08x %p */
VOID Ps2Print(const char *fmt, ...);

#endif
