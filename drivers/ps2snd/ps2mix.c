/* ps2mix.dll: mixer driver (Drivers32 "mixer") for the wave device of ps2snd.sys (README.md).
 * One destination line "Volume Control" (speakers), no source lines, two controls: volume and mute.
 * The state is in ps2snd.sys (IOCTL_PS2SND_GET_MIX / SET_MIX). Open handles with a callback get
 * MM_MIXM_CONTROL_CHANGE from a thread that compares the change count of the driver: at once for a
 * change of this process, after at most POLL_MS for a change of another one. */
#include <mmddk.h>
#include <string.h>
#include <stdlib.h>
#include "ps2mix.h"

#define POLL_MS 250

enum { ID_VOLUME, ID_MUTE, CONTROLS };

typedef struct client {
	struct client *next;
	MIXEROPENDESC desc;
	DWORD flags;
} CLIENT;

/* the names of the wave device: winmm finds the mixer of a wave device by them */
static const WCHAR wave_name[] = L"PS2 SPU2 wave out", mixer_name[] = L"PS2 SPU2 mixer";
#define WAVE_VERSION 0x0100

static HANDLE dev = INVALID_HANDLE_VALUE;
static CRITICAL_SECTION lock;
static int ready;
static CLIENT *clients;
static HANDLE thread, wake;
static volatile int quit;

static BOOL get_mix(PS2SND_MIX *m)
{
	DWORD n = 0;

	return dev != INVALID_HANDLE_VALUE &&
	       DeviceIoControl(dev, IOCTL_PS2SND_GET_MIX, NULL, 0, m, sizeof(*m), &n, NULL) && n == sizeof(*m);
}

static BOOL set_mix(PS2SND_MIX *m)
{
	DWORD n;

	return DeviceIoControl(dev, IOCTL_PS2SND_SET_MIX, m, sizeof(*m), NULL, 0, &n, NULL);
}

/* the wave device that knows our IOCTL */
static BOOL find_device(void)
{
	char name[] = "\\\\.\\WaveOut0";
	PS2SND_MIX m;
	int i;

	for (i = 0; dev == INVALID_HANDLE_VALUE && i < 10; i++) {
		name[sizeof(name) - 2] = (char)('0' + i);
		dev = CreateFileA(name, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
		if (dev != INVALID_HANDLE_VALUE && !get_mix(&m)) {
			CloseHandle(dev);
			dev = INVALID_HANDLE_VALUE;
		}
	}
	return dev != INVALID_HANDLE_VALUE;
}

static void notify(DWORD id)
{
	CLIENT *c;

	EnterCriticalSection(&lock);
	for (c = clients; c; c = c->next)
		DriverCallback(c->desc.dwCallback, (c->flags & CALLBACK_TYPEMASK) >> 16, c->desc.hmx,
			       MM_MIXM_CONTROL_CHANGE, c->desc.dwInstance, id, 0);
	LeaveCriticalSection(&lock);
}

static DWORD watch(void *arg)
{
	PS2SND_MIX old, m;

	(void)arg;
	if (!get_mix(&old))
		return 0;
	while (!quit) {
		WaitForSingleObject(wake, POLL_MS);
		if (quit || !get_mix(&m) || m.Count == old.Count)
			continue;
		if (m.Left != old.Left || m.Right != old.Right)
			notify(ID_VOLUME);
		if (m.Mute != old.Mute)
			notify(ID_MUTE);
		old = m;
	}
	return 0;
}

static DWORD open_client(CLIENT **user, const MIXEROPENDESC *d, DWORD flags)
{
	CLIENT *c = malloc(sizeof(*c));
	DWORD id;

	if (!c)
		return MMSYSERR_NOMEM;
	c->desc = *d;
	c->flags = flags;
	c->next = NULL;
	if (flags & CALLBACK_TYPEMASK) {
		EnterCriticalSection(&lock);
		c->next = clients;
		clients = c;
		LeaveCriticalSection(&lock);
		if (!thread) {
			quit = 0;
			wake = CreateEventA(NULL, FALSE, FALSE, NULL);
			thread = CreateThread(NULL, 0, watch, NULL, 0, &id);
		}
	}
	*user = c;
	return MMSYSERR_NOERROR;
}

static DWORD close_client(CLIENT *c)
{
	CLIENT **p;
	int last;

	EnterCriticalSection(&lock);
	for (p = &clients; *p && *p != c; p = &(*p)->next)
		;
	if (*p)
		*p = c->next;
	last = !clients;
	LeaveCriticalSection(&lock);
	free(c);
	if (last && thread) {
		quit = 1;
		SetEvent(wake);
		WaitForSingleObject(thread, INFINITE);
		CloseHandle(thread);
		CloseHandle(wake);
		thread = wake = NULL;
	}
	return MMSYSERR_NOERROR;
}

static DWORD line_info(MIXERLINEW *l, DWORD flags)
{
	int ok;

	switch (flags & MIXER_QUERYMASK) {
	case MIXER_GETLINEINFOF_DESTINATION:
		ok = l->dwDestination == 0;
		break;
	case MIXER_GETLINEINFOF_LINEID:
		ok = l->dwLineID == 0;
		break;
	case MIXER_GETLINEINFOF_COMPONENTTYPE:
		ok = l->dwComponentType == MIXERLINE_COMPONENTTYPE_DST_SPEAKERS;
		break;
	case MIXER_GETLINEINFOF_TARGETTYPE:
		ok = l->Target.dwType == MIXERLINE_TARGETTYPE_WAVEOUT && l->Target.wMid == 0xffff &&
		     l->Target.wPid == 0xffff && l->Target.vDriverVersion == WAVE_VERSION &&
		     !memcmp(l->Target.szPname, wave_name, sizeof(wave_name));
		break;
	case MIXER_GETLINEINFOF_SOURCE:
		ok = 0;
		break;
	default:
		return MMSYSERR_NOTSUPPORTED;
	}
	if (!ok)
		return MIXERR_INVALLINE;
	memset(l, 0, sizeof(*l));
	l->cbStruct = sizeof(*l);
	l->dwSource = 0xffffffff;
	l->fdwLine = MIXERLINE_LINEF_ACTIVE;
	l->dwComponentType = MIXERLINE_COMPONENTTYPE_DST_SPEAKERS;
	l->cChannels = 1;  /* the SPU2 volume is one value for both sides */
	l->cControls = CONTROLS;
	memcpy(l->szShortName, L"Volume", sizeof(L"Volume"));
	memcpy(l->szName, L"Volume Control", sizeof(L"Volume Control"));
	l->Target.dwType = MIXERLINE_TARGETTYPE_WAVEOUT;
	l->Target.wMid = l->Target.wPid = 0xffff;
	l->Target.vDriverVersion = WAVE_VERSION;
	memcpy(l->Target.szPname, wave_name, sizeof(wave_name));
	return MMSYSERR_NOERROR;
}

static void control_info(MIXERCONTROLW *c, DWORD id)
{
	memset(c, 0, sizeof(*c));
	c->cbStruct = sizeof(*c);
	c->dwControlID = id;
	c->fdwControl = MIXERCONTROL_CONTROLF_UNIFORM;
	if (id == ID_VOLUME) {
		c->dwControlType = MIXERCONTROL_CONTROLTYPE_VOLUME;
		c->Bounds.dwMaximum = 0xffff;
		c->Metrics.cSteps = 64;
		memcpy(c->szShortName, L"Volume", sizeof(L"Volume"));
		memcpy(c->szName, L"Volume", sizeof(L"Volume"));
	} else {
		c->dwControlType = MIXERCONTROL_CONTROLTYPE_MUTE;
		c->Bounds.dwMaximum = 1;
		memcpy(c->szShortName, L"Mute", sizeof(L"Mute"));
		memcpy(c->szName, L"Mute", sizeof(L"Mute"));
	}
}

static DWORD line_controls(MIXERLINECONTROLSW *l, DWORD flags)
{
	DWORD i, size = l->cbmxctrl;

	if (size < sizeof(MIXERCONTROLW))
		return MMSYSERR_INVALPARAM;
	switch (flags & MIXER_QUERYMASK) {
	case MIXER_GETLINECONTROLSF_ALL:
		if (l->dwLineID != 0)
			return MIXERR_INVALLINE;
		if (l->cControls != CONTROLS)
			return MMSYSERR_INVALPARAM;
		for (i = 0; i < CONTROLS; i++)
			control_info((MIXERCONTROLW *)((char *)l->pamxctrl + i * size), i);
		return MMSYSERR_NOERROR;
	case MIXER_GETLINECONTROLSF_ONEBYID:
		if (l->dwControlID >= CONTROLS)
			return MIXERR_INVALCONTROL;
		control_info(l->pamxctrl, l->dwControlID);
		l->dwLineID = 0;
		return MMSYSERR_NOERROR;
	case MIXER_GETLINECONTROLSF_ONEBYTYPE:
		if (l->dwLineID != 0)
			return MIXERR_INVALLINE;
		if (l->dwControlType == MIXERCONTROL_CONTROLTYPE_VOLUME)
			control_info(l->pamxctrl, ID_VOLUME);
		else if (l->dwControlType == MIXERCONTROL_CONTROLTYPE_MUTE)
			control_info(l->pamxctrl, ID_MUTE);
		else
			return MIXERR_INVALCONTROL;
		return MMSYSERR_NOERROR;
	}
	return MMSYSERR_NOTSUPPORTED;
}

static DWORD control_details(const MIXERCONTROLDETAILS *d, DWORD flags, int set)
{
	PS2SND_MIX m;
	DWORD *v = d->paDetails;

	if (flags & MIXER_QUERYMASK)
		return MMSYSERR_NOTSUPPORTED;
	if (d->dwControlID >= CONTROLS)
		return MIXERR_INVALCONTROL;
	if (d->cChannels != 1 || d->cbDetails != sizeof(DWORD))
		return MIXERR_INVALVALUE;
	if (!get_mix(&m))
		return MMSYSERR_NODRIVER;
	if (!set) {
		*v = d->dwControlID == ID_MUTE ? m.Mute : m.Left > m.Right ? m.Left : m.Right;
		return MMSYSERR_NOERROR;
	}
	if (d->dwControlID == ID_MUTE) {
		m.Mute = *v != 0;
	} else {
		if (*v > 0xffff)
			return MIXERR_INVALVALUE;
		m.Left = m.Right = *v;
	}
	if (!set_mix(&m))
		return MMSYSERR_NODRIVER;
	if (wake)
		SetEvent(wake);
	return MMSYSERR_NOERROR;
}

static DWORD dev_caps(void *out, DWORD size)
{
	MIXERCAPSW c;

	memset(&c, 0, sizeof(c));
	c.wMid = c.wPid = 0xffff;
	c.vDriverVersion = WAVE_VERSION;
	memcpy(c.szPname, mixer_name, sizeof(mixer_name));
	c.cDestinations = 1;
	memcpy(out, &c, size < sizeof(c) ? size : sizeof(c));
	return MMSYSERR_NOERROR;
}

/* user: the CLIENT of an open handle, or 0 when the caller gave a device number */
DWORD mxdMessage(UINT id, UINT msg, DWORD user, DWORD p1, DWORD p2)
{
	switch (msg) {
	case MXDM_INIT:
		return MMSYSERR_NOERROR;
	case MXDM_GETNUMDEVS:
		return find_device() ? 1 : 0;
	}
	if (id != 0 || !find_device())
		return MMSYSERR_BADDEVICEID;
	switch (msg) {
	case MXDM_GETDEVCAPS:
		return dev_caps((void *)p1, p2);
	case MXDM_OPEN:
		return open_client((CLIENT **)user, (const MIXEROPENDESC *)p1, p2);
	case MXDM_CLOSE:
		return close_client((CLIENT *)user);
	case MXDM_GETLINEINFO:
		return line_info((MIXERLINEW *)p1, p2);
	case MXDM_GETLINECONTROLS:
		return line_controls((MIXERLINECONTROLSW *)p1, p2);
	case MXDM_GETCONTROLDETAILS:
		return control_details((const MIXERCONTROLDETAILS *)p1, p2, 0);
	case MXDM_SETCONTROLDETAILS:
		return control_details((const MIXERCONTROLDETAILS *)p1, p2, 1);
	}
	return MMSYSERR_NOTSUPPORTED;
}

LRESULT DriverProc(DWORD id, HANDLE drv, UINT msg, LPARAM p1, LPARAM p2)
{
	switch (msg) {
	case DRV_LOAD:
		if (!ready)
			InitializeCriticalSection(&lock);
		ready = 1;
		return 1;
	case DRV_FREE:
		if (dev != INVALID_HANDLE_VALUE)
			CloseHandle(dev);
		dev = INVALID_HANDLE_VALUE;
		return 1;
	case DRV_ENABLE:
	case DRV_DISABLE:
	case DRV_OPEN:
	case DRV_CLOSE:
		return 1;
	case DRV_QUERYCONFIGURE:
		return 0;
	case DRV_INSTALL:
	case DRV_REMOVE:
		return DRVCNF_RESTART;
	}
	return DefDriverProc(id, drv, msg, p1, p2);
}
