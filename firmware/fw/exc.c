/* Exception vectors for the firmware/loader phase: r59emu first, then the firmware panic. */
#include "fw.h"
#include "../../emu/r59emu.h"

struct exc_frame {
	uint64_t gpr[32];
	uint64_t hi, lo;
	uint32_t epc, cause, status, badv, errorepc, vec, entryhi, pad;
};

extern struct r59emu_frame r59emu_frame0;
extern uint32_t r59emu_next;
extern void r59emu_vector(void);
extern void exc_save(void);
extern void emu_next(void);

struct exc_frame exc_frame __attribute__((aligned(16)));
struct r59emu_state fw_emu_state;
extern int fw_ntmode;
int nt_mem_check(uint32_t va, unsigned size, int store);
static int panicking;

static const char *const exc_name[32] = {
	"Int", "Mod", "TLBL", "TLBS", "AdEL", "AdES", "IBE", "DBE", "Sys", "Bp", "RI", "CpU", "Ov", "Tr",
	"14", "FPE", "16", "17", "18", "19", "20", "21", "22", "WATCH", "24", "25", "26", "27", "28", "29", "30",
	"31",
};

static const char *const regname[32] = {
	"zr", "at", "v0", "v1", "a0", "a1", "a2", "a3", "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7",
	"s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7", "t8", "t9", "k0", "k1", "gp", "sp", "s8", "ra",
};

static int va_ok(uint32_t va, unsigned size)
{
	return (va & 0xc0000000u) == 0x80000000u && PHYS(va) + size <= PS2_RAM_SIZE;
}

/* NT mode (after nt_install): nt_mem_check probes mapped addresses (nt.c) */
static int mem_check(uint32_t va, unsigned size, int store)
{
	if (fw_ntmode)
		return nt_mem_check(va, size, store);
	return va_ok(va, size) ? 0 : (store ? R59EMU_EXC_ADES : R59EMU_EXC_ADEL);
}

int r59emu_fetch(struct r59emu_frame *f, uint32_t va, uint32_t *insn)
{
	int r;
	(void)f;
	if ((r = mem_check(va, 4, 0)))
		return r;
	*insn = *(volatile uint32_t *)PTR(va);
	return 0;
}

int r59emu_load(struct r59emu_frame *f, uint32_t va, unsigned size, uint64_t *val)
{
	int r;
	(void)f;
	if ((r = mem_check(va, size, 0)))
		return r;
	switch (size) {
	case 1: *val = *(volatile uint8_t *)PTR(va); break;
	case 2: *val = *(volatile uint16_t *)PTR(va); break;
	case 4: *val = *(volatile uint32_t *)PTR(va); break;
	default: *val = *(volatile uint64_t *)PTR(va); break;
	}
	return 0;
}

int r59emu_store(struct r59emu_frame *f, uint32_t va, unsigned size, uint64_t val)
{
	int r;
	(void)f;
	if ((r = mem_check(va, size, 1)))
		return r;
	switch (size) {
	case 1: *(volatile uint8_t *)PTR(va) = (uint8_t)val; break;
	case 2: *(volatile uint16_t *)PTR(va) = (uint16_t)val; break;
	case 4: *(volatile uint32_t *)PTR(va) = (uint32_t)val; break;
	default: *(volatile uint64_t *)PTR(va) = val; break;
	}
	return 0;
}

static void put_vec(uint32_t off, uint32_t target)
{
	volatile uint32_t *v = PTR(KSEG1(off));
	v[0] = 0x3c1a0000u | ((target + 0x8000u) >> 16); /* lui k0, %hi(target) */
	v[1] = 0x275a0000u | (target & 0xffffu);         /* addiu k0, k0, %lo(target) */
	v[2] = 0x03400008u;                              /* jr k0 */
	v[3] = 0x341b0000u | off;                        /* ori k1, zero, off */
}

void exc_init(void)
{
	memset(&fw_emu_state, 0, sizeof(fw_emu_state));
	r59emu_frame0.st = &fw_emu_state;
	r59emu_frame0.fpu = 0;
	memset(r59fast_area, 0, sizeof(r59fast_area));
	r59fast_area[R59FAST_ST / 4] = U32(&fw_emu_state);
	r59emu_next = U32(emu_next);
	flush_all(); /* D cache written back before the kseg1 stores */
	put_vec(0x000, U32(exc_save));
	put_vec(0x080, U32(exc_save));
	put_vec(0x100, U32(exc_save));
	put_vec(0x180, U32(r59emu_vector));
	put_vec(0x200, U32(exc_save));
	flush_all();
}

uint32_t exc_emulated(void)
{
	static const uint8_t c[][2] = R59FAST_COUNTERS;
	uint32_t i, n = fw_emu_state.count;
	for (i = 0; i < sizeof(c) / sizeof(c[0]); i++)
		n += r59fast_area[c[i][0] / 4] + r59fast_area[c[i][0] / 4 + 1];
	return n;
}

static void sym(char *buf, size_t n, uint32_t a)
{
	uint32_t off;
	const char *s = sym_lookup(a, &off);
	if (s)
		snprintf_(buf, n, " [%s+0x%x]", s, off);
	else
		buf[0] = 0;
}

void exc_panic(struct exc_frame *f)
{
	char b1[80], b2[80];
	uint32_t code = (f->cause >> 2) & 31, i, insn = 0;
	if (panicking++)
		for (;;)
			;
	sym(b1, sizeof(b1), f->epc);
	sym(b2, sizeof(b2), (uint32_t)f->gpr[31]);
	if (va_ok(f->epc, 4) && !(f->epc & 3))
		insn = *(volatile uint32_t *)PTR(f->epc);
	fw_printf("\x9b" "0m\r\n*** ARC firmware panic: vector %03x %s ***\r\n", f->vec,
		  f->vec == 0x180 || f->vec == 0x200 ? exc_name[code] : f->vec == 0 ? "TLB refill" : "level 2");
	sio_printf("ARC PANIC: vector %03x ExcCode %u (%s)%s EPC %08x insn %08x%s\n", f->vec, code, exc_name[code],
		   (f->cause & 0x80000000u) ? " BD" : "", f->epc, insn, b1);
	fw_printf("EPC %08x%s insn %08x\r\nCause %08x Status %08x BadVAddr %08x ErrorEPC %08x\r\n", f->epc, b1, insn,
		  f->cause, f->status, f->badv, f->errorepc);
	sio_printf("ARC PANIC: Cause %08x Status %08x BadVAddr %08x ErrorEPC %08x EntryHi %08x\n", f->cause,
		   f->status, f->badv, f->errorepc, f->entryhi);
	if (r59emu_frame0.result == R59EMU_RAISE && f->vec == 0x180) {
		fw_printf("r59emu: RAISE code %u badv %08x flags %x insn %08x\r\n", r59emu_frame0.raise_code,
			  r59emu_frame0.raise_badvaddr, r59emu_frame0.raise_flags, r59emu_frame0.insn);
		sio_printf("ARC PANIC: r59emu RAISE code %u badv %08x flags %x insn %08x\n", r59emu_frame0.raise_code,
			   r59emu_frame0.raise_badvaddr, r59emu_frame0.raise_flags, r59emu_frame0.insn);
	}
	for (i = 0; i < 32; i += 4) {
		fw_printf("%s %08x %s %08x %s %08x %s %08x\r\n", regname[i], (uint32_t)f->gpr[i], regname[i + 1],
			  (uint32_t)f->gpr[i + 1], regname[i + 2], (uint32_t)f->gpr[i + 2], regname[i + 3],
			  (uint32_t)f->gpr[i + 3]);
		sio_printf("ARC PANIC: %s %08x %s %08x %s %08x %s %08x\n", regname[i], (uint32_t)f->gpr[i],
			   regname[i + 1], (uint32_t)f->gpr[i + 1], regname[i + 2], (uint32_t)f->gpr[i + 2],
			   regname[i + 3], (uint32_t)f->gpr[i + 3]);
	}
	fw_printf("ra%s  hi %08x lo %08x  emulated %u\r\n", b2, (uint32_t)f->hi, (uint32_t)f->lo, fw_emu_state.count);
	sio_printf("ARC PANIC: ra%s hi %08x lo %08x emulated %u\n", b2, (uint32_t)f->hi, (uint32_t)f->lo,
		   fw_emu_state.count);
	fw_halt("panic");
}
