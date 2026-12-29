/* Win32 installable driver and mixer driver interface (user mode): own text, values and layouts as
   in the DDK/SDK headers MMDDK.H and MMSYSTEM.H (checked by ntsdk/tools/soundcheck.py). Wide
   character structures: NT mixer drivers get and give Unicode strings. */
#ifndef NTU_MMDDK_H
#define NTU_MMDDK_H

#include <windows.h>

/* installable driver messages (DriverProc) */
#define DRV_LOAD           1
#define DRV_ENABLE         2
#define DRV_OPEN           3
#define DRV_CLOSE          4
#define DRV_DISABLE        5
#define DRV_FREE           6
#define DRV_CONFIGURE      7
#define DRV_QUERYCONFIGURE 8
#define DRV_INSTALL        9
#define DRV_REMOVE         10
#define DRVCNF_OK          1
#define DRVCNF_RESTART     2

/* mixer driver messages (mxdMessage) */
#define MXDM_INIT              100
#define MXDM_GETNUMDEVS        1
#define MXDM_GETDEVCAPS        2
#define MXDM_OPEN              3
#define MXDM_CLOSE             4
#define MXDM_GETLINEINFO       5
#define MXDM_GETLINECONTROLS   6
#define MXDM_GETCONTROLDETAILS 7
#define MXDM_SETCONTROLDETAILS 8

#define MMSYSERR_NOERROR      0
#define MMSYSERR_BADDEVICEID  2
#define MMSYSERR_NODRIVER     6
#define MMSYSERR_NOMEM        7
#define MMSYSERR_NOTSUPPORTED 8
#define MMSYSERR_INVALPARAM   11
#define MIXERR_INVALLINE      1024
#define MIXERR_INVALCONTROL   1025
#define MIXERR_INVALVALUE     1026

#define CALLBACK_TYPEMASK 0x00070000
#define MM_MIXM_CONTROL_CHANGE 0x3D1

#define MIXERLINE_LINEF_ACTIVE               1
#define MIXERLINE_COMPONENTTYPE_DST_SPEAKERS 4
#define MIXERLINE_TARGETTYPE_WAVEOUT         1

#define MIXER_GETLINEINFOF_DESTINATION   0
#define MIXER_GETLINEINFOF_SOURCE        1
#define MIXER_GETLINEINFOF_LINEID        2
#define MIXER_GETLINEINFOF_COMPONENTTYPE 3
#define MIXER_GETLINEINFOF_TARGETTYPE    4
#define MIXER_GETLINECONTROLSF_ALL       0
#define MIXER_GETLINECONTROLSF_ONEBYID   1
#define MIXER_GETLINECONTROLSF_ONEBYTYPE 2
#define MIXER_QUERYMASK                  15

#define MIXERCONTROL_CONTROLTYPE_VOLUME   0x50030001
#define MIXERCONTROL_CONTROLTYPE_MUTE     0x20010002
#define MIXERCONTROL_CONTROLF_UNIFORM     1

typedef struct {
	WORD wMid, wPid;
	UINT vDriverVersion;
	WCHAR szPname[32];
	DWORD fdwSupport;
	DWORD cDestinations;
} MIXERCAPSW;

typedef struct {
	DWORD cbStruct, dwDestination, dwSource, dwLineID, fdwLine, dwUser, dwComponentType, cChannels, cConnections,
		cControls;
	WCHAR szShortName[16];
	WCHAR szName[64];
	struct {
		DWORD dwType, dwDeviceID;
		WORD wMid, wPid;
		UINT vDriverVersion;
		WCHAR szPname[32];
	} Target;
} MIXERLINEW;

typedef struct {
	DWORD cbStruct, dwControlID, dwControlType, fdwControl, cMultipleItems;
	WCHAR szShortName[16];
	WCHAR szName[64];
	union {
		struct { DWORD dwMinimum, dwMaximum; };
		DWORD dwReserved[6];
	} Bounds;
	union {
		DWORD cSteps;
		DWORD dwReserved[6];
	} Metrics;
} MIXERCONTROLW;

typedef struct {
	DWORD cbStruct, dwLineID;
	union { DWORD dwControlID, dwControlType; };
	DWORD cControls, cbmxctrl;
	MIXERCONTROLW *pamxctrl;
} MIXERLINECONTROLSW;

typedef struct {
	DWORD cbStruct, dwControlID, cChannels, cMultipleItems, cbDetails;
	LPVOID paDetails;
} MIXERCONTROLDETAILS;

typedef struct {
	HANDLE hmx;
	LPVOID pReserved0;
	DWORD dwCallback, dwInstance;
} MIXEROPENDESC;

_NTU_BEGIN
BOOL DriverCallback(DWORD, DWORD, HANDLE, DWORD, DWORD, DWORD, DWORD);
LRESULT DefDriverProc(DWORD, HANDLE, UINT, LPARAM, LPARAM);
_NTU_END

#endif
