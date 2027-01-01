"""user/picture, which reads GIF, PNG, JPEG and BMP: test/picture.elf reads
files from the disk with it. The pictures are made here, dot by dot."""

import math
import random
import re
import struct
import zlib

from octo import VM
from test_paint import make_bmp

# ---- what has to come out --------------------------------------------------


def places(file, screen):
    """Where the dots of a file begin on the screen, in 256ths of a dot."""
    return [i * screen * 256 // file for i in range(file + 1)]


def smaller(rows, h):
    """Less rows: each gets a part of all that it covers. Everything here is a
    whole number, so that it comes out as in user/picture/dots.c."""
    at = places(len(rows), h)
    out = [[0] * len(rows[0]) for _ in range(h)]
    for row, begin, end in zip(rows, at, at[1:]):
        while begin < end:
            stop = min(end, (begin | 255) + 1)
            to = out[begin // 256]
            for x, dark in enumerate(row):
                to[x] += (dark * (stop - begin) + 128) // 256
            begin = stop
    return out


def shown(grey, w, h):
    """The rows of # and . that become of rows with numbers from 0 to 255."""
    dark = [[(255 - v) * 256 for v in row] for row in grey]
    if w < len(grey[0]):
        at = places(len(grey[0]), w)
        for y, row in enumerate(dark):
            dark[y] = [0] * w
            for v, begin, end in zip(row, at, at[1:]):
                while begin < end:
                    stop = min(end, (begin | 255) + 1)
                    dark[y][begin // 256] += v // 256 * (stop - begin)
                    begin = stop
    if h < len(grey):
        dark = smaller(dark, h)
    # An icon that is pale all over gets darker, as far as 170 of 255.
    most = max(map(max, dark)) // 256
    if w * h <= 4096 and 0 < most < 170:
        times = min(4 * 256, 170 * 256 // most)
        dark = [[v * times // 256 for v in row] for row in dark]
    grey = [[255 - (row[x * len(row) // w] + 128) // 256 for x in range(w)]
            for row in (dark[y * len(dark) // h] for y in range(h))]

    # Everything gets away from what is around it, and then Atkinson's way to
    # black and white.
    wide = [[row[0], *row, row[-1]] for row in grey]
    wide = [wide[0], *wide, wide[-1]]
    off = [[0] * (w + 4) for _ in range(h + 2)]
    rows = []
    for y in range(h):
        above, here, below = wide[y:y + 3]
        row = ""
        for x in range(w):
            around = sum(above[x:x + 3]) + here[x] + here[x + 2] + \
                sum(below[x:x + 3])
            v = min(max(3 * here[x + 1] - around // 4, 0), 255) + off[y][x + 1]
            wrong = v if v < 128 else v - 255
            part = abs(wrong) // 8 * (1 if wrong > 0 else -1)
            for down, right in ((0, 2), (0, 3), (1, 0), (1, 1), (1, 2), (2, 1)):
                off[y + down][x + right] += part
            row += "#" if v < 128 else "."
        rows.append(row)
    return rows


def brightness(red, green, blue, alpha=255):
    bright = (red * 77 + green * 150 + blue * 29 + 128) >> 8
    dark = (255 - bright) * alpha + 128
    return 255 - (dark + (dark >> 8) >> 8)


# ---- files -----------------------------------------------------------------

def make_png(w, h, kind, depth, dot, interlaced=False, extra=(), filters=5,
             piece=1000):
    """dot(x, y) gives all values of a dot. The rows are made with this many
    filters by turns, and packed into chunks of so many bytes."""
    values = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[kind]
    each = max(values * depth // 8, 1)
    packed = b""
    for x0, y0, dx, dy in [(0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8),
                           (2, 0, 4, 4), (0, 2, 2, 4), (1, 0, 2, 2),
                           (0, 1, 1, 2)] if interlaced else [(0, 0, 1, 1)]:
        above = bytes((w * values * depth + 7) // 8)
        for y in range(y0, h if x0 < w else 0, dy):
            bits = "".join(f"{v:0{depth}b}" for x in range(x0, w, dx)
                           for v in dot(x, y))
            bits += "0" * (-len(bits) % 8)
            row = int(bits, 2).to_bytes(len(bits) // 8, "big")
            how = y % filters
            packed += bytes([how])
            for i, v in enumerate(row):
                a = row[i - each] if i >= each else 0
                b = above[i]
                c = above[i - each] if i >= each else 0
                near = min((a, b, c), key=lambda v: abs(a + b - c - v))
                packed += bytes([v - [0, a, b, (a + b) // 2, near][how] & 255])
            above = row
    packed = zlib.compress(packed)
    return b"\x89PNG\r\n\x1a\n" + b"".join(
        struct.pack(">I", len(data)) + name + data +
        struct.pack(">I", zlib.crc32(name + data)) for name, data in (
            (b"IHDR", struct.pack(">IIBBBBB", w, h, depth, kind, 0, 0,
                                  interlaced)),
            *extra,
            *((b"IDAT", packed[i:i + piece])
              for i in range(0, len(packed), piece)),
            (b"IEND", b"")))


def bits_of(pairs):
    """Numbers with so many bits each, as a string."""
    return "".join(f"{v:0{n}b}" for v, n in pairs if n)


def make_gif(w, h, dot, colors, interlaced=False, transparent=None, frame=None,
             own_colors=False, more=b""):
    """dot(x, y) is a place in the colours, each of which is 3 numbers. frame:
    only this part of the whole is there, (left, top, w, h)."""
    left, top, wide, high = frame or (0, 0, w, h)
    size = max((len(colors) - 1).bit_length(), 1)
    table = b"".join(map(bytes, colors)).ljust(3 << size, b"\0")
    flags, size = 0x80 | size - 1, max(size, 2)
    clear = 1 << size
    rows = [*range(0, high, 8), *range(4, high, 8), *range(2, high, 4),
            *range(1, high, 2)] if interlaced else range(high)

    # A string of dots that has come once has a code of its own from then on.
    codes, out, last = {(i,): i for i in range(clear)}, [clear], ()
    for y in rows:
        for x in range(wide):
            string = last + (dot(x, y),)
            if string not in codes:
                out.append(codes[last])
                codes[string] = len(codes) + 2
                string = string[-1:]
                if len(codes) + 2 == 4096:
                    out.append(clear)
                    codes = {(i,): i for i in range(clear)}
            last = string
    n, pairs = 0, []
    for code in (*out, codes[last], clear + 1):
        pairs.append((code, min((clear + 1 + n).bit_length(), 12)))
        n = 0 if code == clear else n + 1
    bits = bits_of(reversed(pairs))
    data = int(bits, 2).to_bytes((len(bits) + 7) // 8, "little")
    return b"GIF89a" + struct.pack("<HHBBB", w, h, 0 if own_colors else flags,
                                   0, 0) + \
        (b"" if own_colors else table) + b"!\xfe\5hello\0" + \
        (b"" if transparent is None else
         b"!\xf9\4\1\0\0" + bytes([transparent, 0])) + \
        struct.pack("<cHHHHB", b",", left, top, wide, high,
                    interlaced << 6 | (flags if own_colors else 0)) + \
        (table if own_colors else b"") + bytes([size]) + \
        b"".join(bytes([len(data[i:i + 255])]) + data[i:i + 255]
                 for i in range(0, len(data), 255)) + b"\0" + more + b";"


ORDER = sorted(range(64), key=lambda i: (
    i // 8 + i % 8, i // 8 if (i // 8 + i % 8) % 2 else i % 8))
WAVES = [[math.cos((2 * x + 1) * u * math.pi / 16) / 2 *
          (1 if u else math.sqrt(0.5)) for x in range(8)] for u in range(8)]
# How many codes have 1 bit, 2 bits, ...: nearly all with 8, or all lengths.
FIRST = [0] * 4 + [16] + [0] * 11
EVEN = [0] * 7 + [254, 2] + [0] * 7
ALL = [0] + [1] * 14 + [242]
# The scans of a progressive file: which parts, which waves, the bit that they
# had before and the one that they have now.
SCANS = [((0, 1, 2), 0, 0, 0, 1), ((0,), 1, 5, 0, 2), ((2,), 1, 63, 0, 1),
         ((1,), 1, 63, 0, 1), ((0,), 6, 63, 0, 2), ((0,), 1, 63, 2, 1),
         ((0, 1, 2), 0, 0, 1, 0), ((2,), 1, 63, 1, 0), ((1,), 1, 63, 1, 0),
         ((0,), 1, 63, 1, 0)]


def make_jpeg(w, h, dot, parts=((1, 1), (1, 1), (1, 1)), scans=None,
              table=1, codes=EVEN, restart=0, baseline=False):
    """dot(x, y) gives the brightness and the two colours. parts: how many
    blocks each of them has in a group, in both directions. With scans it is a
    progressive file, unless it has to be a baseline one in several of them."""
    most_h, most_v = max(p[0] for p in parts), max(p[1] for p in parts)
    if len(parts) == 1:
        parts = ((1, 1),)
        most_h = most_v = 1
    progressive = scans and not baseline
    scans = scans or [(tuple(range(len(parts))), 0, 63, 0, 0)]
    across, down = -(-w // (8 * most_h)), -(-h // (8 * most_v))

    def make_block(part, bx, by):
        step_x, step_y = most_h // parts[part][0], most_v // parts[part][1]
        dots = [[dot(min((bx * 8 + x) * step_x, w - 1),
                     min((by * 8 + y) * step_y, h - 1))[part] - 128
                 for x in range(8)] for y in range(8)]
        half = [[sum(a * b for a, b in zip(row, wave)) for wave in WAVES]
                for row in dots]
        return [round(sum(half[y][i % 8] * WAVES[i // 8][y]
                          for y in range(8)) / table) for i in ORDER]

    blocks = [{(x, y): make_block(i, x, y) for y in range(down * v)
               for x in range(across * u)} for i, (u, v) in enumerate(parts)]

    def make_codes(counts):
        code, symbols = 0, []
        for length, count in enumerate(counts, 1):
            symbols += [(code + i, length) for i in range(count)]
            code = (code + count) * 2
        return symbols
    first_codes, symbols = make_codes(FIRST), make_codes(codes)

    def number(v):
        n = abs(v).bit_length()
        return (v if v >= 0 else v + (1 << n) - 1), n

    def scan(which, first, last, had, has):
        """The bits, in pieces between which one can begin anew."""
        out, pieces, grey, empty, count = [], [], [0] * 4, 0, 0
        if len(which) > 1:
            groups = [[(i, x * parts[i][0] + a, y * parts[i][1] + b)
                       for i in which for b in range(parts[i][1])
                       for a in range(parts[i][0])]
                      for y in range(down) for x in range(across)]
        else:
            i, = which
            u, v = parts[i]
            groups = [[(i, x, y)]
                      for y in range(-(-h * v // (8 * most_v)))
                      for x in range(-(-w * u // (8 * most_h)))]

        def end_empty():
            nonlocal empty
            if empty:
                n = empty.bit_length() - 1
                out.extend((symbols[n << 4], (empty - (1 << n), n)))
            empty = 0

        for group in groups:
            if restart and count == restart:
                end_empty()
                pieces.append(out)
                out, grey, count = [], [0] * 4, 0
            count += 1
            for i, x, y in group:
                waves = blocks[i][x, y]
                if first == 0 and had:
                    out.append((waves[0] >> has & 1, 1))
                elif first == 0:
                    v = waves[0] >> has
                    v, grey[i] = v - grey[i], v
                    out.extend((first_codes[number(v)[1]], number(v)))
                if last == 0:
                    continue
                run, late = 0, []
                now = {k: abs(waves[k]) >> has
                       for k in range(max(first, 1), last + 1)}
                new = max((k for k in now if now[k] == 1), default=0)
                for k, v in now.items():
                    if v == 0:
                        run += 1
                        continue
                    end_empty()
                    while run > 15 and (not had or k <= new):
                        out.extend((symbols[0xF0], *late))
                        run, late = run - 16, []
                    if had and v > 1:
                        late.append((v & 1, 1))
                        continue
                    v = v if waves[k] > 0 else -v
                    bits = (int(v > 0), 1) if had else number(v)
                    out.extend((symbols[run << 4 | bits[1]], bits, *late))
                    run, late = 0, []
                if run or late:
                    empty += 1
                    if had or not progressive:
                        end_empty()
                        out.extend(late)
        end_empty()
        return *pieces, out

    def part(marker, data):
        return bytes([255, marker]) + struct.pack(">H", len(data) + 2) + data

    file = b"\xff\xd8" + part(0xDB, bytes([0]) + bytes([table]) * 64) + \
        part(0xC2 if progressive else 0xC0,
             struct.pack(">BHHB", 8, h, w, len(parts)) +
             b"".join(bytes([i + 1, u << 4 | v, 0])
                      for i, (u, v) in enumerate(parts))) + \
        part(0xC4, bytes([0, *FIRST, *range(16), 16, *codes, *range(256)]))
    if restart:
        file += part(0xDD, struct.pack(">H", restart))
    for which, first, last, had, has in scans:
        file += part(0xDA, bytes([len(which), *(v for i in which for v in
                                                (i + 1, 0)),
                                  first, last, had << 4 | has]))
        for i, pairs in enumerate(scan(which, first, last, had, has)):
            bits = bits_of(pairs)
            bits += "1" * (-len(bits) % 8)
            file += bytes([255, 0xD0 + (i - 1) % 8]) * (i > 0) + \
                int("1" + bits, 2).to_bytes(len(bits) // 8 + 1, "big")[1:] \
                .replace(b"\xff", b"\xff\0")
    return file + b"\xff\xd9"


# ---- in OctoOS -------------------------------------------------------------

def read(v, name, args=""):
    """What test/picture.elf says about a file, and the rows that it shows."""
    said, *rows = v.cmd(f"test/picture.elf -d {name} {args}", 60).splitlines()
    return said, rows


def look(image, files):
    """Read all of these files: {name: (bytes, the rows that it has to
    show)}."""
    def setup(v):
        for name, (data, _) in files.items():
            v.put("/" + name, data)
    with VM(image, setup=setup) as v:
        for name, (_, rows) in files.items():
            said, got = read(v, name)
            assert got == rows, (name, said, "\n".join(got),
                                 "\n".join(rows or ()))
            assert " but" not in said, (name, said)


def noise(seed, most):
    """Dots that change from one to the next, but are always the same."""
    r = random.Random(seed)
    dots = [[r.randrange(most) for _ in range(64)] for _ in range(64)]
    return lambda x, y: dots[y % 64][x % 64]


def grey_rows(w, h, dot):
    return [[dot(x, y) for x in range(w)] for y in range(h)]


W, H = 37, 29
COLORS = [(i * 37 % 256, i * 101 % 256, i * 151 % 256) for i in range(256)]


def test_png(image):
    """All kinds, in one piece and interlaced, with transparent dots."""
    files = {}
    for kind, depths in {0: (1, 2, 4, 8, 16), 2: (8, 16), 3: (1, 2, 4, 8),
                         4: (8, 16), 6: (8, 16)}.items():
        for depth in depths:
            most = 2 ** depth - 1
            samples = [noise(i, most + 1) for i in range(4)]
            alphas = [255 - i * 60 for i in range(4)][:most + 1]
            for clear in range(1 + (kind < 4)):
                # One of the colours that are there is transparent.
                hidden = [s(5, 7) for s in samples[:3]]

                def dot(x, y):
                    return [s(x, y) for s in samples[:(1, 0, 3, 1, 2, 0, 4)
                                                     [kind]]]

                def grey(x, y):
                    v = [s if kind == 3 else s >> 8 if depth == 16 else
                         s * 255 // most for s in dot(x, y)]
                    if kind == 3:
                        i, = v
                        return brightness(*COLORS[i], alphas[i] if clear and
                                          i < len(alphas) else 255)
                    if clear and dot(x, y) == hidden[:len(v)]:
                        return 255
                    return brightness(*(v[:3] if kind & 2 else v[:1] * 3),
                                      v[-1] if kind & 4 else 255)
                extra = [(b"tEXt", b"Title\0A picture")]
                if kind == 3:
                    extra.append((b"PLTE", b"".join(
                        map(bytes, COLORS[:most + 1]))))
                if clear:
                    extra.append((b"tRNS", bytes(alphas) if kind == 3 else
                                  struct.pack(">3H", *hidden)
                                  [:6 if kind else 2]))
                for interlaced in (False, True):
                    name = f"{kind}-{depth}-{clear}{interlaced:d}.png"
                    files[name] = (
                        make_png(W, H, kind, depth, dot, interlaced, extra),
                        shown(grey_rows(W, H, grey), W, H))
    # Those that are so small that some of the seven rounds have nothing.
    for w, h in (1, 1), (2, 3), (5, 1), (1, 9):
        dot = noise(1, 256)
        files[f"{w}x{h}.png"] = (
            make_png(w, h, 0, 8, lambda x, y: [dot(x, y)], True),
            shown(grey_rows(w, h, dot), w, h))
    look(image, files)


def test_gif(image):
    files = {}
    for n in 2, 3, 16, 200:
        dot = noise(n, n)
        for name, more in {"plain": {}, "round": {"interlaced": True},
                           "clear": {"transparent": n - 1},
                           "own": {"own_colors": True}}.items():
            clear = more.get("transparent")
            files[f"{name}{n}.gif"] = (
                make_gif(W, H, dot, COLORS[:n], **more),
                shown(grey_rows(W, H, lambda x, y: 255 if dot(x, y) == clear
                                else brightness(*COLORS[dot(x, y)])), W, H))
    # Only a part of the whole has dots, or some are outside of it. And there
    # are more codes than the table has room for.
    dot = noise(9, 7)
    for name, w, h, frame in (("part", W, H, (5, 6, 20, 10)),
                              ("off", W, H, (30, 20, 20, 30)),
                              ("large", 150, 90, (0, 0, 150, 90))):
        left, top, wide, high = frame
        for interlaced in False, True:
            files[f"{name}{interlaced:d}.gif"] = (
                make_gif(w, h, dot, COLORS[:7], interlaced, frame=frame,
                         more=b"!\xf9\4\0\0\0\0\0,\0\0\0\0\2\0\2\0\0\2"),
                shown(grey_rows(w, h, lambda x, y: brightness(
                    *COLORS[dot(x - left, y - top)])
                    if left <= x < left + wide and top <= y < top + high
                    else 255), w, h))
    look(image, files)


def test_bmp(image):
    files = {}
    for bits in 1, 4, 8, 24, 32:
        for name, more in {"up": {}, "down": {"top_first": True},
                           "old": {"info": 12}, "masks": {"masks": True},
                           "gap": {"info": 108, "start": 2000}}.items():
            if (name == "old" and bits == 32) or \
                    (name == "masks" and bits != 32):
                continue
            dot = noise(bits, 1 << min(bits, 24))
            colors = [a << 16 | b << 8 | c for a, b, c in COLORS]

            def color(x, y):
                return dot(x, y) if bits > 8 else colors[dot(x, y)]
            files[f"{name}{bits}.bmp"] = (
                make_bmp(W, H, bits, dot, () if bits > 8 else
                         colors[:1 << bits], **more),
                shown(grey_rows(W, H, lambda x, y: brightness(
                    *color(x, y).to_bytes(3, "big"))), W, H))
    look(image, files)


# How many blocks of each part belong together.
GROUPS = {"alone": ((1, 1),), "444": ((1, 1),) * 3,
          "420": ((2, 2), (1, 1), (1, 1)), "422": ((2, 1), (1, 1), (1, 1)),
          "440": ((1, 2), (1, 1), (1, 1)), "411": ((4, 1), (1, 1), (1, 1)),
          "odd": ((2, 2), (2, 1), (1, 2))}


def test_jpeg(image):
    """What is only black and white stays what it is, whatever the colours and
    the kind of file: each dot is nearly right, and the rest is dropped."""
    drawn = [[0 if abs(math.hypot(x - 20, y - 15) - 11) < 1.5 or x == y or
              y == 25 else 255 for x in range(W)] for y in range(H)]
    rows = ["".join("#" if v == 0 else "." for v in row) for row in drawn]
    red, blue = noise(1, 256), noise(2, 256)

    def dot(x, y):
        return drawn[y][x], red(x // 4, y // 4), blue(x // 3, y // 5)
    files = {}
    for name, parts in GROUPS.items():
        scans = [scan for scan in SCANS if len(parts) > 1 or 0 in scan[0]]
        if len(parts) == 1:
            scans = [((0,), *scan[1:]) for scan in scans]
        apart = [((i,), 0, 63, 0, 0) for i in range(len(parts))]
        for more, options in {
                "": {}, "marks": {"restart": 2}, "codes": {"codes": ALL},
                "steps": {"scans": scans},
                "all": {"scans": scans, "restart": 3, "codes": ALL}}.items():
            files[f"{name}{more}.jpg"] = (
                make_jpeg(W, H, dot, parts, **options), rows)
        files[f"{name}apart.jpg"] = (
            make_jpeg(W, H, dot, parts, scans=apart, baseline=True), rows)
    look(image, files)


def test_other_sizes(image):
    """Smaller by averaging, larger by repeating, and by the rules of a page."""
    w, h, dot = 80, 64, noise(3, 256)
    grey = grey_rows(w, h, lambda x, y: min(max(int(
        128 + 90 * math.sin(x / 7) + y - dot(x, y) / 8), 0), 255))
    steps = [[v // 8 * 8 + 4 for v in row] for row in grey]
    # Blocks of one grey are the same in a JPEG, however small they become.
    blocks = grey_rows(w, h, lambda x, y: dot(x // 8, y // 8))
    files = {
        "a.png": (make_png(w, h, 0, 8, lambda x, y: [grey[y][x]]), grey),
        "b.gif": (make_gif(w, h, lambda x, y: grey[y][x] // 8,
                           [(i * 8 + 4,) * 3 for i in range(32)], True), steps),
        "c.jpg": (make_jpeg(w, h, lambda x, y: (blocks[y][x], 0, 0),
                            GROUPS["420"]), blocks),
        "d.jpg": (make_jpeg(w, h, lambda x, y: (blocks[y][x], 0, 0),
                            GROUPS["422"], SCANS), blocks),
    }

    def setup(v):
        for name, (data, _) in files.items():
            v.put("/" + name, data)
    with VM(image, setup=setup) as v:
        for name, (_, grey) in files.items():
            for wants, size in (
                    ("480", (80, 64)), ("40", (40, 32)), ("10", (10, 8)),
                    ("25", (25, 20)), ("480 0 48", (60, 48)),
                    ("480 7 0", (7, 6)), ("480 100 0", (100, 80)),
                    ("480 20 90", (20, 90)), ("480 100 9", (100, 9)),
                    ("50 100 40", (50, 20)), ("3 1000 1", (3, 1)),
                    ("480 1 1", (1, 1))):
                said, rows = read(v, name, wants)
                assert "{} x {}, sum".format(*size) in said, (wants, said)
                assert rows == shown(grey, *size), (name, wants, said,
                                                    "\n".join(rows))


# ---- files that lie --------------------------------------------------------

def test_damaged(image):
    dot = noise(4, 200)
    good = {
        "a.gif": make_gif(W, H, dot, COLORS[:200]),
        "b.gif": make_gif(W, H, dot, COLORS[:200], True),
        "a.png": make_png(W, H, 2, 8, lambda x, y: [dot(x, y)] * 3),
        "b.png": make_png(W, H, 0, 16, lambda x, y: [dot(x, y) * 300], True),
        "a.jpg": make_jpeg(W, H, lambda x, y: (dot(x, y), 9, 9), restart=3),
        "b.jpg": make_jpeg(W, H, lambda x, y: (dot(x, y), 9, 9), scans=SCANS),
        "a.bmp": make_bmp(W, H, 24, dot),
    }
    png, jpg, gif, bmp = (good["a." + kind] for kind in ("png", "jpg", "gif",
                                                         "bmp"))
    frame = jpg.index(b"\xff\xc0") + 4
    codes = jpg.index(b"\xff\xc4") + 4
    pixels = png.index(b"IDAT") + 4
    part = gif.index(b",", 13 + 3 * 256)        # behind the colours

    def head(w, h, depth=8, kind=2, interlaced=0, data=b""):
        return b"\x89PNG\r\n\x1a\n\0\0\0\rIHDR" + struct.pack(
            ">IIBBBBB4x", w, h, depth, kind, 0, 0, interlaced) + \
            struct.pack(">I", len(data)) + b"IDAT" + data + bytes(20)
    unknown, broken = "isn't a picture that OctoOS can read.", "is damaged."
    short, large = "ends too early.", "is too large."
    bad = {
        "nothing": (b"", "nothing, size 0"),
        "text": (b"<html>hello</html>", "nothing, size -1"),
        "begin.png": (png[:20], "PNG, size 0"),
        "begin.jpg": (jpg[:frame + 3], "JPEG, size 0"),
        "scan.jpg": (jpg[:frame - 4] + jpg[jpg.index(b"\xff\xda"):],
                     "JPEG, size -1"),
        "flat.gif": (gif[:6] + bytes(2) + gif[8:], "GIF, size -1"),
        "flat.png": (head(0, 5), "PNG, size -1"),
        "wide.png": (head(1 << 31, 1), "PNG, size -1"),
        "huge.png": (head(65535, 65535), "it " + large),
        "long.png": (head(1, 70000), "it " + large),
        "depth.png": (head(5, 5, 4), "it " + broken),
        "none.png": (head(5, 5), "it " + short),
        "bits.png": (head(5, 5, data=b"x\x9c\7"), "it " + broken),
        "far.png": (head(5, 5, data=b"x\x9c\x03\x02\0\0\0\0"), "it " + broken),
        # A bomb: 60 MB of nothing, more than there is place for.
        "much.png": (head(5, 5, data=zlib.compress(bytes(60 << 20), 9)),
                     "5 x 5, sum "),
        "cut.png": (png[:pixels + 900], "but it " + short),
        "change.png": (png[:pixels + 900] + bytes(300) + png[pixels + 1200:],
                       "but it " + broken),
        # A part of it that is much larger than all of it: nobody would ever see
        # those dots. And so many blocks with nothing in them that it must not
        # matter.
        "part.gif": (gif[:part + 5] + b"\xff" * 4 + gif[part + 9:],
                     "it " + large),
        "empty.png": (head(5, 5, data=b"\x78\x01" +
                           b"\x02\x08\x20\x80\x00" * 400_000), "it " + short),
        "cut.gif": (gif[:-500], "but it " + short),
        "none.gif": (gif[:13] + bytes(600) + b";", "it " + broken),
        "cut.jpg": (jpg[:-500], "but it " + short),
        "lossless.jpg": (jpg.replace(b"\xff\xc0", b"\xff\xc3"),
                         "it " + unknown),
        "cmyk.jpg": (make_jpeg(9, 9, lambda x, y: (dot(x, y),) * 4,
                               ((1, 1),) * 4), "it " + unknown),
        "groups.jpg": (jpg[:frame + 7] + b"\x51" + jpg[frame + 8:],
                       "it " + broken),
        "codes.jpg": (jpg[:codes + 1] + b"\3" + jpg[codes + 2:],
                      "it " + broken),
        "cut.bmp": (bmp[:-500], "but it " + short),
        "bits.bmp": (bmp[:28] + b"\7" + bmp[29:], "it " + unknown),
        "start.bmp": (bmp[:10] + b"\xff" * 4 + bmp[14:], "it " + broken),
        "tall.bmp": (bmp[:22] + b"\0\0\0\x80" + bmp[26:], "BMP, size -1"),
    }

    def setup(v):
        for name, data in good.items():
            v.put("/" + name, data)
        for name, (data, _) in bad.items():
            v.put("/" + name, data)
    with VM(image, setup=setup) as v:
        for name, (_, want) in bad.items():
            said, rows = read(v, name)
            assert want in said, (name, want, said)
            assert ("sum" in said) == any(rows), (name, said, rows)
        # Whatever is wrong in a file, there is an end, and nothing is left.
        for name in good:
            said = v.cmd(f"test/picture.elf -m {name} 400", 120)
            assert re.fullmatch(r"\d+ are shown\n", said), (name, said)


def test_little_memory(image):
    """With 4 MB small pictures are shown, and others say why not."""
    dot = noise(5, 256)
    files = {"a.png": make_png(300, 200, 0, 8, lambda x, y: [dot(x, y)], True),
             "b.jpg": make_jpeg(160, 120, lambda x, y: (dot(x, y), 0, 0),
                                scans=SCANS),
             "large.jpg": make_jpeg(8, 8, lambda x, y: (dot(x, y), 0, 0),
                                    scans=SCANS)}
    # This one only says that it is large.
    at = files["large.jpg"].index(b"\xff\xc2") + 5
    files["large.jpg"] = files["large.jpg"][:at] + \
        struct.pack(">HH", 5000, 5000) + files["large.jpg"][at + 4:]

    def setup(v):
        for name, data in files.items():
            v.put("/" + name, data)
    said = {}
    for size in "4", "64":
        with VM(image, args=["-m", size], setup=setup) as v:
            said[size] = [v.cmd("test/picture.elf " + args, 60) for args in (
                "a.png", "b.jpg", "large.jpg 4000", "a.png")]
    assert said["4"] == said["64"]
    assert ["sum" in s for s in said["4"]] == [True, True, False, True], said
    assert said["4"][2].endswith("it needs more memory than there is.\n"), said
