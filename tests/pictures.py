#!/usr/bin/env python3
"""Take the pictures for README.md, as "make pictures" does:

    tests/pictures.py os.img pictures [name...]

They come from OctoOS itself, as somebody uses it, with a few files of his own.
Each run makes the same ones. A dot is 2 x 2 in them, so that it stays sharp on
all screens.
"""

import struct
import sys
import time
import zlib
from pathlib import Path

from desktop import H, SYSTEM, W, choose, drag, place, start
from octo import ROOT, VM
from test_files import click as click_icon
from test_paint import Paint
from test_program import bring, corner, run
from test_web import BOLD, go

# The small ones show a window with a little of what is around it: so many dots
# from the left edge and below the menus.
SMALL = 444, 20, 328

LETTER = """Dear Ada,

the picture of the harbour is finished. I had to hurry with the last house, \
as the sun was nearly gone. The small boat at the quay is yours.

The ferry leaves at 9:40 on Sunday. I have saved you a seat at the window.

See you soon,
Tom
"""
PAGE = """<title>The old harbour</title>
<h1>The old harbour</h1>
<p><img src="strip.bmp" alt="The harbour in the evening">
<p>Ships have come here for three hundred years. Today it is mostly sailing
boats, and the <b>ferry to the islands</b>.
<table>
<tr><th>Ferry<th>from here<th>from the islands
<tr><td>Monday to Saturday<td>7:30, 16:20<td>9:15, 18:05
<tr><td>Sunday<td>9:40<td>17:30
</table>
<p><a href="lighthouse.html">The lighthouse</a> is open in summer.
"""


def strip(top, height):
    """These rows of the picture among the examples, as a picture."""
    data = (ROOT / "examples/harbour.bmp").read_bytes()
    start, width, rows = struct.unpack_from("<I4xII", data, 10)
    size = (width + 31) // 32 * 4
    at = start + (rows - top - height) * size
    head = bytearray(data[:start])
    struct.pack_into("<I", head, 2, start + height * size)
    struct.pack_into("<I", head, 22, height)
    struct.pack_into("<I", head, 34, height * size)
    dots = bytearray(data[at:at + height * size])
    for i in range(0, len(dots), size):         # without the frame around it
        dots[i] |= 0x80
        dots[i + (width - 1) // 8] |= 1 << -width % 8
    return bytes(head + dots)


def write_png(path, rows):
    """A black and white picture, each dot as 2 x 2. Every second row says only
    that it is the same as the one above."""
    lines = []
    for row in rows:
        bits = "".join("00" if dot == "#" else "11" for dot in row)
        bits += "0" * (-len(bits) % 8)
        lines.append(b"\0" + int(bits, 2).to_bytes(len(bits) // 8, "big"))
        lines.append(b"\2" + bytes(len(bits) // 8))
    parts = (b"IHDR", struct.pack(">IIBBBBB", 2 * len(rows[0]), 2 * len(rows),
                                  1, 0, 0, 0, 0)), \
        (b"IDAT", zlib.compress(b"".join(lines), 9)), (b"IEND", b"")
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + b"".join(
        struct.pack(">I", len(data)) + kind + data +
        struct.pack(">I", zlib.crc32(kind + data)) for kind, data in parts))


# ---- using it ----------------------------------------------------------------

def frame(v, name):
    """The edges of the active window with this title: left, top, right and
    bottom."""
    left, top = corner(v, name)
    left, top, rows = left - 1, top - 19, v.picture()
    right = rows[top].index(".", left) - 1
    black = "#" * (right - left - 4)    # what is beside it can be black, too
    bottom = top + 1
    while not (rows[bottom].startswith(black, left + 1) and
               rows[bottom + 1].startswith(black, left + 1)):   # the shadow
        bottom += 1
    return left, top, right, bottom


def arrange(v, name, x, y, w=0, h=0):
    """Bring the active window to this place, perhaps with another size."""
    v.settle()
    left, top, right, bottom = frame(v, name)
    if w:
        drag(v, right - 8, bottom - 8, left + w - 9, top + h - 9)
    drag(v, left + 32, top + 9, x + 32, y + 9)


def resting(v):
    """The screen with the caret, if there is one: that blinks."""
    v.move_to(W - 1, H - 1)
    v.settle()
    end, seen = time.time() + 1.5, []
    while time.time() < end:
        seen.append(v.picture())
    return max(seen, key=lambda rows: sum(row.count("#") for row in rows))


def cut(rows):
    width, top, bottom = SMALL
    return [row[:width] for row in rows[top:bottom]]


# ---- the pictures ------------------------------------------------------------

def desktop(v):
    click_icon(v, "OctoOS", 2)
    v.settle()
    click_icon(v, "Summer", 2)
    v.settle()
    bring(v, "OctoOS")
    v.press("ctrl-w")
    v.settle()
    click_icon(v, "Harbour.bmp", 2)
    arrange(v, "Harbour.bmp", 8, 26)
    bring(v, "Summer")
    v.settle()
    v.press("l", "ret")
    arrange(v, "Letter to Ada.txt", 244, 196, 212, 132)
    bring(v, "Summer")
    arrange(v, "Summer", 20, 226, 236, 100)
    bring(v, "Letter to Ada.txt")
    rows = resting(v)
    assert SYSTEM.find(rows, "10:09"), "this has taken more than a minute"
    return rows


def paint(v):
    """A part of it, eight times as large."""
    open_example(v, "harbour.bmp")
    arrange(v, "harbour.bmp", 4, 24)
    picture = Paint(v, "harbour.bmp")
    picture.tool("zoom")
    picture.click(49, 38)                   # the top of the lighthouse
    picture.tool("pencil")
    return cut(resting(v))


def sheet(v):
    open_example(v, "budget.sheet")
    arrange(v, "budget.sheet", 4, 24)
    v.click(*place(v, "9702.35", BOLD))
    return cut(resting(v))


def web(v):
    choose(v, "OctoOS", "Web")
    go(v, "/web/harbour.html")
    arrange(v, "The old harbour", 4, 24, 436, 300)
    return cut(resting(v))


def open_example(v, name):
    click_icon(v, "OctoOS", 2)
    v.settle()
    click_icon(v, "examples", 2)
    v.settle()
    click_icon(v, name, 2)
    for folder in "examples", "OctoOS":
        bring(v, folder)
        v.press("ctrl-w")
        v.settle()


def basic(v):
    """Bricks. What happens depends only on where the mouse is when the ball
    comes down, so this is always the same game."""
    open_example(v, "bricks.bas")
    arrange(v, "bricks.bas", 4, 24)
    run(v, "bricks")
    arrange(v, "bricks", 50, 44)
    left, top = corner(v, "bricks")

    def ball():
        """How far down it is, if it is below the bricks."""
        rows = v.picture()[top:]
        return next((y + 4 for y in range(98, 240)
                     if "#" in rows[y][left + 2:left + 382]), 0)

    def put(x):
        """The pointer, and so the paddle. It is below the picture, where it
        hides nothing."""
        v.move_to(left + x, H - 1)
        v.wait_for(lambda: v.picture()[top + 246].startswith(
            "." + "#" * 52, left + x - 27))

    first, *others = 112, 260, 358, 200
    put(first)
    v.click(left + first, top + 200)
    v.wait_for(lambda: not SYSTEM.find(v.picture(), "Click to throw the"))
    for x in others:
        put(x)
        if x != others[-1]:     # up it goes, down, and up again
            v.wait_for(lambda: ball() < 150)
            v.wait_for(lambda: ball() > 225)
            v.wait_for(lambda: ball() < 220)
    v.wait_for(lambda: SYSTEM.find(v.picture(), "Points: 420"))
    before = None
    while True:         # one look after the other, and none at half a picture
        v.monitor("stop")
        if ball() >= 175 and v.picture() == before:
            return cut(before)
        before = v.picture()
        v.monitor("cont")


PICTURES = desktop, paint, sheet, web, basic


def own_files(v):
    """What somebody has on his disk. It isn't a new one any more."""
    v.map = ROOT / "build/kernel.map"
    v.mtools("mdel", "::/settings")
    v.mtools("mmd", "::/Summer")
    harbour = (ROOT / "examples/harbour.bmp").read_bytes()
    budget = (ROOT / "examples/budget.sheet").read_bytes()
    for name, data in {
            "Summer/Harbour.bmp": harbour, "Summer/Costs.sheet": budget,
            "Summer/Letter to Ada.txt": LETTER.encode(),
            "Summer/Ferries.txt": b"Sunday 9:40\n",
            "web/harbour.html": PAGE.encode(), "web/strip.bmp": strip(84, 116),
            "examples/bricks.txt": b"1280\n"}.items():
        v.put("/" + name, data)


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    image, folder, *names = sys.argv[1:]
    for take in PICTURES:
        if names and take.__name__ not in names:
            continue
        with VM(image, setup=own_files, args=(
                "-nic", "none", "-rtc",
                "base=2027-06-18T10:09:00,clock=vm")) as v:
            start(v)
            rows = take(v)
        path = Path(folder, take.__name__ + ".png")
        write_png(path, rows)
        print(f"{path}: {path.stat().st_size} bytes")


if __name__ == "__main__":
    main()
