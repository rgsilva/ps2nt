/* -diag: once a second a "DIAG|" line in the log: wall time (QueryPerformanceCounter ms and
   GetTickCount ms), frames, game tics (gamestate.TimeCount, 70 per second in the original),
   player position (tiles), angle (degrees), distance moved (1/1000 tile per second) and the
   largest move in one tic during that second (1/65536 tile; walk 5250, run 10500, back 3500). */
#include "wl_def.h"

unsigned nt_tickcount(void);

static unsigned long long isqrt64(unsigned long long v)
{
	unsigned long long r = 0, b = 1ULL << 62;

	while (b > v)
		b >>= 2;
	while (b) {
		if (v >= r + b) {
			v -= r + b;
			r = (r >> 1) + b;
		} else {
			r >>= 1;
		}
		b >>= 2;
	}
	return r;
}

void nt_frame(unsigned ms)
{
	static unsigned t0, gtc0, frames, maxstep;
	static int32_t tc0, x0, y0, ftc, fx, fy;
	static int started;
	unsigned gtc;
	int32_t dx, dy;
	unsigned long long d;

	if (!nt_diag)
		return;
	frames++;
	if (player && gamestate.TimeCount > ftc) {  /* this frame's move per tic */
		dx = player->x - fx;
		dy = player->y - fy;
		d = isqrt64((unsigned long long)((long long)dx * dx + (long long)dy * dy)) / (gamestate.TimeCount - ftc);
		if (d > maxstep && d < 65536)
			maxstep = (unsigned)d;
	}
	ftc = gamestate.TimeCount;
	fx = player ? player->x : 0;
	fy = player ? player->y : 0;
	if (!started) {
		started = 1;
		t0 = ms;
		gtc0 = nt_tickcount();
		tc0 = gamestate.TimeCount;
		x0 = player ? player->x : 0;
		y0 = player ? player->y : 0;
		frames = 0;
		return;
	}
	if (ms - t0 < 1000)
		return;
	gtc = nt_tickcount();
	dx = player ? player->x - x0 : 0;
	dy = player ? player->y - y0 : 0;
	d = isqrt64((unsigned long long)((long long)dx * dx + (long long)dy * dy));
	/* d in 1/65536 tile over (ms - t0) ms -> tiles/s * 1000 */
	nt_log("DIAG| t %u ms (ticks %u ms) frames %u tics %d play %d demo %d pos %d.%03d,%d.%03d angle %d "
	       "moved %u mtiles/s step %u\n",
	       ms - t0, gtc - gtc0, frames, (int)(gamestate.TimeCount - tc0), playstate, demoplayback,
	       player ? player->x >> 16 : 0, player ? (int)((player->x & 0xffff) * 1000 >> 16) : 0,
	       player ? player->y >> 16 : 0, player ? (int)((player->y & 0xffff) * 1000 >> 16) : 0,
	       player ? player->angle : 0, (unsigned)(d * 1000 / 65536 * 1000 / (ms - t0)), maxstep);
	maxstep = 0;
	t0 = ms;
	gtc0 = gtc;
	tc0 = gamestate.TimeCount;
	x0 = player ? player->x : 0;
	y0 = player ? player->y : 0;
	frames = 0;
}
