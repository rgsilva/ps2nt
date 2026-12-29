#!/usr/bin/env python3
"""The supported NT 4.0 MIPS CD and its kernel build (docs/kernel-builds.md).

  kcatalog.py list                    one line per build
  kcatalog.py get KEY FIELD           a field (paths absolute); KEY = wks
  kcatalog.py iso                     path of the user's CD image ($NTCD, NTWKS40A.ISO or NTWKS40A.iso
                                      in the project folder), checked by its SHA-256
  kcatalog.py ident FILE              KEY of a kernel file
  kcatalog.py stock|dbg KEY           path of the kernel (.DBG file); taken from the CD image if missing

A build is found by the PE TimeDateStamp and SizeOfImage of the kernel (data file `image` and
`kernel` lines). Exit status 1: unknown build or file.
"""
import hashlib, os, re, struct, subprocess, sys, tempfile

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))

# loaded = SizeOfImage after the loader drops .reloc ("ARC: LB module ntoskrnl.exe ... size", seen)
BUILDS = [
    dict(key="wks", medium="Workstation", data="ntoskrnl-0013fb59.patches",
         isosha="99f3ae39b3eff0d4ff617af97f4639969fd628ef92366cde9fd7a9f4032a527d",
         stock="nt/wks/NTOSKRNL.EXE", dbg="nt/wks/NTOSKRNL.DBG", symdir="nt/wks", loaded=0x122000),
]
ISO_PATH = {"stock": "/MIPS/NTOSKRNL.EXE", "dbg": "/SUPPORT/DEBUG/MIPS/SYMBOLS/EXE/NTOSKRNL.DBG"}
ISO_NAMES = ("NTWKS40A.ISO", "NTWKS40A.iso")
PATHS = ("data", "stock", "dbg", "symdir")
DEFAULT = "wks"


def load_data(path):
    """({size, checksum, timestamp or None[, sizeofimage, kge, kge_size, cause_off]}, rows)."""
    image, kernel, rows = None, None, []
    for n, line in enumerate(open(path), 1):
        s = line.split("#", 1)[0].strip()
        if not s:
            continue
        f = s.split(";")
        w = f[0].split()
        if w[0] == "image":
            image = dict(size=int(w[1], 0), checksum=int(w[2], 0),
                         timestamp=int(w[3], 0) if len(w) > 3 else None)
            continue
        if w[0] == "kernel":
            kernel = dict(sizeofimage=int(w[1], 0), kge=int(w[2], 0), kge_size=int(w[3], 0),
                          cause_off=int(w[4], 0))
            continue
        if len(w) != 6:
            sys.exit("kcatalog: %s:%d: bad line" % (path, n))
        rows.append(dict(grp=w[0], va=int(w[1], 16), off=int(w[2], 16), old=int(w[3], 16),
                         new=int(w[4], 16), where=w[5], insn=f[1].strip() if len(f) > 1 else "",
                         note=";".join(f[2:]).strip() if len(f) > 2 else ""))
    if image is None:
        sys.exit("kcatalog: %s: no image line" % path)
    if kernel:
        image.update(kernel)
    return image, rows


def _load():
    for b in BUILDS:
        if "rows" in b:
            continue
        img, rows = load_data(os.path.join(HERE, b["data"]))
        b.update(img)
        b["rows"] = rows
    return BUILDS


def build(key):
    for b in _load():
        if b["key"] == key:
            return b
    raise KeyError(key)


def path(b, field):
    v = b[field]
    return os.path.join(HERE, v) if field == "data" else os.path.join(ROOT, v)


def pe_ident(data):
    """(TimeDateStamp, SizeOfImage, CheckSum) of a PE image, or None"""
    if len(data) < 0x40 or data[:2] != b"MZ":
        return None
    pe = struct.unpack_from("<I", data, 0x3c)[0]
    if data[pe:pe + 4] != b"PE\0\0" or len(data) < pe + 24 + 68:
        return None
    opt = pe + 24
    return (struct.unpack_from("<I", data, pe + 8)[0], struct.unpack_from("<I", data, opt + 56)[0],
            struct.unpack_from("<I", data, opt + 64)[0])


def by_ident(timestamp, sizeofimage=None):
    for b in _load():
        if b["timestamp"] == timestamp and (sizeofimage is None or b["sizeofimage"] == sizeofimage):
            return b
    return None


def from_log(lines, default=DEFAULT):
    """build of a ps2arc log: the HAL's kernel line, else the loader block size of ntoskrnl.exe"""
    size = None
    for ln in lines:
        m = re.search(r"HAL: kernel .*TimeDateStamp ([0-9a-f]{8})", ln)
        if m:
            b = by_ident(int(m.group(1), 16))
            if b:
                return b
        m = re.search(r"ARC: LB module ntoskrnl\.exe\s+base [0-9a-f]+ entry [0-9a-f]+ size ([0-9a-f]+)", ln)
        if m and size is None:
            size = int(m.group(1), 16)
    for b in _load():
        if size is not None and b["loaded"] == size:
            return b
    return build(default)


def ident_file(fn):
    i = pe_ident(open(fn, "rb").read())
    return by_ident(i[0], i[1]) if i else None


def iso_path():
    """the user's CD image, or None"""
    env = os.environ.get("NTCD")
    for p in ([env] if env else [os.path.join(ROOT, n) for n in ISO_NAMES]):
        if os.path.isfile(p):
            return os.path.abspath(p)
    return None


def iso_check(p):
    """build of the CD image P by its SHA-256, or None; the result is kept in the temporary folder"""
    st = os.stat(p)
    note = os.path.join(tempfile.gettempdir(), "ps2nt-iso-%d-%x-%x" % (os.getuid(), st.st_ino, st.st_size))
    key = "%d %s" % (st.st_mtime_ns, os.path.realpath(p))
    try:
        k, h = open(note).read().split("\n")[:2]
    except (OSError, ValueError):
        k = h = ""
    if k != key:
        m = hashlib.sha256()
        with open(p, "rb") as f:
            for d in iter(lambda: f.read(1 << 22), b""):
                m.update(d)
        h = m.hexdigest()
        with open(note, "w") as f:
            f.write("%s\n%s\n" % (key, h))
    return next((b for b in BUILDS if b["isosha"] == h), None), h


def iso_file(src, fn):
    """fn (made from the file src of the CD image if missing, compressed files expanded)"""
    if not os.path.exists(fn):
        iso = iso_path()
        if not iso:
            raise SystemExit("kcatalog: no %s and no CD image (NTCD=)" % os.path.relpath(fn, ROOT))
        data = b""
        for name in (src, src + ";1", src[:-1] + "_", src[:-1] + "_;1"):
            data = subprocess.run(["isoinfo", "-i", iso, "-x", name], capture_output=True).stdout
            if data:
                break
        else:
            raise SystemExit("kcatalog: %s: no %s" % (iso, src))
        if data[:4] == b"MSCF":
            with tempfile.TemporaryDirectory() as t:
                open(os.path.join(t, "a.cab"), "wb").write(data)
                subprocess.run(["cabextract", "-q", "-d", os.path.join(t, "x"), os.path.join(t, "a.cab")], check=True)
                data = open(os.path.join(t, "x", os.listdir(os.path.join(t, "x"))[0]), "rb").read()
        os.makedirs(os.path.dirname(fn), exist_ok=True)
        open(fn + ".tmp", "wb").write(data)
        os.replace(fn + ".tmp", fn)
        print("kcatalog: %s <- %s of the CD image" % (os.path.relpath(fn, ROOT), src), file=sys.stderr)
    return fn


def from_iso(b, field):
    return iso_file(ISO_PATH[field], path(b, field))


def stock_file(b):
    return from_iso(b, "stock")


def main():
    a = sys.argv[1:]
    if not a:
        sys.exit(__doc__)
    try:
        if a[0] == "list":
            for b in _load():
                print("%s %-11s TimeDateStamp %08x SizeOfImage %08x size %d CheckSum %08x" % (
                    b["key"], b["medium"], b["timestamp"], b["sizeofimage"], b["size"], b["checksum"]))
        elif a[0] == "get" and len(a) == 3:
            b = build(a[1])
            print(path(b, a[2]) if a[2] in PATHS else b[a[2]])
        elif a[0] == "iso" and len(a) == 1:
            p = iso_path()
            if not p:
                sys.exit("No Windows NT CD image. Put your own Windows NT 4.0 Workstation CD image as %s into %s,\n"
                         "or set NTCD=/path/to/image. This project does not contain it." % (ISO_NAMES[0], ROOT))
            b, h = iso_check(p)
            if not b:
                print("WARNING: %s is not the known Workstation CD image:\n  SHA-256 %s\n  known   %s\n"
                      "  The HAL stops when the kernel build is another one." % (p, h, BUILDS[0]["isosha"]), file=sys.stderr)
            print(p)
        elif a[0] == "ident" and len(a) == 2:
            b = ident_file(a[1])
            if not b:
                sys.exit(1)
            print(b["key"])
        elif a[0] in ISO_PATH and len(a) == 2:
            print(from_iso(build(a[1]), a[0]))
        else:
            sys.exit(__doc__)
    except KeyError as e:
        print("kcatalog: unknown build or field %s" % e, file=sys.stderr)
        sys.exit(1)


if __name__ == "__main__":
    main()
