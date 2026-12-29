/* flushtest DIR SECONDS: SYNCHRONIZE CACHE commands (IOCTL_SCSI_PASS_THROUGH to the boot disk) in one
   thread while two others write, read back and compare files in DIR without the file cache (the
   flushes start after their first pass). The last line is "flushtest: N bad". */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#pragma pack(push, 4)
typedef struct {
	unsigned short length;
	unsigned char scsi_status, path, target, lun, cdblen, senselen, datain;
	DWORD datalen, timeout, dataoff, senseoff;
	unsigned char cdb[16], sense[32];
} SPT;
#pragma pack(pop)
DWORD SetFilePointer(HANDLE, LONG, LONG *, DWORD);
#define IOCTL_SPT 0x4d004u
#define BS 32768
#define NBLK 24

static volatile int stop;
static volatile LONG warm; /* workers that ended a pass: all code pages are in memory */
static volatile LONG flushes, flush_err, wr, rd, bad;
static DWORD flush_max;
static char dir[128];

static DWORD flusher(void *a)
{
	HANDLE h = CreateFileA("\\\\.\\PhysicalDrive0", GENERIC_READ | GENERIC_WRITE, 3, NULL, 3, 0, NULL);
	SPT s;
	DWORD n, t;
	(void)a;
	if (h == (HANDLE)-1) {
		printf("PhysicalDrive0: error %lu\n", (unsigned long)GetLastError());
		bad++;
		return 1;
	}
	while (!stop) {
		memset(&s, 0, sizeof(s));
		s.length = 44;
		s.cdblen = 10;
		s.senselen = 32;
		s.senseoff = 44;
		s.datain = 2; /* no data */
		s.timeout = 60;
		s.cdb[0] = 0x35;
		t = GetTickCount();
		if (!DeviceIoControl(h, IOCTL_SPT, &s, sizeof(s), &s, sizeof(s), &n, NULL) || s.scsi_status) {
			if (flush_err++ < 5)
				printf("flush: error %lu, SCSI status %x, sense %x %x\n", (unsigned long)GetLastError(),
				       s.scsi_status, s.sense[2], s.sense[12]);
		}
		t = GetTickCount() - t;
		if (t > flush_max)
			flush_max = t;
		flushes++;
		while (warm < 2 && !stop)
			Sleep(100);
	}
	CloseHandle(h);
	return 0;
}

static void pattern(DWORD *b, DWORD seed)
{
	DWORD i;
	for (i = 0; i < BS / 4; i++)
		b[i] = seed ^ (i * 0x9e3779b9u);
}

static DWORD worker(void *a)
{
	int id = (int)a;
	char name[160];
	DWORD *w = VirtualAlloc(NULL, BS, MEM_COMMIT, PAGE_READWRITE), *r = VirtualAlloc(NULL, BS, MEM_COMMIT, PAGE_READWRITE);
	DWORD n, k, pass;
	for (pass = 0; !stop; pass++) {
		HANDLE h;
		sprintf(name, "%s\\ft%d%lu.dat", dir, id, (unsigned long)(pass & 1));
		/* NO_BUFFERING | WRITE_THROUGH */
		h = CreateFileA(name, GENERIC_READ | GENERIC_WRITE, 0, NULL, 2, 0xa0000000u, NULL);
		if (h == (HANDLE)-1) {
			printf("%s: error %lu\n", name, (unsigned long)GetLastError());
			bad++;
			return 1;
		}
		for (k = 0; k < NBLK; k++, wr++) {
			pattern(w, pass << 16 | id << 12 | k);
			if (!WriteFile(h, w, BS, &n, NULL) || n != BS) {
				printf("%s: write error %lu\n", name, (unsigned long)GetLastError());
				bad++;
			}
		}
		SetFilePointer(h, 0, NULL, 0);
		for (k = 0; k < NBLK; k++, rd++) {
			pattern(w, pass << 16 | id << 12 | k);
			memset(r, 0x5a, BS);
			if (!ReadFile(h, r, BS, &n, NULL) || n != BS || memcmp(w, r, BS)) {
				DWORD i;
				for (i = 0; i < BS / 4 - 1 && w[i] == r[i]; i++)
					;
				if (bad++ < 10)
					printf("%s: pass %lu block %lu: wrong data at word %lu: %08lx, want %08lx\n", name,
					       (unsigned long)pass, (unsigned long)k, (unsigned long)i,
					       (unsigned long)r[i], (unsigned long)w[i]);
			}
		}
		CloseHandle(h);
		if (!pass)
			warm++;
	}
	return 0;
}

void OutputDebugStringA(LPCSTR);

int main(int argc, char **argv)
{
	char end[80];
	HANDLE t[3];
	DWORD id, t0 = GetTickCount(), secs = argc > 2 ? (DWORD)atoi(argv[2]) : 30;
	int k;
	strncpy(dir, argc > 1 ? argv[1] : ".", sizeof(dir) - 1);
	printf("flushtest: %s, %lu s\n", dir, (unsigned long)secs);
	fflush(stdout);
	t[0] = CreateThread(NULL, 0, flusher, NULL, 0, &id);
	t[1] = CreateThread(NULL, 0, worker, (void *)1, 0, &id);
	t[2] = CreateThread(NULL, 0, worker, (void *)2, 0, &id);
	while (GetTickCount() - t0 < secs * 1000) {
		Sleep(5000);
		printf("%lu s: %ld flushes, %ld writes, %ld reads, %ld bad\n", (unsigned long)(GetTickCount() - t0) / 1000,
		       flushes, wr, rd, bad);
		fflush(stdout);
	}
	stop = 1;
	for (k = 0; k < 3; k++)
		if (WaitForSingleObject(t[k], 60000)) {
			printf("thread %d does not end\n", k);
			bad++;
		}
	printf("%ld flushes (%ld errors, longest %lu ms), %ld writes, %ld reads of %u bytes\n", flushes, flush_err,
	       (unsigned long)flush_max, wr, rd, BS);
	sprintf(end, "flushtest: %ld bad\n", bad + flush_err);
	OutputDebugStringA(end); /* shows in the firmware log as "NT| " */
	fputs(end, stdout);
	return bad + flush_err != 0;
}
