"""Single-file Microsoft cabinets (the *.??_ files of the NT 4.0 CDs): read and write (MSZIP)."""
import struct, zlib

BLOCK = 32768


def checksum(data, seed=0):
    c = seed
    n = len(data) & ~3
    for (w,) in struct.iter_unpack("<I", data[:n]):
        c ^= w
    ul = 0
    for b in data[n:]:
        ul = (ul << 8) | b
    return c ^ ul


def is_cab(data):
    return data[:4] == b"MSCF"


def info(data):
    """(name, size, date, time, attribs, folder type) of the one file of a cabinet."""
    if not is_cab(data):
        raise ValueError("not a cabinet")
    coff_files, = struct.unpack_from("<I", data, 16)
    nfolders, nfiles, flags = struct.unpack_from("<HHH", data, 26)
    if nfolders != 1 or nfiles != 1 or flags:
        raise ValueError("not a plain single-file cabinet")
    typ, = struct.unpack_from("<H", data, 36 + 6)
    size, _, _, date, time, attr = struct.unpack_from("<IIHHHH", data, coff_files)
    e = data.index(b"\0", coff_files + 16)
    return data[coff_files + 16:e].decode("latin1"), size, date, time, attr, typ


def unpack(data):
    """Contents of the one file (MSZIP or stored)."""
    name, size, date, time, attr, typ = info(data)
    start, nblocks = struct.unpack_from("<IH", data, 36)
    out = bytearray()
    d = None
    p = start
    for _ in range(nblocks):
        cs, cb, ub = struct.unpack_from("<IHH", data, p)
        blk = data[p + 8:p + 8 + cb]
        if cs and checksum(data[p + 4:p + 8], checksum(blk)) != cs:
            raise ValueError("cabinet block checksum")
        if typ & 15 == 0:
            out += blk
        elif typ & 15 == 1:
            if blk[:2] != b"CK":
                raise ValueError("MSZIP block without CK")
            zd = zlib.decompressobj(-15, zdict=bytes(out[-BLOCK:])) if out else zlib.decompressobj(-15)
            r = zd.decompress(blk[2:])
            if len(r) != ub:
                raise ValueError("MSZIP block size")
            out += r
        else:
            raise ValueError("compression type %d" % typ)
        p += 8 + cb
    if len(out) != size:
        raise ValueError("cabinet size")
    return bytes(out)


def pack(name, data, date=0, time=0, attr=0x20):
    """A single-file MSZIP cabinet; every block is an independent deflate stream."""
    nm = name.encode("latin1") + b"\0"
    blocks = []
    for k in range(0, max(len(data), 1), BLOCK):
        raw = data[k:k + BLOCK]
        c = zlib.compressobj(9, zlib.DEFLATED, -15)
        z = b"CK" + c.compress(raw) + c.flush()
        hdr = struct.pack("<HH", len(z), len(raw))
        blocks.append(struct.pack("<I", checksum(hdr, checksum(z))) + hdr + z)
    coff_files = 36 + 8
    coff_data = coff_files + 16 + len(nm)
    total = coff_data + sum(len(b) for b in blocks)
    head = struct.pack("<4sIIIIIBBHHHHH", b"MSCF", 0, total, 0, coff_files, 0, 3, 1, 1, 1, 0, 0, 0)
    folder = struct.pack("<IHH", coff_data, len(blocks), 1)
    f = struct.pack("<IIHHHH", len(data), 0, 0, date, time, attr) + nm
    return head + folder + f + b"".join(blocks)
