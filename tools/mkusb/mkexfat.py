#!/usr/bin/env python3
"""Minimal exFAT formatter for test images (no mkfs.exfat here): writes an exFAT volume into an
image file at a sector offset and copies files into one folder. Each file is one contiguous run
of clusters (NoFatChain), as Windows writes a file copied to a fresh stick.

  mkexfat.py IMG START_SECTOR SECTORS [--cluster-kb 32] [--label PS2NT] [--dir PS2NT]
             [--gap-mb 0] FILE...

--gap-mb leaves that many MB free before the first file (files far from the start).
Only for reading by FatFs (ps2sdk bdmfs_fatfs); the up-case table holds the first 128 code points.
"""
import argparse
import os
import struct
import time

SS = 512


def boot_checksum(sectors):
    c = 0
    for i, b in enumerate(sectors):
        if i in (106, 107, 112):
            continue
        c = (((c << 31) | (c >> 1)) + b) & 0xFFFFFFFF
    return c


def set_checksum(entries):
    c = 0
    for i, b in enumerate(entries):
        if i in (2, 3):
            continue
        c = (((c << 15) | (c >> 1)) + b) & 0xFFFF
    return c


def name_hash(name):
    h = 0
    for ch in name.upper():
        u = ord(ch)
        for b in (u & 0xFF, u >> 8):
            h = (((h << 15) | (h >> 1)) + b) & 0xFFFF
    return h


def dos_time(t):
    tm = time.localtime(t)
    return ((tm.tm_year - 1980) << 25) | (tm.tm_mon << 21) | (tm.tm_mday << 16) | (tm.tm_hour << 11) | \
        (tm.tm_min << 5) | (tm.tm_sec // 2)


def file_set(name, attr, first, size, alloc, contiguous, ts):
    n = (len(name) + 14) // 15
    e = bytearray(32 * (2 + n))
    e[0] = 0x85
    e[1] = 1 + n
    struct.pack_into("<H", e, 4, attr)
    struct.pack_into("<III", e, 8, ts, ts, ts)
    s = 32
    e[s] = 0xC0
    e[s + 1] = 0x01 | (0x02 if contiguous else 0)
    e[s + 3] = len(name)
    struct.pack_into("<H", e, s + 4, name_hash(name))
    struct.pack_into("<Q", e, s + 8, size)
    struct.pack_into("<I", e, s + 20, first)
    struct.pack_into("<Q", e, s + 24, size)
    for k in range(n):
        o = 64 + 32 * k
        e[o] = 0xC1
        part = name[15 * k:15 * k + 15]
        for j, ch in enumerate(part):
            struct.pack_into("<H", e, o + 2 + 2 * j, ord(ch))
    struct.pack_into("<H", e, 2, set_checksum(e))
    return bytes(e)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("img")
    ap.add_argument("start", type=int)
    ap.add_argument("sectors", type=int)
    ap.add_argument("--cluster-kb", type=int, default=32)
    ap.add_argument("--label", default="PS2NT")
    ap.add_argument("--dir", default="PS2NT")
    ap.add_argument("--gap-mb", type=int, default=0)
    ap.add_argument("files", nargs="*")
    a = ap.parse_intermixed_args()
    spc = a.cluster_kb * 1024 // SS
    shift = spc.bit_length() - 1
    assert 1 << shift == spc
    cs = spc * SS
    vol = a.sectors
    fat_off = 128
    clusters = (vol - fat_off) // spc
    fat_len = ((clusters + 2) * 4 + SS - 1) // SS
    heap = fat_off + fat_len
    heap = (heap + spc - 1) // spc * spc
    clusters = (vol - heap) // spc
    used = []  # (first, count, chained)
    nxt = [2]

    def alloc(nbytes, chained):
        n = max(1, (nbytes + cs - 1) // cs)
        first = nxt[0]
        nxt[0] += n
        assert nxt[0] - 2 <= clusters, "volume full"
        used.append((first, n, chained))
        return first, n

    bm_len = (clusters + 7) // 8
    bm_first, _ = alloc(bm_len, True)
    up = bytearray(256)
    for i in range(128):
        struct.pack_into("<H", up, 2 * i, ord(chr(i).upper()) if 0x61 <= i <= 0x7A else i)
    up_sum = 0
    for b in up:
        up_sum = (((up_sum << 31) | (up_sum >> 1)) + b) & 0xFFFFFFFF
    up_first, _ = alloc(len(up), True)
    root_first, _ = alloc(cs, True)
    dir_first, _ = alloc(cs, True)
    if a.gap_mb:
        nxt[0] += a.gap_mb * 1024 * 1024 // cs
    files = []
    for f in a.files:
        size = os.path.getsize(f)
        first, n = alloc(size, False)
        files.append((f, size, first, n))
    with open(a.img, "r+b") as img:
        def wr(sector, data):
            img.seek((a.start + sector) * SS)
            img.write(data)

        def cl(c):
            return heap + (c - 2) * spc

        bs = bytearray(SS * 12)
        bs[0:3] = b"\xEB\x76\x90"
        bs[3:11] = b"EXFAT   "
        struct.pack_into("<QQIIIIIIHHBBBBB", bs, 64, a.start, vol, fat_off, fat_len, heap, clusters, root_first,
                         0x50533254, 0x0100, 0, 9, shift, 1, 0x80, 0)
        bs[510:512] = b"\x55\xAA"
        for k in range(1, 9):
            bs[SS * k + 510:SS * k + 512] = b"\x55\xAA"
        c = boot_checksum(bs[:SS * 11])
        bs[SS * 11:] = struct.pack("<I", c) * (SS // 4)
        wr(0, bs)
        wr(12, bs)
        fat = bytearray(fat_len * SS)
        struct.pack_into("<II", fat, 0, 0xFFFFFFF8, 0xFFFFFFFF)
        for first, n, chained in used:
            if not chained:
                continue
            for k in range(n):
                struct.pack_into("<I", fat, 4 * (first + k), first + k + 1 if k < n - 1 else 0xFFFFFFFF)
        wr(fat_off, fat)
        bm = bytearray(bm_len)
        for first, n, _ in used:
            for k in range(n):
                i = first + k - 2
                bm[i >> 3] |= 1 << (i & 7)
        wr(cl(bm_first), bm)
        wr(cl(up_first), up)
        ts = dos_time(time.time())
        root = bytearray(cs)
        o = 0
        lab = bytearray(32)
        lab[0] = 0x83
        lab[1] = len(a.label)
        for j, ch in enumerate(a.label[:11]):
            struct.pack_into("<H", lab, 2 + 2 * j, ord(ch))
        root[o:o + 32] = lab
        o += 32
        e = bytearray(32)
        e[0] = 0x81
        struct.pack_into("<IQ", e, 20, bm_first, bm_len)
        root[o:o + 32] = e
        o += 32
        e = bytearray(32)
        e[0] = 0x82
        struct.pack_into("<I", e, 4, up_sum)
        struct.pack_into("<IQ", e, 20, up_first, len(up))
        root[o:o + 32] = e
        o += 32
        s = file_set(a.dir, 0x10, dir_first, cs, cs, False, ts)
        root[o:o + len(s)] = s
        wr(cl(root_first), root)
        d = bytearray(cs)
        o = 0
        for f, size, first, n in files:
            s = file_set(os.path.basename(f), 0x20, first, size, n * cs, True, ts)
            assert o + len(s) <= cs, "folder cluster full"
            d[o:o + len(s)] = s
            o += len(s)
        wr(cl(dir_first), d)
        for f, size, first, n in files:
            with open(f, "rb") as src:
                img.seek((a.start + cl(first)) * SS)
                while True:
                    b = src.read(1 << 20)
                    if not b:
                        break
                    if b.count(0) == len(b):
                        img.seek(len(b), 1)
                    else:
                        img.write(b)
        img.seek(0, 2)
    print(f"mkexfat: {vol} sectors from {a.start}, cluster {a.cluster_kb} KB, {clusters} clusters, "
          f"{len(files)} files in /{a.dir}, first file at cluster {files[0][2] if files else 0}")


if __name__ == "__main__":
    main()
