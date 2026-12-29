#!/usr/bin/env python3
"""The base relocation algorithm of osloader.exe (LdrProcessRelocationBlock 0x8060fcb0, jump
table 0x80641d48) and of NTOSKRNL.EXE (LdrProcessRelocationBlock 0x863a4, same code), in Python.

Usage: relocsim.py IMAGE_A IMAGE_B
  Loads A as osloader does (headers + each section's min(VirtualSize, SizeOfRawData) bytes,
  zero tail), relocates it to B's ImageBase, and compares with B's memory image.
  Header fields ImageBase and CheckSum and the .reloc section (HIGHADJ parameters are the
  link-time low halves) are expected to differ; everything else must match.
"""
import sys, os, struct

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pefmt import PE  # noqa: E402


class RelocError(Exception):
    pass


def u32(x):
    return x & 0xffffffff


def sra(x, n):
    x = u32(x)
    if x & 0x80000000:
        x -= 1 << 32
    return x >> n


def process_block(mem, va_rva, ents, delta):
    """One block. mem is the image indexed by RVA. Mirrors the osloader routine word by word:
    type 0 skip, 1 HIGH, 2 LOW, 3 HIGHLOW (unaligned lwl/lwr), 4 HIGHADJ (takes the next entry,
    adds 0x8000), 5 MIPS_JMPADDR; any other type fails (the routine returns NULL)."""
    i = 0
    n = len(ents)
    while i < n:
        e = ents[i]
        t = e >> 12
        a = va_rva + (e & 0xfff)
        if t == 0:
            pass
        elif t == 1:
            v = struct.unpack_from("<H", mem, a)[0] << 16
            v = u32(v + delta)
            struct.pack_into("<H", mem, a, sra(v, 16) & 0xffff)
        elif t == 2:
            v = struct.unpack_from("<h", mem, a)[0]
            struct.pack_into("<H", mem, a, u32(v + delta) & 0xffff)
        elif t == 3:
            v = struct.unpack_from("<I", mem, a)[0]
            struct.pack_into("<I", mem, a, u32(v + delta))
        elif t == 4:
            if i + 1 >= n:
                raise RelocError("HIGHADJ without parameter at rva 0x%x" % a)
            v = struct.unpack_from("<H", mem, a)[0] << 16
            p = ents[i + 1]
            p = p - 0x10000 if p & 0x8000 else p
            v = u32(v + p + delta + 0x8000)
            struct.pack_into("<H", mem, a, sra(v, 16) & 0xffff)
            i += 1
        elif t == 5:
            w = struct.unpack_from("<I", mem, a)[0]
            v = u32(((w & 0x03ffffff) << 2) + delta)
            v = sra(v, 2) & 0x03ffffff
            struct.pack_into("<I", mem, a, (w & 0xfc000000) | v)
        else:
            raise RelocError("relocation type %d at rva 0x%x (osloader returns an error)" % (t, a))
        i += 1


def load_like_osloader(pe):
    """Memory image: SizeOfHeaders bytes of the file, then each section's
    min(VirtualSize, SizeOfRawData) bytes at its RVA (VirtualSize odd -> +1, 0 -> raw size)."""
    m = bytearray(pe.opt["SizeOfImage"])
    h = pe.opt["SizeOfHeaders"]
    m[:h] = pe.raw[:h]
    for s in pe.sections:
        vs, rs = s.vsize, s.rawsize
        if vs & 1:
            vs += 1
        if rs & 1:
            rs += 1
        if vs == 0:
            vs = rs
        n = 0 if s.rawptr == 0 else min(vs, rs)
        m[s.rva:s.rva + n] = pe.raw[s.rawptr:s.rawptr + n]
    return m


def relocate(pe, new_base, mem=None):
    if mem is None:
        mem = load_like_osloader(pe)
    delta = u32(new_base - pe.opt["ImageBase"])
    if delta == 0:
        return mem
    rva, size = pe.dir(5)
    if not rva or not size:
        raise RelocError("no relocation directory (osloader: STATUS_CONFLICTING_ADDRESSES)")
    p = 0
    while p < size:
        page, bsz = struct.unpack_from("<II", mem, rva + p)
        cnt = (bsz - 8) // 2
        ents = list(struct.unpack_from("<%dH" % cnt, mem, rva + p + 8))
        process_block(mem, page, ents, delta)
        p += bsz
    return mem


def header_mask(pe):
    """Offsets of ImageBase and CheckSum in the header (they differ between two links)."""
    o = pe.opt_off
    return [(o + 28, 4), (o + 64, 4)]


def compare(pa, pb, verbose=True):
    a, b = PE(pa), PE(pb)
    ma = relocate(a, b.opt["ImageBase"])
    mb = load_like_osloader(b)
    for off, n in header_mask(a):
        ma[off:off + n] = mb[off:off + n]
    # .reloc holds the link-time HIGHADJ parameters; the loader does not change it
    for s in b.sections:
        if s.name == ".reloc":
            ma[s.rva:s.rva + s.rawsize] = mb[s.rva:s.rva + s.rawsize]
    if len(ma) != len(mb):
        if verbose:
            print("size differs: 0x%x vs 0x%x" % (len(ma), len(mb)))
        return False
    diffs = [i for i in range(len(ma)) if ma[i] != mb[i]]
    if verbose:
        print("%s relocated 0x%08x -> 0x%08x vs %s: %d bytes compared, %d differ" % (
            os.path.basename(pa), a.opt["ImageBase"], b.opt["ImageBase"], os.path.basename(pb),
            len(ma), len(diffs)))
        for i in diffs[:20]:
            s = b.section_of(i)
            print("  rva 0x%06x (%s): 0x%02x vs 0x%02x" % (i, s.name if s else "hdr", ma[i], mb[i]))
    return not diffs


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    sys.exit(0 if compare(sys.argv[1], sys.argv[2]) else 1)
