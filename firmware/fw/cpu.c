/* R5900 Config.BPE (bit 12, branch prediction). Stock NT code hits the short-loop erratum with
 * BPE=1, so the firmware clears it at every firmware start (takeover and ARC Reboot/Restart).
 * PS2BPE=1 (environment, or PS2NT.CFG through the launcher) sets it again before NT starts.
 * The clock tick checks it once a second and clears it if it came back. */
#include "fw.h"

#define CFG_BPE 0x1000u
#define GUARD_TICKS 100u
#define GUARD_LINES 10u

static uint32_t cfg_found, cfg_off, guard_on, guard_ticks, back_n, back_cfg;

uint32_t cpu_config_set(uint32_t v)
{
	uint32_t s = read_status(), r;
	write_status(s & ~1u);
	r = ((uint32_t(*)(uint32_t))PTR(KSEG1(PHYS(config_write))))(v);
	write_status(s);
	return r;
}

void cpu_bpe_off(void)
{
	cfg_found = read_config();
	cfg_off = cpu_config_set(cfg_found & ~CFG_BPE);
	guard_on = 0;
	guard_ticks = 0;
	back_n = 0;
}

void cpu_bpe_report(void)
{
	const char *e = env_get("PS2BPE");
	int on = e ? e[0] == '1' : (fw_bi.bflags & BI_F_BPE) != 0;
	fw_diag("cpu: Config %08x -> %08x (branch prediction %s)\r\n", cfg_found, cfg_off,
		(cfg_off & CFG_BPE) ? "still on: the write did not clear BPE" : "off");
	if (on) {
		uint32_t c = read_config(), r = cpu_config_set(c | CFG_BPE);
		fw_diag("cpu: Config %08x -> %08x (branch prediction on: PS2BPE=1)\r\n", c, r);
		return;
	}
	guard_on = !(cfg_off & CFG_BPE);
}

/* clock interrupt (EXL = 1) */
void cpu_tick(void)
{
	uint32_t c;
	if (!guard_on || ++guard_ticks < GUARD_TICKS)
		return;
	guard_ticks = 0;
	c = read_config();
	if (!(c & CFG_BPE))
		return;
	if (back_n++ < GUARD_LINES)
		sio_printf("cpu: Config.BPE came back (Config=%08x)\n", c);
	back_cfg = c;
	cpu_config_set(c & ~CFG_BPE);
}

void cpu_restart_note(void)
{
	if (back_n)
		fw_diag("cpu: Config.BPE came back %u times (last Config=%08x)\r\n", back_n, back_cfg);
}
