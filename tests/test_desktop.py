"""The desktop: windows, menus and the small applications in it, on the real
screen with a real mouse."""

import heapq

from desktop import (AWAY, BAR, H, SMALL, SYSTEM, TERMINAL, W, choose, drag,
                     inverted, is_grey, open_menu, place, reads, see, start)
from octo import VM

# A clock that doesn't depend on how fast this computer is.
RTC = "-rtc", "base=2026-12-29T14:05:00,clock=vm"


# ---- the fonts, without a machine -------------------------------------------

def test_fonts(image):
    for font in SYSTEM, SMALL, TERMINAL:
        for name, dots in font.glyphs:
            assert len(name) == 1 and len(set(map(len, dots))) == 1, name
            assert set("".join(dots)) <= {"#", "."}, name
    for font in SYSTEM, SMALL:
        names = [name for name, _ in font.glyphs]
        assert len(set(names)) == len(names)
        assert set(map(chr, range(32, 127))) <= set(font.by_name)
        assert set("–—‘’‚“”„…•€£«»¡¿ßæøŁı´ˆ˜¨˚ˇ˘¯˙˝¸˛□") <= set(names)
        # Only these may look the same.
        drawn = {}
        for name, dots in font.glyphs:
            drawn["/".join(dots)] = drawn.get("/".join(dots), "") + name
        assert {both for both in drawn.values() if len(both) > 1} <= \
            {"ÐĐ", "−–", ",‚", "x×", "<‹", ">›", "^ˆ", "°˚", "\"˝"}


def test_terminal_font_is_code_page_437(image):
    glyphs = TERMINAL.glyphs
    assert len(glyphs) == 256
    signs = "␣☺☻♥♦♣♠•◘○◙♂♀♪♫☼►◄↕‼¶§▬↨↑↓→←∟↔▲▼␣"
    for code, (name, dots) in enumerate(glyphs):
        assert name == (signs[code] if code <= 32 else
                        "⌂" if code == 127 else "␣" if code == 255 else
                        bytes([code]).decode("cp437"))
        assert len(dots) == 10 and len(dots[0]) == 6

    # Lines go on from one cell to the next.
    dots = TERMINAL.by_name
    for line, right, left in (("─", "┌├└┬┼┴╟╙╓", "┐┤┘┬┼┴╢╖╜"),
                              ("═", "╔╠╚╦╬╩╞╒╘", "╗╣╝╦╬╩╡╕╛")):
        for c in line + right:
            assert [r[-1] for r in dots[c]] == [r[0] for r in dots[line]], c
        for c in line + left:
            assert [r[0] for r in dots[c]] == [r[0] for r in dots[line]], c
    for line, below, above in (("│", "┌┐┬├┤┼╒╕╤", "└┘┴├┤┼╘╛╧"),
                               ("║", "╔╗╦╠╣╬╓╖╥", "╚╝╩╠╣╬╙╜╨")):
        for c in line + below:
            assert dots[c][-1] == dots[line][0], c
        for c in line + above:
            assert dots[c][0] == dots[line][0], c


# ---- the desktop ------------------------------------------------------------

def test_ground_and_menus(image):
    with VM(image, args=RTC) as v:
        start(v)
        assert see(v, "14:05")
        for name in "OctoOS", "Trash":
            assert see(v, name, SMALL), name
        picture = v.picture()
        assert all(picture[y][x] == "#" for y in (0, H - 1) for x in (0, W - 1))
        assert is_grey(picture, 20, 60, 220, 260)

        # A click on a title and one on an item, with the title inverted.
        open_menu(v, "File")
        assert not see(v, "File")
        assert SYSTEM.find(inverted(v.picture()), "File")
        assert not see(v, "New Folder")         # it is grey
        v.click(300, 300)
        v.settle()
        assert see(v, "File")

        # Held down, from menu to menu. It isn't a choice to let go outside.
        file, system = place(v, "File")[0], place(v, "System")[0]
        v.move_to(file, BAR)
        v.button(1)
        v.move_to(system, BAR)
        for item in "Text Screen", "Restart", "Shut Down":
            assert place(v, item)
        assert not see(v, "Empty Trash…")
        x, y = place(v, "Restart")
        v.move_to(x + 40, y)
        v.settle()
        assert SYSTEM.find(inverted(v.picture()), "Restart")
        v.move_to(300, 300)
        v.settle()
        assert see(v, "Restart")
        v.button(0)
        v.settle()
        assert not see(v, "Restart") and not v.is_text()

        # The arrows and Enter work as well in an open menu.
        open_menu(v, "OctoOS")
        v.press("down", "down", "down", "up", "ret")
        v.settle()
        assert see(v, "Calculator")

        # The first program gives the screen back, and there is a second one.
        open_menu(v, "System")
        v.click(*place(v, "Text Screen"))
        v.wait_for(v.is_text)
        v.cmd("echo still here")
        start(v)


def test_windows(image):
    with VM(image, args=RTC) as v:
        start(v)
        choose(v, "OctoOS", "Puzzle")
        drag(v, *place(v, "Puzzle"), 330, 60)
        assert place(v, "Puzzle") == (330, 60)
        choose(v, "OctoOS", "Clock")
        drag(v, *place(v, "Clock"), 330, 150)       # over the puzzle
        assert place(v, "Clock") == (330, 150)

        # Only the active window has stripes, and a click brings one forward.
        def stripes(name):
            x, y = place(v, name)
            row = v.picture()[y - 3]
            return row[x + 32:x + 50] == "#" * 18
        assert stripes("Clock") and not stripes("Puzzle")
        v.click(*place(v, "Puzzle"))
        v.move_to(*AWAY)
        assert stripes("Puzzle") and not see(v, "Clock")

        # Its close box only counts if the button is let go there.
        x, y = SYSTEM.find(v.picture(), "Puzzle")[0]
        picture = v.picture()
        left = picture[y + 1].rindex(".#" + "." * 9 + "#.", 0, x) + 6
        v.move_to(left, y + 5)
        v.button(1)
        v.move_to(left, y + 40)
        v.button(0)
        assert place(v, "Puzzle")
        v.click(left, y + 5)
        v.settle()
        assert not see(v, "Puzzle") and stripes("Clock")

        # Ctrl-W is the menu's Close, for the active window. It can't be
        # moved out of reach.
        v.drag(*place(v, "Clock"), 511, 341)
        v.settle()
        x, y = v.pointer()
        assert "#" in v.picture()[y - 3]
        v.press("ctrl-w")
        v.settle()
        assert is_grey(v.picture(), 0, 50, 440, 280)


def test_about(image):
    with VM(image, args=(*RTC, "-m", "4M")) as v:
        start(v)
        choose(v, "OctoOS", "About OctoOS…")
        assert see(v, "About OctoOS")
        for text in "Version 0.5", "Memory", "Disk":
            assert see(v, text, SMALL), text
        assert len(SMALL.find(v.picture(), "MB free")) == 2


def test_calculator(image):
    with VM(image, args=RTC) as v:
        start(v)
        choose(v, "OctoOS", "Calculator")

        x, y = place(v, "Calculator")
        left, top = x - 78, y + 8

        def shows(text):
            v.settle()
            return reads(v.picture(), left + 11, top + 11, 134, 20, text)

        buttons = {}
        for r, row in enumerate(("C±←÷", "789×", "456−", "123+", "0 .=")):
            for c, key in enumerate(row):
                w = 66 if key == "0" else 30
                box = left + 9 + 36 * c, top + 41 + 28 * r, w, 22
                assert key == " " or reads(
                    v.picture(), box[0] + 7, box[1] + 1, w - 14, 20, key), key
                buttons[key] = box[0] + w // 2, box[1] + 11

        for keys, text in (("12+30=", "42"), ("C2+3×4=", "20"),
                           ("C7−10=", "-3"), ("±÷4=", "0.75")):
            for key in keys:
                v.click(*buttons[key])
            assert shows(text), keys

        # The keyboard does the same. 0.1 + 0.2 is 0.3, and no more.
        for keys, text in (
                ("c dot 1 shift-equal dot 2 ret", "0.3"),
                ("c 1 slash 3 ret", "0.333333333333"),
                ("c dot 3 minus dot 1 minus dot 2 ret", "0"),
                ("c 5 slash 0 ret", "Error"),
                ("8 1 2 backspace slash 9 equal", "9")):
            v.press(*keys.split())
            assert shows(text), keys

        # Copy, and paste after something else.
        v.press("ctrl-c", "c", "4", "ctrl-v", "asterisk", "2", "ret")
        assert shows("18")


# ---- the puzzle, played ------------------------------------------------------

SOLVED = tuple(range(1, 16)) + (0,)


def neighbours(tiles):
    """Each move: the key for it, and what the tiles are then."""
    gap = tiles.index(0)
    for key, step, possible in (("up", 4, gap < 12), ("down", -4, gap > 3),
                                ("left", 1, gap % 4 < 3),
                                ("right", -1, gap % 4)):
        if possible:
            moved = list(tiles)
            moved[gap], moved[gap + step] = moved[gap + step], 0
            yield key, gap + step, tuple(moved)


def solve(tiles):
    """Not the shortest way, but one that is found at once."""
    def far(tiles):
        return sum(abs(i // 4 - (t - 1) // 4) + abs(i % 4 - (t - 1) % 4)
                   for i, t in enumerate(tiles) if t)

    seen, heap = {tiles: None}, [(0, 0, tiles)]
    while heap:
        _, steps, now = heapq.heappop(heap)
        if now == SOLVED:
            break
        for key, place_, then in neighbours(now):
            if then not in seen:
                seen[then] = now, key, place_
                heapq.heappush(heap, (steps + 1 + 6 * far(then), steps + 1,
                                      then))
    way = []
    while seen[now]:
        now, key, place_ = seen[now]
        way.append((key, place_))
    return way[::-1]


def test_puzzle(image):
    with VM(image, args=RTC) as v:
        start(v)
        choose(v, "OctoOS", "Puzzle")
        x, y = place(v, "Puzzle")
        left, top = x - 73, y + 8

        def box(i):
            return left + 6 + i % 4 * 34, top + 6 + i // 4 * 34

        def middle(i):
            return box(i)[0] + 16, box(i)[1] + 16

        def read():
            v.settle()
            picture, tiles = v.picture(), []
            for i in range(16):
                x, y = box(i)
                found = [n for n in range(1, 16) if
                         reads(picture, x + 2, y + 2, 28, 28, str(n))]
                assert found or is_grey(picture, x, y, 32, 32), i
                tiles += found or [0]
            return tuple(tiles)

        tiles = read()
        assert sorted(tiles) == list(range(16)) and tiles != SOLVED
        way = solve(tiles)
        # With the mouse as long as it is under way, and then with the keys.
        for key, i in way[:5]:
            v.click(*middle(i))
            v.move_to(*AWAY)
            tiles = next(then for k, _, then in neighbours(tiles) if k == key)
            assert read() == tiles
        for key, _ in way[5:]:
            v.press(key)
        v.settle()
        assert see(v, "That's it! You did it in")
        assert see(v, f"{len(way)} moves.")
        v.press("esc")
        assert read() == SOLVED
        # A click on another row or column does nothing.
        v.click(*middle(0))
        v.move_to(*AWAY)
        assert read() == SOLVED
