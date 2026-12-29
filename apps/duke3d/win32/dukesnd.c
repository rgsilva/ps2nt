/* Sound effects for Duke Nukem 3D on Windows NT 4.0 MIPS: the Apogee Sound System interface
   (Game/src/audiolib/fx_man.h) with an integer mixer on apps/common/ntsnd. Behaviour (priorities,
   pan table, distance, pitch, VOC blocks, loops) as in multivoc.c of the Apogee Sound System (GPL-2);
   the code is new: upstream's mixer works in double. Output 22050 Hz 16-bit stereo, linear
   interpolation (the effects are 8-bit, mostly 8 to 11 kHz).

   The mixer runs in the sound thread. A voice that ends there is only marked; the game's callback is
   called in the game thread (snd_service: message pump, timer, and before a new voice is taken).
   Music (MIDI) is not played: the MUSIC_ functions do nothing. */
#include <windows.h>
#include "duke3d.h"
#include "audiolib/fx_man.h"
#include "audiolib/music.h"
#include "../../common/ntsnd.h"

#define RATE 22050
#define MAXVOICES 16
#define ANGLES 32

enum { FREE, PLAYING, ENDED };

struct voice {
	volatile int state;
	int handle, prio;
	uint32_t cb;
	uint8_t *next;                 /* VOC: next block, WAV: NULL */
	uint8_t *data;                 /* the block being played */
	int bits;
	unsigned len, pos, frac;       /* samples */
	unsigned rate, pitch, step;    /* step: 16.16 source samples per output frame */
	int loop, loop_start, loop_end; /* fixed loop inside the first block (FX_PlayLooped...) */
	uint8_t *rep;                  /* VOC repeat block */
	int rep_n;
	volatile int left, right;      /* 0-256 */
	int vl, vr;                    /* 0-255 before the total volume */
};

static struct voice voices[MAXVOICES];
static int nvoices = MAXVOICES, next_handle = 1, total = 255, swap, installed, nosound;
static void (*callback)(int32_t);
int MUSIC_ErrorCode = MUSIC_Ok;

static unsigned rd16(const uint8_t *p) { return p[0] | p[1] << 8; }
static unsigned rd24(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16; }
static unsigned rd32(const uint8_t *p) { return rd24(p) | (unsigned)p[3] << 24; }

/* 2^(cents / 1200), 16.16 */
static unsigned pitch_scale(int cents)
{
	static const unsigned t[13] = {0x10000, 0x10f39, 0x11f5a, 0x13070, 0x1428a, 0x155b8, 0x16a0a, 0x17f91,
				       0x19660, 0x1ae8a, 0x1c824, 0x1e343, 0x20000};
	int oct = 0, n;
	unsigned s;

	while (cents < 0) {
		cents += 1200;
		oct--;
	}
	while (cents >= 1200) {
		cents -= 1200;
		oct++;
	}
	n = cents / 100;
	s = t[n] + (t[n + 1] - t[n]) * (cents % 100) / 100;
	return oct < 0 ? (oct < -8 ? 1 : s >> -oct) : s << (oct > 4 ? 4 : oct);
}

static void set_step(struct voice *v)
{
	v->step = (unsigned)((unsigned long long)v->rate * v->pitch / RATE);
	if (!v->step)
		v->step = 1;
}

static void set_volume(struct voice *v)
{
	int l = v->vl * total / 255, r = v->vr * total / 255;

	v->left = (swap ? r : l) * 256 / 255;
	v->right = (swap ? l : r) * 256 / 255;
}

/* the next sound data block of a VOC file; 0: the end */
static int voc_block(struct voice *v)
{
	uint8_t *p = v->next;
	unsigned type, n, rate = v->rate;
	int tc = -1, skip = 0, guard = 0;

	while (p && (type = *p) != 0 && guard++ < 100) {
		n = rd24(p + 1);
		p += 4;
		v->next = p + n;
		switch (type) {
		case 1: /* sound data */
			if (tc < 0) {
				tc = p[0] << 8;
				skip = p[1];
			}
			if (!skip && n > 2) {
				rate = 256000000u / (65536 - tc);
				v->data = p + 2;
				v->len = n - 2;
				v->bits = 8;
				goto found;
			}
			tc = -1;
			skip = 0;
			break;
		case 2: /* more data, same format */
			if (n) {
				v->data = p;
				v->len = v->bits == 16 ? n / 2 : n;
				goto found;
			}
			break;
		case 6: /* repeat */
			v->rep = p + n;
			v->rep_n = rd16(p);
			break;
		case 7: /* end of repeat */
			if (v->rep && v->rep_n) {
				if (v->rep_n != 0xffff)
					v->rep_n--;
				v->next = v->rep;
			}
			break;
		case 8: /* rate and mode of the next block 1 */
			tc = rd16(p);
			skip = p[2] | p[3];
			break;
		case 9: /* sound data, new form */
			if (n > 12 && p[5] == 1 && ((p[4] == 8 && rd16(p + 6) == 0) || (p[4] == 16 && rd16(p + 6) == 4))) {
				rate = rd32(p);
				v->bits = p[4];
				v->data = p + 12;
				v->len = (n - 12) / (v->bits / 8);
				goto found;
			}
			break;
		case 3: case 4: case 5: /* silence, marker, text */
			break;
		default:
			return 0;
		}
		p = v->next;
	}
	return 0;
found:
	v->pos = 0;
	if (rate != v->rate) {
		v->rate = rate;
		set_step(v);
	}
	return 1;
}

static int sample(const struct voice *v, unsigned i)
{
	if (i >= v->len)
		i = v->len - 1;
	return v->bits == 8 ? (v->data[i] - 128) << 8 : (short)rd16(v->data + 2 * i);
}

/* adds n frames of the voice; 0: the voice has ended */
static int mix_voice(struct voice *v, int *o, int n)
{
	int l = v->left, r = v->right;

	while (n > 0) {
		unsigned end = v->loop ? (unsigned)v->loop_end : v->len, pos = v->pos, frac = v->frac, step = v->step;
		const uint8_t *d = v->data;
		int k;

		if (!l && !r) { /* too far away: only the position moves */
			for (; n > 0 && pos < end; n--) {
				frac += step;
				pos += frac >> 16;
				frac &= 0xffff;
			}
		}
		if (v->bits == 8) { /* the samples whose right neighbour is in the block */
			while (n > 0 && pos + 1 < end) {
				int a = d[pos], s = ((a - 128) << 8) + (d[pos + 1] - a) * (int)(frac >> 8);

				o[0] += (s * l) >> 8;
				o[1] += (s * r) >> 8;
				o += 2;
				n--;
				frac += step;
				pos += frac >> 16;
				frac &= 0xffff;
			}
		}
		while (n > 0 && pos < end) {
			int a = sample(v, pos);

			k = sample(v, pos + 1);
			a += ((k - a) * (int)(frac >> 9)) >> 7;
			o[0] += (a * l) >> 8;
			o[1] += (a * r) >> 8;
			o += 2;
			n--;
			frac += step;
			pos += frac >> 16;
			frac &= 0xffff;
		}
		v->frac = frac;
		if (pos < end) {
			v->pos = pos;
			break;
		}
		if (v->loop) {
			v->pos = v->loop_start + (pos - end) % (end - v->loop_start);
			continue;
		}
		if (!v->next || !voc_block(v))
			return 0;
	}
	return 1;
}

static int mix(short *out, int frames)
{
	static int acc[NTSND_MAXFRAMES * 2];
	int i, any = 0;

	for (i = 0; i < nvoices; i++) {
		if (voices[i].state != PLAYING)
			continue;
		if (!any++)
			memset(acc, 0, frames * 2 * sizeof(int));
		if (!mix_voice(&voices[i], acc, frames))
			voices[i].state = ENDED;
	}
	if (!any)
		return 0;
	for (i = 0; i < frames * 2; i++) {
		int v = acc[i];

		out[i] = (short)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
	}
	return 1;
}

/* ---- game thread ---- */

static void release(struct voice *v)
{
	uint32_t cb = v->cb;

	v->state = FREE;
	if (callback)
		callback((int32_t)cb);
}

/* callbacks of the voices that ended; called once per frame by dukent.c */
void snd_service(void)
{
	int i;

	for (i = 0; i < nvoices; i++)
		if (voices[i].state == ENDED)
			release(&voices[i]);
}

/* 0: -nosound or no wave device (config.c: the game's sound menu is grey) */
int snd_present(void)
{
	UINT waveOutGetNumDevs(void);

	return !nosound && waveOutGetNumDevs() != 0;
}

void snd_disable(void) { nosound = 1; }

static struct voice *find(int handle)
{
	int i;

	for (i = 0; i < nvoices; i++)
		if (handle > 0 && voices[i].state != FREE && voices[i].handle == handle)
			return &voices[i];
	return NULL;
}

static struct voice *lowest(void)
{
	struct voice *v = NULL;
	int i;

	for (i = 0; i < nvoices; i++) {
		if (voices[i].state == FREE)
			return &voices[i];
		if (!v || voices[i].prio < v->prio)
			v = &voices[i];
	}
	return v;
}

static void stop(struct voice *v)
{
	ntsnd_lock();
	v->state = ENDED;
	ntsnd_unlock();
	release(v);
}

/* left and right volume of an angle (0-31) and a distance (0-255), as MV_CalcPanTable */
static void pan(struct voice *v, int angle, int dist)
{
	int level, ramp, a;

	if (dist < 0) {
		dist = -dist;
		angle += ANGLES / 2;
	}
	if (dist > 255)
		dist = 255;
	angle &= ANGLES - 1;
	level = 255 * (63 - (dist >> 2)) / 63;
	a = angle & 15;
	if (angle < 16 ? a > 8 : a > 7)
		a = (angle < 16 ? 16 : 15) - a;
	if (angle > 16 && a == 7)
		a = 8;
	ramp = level - level * a / 8;
	v->vl = angle <= 16 ? ramp : level;
	v->vr = angle <= 16 ? level : ramp;
	set_volume(v);
}

static int play(uint8_t *p, int voc, int ls, int le, int pitch, int prio, uint32_t cb, int d3, int a, int b)
{
	struct voice t, *v;

	if (!installed)
		return FX_Warning;
	snd_service();
	memset(&t, 0, sizeof(t));
	t.prio = prio;
	t.cb = cb;
	t.pitch = pitch_scale(pitch);
	if (voc) {
		if (memcmp(p, "Creative Voice File", 19))
			return FX_Warning;
		t.next = p + rd16(p + 0x14);
		if (!voc_block(&t))
			return FX_Warning;
	} else {
		uint8_t *f, *q;
		int guard;

		if (memcmp(p, "RIFF", 4) || memcmp(p + 8, "WAVE", 4))
			return FX_Warning;
		for (f = NULL, q = p + 12, guard = 0; guard < 16 && memcmp(q, "data", 4); guard++) {
			if (!memcmp(q, "fmt ", 4))
				f = q + 8;
			q += 8 + ((rd32(q + 4) + 1) & ~1u);
		}
		if (!f || memcmp(q, "data", 4) || rd16(f) != 1 || rd16(f + 2) != 1)
			return FX_Warning;
		t.rate = rd32(f + 4);
		t.bits = rd16(f + 14);
		if ((t.bits != 8 && t.bits != 16) || t.rate < 1000)
			return FX_Warning;
		t.data = q + 8;
		t.len = rd32(q + 4) / (t.bits / 8);
		set_step(&t);
	}
	if (!t.len)
		return FX_Warning;
	if (ls >= 0) {
		if (le > (int)t.len || le <= 0)
			le = (int)t.len;
		if (ls < le - 1) {
			t.loop = 1;
			t.loop_start = ls;
			t.loop_end = le;
		}
	}
	if (d3) {
		pan(&t, a, b);
	} else {
		t.vl = a;
		t.vr = b;
		set_volume(&t);
	}
	v = lowest();
	if (v->state != FREE) {
		if (prio < v->prio)
			return FX_Warning;
		stop(v);
	}
	do {
		if (++next_handle <= 0)
			next_handle = 1;
	} while (find(next_handle));
	t.handle = next_handle;
	t.state = FREE;
	*v = t;
	ntsnd_lock();
	v->state = PLAYING;
	ntsnd_unlock();
	ntsnd_mark();
	return t.handle;
}

char *FX_ErrorString(int e) { (void)e; return "sound error"; }
int FX_SetupCard(int c, fx_device *d) { (void)c; (void)d; return FX_Ok; }
int FX_GetBlasterSettings(fx_blaster_config *b) { (void)b; return FX_Error; }
int FX_SetupSoundBlaster(fx_blaster_config b, int *v, int *s, int *c)
{
	(void)b;
	*v = MAXVOICES;
	*s = 16;
	*c = 2;
	return FX_Ok;
}

/* always FX_Ok: without a device the voices are never available */
int FX_Init(int c, int v, int ch, int b, unsigned r)
{
	extern int snd_lead;

	(void)c; (void)ch; (void)b; (void)r;
	nvoices = v < 1 ? 1 : v > MAXVOICES ? MAXVOICES : v;
	installed = !nosound && ntsnd_open(RATE, mix, snd_lead);
	return FX_Ok;
}

int FX_Shutdown(void)
{
	if (installed) {
		callback = NULL;
		installed = 0;
		ntsnd_close();
		memset(voices, 0, sizeof(voices));
	}
	return FX_Ok;
}

int FX_SetCallBack(void (*f)(int32_t)) { callback = f; return FX_Ok; }

void FX_SetVolume(int v)
{
	int i;

	total = v < 0 ? 0 : v > 255 ? 255 : v;
	for (i = 0; i < nvoices; i++)
		set_volume(&voices[i]);
}

int FX_GetVolume(void) { return total; }
void FX_SetReverseStereo(int s) { swap = s; FX_SetVolume(total); }
int FX_GetReverseStereo(void) { return swap; }
void FX_SetReverb(int r) { (void)r; }
void FX_SetFastReverb(int r) { (void)r; }
int FX_GetMaxReverbDelay(void) { return 0; }
int FX_GetReverbDelay(void) { return 0; }
void FX_SetReverbDelay(int d) { (void)d; }

int FX_VoiceAvailable(int prio)
{
	struct voice *v;

	if (!installed)
		return 0;
	snd_service();
	v = lowest();
	return v->state == FREE || prio >= v->prio;
}

int FX_EndLooping(int h)
{
	struct voice *v = find(h);

	if (!v)
		return FX_Warning;
	v->loop = 0;
	return FX_Ok;
}

int FX_SetPan(int h, int vol, int l, int r)
{
	struct voice *v = find(h);

	(void)vol;
	if (!v)
		return FX_Warning;
	v->vl = l;
	v->vr = r;
	set_volume(v);
	return FX_Ok;
}

int FX_SetPitch(int h, int p)
{
	struct voice *v = find(h);

	if (!v)
		return FX_Warning;
	v->pitch = pitch_scale(p);
	set_step(v);
	return FX_Ok;
}

int FX_SetFrequency(int h, int f)
{
	struct voice *v = find(h);

	if (!v || f < 1000)
		return FX_Warning;
	v->rate = f;
	set_step(v);
	return FX_Ok;
}

int32_t FX_Pan3D(int h, int a, int d)
{
	struct voice *v = find(h);

	if (!v)
		return FX_Warning;
	pan(v, a, d);
	return FX_Ok;
}

int FX_PlayVOC(uint8_t *p, int po, int v, int l, int r, int pr, uint32_t cb)
{ (void)v; return play(p, 1, -1, -1, po, pr, cb, 0, l, r); }
int FX_PlayLoopedVOC(uint8_t *p, int32_t ls, int32_t le, int po, int v, int l, int r, int pr, uint32_t cb)
{ (void)v; return play(p, 1, ls, le, po, pr, cb, 0, l, r); }
int FX_PlayWAV(uint8_t *p, int po, int v, int l, int r, int pr, uint32_t cb)
{ (void)v; return play(p, 0, -1, -1, po, pr, cb, 0, l, r); }
int FX_PlayLoopedWAV(uint8_t *p, int32_t ls, int32_t le, int po, int v, int l, int r, int pr, uint32_t cb)
{ (void)v; return play(p, 0, ls, le, po, pr, cb, 0, l, r); }
int FX_PlayVOC3D(uint8_t *p, int32_t po, int32_t a, int32_t d, int32_t pr, uint32_t cb)
{ return play(p, 1, -1, -1, po, pr, cb, 1, a, d); }
int FX_PlayWAV3D(uint8_t *p, int po, int a, int d, int pr, uint32_t cb)
{ return play(p, 0, -1, -1, po, pr, cb, 1, a, d); }

int32_t FX_SoundActive(int32_t h)
{
	struct voice *v = find(h);

	return v && v->state == PLAYING;
}

int32_t FX_SoundsPlaying(void)
{
	int i, n = 0;

	for (i = 0; i < nvoices; i++)
		n += voices[i].state == PLAYING;
	return n;
}

int32_t FX_StopSound(int h)
{
	struct voice *v = find(h);

	if (!v)
		return FX_Warning;
	stop(v);
	return FX_Ok;
}

int32_t FX_StopAllSounds(void)
{
	int i;

	for (i = 0; i < nvoices; i++)
		if (voices[i].state != FREE)
			stop(&voices[i]);
	return FX_Ok;
}

char *MUSIC_ErrorString(int e) { (void)e; return "no music device"; }
int MUSIC_Init(int c, int a) { (void)c; (void)a; return MUSIC_Ok; }
int MUSIC_Shutdown(void) { return MUSIC_Ok; }
void MUSIC_SetMaxFMMidiChannel(int c) { (void)c; }
void MUSIC_SetVolume(int v) { (void)v; }
void MUSIC_SetMidiChannelVolume(int c, int v) { (void)c; (void)v; }
void MUSIC_ResetMidiChannelVolumes(void) {}
int MUSIC_GetVolume(void) { return 0; }
void MUSIC_SetLoopFlag(int f) { (void)f; }
int MUSIC_SongPlaying(void) { return 0; }
void MUSIC_Continue(void) {}
void MUSIC_Pause(void) {}
int MUSIC_StopSong(void) { return MUSIC_Ok; }
int MUSIC_PlaySong(char *s, int l) { (void)s; (void)l; return MUSIC_Ok; }
void MUSIC_SetContext(int c) { (void)c; }
int MUSIC_GetContext(void) { return 0; }
void MUSIC_SetSongTick(uint32_t t) { (void)t; }
void MUSIC_SetSongTime(uint32_t t) { (void)t; }
void MUSIC_SetSongPosition(int m, int b, int t) { (void)m; (void)b; (void)t; }
void MUSIC_GetSongPosition(songposition *p) { memset(p, 0, sizeof(*p)); }
void MUSIC_GetSongLength(songposition *p) { memset(p, 0, sizeof(*p)); }
int MUSIC_FadeVolume(int v, int ms) { (void)v; (void)ms; return MUSIC_Ok; }
int MUSIC_FadeActive(void) { return 0; }
void MUSIC_StopFade(void) {}
void MUSIC_RerouteMidiChannel(int c, int (*f)(int, int, int)) { (void)c; (void)f; }
void MUSIC_RegisterTimbreBank(unsigned char *t) { (void)t; }
void PlayMusic(char *filename) { (void)filename; }
