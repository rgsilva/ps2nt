/* private IOCTLs of ps2snd.sys on \Device\WaveOutN for the mixer driver ps2mix.dll */
#ifndef PS2MIX_H
#define PS2MIX_H

/* CTL_CODE(FILE_DEVICE_SOUND 0x1d, function, METHOD_BUFFERED, FILE_READ_ACCESS) */
#define IOCTL_PS2SND_GET_MIX 0x001d6000u /* out: PS2SND_MIX */
#define IOCTL_PS2SND_SET_MIX 0x001d6004u /* in: PS2SND_MIX (Count unused) */

typedef struct _PS2SND_MIX {
	ULONG Left, Right; /* 0..0xffff */
	ULONG Mute;
	ULONG Count;       /* number of changes so far */
} PS2SND_MIX;

#endif
