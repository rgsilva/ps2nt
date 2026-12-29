#!/usr/bin/env python3
"""Writes a sparse disk image: MBR + partition 1 (a FAT image made by mkfs.fat) + free space.

  mkdisk.py OUT.img SIZE_MB PART.img

Geometry as NT's SCSI class driver uses it (32 sectors per track, 64 heads: 1 MB cylinders).
Partition 1 starts at LBA 32 (head 1) and ends on a cylinder boundary.
"""
import struct, sys

SPT, HEADS = 32, 64
START = SPT


def chs(lba):
    c, r = divmod(lba, SPT * HEADS)
    h, s = divmod(r, SPT)
    c = min(c, 1023)
    return bytes([h, ((s + 1) & 0x3f) | ((c >> 2) & 0xc0), c & 0xff])


def main():
    out, size_mb, part = sys.argv[1], int(sys.argv[2]), sys.argv[3]
    data = open(part, "rb").read()
    n = len(data) // 512
    if (START + n) % (SPT * HEADS):
        sys.exit("mkdisk: partition must end on a 1 MB boundary (size = k MB - 16 KB)")
    total = size_mb * 2048
    mbr = bytearray(512)
    ptype = 0x04 if n < 65536 else 0x06
    mbr[446:462] = struct.pack("<B3sB3sII", 0x80, chs(START), ptype, chs(START + n - 1), START, n)
    mbr[440:444] = struct.pack("<I", 0x4b534450)  # disk signature "PDSK"
    mbr[510:512] = b"\x55\xaa"
    with open(out, "wb") as f:
        f.write(mbr)
        f.seek(START * 512)
        f.write(data)
        f.truncate(total * 512)
    print("mkdisk: %s: %d MB, partition 1 type %02x, LBA %d, %d sectors" % (out, size_mb, ptype, START, n))


if __name__ == "__main__":
    main()
