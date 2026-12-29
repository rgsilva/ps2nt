/* Quake sound on Windows NT 4.0 MIPS: WinQuake's channel mixer (src/snd_mix.c) called from the sound
   thread of apps/common/ntsnd. Integer only in that thread. 11025 Hz (the rate of the shareware
   sounds), 16-bit stereo. */
#include "quakedef.h"
#include <windows.h>
#include "../../common/ntsnd.h"

extern short *snd_out;
extern int snd_vol;
extern int num_sfx;

/* something to play: an audible channel, or a started sound that must run to its end */
static int busy(void)
{
	channel_t *ch = channels;
	int i;

	for (i = 0; i < total_channels; i++, ch++)
		if (ch->sfx && (ch->leftvol || ch->rightvol ||
				(i >= NUM_AMBIENTS && i < NUM_AMBIENTS + MAX_DYNAMIC_CHANNELS)))
			return 1;
	return 0;
}

static int mix(short *out, int frames)
{
	if (!busy())
		return 0;
	snd_out = out;
	S_PaintChannels(paintedtime + frames);
	return 1;
}

qboolean SNDDMA_Init(void)
{
	int i = COM_CheckParm("-sndlead"), lead = 0, speed = 11025;

	if (i && i + 1 < com_argc)
		lead = Q_atoi(com_argv[i + 1]);
	i = COM_CheckParm("-sndspeed");
	if (i && i + 1 < com_argc)
		speed = Q_atoi(com_argv[i + 1]);
	if (speed != 22050 && speed != 44100)
		speed = 11025;
	SND_InitScaletable();
	if (!ntsnd_open(speed, mix, lead)) {
		Con_Printf("no wave device: the game is silent\n");
		return false;
	}
	shm = &sn;
	shm->channels = 2;
	shm->samplebits = 16;
	shm->speed = speed;
	shm->soundalive = shm->gamealive = true;
	return true;
}

void SNDDMA_Shutdown(void)
{
	char b[512];

	ntsnd_stats(b, sizeof(b));
	Sys_Printf("%s", b);
	ntsnd_close();
}

int SNDDMA_GetDMAPos(void) { return 0; }
void SNDDMA_Lock(void) { ntsnd_lock(); }
void SNDDMA_Unlock(void) { ntsnd_unlock(); }
void SNDDMA_SetVolume(int vol) { snd_vol = vol < 0 ? 0 : vol > 256 ? 256 : vol; }
void SNDDMA_Started(void) { ntsnd_mark(); }
