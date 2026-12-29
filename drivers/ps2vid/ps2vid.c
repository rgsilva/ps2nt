/* ps2vid: video miniport for the ps2arc shadow frame buffer (VV_FBINFO/VV_FBCTL/VV_FBCLUT).
 * Modes: 0 = 640x480, 1 = 640x448 (text-mode setup), 8 bpp palette driven; with
 * PS2NT_FBF_FORMATS also 640x480 and 640x448 at 16 bpp (the GS PSMCT16 layout: red mask 0x001f,
 * green 0x03e0, blue 0x7c00); with PS2NT_FBF_W704 also 704x480 at 8 and 16 bpp. The firmware
 * shows each 1:1 or scales it, by the output mode (PS2NT.CFG VIDEO). desk.cpl lists only modes with 480
 * rows; the desktop rows come from the firmware (PS2NT_FBF_PREF448). With an older firmware (no
 * PS2NT_FBF_MODES): 640x448 only; without PS2NT_FBF_FORMATS: the two 8 bpp modes.
 * The frame buffer is RAM that the firmware keeps out of NT's memory; the firmware uploads it
 * to the GS on the clock tick. */
#include <video.h>
#include "../common/ps2fw.h"

#define MAXMODES 6
#define SETTINGS_VERSION 4 /* value Ps2Vid.Settings: DefaultSettings written by this driver */

typedef struct _PS2VID_EXTENSION {
	struct ps2nt_fbinfo Fb;
	ULONG NumModes;
	ULONG Width[MAXMODES], Height[MAXMODES], Bpp[MAXMODES];
	ULONG Cur;
	BOOLEAN ModeSet;
	BOOLEAN HwPtr;
	ULONG ClutWrites;
} PS2VID_EXTENSION, *PPS2VID_EXTENSION;

static VOID ModeInfo(PPS2VID_EXTENSION x, ULONG i, PVIDEO_MODE_INFORMATION m)
{
	memset(m, 0, sizeof(*m));
	m->Length = sizeof(*m);
	m->ModeIndex = i;
	m->VisScreenWidth = x->Width[i];
	m->VisScreenHeight = x->Height[i];
	m->ScreenStride = x->Width[i] * x->Bpp[i] / 8;
	m->NumberOfPlanes = 1;
	m->BitsPerPlane = x->Bpp[i];
	m->Frequency = 60;
	m->XMillimeter = 320;
	m->YMillimeter = 240;
	if (x->Bpp[i] == 16) {
		m->NumberRedBits = 5;
		m->NumberGreenBits = 5;
		m->NumberBlueBits = 5;
		m->RedMask = PS2NT_FB16_RED;
		m->GreenMask = PS2NT_FB16_GREEN;
		m->BlueMask = PS2NT_FB16_BLUE;
		m->AttributeFlags = VIDEO_MODE_COLOR | VIDEO_MODE_GRAPHICS;
	} else {
		m->NumberRedBits = 8;
		m->NumberGreenBits = 8;
		m->NumberBlueBits = 8;
		m->AttributeFlags = VIDEO_MODE_COLOR | VIDEO_MODE_GRAPHICS | VIDEO_MODE_PALETTE_DRIVEN |
				    VIDEO_MODE_MANAGED_PALETTE;
	}
	m->VideoMemoryBitmapWidth = x->Width[i];
	m->VideoMemoryBitmapHeight = x->Height[i];
}

/* bytes of the largest mode: one mapping serves every mode */
static ULONG FrameBytes(PPS2VID_EXTENSION x)
{
	ULONG i, n = 0;
	for (i = 0; i < x->NumModes; i++)
		if (x->Width[i] * x->Height[i] * x->Bpp[i] / 8 > n)
			n = x->Width[i] * x->Height[i] * x->Bpp[i] / 8;
	return n;
}

/* mode index of w x h at bpp, or -1 */
static LONG FindMode(PPS2VID_EXTENSION x, ULONG w, ULONG h, ULONG bpp)
{
	ULONG i;
	for (i = 0; i < x->NumModes; i++)
		if (x->Width[i] == w && x->Height[i] == h && x->Bpp[i] == bpp)
			return (LONG)i;
	return -1;
}

static VP_STATUS SetClut(PVIDEO_CLUT c, ULONG len)
{
	ULONG rgb[16], i, j, n;
	if (len < 4 || c->FirstEntry >= 256 || c->NumEntries > 256 - c->FirstEntry ||
	    len < 4 + 4u * c->NumEntries)
		return ERROR_INVALID_PARAMETER;
	for (i = 0; i < c->NumEntries; i += n) {
		n = c->NumEntries - i > 16 ? 16 : c->NumEntries - i;
		for (j = 0; j < n; j++) {
			VIDEO_CLUTDATA *e = &c->LookupTable[i + j].RgbArray;
			rgb[j] = e->Red | (ULONG)e->Green << 8 | (ULONG)e->Blue << 16;
		}
		Ps2Fw3(VV_FBCLUT, c->FirstEntry + i, n, (ULONG)rgb);
	}
	return NO_ERROR;
}

/* hardware pointer (firmware PS2NT_FBF_HWPTR): 32x32 mono, drawn by the GS over the picture;
   framebuf.dll uses it through these IOCTLs (DDK framebuf POINTER.C) */
static VP_STATUS SetPointerAttr(PPS2VID_EXTENSION x, PVIDEO_POINTER_ATTRIBUTES a, ULONG len)
{
	ULONG m[64], y, n, bytes;
	PUCHAR d = (PUCHAR)m;
	if (len < sizeof(*a) - 1 || !(a->Flags & VIDEO_MODE_MONO_POINTER) || a->Width > 32 || a->Height > 32 ||
	    a->WidthInBytes > 4)
		return ERROR_INVALID_PARAMETER;
	bytes = a->WidthInBytes * a->Height;
	if (len < sizeof(*a) - 1 + 2 * bytes)
		return ERROR_INVALID_PARAMETER;
	memset(d, 0xff, 128);
	memset(d + 128, 0, 128);
	for (y = 0; y < a->Height; y++)
		for (n = 0; n < a->WidthInBytes; n++) {
			d[y * 4 + n] = a->Pixels[y * a->WidthInBytes + n];
			d[128 + y * 4 + n] = a->Pixels[bytes + y * a->WidthInBytes + n];
		}
	if (Ps2Fw2(VV_FBCTL, PS2NT_FB_PTRSHAPE, (ULONG)m) != 0)
		return ERROR_INVALID_PARAMETER;
	(void)x;
	if (a->Enable && !(a->Column == -1 && a->Row == -1))
		Ps2Fw2(VV_FBCTL, PS2NT_FB_PTRPOS, (USHORT)a->Column | (ULONG)(USHORT)a->Row << 16);
	else
		Ps2Fw2(VV_FBCTL, PS2NT_FB_PTRPOS, PS2NT_PTR_HIDE);
	return NO_ERROR;
}

static BOOLEAN Ps2VidStartIo(PVOID HwDeviceExtension, PVIDEO_REQUEST_PACKET rp)
{
	PPS2VID_EXTENSION x = HwDeviceExtension;
	PSTATUS_BLOCK sb = rp->StatusBlock;
	VP_STATUS st = NO_ERROR;
	sb->Information = 0;
	switch (rp->IoControlCode) {
	case IOCTL_VIDEO_QUERY_NUM_AVAIL_MODES: {
		PVIDEO_NUM_MODES nm = rp->OutputBuffer;
		if (rp->OutputBufferLength < sizeof(*nm)) {
			st = ERROR_INSUFFICIENT_BUFFER;
			break;
		}
		nm->NumModes = x->NumModes;
		nm->ModeInformationLength = sizeof(VIDEO_MODE_INFORMATION);
		sb->Information = sizeof(*nm);
		break;
	}
	case IOCTL_VIDEO_QUERY_AVAIL_MODES: {
		ULONG i;
		if (rp->OutputBufferLength < x->NumModes * sizeof(VIDEO_MODE_INFORMATION)) {
			st = ERROR_INSUFFICIENT_BUFFER;
			break;
		}
		for (i = 0; i < x->NumModes; i++)
			ModeInfo(x, i, (PVIDEO_MODE_INFORMATION)rp->OutputBuffer + i);
		sb->Information = x->NumModes * sizeof(VIDEO_MODE_INFORMATION);
		break;
	}
	case IOCTL_VIDEO_QUERY_CURRENT_MODE:
		if (rp->OutputBufferLength < sizeof(VIDEO_MODE_INFORMATION)) {
			st = ERROR_INSUFFICIENT_BUFFER;
			break;
		}
		ModeInfo(x, x->Cur, rp->OutputBuffer);
		sb->Information = sizeof(VIDEO_MODE_INFORMATION);
		break;
	case IOCTL_VIDEO_SET_CURRENT_MODE: {
		PVIDEO_MODE vm = rp->InputBuffer;
		ULONG i;
		if (rp->InputBufferLength < sizeof(*vm)) {
			st = ERROR_INVALID_PARAMETER;
			break;
		}
		i = vm->RequestedMode & ~(VIDEO_MODE_NO_ZERO_MEMORY | VIDEO_MODE_MAP_MEM_LINEAR);
		if (i >= x->NumModes) {
			st = ERROR_INVALID_PARAMETER;
			break;
		}
		if ((x->Fb.flags & PS2NT_FBF_FORMATS) ?
			    Ps2Fw2(VV_FBCTL, PS2NT_FB_FORMAT, PS2NT_FBFMT(x->Width[i], x->Height[i], x->Bpp[i])) != 0 :
			    (x->Fb.flags & PS2NT_FBF_MODES) && Ps2Fw2(VV_FBCTL, PS2NT_FB_MODE, x->Height[i]) != 0) {
			st = ERROR_INVALID_PARAMETER;
			break;
		}
		x->Cur = i;
		if (!(vm->RequestedMode & VIDEO_MODE_NO_ZERO_MEMORY))
			Ps2Fw2(VV_FBCTL, PS2NT_FB_CLEAR, 0);
		Ps2Fw2(VV_FBCTL, PS2NT_FB_ON, 0);
		x->ModeSet = TRUE;
		Ps2Print("PS2VID: mode %u set: %ux%u, %u bpp\n", i, x->Width[i], x->Height[i], x->Bpp[i]);
		break;
	}
	case IOCTL_VIDEO_RESET_DEVICE:
		Ps2Fw2(VV_FBCTL, PS2NT_FB_CONSOLE, 0);
		x->ModeSet = FALSE;
		break;
	case IOCTL_VIDEO_MAP_VIDEO_MEMORY: {
		PVIDEO_MEMORY vmem = rp->InputBuffer;
		PVIDEO_MEMORY_INFORMATION mi = rp->OutputBuffer;
		PHYSICAL_ADDRESS pa;
		ULONG len = (FrameBytes(x) + 0xfff) & ~0xfffu, inIo = 0;
		if (rp->InputBufferLength < sizeof(*vmem) || rp->OutputBufferLength < sizeof(*mi)) {
			st = ERROR_INSUFFICIENT_BUFFER;
			break;
		}
		pa.QuadPart = x->Fb.phys;
		mi->VideoRamBase = vmem->RequestedVirtualAddress;
		st = VideoPortMapMemory(x, pa, &len, &inIo, &mi->VideoRamBase);
		if (st != NO_ERROR)
			break;
		mi->VideoRamLength = len;
		mi->FrameBufferBase = mi->VideoRamBase;
		mi->FrameBufferLength = x->Width[x->Cur] * x->Height[x->Cur] * x->Bpp[x->Cur] / 8;
		sb->Information = sizeof(*mi);
		Ps2Print("PS2VID: frame buffer %08x mapped at %08x (%u bytes)\n", x->Fb.phys, (ULONG)mi->VideoRamBase,
			 len);
		break;
	}
	case IOCTL_VIDEO_UNMAP_VIDEO_MEMORY: {
		PVIDEO_MEMORY vmem = rp->InputBuffer;
		if (rp->InputBufferLength < sizeof(*vmem)) {
			st = ERROR_INSUFFICIENT_BUFFER;
			break;
		}
		st = VideoPortUnmapMemory(x, vmem->RequestedVirtualAddress, 0);
		break;
	}
	case IOCTL_VIDEO_QUERY_POINTER_CAPABILITIES: {
		PVIDEO_POINTER_CAPABILITIES pc = rp->OutputBuffer;
		if (!x->HwPtr) {
			st = ERROR_INVALID_FUNCTION;
			break;
		}
		if (rp->OutputBufferLength < sizeof(*pc)) {
			st = ERROR_INSUFFICIENT_BUFFER;
			break;
		}
		pc->Flags = VIDEO_MODE_MONO_POINTER | VIDEO_MODE_ASYNC_POINTER;
		pc->MaxWidth = 32;
		pc->MaxHeight = 32;
		pc->HWPtrBitmapStart = (ULONG)-1;
		pc->HWPtrBitmapEnd = (ULONG)-1;
		sb->Information = sizeof(*pc);
		break;
	}
	case IOCTL_VIDEO_SET_POINTER_ATTR:
		st = x->HwPtr ? SetPointerAttr(x, rp->InputBuffer, rp->InputBufferLength) : ERROR_INVALID_FUNCTION;
		break;
	case IOCTL_VIDEO_SET_POINTER_POSITION: {
		PVIDEO_POINTER_POSITION pp = rp->InputBuffer;
		if (!x->HwPtr || rp->InputBufferLength < sizeof(*pp)) {
			st = ERROR_INVALID_PARAMETER;
			break;
		}
		Ps2Fw2(VV_FBCTL, PS2NT_FB_PTRPOS, (USHORT)pp->Column | (ULONG)(USHORT)pp->Row << 16);
		break;
	}
	case IOCTL_VIDEO_ENABLE_POINTER:
		st = x->HwPtr ? NO_ERROR : ERROR_INVALID_FUNCTION;
		break;
	case IOCTL_VIDEO_DISABLE_POINTER:
		if (x->HwPtr)
			Ps2Fw2(VV_FBCTL, PS2NT_FB_PTRPOS, PS2NT_PTR_HIDE);
		else
			st = ERROR_INVALID_FUNCTION;
		break;
	case IOCTL_VIDEO_SET_COLOR_REGISTERS:
		st = SetClut(rp->InputBuffer, rp->InputBufferLength);
		x->ClutWrites++;
		break;
	default:
		st = ERROR_INVALID_FUNCTION;
		break;
	}
	sb->Status = st;
	return TRUE;
}

/* HAL display reset (bug check, HalDisplayString after the display was taken): text console */
static BOOLEAN Ps2VidResetHw(PVOID HwDeviceExtension, ULONG Columns, ULONG Rows)
{
	PPS2VID_EXTENSION x = HwDeviceExtension;
	(void)Columns;
	(void)Rows;
	Ps2Fw2(VV_FBCTL, PS2NT_FB_CONSOLE, 0);
	x->ModeSet = FALSE;
	return TRUE;
}

static BOOLEAN Ps2VidInitialize(PVOID HwDeviceExtension)
{
	(void)HwDeviceExtension;
	return TRUE;
}

#define W(s) ((PWSTR)u"" s)
static VOID SetDword(PVOID x, PWSTR name, ULONG v)
{
	VideoPortSetRegistryParameters(x, name, &v, sizeof(v));
}

static VP_STATUS GetDwordCb(PVOID x, PVOID ctx, PWSTR name, PVOID data, ULONG len)
{
	(void)x;
	(void)name;
	if (len != sizeof(ULONG))
		return ERROR_INVALID_PARAMETER;
	*(PULONG)ctx = *(PULONG)data;
	return NO_ERROR;
}

static ULONG GetDword(PVOID x, PWSTR name, ULONG def)
{
	ULONG v = def;
	if (VideoPortGetRegistryParameters(x, name, FALSE, GetDwordCb, &v) != NO_ERROR)
		return def;
	return v;
}

/* desktop rows: the firmware's choice (output mode, VIDEO_DESKTOP) */
static ULONG PrefRows(PPS2VID_EXTENSION x)
{
	return x->NumModes > 1 && (x->Fb.flags & PS2NT_FBF_PREF448) ? 448 : x->Height[0];
}

/* the values desk.cpl and win32k read from the device key: HardwareInformation.* (adapter page)
   and DefaultSettings.* (the mode win32k sets; without them it reports "Invalid Display
   Settings" and the display applet fails, seen). desk.cpl lists only modes with 480 rows or
   more, so the rows follow PS2NT.CFG at each boot (PrefRows). The colour depth is kept when
   this firmware offers it, else 8 bpp. desk.cpl's choice goes to the hardware profile key, which
   win32k reads first (../README.md "16-bit colour"). */
static VOID Ps2VidRegistry(PPS2VID_EXTENSION x)
{
	static const WCHAR chip[] = u"PS2 Graphics Synthesizer";
	static const WCHAR dac[] = u"GS CLUT";
	static const WCHAR name[] = u"PS2 GS frame buffer (ps2vid)";
	ULONG bpp = GetDword(x, W("DefaultSettings.BitsPerPel"), 0), w = GetDword(x, W("DefaultSettings.XResolution"), 0);
	ULONG h = GetDword(x, W("DefaultSettings.YResolution"), 0), ver = GetDword(x, W("Ps2Vid.Settings"), 0);
	ULONG pr = PrefRows(x), nb, nw, nh;
	VideoPortSetRegistryParameters(x, W("HardwareInformation.ChipType"), (PVOID)chip, sizeof(chip));
	VideoPortSetRegistryParameters(x, W("HardwareInformation.DacType"), (PVOID)dac, sizeof(dac));
	VideoPortSetRegistryParameters(x, W("HardwareInformation.AdapterString"), (PVOID)name, sizeof(name));
	SetDword(x, W("HardwareInformation.MemorySize"), x->Fb.size);
	nb = FindMode(x, 640, x->Height[0], bpp) >= 0 ? bpp : x->Bpp[0];
	nw = FindMode(x, w, 480, nb) >= 0 ? w : x->Width[0];
	nh = FindMode(x, nw, pr, nb) >= 0 ? pr : x->Height[0];
	if (ver == SETTINGS_VERSION && bpp == nb && w == nw && h == nh) {
		Ps2Print("PS2VID: DefaultSettings kept: %ux%u, %u bpp\n", w, h, bpp);
		return;
	}
	SetDword(x, W("DefaultSettings.BitsPerPel"), nb);
	SetDword(x, W("DefaultSettings.XResolution"), nw);
	SetDword(x, W("DefaultSettings.YResolution"), nh);
	if (ver != SETTINGS_VERSION) {
		SetDword(x, W("DefaultSettings.VRefresh"), 60);
		SetDword(x, W("DefaultSettings.Flags"), 0);
		SetDword(x, W("DefaultSettings.XPanning"), 0);
		SetDword(x, W("DefaultSettings.YPanning"), 0);
		SetDword(x, W("Ps2Vid.Settings"), SETTINGS_VERSION);
	}
	Ps2Print("PS2VID: DefaultSettings written: %ux%u, %u bpp (were %ux%u, %u bpp, version %u)\n", nw, nh, nb, w, h, bpp,
		 ver);
}

static VOID AddMode(PPS2VID_EXTENSION x, ULONG w, ULONG h, ULONG bpp)
{
	x->Width[x->NumModes] = w;
	x->Height[x->NumModes] = h;
	x->Bpp[x->NumModes] = bpp;
	x->NumModes++;
}

static VP_STATUS Ps2VidFindAdapter(PVOID HwDeviceExtension, PVOID HwContext, PWSTR ArgumentString,
				   PVIDEO_PORT_CONFIG_INFO ConfigInfo, PUCHAR Again)
{
	PPS2VID_EXTENSION x = HwDeviceExtension;
	(void)HwContext;
	(void)ArgumentString;
	*Again = FALSE;
	if (!Ps2FwVendor() || Ps2Fw1(VV_FBINFO, (ULONG)&x->Fb) != 0)
		return ERROR_DEV_NOT_EXIST;
	ConfigInfo->VdmPhysicalVideoMemoryAddress.QuadPart = 0;
	ConfigInfo->VdmPhysicalVideoMemoryLength = 0;
	ConfigInfo->HardwareStateSize = 0;
	x->NumModes = 0;
	if ((x->Fb.flags & PS2NT_FBF_MODES) && 640 * 480 <= x->Fb.size) {
		AddMode(x, 640, 480, 8);
		AddMode(x, 640, 448, 8);
		if ((x->Fb.flags & PS2NT_FBF_FORMATS) && 640 * 480 * 2 <= x->Fb.size) {
			AddMode(x, 640, 480, 16);
			AddMode(x, 640, 448, 16);
			if ((x->Fb.flags & PS2NT_FBF_W704) && 704 * 480 * 2 <= x->Fb.size) {
				AddMode(x, 704, 480, 8);
				AddMode(x, 704, 480, 16);
			}
		}
	} else {
		AddMode(x, x->Fb.width, x->Fb.height, 8);
	}
	x->Cur = 0;
	x->HwPtr = (x->Fb.flags & PS2NT_FBF_HWPTR) != 0;
	Ps2Print("PS2VID: frame buffer %08x+%x, flags %x, %u modes (640x480%s%s%s), desktop %u rows%s\n", x->Fb.phys,
		 x->Fb.size, x->Fb.flags, x->NumModes, x->NumModes > 1 ? ", 640x448" : "", x->NumModes > 4 ? ", 704x480" : "",
		 x->NumModes > 2 ? "; 8 and 16 bpp" : "",
		 PrefRows(x), x->HwPtr ? ", hardware pointer" : "");
	Ps2VidRegistry(x);
	return NO_ERROR;
}

__attribute__((section("INIT")))
ULONG DriverEntry(PVOID Context1, PVOID Context2)
{
	VIDEO_HW_INITIALIZATION_DATA h;
	ULONG r;
	memset(&h, 0, sizeof(h));
	h.HwInitDataSize = sizeof(h);
	h.AdapterInterfaceType = Internal;
	h.HwFindAdapter = Ps2VidFindAdapter;
	h.HwInitialize = Ps2VidInitialize;
	h.HwInterrupt = NULL;
	h.HwStartIO = Ps2VidStartIo;
	h.HwDeviceExtensionSize = sizeof(PS2VID_EXTENSION);
	h.StartingDeviceNumber = 0;
	h.HwResetHw = Ps2VidResetHw;
	r = VideoPortInitialize(Context1, Context2, &h, NULL);
	Ps2Print("PS2VID: VideoPortInitialize = %08x\n", r);
	return r;
}
