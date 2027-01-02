"""The desktop: windows, menus and the small applications in it, on the real
screen with a real mouse."""

import heapq
import re
import socket

from desktop import (AWAY, BAR, H, SMALL, SYSTEM, TERMINAL, W, choose, drag,
                     inverted, is_grey, open_menu, place, reads, see, start,
                     type_text)
from octo import ROOT, VERSION, VM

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
        # Columns of numbers have to line up.
        assert len({len(font.by_name[digit][0]) for digit in "0123456789"}) \
            == 1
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
        def welcome():
            """It is there for a second, so the machine only runs between two
            looks at it."""
            v.monitor("cont")
            v.run_for(0.02)
            v.monitor("stop")
            return v.screen_state()["quiet"] and see(v, "Welcome to OctoOS.")

        v.send("desktop\r")
        v.wait_for(welcome, 60)
        v.monitor("cont")
        v.wait_for(lambda: not see(v, "Welcome to OctoOS."))
        v.settle()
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
        assert see(v, "New Folder") and not see(v, "Get Info")  # it is grey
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
        v.press("down", "down", "down", "down", "down", "up", "ret")
        v.settle()
        assert see(v, "Calculator")

        # The first program gives the screen back, and there is a second one.
        open_menu(v, "System")
        v.click(*place(v, "Text Screen"))
        v.wait_for(v.is_text)
        v.cmd("echo still here")
        start(v)


def test_after_months(image):
    """After 248 days the number of clock ticks is a negative one for the
    desktop. Its windows have to go on and follow the disk."""
    with VM(image, args=RTC) as v:
        # timer_ticks begins with a load of the number: mov eax, [address].
        with open(v.map) as f:
            at = re.search(r"(0x\w+) +timer_ticks\n", f.read())[1]
        code = re.findall(r"0x(\w\w)\b", v.monitor(f"xp /5bx {at}"))
        assert code[-5] == "a1", code
        ticks = int("".join(code[:-5:-1]), 16)
        # QEMU's debugger can write to the memory.
        v.monitor(f"gdbserver unix:{v.dir}/gdb,server=on,wait=off")
        with socket.socket(socket.AF_UNIX) as gdb:
            gdb.settimeout(10)
            gdb.connect(v.dir + "/gdb")
            command = f"M{ticks:x},4:00000090"
            gdb.sendall(f"${command}#{sum(command.encode()) % 256:02x}"
                        .encode())
            said = b""
            while not said.endswith(b"$OK#9a"):
                part = gdb.recv(100)
                assert part, said
                said += part
            gdb.sendall(b"+$D#44")
            gdb.recv(100)
        assert "up 24159" in v.cmd("uptime")    # seconds: 279 days

        start(v)
        v.click(*place(v, "OctoOS", SMALL), 2)
        v.move_to(*AWAY)
        assert place(v, "OctoOS")
        v.cmd("write new.txt x")
        v.wait_for(lambda: see(v, "new.txt", SMALL))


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
        x, y = SYSTEM.find(v.picture(), "Puzzle")[0]
        picture = v.picture()
        left = picture[y + 1].rindex(".#" + "." * 9 + "#.", 0, x) + 6

        # Where a close box is going to be there is none before: a click there
        # does the same. But a window can be dragged at once.
        choose(v, "OctoOS", "Clock")
        assert stripes("Clock") and not stripes("Puzzle")
        v.click(left, y + 5)
        v.move_to(*AWAY)
        assert stripes("Puzzle") and not see(v, "Clock")
        choose(v, "OctoOS", "Clock")
        drag(v, *place(v, "Puzzle"), 330, 70)
        assert place(v, "Puzzle") == (330, 70) and stripes("Puzzle")
        drag(v, 330, 70, 330, 60)

        # The close box only counts if the button is let go there.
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


# ---- what the windows of tests/user/form.c use ------------------------------

FORM = "test/form.elf &"


def open_form(v):
    """Its window, by a double click on the disk's icon. Returns the upper
    left corner of the part that it draws in."""
    start(v, FORM)
    v.click(*place(v, "OctoOS", SMALL), 2)
    v.move_to(*AWAY)
    x, y = place(v, "Form")
    assert see(v, "opened /", SMALL)
    return x - 217, y + 23


def test_text_field(image):
    with VM(image, args=RTC) as v:
        left, top = open_form(v)

        def caret(at):
            """Is there one after a text so wide, and nothing else?"""
            picture = v.picture()
            return [row[left + 8 + at:left + 88]
                    for row in picture[top + 8:top + 19]] == \
                ["#" + "." * (79 - at)] * 11

        def width(text):
            return len(SMALL.draw(text)[0])

        def has(text):
            """The caret must be gone for a moment: it touches the letters."""
            v.wait_for(lambda: reads(v.picture(), left + 8, top + 8, 80, 11,
                                     text, SMALL))

        # All of the long name is selected and gives way to what is typed.
        assert SMALL.find(inverted(v.picture()), "than its field")
        v.press("n", "e", "w")
        has("new")
        v.press("ctrl-a", "ctrl-c", "ctrl-v", "ctrl-v")
        has("newnew")

        # With the mouse, with Shift and an arrow, and at both ends.
        drag(v, left + 9 + width("new"), top + 12, left + 200, top + 12)
        v.press("shift-left", "x")
        has("newxw")
        v.press("home", "delete", "backspace", *"i" * 30, "shift-home",
                "shift-dot")
        has(">ewxw")
        v.press("end", "shift-left", "ctrl-x")
        has(">ewx")

        # Once more a text that is wider than the field, now without its end.
        v.press("home", *"abcdefghijklmnop", "end", *["backspace"] * 5)
        v.settle()
        assert see(v, "klmnop"[:-1], SMALL)
        v.press("shift-home", "backspace")

        # A caret blinks in the active window, and only there.
        v.wait_for(lambda: caret(0))
        v.wait_for(lambda: not caret(0))
        v.click(250, 330)
        for _ in range(2):
            v.wait_for(lambda: not see(v, "caret", SMALL))
            v.wait_for(lambda: see(v, "caret", SMALL))
            assert not caret(0)

        # The place where the button is let go counts, also if the program has
        # had no turn to see how the mouse got there.
        for _ in range(8):
            v.spin()
        v.click(*place(v, "Form"))
        v.press("n", "e", "w")
        v.drag(left + 10, top + 12, left + 60, top + 12)
        v.move_to(*AWAY)
        v.wait_for(lambda: SMALL.find(inverted(v.picture()), "new"))


def test_scroll_bar_and_size(image):
    with VM(image, args=RTC) as v:
        left, top = open_form(v)
        up, down, middle = top + 8, top + 106, left + 428

        def shows(scroll, height):
            """Exactly the lines of that part? Their letters are 7 high."""
            v.settle()
            picture = v.picture()
            return [n for n in range(40) if
                    SMALL.find(picture, f"Line {n}.")] == \
                [n for n in range(40) if
                 scroll <= 26 + 12 * n <= scroll + height - 7]

        assert shows(0, 130)
        # The arrows, the track, and the thumb to its end and back.
        v.click(middle, down)
        v.click(middle, down)
        assert shows(24, 130)
        v.click(middle, up)
        assert shows(12, 130)
        v.click(middle, down - 20)
        assert shows(12 + 118, 130)
        v.click(middle, up + 12)
        assert shows(12, 130)
        v.drag(middle, up + 20, middle, 330)
        assert shows(504 - 130, 130)
        v.drag(middle, down - 20, middle, 30)
        assert shows(0, 130)

        # Its size: the new one, and then the smallest.
        v.drag(left + 428, top + 122, left + 328, top + 222)
        assert shows(0, 230)
        v.drag(left + 328, top + 222, left + 328, 25)
        assert shows(0, 64)
        assert not is_grey(v.picture(), left, top + 50, 100, 10)
        assert is_grey(v.picture(), left, top + 70, 100, 100)

        # Far out at the left it can't be made so narrow that it is lost.
        y = place(v, "Form")[1]
        v.drag(left + 320, y, left + 90, y)
        v.drag(left + 328 - 230, top + 56, 0, top + 56)
        v.drag(20, y, 220, y)
        assert place(v, "Form")


def test_dialogs(image):
    with VM(image, args=RTC) as v:
        left, top = open_form(v)

        # Enter is the first button and Esc the last. A button only counts if
        # it is let go there, and a click outside doesn't count at all.
        for answer, key in ((0, "ret"), (2, "esc")):
            v.press("ctrl-n", key)
            v.settle()
            assert see(v, f"answer {answer}", SMALL)
        v.press("ctrl-n")
        x, y = place(v, "No")
        v.drag(x, y, x, y + 40)
        v.click(20, 330)
        assert place(v, "No") == (x, y)
        v.click(x, y)
        v.settle()
        assert see(v, "answer 1", SMALL) and not see(v, "No")

        # A text that is too long leaves room for the buttons.
        v.press("ctrl-i")
        assert place(v, "Many") and place(v, "Bad")
        v.click(*place(v, "Good"))
        v.settle()
        assert not see(v, "Good")

        # A line to type in, with a long one in it.
        choose(v, "File", "Save As…")
        assert SYSTEM.find(inverted(v.picture()), "in the dialog")
        v.press("n", "e", "w")
        v.settle()
        assert see(v, "new")
        v.press("ret")
        v.settle()
        assert see(v, "answer 0: new", SMALL)

        # A title of any length has an ellipsis in the middle if it has to.
        v.press("ctrl-s")
        v.settle()
        assert see(v, "iii…iii") and see(v, "iii the end")

        # Bold characters in a terminal stay in their cells.
        row = v.picture()[top + 10][left + 149:left + 210]
        assert row == "." + "######......" * 5


def test_own_menu_and_find(image):
    with VM(image, args=RTC) as v:
        # A window's own menu has the place of View, also below a dialog, and
        # the titles behind it move.
        open_form(v)
        assert see(v, "Own") and not see(v, "View")
        system = see(v, "System")
        open_menu(v, "Own")
        for name in "First", "Second", "✓":
            assert see(v, name), name
        assert see(v, "A name that") and see(v, "in a menu") and see(v, "^B")
        assert not see(v, "Grey")       # it can't be chosen
        v.click(*place(v, "Second"))
        v.settle()
        assert see(v, "own 1", SMALL)
        v.press("ctrl-b")
        v.settle()
        assert see(v, "own 0", SMALL)
        v.press("ctrl-h")
        v.settle()
        assert see(v, "own 0", SMALL)
        v.press("ctrl-n")
        assert place(v, "Is this a question?") and see(v, "Own")
        v.press("esc")

        # Find asks, and Find Next takes the same word. What isn't there, or
        # only where it was already, is said.
        open_menu(v, "Edit")
        assert see(v, "Find…") and not see(v, "Find Next")
        v.click(*place(v, "Find…"))
        assert place(v, "Find what?")
        type_text(v, "Line 30.")
        v.press("ret")
        v.settle()
        assert see(v, "found 30", SMALL) and see(v, "Line 30.", SMALL)
        v.press("ctrl-k")
        v.settle()
        assert see(v, "“Line 30.” is only here.")
        v.press("ret", "ctrl-f")
        v.settle()
        type_text(v, "Line 77.")
        v.press("ret")
        v.settle()
        assert see(v, "“Line 77.” isn't here.")
        v.press("ret", "ctrl-f", "esc", "ctrl-w")
        v.settle()
        assert see(v, "View") and not see(v, "Own")
        assert see(v, "System") != system


def test_trash(image):
    def fill_it(v):
        v.mtools("mmd", "::/Trash")
        v.put("/Trash/old.txt", b"old")

    with VM(image, args=RTC, setup=fill_it) as v:
        start(v, FORM)
        x, y = see(v, "Trash", SMALL)
        full = [row[x:x + 25] for row in v.picture()[y - 32:y - 3]]
        choose(v, "System", "Empty Trash…")
        # The program for the test only tries it. The kernel's reason comes in
        # other words.
        assert see(v, "The trash can't be emptied.")
        assert see(v, "There is still something in it.")
        v.press("ret")

        # It notices what others do. The directory itself stays.
        v.cmd("rm /Trash/old.txt")
        v.wait_for(lambda: full != [row[x:x + 25] for row in
                                    v.picture()[y - 32:y - 3]])
        open_menu(v, "System")
        assert see(v, "Text Screen") and not see(v, "Empty Trash…")


# ---- the applications -------------------------------------------------------

def test_the_date_in_the_clock(image):
    """On some days that are easily wrong, and Copy takes it into a letter."""
    for day, name, date in (
            ("2026-12-29", "Tuesday", "29 December 2026"),
            ("2027-01-01", "Friday", "1 January 2027"),
            ("2028-02-29", "Tuesday", "29 February 2028"),
            ("2028-03-01", "Wednesday", "1 March 2028"),
            ("2100-03-01", "Monday", "1 March 2100"),
            ("2000-09-30", "Saturday", "30 September 2000")):
        with VM(image, args=["-rtc", f"base={day}T14:05:00,clock=vm"]) as v:
            start(v)
            choose(v, "OctoOS", "Clock")
            assert place(v, name, SMALL) and place(v, date, SMALL), day
            v.press("ctrl-c")
            choose(v, "OctoOS", "Notes")
            before = len(SMALL.find(v.picture(), date))
            v.press("ctrl-v")
            v.settle()
            assert len(SMALL.find(v.picture(), date)) == before + 1, day


def test_about(image):
    with VM(image, args=(*RTC, "-m", "4M")) as v:
        start(v)
        choose(v, "OctoOS", "About OctoOS…")
        assert see(v, "About OctoOS")
        for text in ("Version " + VERSION, "Memory", "Disk",
                     "A small operating system, written from scratch."):
            assert see(v, text, SMALL), text
        years, name = re.search(r"Copyright \(c\) (\S+) (.+)\n",
                                (ROOT / "LICENSE").read_text()).groups()
        assert see(v, f"MIT licence, © {years} {name}", SMALL)
        assert len(SMALL.find(v.picture(), "MB free")) == 2
        for key in "ret", "esc":
            v.press(key)
            v.settle()
            assert not see(v, "About OctoOS")
            choose(v, "OctoOS", "About OctoOS…")
            assert see(v, "About OctoOS")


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
                ("c 5 0 0 0 0 dot 0 1 minus 5 0 0 0 0 ret", "0.01"),
                ("c 1 minus dot 9 9 9 9 9 9 9 9 9 9 ret", "1e-10"),
                # What isn't shown counts as well.
                ("c 1 slash 3 ret asterisk 3 ret", "1"),
                ("c 5 slash 0 ret", "Error"),
                ("8 1 2 backspace slash 9 equal", "9"),
                ("shift-c", "0")):
            v.press(*keys.split())
            assert shows(text), keys

        # There is room for all of the longest number.
        v.press("c", *"9" * 12, *"asterisk ret".split() * 4)
        v.click(*buttons["±"])
        assert shows("-9.99999999984e+191")

        # Copy, and paste after something else, also as the second number.
        v.press("c", "9", "ctrl-c", "c", "4", "ctrl-v", "asterisk", "2", "ret")
        assert shows("18")
        v.press("c", "4", "shift-equal", "ctrl-v", "shift-equal", "1", "ret")
        assert shows("14")
        # An error is nothing to copy.
        v.press("c", "1", "slash", "0", "ret", "ctrl-c", "c", "ctrl-v")
        assert shows("9")

        # Paste takes a number as it could be typed, and nothing else.
        choose(v, "OctoOS", "Notes")
        for text, number in (("12,5 ", "12.5"), ("1.234,50", "7"),
                             ("7 lives", "7"), ("-.75\n", "-0.75")):
            v.click(400, 200)
            v.press("ctrl-a")
            type_text(v, text)
            v.press("ctrl-a", "ctrl-c")
            choose(v, "OctoOS", "Calculator")
            v.press("c", "7", "ctrl-v")
            assert shows(number), text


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
