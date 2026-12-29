#!/usr/bin/env python3
"""Prints the byte offset of the NT partition (first logical partition: D:) of a disk image, for
mtools: mcopy -i DISK@@OFFSET. ntpart.py DISK.img"""
import struct, sys

d = open(sys.argv[1], "rb")
mbr = d.read(512)
for i in range(4):
    typ, lba = mbr[446 + 16 * i + 4], struct.unpack_from("<I", mbr, 446 + 16 * i + 8)[0]
    if typ in (5, 15):
        d.seek(lba * 512)
        ebr = d.read(512)
        print((lba + struct.unpack_from("<I", ebr, 446 + 8)[0]) * 512)
        sys.exit(0)
sys.exit("no extended partition")
