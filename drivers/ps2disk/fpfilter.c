/* FP filter of ps2disk (fpfilter.h). Per sector: two words give a key, 256 slots tell if the table
 * has it (the end for nearly every sector); then all changed words and both hashes must fit. */
#ifdef FP_HOST_TEST
#include "fphost.h"
#else
#include <ntdrv.h>
#endif
#include "fpfilter.h"
#include "fptable.h"

#define WORDS 128
#define NONE 0xffffffffu
#define UNALIGNED(p) ((ULONG)(__UINTPTR_TYPE__)(p) & 3)
typedef ULONG __attribute__((may_alias)) UWORD;

FP_STATS FpStats;
static ULONG Tmp[WORDS]; /* copy of a sector in an unaligned buffer (one request at a time) */

static inline ULONG Rotl(ULONG x, ULONG n)
{
	return x << n | x >> (32 - n);
}

/* both hashes of the sector with the stock words of e in their places */
static BOOLEAN HashFits(const UWORD *w, const FP_SECTOR *e)
{
	ULONG a = 0x811c9dc5u, b = 0x50533200u, i, v, c = e->First, end = c + e->Count;
	for (i = 0; i < WORDS; i++) {
		v = w[i];
		if (c < end && FpWordAt[c] == i)
			v = FpWord[c++][0];
		a = Rotl(a ^ v, 13) * 5 + 0xe6546b64u;
		b = Rotl(b + v, 7) * 0x9e3779b1u;
	}
	return a == e->H1 && b == e->H2;
}

/* the entry whose stock (side 0) or corrected (side 1) sector this is, or NONE */
static ULONG Match(const UWORD *w, ULONG i, ULONG key, ULONG side)
{
	for (; i < FP_NSECT && FpSector[i].Key == key; i++) {
		const FP_SECTOR *e = &FpSector[i];
		ULONG c;
		for (c = e->First; c < (ULONG)e->First + e->Count; c++)
			if (w[FpWordAt[c]] != FpWord[c][side])
				break;
		if (c == (ULONG)e->First + e->Count && HashFits(w, e))
			return i;
	}
	return NONE;
}

static VOID Put(UWORD *w, const FP_SECTOR *e, ULONG side)
{
	ULONG c;
	for (c = e->First; c < (ULONG)e->First + e->Count; c++)
		w[FpWordAt[c]] = FpWord[c][side];
}

static inline ULONG Key(const UWORD *w)
{
	return w[FP_PROBE_A] ^ w[FP_PROBE_B];
}

/* A sector is corrected only when sector 0 of its file (stock or corrected) was seen since the start:
   the loader reads it first, and another version of the file (service pack) with one equal sector
   then keeps all its bytes, its PE checksum included. */
static BOOLEAN ReadSector(UWORD *w, ULONG i, ULONG key)
{
	ULONG n = Match(w, i, key, 0);
	if (n == NONE) {
		n = Match(w, i, key, 1);
		if (n != NONE && (FpSector[n].Flags & FP_HEAD))
			FpStats.Files |= FpSector[n].Files;
		return FALSE;
	}
	if (FpSector[n].Flags & FP_HEAD)
		FpStats.Files |= FpSector[n].Files;
	if (!(FpStats.Files & FpSector[n].Files))
		return FALSE;
	Put(w, &FpSector[n], 1);
	FpStats.Corrected++;
	return TRUE;
}

VOID FpFilterRead(PUCHAR Buffer, ULONG Sectors)
{
	ULONG key, i;
	FpStats.Sectors += Sectors;
	if (UNALIGNED(Buffer)) {
		for (; Sectors; Sectors--, Buffer += 512) {
			memcpy(Tmp, Buffer, 512);
			key = Key(Tmp);
			i = FpSlot[key * FP_MUL >> 24];
			if (i != 0xff && FpSector[i].Key == key) {
				FpStats.Compared++;
				if (ReadSector(Tmp, i, key))
					memcpy(Buffer, Tmp, 512);
			}
		}
		return;
	}
	for (; Sectors; Sectors--, Buffer += 512) {
		key = Key((UWORD *)Buffer);
		i = FpSlot[key * FP_MUL >> 24];
		if (i != 0xff && FpSector[i].Key == key) {
			FpStats.Compared++;
			ReadSector((UWORD *)Buffer, i, key);
		}
	}
}

ULONG FpFilterFindWrite(const UCHAR *Buffer, ULONG Sectors)
{
	ULONG key, i, n;
	const UWORD *w;
	for (n = 0; n < Sectors; n++, Buffer += 512) {
		w = (const UWORD *)Buffer;
		if (UNALIGNED(Buffer)) {
			memcpy(Tmp, Buffer, 512);
			w = Tmp;
		}
		key = Key(w);
		i = FpSlot[key * FP_MUL >> 24];
		if (i == 0xff || FpSector[i].Key != key)
			continue;
		FpStats.Compared++;
		i = Match(w, i, key, 1);
		if (i != NONE) {
			FpStats.Files |= FpSector[i].Files;
			break;
		}
	}
	return n;
}

VOID FpFilterRestore(PUCHAR Sector)
{
	UWORD *w = (UWORD *)Sector;
	ULONG key = Key(w), i = FpSlot[key * FP_MUL >> 24];
	if (i == 0xff || (i = Match(w, i, key, 1)) == NONE)
		return;
	Put(w, &FpSector[i], 0);
	FpStats.Stored++;
}

ULONG FpFilterTable(VOID)
{
	return FP_NSECT;
}
