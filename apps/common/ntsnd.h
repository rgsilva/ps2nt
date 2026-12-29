/* Sound output for the games: one waveOut stream (16-bit stereo) fed by an own thread that calls
   the game's mixer. Integer only, no FP. Build ntsnd.c into the program.

   The queue is kept short (NTSND_LEAD ms ahead of the player) because the driver itself would take
   750 ms ahead (drivers/ps2snd/README.md). 107 ms of it is the ring of audsrv on the IOP, which is
   always full while a stream runs, 21 ms the chunk that ntbridge moves at a time, the rest is for
   the clock tick and the bridge: at 155 ms short gaps begin.
   Measured at the SPU2 input of PCSX2 (test/sndlat.c, test/spucap.py), trigger to speaker: 186 ms
   while something plays, 145 ms after a short silence, 96 ms after a second of silence.

   The device is open only while the game is active: other programs can play when the game is
   minimized. While it is closed (or another program has it) the mixer still runs in real time and
   its output is thrown away. Nothing is written while the mixer has nothing to play. */
#ifndef NTSND_H
#define NTSND_H

#define NTSND_LEAD 165 /* ms */
#define NTSND_MAXFRAMES 2048 /* the most that the mixer is asked for at once */

/* Mixes the next frames (L, R pairs) into out and returns 1; returns 0 when nothing plays (out is
   then not used and time does not advance). Called in the sound thread, never while the game
   holds ntsnd_lock. */
typedef int (*ntsnd_mix_fn)(short *out, int frames);

/* 1: there is a wave device and the thread runs (the device itself opens a little later, and again
   later when another program has it). 0: no device: the game stays silent, all other calls do
   nothing. lead_ms 0: NTSND_LEAD. rate: 11025, 22050, 32000, 44100 or 48000. */
int ntsnd_open(int rate, ntsnd_mix_fn mix, int lead_ms);
void ntsnd_close(void); /* also called at exit() */

/* window focus: 0 stops the sound at once and closes the device, 1 opens it again */
void ntsnd_active(int on);

/* Around changes of data that the mixer reads. Game thread only; may be nested. No LL/SC: two
   flags (one CPU). While it is held the sound thread skips its turn (10 ms): keep it short. */
void ntsnd_lock(void);
void ntsnd_unlock(void);

/* latency probe: call it right after a sound was started */
void ntsnd_mark(void);

/* one line of numbers since the last call */
void ntsnd_stats(char *buf, int size);

#endif
