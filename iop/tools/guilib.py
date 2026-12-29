"""Screen access for GUI-mode tests in the patched PCSX2 (test tool only, not shipped).

- Pine: PCSX2 PINE socket ([EmuCore] EnablePINE, PINESlot): EE memory reads.
- grab(): the firmware shadow frame buffer (640x448 or 640x480, 8 bpp with its CLUT or 16 bpp), exact pixels.
- Font: Windows bitmap font (.FON, NE resources, FNT 2.0/3.0) glyphs.
- find_text(): exact search of a text string drawn with a bitmap font in the frame buffer.
- find_cursor(): the GDI software pointer (arrow) in the frame buffer.
- ocr(): reads a line of text from a box with a set of known glyphs.
"""
import os, re, shutil, socket, struct, subprocess, sys, tempfile

FB_VA = 0x81e00000
FB_W, FB_H = 640, 448  # FB_H: rows of the mode of the last grab()


class Pine:
    def __init__(self, slot):
        rt = os.environ.get("XDG_RUNTIME_DIR")
        self.path = (rt or "/tmp") + "/pcsx2.sock" + ("" if slot == 28011 else ".%d" % slot)
        self.s = None

    def connect(self):
        if self.s is None:
            s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            s.settimeout(30)
            s.connect(self.path)
            self.s = s

    def close(self):
        if self.s:
            self.s.close()
            self.s = None

    def _call(self, body, nret):
        self.connect()
        msg = struct.pack("<I", len(body) + 4) + body
        try:
            self.s.sendall(msg)
            hdr = self._recv(5)
            size, code = struct.unpack("<IB", hdr)
            data = self._recv(size - 5)
        except OSError:
            self.close()
            raise
        if code != 0:
            raise IOError("PINE: command failed")
        return data

    def _recv(self, n):
        out = b""
        while len(out) < n:
            b = self.s.recv(n - len(out))
            if not b:
                raise IOError("PINE: connection closed")
            out += b
        return out

    def read(self, va, n):
        """n bytes at EE virtual address va (multiple of 8)."""
        out = b""
        while n > 0:
            k = min(n, 8 * 40000)
            body = b"".join(struct.pack("<BI", 3, va + i) for i in range(0, k, 8))
            out += self._call(body, k)
            va += k
            n -= k
        return out

    def read32(self, va):
        return struct.unpack("<I", self._call(struct.pack("<BI", 2, va), 4))[0]


def csm1_index(i):
    """CLUT memory entry of palette index i (CSM1: entries 8-15 and 16-23 of each 32 swapped)."""
    b = i & 0x18
    if b == 0x08:
        return i + 8
    if b == 0x10:
        return i - 8
    return i


def rgb16(v, full=True):
    """GS output of a PSMCT16 texel (red bits 0-4): c << 3, times 132 / 128 with PS2FB16RANGE=1"""
    c = [(v & 31) << 3, ((v >> 5) & 31) << 3, ((v >> 10) & 31) << 3]
    return tuple((x * 132) >> 7 for x in c) if full else tuple(c)


class Frame:
    """pix: one byte per pixel (8 bpp: the palette index; 16 bpp: an index into clut made from the
    255 most frequent colours, all others share index 255); raw: 16 bpp pixel values or None"""

    def __init__(self, pix, clut, w=640, h=None, raw=None):
        self.w, self.h = w, h or len(pix) // w
        self.pix = pix
        self.clut = clut          # list of 256 (r, g, b)
        self.raw = raw
        self.rows = [pix[y * self.w:(y + 1) * self.w] for y in range(self.h)]

    def at(self, x, y):
        return self.pix[y * self.w + x]

    def rgb(self, x, y):
        if self.raw is not None:
            return rgb16(self.raw[y * self.w + x])
        return self.clut[self.at(x, y)]

    def rgb_row(self, y):
        if self.raw is not None:
            return [rgb16(v) for v in self.raw[y * self.w:(y + 1) * self.w]]
        return [self.clut[i] for i in self.rows[y]]

    def save(self, path):
        from PIL import Image
        if self.raw is not None:
            im = Image.new("RGB", (self.w, self.h))
            im.putdata([rgb16(v) for v in self.raw])
            im.save(path)
            return
        im = Image.frombytes("P", (self.w, self.h), self.pix)
        pal = []
        for r, g, b in self.clut:
            pal += [r, g, b]
        im.putpalette(pal)
        im.convert("RGB").save(path)

    def region_key(self, x, y, w, h):
        return b"".join(self.rows[yy][x:x + w] for yy in range(y, y + h))


def grab(pine, clut_va, h_va=None, w_va=None, bpp_va=None):
    """h_va, w_va, bpp_va: addresses of the firmware words fb_h, fb_w, fb_bpp (None: 448, 640, 8)"""
    global FB_H, FB_W
    import array
    from collections import Counter
    h = pine.read32(h_va) if h_va else 448
    w = pine.read32(w_va) if w_va else 640
    bpp = pine.read32(bpp_va) if bpp_va else 8
    FB_H = h if h in (448, 480) else 448
    FB_W = w if w in (640, 704) else 640
    if bpp == 16:
        raw = array.array("H", pine.read(FB_VA, FB_W * FB_H * 2))
        top = [v for v, _ in Counter(raw).most_common(255)]
        idx = {v: i for i, v in enumerate(top)}
        pix = bytes(idx.get(v, 255) for v in raw)
        clut = [rgb16(v) for v in top] + [(255, 0, 255)] * (256 - len(top))
        return Frame(pix, clut, FB_W, FB_H, raw)
    pix = pine.read(FB_VA, FB_W * FB_H)
    raw = pine.read(clut_va, 1024)
    mem = struct.unpack("<256I", raw)
    clut = []
    for i in range(256):
        c = mem[csm1_index(i)]
        clut.append((c & 0xff, (c >> 8) & 0xff, (c >> 16) & 0xff))
    return Frame(pix, clut, FB_W, FB_H)


class Font:
    """One bitmap font: glyph bitmaps as lists of rows of 0/1."""

    def __init__(self, height, ascent, first, glyphs, points, weight, italic):
        self.height, self.ascent, self.first = height, ascent, first
        self.glyphs = glyphs      # char code -> (width, rows)
        self.points, self.weight, self.italic = points, weight, italic

    def render(self, text, bold=False):
        """(width, rows) of the text; bold = GDI simulated bold (each glyph ORed with itself
        shifted right by one pixel, advance + 1)."""
        cols = []
        for ch in text:
            g = self.glyphs.get(ord(ch)) or self.glyphs.get(ord("?"))
            w, rows = g
            gw = w + (1 if bold else 0)
            for x in range(gw):
                col = []
                for y in range(self.height):
                    v = rows[y][x] if x < w else 0
                    if bold and x > 0 and x - 1 < w:
                        v = v or rows[y][x - 1]
                    col.append(v)
                cols.append(col)
        width = len(cols)
        rows = [[cols[x][y] for x in range(width)] for y in range(self.height)]
        return width, rows


def load_fon(path):
    """All FNT resources of a .FON file."""
    d = open(path, "rb").read()
    ne = struct.unpack_from("<I", d, 0x3c)[0]
    if d[ne:ne + 2] != b"NE":
        raise ValueError("not an NE file")
    rtab = ne + struct.unpack_from("<H", d, ne + 0x24)[0]
    shift = struct.unpack_from("<H", d, rtab)[0]
    p = rtab + 2
    fonts = []
    while True:
        typ, cnt = struct.unpack_from("<HH", d, p)
        if typ == 0:
            break
        p += 8
        for _ in range(cnt):
            off, ln = struct.unpack_from("<HH", d, p)
            p += 12
            if typ == 0x8008:
                fonts.append(parse_fnt(d[off << shift:(off << shift) + (ln << shift)]))
    return fonts


def parse_fnt(f):
    ver = struct.unpack_from("<H", f, 0)[0]
    points = struct.unpack_from("<H", f, 0x44)[0]
    ascent = struct.unpack_from("<H", f, 0x4a)[0]
    italic = f[0x50]
    weight = struct.unpack_from("<H", f, 0x53)[0]
    height = struct.unpack_from("<H", f, 0x58)[0]
    first, last = f[0x5f], f[0x60]
    tab = 0x76 if ver == 0x200 else 0x94
    ent = 4 if ver == 0x200 else 6
    glyphs = {}
    for i in range(last - first + 2):
        if ver == 0x200:
            w, off = struct.unpack_from("<HH", f, tab + i * ent)
        else:
            w, off = struct.unpack_from("<HI", f, tab + i * ent)
        rows = [[0] * w for _ in range(height)]
        for strip in range((w + 7) // 8):
            for y in range(height):
                b = f[off + strip * height + y]
                for bit in range(8):
                    x = strip * 8 + bit
                    if x < w and b & (0x80 >> bit):
                        rows[y][x] = 1
        glyphs[first + i] = (w, rows)
    return Font(height, ascent, first, glyphs, points, weight, italic)


_font_cache = {}


def nt_font(root, name="SSERIFE", points=8):
    """A font of the user's CD image (/MIPS/<name>.FO_), kept in iop/build/font."""
    key = (name, points)
    if key in _font_cache:
        return _font_cache[key]
    path = os.path.join(root, "iop", "build", "font", name + ".FON")
    if not os.path.exists(path):
        sys.path.insert(0, os.path.join(root, "tools", "ntpatch"))
        import kcatalog
        with open(os.path.join(tempfile.mkdtemp(prefix="ps2nt-font-"), "a.cab"), "wb") as f:
            for suffix in ("", ";1"):
                f.write(subprocess.run(["isoinfo", "-i", kcatalog.iso_path(), "-x", "/MIPS/%s.FO_%s" % (name, suffix)],
                                       capture_output=True).stdout)
        out = os.path.join(os.path.dirname(f.name), "x")
        subprocess.run(["cabextract", "-q", "-d", out, f.name], check=True, stdout=subprocess.DEVNULL)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        shutil.copyfile(os.path.join(out, os.listdir(out)[0]), path)
    fs = [f for f in load_fon(path) if f.points == points]
    if not fs:
        raise ValueError("no %d point font in %s" % (points, path))
    _font_cache[key] = fs[0]
    return fs[0]


def find_text(frame, font, text, bold=False, color=None, region=None, all_hits=False):
    """Positions (x, y) of the top-left corner of the text cell where every set pixel of the
    rendered text has one colour index and at least 80 % of the clear pixels have another.
    region = (x, y, w, h) limits the search."""
    w, rows = font.render(text, bold)
    h = font.height
    on = [[x for x in range(w) if rows[y][x]] for y in range(h)]
    ref = max(range(h), key=lambda y: len(on[y]))
    if not on[ref]:
        return []
    x0, y0, rw, rh = region or (0, 0, FB_W, FB_H)
    colors = [color] if color is not None else sorted(set(frame.pix))
    hits = []
    nclear = sum(w - len(on[y]) for y in range(h))
    for c in colors:
        cb = re.escape(bytes([c]))
        first = on[ref][0]
        pat = b"".join(cb if (i + first) in set(on[ref]) else b"." for i in range(on[ref][-1] - first + 1))
        rx = re.compile(b"(?=" + pat + b")", re.S)
        for yy in range(max(y0 - ref, 0) + ref, min(y0 + rh - (h - ref), FB_H - (h - ref)) + 1):
            row = frame.rows[yy]
            for m in rx.finditer(row, x0 + first, x0 + rw):
                x = m.start() - first
                ty = yy - ref
                if x < 0 or x + w > FB_W or ty < 0 or ty + h > FB_H:
                    continue
                ok, diff = True, 0
                for y in range(h):
                    r = frame.rows[ty + y]
                    for xx in on[y]:
                        if r[x + xx] != c:
                            ok = False
                            break
                    if not ok:
                        break
                if not ok:
                    continue
                for y in range(h):
                    r = frame.rows[ty + y]
                    s = set(on[y])
                    diff += sum(1 for xx in range(w) if xx not in s and r[x + xx] != c)
                if diff * 10 >= nclear * 8:
                    hits.append((x, ty, w, h, c))
                    if not all_hits:
                        return hits
    return hits


# NT 4.0 arrow as drawn by GDI here: row 0 "XX", row k "X" + k white + "X" (seen); hot spot = the
# top left pixel. ARROW_EDGE: length of the black left edge checked
ARROW_EDGE = 12


def find_cursor(frame):
    """Hot spot of the arrow pointer: black left edge of at least ARROW_EDGE pixels, black
    diagonal, white inside (colours by RGB: the palette can hold black and white more than once).
    None if not found."""
    tab = bytes(ord("X") if c == (0, 0, 0) else ord("W") if c == (255, 255, 255) else ord(".")
                for c in frame.clut)
    rows = [r.translate(tab) for r in frame.rows]
    for y in range(FB_H - ARROW_EDGE):
        row = rows[y]
        x = row.find(b"X")
        while 0 <= x < FB_W - 10:
            if rows[y][x:x + 2] == b"XX" and all(rows[y + k][x] == 88 for k in range(ARROW_EDGE)) and \
                    all(rows[y + k][x:x + k + 2] == b"X" + b"W" * k + b"X" for k in range(1, 9)):
                return x, y
            x = row.find(b"X", x + 1)
    return None


def ocr(frame, font, region, charset, color=None):
    """Text in region (x, y, w, h) using only the glyphs of charset, left to right; the glyph
    cells must start at the top of the region (y = region y)."""
    x0, y0, w, h = region
    best = ""
    glyphs = [(ch,) + font.render(ch) for ch in charset]
    cols = []
    x = x0
    out = ""
    while x < x0 + w:
        hit = None
        for ch, gw, rows in glyphs:
            if x + gw > FB_W:
                continue
            ons = [(xx, yy) for yy in range(font.height) for xx in range(gw) if rows[yy][xx]]
            if not ons:
                continue
            c = color if color is not None else frame.rows[y0 + ons[0][1]][x + ons[0][0]]
            if all(frame.rows[y0 + yy][x + xx] == c for xx, yy in ons):
                offs = sum(1 for yy in range(font.height) for xx in range(gw)
                           if not rows[yy][xx] and frame.rows[y0 + yy][x + xx] == c)
                if offs == 0 and (hit is None or len(ons) > hit[2]):
                    hit = (ch, gw, len(ons))
        if hit:
            out += hit[0]
            x += hit[1]
        else:
            x += 1
    return out
