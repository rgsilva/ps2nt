/* Host test of the usbd hub state machine (hub.c, hub_resets.c of build/src) against a simulated
 * 4-port hub. usbd's other parts are stubs: control and interrupt transfers go to the hub model,
 * timers run in simulated milliseconds, "enumeration" of a reset device is one timer.
 *   build/hubsim        all scenarios; exit 1 if one fails */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
#define __USBDPRIV_H__
#define USE_GP_REGISTER 0
#define dbg_printf(a...) (void)0
#define usbd_log(a...) logf_("usbd: " a)
#define BIT(x) (((u32)1) << (x))
#define PORT_CONNECTION 0
#define PORT_ENABLE 1
#define PORT_SUSPEND 2
#define PORT_OVER_CURRENT 3
#define PORT_RESET 4
#define PORT_POWER 8
#define PORT_LOW_SPEED 9
#define C_PORT_CONNECTION 16
#define C_PORT_ENABLE 17
#define C_PORT_SUSPEND 18
#define C_PORT_OVER_CURRENT 19
#define C_PORT_RESET 20
#define C_HUB_LOCAL_POWER 0
#define C_HUB_OVER_CURRENT 1
#define C_PORT_FLAGS (BIT(C_PORT_CONNECTION) | BIT(C_PORT_ENABLE) | BIT(C_PORT_SUSPEND) | BIT(C_PORT_OVER_CURRENT) | BIT(C_PORT_RESET))
#define DEVICE_NOTCONNECTED 1
#define DEVICE_CONNECTED 3
#define DEVICE_RESETDELAYED 4
#define DEVICE_RESETPENDING 5
#define DEVICE_RESETCOMPLETE 6
#define DEVICE_FETCHINGDESCRIPTOR 7
#define DEVICE_READY 8
#define USB_RC_OK 0
#define USB_RC_STALL 4
#define USB_RC_ABORTED 0x122
#define USB_DIR_OUT 0
#define USB_DIR_IN 0x80
#define USB_RT_HUB 0x20
#define USB_RT_PORT 0x23
#define USB_RECIP_DEVICE 0
#define USB_REQ_GET_STATUS 0
#define USB_REQ_CLEAR_FEATURE 1
#define USB_REQ_SET_FEATURE 3
#define USB_REQ_GET_DESCRIPTOR 6
#define USB_REQ_SET_CONFIGURATION 9
#define USB_DT_DEVICE 1
#define USB_DT_CONFIG 2
#define USB_DT_INTERFACE 4
#define USB_DT_ENDPOINT 5
#define USB_DT_HUB 0x29
#define USB_CLASS_HUB 9
#define USB_ENDPOINT_DIR_MASK 0x80
#define USB_ENDPOINT_XFERTYPE_MASK 3
#define USB_ENDPOINT_XFER_INT 3

static void logf_(const char *f, ...)
{
	va_list ap;
	va_start(ap, f);
	vprintf(f, ap);
	va_end(ap);
}

typedef void (*TimerCallback)(void *arg);
typedef struct _timerCbStruct {
	u32 m_isActive;
	int due;
	struct _timerCbStruct *m_prev, *m_next;
	TimerCallback m_callbackProc;
	void *m_callbackArg;
} UsbdTimerCbStruct_t;
struct _device;
typedef struct _endpoint {
	struct _device *m_correspDevice;
	int interrupt;
} UsbdEndpoint_t;
typedef struct _ioRequest {
	u32 m_busyFlag;
	int m_resultCode;
	void *m_userCallbackArg;
	UsbdEndpoint_t *m_correspEndpoint;
	void (*cb)(struct _ioRequest *);
	void *data;
	int len, due;
	u8 type, req;
	u16 value, index;
} UsbdIoRequest_t;
typedef struct _device {
	struct _device *m_next, *m_prev, *m_parent, *m_childListStart, *m_childListEnd;
	UsbdEndpoint_t *m_endpointListStart;
	u32 m_deviceStatus;
	int m_id;
	u32 m_attachedToPortNo;
	u8 m_resetFlag;
	u32 m_magicPowerValue;
	void *m_privDataField;
	int m_isLowSpeedDevice;
	UsbdTimerCbStruct_t m_timer;
	void *m_devDriver;
} UsbdDevice_t;
typedef struct {
	u8 bLength, bDescriptorType, bNbrPorts, wHubCharacteristicsLb, wHubCharacteristicsHb, bPwrOn2PwrGood,
		bHubContrCurrent, deviceRemovable[32];
} UsbHubDescriptor;
typedef struct { u8 bLength, bDescriptorType; u16 wTotalLength; u8 bNumInterfaces, bConfigurationValue, iConfiguration, bmAttributes, maxPower; } UsbConfigDescriptor;
typedef struct { u8 bLength, bDescriptorType, bInterfaceNumber, bAlternateSetting, bNumEndpoints, c, s, p, i; } UsbInterfaceDescriptor;
typedef struct { u8 bLength, bDescriptorType, bEndpointAddress, bmAttributes, l, h, bInterval; } UsbEndpointDescriptor;
typedef struct { u8 bLength, bDescriptorType; u16 bcdUSB; u8 bDeviceClass, sc, pr, mps; u16 v, p, d; u8 a, b, c, bNumConfigurations; } UsbDeviceDescriptor;
typedef struct _usbHub {
	struct _usbHub *m_next;
	u32 m_curAllocatedCount;
	UsbdDevice_t *m_dev;
	UsbdEndpoint_t *m_controlEp, *m_statusChangeEp;
	UsbdIoRequest_t m_controlIoReq, m_statusIoReq;
	u32 m_maxPower, m_isSelfPowered;
	UsbHubDescriptor m_desc;
	UsbdTimerCbStruct_t m_retryTimer;
	u32 m_numChildDevices, m_portCounter, m_hubStatusCounter;
	u16 m_hubStatus, m_hubStatusChange;
	u32 m_portStatusChange;
	u8 m_statusChangeInfo[8];
	u32 m_scanMask, m_errors;
} UsbdUsbHub_t;
typedef struct {
	void *next, *prev;
	const char *name;
	int (*probe)(int), (*connect)(int), (*disconnect)(int);
	u32 r1, r2, r3, r4, r5;
	void *gp;
} sceUsbdLddOps;
static struct { u32 HcRhPortStatus[2]; } ohci;
static struct {
	u32 m_delayResets;
	UsbdDevice_t *m_deviceTreeRoot;
	typeof(ohci) *m_ohciRegs;
} pool = {0, 0, &ohci}, *memPool = &pool;
static struct { int m_maxPortsPerHub, m_maxHubDevices, m_allocatedSize_unused; } usbConfig = {8, 8, 0};

static int now;
#define MAXT 64
static UsbdTimerCbStruct_t *timers[MAXT];
static UsbdIoRequest_t *ctl[MAXT];
static UsbdIoRequest_t *intr;

static int addTimerCallback(UsbdTimerCbStruct_t *t, TimerCallback fn, void *arg, int delay)
{
	int i;
	if (t->m_isActive)
		return -1;
	t->m_isActive = 1;
	t->m_callbackProc = fn;
	t->m_callbackArg = arg;
	t->due = now + (delay > 0 ? delay : 1);
	for (i = 0; i < MAXT; i++)
		if (!timers[i]) {
			timers[i] = t;
			return 0;
		}
	abort();
}

static int cancelTimerCallback(UsbdTimerCbStruct_t *t)
{
	int i;
	if (!t->m_isActive)
		return -1;
	for (i = 0; i < MAXT; i++)
		if (timers[i] == t)
			timers[i] = 0;
	t->m_isActive = 0;
	return 0;
}

static void *AllocSysMemoryWrap(int n) { return calloc(1, (size_t)n); }
static void FreeSysMemoryWrap(void *p) { free(p); }
#define bcopy(s, d, n) memmove((d), (s), (size_t)(n))
#define bzero(p, n) memset((p), 0, (size_t)(n))
static int doRegisterDriver(sceUsbdLddOps *d, void *gp) { (void)d; (void)gp; return 0; }
static int doUnregisterDriver(sceUsbdLddOps *d) { (void)d; return 0; }
static UsbdDevice_t devs[16];
static int ndev;
static UsbdDevice_t *fetchDeviceById(int id) { return id >= 0 && id < ndev ? &devs[id] : 0; }
static void *doGetDeviceStaticDescriptor(int id, void *d, u8 t) { (void)id; (void)d; (void)t; return 0; }
static UsbdEndpoint_t *doOpenEndpoint(UsbdDevice_t *d, const UsbEndpointDescriptor *e, u32 a) { (void)d; (void)e; (void)a; return 0; }
static UsbdEndpoint_t anyEp;
static UsbdEndpoint_t *openDeviceEndpoint(UsbdDevice_t *d, const UsbEndpointDescriptor *e, u32 a) { (void)d; (void)e; (void)a; return &anyEp; }

static UsbdDevice_t *attachChildDevice(UsbdDevice_t *parent, u32 port)
{
	UsbdDevice_t *n = &devs[ndev];
	memset(n, 0, sizeof(*n));
	n->m_id = ndev++;
	n->m_deviceStatus = DEVICE_NOTCONNECTED;
	n->m_parent = parent;
	n->m_attachedToPortNo = port;
	if (parent) {
		n->m_prev = parent->m_childListEnd;
		if (parent->m_childListEnd)
			parent->m_childListEnd->m_next = n;
		else
			parent->m_childListStart = n;
		parent->m_childListEnd = n;
	}
	return n;
}

int checkDelayedResets(UsbdDevice_t *dev);
void hubResetDevice(UsbdDevice_t *dev);
void hubResetDevicePort(UsbdDevice_t *dev);
void handleRhsc(void);
void usbdRebootInner(void);
int initHubDriver(void);
void deinitHubDriver(void);
static void removeEndpoints(UsbdDevice_t *d) { (void)d; }

static void flushPort(UsbdDevice_t *dev)
{
	if (dev->m_deviceStatus != DEVICE_NOTCONNECTED) {
		dev->m_deviceStatus = DEVICE_NOTCONNECTED;
		if (dev->m_timer.m_isActive)
			cancelTimerCallback(&dev->m_timer);
		removeEndpoints(dev);
	}
	if (dev->m_resetFlag)
		checkDelayedResets(dev);
}

/* ---- hub model ---- */
static struct {
	u32 st, ch;          /* wPortStatus, wPortChange */
	int present;         /* a device is plugged in */
	int reset_fail;      /* SET_FEATURE(PORT_RESET) answers STALL this many times */
	int enumerated, enum_t, resets;
} hp[5];
static int enum_order[8], n_enum;

static UsbdTimerCbStruct_t enumT[16];

static void enumDone(void *arg)
{
	UsbdDevice_t *d = arg;
	d->m_deviceStatus = DEVICE_READY;
	hp[d->m_attachedToPortNo].enumerated++;
	hp[d->m_attachedToPortNo].enum_t = now;
	enum_order[n_enum++] = (int)d->m_attachedToPortNo;
	logf_("sim %5d ms: port %u enumerated\n", now, d->m_attachedToPortNo);
	checkDelayedResets(d);
}

static int hubTimedSetFuncAddress(UsbdDevice_t *dev)
{
	if (!(hp[dev->m_attachedToPortNo].st & 1) || !(hp[dev->m_attachedToPortNo].st & 2))
		logf_("sim %5d ms: SET_ADDRESS for port %u, which has no enabled device\n", now, dev->m_attachedToPortNo);
	addTimerCallback(&enumT[dev->m_id], enumDone, dev, 30);
	return 0;
}

static void hub_reset_done(int p)
{
	if (hp[p].present)
		hp[p].st |= 2;
	hp[p].st &= ~BIT(PORT_RESET);
	hp[p].ch |= BIT(C_PORT_RESET - 16);
}
static int reset_due[5];

static int attachIoReqToEndpoint(UsbdEndpoint_t *ep, UsbdIoRequest_t *req, void *data, int len, void *cb)
{
	req->m_busyFlag = 1;
	req->data = data;
	req->len = len;
	req->cb = (void (*)(UsbdIoRequest_t *))cb;
	if (ep->interrupt) {
		intr = req;
	} else {
		int i;
		req->due = now + 1;
		for (i = 0; i < MAXT && ctl[i]; i++)
			;
		ctl[i] = req;
	}
	return 0;
}

static int doControlTransfer(UsbdEndpoint_t *ep, UsbdIoRequest_t *req, u8 type, u8 request, u16 value, u16 index,
			     u16 len, void *data, void *cb)
{
	if (req->m_busyFlag)
		return 0x121;
	req->type = type;
	req->req = request;
	req->value = value;
	req->index = index;
	return attachIoReqToEndpoint(ep, req, data, len, cb);
}

/* executes a control request on the hub model; returns the USB result */
static int n_getstatus;
static int hub_exec(UsbdIoRequest_t *r)
{
	int p = r->index;
	if (r->req == USB_REQ_GET_STATUS)
		n_getstatus++;
	if (r->type == (USB_DIR_IN | USB_RT_PORT) && r->req == USB_REQ_GET_STATUS) {
		u32 v = hp[p].st | hp[p].ch << 16;
		memcpy(r->data, &v, 4);
		return 0;
	}
	if (r->type == (USB_DIR_IN | USB_RT_HUB) && r->req == USB_REQ_GET_STATUS) {
		memset(r->data, 0, 4);
		return 0;
	}
	if (r->type == (USB_DIR_OUT | USB_RT_PORT) && r->req == USB_REQ_CLEAR_FEATURE) {
		if (r->value >= 16)
			hp[p].ch &= ~BIT(r->value - 16);
		return 0;
	}
	if (r->type == (USB_DIR_OUT | USB_RT_PORT) && r->req == USB_REQ_SET_FEATURE && r->value == PORT_POWER) {
		if (!(hp[p].st & BIT(PORT_POWER))) {
			hp[p].st |= BIT(PORT_POWER);
			if (hp[p].present && !(hp[p].st & 1)) {
				hp[p].st |= 1;
				hp[p].ch |= 1;
			}
		}
		return 0;
	}
	if (r->type == (USB_DIR_OUT | USB_RT_PORT) && r->req == USB_REQ_SET_FEATURE && r->value == PORT_RESET) {
		hp[p].resets++;
		logf_("sim %5d ms: PORT_RESET port %d%s\n", now, p, hp[p].reset_fail ? " (answered STALL)" : "");
		if (hp[p].reset_fail) {
			hp[p].reset_fail--;
			return USB_RC_STALL;
		}
		hp[p].st |= BIT(PORT_RESET);
		reset_due[p] = now + 10;
		return 0;
	}
	return 0;
}

static void step(void)
{
	int i, p;
	UsbdIoRequest_t *r;
	now++;
	for (p = 1; p <= 4; p++)
		if (reset_due[p] && reset_due[p] <= now) {
			reset_due[p] = 0;
			hub_reset_done(p);
		}
	for (i = 0; i < MAXT; i++)
		if (timers[i] && timers[i]->due <= now) {
			UsbdTimerCbStruct_t *t = timers[i];
			timers[i] = 0;
			t->m_isActive = 0;
			t->m_callbackProc(t->m_callbackArg);
		}
	for (i = 0; i < MAXT; i++)
		if ((r = ctl[i]) && r->due <= now) {
			ctl[i] = 0;
			r->m_resultCode = hub_exec(r);
			r->m_busyFlag = 0;
			r->cb(r);
		}
	if ((r = intr)) {
		u8 map = 0;
		for (p = 1; p <= 4; p++)
			if (hp[p].ch)
				map |= (u8)(1u << p);
		if (map) {
			intr = 0;
			memset(r->data, 0, (size_t)r->len);
			((u8 *)r->data)[0] = map;
			r->m_resultCode = 0;
			r->m_busyFlag = 0;
			r->cb(r);
		}
	}
}

#include "hub.c"
#include "hub_resets.c"

static UsbdUsbHub_t *setup(void)
{
	static UsbdEndpoint_t ctlEp, intEp;
	UsbdDevice_t *root, *hubdev;
	UsbdUsbHub_t *h;
	root = attachChildDevice(0, 0);
	memPool->m_deviceTreeRoot = root;
	hubdev = attachChildDevice(root, 1);
	attachChildDevice(root, 2);
	hubdev->m_deviceStatus = DEVICE_READY;
	initHubDriver();
	h = allocHubBuffer();
	hubdev->m_privDataField = h;
	h->m_dev = hubdev;
	ctlEp.m_correspDevice = hubdev;
	intEp.m_correspDevice = hubdev;
	intEp.interrupt = 1;
	h->m_controlEp = &ctlEp;
	h->m_statusChangeEp = &intEp;
	h->m_statusIoReq.m_userCallbackArg = h;
	h->m_controlIoReq.m_userCallbackArg = h;
	h->m_desc.bDescriptorType = USB_DT_HUB;
	h->m_desc.bNbrPorts = 4;
	h->m_desc.bPwrOn2PwrGood = 50;
	h->m_controlIoReq.m_resultCode = 0;
	hubCheckDeviceDesc(&h->m_controlIoReq);
	return h;
}

/* scenario: initial port state, then run; returns 0 if the expectation holds */
static int scenario(int n)
{
	int p, ok = 1, t;
	memset(hp, 0, sizeof(hp));
	switch (n) {
	case 1: /* stick on port 4, connected and powered before (no connect change: the earlier stack
		   cleared it; the hub keeps port power over its reset) */
		hp[4].present = 1;
		hp[4].st = 1 | BIT(PORT_POWER);
		break;
	case 2: /* stick on port 1, connect change pending (a hub that reports it) */
		hp[1].present = 1;
		hp[1].st = 1 | BIT(PORT_POWER);
		hp[1].ch = 1;
		break;
	case 3: /* two devices connected before, no change: ports 2 and 4 */
		hp[2].present = hp[4].present = 1;
		hp[2].st = hp[4].st = 1 | BIT(PORT_POWER);
		break;
	case 4: /* port 3: first PORT_RESET request answered STALL, the second works */
		hp[3].present = 1;
		hp[3].st = 1 | BIT(PORT_POWER);
		hp[3].ch = 1;
		hp[3].reset_fail = 1;
		break;
	case 5: /* nothing at start, a device plugged into port 2 at 3 s */
		break;
	case 6: /* stick on port 4 of 4 with its connect change pending (the console's layout) */
		hp[4].present = 1;
		hp[4].st = 1 | BIT(PORT_POWER);
		hp[4].ch = 1;
		break;
	}
	setup();
	for (t = 0; t < 8000; t++) {
		if (n == 5 && now == 3000) {
			hp[2].present = 1;
			hp[2].st |= 1;
			hp[2].ch |= 1;
		}
		step();
	}
	printf("scenario %d: enumerated ports:", n);
	for (p = 1; p <= 4; p++)
		if (hp[p].enumerated)
			printf(" %d (at %d ms, %d resets)", p, hp[p].enum_t, hp[p].resets);
	printf("; port states:");
	for (p = 1; p <= 4; p++)
		printf(" %d:%s", p, !(hp[p].st & 1) ? "-" : (hp[p].st & 2) ? "enabled" : "conn,not enabled");
	printf("; reset lock %u; %d GET_STATUS requests\n", memPool->m_delayResets, n_getstatus);
	for (p = 1; p <= 4; p++)
		if (hp[p].present && hp[p].enumerated != 1)
			ok = 0;
	if (memPool->m_delayResets)
		ok = 0;
	printf("scenario %d: %s\n", n, ok ? "PASS" : "FAIL");
	return ok ? 0 : 1;
}

int main(void)
{
	static const char *const what[] = {"", "device connected before usbd, no change bit, last port",
		"connect change pending, port 1", "two devices connected before (ports 2, 4)",
		"first port reset request fails", "device plugged in later", "connect change pending, port 4 of 4"};
	int n, fails = 0;
	setvbuf(stdout, 0, _IONBF, 0);
	for (n = 1; n <= 6; n++) {
		pid_t pid;
		int st;
		printf("--- scenario %d: %s\n", n, what[n]);
		pid = fork();
		if (pid == 0)
			_exit(scenario(n));
		waitpid(pid, &st, 0);
		if (!WIFEXITED(st) || WEXITSTATUS(st))
			fails++;
	}
	printf("hubsim: %d of 6 scenarios failed\n", fails);
	return fails ? 1 : 0;
}
