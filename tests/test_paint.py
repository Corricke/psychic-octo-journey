"""Paint: black and white pictures in windows of the desktop, on the real
screen, and as files that other programs can read."""

import re
import struct

from desktop import (AWAY, SMALL, SYSTEM, answer, asks_where, choose, drag,
                     is_grey, open_menu, place, see, start, trim, type_text)
from octo import VM
from test_desktop import RTC
from test_make import ROOT
from test_storage import check, fill

W, H = 384, 256                 # of a new picture, and of what is shown
TOOLS = "select hand pencil brush spray eraser line fill text zoom box " \
    "full_box oval full_oval".split()
WHITE, BLACK, GREY, LINES, BRICKS = 0, 1, 3, 6, 13      # patterns

PATTERNS = [[int(row, 16) for row in rows.split(",")] for rows in re.findall(
    r"{ ((?:0x\w\w(?:, )?){8}) }", (ROOT / "user/desktop/draw.c").read_text())]
assert len(PATTERNS) == 16


def in_pattern(i, x, y):
    """Is this dot of a picture black, if it has that pattern?"""
    return bool(PATTERNS[i][y % 8] >> (7 - x % 8) & 1)


class Paint:
    """The active window, found by its title. Places are dots of the part of
    the picture that it shows."""

    def __init__(self, v, name="New Picture"):
        self.v = v
        v.wait_for(lambda: SYSTEM.find(v.picture(), name))
        v.settle()
        picture = v.picture()
        x, y = next((x, y) for x, y in SYSTEM.find(picture, name) if
                    "#" * 18 in picture[y + 3][:x])     # it is active
        box = picture[y + 1].rindex(".#" + "." * 9 + "#.", 0, x) + 1
        self.left, self.top = box - 8, y + 14
        self.box = box + 5, y + 5

    def tool(self, name):
        i = TOOLS.index(name)
        self.v.click(self.left + i % 2 * 25 + 12, self.top + i // 2 * 23 + 11)

    def pen(self, i, all=4, zoomed=False):
        """One of the widths, or of the two fonts."""
        height = (60 if zoomed else 96) // all
        self.v.click(self.left + 30, self.top + 161 + i * height + 7)

    def pattern(self, i):
        self.v.click(self.left + 50 + i * 24 + 11, self.top + 257 + 11)

    def at(self, x, y):
        return self.left + 50 + x, self.top + y

    def click(self, x, y):
        self.v.click(*self.at(x, y))

    def draw(self, *places, shift=False):
        """With the button down from one to the next."""
        if shift:
            self.v.key("shift", 1)
        self.v.move_to(*self.at(*places[0]))
        self.v.button(1)
        for x, y in places[1:]:
            self.v.move_to(*self.at(x, y))
            self.v.settle(1)        # or it could cut the corner
        self.v.button(0)
        if shift:
            self.v.key("shift", 0)

    def dots(self):
        """What is shown."""
        self.v.move_to(*AWAY)
        self.v.settle()
        x, y = self.at(0, 0)
        return [row[x:x + W] for row in self.v.picture()[y:y + H]]


def shape(rows, x, y, w, h):
    """The black dots in a part of it, counted from its corner."""
    return {(i, j) for j in range(h) for i in range(w)
            if rows[y + j][x + i] == "#"}


def box(x, y, w, h):
    return {(i, j) for j in range(y, y + h) for i in range(x, x + w)}


def is_ground(v, x, y, w, h):
    """The checkerboard around a small picture, with nothing on it."""
    picture = v.picture()
    return is_grey(picture, x, y, w, h) and \
        len(shape(picture, x, y, w, h)) == w * h // 2


def read_bmp(data):
    """The rows of one that has a bit for each dot, as strings."""
    kind, size, _, start, info, w, h, planes, bits, packed = \
        struct.unpack_from("<2sIIIIiiHHI", data)
    assert (kind, size, info, planes, bits, packed) == \
        (b"BM", len(data), 40, 1, 1, 0)
    # Some programs don't look at the colours: 0 has to be black.
    assert data[54:62] == b"\0\0\0\0\xff\xff\xff\0" and start == 62
    pitch = (w + 31) // 32 * 4
    assert len(data) == start + pitch * h
    rows = [data[start + pitch * i:start + pitch * (i + 1)] for i in range(h)]
    return ["".join("#."[row[x // 8] >> (7 - x % 8) & 1] for x in range(w))
            for row in reversed(rows)]


def make_bmp(w, h, bits, color, palette=(), top_first=False, info=40,
             masks=False, start=0):
    """color(x, y) is a number: the place in the palette, or 0xRRGGBB."""
    rows = []
    for y in range(h) if top_first else range(h - 1, -1, -1):
        if bits < 24:
            row = int("".join(f"{color(x, y):0{bits}b}" for x in range(w)), 2)
            row <<= -w * bits % 32
            rows.append(row.to_bytes((w * bits + 31) // 32 * 4, "big"))
        else:
            row = b"".join(color(x, y).to_bytes(bits // 8, "little")
                           for x in range(w))
            rows.append(row + bytes(-len(row) % 4))
    head = struct.pack("<IHHHH", 12, w, h, 1, bits) if info == 12 else \
        struct.pack("<IiiHHIIiiII", info, w, -h if top_first else h, 1, bits,
                    3 * masks, 0, 0, 0, len(palette), 0) + bytes(info - 40)
    if masks:
        head += struct.pack("<III", 0xFF0000, 0xFF00, 0xFF)
    head += b"".join(c.to_bytes(3 if info == 12 else 4, "little")
                     for c in palette)
    start = max(start, 14 + len(head))
    return b"BM" + struct.pack("<III", start + sum(map(len, rows)), 0,
                               start) + head.ljust(start - 14, b"?") + \
        b"".join(rows)


def says(v, *lines):
    v.settle()
    return all(see(v, line) for line in lines)


def new_picture(v, name="New Picture"):
    choose(v, "OctoOS", "Paint")
    return Paint(v, name)


def open_file(v, name):
    """From the window of the disk."""
    v.click(*place(v, name, SMALL), 2)
    v.move_to(*AWAY)


# ---- the tools --------------------------------------------------------------

def test_every_tool(image):
    """Each one leaves its dots in the saved file, and Undo and Redo lead
    through all pictures on the way."""
    with VM(image, args=RTC) as v:
        start(v)
        p = new_picture(v)
        seen = [p.dots()]
        assert set("".join(seen[0])) == {"."}

        def done():
            now = p.dots()
            assert now != seen[-1]
            seen.append(now)

        def pointed(x, y, size):
            """The black dots around that one, with the pointer on it."""
            v.move_to(*p.at(x, y))
            v.settle()
            x, y = p.at(x - size // 2, y - size // 2)
            return shape(v.picture(), x, y, size, size)

        assert pointed(200, 100, 13) == {(6 + i, 6 + j) for k in (3, 4, 5) for
                                         i, j in ((k, 0), (-k, 0), (0, k),
                                                  (0, -k))}
        p.draw((10, 10), (30, 10), (30, 20))    # Pencil, to begin with
        done()
        # It has no widths. They are grey, and a click there does nothing.
        p.pen(3)
        assert not says(v, "✓")
        p.tool("line")
        assert place(v, "✓")[1] < p.top + 161 + 24
        for i, pen in enumerate((1, 2, 4, 8)):
            p.pen(i)
            p.draw((10 + 30 * i, 40), (30 + 30 * i, 40))
            done()
        p.draw((150, 30), (170, 47), shift=True)
        done()
        p.tool("box")
        p.pen(1)
        p.draw((200, 10), (240, 30))
        done()
        p.pen(0)
        p.draw((250, 10), (270, 45), shift=True)
        done()
        p.click(300, 10)                # that was no rectangle
        p.tool("full_box")
        p.pattern(BRICKS)
        p.draw((340, 50), (300, 20))    # from the other corner
        done()
        p.tool("oval")
        p.pen(2)
        p.draw((10, 60), (50, 100))
        done()
        p.tool("full_oval")
        p.pen(0)
        p.pattern(LINES)
        p.draw((60, 60), (120, 90))
        done()
        p.tool("brush")
        p.pen(3)
        p.pattern(GREY)
        p.draw((140, 80), (180, 84), (190, 90), shift=True)
        done()
        p.tool("fill")
        p.click(210, 20)                # in the rectangle
        done()
        p.pattern(WHITE)
        p.click(5, 5)                   # nothing changes
        p.pattern(BLACK)
        p.click(30, 80)                 # in the ring
        done()

        # The eraser's pointer is as large as what it takes away: black, with
        # a white line inside of that.
        p.tool("eraser")
        p.pen(3)
        assert pointed(30, 80, 24) == box(0, 0, 24, 24) - \
            (box(7, 7, 10, 10) - box(8, 8, 8, 8))

        # On black, the pencil is white, and so is the eraser.
        p.tool("pencil")
        p.draw((25, 80), (35, 80))
        done()
        p.tool("eraser")
        p.pen(3)
        p.draw((330, 35), (330, 60), shift=True)
        done()

        # The spray goes on without a move.
        p.tool("spray")
        v.move_to(*p.at(250, 100))
        v.button(1)
        x, y = p.at(230, 80)
        v.wait_for(lambda: len(shape(v.picture(), x, y, 41, 41) -
                               box(14, 14, 13, 13)) > 60)  # not the pointer
        v.button(0)
        done()

        for picture in seen[-2::-1]:
            v.press("ctrl-z")
            assert p.dots() == picture
        assert place(v, "New Picture") and not says(v, "•")
        open_menu(v, "Edit")
        assert says(v, "Redo", "Select All") and not see(v, "Undo")
        v.press("esc")
        for picture in seen[1:]:
            v.press("ctrl-y")
            assert p.dots() == picture
        v.press("ctrl-z", "ctrl-z", "ctrl-y", "ctrl-y")
        v.press("ctrl-s")
        type_text(v, "tools.bmp\n")
        Paint(v, "tools.bmp")
        assert not says(v, "•")
        check(v)
        rows = read_bmp(v.disk_file("/tools.bmp"))
    assert rows == seen[-1]

    assert shape(rows, 0, 0, 60, 30) == box(10, 10, 21, 1) | \
        box(30, 10, 1, 11)
    for i, pen in enumerate((1, 2, 4, 8)):
        x = 10 + 30 * i - pen // 2
        assert shape(rows, x - 2, 32, pen + 23, 16) == \
            box(2, 8 - pen // 2, pen + 20, pen), pen
    assert shape(rows, 140, 22, 40, 40) == set().union(
        *(box(6 + k, 4 + k, 8, 8) for k in range(21)))
    grey = {(i, j) for i, j in box(2, 2, 37, 17)
            if in_pattern(GREY, 200 + i, 10 + j)}
    assert shape(rows, 196, 6, 50, 30) == {
        (i + 4, j + 4) for i, j in box(0, 0, 41, 21) - box(2, 2, 37, 17) |
        grey}
    assert shape(rows, 246, 6, 50, 50) == box(4, 4, 36, 36) - box(5, 5, 34, 34)
    bricks = {(i, j) for i, j in box(1, 1, 39, 29)
              if in_pattern(BRICKS, 300 + i, 20 + j)}
    rubbed = box(24, 9, 12, 22)
    assert shape(rows, 300, 20, 41, 31) == \
        (box(0, 0, 41, 31) - box(1, 1, 39, 29) | bricks) - rubbed

    # The ring, with what was filled and a white line in it: everything but
    # the line, as far as a circle goes.
    disk = shape(rows, 5, 55, 52, 52)
    for i, j in box(0, 0, 52, 52) - box(20, 25, 11, 1):
        away = ((i - 25) ** 2 + (j - 25) ** 2) ** 0.5
        assert (i, j) in disk or away > 19.4, (i, j)
        assert (i, j) not in disk or away < 21, (i, j)
    assert not disk & box(20, 25, 11, 1)

    # The other oval: a black line around the pattern.
    for j in range(31):
        row = rows[60 + j][58:124]
        first, last = row.index("#"), row.rindex("#")
        half = 30.5 * (1 - ((j - 15) / 15.5) ** 2) ** 0.5
        assert first + last == 64 and abs((last - first) / 2 - half) < 1.5, j
        inside = row[first:last + 1].strip("#")
        assert set(inside) <= {"."} if (60 + j) % 4 else inside == "", j

    # The brush is round at both ends.
    stroke = shape(rows, 130, 70, 70, 24)
    assert {j for _, j in stroke} == set(range(6, 14))
    assert min(stroke)[0] == 6 and max(stroke)[0] == 63
    assert stroke >= {(i, j) for i, j in box(10, 6, 50, 8)
                      if in_pattern(GREY, 130 + i, 70 + j)}
    assert all(in_pattern(GREY, 130 + i, 70 + j) for i, j in stroke)

    dots = shape(rows, 230, 80, 41, 41)
    assert len(dots) > 60 and shape(rows, 200, 70, 100, 60) == \
        {(i + 30, j + 10) for i, j in dots}
    assert all((i - 20) ** 2 + (j - 20) ** 2 <= 100 for i, j in dots)


def test_ovals_and_their_edges(image):
    """However flat an oval is, no pattern runs in or out."""
    ovals = [(1, 10, 10, 63, 17), (1, 10, 40, 65, 155), (1, 90, 10, 200, 21),
             (1, 90, 50, 5, 40), (1, 110, 50, 2, 90), (1, 130, 50, 26, 8),
             (1, 130, 70, 31, 107), (2, 180, 50, 57, 9), (2, 180, 70, 23, 150),
             (4, 220, 70, 61, 23), (8, 290, 70, 80, 150)]
    with VM(image, args=RTC) as v:
        start(v)
        p = new_picture(v)
        p.tool("oval")
        for pen, x, y, w, h in ovals:
            p.pen((1, 2, 4, 8).index(pen))
            p.draw((x, y), (x + w - 1, y + h - 1))
        lines = p.dots()
        for pen, x, y, w, h in ovals:
            rows = [row[x:x + w] for row in lines[y:y + h]]
            assert rows == rows[::-1] == [row[::-1] for row in rows]
            assert all("#" in row for row in rows), (w, h)
            assert any(row[0] == "#" for row in rows), (w, h)
        p.tool("fill")
        p.click(0, 0)
        black = p.dots()
        middles = [(x + w // 2, y + h // 2) for pen, x, y, w, h in ovals
                   if min(w, h) > 2 * pen]
        assert len(middles) == len(ovals) - 1
        assert black[H - 1][W - 1] == "#"
        for x, y in middles:
            assert black[y][x] == ".", (x, y)
            p.click(x, y)
        assert set("".join(p.dots())) == {"#"}


def test_filling_a_maze(image):
    """The way through it leads up and down again and again."""
    with VM(image, args=RTC) as v:
        start(v)
        p = new_picture(v)
        p.tool("line")
        for i in range(12):
            y = 10 * (i % 2)
            p.draw((20 + 20 * i, y), (20 + 20 * i, y + 245))
        p.tool("fill")
        p.pattern(BLACK)
        p.click(5, 128)
        assert set("".join(p.dots())) == {"#"}


def test_undo(image):
    """What has changed no dot is no step, and the oldest ones are
    forgotten."""
    white = make_bmp(1024, 1024, 1, lambda x, y: 1, (0, 0xFFFFFF))

    with VM(image, args=RTC, setup=lambda v: v.put("/huge.bmp", white)) as v:
        start(v)
        p = new_picture(v)
        p.draw((10, 10), (60, 10))
        line = p.dots()

        # Only white is moved. Then something is moved away and back again.
        # Undo ends that, and leaves the line alone.
        p.tool("select")
        p.draw((100, 100), (120, 120))
        p.draw((110, 110), (130, 110))
        v.press("ctrl-z")
        assert p.dots() == line
        p.draw((5, 5), (70, 20))
        p.draw((20, 15), (120, 95), (20, 15))
        v.press("ctrl-z")
        assert p.dots() == line
        p.tool("text")
        p.click(100, 100)
        v.press("spc", "ctrl-z")
        assert p.dots() == line
        v.press("ctrl-z")
        assert set("".join(p.dots())) == {"."}

        # Each of these changes the whole picture, which has 12 KB: there is
        # room for 21.
        p.tool("fill")
        for i in range(24):
            p.pattern(WHITE if i % 2 else BLACK)
            p.click(300, 200)
        v.press(*["ctrl-z"] * 20)
        assert set("".join(p.dots())) == {"."}
        v.press("ctrl-z")
        assert set("".join(p.dots())) == {"#"}
        open_menu(v, "Edit")
        assert says(v, "Redo", "Select All") and not see(v, "Undo")
        # That isn't how it was at first.
        v.press("esc", "ctrl-w")
        assert says(v, "Save changes to “New Picture”?")
        answer(v, "Don't Save")

        # A step of this one has 128 KB, so there would be room for two. But
        # it keeps four.
        v.click(*place(v, "OctoOS", SMALL), 2)
        open_file(v, "huge.bmp")
        p = Paint(v, "huge.bmp")
        p.tool("fill")
        for i in range(5):
            p.pattern(WHITE if i % 2 else BLACK)
            p.click(300, 200)
        v.press(*["ctrl-z"] * 4)
        assert set("".join(p.dots())) == {"#"} and place(v, "• huge.bmp")
        open_menu(v, "Edit")
        assert says(v, "Redo", "Select All") and not see(v, "Undo")


def test_several_pictures(image):
    """They hardly fit on the screen, but part of each can be seen."""
    with VM(image, args=RTC) as v:
        start(v)
        pictures = [new_picture(v)]
        for i in range(2, 7):
            v.press("ctrl-n")
            pictures.append(Paint(v, f"New Picture {i}"))
            if i == 4:                  # the upper edge of the first
                first = pictures[0]
                v.click(first.left + 60, first.top - 18)
                assert Paint(v, "New Picture").top == first.top
        assert len({(p.left, p.top) for p in pictures}) == 6


# ---- selecting, and the clipboard -------------------------------------------

def test_selecting(image):
    def moved(dots, x, y):
        return {(i + x, j + y) for i, j in dots}

    with VM(image, args=RTC) as v:
        start(v)
        p = new_picture(v)
        p.tool("full_box")
        p.pattern(BRICKS)
        p.draw((20, 20), (59, 49))
        bricks = shape(p.dots(), 0, 0, W, H)
        assert len(bricks) > 300

        def has(*places):
            """Copies of the bricks, moved by so much, and nothing else."""
            return shape(p.dots(), 0, 0, W, H) == set().union(
                *(moved(bricks, x, y) for x, y in places))

        # The frame is of dashes, and they move.
        p.tool("select")
        p.draw((18, 18), (61, 51))
        first = p.dots()
        assert {"#", "."} == set(first[18][18:62]) == \
            {row[61] for row in first[18:52]}
        assert first[18][62] == "." and {"####", "...."} <= \
            {first[51][x:x + 4] for x in range(18, 58)}
        v.wait_for(lambda: p.dots()[18][18:62] != first[18][18:62])

        # It can be looked at with Hand and Zoom before it is moved.
        p.tool("hand")
        p.tool("zoom")
        p.click(40, 40)
        p.tool("zoom")
        p.tool("select")

        # Moving leaves white behind. All of it is one step.
        p.draw((30, 30), (130, 40))
        p.draw((130, 40), (140, 50))
        v.press("left", "up", "esc")
        assert has((109, 19))
        v.press("ctrl-z")
        assert has((0, 0))
        v.press("ctrl-y")
        assert has((109, 19))
        v.press("ctrl-z")

        # With Ctrl or Alt, each time a copy more.
        p.draw((18, 18), (61, 51))
        for held, *way in (("ctrl", (30, 30), (130, 30)),
                           ("alt", (130, 30), (130, 130))):
            v.key(held, 1)
            p.draw(*way)
            v.key(held, 0)
        v.press("esc")
        assert has((0, 0), (100, 0), (100, 100))
        v.press("ctrl-z")
        assert has((0, 0), (100, 0))

        # What was over the edge is still there, until it is put down.
        p.draw((118, 18), (161, 51))
        p.draw((130, 30), (0, 240))
        p.draw((2, 242), (102, 142))
        v.press("esc")
        assert has((0, 0), (70, 110))
        v.press("ctrl-z")

        # Four dots of it never leave the picture, so it can be brought back.
        p.draw((118, 18), (161, 51))
        p.draw((130, 30), (383, 255))
        v.press(*["right", "down"] * 20)
        p.draw((381, 253), (131, 28))
        v.press("esc")
        assert has((0, 0), (112, 9))
        v.press("ctrl-z")

        # Backspace, also for what is up in the air.
        p.draw((118, 18), (161, 51))
        v.press("backspace")
        assert has((0, 0))
        v.press("ctrl-z")
        p.draw((118, 18), (161, 51))
        v.press("down", "down", "delete")
        assert has((0, 0))
        v.press("ctrl-z")
        assert has((0, 0), (100, 0))

        # Cut, and Paste in the middle; then in another picture.
        p.draw((118, 18), (161, 51))
        v.press("ctrl-x")
        assert has((0, 0))
        v.press("ctrl-v", "esc")
        middle = 192 - 22 - 18, 128 - 17 - 18
        assert has((0, 0), middle)
        v.press("ctrl-n")
        p = Paint(v, "New Picture 2")
        v.press("ctrl-v")
        p.draw((190, 120), (90, 120))       # it can be moved at once
        v.press("ctrl-c", "esc", "ctrl-v", "esc")
        assert has((middle[0] - 100, middle[1]), middle)
        v.press("ctrl-a", "ctrl-c", "backspace")
        assert has()
        assert place(v, "• New Picture 2")
        v.press("ctrl-v", "right", "right", "esc")
        assert has((middle[0] - 98, middle[1]), (middle[0] + 2, middle[1]))

        # There is a picture on the clipboard, so a text can't get it, and
        # neither can a name. Then it is the other way round.
        choose(v, "OctoOS", "Notes")
        v.press("a", "b", "ctrl-v")
        open_menu(v, "Edit")
        assert says(v, "Select All") and not see(v, "Paste")
        v.press("esc", "ctrl-s", "ctrl-v")
        assert SYSTEM.find([row.translate({35: 46, 46: 35})
                            for row in v.picture()], "New Note.txt")
        v.press("esc", "ctrl-a", "ctrl-c")
        v.click(p.left + 4, p.top - 10)     # to the front
        v.settle()
        v.press("ctrl-v")
        assert has((middle[0] - 98, middle[1]), (middle[0] + 2, middle[1]))
        open_menu(v, "Edit")
        assert says(v, "Undo", "Select All") and not see(v, "Paste")


def test_selecting_without_a_mouse(image):
    """Ctrl is held for the button and the pointer, so it means no copy."""
    with VM(image, args=RTC) as v:
        start(v)
        p = new_picture(v)
        p.tool("full_box")
        p.draw((20, 20), (59, 49))
        p.tool("select")
        p.draw((20, 20), (59, 49))
        for start_x, *mods in (40, "ctrl"), (80, "ctrl", "alt"):
            v.move_to(*p.at(start_x, 30))
            for key in *mods, "spc":
                v.key(key, 1)
            v.wait_for(lambda: v.screen_state()["buttons"])
            for x in range(start_x, start_x + 40, 8):   # one key, 8 dots
                v.monitor("sendkey right 20")
                v.wait_for(lambda: v.pointer() == p.at(x + 8, 30))
            for key in "spc", *mods:
                v.key(key, 0)
            v.settle()
        v.press("esc")
        assert shape(p.dots(), 0, 0, W, H) == box(60, 20, 80, 30)


def test_dashes_behind_another_picture(image):
    """They stand still there, so that the parts fit together that are drawn
    one after another."""
    with VM(image, args=RTC) as v:
        start(v)
        below = new_picture(v)
        below.tool("select")
        below.draw((20, 2), (300, 220))
        p = new_picture(v, "New Picture 2")
        p.tool("select")
        p.draw((20, 2), (300, 6))
        for _ in range(4):
            before = p.dots()[2]
            x, y = place(v, "New Picture 2")
            drag(v, x, y, x, y + 20)
            p = Paint(v, "New Picture 2")
            v.wait_for(lambda: p.dots()[2] != before)
        x, y = below.at(20, 2)
        side = "".join(row[x] for row in v.picture()[y:p.top - 20])
        assert len(side) > 60 and side in "####...." * 20


def test_writing(image):
    with VM(image, args=RTC) as v:
        start(v)
        choose(v, "OctoOS", "Notes")
        type_text(v, "from Notes")
        v.press("ctrl-a", "ctrl-c", "ctrl-w")
        answer(v, "Don't Save")
        p = new_picture(v)
        p.tool("line")
        p.draw((0, 60), (383, 60))
        line = p.dots()

        def shows(font, *lines):
            """These lines, and the line behind them."""
            rows, y = [list(row) for row in line], 32
            height, above = (16, 3) if font is SYSTEM else (11, 2)
            for text in lines:
                for j, row in enumerate(font.draw(text) if text else []):
                    for i, c in enumerate(row):
                        if c == "#":
                            rows[y + above + j][41 + i] = "#"
                y += height
            return p.dots() == ["".join(row) for row in rows]

        def caret(x, y, height):
            def there():
                rows = p.dots()
                return all(row[x] == "#" for row in rows[y:y + height])
            v.wait_for(there)

        # The caret is where the click was. It isn't in the picture.
        p.tool("text")
        p.click(40, 40)
        caret(40, 32, 16)
        v.wait_for(lambda: p.dots() == line)
        type_text(v, "Dear Adam")
        v.press("backspace")
        type_text(v, "\nhe is well.")
        lines = "Dear Ada", "he is well."
        v.wait_for(lambda: shows(SYSTEM, *lines))
        caret(41 + len(SYSTEM.draw(lines[1])[0]), 48, 16)
        p.pen(1, all=2)                     # the other font
        v.wait_for(lambda: shows(SMALL, *lines))
        v.press(*["backspace"] * 12)
        v.wait_for(lambda: shows(SMALL, "Dear Ada"))
        v.press("ctrl-v")
        v.wait_for(lambda: shows(SMALL, "Dear Adafrom Notes"))

        # A click elsewhere ends it, and keys do nothing without a caret. A
        # dot in the middle of the text is black, or white.
        p.click(200, 200)
        v.press("esc", "x", "backspace")
        assert shows(SMALL, "Dear Adafrom Notes")
        text = p.dots()
        p.click(100, 100)
        type_text(v, "one two")
        p.tool("pencil")
        v.press("ctrl-z")
        assert p.dots() == text
        v.press("ctrl-z")
        assert p.dots() == line
        v.press("ctrl-y")
        v.press("ctrl-s", "ret")
        Paint(v, "New Picture.bmp")
        check(v)
        assert read_bmp(v.disk_file("/New Picture.bmp")) == text


def test_long_texts(image):
    line = "abcdefghij klmnopqrs tuvwxyz 01234567"
    with VM(image, args=RTC, setup=lambda v: v.put(
            "/letter.txt", f"{line}\n".encode() * 21)) as v:
        start(v)
        v.click(*place(v, "OctoOS", SMALL), 2)
        open_file(v, "letter.txt")
        v.press("ctrl-a", "ctrl-c", "ctrl-w", "ctrl-w")
        p = new_picture(v)
        p.tool("text")
        p.pen(1, all=2)

        def written(x, y, *lines):
            """The dots of these lines."""
            return {(x + i, y + 11 * k + 2 + j) for k, text in enumerate(lines)
                    for j, row in enumerate(SMALL.draw(text))
                    for i, c in enumerate(row) if c == "#"}

        def dots():
            return shape(p.dots(), 0, 0, W, H)

        # All of it arrives, and there is room for more. The caret blinks.
        p.click(10, 5)
        v.press("ctrl-v", "e", "n", "d")
        letter = written(11, 0, *[line] * 21, "end")
        v.wait_for(lambda: dots() == letter)
        # But not for so much, and then for seven letters, but not for eight.
        v.press(*["ctrl-v"] * 5)
        assert says(v, "This is too much text. There can be")
        v.press("ret", *"1234567")
        assert not says(v, "This is too much text. There can be")
        v.press("8")
        assert says(v, "This is too much text. There can be")
        v.press("ret", *["backspace"] * 4)
        v.wait_for(lambda: dots() >= letter - written(11, 21 * 11, "end"))
        v.press("ctrl-z", "esc")
        assert dots() == set()

        # At the edge of the picture, words go to the next line.
        p.click(300, 100)
        type_text(v, "some words that go on below")
        lines = [""]
        for word in "some words that go on below".split():
            longer = f"{lines[-1]} {word}".strip()
            if len(SMALL.draw(longer)[0]) <= W - 1 - 301:
                lines[-1] = longer
            else:
                lines.append(word)
        assert len(lines) > 1
        v.wait_for(lambda: dots() == written(301, 95, *lines))
        v.press("ctrl-z")

        # In Zoom the caret is always seen, on its way down and up.
        p.tool("zoom")
        p.click(10, 10)
        p.tool("text")
        p.pen(0, all=2, zoomed=True)
        p.click(100, 100)
        type_text(v, "ab\ncd\nef\ngh")
        v.press(*["backspace"] * 11)
        type_text(v, "Q")
        v.wait_for(lambda: trim(row[::8] for row in p.dots()[::8]) ==
                   trim(SYSTEM.draw("Q")))


# ---- Zoom, and pictures of other sizes --------------------------------------

def test_zoom_and_hand(image):
    def color(x, y):
        """Something that isn't the same anywhere, on white."""
        return 1 - (x * y % 7 == 0 and (x + y) % 3 == 0)

    big = [[".#"[1 - color(x, y)] for x in range(1000)] for y in range(400)]

    def setup(v):
        v.put("/big.bmp", make_bmp(1000, 400, 1, color, (0, 0xFFFFFF)))
        v.put("/tiny.bmp", make_bmp(40, 21, 1, color, (0, 0xFFFFFF)))

    def part(x, y, w=W, h=H):
        return ["".join(row[x:x + w]) for row in big[y:y + h]]

    with VM(image, args=RTC, setup=setup) as v:
        start(v)
        v.click(*place(v, "OctoOS", SMALL), 2)
        open_file(v, "big.bmp")
        p = Paint(v, "big.bmp")
        assert p.dots() == part(0, 0)
        p.tool("hand")
        p.draw((300, 200), (100, 150))
        assert p.dots() == part(200, 50)
        for _ in range(3):
            p.draw((380, 250), (0, 0))      # not further than to the corner
        assert p.dots() == part(616, 144)

        def zoomed(x, y):
            """Is it this part? Each dot is a square with a white line around
            two of its sides. The small picture has the same middle."""
            rows = p.dots()
            large = "\n".join(
                "".join(7 * c + "." for c in row)
                for row in part(x, y, 48, 32) for _ in range(7))
            assert "\n".join(row for i, row in enumerate(rows) if i % 8 < 7) \
                == large
            assert all(set(row) == {"."} for row in rows[7::8])
            picture = v.picture()
            left = p.left + 24 - 24 - x
            top = p.top + 221 + 17 - 16 - y
            real = [row[p.left:p.left + 49] for row in
                    picture[p.top + 221:p.top + 256]]
            for j, row in enumerate(real):
                for i, c in enumerate(row):
                    a, b = p.left + i - left, p.top + 221 + j - top
                    if 0 <= a < 1000 and 0 <= b < 400:
                        assert c == big[b][a], (a, b)
            return True

        p.tool("zoom")
        p.click(100, 100)
        x, y = 616 + 100 - 24, 144 + 100 - 16
        assert zoomed(x, y)
        # The tools do the same there, dot by dot.
        p.tool("pencil")
        white = next(i for i in range(2, 40) if big[y + 5][x + i] == ".")
        p.draw((white * 8 + 6, 41), (white * 8 + 1, 47))
        big[y + 5][x + white] = "#"
        assert zoomed(x, y)
        p.tool("eraser")
        p.pen(1, zoomed=True)
        p.click(8 * 20 + 3, 8 * 20 + 3)
        for i, j in box(x + 17, y + 17, 6, 6):
            big[j][i] = "."
        assert zoomed(x, y)
        p.tool("hand")
        p.draw((200, 100), (120, 140))
        assert zoomed(x + 10, y - 5)
        p.tool("line")
        p.pen(0, zoomed=True)
        p.draw((3, 3), (380, 3), shift=True)
        for i in range(48):
            big[y - 5][x + 10 + i] = "#"
        assert zoomed(x + 10, y - 5)
        v.press("ctrl-z", "ctrl-y")
        # What leaves the part that is shown leaves no dots there.
        p.tool("brush")
        p.draw((100, 200), (100, 265), (204, 265), (204, 200))
        for i in range(25, 32):
            big[y - 5 + i][x + 10 + 12] = big[y - 5 + i][x + 10 + 25] = "#"
        assert zoomed(x + 10, y - 5)
        # A click on the tool leads back, and Brush is still chosen.
        p.tool("zoom")
        middle = x + 10 + 24 - 192, y - 5 + 16 - 128
        assert p.dots() == part(*middle)
        p.pen(0)
        p.draw((0, 0), (0, 10))
        for j in range(11):
            big[middle[1] + j][middle[0]] = "#"
        assert p.dots() == part(*middle)
        # Undo and Redo show what they do, wherever that is.
        p.tool("hand")
        p.draw((0, 0), (380, 0))
        p.draw((0, 0), (380, 0))
        assert p.dots() == part(0, middle[1])
        v.press("ctrl-z", "ctrl-y")
        assert p.dots() == part(middle[0] - 192, 0)
        v.press("ctrl-s", "ctrl-w")

        # A small one lies in the middle, and only that can be drawn on.
        open_file(v, "tiny.bmp")
        p = Paint(v, "tiny.bmp")
        x, y = (W - 40) // 2, (H - 21) // 2
        rows = p.dots()
        assert [row[x:x + 40] for row in rows[y:y + 21]] == part(0, 0, 40, 21)
        assert set(rows[y - 1][x - 1:x + 41]) == {"#"}
        assert is_ground(v, *p.at(4, 4), 160, 100)
        p.tool("brush")
        p.click(20, 20)
        assert not says(v, "•")
        p.pen(3)
        p.draw((x + 3, y + 3), (20, 20))
        assert p.dots()[y][x:x + 7] == "#######" and place(v, "• tiny.bmp")
        p.tool("fill")
        p.pattern(WHITE)
        p.click(x, y)
        assert p.dots()[y][x:x + 7] == "......."
        assert is_ground(v, *p.at(4, 4), 160, 100)
        p.tool("zoom")
        p.click(20, 20)                 # only this one finds it from there
        x, y = (48 - 40) // 2 * 8, (32 - 21) // 2 * 8
        rows = p.dots()
        assert set(rows[y - 1][x - 1:x + 321]) == {"#"} and \
            set(rows[y + 21 * 8][x - 1:x + 321]) == {"#"}
        assert is_ground(v, *p.at(4, 4), 24, 200)
        v.press("ctrl-s")
        assert not says(v, "•")
        check(v)
        assert read_bmp(v.disk_file("/big.bmp")) == part(0, 0, 1000, 400)
        tiny = read_bmp(v.disk_file("/tiny.bmp"))
        assert (len(tiny), len(tiny[0])) == (21, 40)


# ---- files ------------------------------------------------------------------

def test_saving(image):
    """The same questions as in Notes, whose tests have more of them."""
    def setup(v):
        v.mtools("mmd", "::/docs")
        v.put("/docs/a.txt", b"one")
        v.put("/docs/b.bmp", make_bmp(200, 100, 1, lambda x, y: x > 99,
                                      (0, 0xFFFFFF)))

    with VM(image, args=RTC, setup=setup) as v:
        start(v)
        p = new_picture(v)
        open_menu(v, "File")
        assert says(v, "New Picture") and not see(v, "New Folder")
        v.press("esc", "ctrl-w")        # nothing would be lost
        assert not says(v, "New Picture")
        p = new_picture(v)
        p.draw((10, 10), (20, 20))
        choose(v, "System", "Shut Down")
        assert says(v, "Save changes to “New Picture”?")
        answer(v, "Cancel")
        v.press("ctrl-s")
        assert asks_where(v, "Save this picture in", "OctoOS")
        type_text(v, "docs/b.bmp\n")
        assert says(v, "There is a file “b.bmp” already. Replace")
        v.press("ret", "ctrl-a")
        type_text(v, "docs/house\n")
        Paint(v, "house.bmp")
        assert not says(v, "•")
        v.press("ctrl-w")
        assert not says(v, "house.bmp")

        # Without .bmp in its name, Files knows it by its contents.
        v.cmd("mv docs/house.bmp docs/house")
        v.click(*place(v, "OctoOS", SMALL), 2)
        v.press("d", "ret")
        assert place(v, "docs")
        choose(v, "View", "as List")
        v.click(*place(v, "house", SMALL))
        v.press("ctrl-i")
        assert says(v, "Kind: picture", "Where: in /docs")
        v.press("ret", "ret")
        p = Paint(v, "house")
        assert shape(p.dots(), 5, 5, 50, 50) == {(i, i) for i in range(5, 16)}
        # It is open already.
        p.draw((10, 20), (20, 10))
        assert place(v, "• house")
        v.press("ctrl-s")
        assert not says(v, "•")
        first = v.cmd("wc docs/house")

        # Another program writes to it, and the shell deletes it.
        v.cmd("write docs/house nothing")
        p.draw((30, 10), (30, 20))
        v.press("ctrl-s")
        assert says(v, "“house” has changed on the disk since")
        answer(v, "Replace")
        assert not says(v, "•") and v.cmd("wc docs/house")[-12:] == first[-12:]
        v.cmd("rm docs/house")
        v.wait_for(lambda: see(v, "• house"))
        v.press("ctrl-s")
        assert not says(v, "•")
        v.press("ctrl-w")

        # A text and a picture are open while their folder gets another name.
        open_file(v, "b.bmp")
        p = Paint(v, "b.bmp")
        drag(v, 250, p.top - 10, 250, p.top + 170)
        p = Paint(v, "b.bmp")
        p.click(250, 90)
        folder, disk, note, picture = (200, 78), (60, 41), (450, 150), \
            (20, 330)                       # places to click on their windows
        v.click(*folder)
        v.press("a", "ret")
        assert place(v, "a.txt")
        v.press("x")
        v.click(*disk)
        v.press("d", "ctrl-r")
        type_text(v, "papers\n")
        v.click(*note)
        assert place(v, "• a.txt")
        v.press("ctrl-s")
        assert not says(v, "• a.txt")
        assert v.cmd("cat papers/a.txt") == "xone"
        v.press("ctrl-w")
        v.click(*picture)
        v.press("ctrl-s")
        assert not says(v, "•")
        # Then it goes into the trash.
        v.click(*disk)
        v.press("p")
        choose(v, "File", "Move to Trash")
        v.click(*picture)
        p.click(250, 92)
        v.press("ctrl-s")
        assert says(v, "“b.bmp” is in the trash.", "Save this picture in")
        type_text(v, "/c.bmp\n")
        assert not says(v, "•")
        check(v)
        half = box(0, 0, 100, 100)
        for name, dots in (("/c.bmp", {(158, 12), (158, 14)}),
                           ("/Trash/papers/b.bmp", {(158, 12)})):
            assert shape(read_bmp(v.disk_file(name)), 0, 0, 200, 100) == \
                half | dots
        steps = range(10, 21)
        assert shape(read_bmp(v.disk_file("/Trash/papers/house")), 0, 0, 40,
                     40) == {(i, j) for i in steps for j in (i, 30 - i)} | \
            {(30, i) for i in steps}


def test_a_full_disk(image):
    old = make_bmp(W, H, 1, lambda x, y: 1, (0, 0xFFFFFF))[:-4000]

    def setup(v):
        v.put("/a.bmp", make_bmp(64, 64, 1, lambda x, y: 1, (0, 0xFFFFFF)))
        v.put("/plan.bmp", old)
        fill(v, 5000)

    with VM(image, args=RTC, setup=setup) as v:
        start(v)
        p = new_picture(v)
        p.draw((10, 10), (20, 10))
        for name, sentence in (("new", "“new.bmp” couldn't be saved."),
                               ("plan", "“plan.bmp” couldn't be saved.")):
            v.press("ctrl-s")
            type_text(v, name + ".bmp\n")
            if name == "plan":
                answer(v, "Replace")
            assert says(v, sentence, "The disk is full, or something is wrong")
            v.press("ret", "esc")
        assert place(v, "• New Picture")
        assert "new.bmp" not in v.cmd("ls")
        v.press("ctrl-w", "ret", "ret")
        assert says(v, "couldn't be saved.")
        v.press("ret", "esc")
        assert shape(p.dots(), 0, 0, 40, 40) == box(10, 10, 11, 1)
        assert "isn't saved" in v.cmd("shutdown")
        check(v)
        assert v.disk_file("/plan.bmp") == old


def test_reading(image):
    """Files from other programs, with every number of bits."""
    pure = 0, 0xFFFFFF
    w, h = 37, 21

    def dot(x, y):
        """1 is white."""
        return int(not (x * 7 + y * 5) % 11 < 4 and x != y)

    def full(x, y):
        return pure[dot(x, y)]

    wide = [0xFFFFFF, 0x123456] + [0] * 14
    files = {
        "a1": make_bmp(w, h, 1, dot, pure),
        "b1": make_bmp(w, h, 1, lambda x, y: 1 - dot(x, y), pure[::-1], True),
        "c1": make_bmp(w, h, 1, dot, pure, info=12),
        "d4": make_bmp(w, h, 4, lambda x, y: 0 if dot(x, y) else 15, wide),
        "e8": make_bmp(w, h, 8, lambda x, y: 0 if dot(x, y) else 200,
                       wide * 16, info=124, start=1500),
        "f8": make_bmp(w, h, 8, dot, pure, True),
        "g24": make_bmp(w, h, 24, full),
        "h24": make_bmp(w, h, 24, full, top_first=True, info=12 + 28),
        "i32": make_bmp(w, h, 32, full),
        "j32": make_bmp(w, h, 32, full, masks=True),
    }
    # The darker one of two colours is black, whatever they are.
    colored = {
        "dark": make_bmp(w, h, 1, dot, (0x000040, 0x400000)),
        "light": make_bmp(w, h, 1, lambda x, y: 1 - dot(x, y),
                          (0xFFFF80, 0xFFE0E0)),
    }
    # From black at the left to white; and all of it a bright green, 150.
    grey = make_bmp(256, 64, 8, lambda x, y: x, [i * 0x10101 for i in
                                                 range(256)])
    green = make_bmp(100, 80, 24, lambda x, y: 0x00FF00)

    def setup(v):
        for name, data in {**files, **colored, "grey": grey,
                           "green": green}.items():
            v.put(f"/{name}.bmp", data)

    def shown(p, w, h):
        x, y = (W - w) // 2, (H - h) // 2
        return [row[x:x + w] for row in p.dots()[y:y + h]]

    with VM(image, args=RTC, setup=setup) as v:
        start(v)
        v.click(*place(v, "OctoOS", SMALL), 2)
        choose(v, "View", "as List")
        drag(v, 376, 248, 376, 335)     # to see all of them
        picture = ["".join("#."[dot(x, y)] for x in range(w))
                   for y in range(h)]
        for name in files:
            open_file(v, name + ".bmp")
            p = Paint(v, name + ".bmp")
            assert shown(p, w, h) == picture, name
            v.press("ctrl-w")
        for name in colored:
            open_file(v, name + ".bmp")
            assert shown(Paint(v), w, h) == picture, name
            v.press("ctrl-w")

        open_file(v, "green.bmp")
        rows = shown(Paint(v), 100, 80)
        assert 0.32 < sum(row.count("#") for row in rows) / 8000 < 0.5
        v.press("ctrl-w")
        open_file(v, "grey.bmp")
        p = Paint(v)
        rows = shown(p, 256, 64)
        black = [sum(row[x:x + 32].count("#") for row in rows) / 2048
                 for x in range(0, 256, 32)]
        assert black == sorted(black, reverse=True)
        assert black[0] > 0.95 and black[7] < 0.05
        assert all(abs(black[i] - (7.5 - i) / 8) < 0.1 for i in range(8))

        # It is a new picture: the file isn't touched.
        v.press("ctrl-s")
        assert asks_where(v, "Save this picture in", "OctoOS")
        type_text(v, "dots\n")
        Paint(v, "dots.bmp")
        check(v)
        assert v.disk_file("/grey.bmp") == grey
        assert read_bmp(v.disk_file("/dots.bmp")) == rows


def test_the_picture_among_the_examples(image):
    """It fits into the window, and is as Paint itself would write it."""
    data = (ROOT / "examples/harbour.bmp").read_bytes()
    with VM(image, args=RTC) as v:
        start(v)
        for name in "OctoOS", "examples", "harbour.bmp":
            open_file(v, name)
            v.settle()
        p = Paint(v, "harbour.bmp")
        assert p.dots() == read_bmp(data)
        choose(v, "File", "Save As")
        type_text(v, "/mine\n")
        Paint(v, "mine.bmp")
        v.poweroff()
        assert v.disk_file("/mine.bmp") == data


def test_as_in_web(image):
    """Colours become the same dots there. Only, a file that begins with its
    last row is read in that order here."""
    def color(x, y):
        """Something round, in front of colours that change slowly."""
        near = (x - 60) ** 2 + (y - 40) ** 2
        return x * 0x20000 + y * 0x300 + 99 if near > 900 else \
            0xE0C080 if near > 200 else 0x103050

    w, h = 120, 80
    with VM(image, args=RTC, setup=lambda v: (
            v.put("/web/round.bmp", make_bmp(w, h, 24, color, top_first=True)),
            v.put("/web/icon.bmp", make_bmp(
                40, 40, 24, lambda x, y: 0xFFE0A0 if 9 < x < 30 else 0xFFFFFF,
                top_first=True)))) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        for name, w, h in ("round.bmp", w, h), ("icon.bmp", 40, 40):
            v.press("tab")
            type_text(v, f"/web/{name}\n")
            v.wait_for(lambda: see(v, name))
            v.settle()
            there = [row[24 + 10:][:w] for row in v.picture()[73 + 8:][:h]]
            v.press("ctrl-g")
            here = Paint(v).dots()
            assert there == [row[(W - w) // 2:][:w]
                             for row in here[(H - h) // 2:][:h]]
            assert 0.1 < sum(row.count("#") for row in there) / w / h < 0.8
            v.press("ctrl-w")


def test_files_that_lie(image):
    """Nothing in a file is true only because it says so."""
    good = make_bmp(50, 40, 8, lambda x, y: x, [0] * 256)

    def with_number(at, number, size=4):
        return good[:at] + (number % (1 << 8 * size)).to_bytes(
            size, "little") + good[at + size:]

    not_ours, damaged, large = ("isn't a picture that Paint can", "is damaged.",
                                "is too large. A picture can have")
    files = [
        (b"", not_ours), (b"BM", not_ours), (b"a letter to Ada" * 9, not_ours),
        (b"BM" + b"\xff" * 200, not_ours), (good[:30], damaged),
        (good[:300], damaged), (good[:-1], damaged),
        (with_number(10, 0xFFFFFFF0), damaged),     # where the rows are
        (with_number(10, 20), damaged),
        (with_number(14, 0xFFFFFFFF), not_ours),    # the head's length
        (with_number(18, 0), damaged), (with_number(18, -5), damaged),
        (with_number(18, 0x10000001), large), (with_number(18, 1025), large),
        (with_number(22, 0), damaged), (with_number(22, 1 << 31), large),
        (with_number(28, 16, 2), not_ours), (with_number(28, 0, 2), not_ours),
        (with_number(30, 1), not_ours),             # it is compressed
        (good + bytes(5 << 20), large),
    ]
    assert len(files) <= 20     # as many can be opened at once

    def setup(v):
        v.mtools("mmd", "::/odd")
        for i, (data, _) in enumerate(files):
            v.put(f"/odd/{i:02}.bmp", data)
        # More colours than there can be, and fewer than it uses: the others
        # are black.
        v.put("/many.bmp", with_number(46, 0xFFFFFFFF))
        v.put("/few.bmp", make_bmp(50, 40, 8, lambda x, y: x, [0xFFFFFF] * 9))

    with VM(image, args=RTC, setup=setup) as v:
        start(v)
        v.click(*place(v, "OctoOS", SMALL), 2)
        for name, white in ("few.bmp", 9), ("many.bmp", 0):
            open_file(v, name)
            p = Paint(v, name)
            rows = p.dots()[(H - 40) // 2:][:40]
            assert {row[(W - 50) // 2:][:50] for row in rows} == \
                {"." * white + "#" * (50 - white)}, name
            v.press("ctrl-w")
        v.press("o", "ret")
        assert place(v, "odd")
        v.press("ctrl-a", "ret")
        for i, (_, sentence) in enumerate(files):
            assert says(v, f"“{i:02}.bmp”", sentence), i
            v.press("ret")
        assert place(v, "odd")
        new_picture(v)
        check(v)


def test_little_memory(image):
    """With 4 MB there is room for some pictures, and then a sentence."""
    def setup(v):
        v.put("/huge.bmp", make_bmp(1024, 1024, 1, lambda x, y: x != y,
                                    (0, 0xFFFFFF)))
        v.put("/color.bmp", make_bmp(1024, 1024, 24, lambda x, y: 0x808080))

    def no_room(v):
        v.settle()
        return see(v, "There isn't enough memory for another") or \
            see(v, "“huge.bmp” needs more memory than")

    with VM(image, args=(*RTC, "-m", "4M"), setup=setup) as v:
        start(v)
        p = new_picture(v)
        p.tool("full_box")
        for i in range(2, 8):
            p.pattern(i)
            p.draw((10 * i, 10), (300, 200))
        last = p.dots()
        v.press(*["ctrl-z"] * 5)
        assert shape(p.dots(), 0, 0, 20, H) == set()
        v.press(*["ctrl-y"] * 5)
        assert p.dots() == last

        disk = place(v, "OctoOS", SMALL)
        v.click(*disk, 2)
        # A file of 3 MB: only its dots have to be in memory.
        open_file(v, "color.bmp")
        v.settle()
        black = "".join(Paint(v).dots()).count("#")
        assert 0.4 < black / (W * H) < 0.6, black
        v.press("ctrl-w", "ctrl-w")
        for count in range(200):
            v.press("ctrl-n")
            if no_room(v):
                break
        else:
            assert False, "there was always room"
        assert count >= 5
        v.press("ret", "ctrl-w")

        # What is left isn't enough for so many steps. The oldest ones make
        # room for the others, without a question.
        p = Paint(v)
        p.tool("full_box")
        seen = []
        for i in range(8):
            p.pattern(2 + i)
            p.draw((0, 0), (W - 1, H - 1))
            seen.append(p.dots())
        v.press("ctrl-z")
        assert p.dots() == seen[-2] != seen[-1]
        v.press("ctrl-w")
        answer(v, "Don't Save")

        # Close one after another until a very large one can be opened. Then
        # there isn't enough left for what changes all of it.
        for _ in range(count):
            v.click(*disk, 2)
            open_file(v, "huge.bmp")
            if not no_room(v):
                break
            v.press("ret", "ctrl-w", "ctrl-w")
        p = Paint(v, "huge.bmp")
        rows = p.dots()
        p.tool("fill")
        p.click(300, 10)
        assert says(v, "There isn't enough memory for this.")
        v.press("ret")
        for button in "Cancel", "Go On":
            assert p.dots() == rows
            v.press("ctrl-a", "backspace")
            assert says(v, "There isn't enough memory to undo this")
            answer(v, button)
        assert shape(p.dots(), 0, 0, W, H) == set()
        open_menu(v, "Edit")
        assert says(v, "Select All") and not see(v, "Undo")
        v.press("esc", "ctrl-s")
        assert not says(v, "•")
        assert "isn't saved" in v.cmd("shutdown")       # the first picture
        check(v)
        assert read_bmp(v.disk_file("/huge.bmp")) == \
            ["." * 1024] * 1024
