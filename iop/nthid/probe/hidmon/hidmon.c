/* hidmon.irx: probe helper. Calls the nthid API (static import, as ntbridge will) for the EE
 * probe over one SIF RPC server. HM_DYNAMIC checks the run-time lookup path too. */
#include <irx.h>
#include <loadcore.h>
#include <sifcmd.h>
#include <stdio.h>
#include <sysclib.h>
#include <thbase.h>
#include "../../nthid.h"
#include "hidmon.h"

IRX_ID("hidmon", 1, 1);

static unsigned char buf[2048] __attribute__((aligned(64)));
static SifRpcDataQueue_t qd;
static SifRpcServerData_t sd;

static void *rpc(int fno, void *b, int size)
{
	unsigned int *u = b;
	(void)size;
	switch (fno) {
	case HM_INFO:
		nthid_get_info((struct nthid_info *)b);
		break;
	case HM_POLL: {
		struct hm_poll *p = b;
		memset(p, 0, sizeof(*p));
		p->nkeys = (unsigned int)nthid_kbd_read(p->keys, HM_MAXKEYS);
		p->changed = (unsigned int)nthid_mouse_read(&p->dx, &p->dy, &p->wheel, &p->buttons);
		p->lib = 1;
		break;
	}
	case HM_SETLEDS:
		nthid_kbd_setleds(u[0]);
		break;
	case HM_SETMODE:
		nthid_set_mode((int)u[0]);
		break;
	case HM_NAME: {
		unsigned int dev = u[0];
		memset(b, 0, 64);
		nthid_get_name(dev, (char *)b, 64);
		break;
	}
	case HM_DYNAMIC: {
		static iop_library_t lib;
		static struct nthid_info info;
		struct hm_dyn *r = b;
		void **x;
		memset(&lib, 0, sizeof(lib));
		lib.version = 0x0101;
		strncpy(lib.name, "nthid", sizeof(lib.name));
		x = QueryLibraryEntryTable(&lib);
		memset(r, 0, sizeof(*r));
		if (x) {
			r->found = 1;
			r->nif = (unsigned int)((int (*)(struct nthid_info *))x[NTHID_X_GET_INFO])(&info);
			r->version = info.version;
		}
		break;
	}
	}
	return b;
}

static void server(void *arg)
{
	(void)arg;
	sceSifInitRpc(0);
	sceSifSetRpcQueue(&qd, GetThreadId());
	sceSifRegisterRpc(&sd, HIDMON_SID, rpc, buf, NULL, NULL, &qd);
	sceSifRpcLoop(&qd);
}

int _start(int argc, char *argv[])
{
	iop_thread_t t;
	int id;
	(void)argc;
	(void)argv;
	t.attr = TH_C;
	t.option = 0;
	t.thread = server;
	t.stacksize = 0x1000;
	t.priority = 0x28;
	id = CreateThread(&t);
	if (id <= 0)
		return MODULE_NO_RESIDENT_END;
	StartThread(id, NULL);
	printf("hidmon: RPC server %08x\n", HIDMON_SID);
	return MODULE_RESIDENT_END;
}
