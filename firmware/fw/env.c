/* ARC environment variables, stored as "NAME=value" strings. With the IOP bridge the variables
 * live in the NVRAM file (bridge slot 2): read at boot, written again after each change made
 * through SetEnvironmentVariable (env_persist). */
#include "fw.h"
#include "sif.h"

#define NVARS 64
#define POOL 8192
#define NVRAM_SLOT 2

static char pool[POOL];
static uint32_t pool_used;
static char *vars[NVARS];
static uint32_t nvars;
static int persist;

void env_init(void)
{
	pool_used = 0;
	nvars = 0;
	persist = 0;
}

void env_persist(int on)
{
	persist = on;
}

static int find(const char *name)
{
	uint32_t i, n = (uint32_t)strlen(name);
	for (i = 0; i < nvars; i++)
		if (!strnicmp_(vars[i], name, n) && vars[i][n] == '=')
			return (int)i;
	return -1;
}

const char *env_get(const char *name)
{
	int i = find(name);
	return i < 0 ? 0 : strchr(vars[i], '=') + 1;
}

/* moves the live strings to the start of the pool */
static void compact(void)
{
	static char tmp[POOL];
	uint32_t i, used = 0;
	for (i = 0; i < nvars; i++) {
		uint32_t l = (uint32_t)strlen(vars[i]) + 1;
		memcpy(tmp + used, vars[i], l);
		vars[i] = pool + used;
		used += l;
	}
	memcpy(pool, tmp, used);
	pool_used = used;
}

static arc_status set(const char *name, const char *value)
{
	int i = find(name);
	uint32_t nl = (uint32_t)strlen(name), vl = value ? (uint32_t)strlen(value) : 0;
	char *s;
	if (i >= 0) {
		memmove(&vars[i], &vars[i + 1], (nvars - (uint32_t)i - 1) * sizeof(vars[0]));
		nvars--;
	}
	if (!value || !*value)
		return ESUCCESS;
	if (pool_used + nl + vl + 2 > POOL)
		compact();
	if (nvars >= NVARS || pool_used + nl + vl + 2 > POOL)
		return ENOSPC;
	s = pool + pool_used;
	memcpy(s, name, nl);
	s[nl] = '=';
	memcpy(s + nl + 1, value, vl);
	s[nl + 1 + vl] = 0;
	pool_used += nl + vl + 2;
	vars[nvars++] = s;
	return ESUCCESS;
}

int env_save(void)
{
	static char out[POOL + 2 * NVARS + 64];
	uint32_t i, n = 0;
	int r;
	for (i = 0; i < nvars; i++) {
		uint32_t l = (uint32_t)strlen(vars[i]);
		memcpy(out + n, vars[i], l);
		n += l;
		out[n++] = '\r';
		out[n++] = '\n';
	}
	r = br_put(NVRAM_SLOT, out, n);
	sio_printf("ARC: env: %u variables (%u bytes) written to the NVRAM file: %s\n", nvars, n, r ? "FAILED" : "ok");
	return r;
}

arc_status env_set(const char *name, const char *value)
{
	arc_status s = set(name, value);
	if (!s && persist)
		env_save();
	return s;
}

/* lines "NAME=value"; '#' starts a comment line */
void env_load(const char *text, uint32_t len)
{
	uint32_t i = 0;
	while (i < len) {
		char line[512], *eq;
		uint32_t n = 0;
		while (i < len && text[i] != '\n' && text[i] != '\r') {
			if (n < sizeof(line) - 1)
				line[n++] = text[i];
			i++;
		}
		while (i < len && (text[i] == '\n' || text[i] == '\r'))
			i++;
		while (n && (line[n - 1] == ' ' || line[n - 1] == '\t'))
			n--;
		line[n] = 0;
		if (!n || line[0] == '#')
			continue;
		eq = strchr(line, '=');
		if (!eq)
			continue;
		*eq = 0;
		set(line, eq + 1);
	}
}

uint32_t env_envp(uint32_t *vec, uint32_t max)
{
	uint32_t i;
	for (i = 0; i < nvars && i < max; i++)
		vec[i] = U32(vars[i]);
	return i;
}
