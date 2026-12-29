#!/usr/bin/env python3
"""Compare ntsdk/inc/sound.h, ntsdk/uinc/mmddk.h and ntsdk/uinc/mmsystem.h with the DDK and SDK headers:
IOCTL codes, constants, sizes, offsets.

Usage: soundcheck.py [--ddk DIR] [--sdk DIR]   (defaults ddk/tree/ddk and sdk/tree of the tree)
As ndischeck.py: both sides compiled with mipsel-linux-gnu-gcc -mabi=32 (the o32 layout of the MS
MIPS compiler); the DDK/SDK side reads lower-case copies of the include files (CR and ^Z
removed). Reference units: NTDDK.H + NTDDSND.H + NTDDWAVE.H, MMSYSTEM.H with the few Windows types
it needs, and MMSYSTEM.H + MMDDK.H for the mixer driver interface. Exit status 0 = all equal.
"""
import os, subprocess, sys, tempfile, struct, argparse

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
O = "__builtin_offsetof"

K = ("IOCTL_WAVE_QUERY_FORMAT IOCTL_WAVE_SET_FORMAT IOCTL_WAVE_GET_CAPABILITIES IOCTL_WAVE_SET_STATE "
     "IOCTL_WAVE_GET_STATE IOCTL_WAVE_GET_POSITION IOCTL_WAVE_SET_VOLUME IOCTL_WAVE_GET_VOLUME "
     "IOCTL_WAVE_SET_PITCH IOCTL_WAVE_GET_PITCH IOCTL_WAVE_SET_PLAYBACK_RATE IOCTL_WAVE_GET_PLAYBACK_RATE "
     "IOCTL_WAVE_PLAY IOCTL_WAVE_RECORD IOCTL_WAVE_BREAK_LOOP IOCTL_WAVE_SET_LOW_PRIORITY "
     "WAVE_DD_STOP WAVE_DD_PLAY WAVE_DD_RECORD WAVE_DD_RESET WAVE_DD_IDLE WAVE_DD_STOPPED WAVE_DD_PLAYING "
     "WAVE_DD_RECORDING FILE_DEVICE_SOUND FILE_READ_ACCESS FILE_WRITE_ACCESS SL_PENDING_RETURNED "
     "STATUS_DEVICE_BUSY STATUS_ACCESS_DENIED STATUS_CANCELLED STATUS_NOT_SUPPORTED STATUS_BUFFER_TOO_SMALL "
     "STATUS_INVALID_PARAMETER STATUS_INVALID_DEVICE_REQUEST").split()
KERNEL = [(k, None) for k in K] + [
    ("sizeof(WAVE_DD_POSITION)", None), (O + "(WAVE_DD_POSITION, ByteCount)", None),
    ("sizeof(WAVE_DD_VOLUME)", None), (O + "(WAVE_DD_VOLUME, Right)", None),
    (O + "(FILE_OBJECT, DeviceObject)", None), (O + "(FILE_OBJECT, FsContext)", None),
    (O + "(FILE_OBJECT, RelatedFileObject)", None), (O + "(FILE_OBJECT, ReadAccess)", None),
    (O + "(FILE_OBJECT, WriteAccess)", None), (O + "(FILE_OBJECT, SharedWrite)", None),
    (O + "(FILE_OBJECT, Flags)", None),
    (O + "(IRP, Cancel)", None), (O + "(IRP, CancelIrql)", None), (O + "(IRP, CancelRoutine)", None),
    (O + "(IRP, Tail.Overlay.DriverContext)", None), (O + "(IRP, Tail.Overlay.ListEntry)", None),
    (O + "(IO_STACK_LOCATION, Control)", None),
    (O + "(IO_STACK_LOCATION, Parameters.Read.Length)", O + "(IO_STACK_LOCATION, Parameters.Write.Length)"),
    (O + "(IO_STACK_LOCATION, FileObject)", None),
    ("sizeof(IO_SECURITY_CONTEXT)", None), (O + "(IO_SECURITY_CONTEXT, DesiredAccess)", None),
    (O + "(IO_STACK_LOCATION, Parameters.Others.Argument1)", O + "(IO_STACK_LOCATION, Parameters.Create.SecurityContext)"),
    ("FILE_WRITE_DATA", None),
]
M = ("MAXPNAMELEN WAVE_FORMAT_PCM WAVE_FORMAT_1M08 WAVE_FORMAT_1S08 WAVE_FORMAT_1M16 WAVE_FORMAT_1S16 "
     "WAVE_FORMAT_2M08 WAVE_FORMAT_2S08 WAVE_FORMAT_2M16 WAVE_FORMAT_2S16 WAVE_FORMAT_4M08 WAVE_FORMAT_4S08 "
     "WAVE_FORMAT_4M16 WAVE_FORMAT_4S16 WAVECAPS_PITCH WAVECAPS_PLAYBACKRATE WAVECAPS_VOLUME WAVECAPS_LRVOLUME "
     "WAVECAPS_SYNC").split()
MM = [(k, None) for k in M] + [
    ("sizeof(WAVEOUTCAPSW)", None),
] + [(O + "(WAVEOUTCAPSW, %s)" % f, None) for f in
     "wPid vDriverVersion szPname dwFormats wChannels dwSupport".split()] + [
    ("sizeof(WAVEFORMATEX)", None),
] + [(O + "(WAVEFORMATEX, %s)" % f, None) for f in
     "nChannels nSamplesPerSec nAvgBytesPerSec nBlockAlign wBitsPerSample cbSize".split()] + [
    ("PCMWAVEFORMAT_SIZE", "sizeof(PCMWAVEFORMAT)"),
]

X = ("DRV_LOAD DRV_ENABLE DRV_OPEN DRV_CLOSE DRV_DISABLE DRV_FREE DRV_CONFIGURE DRV_QUERYCONFIGURE DRV_INSTALL "
     "DRV_REMOVE DRVCNF_OK DRVCNF_RESTART MXDM_INIT MXDM_GETNUMDEVS MXDM_GETDEVCAPS MXDM_OPEN MXDM_CLOSE "
     "MXDM_GETLINEINFO MXDM_GETLINECONTROLS MXDM_GETCONTROLDETAILS MXDM_SETCONTROLDETAILS MMSYSERR_NOERROR "
     "MMSYSERR_BADDEVICEID MMSYSERR_NODRIVER MMSYSERR_NOMEM MMSYSERR_NOTSUPPORTED MMSYSERR_INVALPARAM "
     "MIXERR_INVALLINE MIXERR_INVALCONTROL MIXERR_INVALVALUE CALLBACK_TYPEMASK MM_MIXM_CONTROL_CHANGE "
     "MIXERLINE_LINEF_ACTIVE MIXERLINE_COMPONENTTYPE_DST_SPEAKERS MIXERLINE_TARGETTYPE_WAVEOUT "
     "MIXER_GETLINEINFOF_DESTINATION MIXER_GETLINEINFOF_SOURCE MIXER_GETLINEINFOF_LINEID "
     "MIXER_GETLINEINFOF_COMPONENTTYPE MIXER_GETLINEINFOF_TARGETTYPE MIXER_GETLINECONTROLSF_ALL "
     "MIXER_GETLINECONTROLSF_ONEBYID MIXER_GETLINECONTROLSF_ONEBYTYPE MIXERCONTROL_CONTROLTYPE_VOLUME "
     "MIXERCONTROL_CONTROLTYPE_MUTE MIXERCONTROL_CONTROLF_UNIFORM").split()
MIX = [(k, None) for k in X] + [("MIXER_QUERYMASK", "MIXER_GETLINEINFOF_QUERYMASK")]
for t, fields in (("MIXERCAPSW", "wMid wPid vDriverVersion szPname fdwSupport cDestinations"),
                  ("MIXERLINEW", "dwDestination dwSource dwLineID fdwLine dwUser dwComponentType cChannels cConnections "
                   "cControls szShortName szName Target.dwType Target.dwDeviceID Target.wMid Target.wPid "
                   "Target.vDriverVersion Target.szPname"),
                  ("MIXERCONTROLW", "dwControlID dwControlType fdwControl cMultipleItems szShortName szName "
                   "Bounds.dwMinimum Bounds.dwMaximum Metrics.cSteps"),
                  ("MIXERLINECONTROLSW", "dwLineID dwControlID dwControlType cControls cbmxctrl pamxctrl"),
                  ("MIXERCONTROLDETAILS", "dwControlID cChannels cMultipleItems cbDetails paDetails"),
                  ("MIXEROPENDESC", "hmx dwCallback dwInstance")):
    MIX += [("sizeof(%s)" % t, None)] + [(O + "(%s, %s)" % (t, f), None) for f in fields.split()]

WO = [(k, None) for k in ("MMSYSERR_NOERROR MMSYSERR_BADDEVICEID MMSYSERR_ALLOCATED MMSYSERR_NODRIVER MMSYSERR_NOMEM "
      "WAVERR_BADFORMAT WAVE_MAPPER WAVE_FORMAT_PCM CALLBACK_NULL WHDR_DONE WHDR_PREPARED WHDR_INQUEUE TIME_SAMPLES "
      "TIME_BYTES").split()]
for t, fields in (("WAVEFORMATEX", "wFormatTag nChannels nSamplesPerSec nAvgBytesPerSec nBlockAlign wBitsPerSample cbSize"),
                  ("WAVEHDR", "lpData dwBufferLength dwBytesRecorded dwUser dwFlags dwLoops lpNext reserved"),
                  ("MMTIME", "wType u.sample u.cb")):
    WO += [("sizeof(%s)" % t, None)] + [(O + "(%s, %s)" % (t, f), None) for f in fields.split()]

PRE = """typedef unsigned short wchar_t;
#define _MIPS_ 1
#define MIPS 1
#define _M_MRX000 4000
#define R4000 1
#define NT_UP 1
#define __stdcall
#define __cdecl
#define _cdecl
#define __fastcall
#define __declspec(x)
#define __inline inline
#define __forceinline inline
#define __int64 long long
#define _int64 long long
#define __unaligned
#define _MSC_VER 1000
#define _INTEGRAL_MAX_BITS 64
"""
DDK_K = PRE + "#include <ntddk.h>\n#include <ntddsnd.h>\n#include <ntddwave.h>\n"
DDK_M = PRE + """#define WINAPI
#define CALLBACK
#define FAR
#define NEAR
#define PASCAL
typedef unsigned char BYTE; typedef unsigned short WORD; typedef unsigned long DWORD; typedef unsigned int UINT;
typedef int BOOL; typedef long LONG; typedef char CHAR; typedef unsigned short WCHAR; typedef void *LPVOID;
typedef char *LPSTR; typedef const char *LPCSTR; typedef WCHAR *LPWSTR; typedef const WCHAR *LPCWSTR;
typedef void *HANDLE; typedef HANDLE HWND, HINSTANCE, HTASK; typedef UINT WPARAM; typedef LONG LPARAM;
typedef LONG LRESULT; typedef BYTE *LPBYTE; typedef DWORD *LPDWORD; typedef WORD *LPWORD; typedef UINT *LPUINT;
typedef long *LPLONG; typedef HANDLE HMODULE; typedef HANDLE HGLOBAL; typedef int (*FARPROC)(void);
typedef void VOID; typedef char TCHAR; typedef struct { long left, top, right, bottom; } RECT;
#define _WIN32 1
#define DECLSPEC_IMPORT
#define DECLARE_HANDLE(n) typedef void *n
#define MMNOMCI
#define MMNOMMIO
#define MMNOMIXER
#define MMNOJOY
#define MMNOTIMER
#define MMNOMIDI
#define MMNOAUX
#define MMNODRV
#define MMNOSOUND
#include <mmsystem.h>
"""
DDK_X = DDK_M.replace("#define MMNOMIXER\n", "").replace("#define MMNODRV\n", "") + "#define APIENTRY\n#include <mmddk.h>\n"
CC = ["mipsel-linux-gnu-gcc", "-mabi=32", "-fms-extensions", "-w", "-nostdinc", "-c"]


def view(dirs, out):
    for d in dirs:
        for f in os.listdir(d):
            if f.lower().endswith(".h"):
                data = open(os.path.join(d, f), "rb").read().replace(b"\r", b"").replace(b"\x1a", b"")
                open(os.path.join(out, f.lower()), "wb").write(data)
    for n in (1, 2, 4, 8):
        open(os.path.join(out, "pshpack%d.h" % n), "w").write("#pragma pack(push,%d)\n" % n)
    open(os.path.join(out, "poppack.h"), "w").write("#pragma pack(pop)\n")
    open(os.path.join(out, "excpt.h"), "w").write(
        "typedef enum _EXCEPTION_DISPOSITION { ExceptionContinueExecution, ExceptionContinueSearch,"
        " ExceptionNestedException, ExceptionCollidedUnwind } EXCEPTION_DISPOSITION;\n")
    for stub in ("ctype.h", "string.h", "stdarg.h", "stddef.h", "stdlib.h", "stdio.h", "windows.h",
                 "windef.h", "winbase.h"):
        p = os.path.join(out, stub)
        if not os.path.exists(p):
            open(p, "w").close()


def values(src, incs, tmp, tag):
    c, o, b = (os.path.join(tmp, tag + e) for e in (".c", ".o", ".bin"))
    open(c, "w").write(src)
    r = subprocess.run(CC + ["-I" + i for i in incs] + [c, "-o", o], capture_output=True, text=True)
    if r.returncode:
        sys.exit("%s side does not compile:\n%s" % (tag, r.stderr[-3000:]))
    subprocess.run(["mipsel-linux-gnu-objcopy", "-O", "binary", "-j", ".v", o, b], check=True)
    d = open(b, "rb").read()
    return struct.unpack("<%dI" % (len(d) // 4), d)


def table(pre, exprs):
    return pre + "const unsigned v[] __attribute__((section(\".v\"))) = {\n" + "".join(
        "  (unsigned)(%s),\n" % e for e in exprs) + "};\n"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--ddk", default=os.path.join(ROOT, "ddk", "tree", "ddk"))
    ap.add_argument("--sdk", default=os.path.join(ROOT, "sdk", "tree"))
    a = ap.parse_args()
    bad = n = 0
    with tempfile.TemporaryDirectory() as tmp:
        kinc, minc = os.path.join(tmp, "k"), os.path.join(tmp, "m")
        os.mkdir(kinc)
        os.mkdir(minc)
        view([os.path.join(a.ddk, "inc"), os.path.join(a.ddk, "src", "mmedia", "inc")], kinc)
        view([os.path.join(a.sdk, "MSTOOLS", "INCLUDE")], minc)
        ours = [os.path.join(ROOT, "ntsdk", "inc")]
        user = [os.path.join(ROOT, "ntsdk", "uinc"),
                subprocess.check_output([CC[0], "-print-file-name=include"], text=True).strip()]
        for name, checks, pre, incs, head, own in (
                ("kernel", KERNEL, DDK_K, [kinc], "sound.h", ours), ("mmsystem", MM, DDK_M, [minc], "sound.h", ours),
                ("mixer", MIX, DDK_X, [minc, kinc], "mmddk.h", user),
                ("waveout", WO, DDK_M, [minc], "mmsystem.h", user)):
            mine = values(table("#include <%s>\n" % head, [m for m, _ in checks]), own, tmp, "ntsdk-" + name)
            ref = values(table(pre, [d or m for m, d in checks]), incs, tmp, "ref-" + name)
            for (m, d), x, y in zip(checks, mine, ref):
                n += 1
                if x != y:
                    bad += 1
                    print("DIFFERENT %-60s ntsdk 0x%x reference 0x%x" % (m, x, y))
    print("soundcheck: %d checks, %d different" % (n, bad))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
