/* NT 4.0 sound kernel driver interface: the wave IOCTLs that the user-mode drivers (mmdrv.dll)
 * send to \Device\WaveOutN, their data structures, the multimedia capability structure, the
 * head of FILE_OBJECT and the cancel spin lock. Our own text; values, sizes and offsets checked
 * against the DDK headers (NTDDWAVE.H, NTDDSND.H, NTDDK.H) and the SDK MMSYSTEM.H by
 * ntsdk/tools/soundcheck.py. */
#ifndef NTSDK_SOUND_H
#define NTSDK_SOUND_H

#include <ntdrv.h>

#ifndef STATUS_DEVICE_BUSY
#define STATUS_DEVICE_BUSY     ((NTSTATUS)0x80000011L)
#endif
#ifndef STATUS_ACCESS_DENIED
#define STATUS_ACCESS_DENIED   ((NTSTATUS)0xC0000022L)
#endif
#ifndef STATUS_CANCELLED
#define STATUS_CANCELLED       ((NTSTATUS)0xC0000120L)
#endif

#define FILE_DEVICE_SOUND 0x0000001d
#define FILE_READ_ACCESS  0x0001
#define FILE_WRITE_ACCESS 0x0002
#ifndef METHOD_IN_DIRECT
#define METHOD_IN_DIRECT  1
#define METHOD_OUT_DIRECT 2
#endif

/* head of FILE_OBJECT (the I/O manager's; never allocated by a driver) */
typedef struct _FILE_OBJECT {
	CSHORT Type;
	CSHORT Size;
	PDEVICE_OBJECT DeviceObject;
	PVOID Vpb;
	PVOID FsContext;
	PVOID FsContext2;
	PVOID SectionObjectPointer;
	PVOID PrivateCacheMap;
	NTSTATUS FinalStatus;
	struct _FILE_OBJECT *RelatedFileObject;
	BOOLEAN LockOperation;
	BOOLEAN DeletePending;
	BOOLEAN ReadAccess;
	BOOLEAN WriteAccess;
	BOOLEAN DeleteAccess;
	BOOLEAN SharedRead;
	BOOLEAN SharedWrite;
	BOOLEAN SharedDelete;
	ULONG Flags;
} FILE_OBJECT;

/* IRP_MJ_CREATE: Parameters.Others.Argument1 = PIO_SECURITY_CONTEXT. The I/O manager does not set
   FILE_OBJECT.WriteAccess for device opens (IoCheckShareAccess would): the granted rights are in
   DesiredAccess (generic rights already mapped). */
typedef struct _IO_SECURITY_CONTEXT {
	PVOID SecurityQos;
	PVOID AccessState;
	ACCESS_MASK DesiredAccess;
	ULONG FullCreateOptions;
} IO_SECURITY_CONTEXT, *PIO_SECURITY_CONTEXT;
#define FILE_WRITE_DATA 0x0002

#define SL_PENDING_RETURNED 0x01
static inline VOID IoMarkIrpPending(PIRP Irp)
{
	IoGetCurrentIrpStackLocation(Irp)->Control |= SL_PENDING_RETURNED;
}

VOID IoAcquireCancelSpinLock(PKIRQL Irql);
VOID IoReleaseCancelSpinLock(KIRQL Irql);

static inline VOID InitializeListHead(PLIST_ENTRY h)
{
	h->Flink = h->Blink = h;
}

static inline BOOLEAN IsListEmpty(const LIST_ENTRY *h)
{
	return h->Flink == h;
}

static inline VOID RemoveEntryList(PLIST_ENTRY e)
{
	PLIST_ENTRY f = e->Flink, b = e->Blink;
	b->Flink = f;
	f->Blink = b;
}

static inline VOID InsertTailList(PLIST_ENTRY h, PLIST_ENTRY e)
{
	PLIST_ENTRY b = h->Blink;
	e->Flink = h;
	e->Blink = b;
	b->Flink = e;
	h->Blink = e;
}

/* ntddsnd.h / ntddwave.h */
#define IOCTL_SOUND_BASE FILE_DEVICE_SOUND
#define IOCTL_WAVE_BASE  0x0000
#define WAVE_CTL(n, m, a) CTL_CODE(IOCTL_SOUND_BASE, IOCTL_WAVE_BASE + (n), m, a)
#define IOCTL_WAVE_QUERY_FORMAT       WAVE_CTL(0x01, METHOD_BUFFERED, FILE_READ_ACCESS)
#define IOCTL_WAVE_SET_FORMAT         WAVE_CTL(0x02, METHOD_BUFFERED, FILE_WRITE_ACCESS)
#define IOCTL_WAVE_GET_CAPABILITIES   WAVE_CTL(0x03, METHOD_BUFFERED, FILE_READ_ACCESS)
#define IOCTL_WAVE_SET_STATE          WAVE_CTL(0x04, METHOD_BUFFERED, FILE_WRITE_ACCESS)
#define IOCTL_WAVE_GET_STATE          WAVE_CTL(0x05, METHOD_BUFFERED, FILE_WRITE_ACCESS)
#define IOCTL_WAVE_GET_POSITION       WAVE_CTL(0x06, METHOD_BUFFERED, FILE_WRITE_ACCESS)
#define IOCTL_WAVE_SET_VOLUME         WAVE_CTL(0x07, METHOD_BUFFERED, FILE_READ_ACCESS)
#define IOCTL_WAVE_GET_VOLUME         WAVE_CTL(0x08, METHOD_BUFFERED, FILE_READ_ACCESS)
#define IOCTL_WAVE_SET_PITCH          WAVE_CTL(0x09, METHOD_BUFFERED, FILE_WRITE_ACCESS)
#define IOCTL_WAVE_GET_PITCH          WAVE_CTL(0x0A, METHOD_BUFFERED, FILE_WRITE_ACCESS)
#define IOCTL_WAVE_SET_PLAYBACK_RATE  WAVE_CTL(0x0B, METHOD_BUFFERED, FILE_WRITE_ACCESS)
#define IOCTL_WAVE_GET_PLAYBACK_RATE  WAVE_CTL(0x0C, METHOD_BUFFERED, FILE_WRITE_ACCESS)
#define IOCTL_WAVE_PLAY               WAVE_CTL(0x0D, METHOD_IN_DIRECT, FILE_WRITE_ACCESS)
#define IOCTL_WAVE_RECORD             WAVE_CTL(0x0E, METHOD_OUT_DIRECT, FILE_WRITE_ACCESS)
#define IOCTL_WAVE_BREAK_LOOP         WAVE_CTL(0x0F, METHOD_BUFFERED, FILE_WRITE_ACCESS)
#define IOCTL_WAVE_SET_LOW_PRIORITY   WAVE_CTL(0x10, METHOD_BUFFERED, FILE_WRITE_ACCESS)

#define WAVE_DD_STOP      0x0001
#define WAVE_DD_PLAY      0x0002
#define WAVE_DD_RECORD    0x0003
#define WAVE_DD_RESET     0x0004
#define WAVE_DD_IDLE      0x0000
#define WAVE_DD_STOPPED   0x0001
#define WAVE_DD_PLAYING   0x0002
#define WAVE_DD_RECORDING 0x0003

typedef struct _WAVE_DD_POSITION {
	ULONG SampleCount;
	ULONG ByteCount;
} WAVE_DD_POSITION, *PWAVE_DD_POSITION;

typedef struct _WAVE_DD_VOLUME {
	ULONG Left;
	ULONG Right;
} WAVE_DD_VOLUME, *PWAVE_DD_VOLUME;

/* mmsystem.h */
#define MAXPNAMELEN 32
#define WAVE_FORMAT_PCM 1
#define WAVE_FORMAT_1M08 0x00000001
#define WAVE_FORMAT_1S08 0x00000002
#define WAVE_FORMAT_1M16 0x00000004
#define WAVE_FORMAT_1S16 0x00000008
#define WAVE_FORMAT_2M08 0x00000010
#define WAVE_FORMAT_2S08 0x00000020
#define WAVE_FORMAT_2M16 0x00000040
#define WAVE_FORMAT_2S16 0x00000080
#define WAVE_FORMAT_4M08 0x00000100
#define WAVE_FORMAT_4S08 0x00000200
#define WAVE_FORMAT_4M16 0x00000400
#define WAVE_FORMAT_4S16 0x00000800
#define WAVECAPS_PITCH        0x0001
#define WAVECAPS_PLAYBACKRATE 0x0002
#define WAVECAPS_VOLUME       0x0004
#define WAVECAPS_LRVOLUME     0x0008
#define WAVECAPS_SYNC         0x0010
#define MM_UNMAPPED     0xffff
#define MM_PID_UNMAPPED 0xffff

typedef struct _WAVEOUTCAPSW {
	USHORT wMid;
	USHORT wPid;
	UINT vDriverVersion;
	WCHAR szPname[MAXPNAMELEN];
	ULONG dwFormats;
	USHORT wChannels;
	USHORT wReserved1;
	ULONG dwSupport;
} WAVEOUTCAPSW, *PWAVEOUTCAPSW;

typedef struct _WAVEFORMATEX {
	USHORT wFormatTag;
	USHORT nChannels;
	ULONG nSamplesPerSec;
	ULONG nAvgBytesPerSec;
	USHORT nBlockAlign;
	USHORT wBitsPerSample;
	USHORT cbSize;
} __attribute__((packed, aligned(2))) WAVEFORMATEX, *PWAVEFORMATEX;
#define PCMWAVEFORMAT_SIZE 16 /* WAVEFORMATEX without cbSize */

#endif
