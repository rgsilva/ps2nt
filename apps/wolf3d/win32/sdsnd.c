/* Wolfenstein 3D sound manager (interface src/id_sd.h) on Windows NT 4.0 MIPS, on apps/common/ntsnd;
   replaces src/id_sd.c (SDL_mixer + an OPL emulator). Rules (channels, priorities, positions) as there.
   - Digitized sounds: 8-bit, 7042 Hz in VSWAP.WL1, mixed straight from there: 22050 Hz, linear
     interpolation, 8 channels, left/right volume.
   - The other sounds: the game's PC speaker data as a square wave ("PC Speaker" in the sound menu).
   - AdLib sounds and music: not played (no OPL emulator). */
#include "wl_def.h"
#include <SDL_mixer.h>
#include "../../common/ntsnd.h"

#define RATE 22050
#define DIGI_RATE 7042
#define DIGI_GAIN 70         /* percent: the samples are at full scale, some play together */
#define PC_RATE 140          /* PC speaker values per second */
#define PC_LEVEL 0x1000      /* square wave amplitude */

globalsoundpos channelSoundPos[MIX_CHANNELS];
boolean AdLibPresent, SoundBlasterPresent, SBProPresent, SoundPositioned;
byte SoundMode, MusicMode, DigiMode;
int DigiMap[LASTSOUND];
int DigiChannel[STARTMUSIC - STARTDIGISOUNDS];
word NumDigi;
digiinfo *DigiList;

int nt_sndlead, nt_nosound;
static boolean started, nextsoundpos;
static int left_pos, right_pos, sound_number;
static word sound_prio;
static byte **sound_table;

/* ---- mixer (sound thread) ---- */
static struct {
	const byte *volatile data;
	int len, pos, frac;
	volatile int left, right;   /* 0-255 */
	unsigned order;
} ch[MIX_CHANNELS];
static unsigned order;

static struct {
	const byte *volatile data;
	int len, next;              /* next: 16.16 output frames until the next value */
	unsigned phase, step;       /* step 0: silence */
	int last;
} pc;

static void mix_digi(int k, int *o, int n)
{
	const byte *d = ch[k].data;
	int l = ch[k].left, r = ch[k].right, pos = ch[k].pos, frac = ch[k].frac, last = ch[k].len - 1;

	for (; n > 0 && pos < last; n--, o += 2) {
		int a = d[pos], s = ((a - 128) << 8) + (d[pos + 1] - a) * (frac >> 8);

		o[0] += (s * l) >> 8;
		o[1] += (s * r) >> 8;
		frac += (DIGI_RATE << 16) / RATE;
		pos += frac >> 16;
		frac &= 0xffff;
	}
	ch[k].pos = pos;
	ch[k].frac = frac;
	if (pos >= last) {
		ch[k].data = NULL;
		channelSoundPos[k].valid = 0;
	}
}

static void mix_pc(int *o, int n)
{
	for (; n > 0; n--, o += 2) {
		int v;

		if (pc.next < 0x10000) {
			if (!pc.len) {
				pc.data = NULL;
				return;
			}
			v = *pc.data;
			pc.data++;
			pc.len--;
			pc.next += (RATE << 16) / PC_RATE;
			if (v != pc.last) {  /* the PC timer counts 1193180 Hz down from v * 60 */
				pc.last = v;
				pc.step = v ? (unsigned)((1193180ull << 32) / (unsigned)(v * 60 * RATE)) : 0;
				pc.phase = 0;
			}
		}
		pc.next -= 0x10000;
		if (!pc.step)
			continue;
		v = pc.phase & 0x80000000u ? -PC_LEVEL : PC_LEVEL;
		o[0] += v;
		o[1] += v;
		pc.phase += pc.step;
	}
}

static int mix(short *out, int frames)
{
	static int acc[NTSND_MAXFRAMES * 2];
	int i, any = pc.data != NULL;

	for (i = 0; i < MIX_CHANNELS; i++)
		any |= ch[i].data != NULL;
	if (!any)
		return 0;
	memset(acc, 0, frames * 2 * sizeof(int));
	for (i = 0; i < MIX_CHANNELS; i++)
		if (ch[i].data)
			mix_digi(i, acc, frames);
	if (pc.data)
		mix_pc(acc, frames);
	for (i = 0; i < frames * 2; i++) {
		int v = acc[i];

		out[i] = (short)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
	}
	return 1;
}

/* ---- game thread ---- */
void Delay(int32_t wolfticks)
{
	if (wolfticks > 0)
		SDL_Delay((wolfticks * 100) / 7);
}

/* start page and length of each digitized sound, from the last page of VSWAP */
static void setup_digi(void)
{
	word *info = (word *)(void *)PM_GetPage(ChunksInFile - 1);
	int i, page;

	NumDigi = (word)(PM_GetPageSize(ChunksInFile - 1) / 4);
	DigiList = SafeMalloc(NumDigi * sizeof(*DigiList));
	for (i = 0; i < NumDigi; i++) {
		int last, size = 0;

		DigiList[i].startpage = info[i * 2];
		if ((int)DigiList[i].startpage >= ChunksInFile - 1) {
			NumDigi = i;
			break;
		}
		last = i < NumDigi - 1 ? info[i * 2 + 2] : 0;
		if (last == 0 || last + PMSoundStart > ChunksInFile - 1)
			last = ChunksInFile - 1;
		else
			last += PMSoundStart;
		for (page = PMSoundStart + DigiList[i].startpage; page < last; page++)
			size += PM_GetPageSize(page);
		if (last == ChunksInFile - 1 && PMSoundInfoPagePadded)
			size--;
		/* the page sizes include padding: the lower 16 bits come from the info page */
		if ((size & 0xffff0000) != 0 && (size & 0xffff) < info[i * 2 + 1])
			size -= 0x10000;
		DigiList[i].length = (size & 0xffff0000) | info[i * 2 + 1];
	}
	for (i = 0; i < LASTSOUND; i++)
		DigiMap[i] = -1;
	for (i = 0; i < STARTMUSIC - STARTDIGISOUNDS; i++)
		DigiChannel[i] = -1;
}

void SD_Startup(void)
{
	if (started)
		return;
	SoundBlasterPresent = !nt_nosound && ntsnd_open(RATE, mix, nt_sndlead);
	SoundMode = sdm_Off;
	sound_table = &audiosegs[STARTADLIBSOUNDS];
	MusicMode = smm_Off;
	DigiMode = sds_Off;
	setup_digi();
	started = true;
}

void SD_Shutdown(void)
{
	if (!started)
		return;
	SD_StopSound();
	ntsnd_close();
	free(DigiList);
	DigiList = NULL;
	started = false;
}

static void stop_digi(int k)
{
	ch[k].data = NULL;
	channelSoundPos[k].valid = 0;
}

/* channels 0 and 1 are for the weapons of the player and the bosses */
int SD_GetChannelForDigi(int which)
{
	int k, best = 2;

	if (DigiChannel[which] != -1)
		return DigiChannel[which];
	for (k = 2; k < MIX_CHANNELS; k++) {
		if (!ch[k].data)
			return k;
		if (ch[k].order < ch[best].order)
			best = k;
	}
	return best;
}

void SD_SetPosition(int channel, int leftpos, int rightpos)
{
	if (leftpos < 0 || leftpos > 15 || rightpos < 0 || rightpos > 15 || (leftpos == 15 && rightpos == 15))
		Quit("SD_SetPosition: Illegal position");
	if (DigiMode != sds_SoundBlaster)
		return;
	ch[channel].left = (((15 - leftpos) << 4) + 15) * DIGI_GAIN / 100;
	ch[channel].right = (((15 - rightpos) << 4) + 15) * DIGI_GAIN / 100;
}

void SD_PrepareSound(int which)
{
	if (PM_GetSoundPage(DigiList[which].startpage) + DigiList[which].length > PM_GetPageEnd())
		Quit("SD_PrepareSound(%i): Sound reaches out of page file!\n", which);
}

int SD_PlayDigitized(word which, int leftpos, int rightpos)
{
	int k;

	if (!DigiMode)
		return 0;
	if (which >= NumDigi)
		Quit("SD_PlayDigitized: bad sound number %i", which);
	k = SD_GetChannelForDigi(which);
	SD_SetPosition(k, leftpos, rightpos);
	ntsnd_lock();
	stop_digi(k);
	ch[k].len = DigiList[which].length;
	ch[k].pos = ch[k].frac = 0;
	ch[k].order = ++order;
	ch[k].data = PM_GetSoundPage(DigiList[which].startpage);
	ntsnd_unlock();
	ntsnd_mark();
	return k;
}

void SD_StopDigitized(void)
{
	int k;

	ntsnd_lock();
	for (k = 0; k < MIX_CHANNELS; k++)
		stop_digi(k);
	ntsnd_unlock();
}

void SD_SetDigiDevice(byte mode)
{
	if (mode == DigiMode)
		return;
	SD_StopDigitized();
	if (mode == sds_SoundBlaster && !SoundBlasterPresent)
		return;
	DigiMode = mode;
}

boolean SD_SetSoundMode(byte mode)
{
	SD_StopSound();
	if (!SoundBlasterPresent)
		mode = sdm_Off;
	else if (mode == sdm_AdLib)
		mode = sdm_PC;
	SoundMode = mode;
	/* mode Off: the AdLib chunks give the priorities (CA_LoadAllSounds) */
	sound_table = &audiosegs[mode == sdm_PC ? STARTPCSOUNDS : STARTADLIBSOUNDS];
	return true;
}

void SD_PositionSound(int leftvol, int rightvol)
{
	left_pos = leftvol;
	right_pos = rightvol;
	nextsoundpos = true;
}

boolean SD_PlaySound(int sound)
{
	int lp = left_pos, rp = right_pos;
	boolean ispos = nextsoundpos;
	SoundCommon *s;

	left_pos = right_pos = 0;
	nextsoundpos = false;
	if (sound == -1 || (DigiMode == sds_Off && SoundMode == sdm_Off))
		return 0;
	s = (SoundCommon *)sound_table[sound];
	if (SoundMode != sdm_Off && !s)
		Quit("SD_PlaySound() - Uncached sound");
	if (DigiMode != sds_Off && DigiMap[sound] != -1) {
		int k = SD_PlayDigitized(DigiMap[sound], lp, rp);

		SoundPositioned = ispos;
		return k + 1;
	}
	if (SoundMode == sdm_Off)
		return 0;
	if (!s->length)
		Quit("SD_PlaySound() - Zero length sound");
	if (!pc.data)
		sound_prio = 0;
	if (s->priority < sound_prio)
		return 0;
	ntsnd_lock();
	pc.last = -1;
	pc.step = 0;
	pc.next = 0;
	pc.len = s->length;
	pc.data = (const byte *)s + ORIG_SOUNDCOMMON_SIZE;
	ntsnd_unlock();
	ntsnd_mark();
	sound_number = sound;
	sound_prio = s->priority;
	return 0;
}

word SD_SoundPlaying(void)
{
	return pc.data ? sound_number : 0;
}

void SD_StopSound(void)
{
	SD_StopDigitized();
	ntsnd_lock();
	pc.data = NULL;
	ntsnd_unlock();
	SoundPositioned = false;
	sound_number = sound_prio = 0;
}

void SD_WaitSoundDone(void)
{
	while (SD_SoundPlaying())
		SDL_Delay(5);
}

/* ---- music: none ---- */
void SD_StartMusic(int chunk) { (void)chunk; }
void SD_ContinueMusic(int chunk, int startoffs) { (void)chunk; (void)startoffs; }
void SD_MusicOn(void) {}
void SD_FadeOutMusic(void) {}
int SD_MusicOff(void) { return 0; }
boolean SD_MusicPlaying(void) { return false; }
boolean SD_SetMusicMode(byte mode) { MusicMode = smm_Off; return mode == smm_Off; }
