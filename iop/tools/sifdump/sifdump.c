/* sifdump: prints the SIF/DMAC state that the Sony EE kernel sets up, and the DMA chain that its
 * SifSetDma builds for EE -> IOP transfers. Reference data for the firmware's own SIF layer. */
#include <kernel.h>
#include <sifrpc.h>
#include <sifdma.h>
#include <iopheap.h>
#include <stdio.h>
#include <string.h>

#define R32(a) (*(volatile unsigned int *)((a) < 0xb0000000u ? (a) : ((a) - 0xa0000000u)))
#define K32(a) (*(volatile unsigned int *)((a) | 0x80000000u))

static unsigned char src[256] __attribute__((aligned(64)));

static void regs(const char *when)
{
	printf("SIFDUMP %s\n", when);
	printf("SIFDUMP sif MSCOM %08x SMCOM %08x MSFLG %08x SMFLG %08x CTRL %08x F260 %08x\n", R32(0xb000f200),
	       R32(0xb000f210), R32(0xb000f220), R32(0xb000f230), R32(0xb000f240), R32(0xb000f260));
	printf("SIFDUMP getreg 1 %08x 2 %08x 3 %08x 4 %08x sys0 %08x sys1 %08x sys2 %08x\n", SifGetReg(1), SifGetReg(2),
	       SifGetReg(3), SifGetReg(4), SifGetReg(0x80000000), SifGetReg(0x80000001), SifGetReg(0x80000002));
	printf("SIFDUMP D5 CHCR %08x MADR %08x QWC %08x TADR %08x\n", R32(0xb000c000), R32(0xb000c010), R32(0xb000c020),
	       R32(0xb000c030));
	printf("SIFDUMP D6 CHCR %08x MADR %08x QWC %08x TADR %08x\n", R32(0xb000c400), R32(0xb000c410), R32(0xb000c420),
	       R32(0xb000c430));
	printf("SIFDUMP D CTRL %08x STAT %08x PCR %08x SQWC %08x RBSR %08x RBOR %08x STADR %08x ENABLER %08x\n",
	       R32(0xb000e000), R32(0xb000e010), R32(0xb000e020), R32(0xb000e030), R32(0xb000e040), R32(0xb000e050),
	       R32(0xb000e060), R32(0xb000f520));
}

static unsigned int kbuf[40], kaddr;
static void kdump(unsigned int a, int n)
{
	int i;
	a &= ~15u;
	kaddr = a;
	for (i = 0; i < n * 4; i++)
		kbuf[i] = K32(a + 4 * i);
}
static unsigned int dbuf[24];
static void pdump(void)
{
	int i;
	for (i = 0; i < 3; i++)
		printf("SIFDUMP buf of tag %d (%08x): %08x %08x %08x %08x %08x %08x %08x %08x\n", i, kbuf[4 * i + 1], dbuf[8 * i], dbuf[8 * i + 1], dbuf[8 * i + 2], dbuf[8 * i + 3], dbuf[8 * i + 4], dbuf[8 * i + 5], dbuf[8 * i + 6], dbuf[8 * i + 7]);
	for (i = 0; i < 4; i++)
		printf("SIFDUMP mem %08x: %08x %08x %08x %08x\n", kaddr + 16 * i, kbuf[4 * i], kbuf[4 * i + 1], kbuf[4 * i + 2], kbuf[4 * i + 3]);
}

static void one(const char *name, void *iop, int n, const int *attr, const int *size)
{
	SifDmaTransfer_t t[4];
	unsigned int id, tadr, madr;
	int i;
	for (i = 0; i < n; i++) {
		t[i].src = src + 64 * i;
		t[i].dest = (char *)iop + 64 * i;
		t[i].size = size[i];
		t[i].attr = attr[i];
	}
	FlushCache(0);
	DI();
	id = SifSetDma(t, n);
	tadr = R32(0xb000c430);
	madr = R32(0xb000c410);
	EI();
	printf("SIFDUMP set %s id %08x tadr %08x madr %08x chcr %08x\n", name, id, tadr, madr, R32(0xb000c400));
	for (i = 0; i < 1000000 && SifDmaStat(id) >= 0; i++)
		;
	printf("SIFDUMP stat %d after %d polls\n", SifDmaStat(id), i);
	ee_kmode_enter();
	kdump(tadr, 4);
	{
		int k;
		for (k = 0; k < 3; k++) {
			unsigned int b = kbuf[4 * k + 1];
			int j;
			for (j = 0; j < 8; j++)
				dbuf[k * 8 + j] = K32(b + 4 * j);
		}
	}
	ee_kmode_exit();
	printf("SIFDUMP case %s: id %08x src %08x iop %08x, TADR at start %08x MADR %08x\n", name, id,
	       (unsigned)(unsigned long)src, (unsigned)(unsigned long)iop, tadr, madr);
	regs("after");
	pdump();
}

int main(void)
{
	static const int a1[] = {0}, s1[] = {32};
	static const int a2[] = {0, SIF_DMA_ERT}, s2[] = {20, 48};
	static const int a3[] = {SIF_DMA_INT_I}, s3[] = {16};
	void *iop;
	int i;
	SifInitRpc(0);
	SifInitIopHeap();
	for (i = 0; i < 256; i++)
		src[i] = (unsigned char)i;
	iop = SifAllocIopHeap(512);
	printf("SIFDUMP start, iop buffer %08x\n", (unsigned)(unsigned long)iop);
	regs("idle");
	one("single-32", iop, 1, a1, s1);
	one("two-20-48-ert", iop, 2, a2, s2);
	one("int_i-16", iop, 1, a3, s3);
	printf("SIFDUMP END\n");
	SleepThread();
	return 0;
}
