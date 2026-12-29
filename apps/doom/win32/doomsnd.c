/* DOOM sound effects on Windows NT 4.0 MIPS: a sound_module_t (src/i_sound.h) with an integer mixer on
   apps/common/ntsnd. The WAD's effects are 8-bit mono, nearly all 11025 Hz: the stream is 11025 Hz
   16-bit stereo, so they are added without resampling. Volume and left/right as in Chocolate
   Doom's SDL module. All effects are read at the start (about 500 KB in doom1.wad). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "doomtype.h"
#include "i_sound.h"
#include "m_argv.h"
#include "w_wad.h"
#include "../../common/ntsnd.h"

#define RATE 11025
#define CHANS 16

struct sample {
	int len, step;               /* samples; 16.16 step per output frame */
	unsigned char data[1];
};

static struct {
	const struct sample *volatile s;
	unsigned pos, frac;
	volatile int left, right;    /* 0..256 */
} ch[CHANS];
static int prefix;
static snddevice_t devices[] = {
	SNDDEVICE_SB, SNDDEVICE_PAS, SNDDEVICE_GUS, SNDDEVICE_WAVEBLASTER, SNDDEVICE_SOUNDCANVAS, SNDDEVICE_AWE32,
};

static int mix(short *out, int frames)
{
	static int acc[NTSND_MAXFRAMES * 2];
	int i, k, any = 0;

	for (k = 0; k < CHANS; k++) {
		const struct sample *s = ch[k].s;
		const unsigned char *p, *e;
		int l = ch[k].left, r = ch[k].right, n, *a = acc;

		if (!s)
			continue;
		if (!any++)
			memset(acc, 0, frames * 2 * sizeof(int));
		if (s->step == 0x10000) {
			n = s->len - (int)ch[k].pos;
			if (n > frames)
				n = frames;
			p = s->data + ch[k].pos;
			for (e = p + n; p < e; p++, a += 2) {
				int v = *p - 128;

				a[0] += v * l;
				a[1] += v * r;
			}
			ch[k].pos += n;
		} else {
			unsigned pos = ch[k].pos, frac = ch[k].frac;

			for (i = 0; i < frames && pos < (unsigned)s->len; i++, a += 2) {
				int v = s->data[pos] - 128;

				a[0] += v * l;
				a[1] += v * r;
				frac += s->step;
				pos += frac >> 16;
				frac &= 0xffff;
			}
			ch[k].pos = pos;
			ch[k].frac = frac;
		}
		if (ch[k].pos >= (unsigned)s->len)
			ch[k].s = NULL;
	}
	if (!any)
		return 0;
	for (i = 0; i < frames * 2; i++) {
		int v = acc[i];

		out[i] = (short)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
	}
	return 1;
}

static int lump_of(sfxinfo_t *sfx)
{
	char name[12];

	if (sfx->link)
		sfx = sfx->link;
	snprintf(name, sizeof(name), prefix ? "ds%s" : "%s", sfx->name);
	return W_CheckNumForName(name);
}

/* DMX lump: format 3, rate, length (with 16 padding bytes at each end), samples */
static struct sample *load(int lump)
{
	struct sample *s;
	unsigned char *b;
	int size, rate, len;

	if (lump < 0 || (size = W_LumpLength(lump)) < 8 + 32 + 1)
		return NULL;
	b = malloc(size);
	if (!b)
		return NULL;
	W_ReadLump(lump, b);
	rate = b[2] | b[3] << 8;
	len = b[4] | b[5] << 8 | b[6] << 16 | b[7] << 24;
	if (b[0] != 3 || b[1] || rate < 1000 || len > size - 8 || len <= 48) {
		free(b);
		return NULL;
	}
	len -= 32;
	memmove(b + sizeof(int) * 2, b + 8 + 16, len);
	s = (struct sample *)b;
	s->len = len;
	s->step = rate == RATE ? 0x10000 : (rate << 16) / RATE;
	return s;
}

static boolean snd_init(boolean use_sfx_prefix)
{
	int i = M_CheckParmWithArgs("-sndlead", 1);

	prefix = use_sfx_prefix;
	if (!ntsnd_open(RATE, mix, i ? atoi(myargv[i + 1]) : 0)) {
		printf("sound: no wave device, the game is silent\n");
		return false;
	}
	return true;
}

static void snd_shutdown(void)
{
	char b[512];

	ntsnd_stats(b, sizeof(b));
	printf("%s", b);
	ntsnd_close();
}

static void snd_cache(sfxinfo_t *sfx, int n)
{
	int i, bytes = 0, count = 0;

	for (i = 1; i < n; i++) {
		struct sample *s = sfx[i].link ? NULL : load(lump_of(&sfx[i]));

		sfx[i].driver_data = s;
		if (s) {
			bytes += s->len;
			count++;
		}
	}
	printf("sound: %d effects, %d KB\n", count, bytes >> 10);
}

static void snd_params(int c, int vol, int sep)
{
	if (c < 0 || c >= CHANS)
		return;
	ch[c].left = (254 - sep) * vol / 126;
	ch[c].right = sep * vol / 126;
}

static int snd_start(sfxinfo_t *sfx, int c, int vol, int sep)
{
	const struct sample *s = (sfx->link ? sfx->link : sfx)->driver_data;

	if (c < 0 || c >= CHANS || !s)
		return -1;
	ntsnd_lock();
	snd_params(c, vol, sep);
	ch[c].pos = ch[c].frac = 0;
	ch[c].s = s;
	ntsnd_unlock();
	ntsnd_mark();
	return c;
}

static void snd_stop(int c)
{
	if (c < 0 || c >= CHANS)
		return;
	ntsnd_lock();
	ch[c].s = NULL;
	ntsnd_unlock();
}

static boolean snd_playing(int c)
{
	return c >= 0 && c < CHANS && ch[c].s != NULL;
}

static void snd_update(void) {}

sound_module_t nt_sound_module = {
	devices, arrlen(devices), snd_init, snd_shutdown, lump_of, snd_update, snd_params, snd_start, snd_stop,
	snd_playing, snd_cache,
};
