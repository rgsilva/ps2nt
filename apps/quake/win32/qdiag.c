/* -diag: player movement figures once a second into quake.log ("DIAG|" lines) and an FP
   self-test at start ("FPT|" lines: bit patterns of fixed operations, to compare the console's
   FPU with PCSX2 and with IEEE). */
#include "quakedef.h"
#include <windows.h>

extern int diag_backoff, diag_backup0, diag_allsolid, diag_startsolid, diag_flytrapped;
extern int diag_ground, diag_air;
extern float diag_wishspeed, diag_fmove;
int diag_keydown, diag_keyrepeat, diag_keyup;  /* WM_KEYDOWN (first), WM_KEYDOWN repeats, WM_KEYUP */
int diag_qdown, diag_qup;                      /* Key_Event down/up given to Quake */
float diag_clfmove;                            /* forwardmove the client sent last */
int Sys_KeyBounces(void);

static float dt_min = 1e9f, dt_max, dt_sum, cl_min = 1e9f, cl_max;
static int frames;
static vec3_t last_org;
static float last_t;

static unsigned bits(float f)
{
	unsigned u;

	memcpy(&u, &f, 4);
	return u;
}

/* inputs live in a volatile array so that GCC cannot fold the operations at compile time */
static volatile float in[] = {
	1.0f, 3.0f, 0.1f, 0.2f, 0.9f, 24.03125f, 24.0f, 0.03125f, 0.833333f, 200.0f, 31.0f, 7.0f,
	0.032f, 40000.0f, 2.0f, 0.5f, 199.99998f, -0.5f, 16777216.0f, 1e8f, 10.0f, 1e-38f, 320.0f,
	-0.802083f, 544.0f, 288.0f, 16.0f, 1.5707964f, 0.7f, 4.0f, 100.0f, 0.0f,
};
enum { ONE, THREE, P1, P2, P9, Z24, T24, EPS, Q83, V200, F31, SEVEN, DT, V4E4, TWO, HALF,
       ALMOST200, MHALF, P24, E8, TEN, TINY, V320, T2, X544, Y288, SIXTEEN, HPI, P7, FOUR, V100, ZERO };

#define F(x) (in[x])
static void fpt(const char *name, float v)
{
	Sys_Printf("FPT| %-30s 0x%08x %.9g\n", name, bits(v), (double)v);
}

static void fpti(const char *name, int v)
{
	Sys_Printf("FPT| %-30s %d\n", name, v);
}

/* f0 = 9, f2 = 16, then SQRT.S $f4 with ft = $f2, fs = $f0 (the EE encoding of our sqrtf): 4 = the
   FPU reads the operand from ft (EE manual, PCSX2), 3 = from fs (MIPS) */
static float sqrt_form(void)
{
	float r;

	__asm__ volatile("li $8, 0x41100000\n\tmtc1 $8, $f0\n\tli $8, 0x41800000\n\tmtc1 $8, $f2\n\t"
			 ".word 0x46020104\n\tmov.s %0, $f4" : "=f"(r) : : "$8", "$f0", "$f2", "$f4");
	return r;
}

void Diag_FPTest(void)
{
	float t1 = F(EPS), t2 = F(EPS) - F(Q83), frac, a;

	Sys_Printf("FPT| FPU self-test: name, result bits, value (IEEE round-to-nearest results in "
		   "apps/quake/README.md)\n");
	fpt("SQRT.S ft=16 fs=9: 4=ft", sqrt_form());
	fpt("1/3", F(ONE) / F(THREE));
	fpt("(1/3)*3", F(ONE) / F(THREE) * F(THREE));
	fpt("2/3", F(TWO) / F(THREE));
	fpt("0.1+0.2", F(P1) + F(P2));
	fpt("1-0.9", F(ONE) - F(P9));
	fpt("0.1*10", F(P1) * F(TEN));
	fpt("24.03125-24", F(Z24) - F(T24));
	fpt("200/31", F(V200) / F(F31));
	fpt("(1/31)*31", F(ONE) / F(F31) * F(F31));
	fpt("31/31", F(F31) / F(F31));
	fpt("0.833333/0.833333", F(Q83) / F(Q83));
	fpt("7*(1/7)", F(SEVEN) * (F(ONE) / F(SEVEN)));
	fpt("0.032*(1/0.032)", F(DT) * (F(ONE) / F(DT)));
	fpt("200*0.032", F(V200) * F(DT));
	fpt("10*0.032*200", F(TEN) * F(DT) * F(V200));
	fpt("4*0.032*320", F(FOUR) * F(DT) * F(V320));
	fpt("sqrt(40000)", sqrtf(F(V4E4)));
	fpt("sqrt(2)", sqrtf(F(TWO)));
	fpt("sqrt(0.5)", sqrtf(F(HALF)));
	fpt("sqrt(200*200+0*0)", sqrtf(F(V200) * F(V200) + F(ZERO) * F(ZERO)));
	fpt("1e8+1", F(E8) + F(ONE));
	fpt("2^24+1", F(P24) + F(ONE));
	fpt("2^24-1", F(P24) - F(ONE));
	fpt("1e-38*0.1", F(TINY) * F(P1));
	fpt("100-0.032*100*4", F(V100) - F(DT) * F(V100) * F(FOUR));
	fpt("(t1-eps)/(t1-t2)", (t1 - F(EPS)) / (t1 - t2));
	frac = (t1 + F(EPS)) / (t1 - t2);
	fpt("(t1+eps)/(t1-t2)", frac);
	a = F(X544) + frac * (F(Y288) - F(X544));
	fpt("544+frac*(288-544)", a);
	fpt("frac-0.1", frac - F(P1));
	fpt("16*(200/200)", F(SIXTEEN) * (F(V200) / F(V200)));
	fpt("sinf(pi/2)", sinf(F(HPI)));
	fpt("cosf(pi/2)", cosf(F(HPI)));
	fpt("sinf(1)", sinf(F(ONE)));
	fpt("cosf(1)", cosf(F(ONE)));
	fpt("atan2f(1,1)", atan2f(F(ONE), F(ONE)));
	fpt("0.7 (constant)", F(P7));
	fpti("(int)199.99998", (int)F(ALMOST200));
	fpti("(int)(200*1.0)", (int)(F(V200) * F(ONE)));
	fpti("(int)-0.5", (int)F(MHALF));
	fpti("(int)(0.5+0.5)", (int)(F(HALF) + F(HALF)));
	fpti("(short)(200*0.75)", (short)(F(V200) * 0.75f));
	fpti("0.03125-0.03125 == 0", F(EPS) - F(EPS) == 0.0f);
	fpti("(0.1+0.2) > 0.3", F(P1) + F(P2) > 0.3f);
	fpti("1.0 == 3*(1/3)", F(ONE) == F(THREE) * (F(ONE) / F(THREE)));
	Sys_Printf("FPT| end\n");
}

/* once per host frame; one line per second */
void Diag_Frame(void)
{
	edict_t *e;
	float t, speed, moved, dt;
	vec3_t d;

	frames++;
	dt = host_frametime;
	if (dt < dt_min)
		dt_min = dt;
	if (dt > dt_max)
		dt_max = dt;
	dt_sum += dt;
	if (diag_clfmove < cl_min)
		cl_min = diag_clfmove;
	if (diag_clfmove > cl_max)
		cl_max = diag_clfmove;
	t = Sys_FloatTime();
	if (t - last_t < 1.0f)
		return;
	if (!sv.active || svs.maxclients < 1 || !svs.clients[0].edict) {
		last_t = t;
		return;
	}
	e = svs.clients[0].edict;
	speed = sqrtf(e->v.velocity[0] * e->v.velocity[0] + e->v.velocity[1] * e->v.velocity[1]);
	VectorSubtract(e->v.origin, last_org, d);
	moved = sqrtf(d[0] * d[0] + d[1] * d[1]) / (t - last_t);
	Sys_Printf("DIAG| t %.1f fr %d dt %.4f/%.4f/%.4f | org %.2f %.2f %.3f vel %.1f %.1f %.1f |hv| %.1f "
		   "moved %.1f/s | onground %d grnd/air frames %d/%d | wishspeed %.1f sv.fmove %.1f "
		   "cl.fmove %.1f..%.1f | backoff %d past0 %d allsolid %d startsolid %d trapped %d | "
		   "keys dn %d rep %d up %d qdn %d qup %d bounce %d\n",
		   t, frames, dt_min, dt_sum / frames, dt_max, e->v.origin[0], e->v.origin[1], e->v.origin[2],
		   e->v.velocity[0], e->v.velocity[1], e->v.velocity[2], speed, moved,
		   ((int)e->v.flags & FL_ONGROUND) != 0, diag_ground, diag_air, diag_wishspeed, diag_fmove,
		   cl_min, cl_max, diag_backoff, diag_backup0, diag_allsolid, diag_startsolid,
		   diag_flytrapped, diag_keydown, diag_keyrepeat, diag_keyup, diag_qdown, diag_qup, Sys_KeyBounces());
	VectorCopy(e->v.origin, last_org);
	last_t = t;
	frames = 0;
	dt_min = 1e9f;
	dt_max = dt_sum = 0;
	cl_min = 1e9f;
	cl_max = -1e9f;
	diag_ground = diag_air = diag_backoff = diag_backup0 = diag_allsolid = diag_startsolid = 0;
	diag_flytrapped = diag_keydown = diag_keyrepeat = diag_keyup = diag_qdown = diag_qup = 0;
}
