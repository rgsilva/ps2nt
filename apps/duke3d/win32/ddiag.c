/* -diag: once a second a "DIAG|" line in the log: wall time (QueryPerformanceCounter ms), frames,
   game clock (totalclock, 120 per second), game tics run (lockclock / 4, 30 per second), player
   position (BUILD units: 1024 per big grid square, 16 per height unit), angle (2048 per turn),
   distance moved per second, the largest move in one game tic during that second (steady state:
   walk 86, run 172 units with the shareware CON's friction), the largest turn in one tic (2048 a
   circle; walk 30, run 60), velocity, ammo of the current weapon, health. */
#include "duke3d.h"

static unsigned isqrt32(unsigned v)
{
	unsigned r = 0, b = 1u << 30;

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
	static unsigned t0, frames, maxstep, maxturn;
	static int32_t tc0, lc0, x0, y0, flc, fx, fy, fang;
	static int started;
	struct player_struct *p = &ps[myconnectindex];
	int32_t dx, dy;
	unsigned d;

	if (!nt_diag)
		return;
	frames++;
	if (lockclock > flc) {  /* this frame's move per game tic */
		dx = p->posx - fx;
		dy = p->posy - fy;
		d = isqrt32((unsigned)(dx * dx + dy * dy)) / ((lockclock - flc + TICSPERFRAME - 1) / TICSPERFRAME);
		if (d > maxstep && d < 4096)
			maxstep = d;
		d = (unsigned)abs(((p->ang - fang + 1024) & 2047) - 1024) / ((lockclock - flc + TICSPERFRAME - 1) / TICSPERFRAME);
		if (d > maxturn)
			maxturn = d;
	}
	fang = p->ang;
	flc = lockclock;
	fx = p->posx;
	fy = p->posy;
	if (!started) {
		started = 1;
		t0 = ms;
		tc0 = totalclock;
		lc0 = lockclock;
		x0 = p->posx;
		y0 = p->posy;
		frames = 0;
		return;
	}
	if (ms - t0 < 1000)
		return;
	dx = p->posx - x0;
	dy = p->posy - y0;
	d = isqrt32((unsigned)(dx * dx + dy * dy));
	nt_log("DIAG| t %u ms frames %u clock %d tics %d pos %d,%d,%d ang %d moved %u u/s step %u turn %u vel %d,%d weapon %d ammo %d "
	       "health %d\n",
	       ms - t0, frames, (int)(totalclock - tc0), (int)(lockclock - lc0) / TICSPERFRAME, p->posx, p->posy,
	       p->posz, p->ang, d * 1000 / (ms - t0), maxstep, maxturn, p->posxv, p->posyv, p->curr_weapon,
	       p->ammo_amount[p->curr_weapon], sprite[p->i].extra);
	maxstep = maxturn = 0;
	t0 = ms;
	tc0 = totalclock;
	lc0 = lockclock;
	x0 = p->posx;
	y0 = p->posy;
	frames = 0;
}
