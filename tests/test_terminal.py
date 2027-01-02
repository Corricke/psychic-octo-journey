"""The terminal's window: what it shows, and what is typed there. Its picture
is read cell by cell."""

import re

from desktop import (AWAY, SMALL, SYSTEM, TERMINAL, choose, drag, inverted,
                     open_menu, place, see, start, type_text)
from octo import LINE_END, PROMPT, VM
from test_desktop import FORM, RTC
from test_games import BLACK, Game
from test_program import bring

ROWS, COLS = 25, 80
EDGE = ["######"] + 8 * ["#....#"] + ["######"]


def bold(glyph):
    """As in draw_cells: twice as wide, but not where that fills a gap, and
    not in the last column."""
    return tuple("".join("#" if row[x] == "#" or (
        0 < x < 5 and row[x - 1] == "#" and row[x + 1] != "#") else "."
        for x in range(6)) for row in glyph)


def cells_that_look_so():
    """Rows of dots -> (character, is it bold?, is it white on black?)"""
    known = {}
    for change in bold, tuple:              # the last one counts
        for black in True, False:
            for name, dots in TERMINAL.glyphs:
                glyph = change(dots)
                known[tuple(inverted(glyph)) if black else glyph] = (
                    " " if name == "␣" else name, change is bold, black)
    known[("######",) * 10] = " ", False, True      # rather than a block
    return known


KNOWN = cells_that_look_so()


class Window:
    """The one of the terminal, on a desktop that has been started."""

    def __init__(self, v, is_open=False):
        self.v = v
        if not is_open:
            choose(v, "OctoOS", "Terminal")
        x, y = place(v, "Terminal")
        self.left, self.top = x - 239, y + 12

    def dots(self, cell):
        """Its place on the screen."""
        row, col = cell
        return self.left + 6 * col, self.top + 10 * row

    def cells(self):
        """What is there, as in KNOWN, and at the cursor's place None if that
        is an outline."""
        picture = self.v.picture()[self.top:self.top + 10 * ROWS]
        rows = []
        for y in range(0, 10 * ROWS, 10):
            strips = [row[self.left:self.left + 6 * COLS]
                      for row in picture[y:y + 10]]
            rows.append([KNOWN.get(tuple(s[x:x + 6] for s in strips))
                         for x in range(0, 6 * COLS, 6)])
        return rows

    def text(self):
        return ["".join(c[0] if c else "?" for c in row).rstrip()
                for row in self.cells()]

    def wait(self, condition, timeout=20):
        """Until condition(cells) is true."""
        try:
            self.v.wait_for(lambda: condition(self.cells()), timeout)
        except AssertionError as error:
            raise AssertionError("the window shows:\n" +
                                 "\n".join(self.text())) from error

    def shows(self, *lines, timeout=20):
        """Wait for these rows, one below the other."""
        n = len(lines)
        self.wait(lambda _: any(self.text()[i:i + n] == list(lines)
                                for i in range(ROWS + 1 - n)), timeout)

    def select(self, start, end):
        """The cells from start up to the one before end."""
        (x, y), (to_x, to_y) = self.dots(start), self.dots(end)
        self.v.drag(x + 1, y + 5, to_x + 1, to_y + 5)
        self.v.move_to(*AWAY)

    def selected(self):
        """Which cells are white on black. (Not while the cursor is there.)"""
        self.v.settle()
        return {(r, c) for r, row in enumerate(self.cells())
                for c, cell in enumerate(row) if cell and cell[2]}


def open_form(v):
    """The window that tests/user/form.c has for the disk."""
    v.click(3, 330)                         # the ground, and the disk on it
    v.press("up", "ret")
    v.settle()


def fill_clipboard(v):
    """With what is in /clipboard, which is gone then."""
    open_form(v)
    choose(v, "File", "Duplicate")
    v.press("ctrl-w")


# ---- what it shows ----------------------------------------------------------

COLORS = [(fore, back) for back in range(8) for fore in range(8)]


def test_text_and_colors(image):
    def setup(v):
        v.put("/colors", b"".join(b"\x1b[0;%d;%dmAz\x1b[1mAz\x1b[0m%s" % (
            30 + fore, 40 + back, b"\n" if fore == 7 else b"")
            for fore, back in COLORS))
        # All that the text screen has, but the control characters.
        v.put("/signs", "\n".join(
            bytes(range(i, i + 32)).decode("cp437")
            for i in range(128, 256, 32)).encode() + b"\n")

    with VM(image, args=RTC, setup=setup) as v:
        v.cmd("echo before")
        start(v)
        w = Window(v)
        # The window comes with what is on the text screen.
        w.shows("octo:/> echo before", "before", "octo:/> desktop", "octo:/>")

        v.cmd("clear")
        said = v.cmd("help").rstrip("\n").split("\n")
        w.shows(*said, "octo:/>")

        v.cmd("clear")
        v.cmd("cat colors")
        w.wait(lambda cells: cells[9][0][0] == "o")
        # Any ground but black is black, and black is white. Dark grey is not
        # bold, and nothing gets lost.
        cells = w.cells()
        for fore, back in COLORS:
            assert cells[1 + back][4 * fore:4 * fore + 4] == [
                (c, i > 1 and fore > 0, back > 0)
                for i, c in enumerate("AzAz")], (fore, back)

        v.cmd("cat signs")
        w.shows(*("".join(" " if name in "␣█" else name for name, _ in
                          TERMINAL.glyphs[i:i + 32]).rstrip()
                  for i in range(128, 256, 32)))

        # The report of a program that has left the screen in disorder.
        v.cmd("clear")
        v.send("test/crash.elf g\r")
        v.expect(PROMPT)
        w.wait(lambda _: "octo:/>" in w.text()[4:])
        report = [row for row in w.text() if row]
        assert re.match(r"page fault in 'test/crash.elf' \(pid \d+\) at "
                        r"0x4\w+ -- killed$", report[1]), report
        assert report[2] == "/unsaved not saved: program stopped"

        # What the editor shows in reverse, and nothing else, is black.
        v.send("edit new.txt\r")
        w.wait(lambda _: "New file" in w.text()[22])
        cells = w.cells()
        assert all(cell[2] for cell in cells[22][:79])
        assert not any(cell[2] for row in cells[:22] + cells[23:]
                       for cell in row[1:])
        v.press("ctrl-q")
        v.expect(PROMPT)

        # With other colours for all text that looks the same, as soon as the
        # old one has scrolled away.
        for colors in "15 1", "0 7":
            v.cmd("color " + colors)
            v.cmd("help")
            v.cmd("help")
            w.wait(lambda _: w.text()[-1 - len(said):] == [*said, "octo:/>"])
            cursor = ROWS - 1, 8
            assert {(r, c) for r, row in enumerate(w.cells())
                    for c, cell in enumerate(row)
                    if cell[1] or cell[2]} <= {cursor}
            v.send("edit new.txt\r")
            w.wait(lambda _: "New file" in w.text()[22])
            assert [[cell[2] for cell in row[1:79]] for row in w.cells()] == \
                [[row == 22] * 78 for row in range(ROWS)]
            v.press("ctrl-q")
            v.expect(PROMPT)


def test_cursor(image):
    with VM(image, args=RTC) as v:
        start(v, FORM)
        w = Window(v)
        v.cmd("clear")

        def blinks(row):
            for black in True, False, True:
                v.wait_for(lambda: w.cells()[row][8] == (" ", False, black))
        blinks(0)

        # Behind another window it is an outline, in both halves of a second.
        # There, the form's own caret shows which one it is.
        v.click(3, 330)
        v.press("up", "ret")
        v.settle()
        drag(v, *place(v, "Form"), 256, 200)
        x, y = w.dots((0, 8))
        for on in True, False, True:
            v.wait_for(lambda: bool(see(v, "caret", SMALL)) == on)
            assert [row[x:x + 6] for row in v.picture()[y:y + 10]] == EDGE

        # A game has none.
        v.press("ctrl-w")
        choose(v, "OctoOS", "Calculator")
        drag(v, *place(v, "Calculator"), 100, 110)
        v.send("snake -t -q\r")
        v.expect("Q: quit")
        w.wait(lambda _: "Q: quit" in w.text()[23])
        assert None not in [c for row in w.cells() for c in row[40:]]
        v.send("qq")
        v.expect(PROMPT)
        w.wait(lambda cells: cells[2][8] is None)
        v.press("esc", "ctrl-w")
        v.settle()
        x, y = place(v, "Terminal")
        v.click(x + 60, y)
        v.move_to(*AWAY)
        blinks(2)


def test_games(image):
    """All that a terminal on the serial port shows, in black and white."""
    def same(g, w):
        g.screen()
        rows = w.cells()
        return all(cell and cell[0] == c and cell[2] == (back != BLACK) and
                   (c == " " or cell[1] == (bright and fore != BLACK))
                   for row, cells in zip(g.t.cells, rows)
                   for (c, (fore, bright, back)), cell in zip(row, cells))

    with VM(image, args=RTC) as v:
        start(v)
        w = Window(v)
        for name, keys in (("snake", "up up left down down down right"),
                           ("blocks", "up left left down spc right down spc")):
            v.cmd("color 0 7")          # a game has its own, on black
            v.cmd("clear")
            g = Game(v, f"{name} -s 5 -t")
            w.wait(lambda _: same(g, w))
            # The keys come from the window's keyboard, Ctrl-C as well.
            for key in keys.split():
                before = g.screen()
                v.press(key)
                g.wait(lambda s: s != before)
                w.wait(lambda _: same(g, w))
            v.press("p")
            g.says("PAUSE")
            w.wait(lambda _: same(g, w))
            assert any("PAUSE" in row for row in w.text())
            v.press("p", "ctrl-c")
            v.expect(PROMPT)
            w.wait(lambda _: "octo:/>" in w.text()[1:])


# ---- what is typed there ----------------------------------------------------

def test_keys(image):
    with VM(image, args=RTC) as v:
        start(v)
        w = Window(v)
        v.cmd("clear")

        # Ctrl with a letter is for the programs, so the menus don't offer it.
        # They work with the mouse.
        open_menu(v, "File")
        assert see(v, "Close") and not see(v, "^W")
        v.press("esc")
        v.send("test/keys.elf\r")
        v.expect("keys:\r\n")
        v.press("ctrl-w", "ctrl-c", "ctrl-d", "esc", "tab", "up", "pgdn", "q")
        assert v.expect("\x1b").split() == \
            "17 3 4 1b 9 1b 5b 41 1b 5b 36 7e".split() + ["\x1b"]
        v.expect(PROMPT)
        assert place(v, "Terminal")

        # It is one line, whoever types in it: the serial port or the window.
        v.cmd("keys de")
        v.cmd("clear")
        type_text(v, "echo ")
        v.expect("echo ")
        v.send("Grse\x1b[D")
        w.wait(lambda _: "octo:/> echo Grse" in w.text())
        v.press("left", "semicolon", "minus", "delete", "ret")
        w.shows("octo:/> echo Größe", "Größe", "octo:/>")
        v.press("up", "end", "x", "home", "delete", "delete", "e", "c", "ret")
        w.shows("octo:/> echo Größex", "Größex", "octo:/>")
        v.cmd("keys us")

        # Ctrl-C ends a program, and Ctrl-\ also one that uses that itself.
        v.mark = len(v.out)
        v.send("greet\r")
        v.expect("name?")
        v.press("ctrl-c")
        v.expect(PROMPT)
        v.send("snake\r")
        v.expect("SNAKE")
        v.press("ctrl-backslash")
        v.expect(PROMPT)
        w.wait(lambda _: "octo:/> snake" in w.text())

        # What is typed in another window or a dialog isn't for the console.
        choose(v, "OctoOS", "Puzzle")
        v.press("x", "y")
        v.settle()
        assert v.cmd("echo alone") == "alone\n"
        assert v.out.count(b"xy") == 0

        # Without the window everything goes on, and is there afterwards.
        v.click(*w.dots((22, 2)))
        type_text(v, "greet\n")
        v.expect("name?")
        choose(v, "File", "Close")
        assert not see(v, "Terminal")
        v.press("z")
        v.send("me\r")
        v.expect("Hello, me!")
        v.expect(PROMPT)
        w = Window(v)
        w.wait(lambda _: "What is your name? me" in w.text())


TEXT = "one  two\n  Größe ½ │ x   \n\nthe end\n" + \
    "a/long_path" * 9 + " after\n"


def copied(v):
    choose(v, "Edit", "Copy")
    return pasted(v)


def pasted(v):
    """As a program gets it that reads lines."""
    v.send("head -n 99 > got\r")
    v.expect(LINE_END)
    choose(v, "Edit", "Paste")
    v.send("\x04\x04")
    v.expect(PROMPT)
    # The shell may add a newline to that. There is none in the file.
    got = v.cmd("cat got").encode("latin1").decode().rstrip("\n")
    assert f" {len(got.encode())} bytes" in v.cmd("wc got")
    return got


def test_selecting_and_copying(image):
    def setup(v):
        v.put("/text", TEXT.encode())

    with VM(image, args=RTC, setup=setup) as v:
        for _ in range(6):              # it gets a turn only now and then
            v.spin()
        start(v)
        w = Window(v)

        def show():
            v.cmd("clear")
            v.cmd("cat text")
            w.wait(lambda _: w.text()[7:8] == ["octo:/>"])

        # Whole lines from one place to the other. It doesn't matter which
        # comes first. The next click takes it away.
        show()
        w.select((2, 7), (1, 5))
        assert w.selected() - {(7, 8)} == {(1, c) for c in range(5, 80)} | {
            (2, c) for c in range(7)}
        v.click(*w.dots((3, 40)))
        v.move_to(*AWAY)
        assert w.selected() <= {(7, 8)}
        open_menu(v, "Edit")
        assert see(v, "Select All") and not see(v, "Copy")
        v.press("esc")

        # Beyond the edges it is the last cell of a row.
        for start_, end, want in (
                ((1, 5), (4, 3), "two\n  Größe ½ │ x\n\nthe"),
                ((2, 2), (3, 30), "Größe ½ │ x"),
                ((4, 0), (6, 23), "the end\n" + "a/long_path" * 9 + " aft"),
                ((4, 4), (3, 80), "the")):
            w.select(start_, end)
            got = copied(v)
            assert got == want, (got, want)
            show()

        # A word, which can be a path, with a double click, and the end of it
        # with Shift.
        x, y = w.dots((2, 4))
        v.click(x + 3, y + 5, 2)
        v.move_to(*AWAY)
        assert w.selected() - {(7, 8)} == {(2, c) for c in range(2, 7)}
        v.key("shift", 1)
        x, y = w.dots((4, 3))
        v.click(x, y + 5)
        v.key("shift", 0)
        v.move_to(*AWAY)
        assert copied(v) == "Größe ½ │ x\n\nthe"
        show()
        choose(v, "Edit", "Select All")
        assert w.selected() | {(7, 8)} == {(r, c) for r in range(ROWS)
                                           for c in range(COLS)}

        # It is gone when other text takes its place, but not before.
        w.select((1, 7), (3, 2))
        v.cmd("echo more")
        assert w.selected() - {(9, 8)} == {(1, c) for c in range(7, 80)} | {
            (2, c) for c in range(80)} | {(3, 0), (3, 1)}
        v.cmd("clear")
        assert w.selected() <= {(0, 8)}


def test_copying_lines_in_several_rows(image):
    """What goes on in the next row is one line, also with a space at the edge.
    A row that is only full is not."""
    lines = "e" * 79 + " f\n" + "g" * 80 + "\nh"
    command = "echo " + "a" * 66 + " >> long.txt"

    def setup(v):
        v.put("/lines", lines.encode() + b"\n")
        v.put("/short", b"one\ntwo\nthree\n")

    with VM(image, args=RTC, setup=setup) as v:
        start(v)
        w = Window(v)
        v.cmd("clear")
        v.cmd("cat lines")
        w.wait(lambda _: w.text()[4:6] == ["h", "octo:/>"])
        # The editor has a screen of its own, with other rows.
        v.send("edit short\r")
        w.wait(lambda _: "short" in w.text()[22])
        w.select((0, 0), (2, 5))
        choose(v, "Edit", "Copy")
        v.press("ctrl-q")
        w.wait(lambda _: w.text()[4:7:2] == ["h", "octo:/>"])
        assert pasted(v) == "one\ntwo\nthree"
        w.select((1, 0), (4, 1))
        assert copied(v) == lines

        v.cmd("clear")
        v.cmd(command)
        w.wait(lambda _: w.text()[2:3] == ["octo:/>"])
        w.select((0, 8), (1, 80))
        assert copied(v) == command


def test_pasting(image):
    lines = "".join(f"\tline {n:2}: {'Grüße ' * 9}.\n" for n in range(21))

    def setup(v):
        v.put("/lines", lines.encode())
        v.put("/wait", b"sleep 2\nwc\n")

    with VM(image, args=RTC, setup=setup) as v:
        start(v)
        w = Window(v)

        # Who asks for marks gets them, before and after it.
        v.cmd("clear")
        v.cmd("cat lines")
        w.wait(lambda _: w.text()[22] == "octo:/>")
        w.select((21, 8), (21, 12))
        choose(v, "Edit", "Copy")
        v.send("test/keys.elf\r")
        v.expect("keys:\r\n")
        choose(v, "Edit", "Paste")
        v.press("q")
        v.expect("1b 5b 32 30 30 7e 6c 69 6e 65 1b 5b 32 30 31 7e \x1b")
        v.expect(PROMPT)

        # So it is one step to undo for the editor.
        v.cmd("clear")
        v.cmd("cat lines")
        w.wait(lambda _: w.text()[22] == "octo:/>")
        w.select((1, 0), (22, 0))
        choose(v, "Edit", "Copy")
        v.send("edit new.txt\r")
        w.wait(lambda _: "New file" in w.text()[22])
        choose(v, "Edit", "Paste")
        plain = lines.replace("\t", " " * 8)
        w.shows(*plain.split("\n"))
        v.press("ctrl-z")
        w.wait(lambda _: not any(w.text()[:22]))
        v.press("ctrl-y", "ctrl-s")
        w.wait(lambda _: "Saved" in w.text()[22])
        v.press("ctrl-q")
        v.expect(PROMPT)

        # A program that reads lines gets it without. What there is no room
        # for in 4 KB comes later, and Ctrl-D after that.
        v.send("do wait\r")
        for _ in range(4):
            choose(v, "Edit", "Paste")
        v.press("ctrl-d", "ctrl-d")         # the first one ends the line
        text = plain.rstrip("\n") * 4
        n = len(text.encode())
        assert n > 5000
        v.expect(f"{text.count(chr(10))} lines, {len(text.split())} words, "
                 f"{n} bytes\r\n")
        v.expect(PROMPT)

        # Ctrl-C ends it, and nothing of it gets to the shell.
        v.send("sleep 1000\r")
        v.expect(LINE_END)
        for _ in range(4):
            choose(v, "Edit", "Paste")
        v.press("ctrl-c")
        v.expect(PROMPT)
        assert v.cmd("echo ok") == "ok\n"
        assert "unknown" not in v.tail(300)
        # So does closing the window.
        v.send("sleep 1000\r")
        v.expect(LINE_END)
        for _ in range(4):
            choose(v, "Edit", "Paste")
        choose(v, "File", "Close")
        v.send("\x03")
        v.expect(PROMPT)
        w = Window(v)
        v.cmd("clear")
        assert v.cmd("echo ok") == "ok\n"
        w.shows("octo:/> echo ok", "ok", "octo:/>")
        assert v.cmd("echo still") == "still\n"
        v.poweroff()
        assert v.disk_file("/new.txt") == plain.rstrip("\n").encode()


def test_ending_a_paste(image):
    """Nobody gets what hasn't been read by then."""
    def setup(v):
        v.put("/accents", ("a" + "é" * 78 + "\n").encode() * 200)
        v.put("/signs", b"a\tb\x1b[201~c\7\r\nd")
        v.put("/commands", b"echo a command\n" * 4000)

    with VM(image, args=RTC, setup=setup) as v:
        start(v, FORM)

        def clip(name):
            v.cmd(f"cp {name} clipboard")
            fill_clipboard(v)

        def typed():
            return bytes(int(n, 16) for n in v.expect("\x1b").split()[:-1])

        # Control characters aren't text, and could end it.
        clip("signs")
        Window(v)
        v.send("test/keys.elf\r")
        v.expect("keys:\r\n")
        choose(v, "Edit", "Paste")
        v.press("q")
        assert typed() == b"\x1b[200~a\tb[201~c\nd\x1b[201~"
        v.expect(PROMPT)

        # Ctrl-C, and closing the window. The program doesn't read before the
        # file has gone to the clipboard once more.
        clip("accents")
        for how in "Ctrl-C", "Close", "Kill":
            v.cmd("cp accents clipboard")
            v.send("test/keys.elf /clipboard\r")
            v.expect("keys:\r\n")
            choose(v, "Edit", "Paste")
            if how == "Ctrl-C":
                v.press("ctrl-c")
            else:
                choose(v, "File", "Close")
            if how == "Kill":
                v.send("\x1c")
            else:
                fill_clipboard(v)
                v.send("q")
                assert typed() == (b"\3" if how == "Ctrl-C" else b"") + \
                    b"\x1b[201~"
            v.expect(PROMPT)
            if how == "Close":
                Window(v)

        # Nothing is left for later.
        clip("commands")
        w = Window(v)
        w.shows("^C", "octo:/> cp commands clipboard", "60000 bytes copied",
                "octo:/>")

        # The shell stops, too, and nothing is left of half a command.
        for how in "Ctrl-C", "Close":
            open_menu(v, "Edit")
            v.click(*place(v, "Paste"))         # and don't wait until it's done
            v.expect("\r\na command\r\n")
            if how == "Close":
                v.click(w.left + 9, w.top - 14)
                v.wait_for(lambda: not see(v, "Terminal"))
                w = Window(v)
            else:
                v.press("ctrl-c")
                v.expect("^C")
            v.settle()
            assert v.cmd("echo end") == "end\n"
            w.shows("octo:/> echo end", "end", "octo:/>")


# ---- a command from another window ------------------------------------------

def test_commands_from_other_windows(image):
    """run_in_terminal, by the desktop for tests."""
    def setup(v):
        v.put("/busy", b"cat lorem.txt > got\n" * 9999)

    with VM(image, args=RTC, setup=setup) as v:
        start(v, FORM)

        def run(command):
            open_form(v)
            v.press("ctrl-o")
            type_text(v, command)
            v.settle()
            v.click(*place(v, "Program"))
            v.move_to(*AWAY)
            v.settle()

        # It opens the window, or brings it to the front.
        for n in "12":
            run("echo number" + n)
            v.expect(f"\r\nnumber{n}\r\n")
            v.expect(PROMPT)
        w = Window(v, is_open=True)
        w.shows("octo:/> echo number2", "number2", "octo:/>")
        # It is always in the same place, where it covers as little as it can.
        choose(v, "File", "Close")
        run("echo number3")
        v.expect("\r\nnumber3\r\n")
        v.expect(PROMPT)
        w.shows("octo:/> echo number3", "number3", "octo:/>")

        # What runs has the name that one would type, also with a path.
        for command in "more /lorem.txt", "/bin/more.elf /lorem.txt":
            run(command)
            w.wait(lambda _: any("-- more --" in row for row in w.text()))
            run("echo no")
            assert see(v, "more is still running in the Terminal.")
            assert see(v, "Ctrl-C ends")
            v.press("q", "ret", "q")    # the first one is for the dialog
            v.expect(PROMPT)
        # The shell does some commands itself.
        v.send("do busy\r")
        v.expect(LINE_END)
        run("echo no")
        assert see(v, "A command is still running in the")
        v.press("ret", "ctrl-c")
        v.expect(PROMPT)

        # A line that has been begun stays what it is.
        type_text(v, "echo half")
        run("echo no")
        assert see(v, "Something has been typed in")
        v.press("ret", "ret")
        v.expect("\r\nhalf\r\n")
        v.expect(PROMPT)
        assert b"no\r\n" not in v.out


NOT_YET = ("Something in the windows isn't saved, or a program runs there. "
           "Save it first, or\ntype '{}' once more to lose it.\n")


def test_switching_off_with_a_text_that_is_not_saved(image):
    """The shell asks as well, and only for this. Typed once more, and nothing
    else before that, it does it."""
    with VM(image, args=RTC) as v:
        start(v)
        choose(v, "OctoOS", "Notes")    # one without a word in it is no text
        v.press("ctrl-w")
        v.settle()
        choose(v, "OctoOS", "Notes")
        type_text(v, "two hours of work")
        w = Window(v)
        type_text(v, "shutdown\n")
        w.shows(*NOT_YET.format("shutdown").splitlines())
        assert v.cmd("echo x") == "x\n"
        assert v.cmd("reboot") == NOT_YET.format("reboot")
        assert v.cmd("") == ""
        assert v.cmd("date 1 | wc") != "" and v.cmd("nonsense") != ""
        for other in "write a.txt b", "echo 'no second quote", "cd /":
            assert v.cmd("shutdown") == NOT_YET.format("shutdown"), other
            v.cmd(other)
        assert v.cmd("shutdown") == NOT_YET.format("shutdown")
        # It is the same whether the text is new or only changed.
        bring(v, "• Untitled")
        v.press("ctrl-s")
        type_text(v, "letter\n")
        v.settle()
        assert not see(v, "• letter.txt")
        v.press("ctrl-end", "x")
        assert place(v, "• letter.txt")
        assert v.cmd("shutdown") == NOT_YET.format("shutdown")
        v.send("shutdown\r")
        v.proc.wait(20)
        assert v.disk_file("/letter.txt") == b"two hours of work"

        # When all is saved it does it at once.
        v.start()
        start(v)
        choose(v, "OctoOS", "Notes")
        type_text(v, "more")
        v.press("ctrl-s")
        type_text(v, "more\n")
        choose(v, "OctoOS", "Notes")
        v.press("x", "backspace")       # nobody would miss this one
        v.settle()
        v.poweroff()
        assert v.disk_file("/more.txt") == b"more"

        # And if there are no windows any more, all in them is lost already.
        v.start()
        start(v)
        choose(v, "OctoOS", "Notes")
        v.press("x")
        v.settle()
        pid = re.search(r"(\d+) .*desktop", v.cmd("ps"))[1]
        v.cmd("kill " + pid)
        v.wait_for(v.is_text)
        v.poweroff()


def test_restarting_while_a_program_runs(image):
    with VM(image, args=RTC) as v:
        start(v)
        choose(v, "OctoOS", "Terminal")
        v.send("edit hello.txt\r")
        v.expect("Quit")
        # Whether its window is open or not, and Enter isn't the loss.
        for closed in False, True:
            if closed:
                choose(v, "File", "Close")
            choose(v, "System", "Restart")
            assert see(v, "edit is still running in the")
            v.press("ret")
            v.settle()
            assert not see(v, "edit is still running in the")
        choose(v, "System", "Shut Down")
        v.move_to(*place(v, "Shut Down"))
        v.button(1)
        v.mon.sendall(b"mouse_button 0\n")     # nobody may answer any more
        v.proc.wait(10)


def test_much_output(image):
    """The rest can be used while a program prints without end."""
    def setup(v):
        v.put("/lines", b"0123456789 " * 7000)
        v.put("/much", b"cat lines\n" * 1000)

    with VM(image, args=RTC, setup=setup) as v:
        start(v)
        w = Window(v)
        choose(v, "OctoOS", "Calculator")
        drag(v, *place(v, "Calculator"), 400, 100)
        v.send("do much\r")
        w.wait(lambda _: w.text()[3].startswith("0123456789"))
        for key in "1234567":
            v.press(key)
        v.wait_for(lambda: SYSTEM.find(v.picture(), "1234567"))
        v.click(30, 300)
        v.move_to(*AWAY)
        v.press("ctrl-c")
        v.expect("^C")
        v.expect(PROMPT)
        w.wait(lambda _: "octo:/>" in w.text())
