/* WINMM wave output (user mode): own text, values and layouts as in the SDK header MMSYSTEM.H
   (checked by ntsdk/tools/soundcheck.py). Imports: ntsdk/lib/winmm.def. */
#ifndef _NTU_MMSYSTEM_H
#define _NTU_MMSYSTEM_H

#include <windows.h>
_NTU_BEGIN

typedef UINT MMRESULT;
typedef HANDLE HWAVEOUT;

#define MMSYSERR_NOERROR      0
#define MMSYSERR_BADDEVICEID  2
#define MMSYSERR_ALLOCATED    4
#define MMSYSERR_NODRIVER     6
#define MMSYSERR_NOMEM        7
#define WAVERR_BADFORMAT      32

#define WAVE_MAPPER     ((UINT)-1)
#define WAVE_FORMAT_PCM 1
#define CALLBACK_NULL   0

#define WHDR_DONE     0x01
#define WHDR_PREPARED 0x02
#define WHDR_INQUEUE  0x10

#define TIME_SAMPLES 2
#define TIME_BYTES   4

typedef struct {
	WORD wFormatTag, nChannels;
	DWORD nSamplesPerSec, nAvgBytesPerSec;
	WORD nBlockAlign, wBitsPerSample, cbSize;
} __attribute__((packed, aligned(2))) WAVEFORMATEX;

typedef struct wavehdr_tag {
	LPSTR lpData;
	DWORD dwBufferLength, dwBytesRecorded, dwUser, dwFlags, dwLoops;
	struct wavehdr_tag *lpNext;
	DWORD reserved;
} WAVEHDR;

typedef struct {
	UINT wType;
	union {
		DWORD ms, sample, cb, ticks;
		BYTE smpte[8];
	} u;
} MMTIME;

UINT waveOutGetNumDevs(void);
MMRESULT waveOutOpen(HWAVEOUT *, UINT, const WAVEFORMATEX *, DWORD callback, DWORD instance, DWORD flags);
MMRESULT waveOutClose(HWAVEOUT);
MMRESULT waveOutPrepareHeader(HWAVEOUT, WAVEHDR *, UINT);
MMRESULT waveOutUnprepareHeader(HWAVEOUT, WAVEHDR *, UINT);
MMRESULT waveOutWrite(HWAVEOUT, WAVEHDR *, UINT);
MMRESULT waveOutReset(HWAVEOUT);
MMRESULT waveOutPause(HWAVEOUT);
MMRESULT waveOutRestart(HWAVEOUT);
MMRESULT waveOutGetPosition(HWAVEOUT, MMTIME *, UINT);
MMRESULT waveOutSetVolume(HWAVEOUT, DWORD);
MMRESULT waveOutGetVolume(HWAVEOUT, DWORD *);

_NTU_END
#endif
