/* FP filter: hard-disk sectors of known Windows NT files with floating-point words that the R5900
 * runs with another result. The disk holds the stock sector, Windows NT sees the corrected one.
 * docs/clean-port.md section 6; table: tools/fpscan/mkfilter.py. */
#ifndef FPFILTER_H
#define FPFILTER_H

typedef struct _FP_SECTOR {
	ULONG Key, H1, H2; /* probe key and two hashes of the stock sector */
	ULONG Files;       /* bit per file the sector belongs to */
	UCHAR First, Count, Flags, Pad;
} FP_SECTOR;
#define FP_HEAD  1 /* sector 0 of the file */

typedef struct _FP_STATS {
	ULONG Sectors;   /* sectors looked at (reads and writes) */
	ULONG Compared;  /* sectors whose probe key is in the table */
	ULONG Corrected; /* reads: stock -> corrected */
	ULONG Stored;    /* writes: corrected -> stock */
	ULONG Files;     /* files whose sector 0 was seen */
} FP_STATS;
extern FP_STATS FpStats;

/* number of sectors in the table */
ULONG FpFilterTable(VOID);
/* after a read of Sectors * 512 bytes: corrects the known sectors in the buffer */
VOID FpFilterRead(PUCHAR Buffer, ULONG Sectors);
/* before a write: index of the first corrected sector, or Sectors when there is none */
ULONG FpFilterFindWrite(const UCHAR *Buffer, ULONG Sectors);
/* a corrected sector (from FpFilterFindWrite) -> the stock sector */
VOID FpFilterRestore(PUCHAR Sector);

#endif
