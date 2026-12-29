#!/usr/bin/env python3
"""Compare ntsdk/inc/ndis.h with the DDK NDIS headers: sizes, offsets and constants.

Usage: ndischeck.py [--ddk DIR]   (default ddk/tree/ddk of the tree)
Both headers are compiled with mipsel-linux-gnu-gcc -mabi=32 (the o32 layout of the MS MIPS
compiler: natural alignment). The DDK side gets a lower-case copy of its include files with CR and
^Z removed and empty stubs for the C library headers it names. Exit status 0 = all equal.
"""
import os, re, subprocess, sys, tempfile, struct, argparse

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))

O = "__builtin_offsetof"
# (our expression, DDK expression or None = the same text)
CHECKS = [
    ("sizeof(NDIS_STATUS)", None), ("sizeof(NDIS_HANDLE)", None), ("sizeof(NDIS_OID)", None),
    ("sizeof(NDIS_STRING)", None), ("sizeof(NDIS_PHYSICAL_ADDRESS)", None),
    ("sizeof(MDL)", None), (O + "(MDL, Next)", None), (O + "(MDL, Size)", None), (O + "(MDL, MdlFlags)", None),
    (O + "(MDL, MappedSystemVa)", None), (O + "(MDL, StartVa)", None), (O + "(MDL, ByteCount)", None),
    (O + "(MDL, ByteOffset)", None), ("MDL_MAPPED_TO_SYSTEM_VA", None), ("MDL_SOURCE_IS_NONPAGED_POOL", None),
    ("sizeof(NDIS_MEDIUM)", None), ("NdisMedium802_3", None), ("NdisMediumIrda", None),
    ("NdisInterfaceInternal", None), ("sizeof(NDIS_INTERFACE_TYPE)", None),
    ("NdisHardwareStatusReady", None), ("NdisHardwareStatusNotReady", None),
    ("NdisMediaStateConnected", None), ("NdisMediaStateDisconnected", None),
    ("sizeof(NDIS_PACKET_PRIVATE)", None),
] + [(O + "(NDIS_PACKET_PRIVATE, %s)" % f, None) for f in
     "PhysicalCount TotalLength Head Tail Pool Count Flags ValidCounts NdisPacketFlags NdisPacketOobOffset".split()] + [
    ("sizeof(NDIS_PACKET)", None), (O + "(NDIS_PACKET, Private)", None), (O + "(NDIS_PACKET, MiniportReserved)", None),
    (O + "(NDIS_PACKET, WrapperReserved)", None), (O + "(NDIS_PACKET, ProtocolReserved)", None),
    ("sizeof(NDIS_MINIPORT_TIMER)", None),
] + [(O + "(NDIS_MINIPORT_TIMER, %s)" % f, None) for f in
     "Timer Dpc MiniportTimerFunction MiniportTimerContext Miniport NextDeferredTimer".split()] + [
    ("sizeof(NDIS30_MINIPORT_CHARACTERISTICS)", None),
] + [(O + "(NDIS30_MINIPORT_CHARACTERISTICS, %s)" % f, None) for f in
     ("MajorNdisVersion MinorNdisVersion Reserved CheckForHangHandler DisableInterruptHandler "
      "EnableInterruptHandler HaltHandler HandleInterruptHandler InitializeHandler ISRHandler "
      "QueryInformationHandler ReconfigureHandler ResetHandler SendHandler SetInformationHandler "
      "TransferDataHandler").split()] + [
    ("sizeof(NDIS40_MINIPORT_CHARACTERISTICS)", None),
    (O + "(NDIS40_MINIPORT_CHARACTERISTICS, Ndis30Chars.SendHandler)", O + "(NDIS40_MINIPORT_CHARACTERISTICS, SendHandler)"),
    (O + "(NDIS40_MINIPORT_CHARACTERISTICS, ReturnPacketHandler)", None),
    (O + "(NDIS40_MINIPORT_CHARACTERISTICS, SendPacketsHandler)", None),
    (O + "(NDIS40_MINIPORT_CHARACTERISTICS, AllocateCompleteHandler)", None),
    ("NDIS_MINIPORT_BLOCK_ETHDB", O + "(NDIS_MINIPORT_BLOCK, EthDB)"),
]
CONSTS = ("NDIS_STATUS_SUCCESS NDIS_STATUS_PENDING NDIS_STATUS_NOT_RECOGNIZED NDIS_STATUS_NOT_COPIED "
          "NDIS_STATUS_NOT_ACCEPTED NDIS_STATUS_MEDIA_CONNECT NDIS_STATUS_MEDIA_DISCONNECT NDIS_STATUS_FAILURE "
          "NDIS_STATUS_RESOURCES NDIS_STATUS_NOT_SUPPORTED NDIS_STATUS_BAD_VERSION NDIS_STATUS_BAD_CHARACTERISTICS "
          "NDIS_STATUS_ADAPTER_NOT_FOUND NDIS_STATUS_MULTICAST_FULL NDIS_STATUS_INVALID_PACKET "
          "NDIS_STATUS_INVALID_LENGTH NDIS_STATUS_INVALID_DATA NDIS_STATUS_BUFFER_TOO_SHORT NDIS_STATUS_INVALID_OID "
          "NDIS_STATUS_UNSUPPORTED_MEDIA").split()
DEFS = os.path.join(ROOT, "ntsdk", "inc", "ndis.h")
for name in re.findall(r"^#define\s+((?:OID_|NDIS_PACKET_TYPE_|NDIS_MAC_OPTION_)\w+)\s", open(DEFS).read(), re.M):
    CONSTS.append(name)
CHECKS += [(c, None) for c in CONSTS]

DDK_PRE = """typedef unsigned short wchar_t;
#define _MIPS_ 1
#define MIPS 1
#define _M_MRX000 4000
#define R4000 1
#define NDIS_MINIPORT_DRIVER 1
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
#include <ndis.h>
"""
CC = ["mipsel-linux-gnu-gcc", "-mabi=32", "-fms-extensions", "-w", "-nostdinc", "-c"]


def ddk_view(ddk, out):
    for sub in ("inc", os.path.join("src", "network", "inc")):
        d = os.path.join(ddk, sub)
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
    for stub in ("ctype.h", "string.h", "stdarg.h", "stddef.h", "stdlib.h", "stdio.h"):
        p = os.path.join(out, stub)
        if not os.path.exists(p):
            open(p, "w").close()


def values(src, incs, tmp, tag):
    c = os.path.join(tmp, tag + ".c")
    o = os.path.join(tmp, tag + ".o")
    b = os.path.join(tmp, tag + ".bin")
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
    a = ap.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        inc = os.path.join(tmp, "ddkinc")
        os.mkdir(inc)
        ddk_view(a.ddk, inc)
        mine = values(table("#include <ndis.h>\n", [m for m, _ in CHECKS]), [os.path.join(ROOT, "ntsdk", "inc")],
                      tmp, "ntsdk")
        ref = values(table(DDK_PRE, [d or m for m, d in CHECKS]), [inc], tmp, "ddk")
    bad = 0
    for (m, d), x, y in zip(CHECKS, mine, ref):
        if x != y:
            bad += 1
            print("DIFFERENT %-60s ntsdk 0x%x DDK 0x%x" % (m, x, y))
    print("ndischeck: %d checks, %d different" % (len(CHECKS), bad))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
