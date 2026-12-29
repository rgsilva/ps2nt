#!/usr/bin/env python3
"""Cross-check ntlink's relocation processing against GNU ld.

Usage: ldcross.py [--ld mipsel-linux-gnu-ld] [ntlink options] OBJ.o ...
Links the objects with ntlink (in memory), then writes a GNU ld script that puts every input
section at the address ntlink gave it and defines the import symbols (__imp_X = IAT slot,
X = thunk) as absolute symbols. GNU ld links the same objects with it; the bytes of every input
section must be identical in both outputs.
"""
import sys, os, struct, subprocess, tempfile, argparse

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ntlink  # noqa: E402
import elfobj as E  # noqa: E402


def elf_sections(data):
    e_shoff, = struct.unpack_from("<I", data, 32)
    e_shentsize, e_shnum, e_shstrndx = struct.unpack_from("<HHH", data, 46)
    raw = [struct.unpack_from("<IIIIIIIIII", data, e_shoff + i * e_shentsize) for i in range(e_shnum)]
    st = raw[e_shstrndx]
    strtab = data[st[4]:st[4] + st[5]]
    out = []
    for n, typ, fl, addr, off, size, *_ in raw:
        name = strtab[n:strtab.index(b"\0", n)].decode()
        out.append((name, typ, addr, data[off:off + size] if typ != E.SHT_NOBITS else bytes(size)))
    return out


def main(argv):
    ld = "mipsel-linux-gnu-ld"
    if argv[:1] == ["--ld"]:
        ld, argv = argv[1], argv[2:]
    ap_argv = ["-o", os.devnull] + argv
    p = argparse.ArgumentParser()
    p.add_argument("-o", "--out")
    p.add_argument("--dll", action="store_true")
    p.add_argument("--base", type=lambda x: int(x, 0), default=0x10000)
    p.add_argument("--entry")
    p.add_argument("--def", dest="defs")
    p.add_argument("--lib", action="append")
    p.add_argument("--map")
    p.add_argument("--timestamp", type=lambda x: int(x, 0), default=0)
    p.add_argument("--allow-unwind-problems", action="store_true")
    p.add_argument("inputs", nargs="+")
    a = p.parse_args(ap_argv)
    L = ntlink.Linker(a)
    img = L.build()
    lines = ["SECTIONS {"]
    k = 0
    for pl in L.placed_all():
        nm = pl.obj.name
        if nm.endswith(")") and ".a(" in nm:
            arc, mem = nm[:-1].split(".a(", 1)
            nm = "%s.a:%s" % (arc, mem)
        lines.append('  .x%d 0x%x %s: { "%s"(%s) }' % (k, L.base + pl.rva,
                                                    "(NOLOAD) " if pl.sec.type == E.SHT_NOBITS else "",
                                                    nm, pl.sec.name))
        k += 1
    lines.append("  /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) "
                 "*(.note*) *(.mdebug*) }")
    lines.append("}")
    for lib in L.imports:
        for e in L.imports[lib]:
            lines.append("__imp_%s = 0x%x;" % (e["name"], L.base + L.iat_slot[(lib, e["name"])]))
    for n, r in L.thunk_rva.items():
        lines.append("%s = 0x%x;" % (n, L.base + r))
    for n, c in L.commons.items():
        lines.append("%s = 0x%x;" % (n, L.base + c.common_rva))
    with tempfile.TemporaryDirectory() as td:
        scr = os.path.join(td, "x.ld")
        out = os.path.join(td, "x.elf")
        open(scr, "w").write("\n".join(lines) + "\n")
        objs = [pl for pl in a.inputs]
        r = subprocess.run([ld, "-m", "elf32ltsmip", "-static", "-nostdlib", "--no-check-sections",
                            "-e", "0", "-T", scr, "-o", out] + objs, capture_output=True, text=True)
        if r.returncode:
            print(r.stderr)
            sys.exit("ldcross: GNU ld failed")
        secs = elf_sections(open(out, "rb").read())
    byaddr = {addr: data for name, typ, addr, data in secs if name.startswith(".x")}
    nbytes = 0
    bad = 0
    for pl in L.placed_all():
        if pl.sec.type == E.SHT_NOBITS:
            continue
        va = L.base + pl.rva
        mine = bytes(img[pl.rva:pl.rva + len(pl.data)])
        theirs = byaddr.get(va)
        nbytes += len(mine)
        if theirs != mine:
            bad += 1
            d = next((i for i, (x, y) in enumerate(zip(mine, theirs or b"")) if x != y), -1)
            print("DIFF %s(%s) at 0x%x, first diff +0x%x" % (pl.obj.name, pl.sec.name, va, d))
    print("ldcross: base 0x%08x, %d input sections, %d bytes, %d differ" % (
        L.base, k, nbytes, bad))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
