"""The full-screen editor, on the VGA screen and on a serial terminal."""

import codecs
import os
import random
import re
import shutil
import subprocess
import tempfile
import time
import unicodedata
from contextlib import contextmanager

from octo import FAT_OFFSET, LITTLE, VM, utf8
from test_shell import FONT
from test_storage import is_in_root

UP, DOWN, RIGHT, LEFT = "\x1b[A", "\x1b[B", "\x1b[C", "\x1b[D"
HOME, END, DELETE = "\x1b[H", "\x1b[F", "\x1b[3~"
PGUP, PGDN, ESC, BACKSPACE = "\x1b[5~", "\x1b[6~", "\x1b", "\x7f"
SAVE, SAVE_AS, QUIT, FIND, NEXT, CUT, PASTE, REDRAW = \
    "\x13", "\x0f", "\x11", "\x06", "\x07", "\x0b", "\x15", "\x0c"
UNDO, REDO, NOTHING = "\x1a", "\x19", "\x02"     # Ctrl-B has no use
STATUS, HELP = 22, 23


class Terminal:
    """An 80x24 terminal that knows only what the editor may use, and
    fails when something is written in the last column. The VGA screen has
    one row more, which stays empty."""

    def __init__(self):
        self.clear()
        self.row = self.col = 0

    def clear(self):
        self.cells = [[" "] * 80 for _ in range(24)]

    def feed(self, data):
        text = codecs.getincrementaldecoder("utf-8")().decode(data)
        for m in re.finditer(r"\x1b\[([\d;?]*)([@-~])|([^\0-\x1f\x7f-\x9f])|(.)",
                             text, re.S):
            params, final, char, other = m.groups()
            if char:
                assert self.col < 79, f"wrote {char!r} in the last column"
                assert unicodedata.category(char)[0] not in "MC" and \
                    unicodedata.east_asian_width(char) not in "WF", hex(ord(char))
                self.cells[self.row][self.col] = char
                self.col += 1
            elif other == "\r":     # only in messages of the kernel
                self.col = 0
            elif other:
                assert other == "\n" and self.row < 23, repr(other)
                self.row += 1
            elif final == "H":
                row, col = params.split(";") if params else (1, 1)
                self.row, self.col = int(row) - 1, int(col) - 1
                assert self.row < 24 and self.col < 80
            elif final == "J":
                assert params == "2"
                self.clear()
            elif final == "K":
                assert params == ""
                self.cells[self.row][self.col:] = [" "] * (80 - self.col)
            else:
                assert final == "m" and params in ("0", "7"), (params, final)

    def screen(self):
        return ["".join(row).rstrip() for row in self.cells]


class Editor:
    """An editor running in a VM, already on the screen."""

    def __init__(self, vm, name):
        self.v = vm
        self.start = len(vm.out)
        vm.send(f"edit {name}\r")
        self.wait(lambda s: "^S Save" in s[HELP])

    def wait(self, condition, timeout=10):
        """Wait for the screen to satisfy a condition, and to stand still;
        returns it."""
        deadline = time.time() + timeout
        last = None
        while True:
            screen = self.v.screen()
            if condition(screen) and screen == last:
                return screen
            last = screen
            if time.time() > deadline or not self.v.alive():
                raise AssertionError("the screen is:\n" + "\n".join(screen))
            time.sleep(0.01)

    def type(self, *keys):
        """Send keys, in portions that fit in the console's buffer."""
        data = ""
        for key in keys:
            if len(data) + len(key) > 200:
                self.v.send(data)
                self.redraw()       # has read everything when it does so
                data = ""
            data += key
        self.v.send(data)

    def pause(self):
        """What is typed after this belongs to another step than a paste."""
        time.sleep(0.3)

    def redraw(self):
        before = len(self.v.out)
        self.v.send(REDRAW)
        self.v.wait_for(lambda: b"\x1b[2J" in self.v.out[before:])

    def at(self, line, col):
        """Wait until the status line shows this position."""
        return self.wait(lambda s: s[STATUS].endswith(
            f" Line {line}  Col {col}"))

    def says(self, text, timeout=10):
        return self.wait(lambda s: text in s[STATUS], timeout)

    def save(self):
        self.type(SAVE)
        screen = self.says("Saved ")
        assert "[modified]" not in screen[STATUS], screen[STATUS]

    def quit(self, *answer):
        self.v.mark = len(self.v.out)
        self.type(QUIT, *answer)
        self.v.expect("octo:/> ")

    def serial(self):
        """What a serial terminal shows by now."""
        out = bytes(self.v.out[self.start:])
        out = out[out.index(b"\x1b[0m\x1b[2J\x1b[H"):]
        t = Terminal()
        t.feed(re.sub(rb"\x1b(\[[\d;]*)?$", b"", out))   # half a sequence
        return t.screen()

    def same_on_serial(self):
        return self.wait(lambda s: s == [*map(on_vga, self.serial()), ""])


def on_vga(text):
    """The font of the screen doesn't have every letter, but some have
    others that look like them."""
    alike = {"\u00c2": "A", "\u00d0": "D", "\u00d9": "U"}
    return "".join(c if c in FONT else alike.get(c, "?") for c in text)


@contextmanager
def disk_with(image, files):
    """An image with more files in it: {name: content}."""
    with tempfile.TemporaryDirectory(prefix="octo-") as d:
        copy = os.path.join(d, "disk.img")
        shutil.copyfile(image, copy)
        for name, content in files.items():
            subprocess.run(["mcopy", "-i", f"{copy}@@{FAT_OFFSET}", "-",
                            "::" + name], input=content, check=True)
        yield copy


def test_new_file(image):
    with VM(image) as v:
        v.cmd("echo before")
        e = Editor(v, "new.txt")
        s = e.says("New file")
        assert s[:STATUS] == [""] * STATUS, s
        assert "new.txt" in s[STATUS] and "[modified]" not in s[STATUS]
        e.type("Hello", "\r", "\tworld")
        s = e.at(2, 14)
        assert s[:3] == ["Hello", "        world", ""]
        assert "[modified]" in s[STATUS]
        e.same_on_serial()
        e.save()
        e.quit()
        s = [row for row in v.screen() if row]      # what was there before
        assert s[-4:] == ["octo:/> echo before", "before",
                          "octo:/> edit new.txt", "octo:/>"], s
        assert v.cmd("cat new.txt") == "Hello\n\tworld"
        v.poweroff()
        assert v.disk_file("/NEW.TXT") == b"Hello\n\tworld"
        assert v.fsck()[0]


def test_quitting_asks_about_changes(image):
    with VM(image) as v:
        e = Editor(v, "gone.txt")
        e.quit()                            # nothing to save, no question
        assert "no such file" in v.cmd("cat gone.txt")
        e = Editor(v, "gone.txt")
        e.save()                            # unless it is asked for
        e.quit()
        assert v.cmd("cat gone.txt") == ""

        e = Editor(v, "note.txt")
        e.type("one")
        for cancel in (ESC, "\x03"):
            e.type(QUIT)
            e.says("Save the changes")
            e.type(cancel)
            s = e.wait(lambda s: "[modified]" in s[STATUS])
            assert s[0] == "one"
        e.type("x", BACKSPACE, " two")      # Esc did not swallow anything
        e.at(1, 8)
        e.quit("y")
        assert v.cmd("cat note.txt") == "one two"

        e = Editor(v, "note.txt")
        e.type("junk")
        e.quit("n")
        assert v.cmd("cat note.txt") == "one two"


def test_ps2_keyboard(image):
    with VM(image) as v:
        v.keys(*"edit", "spc", *"kb", "ret")
        e = Editor.__new__(Editor)
        e.v = v
        e.says("New file")
        v.keys("a", "c", "left", "b", "end", "ret", "tab", "shift-d", "home",
               "delete", "up", "backspace")
        s = e.at(1, 1)
        assert s[:2] == ["abc", "D"], s
        v.keys("down", "end", "backspace", "e", "pgup", "ctrl-s")
        e.says("Saved 5 bytes")
        v.keys("ctrl-z")
        assert e.says("[modified]")[:2] == ["abc", ""]
        v.keys("ctrl-y")
        s = e.wait(lambda s: "[modified]" not in s[STATUS])
        assert s[:2] == ["abc", "e"]
        v.keys("ctrl-c")
        e.says("^Q quits")
        v.keys("ctrl-q")
        v.expect("octo:/> ")
        assert v.cmd("cat kb") == "abc\ne"


def test_keys_cut_in_pieces(image):
    """A read may end in the middle of an escape sequence."""
    def slowly(keys):
        for byte in keys:
            v.send(byte)
            time.sleep(0.01)

    with VM(image) as v:
        e = Editor(v, "lorem.txt")
        e.type(DOWN * 9, END)
        e.at(10, 54)
        slowly(UP + DOWN + CUT + DELETE + PGDN)
        e.at(31, 1)
        e.type(PGUP)
        assert e.at(10, 1)[9].startswith("ine 11 ")
        # But the Esc key and then a bracket are two keys.
        v.send(ESC)
        time.sleep(0.2)
        e.type("[Hl")
        assert e.at(10, 4)[9].startswith("[Hline 11 ")
        # A question is not cancelled by the first byte of another key, and
        # the rest of that key does nothing to the text.
        e.type(FIND, "line")
        e.says("Find: line")
        slowly(LEFT + DELETE + "\x1b[15~" + " 20\r")
        assert e.at(19, 1)[18].startswith("line 20 ")
        e.type(QUIT)
        e.says("Save the changes")
        slowly(DELETE + "x" + ESC)
        e.at(19, 1)
        slowly("x" + UP)                        # Esc did not swallow these
        assert e.at(18, 2)[18].startswith("xline 20 ")
        e.quit("n")


def test_unknown_keys_type_nothing(image):
    with VM(image) as v:
        e = Editor(v, "new.txt")
        # F1 and F5 of a terminal, Ctrl-Right, Ctrl-Delete, Ctrl-B, NUL
        e.type("a\x1bOP\x1b[15~\x1b[1;5C\x1b[3;5~\x02\x00b")
        assert e.at(1, 3)[0] == "ab"
        e.type("\x1bOH", "c")                   # some send Home like this
        assert e.at(1, 2)[0] == "cab"


def test_moving_and_scrolling(image):
    def line(n):
        return f"line {n} of a file big enough to span several clusters"

    with VM(image) as v:
        e = Editor(v, "lorem.txt")
        s = e.at(1, 1)
        assert s[:STATUS] == [line(n) for n in range(1, 23)]
        e.type(PGDN)
        assert e.at(22, 1)[0] == line(22)
        e.type(DOWN, END)
        assert e.at(23, 54)[1] == line(23)
        e.type(PGUP, PGUP)
        assert e.at(1, 53)[0] == line(1)
        e.type(DOWN * 22)
        assert e.at(23, 54)[0] == line(2)   # still in column 54
        e.type(PGDN * 40)
        s = e.at(701, 1)                    # after the last newline
        assert s[20:22] == [line(700), ""], s
        e.type(LEFT)
        e.at(700, 55)
        e.type(RIGHT, UP * 30)
        s = e.at(671, 1)
        assert s[0] == line(671)
        e.same_on_serial()


def test_long_lines_and_tabs(image):
    long = "".join(chr(65 + i % 26) for i in range(200))
    text = f"{'x' * 79}\n{long}\na\tb\tc\n\t\tx\n"
    with disk_with(image, {"wide.txt": text.encode()}) as img, VM(img) as v:
        e = Editor(v, "wide.txt")
        s = e.at(1, 1)
        assert s[0] == "x" * 79                 # it just fits
        assert s[1] == long[:78] + ">"
        assert s[2:4] == ["a       b       c", " " * 16 + "x"]
        e.type(DOWN, END)
        s = e.at(2, 201)
        assert s[1].startswith("<") and s[1].endswith(long[-1])
        assert s[1][1:] in long and ">" not in s[1]
        e.same_on_serial()
        # Vertical moves keep the column, tabs count for what they show.
        e.type(HOME, RIGHT * 10, DOWN)
        s = e.at(3, 10)
        assert s[1] == long[:78] + ">"
        e.type(DOWN)
        e.at(4, 9)
        e.type(UP * 2, "!")
        assert e.at(2, 12)[1] == (long[:10] + "!" + long[10:77] + ">")
        e.type(DOWN, HOME, RIGHT, DELETE)       # the first tab
        assert e.at(3, 2)[2] == "ab      c"
        e.save()
        e.quit()
        assert v.cmd("cat wide.txt") == text\
            .replace(long, long[:10] + "!" + long[10:]).replace("a\tb", "ab")


def test_splitting_and_joining_lines(image):
    with disk_with(image, {"j.txt": b"one two\nthree\n\nfour"}) as img, \
            VM(img) as v:
        e = Editor(v, "j.txt")
        e.type(RIGHT * 3, "\r", DELETE)         # one / two
        s = e.at(2, 1)
        assert s[:4] == ["one", "two", "three", ""]
        e.type(DOWN, BACKSPACE)                 # twothree
        assert e.at(2, 4)[:4] == ["one", "twothree", "", "four"]
        e.type(END, DELETE, DELETE)             # twothreefour
        s = e.at(2, 9)
        assert s[:3] == ["one", "twothreefour", ""], s
        e.type(PGUP, HOME, BACKSPACE, LEFT, "0")    # nothing before it
        e.type(PGDN, END, RIGHT, DELETE, "9")       # or after the end
        s = e.at(2, 14)
        e.save()
        e.quit()
        assert v.cmd("cat j.txt") == "0one\ntwothreefour9"


def test_unusual_bytes_survive(image):
    every = bytes(range(256))
    files = {
        "crlf.txt": b"one\r\ntwo\r\n\r\nfour\r\n",
        "mixed.txt": b"a\nb\r\n\rc\r\r\n" + every + b"\r",
        "utf8.txt": "gr\u00fc\u00dfe \u2603\nend".encode(),
        "empty.txt": b"",
    }
    with disk_with(image, files) as img, VM(img) as v:
        e = Editor(v, "crlf.txt")
        s = e.at(1, 1)
        assert s[:5] == ["one", "two", "", "four", ""]  # no trace of the CRs
        e.type(END, "!", RIGHT, RIGHT, "\r", LEFT, LEFT)
        e.at(2, 1)
        e.type(DOWN, DOWN, DOWN, BACKSPACE, DELETE, DELETE)
        assert e.at(4, 1)[:5] == ["one!", "t", "wo", "ur", ""]
        e.save()
        e.quit()

        e = Editor(v, "mixed.txt")
        assert e.at(1, 1)[2] == "?c?"
        e.type("X")
        e.at(1, 2)
        e.same_on_serial()
        e.save()
        e.quit()

        e = Editor(v, "utf8.txt")
        e.type(DOWN, END, "\xe9")               # from a terminal without UTF-8:
        e.type(LEFT)                            # what comes next shows that
        assert e.at(2, 4)[:2] == ["gr\u00fc\u00dfe ?", "end?"]
        e.same_on_serial()
        assert e.serial()[0] == "gr\u00fc\u00dfe \u2603"
        e.save()
        e.quit()

        e = Editor(v, "empty.txt")
        assert e.at(1, 1)[0] == ""
        e.type(BACKSPACE, DELETE, CUT, PASTE, UP, DOWN, PGDN, PGUP, END, LEFT)
        e.type(RIGHT)
        assert "[modified]" not in e.at(1, 1)[STATUS]
        e.save()
        e.quit()

        v.poweroff()
        assert v.disk_file("/CRLF.TXT") == b"one!\r\nt\r\nwo\r\nur\r\n"
        assert v.disk_file("/MIXED.TXT") == b"X" + files["mixed.txt"]
        assert v.disk_file("/UTF8.TXT") == files["utf8.txt"] + b"\xe9"
        assert v.disk_file("/EMPTY.TXT") == b""
        assert v.fsck()[0]


def test_letters_of_several_bytes(image):
    long = "".join(chr(0x410 + i % 32) for i in range(200))
    text = (f"Gr\u00fc\u00dfe, \u03ba\u03cc\u03c3\u03bc\u03b5\n{long}\n\u00e4\t\u20ac\u20ac\t|\n"
            "\u65e5\u672c \U0001f419 e\u0301 \u05d0.\n")
    with disk_with(image, {"u.txt": text.encode()}) as img, VM(img) as v:
        e = Editor(v, "u.txt")
        e.at(1, 1)
        e.same_on_serial()
        s = e.serial()
        assert s[:4] == ["Gr\u00fc\u00dfe, \u03ba\u03cc\u03c3\u03bc\u03b5", long[:78] + ">",
                         "\u00e4       \u20ac\u20ac      |", "?? ? e? ?."], s
        # The cursor moves by characters, and they are erased as a whole.
        e.type(RIGHT * 4, BACKSPACE, DELETE, utf8("\u1ebf\u20ac"))
        assert e.at(1, 6)[0] == "Gr\u00fc??, " + on_vga("\u03ba\u03cc\u03c3\u03bc\u03b5")
        e.type(END)
        e.at(1, 13)
        e.type(DOWN)
        e.at(2, 13)
        e.type(END)
        s = e.at(2, 201)
        e.same_on_serial()
        assert e.serial()[1] == "<" + long[-(len(s[1]) - 1):]
        e.type(BACKSPACE, HOME, DOWN, RIGHT * 2)
        assert e.at(3, 9)[1] == on_vga(long[:78]) + ">"
        e.type(RIGHT, "x", DOWN)
        e.at(4, 11)
        e.type(HOME, RIGHT, DELETE, RIGHT * 2, "+", END, LEFT, BACKSPACE)
        assert e.at(4, 9)[3] == "? ?+ e? ."
        e.type(utf8("\U0001f419"), LEFT, RIGHT)
        assert e.at(4, 10)[3] == "? ?+ e? ?."
        e.type(UNDO * 3)
        e.type(REDO)
        e.save()
        # Finding, in any case; and the pattern in the question.
        e.type(FIND, utf8("\u039a\u038c\u03a3\r"))
        e.at(1, 8)
        e.type(FIND, utf8("\u20ac\u20ac"), BACKSPACE, utf8("X\r"))
        e.at(3, 9)
        e.type(FIND, utf8(long[25:55].lower()), "\r")
        e.at(2, 26)
        e.type(FIND)
        e.says("Find [" + on_vga(long[25:45].lower()) + "...]:")
        e.type(utf8("\U0001f419\r"))
        e.at(4, 3)
        e.type(NEXT)
        e.says("No other match")
        # Names, too.
        e.type(SAVE_AS, "\x15", utf8("\u0424\u0430\u0439\u043bx"), BACKSPACE,
               utf8(" \u2116 1.txt\r"))
        e.says("Saved ")
        e.same_on_serial()
        assert " \u0424\u0430\u0439\u043b \u2116 1.txt " in e.serial()[STATUS]
        e.type("y", SAVE_AS, "\x15bad\xc3\r")
        e.says("NOT SAVED: can't write to that name")
        e.quit("n")
        v.poweroff()
        want = text.replace("\u00fc\u00dfe,", "\u00fc\u1ebf\u20ac,") \
            .replace(long, long[:-1]).replace("\t\u20ac\u20ac", "\t\u20acx\u20ac") \
            .replace("\u65e5\u672c \U0001f419 e\u0301 \u05d0.", "\u65e5 \U0001f419+ e\u0301 \u05d0.")
        want = want.encode()
        got = v.disk_file("/u.txt")
        assert got == want, got.decode()
        assert v.disk_file("/\u0424\u0430\u0439\u043b \u2116 1.txt") == want
        assert v.fsck()[0]


def test_bytes_that_meet_and_make_a_character(image):
    """The cursor doesn't stay in the middle of it, and undo takes them
    apart again."""
    with disk_with(image, {"b.txt": b"a\xc3x\xa4b\n\xa4\n\xe2x\x82\xac"}) as img, \
            VM(img) as v:
        e = Editor(v, "b.txt")
        assert e.at(1, 1)[:3] == ["a?x?b", "?", "?x??"]
        e.type(RIGHT * 3, BACKSPACE)
        assert e.at(1, 2)[0] == "a\u00e4b"
        e.type("Y")
        assert e.at(1, 3)[0] == "aY\u00e4b"
        e.type(UNDO)
        e.at(1, 2)
        e.type(UNDO)
        assert e.at(1, 4)[0] == "a?x?b"
        e.type(REDO, REDO)
        assert e.at(1, 3)[0] == "aY\u00e4b"
        # The same with Delete, and with a byte that is typed.
        e.type(DOWN * 2, HOME, RIGHT, DELETE)
        assert e.at(3, 1)[2] == "?"
        e.same_on_serial()
        assert e.serial()[2] == "\u20ac"
        e.type(BACKSPACE, "\xc3", BACKSPACE, "\r")
        e.type(UNDO * 4)
        e.at(3, 1)
        e.type(UP, "\xc3", "Z")
        assert e.at(2, 2)[1] == "Z\u00e4"
        e.save()
        e.quit()
        v.poweroff()
        assert v.disk_file("/B.TXT") == b"aY\xc3\xa4b\nZ\xc3\xa4\n\xe2\x82\xac"


def test_undo_where_the_cursor_moved(image):
    """What is typed in the middle of a broken character completes it, and
    the cursor goes back to its beginning. What comes next goes there, and
    not with the last step."""
    with disk_with(image, {"b.txt": b"a\xe2\xacz\n\xe2\xacz\n\x82"}) as img, \
            VM(img) as v:
        e = Editor(v, "b.txt")
        e.type(RIGHT * 2, "\x82x")
        assert e.at(1, 3)[0] == "ax?z"
        e.type(UNDO)
        assert e.at(1, 2)[0] == "a?z"
        e.type(UNDO)
        assert e.at(1, 3)[0] == "a??z"
        # The newline after a paste goes behind it all the same.
        e.type(DOWN * 2, CUT, UP, RIGHT, PASTE)
        assert e.at(3, 1)[:4] == ["a??z", "??", "?z", ""]
        e.type(UNDO)
        assert e.at(2, 2)[:3] == ["a??z", "??z", ""]
        e.type(REDO)
        e.save()
        e.quit()
        v.poweroff()
        assert v.disk_file("/B.TXT") == b"a\xe2\xacz\n\xe2\x82\n\xacz\n"


def test_find(image):
    with VM(image) as v:
        e = Editor(v, "lorem.txt")
        e.type(FIND)
        e.says("Find:")
        e.type("LI\x00NE 60x", BACKSPACE, " \r")    # any case, no NUL
        assert e.at(60, 1)[11].startswith("line 60 ")   # in the middle
        e.type(FIND, "x\x15line 30\r", NEXT)
        e.at(301, 1)
        e.type(FIND)
        e.says("Find [line 30]:")
        e.type("\r")                            # again
        e.at(302, 1)
        e.type(NEXT * 8)
        s = e.says("Continued at the top")
        assert s[STATUS].endswith("Line 30  Col 1")
        e.type(FIND, "nowhere\r")
        s = e.says("Not found")
        assert s[STATUS].endswith("Line 30  Col 1")
        e.type(FIND, "line 7", ESC)
        assert "[modified]" not in e.at(30, 1)[STATUS]
        e.type(NEXT)
        e.says("Not found")                     # still the old pattern
        e.quit()


def test_cut_and_paste(image):
    with disk_with(image, {"c.txt": b"a\nb\nc\nd\ne"}) as img, VM(img) as v:
        e = Editor(v, "c.txt")
        e.type(DOWN, CUT, CUT)                  # b and c together
        assert e.at(2, 1)[:4] == ["a", "d", "e", ""]
        e.type(PASTE, DOWN, PASTE)
        e.wait(lambda s: s[:8] == ["a", "b", "c", "d", "b", "c", "e", ""])
        e.type(CUT, CUT, UP, CUT, PASTE, PASTE) # e, nothing, then c alone
        s = e.wait(lambda s: s[:7] == ["a", "b", "c", "d", "b", "c", "c"])
        assert s[7] == ""
        e.save()
        e.quit()
        assert v.cmd("cat c.txt") == "a\nb\nc\nd\nb\nc\nc\n"


def test_moving_the_last_line(image):
    """A last line without a newline stays a line when it is moved up, and
    does not get a newline from being cut and put back."""
    files = {"lf.txt": b"a\nb\nc", "crlf.txt": b"a\r\nb\r\nc"}
    with disk_with(image, files) as img, VM(img) as v:
        for name in files:
            e = Editor(v, name)
            e.type(PGDN, CUT, PASTE)
            assert e.at(3, 2)[:4] == ["a", "b", "c", ""]
            e.type(CUT, UP, PASTE)
            assert e.at(3, 1)[:4] == ["a", "c", "b", ""]
            e.save()
            e.type(PGDN, PASTE)                 # nothing follows
            assert e.at(4, 2)[:5] == ["a", "c", "b", "c", ""]
            e.quit("n")
        v.poweroff()
        assert v.disk_file("/LF.TXT") == b"a\nc\nb\n"
        assert v.disk_file("/CRLF.TXT") == b"a\r\nc\r\nb\r\n"


def test_what_cannot_be_edited(image):
    """Only a file that isn't there is a new file."""
    with disk_with(image, {"huge.bin": bytes(9 << 20)}) as img, \
            VM(img) as v:
        for name, why in (("nodir/x.txt", "no such file"),
                          ("nodir/", "no such file"),
                          ("bin", "is a directory"),
                          ("huge.bin", "larger than 1 MiB")):
            out = v.cmd("edit " + name)
            assert why in out and "exit code 1" in out, out


def test_failed_saves_keep_the_text(image):
    files = {"locked.txt": b"", "huge.bin": b"huge" * (9 << 18),
             "big.txt": b"x\n" * (1 << 19)}
    with disk_with(image, files) as img, VM(img, setup=lambda v: v.mtools(
            "mattrib", "+r", "::/LOCKED.TXT")) as v:
        e = Editor(v, "locked.txt")
        e.type("precious", SAVE)
        s = e.says("NOT SAVED: can't write that file ")
        assert s[0] == "precious" and "[modified]" in s[STATUS]
        assert s[HELP].startswith(" ^S Save")
        e.same_on_serial()
        e.type("!", QUIT, "y")
        e.wait(lambda s: s[0] == "precious!" and    # so it didn't quit
               "NOT SAVED" in s[STATUS])
        # The text can go somewhere else, but not over another file.
        e.type(SAVE_AS, "\x15", "hello.txt\r")
        e.says("already exists")
        e.type("n")
        assert "[modified]" in e.says("Not saved")[STATUS]
        e.type(SAVE_AS, "\x15", "huge.bin\r")
        e.says("already exists")
        e.type("n")
        assert "[modified]" in e.says("Not saved")[STATUS]
        e.type(SAVE_AS, "\x15", "rescued.txt\r")
        s = e.says("Saved 9 bytes")
        assert "rescued.txt" in s[STATUS] and "[modified]" not in s[STATUS]
        e.type("?", SAVE_AS, "\r")              # the same name: don't ask
        e.says("Saved 10 bytes")
        e.quit()

        e = Editor(v, "big.txt")                # 1 MiB, one more is too much
        e.type("y", SAVE)
        assert "[modified]" in e.says("NOT SAVED: larger")[STATUS]
        e.quit("n")

        v.poweroff()
        assert v.fsck()[0]
        assert v.disk_file("/RESCUED.TXT") == b"precious!?"
        assert v.disk_file("/HELLO.TXT") == \
            b"Hello from the OctoOS filesystem!\n"
        assert v.disk_file("/BIG.TXT") == files["big.txt"]
        assert v.disk_file("/HUGE.BIN") == files["huge.bin"]


def test_out_of_memory_while_saving(image):
    """A save that failed must not be forgotten: even unchanged text is not
    left without a question."""
    files = {"t.txt": b"x\n" * (850 << 9)}
    with disk_with(image, files) as img, \
            VM(img, setup=lambda v: v.files_to_hold()) as v:
        # When there is a file "go", somebody takes what the kernel would need
        # to collect a new file.
        v.cmd("test/hold.elf 13 /hold64 /go &")
        v.hold_memory(230)
        e = Editor(v, "t.txt")
        e.type(SAVE_AS, "\x15", "go\r")
        e.says("Saved")
        v.wait_for(lambda: is_in_root(v, b"HELD       "), 30)
        e.type(SAVE)
        s = e.says("NOT SAVED", 30)
        assert "[modified]" in s[STATUS]
        e.type("y", UNDO, UNDO)             # nor by undoing everything
        assert "[modified]" in e.says("Nothing to undo")[STATUS]
        e.type(QUIT)
        e.says("Save the changes")
        e.quit("n")


def test_disk_full(image):
    room = int(re.sub(r"\D", "", re.search(
        r"(.*) bytes free", subprocess.run(
            ["mdir", "-i", f"{image}@@{FAT_OFFSET}", "::"],
            capture_output=True, text=True, check=True).stdout)[1]))
    with disk_with(image, {"fill.bin": bytes(room)}) as img, VM(img) as v:
        e = Editor(v, "new.txt")
        e.type("precious", SAVE)
        time.sleep(0.01)
        e.type("!")                 # typed ahead, must not hide the message
        s = e.wait(lambda s: s[0] == "precious!", 30)
        assert "[modified]  NOT SAVED: disk" in s[STATUS], s[STATUS]
        e.same_on_serial()
        e.quit("n")
        v.poweroff()
        assert v.fsck()[0]
        assert v.disk_file("/NEW.TXT") is None


def test_too_big_to_edit(image):
    files = {"over.txt": b"x" * 1048577, "line.txt": b"y" * 900000}
    with disk_with(image, files) as img, VM(img) as v:
        assert "over.txt: larger than 1 MiB" in v.cmd("edit over.txt")
        assert "usage: edit" in v.cmd("edit") + v.cmd("edit a b")
        v.send("edit hello.txt &\r")
        v.expect("can't run in the background")

        # Paste until the memory is gone: only the last paste is refused.
        e = Editor(v, "line.txt")
        e.type(CUT)
        e.wait(lambda s: s[0] == "")
        full = 0
        while True:
            e.type(PASTE)
            s = e.wait(lambda s: "Out of memory" in s[STATUS] or
                       s[STATUS].endswith(f"Col {(full + 1) * 900000 + 1}"))
            if "Out of memory" in s[STATUS]:
                break
            full += 1
        assert full >= 1 and s[STATUS].endswith(f"Col {full * 900000 + 1}")
        e.type("z")
        assert e.at(1, full * 900000 + 2)[0].endswith("yyyz")
        e.quit("n")


def test_redirected(image):
    """The editor always draws on the console, and survives the end of its
    input."""
    with VM(image) as v:
        v.cmd("echo typed > keys.txt")
        out = v.cmd("edit x.txt < keys.txt > out.txt")
        assert "end of input, changes to x.txt not saved" in out
        assert "out.txt" not in v.cmd("ls")     # there was nothing to save

    # Commands work too, and a question that nobody answers changes nothing.
    files = {"save.key": b"typed\x13", "quit.key": b"more\x11\x1b"}
    with disk_with(image, files) as img, VM(img) as v:
        assert "not saved" not in v.cmd("edit x.txt < save.key")
        assert "changes to x.txt not saved" in v.cmd("edit x.txt < quit.key")
        assert v.cmd("cat x.txt") == "typed"


def test_killed(image):
    """Ctrl-\\ always works, and leaves a normal console."""
    with VM(image) as v:
        for question in "", QUIT:
            e = Editor(v, "hello.txt")
            v.mark = len(v.out)
            e.type("x", question, "\x1c")
            v.expect("octo:/> ")
            assert v.cmd("echo it\x7fs") == "is\n"
            s = [row for row in v.screen() if row]
            assert s[-5:] == ["octo:/> edit hello.txt", "^C",
                              "octo:/> echo is", "is", "octo:/>"], s
        assert v.cmd("cat hello.txt") == "Hello from the OctoOS filesystem!\n"


def test_little_output_per_key(image):
    """At 115200 baud a key press must not redraw the screen."""
    with VM(image) as v:
        e = Editor(v, "lorem.txt")
        e.type(DOWN * 5, END)
        e.at(6, 53)

        def cost(key, line, col):
            before = len(v.out)
            e.type(key)
            e.at(line, col)
            return len(v.out) - before

        cost("a", 6, 54)                        # shows [modified]
        assert cost("b", 6, 55) < 40
        assert cost(LEFT, 6, 54) < 40
        assert cost(DOWN, 7, 53) < 60
        e.type(HOME)
        assert cost("c", 7, 2) < 100            # the line moves over


def rows(*lines):
    return [*lines] + [""] * (STATUS - len(lines))


def test_undo_and_redo(image):
    """One step is what a person sees as one action. Undo brings back the
    text and the cursor from before it, redo those from after it."""
    steps = [               # keys to get there, the edit, what it makes
        (RIGHT * 3, "abc def", rows("oneabc def", "two", "three", "four")),
        (LEFT, "!", rows("oneabc de!f", "two", "three", "four")),
        ("", "\r", rows("oneabc de!", "f", "two", "three", "four")),
        ("", "xy", rows("oneabc de!", "xyf", "two", "three", "four")),
        ("", BACKSPACE * 4, rows("oneabc def", "two", "three", "four")),
        ("", DELETE * 3, rows("oneabc dewo", "three", "four")),
        ("", CUT * 2, rows("four")),
        ("", PASTE, rows("oneabc dewo", "three", "four")),
        ("", PASTE, rows("oneabc dewo", "three", "oneabc dewo", "three",
                         "four")),
        ("", "\t", rows("oneabc dewo", "three", "oneabc dewo", "three",
                        "        four")),
    ]

    def where(s):
        return s[STATUS].rpartition(" Line ")[2]    # it may still be coming

    def comes_to(text, place=None):         # the status line is drawn last
        return e.wait(lambda s: s[:STATUS] == text and " Line " in s[STATUS]
                      and place in (None, where(s)))

    with disk_with(image, {"u.txt": b"one\ntwo\nthree\nfour"}) as img, \
            VM(img) as v:
        e = Editor(v, "u.txt")
        first = text = rows("one", "two", "three", "four")
        seen = []
        for move, edit, after in steps:
            e.type(move)
            e.redraw()
            before = where(comes_to(text))
            e.pause()
            e.type(edit)
            s = comes_to(after)
            seen.append((text, before, after, where(s)))
            text = after
        for text, before, _, _ in reversed(seen):
            assert "[modified]" in s[STATUS]
            e.type(UNDO)
            s = comes_to(text, before)
        assert "[modified]" not in s[STATUS]
        e.type(UNDO)
        assert e.says("Nothing to undo")[:STATUS] == first
        for _, _, text, after in seen:
            e.type(REDO)
            comes_to(text, after)
        e.type(REDO)
        assert e.says("Nothing to redo")[:STATUS] == text
        e.same_on_serial()

        # A new edit puts an end to what was undone, but not a key that has
        # nothing to erase.
        e.type(UNDO * 9, HOME, BACKSPACE, REDO)
        e.wait(lambda s: s[0] == "oneabc de!f")
        e.type(UNDO * 2, END, "?", REDO)
        assert e.says("Nothing to redo")[:2] == ["one?", "two"]
        e.type(UNDO * 2)
        assert e.says("Nothing to undo")[:2] == ["one", "two"]
        e.quit()                                # no question


def test_what_ends_a_step(image):
    """Moving there and back does, drawing the screen again doesn't."""
    with VM(image) as v:
        e = Editor(v, "new.txt")
        e.type("ab", REDRAW, "cd", LEFT, RIGHT, "ef", FIND, ESC)
        e.pause()                               # so that it is the Esc key
        e.type("gh")
        for text in "abcdefgh", "abcdef", "abcd":
            e.wait(lambda s: s[0] == text)
            e.type(UNDO)
        e.wait(lambda s: s[0] == "" and "[modified]" not in s[STATUS])
        for key in "a\rb":                      # however fast it is typed
            v.send(key)
            time.sleep(0.02)
        e.at(2, 2)
        for line, col in (2, 1), (1, 2), (1, 1):
            e.type(UNDO)
            e.at(line, col)


def test_undo_a_paste(image):
    """A text pasted in the terminal is one step, and not the same as what
    is typed before or after it."""
    lines = [f"line {n} of a paste\r" for n in range(1, 301)]
    paste = "".join(lines) + "end"
    with VM(image) as v:
        e = Editor(v, "new.txt")
        assert b"\x1b[?2004h" in v.out[e.start:]
        for before, line, col in ("ab", 1, 3), ("\r", 2, 1):
            e.type(before)
            e.at(line, col)
            # The terminal marks it, so it doesn't matter how it comes.
            v.send("\x1b[200~" + "".join(lines[:100]))
            time.sleep(0.5)
            v.send("".join(lines[100:]) + "end")
            e.at(line + 300, 4)
            v.send("\x1b[201~!")
            e.at(line + 300, 5)
            e.type(UNDO)
            e.at(line + 300, 4)
            e.type(UNDO)
            s = e.at(line, col)
            assert s[:STATUS] == rows("ab"), s
        e.type(REDO)
        assert "line 300 of a paste" in e.at(302, 4)
        e.save()
        e.quit()
        v.poweroff()
        assert v.disk_file("/NEW.TXT") == \
            b"ab\n" + paste.replace("\r", "\n").encode()


def test_undo_a_paste_without_marks(image):
    """It is known by its speed. A computer that is busy with something else
    can stop in the middle of it, which makes it a few steps."""
    paste = "".join(f"line {n} of a paste\r" for n in range(1, 301)) + "end"
    with VM(image) as v:
        e = Editor(v, "new.txt")
        e.type("ab")
        e.at(1, 3)
        e.pause()
        v.send(paste)
        e.at(301, 4)
        e.pause()
        e.type("!")
        e.at(301, 5)
        e.type(UNDO)
        e.at(301, 4)
        for _ in range(5):
            e.type(UNDO)
            e.pause()
            s = e.wait(lambda s: "Line" in s[STATUS])
            if s[STATUS].endswith(" Line 1  Col 3"):
                break
        assert s[:STATUS] == rows("ab"), s


def test_marks_for_a_paste_are_only_for_the_editor(image):
    """Whichever way it ends, the terminal is told to stop sending them."""
    with VM(image) as v:
        for end in QUIT, "\x1c":                # Ctrl-\\ stops the program
            # This belongs to the prompt, and comes after it.
            v.wait_for(lambda: v.out.endswith(b"\x1b[?2004h"))
            e = Editor(v, "new.txt")
            v.mark = len(v.out)
            v.send(end)
            v.expect("octo:/> ")
            v.wait_for(lambda: v.out.endswith(b"\x1b[?2004h"))
            marks = re.findall(rb"\x1b\[\?2004[hl]", v.out[e.start:])
            assert marks == [b"\x1b[?2004l", b"\x1b[?2004h"] * 2, (end, marks)


def test_a_paste_whose_end_is_lost(image):
    with VM(image) as v:
        e = Editor(v, "new.txt")
        v.send("\x1b[200~one\rtwo\r")
        e.at(3, 1)
        v.run_for(2.3)
        e.type("a\rb")                  # typed again, so these are steps
        e.at(4, 2)
        for line, col in (4, 1), (3, 2), (3, 1), (1, 1):
            e.type(UNDO)
            e.at(line, col)


def test_undo_shows_the_place(image):
    with VM(image) as v:
        e = Editor(v, "lorem.txt")
        e.type(DOWN * 4, "here ", PGDN * 20)
        e.at(425, 6)
        for key, line, col in (UNDO, 5, 1), (REDO, 5, 6):
            e.type(key)
            s = e.at(line, col)
            assert s[0].startswith("line 1 "), s    # and what is around it
            assert s[4].startswith("here " * (key == REDO) + "line 5 "), s
            e.same_on_serial()
            e.type(PGDN * 20)
            e.at(line + 420, col)


def test_undo_at_line_ends(image):
    """An edit can bring a CR and an LF together, which moves the cursor,
    and a pasted last line gets a newline that belongs to the paste."""
    files = {"cr.txt": b"x\ra\nb", "last.txt": b"a\nb"}
    with disk_with(image, files) as img, VM(img) as v:
        def comes_to(col, *text):
            return e.wait(lambda s: s[:STATUS] == rows(*text) and
                          s[STATUS].endswith(f"Line 1  Col {col}"))

        e = Editor(v, "cr.txt")
        for move, key, col, *left in ((RIGHT * 2, DELETE, 2, "xb"),
                                      (RIGHT, BACKSPACE, 1, "", "b")):
            e.type(move)
            before = e.wait(lambda s: s[0] == "x?a")[STATUS][-1]
            e.type(key * 2)
            comes_to(col, *left)
            e.type(UNDO)
            comes_to(2, "x", "b")
            e.type(UNDO)
            s = comes_to(before, "x?a", "b")
            assert "[modified]" not in s[STATUS]
        e.save()
        e.quit()
        e = Editor(v, "last.txt")
        e.type(DOWN, CUT, UP, PASTE)
        e.wait(lambda s: s[:STATUS] == rows("b", "a"))
        e.type(UNDO)
        comes_to(1, "a")
        e.type(UNDO)
        e.wait(lambda s: s[:STATUS] == rows("a", "b") and
               "[modified]" not in s[STATUS])
        e.quit()
        v.poweroff()
        assert v.disk_file("/CR.TXT") == files["cr.txt"]


def test_undo_knows_what_was_saved(image):
    with disk_with(image, {"s.txt": b"text"}) as img, \
            VM(img, setup=lambda v: v.mtools("mattrib", "+r",
                                             "::/HELLO.TXT")) as v:
        def shows(text, modified):
            e.wait(lambda s: s[0] == text and
                   ("[modified]" in s[STATUS]) == modified)

        e = Editor(v, "s.txt")
        e.type("a")
        shows("atext", True)
        e.type(UNDO)
        shows("text", False)
        e.quit()                                # no question
        e = Editor(v, "s.txt")
        e.type("a")
        e.save()                                # ends the step
        e.type("b")
        shows("abtext", True)
        e.type(UNDO)
        shows("atext", False)
        e.type(UNDO)
        shows("text", True)
        e.type(REDO)
        shows("atext", False)
        # Once an edit has taken its place, the saved text can't come back.
        e.type(UNDO, "c")
        shows("ctext", True)
        e.type(UNDO)
        shows("text", True)
        e.type(UNDO)
        assert "[modified]" in e.says("Nothing to undo")[STATUS]
        # Under another name it is another file: that one counts then.
        e.type(REDO, SAVE_AS, "\x15", "other.txt\r")
        e.says("Saved 5 bytes")
        shows("ctext", False)
        e.type(UNDO)
        shows("text", True)
        e.quit("y")
        assert v.cmd("cat s.txt") == "atext"
        assert v.cmd("cat other.txt") == "text"

        # Nothing was written, so the file still has the text that we read.
        e = Editor(v, "hello.txt")
        e.type("x", SAVE)
        assert "[modified]" in e.says("NOT SAVED: can't write")[STATUS]
        e.type(UNDO)
        shows("Hello from the OctoOS filesystem!", False)
        e.quit()


def test_undo_has_an_end(image):
    """The oldest steps are dropped if there are too many or if they hold
    too much. The others still work."""
    big = [c * 290000 + b"\n" for c in (b"a", b"b", b"c")]
    files = {"dots.txt": b"." * 2100, "big.txt": b"".join(big)}
    with disk_with(image, files) as img, VM(img) as v:
        e = Editor(v, "dots.txt")
        e.type("x")
        e.save()
        # Ctrl-A does nothing, but what comes after it is a step of its own.
        # An arrow key would be three bytes, which are no key any more if
        # the computer that sends them stands still in between.
        typed = "".join(chr(ord("a") + i % 26) for i in range(2100))
        e.type(UNDO, "".join(c + "\x01" for c in typed), UNDO * 2100)
        s = e.says("Can't undo any further")
        assert "[modified]" in s[STATUS]        # what we saved is forgotten
        n = int(s[STATUS].split()[-1]) - 1      # steps that were
        assert 0 < n <= 500, s
        e.save()
        e.quit()
        left = (typed[:n] + "." * 2100).encode()
        e = Editor(v, "dots.txt")
        e.type(END, "!", REDO)
        e.says("Nothing to redo")
        e.quit("n")

        # Four times 290000 bytes are more than 1 MiB.
        e = Editor(v, "big.txt")
        e.type(CUT, HOME, CUT, HOME, CUT, PASTE, UP, CUT)
        e.wait(lambda s: s[:STATUS] == rows())
        for first in "c", "", "c", "b":
            e.type(UNDO)
            e.wait(lambda s: s[0][:1] == first)
        e.type(UNDO)
        assert e.says("Can't undo any further")[0] == "b" * 78 + ">"
        e.save()
        e.type(REDO * 4)
        e.wait(lambda s: s[:STATUS] == rows())
        e.type(REDO)
        e.says("Nothing to redo")
        e.quit("n")
        v.poweroff()
        assert v.disk_file("/DOTS.TXT") == left
        assert v.disk_file("/BIG.TXT") == big[1] + big[2]


def test_undo_when_memory_runs_out(image):
    """In the 4 MiB that a program can have."""
    files = {"line.txt": b"y" * (1 << 20), "less.txt": b"y" * 987136}
    with disk_with(image, files) as img, VM(img) as v:
        # An edit that fails doesn't cost the steps before it.
        e = Editor(v, "line.txt")
        e.type(CUT, PASTE * 2)
        e.at(1, (2 << 20) + 1)
        e.type("x", BACKSPACE, PASTE)
        e.says("Out of memory, nothing changed")
        e.type(UNDO)
        e.at(1, (2 << 20) + 2)
        e.quit("n")

        # Typing stays fast when there are only some 30 KiB left.
        e = Editor(v, "less.txt")
        e.type(CUT, PASTE * 2, HOME)
        e.at(1, 1)
        for _ in range(20):
            e.type("x" * 100)
        assert e.at(1, 2001)[0][:3] == "<xx"
        e.type(UNDO * 9)
        assert e.says("Nothing to undo")[0][:2] == "yy"
        e.quit()


def test_undo_with_little_memory(image):
    """Remembering is what fails when memory is short, not editing."""
    files = {"half.txt": b"h" * 350000, "most.txt": b"m" * 600000}
    with disk_with(image, files) as img, VM(img, args=LITTLE) as v:
        # The text can only grow if the history makes room for it.
        e = Editor(v, "half.txt")
        e.type(CUT)
        s = e.wait(lambda s: s[0] == "")
        assert "undo" not in s[STATUS], s
        e.type(PASTE)
        e.at(1, 350001)
        e.type(PASTE)
        assert "memory" not in e.at(1, 700001)[STATUS]
        e.type(UNDO)
        e.at(1, 350001)
        e.type(UNDO)
        s = e.says("Can't undo any further")
        assert s[STATUS].endswith("Col 350001") and "[modified]" in s[STATUS]
        e.type("!")
        e.save()
        e.quit()

        # There is no room to remember a cut like this at all.
        e = Editor(v, "most.txt")
        e.type("x", CUT)
        assert e.says("No memory left to undo this")[0] == ""
        e.type(UNDO)
        assert "[modified]" in e.says("Can't undo any further")[STATUS]
        e.type("ab", UNDO)                      # new steps are fine
        assert "[modified]" in e.wait(lambda s: s[0] == "")[STATUS]
        e.type(UNDO)
        e.says("Can't undo any further")
        e.type(PASTE)
        e.at(1, 600002)
        e.type(UNDO)
        assert e.says("No memory left to redo this")[0] == ""
        e.type(REDO)
        e.says("Nothing to redo")
        e.type(PASTE)
        e.at(1, 600002)
        e.save()
        e.quit()
        v.poweroff()
        assert v.fsck()[0]
        assert v.disk_file("/HALF.TXT") == files["half.txt"] + b"!"
        assert v.disk_file("/MOST.TXT") == b"x" + files["most.txt"]


class Model:
    """The text, the cursor and the history, kept as simply as possible:
    with a copy of the whole text after every step."""

    def __init__(self, text):
        self.text, self.cur = text, 0
        self.states, self.cursors = [text], []  # (before, after) each step
        self.done = self.saved = 0
        self.kill, self.last, self.edge = b"", None, None

    def crlf(self, pos):
        return pos >= 0 and self.text[pos:pos + 2] == b"\r\n"

    def next(self, pos):
        """Where the next character begins: what isn't UTF-8 is one byte."""
        if self.crlf(pos):
            return pos + 2
        for n in range(2, 5):
            char = self.text[pos:pos + n].decode("utf-8", "replace")
            if len(char) == 1 and char != "\ufffd":
                return pos + len(char.encode())
        return min(pos + 1, len(self.text))

    def begin(self, pos):
        """The beginning of the character that has the byte at pos."""
        return next((p for p in range(max(pos - 3, 0), pos)
                     if self.next(p) > pos), pos)

    def start(self):
        return self.text.rfind(b"\n", 0, self.cur) + 1

    def end(self):
        end = self.text.find(b"\n", self.cur)
        return len(self.text) if end < 0 else end - self.crlf(end - 1)

    def newline(self):
        """What Enter puts in: as in this line, or the one before."""
        crlf = self.crlf(self.end()) if self.end() < len(self.text) \
            else self.crlf(self.start() - 2)
        return b"\r\n" if crlf else b"\n"

    def change(self, key, start, stop, new, more=False):
        before = self.cur
        self.text = self.text[:start] + new + self.text[stop:]
        self.cur = self.begin(start + len(new))
        if self.saved > self.done:
            self.saved = -1
        if more:                                # the last step goes on
            self.done -= 1
            before = self.cursors[self.done][0]
        del self.states[self.done + 1:], self.cursors[self.done:]
        self.states.append(self.text)
        self.cursors.append((before, self.cur))
        self.done += 1

    def press(self, key):
        text, cur = self.text, self.cur
        if key == "\t" or key >= " " and key != BACKSPACE:
            key, typed = "typed", key.encode("latin1")
        run = key == self.last and cur == self.edge
        self.edge = None
        if key == LEFT:
            self.cur = self.begin(cur - 1) if cur else 0
        elif key == RIGHT:
            self.cur = self.next(cur)
        elif key == HOME:
            self.cur = self.start()
        elif key == END:
            self.cur = self.end()
        elif key == BACKSPACE and cur > 0:
            self.edge = start = self.begin(cur - 1)
            self.change(key, start, cur, b"", run)
        elif key == DELETE and cur < len(text):
            self.edge = cur
            self.change(key, cur, self.next(cur), b"", run)
        elif key == CUT and self.start() < len(text):
            self.edge = start = self.start()
            stop = text.find(b"\n", cur) + 1 or len(text)
            self.kill = (self.kill if self.last == CUT else b"") + \
                text[start:stop]
            self.change(key, start, stop, b"", run)
        elif key == PASTE and self.kill:
            more = cur < len(text) and not self.kill.endswith(b"\n")
            self.change(key, cur, cur, self.kill)
            if more:
                self.cur = cur + len(self.kill)
                self.change(key, self.cur, self.cur, self.newline(), True)
        elif key == UNDO and self.done > 0:
            self.done -= 1
            self.text = self.states[self.done]
            self.cur = self.cursors[self.done][0]
        elif key == REDO and self.done < len(self.cursors):
            self.cur = self.cursors[self.done][1]
            self.done += 1
            self.text = self.states[self.done]
        elif key == SAVE:
            self.saved = self.done
        elif key == "\r":
            self.change(key, cur, cur, self.newline())
        elif key == "typed":
            self.edge = cur + len(typed)
            self.change(key, cur, cur, typed, run)
        self.last = key

    def shown(self, top):
        """The rows of the screen if it starts with that line."""
        screen = []
        for line in self.text.replace(b"\r\n", b"\n").split(b"\n")[
                top:top + STATUS]:
            row, line, pos = "", Model(line), 0
            while pos < len(line.text):
                c = line.text[pos:line.next(pos)].decode("utf-8", "replace")
                pos = line.next(pos)
                if len(row) >= 79:
                    row = row[:78] + ">"
                    break
                row += " " * (8 - len(row) % 8) if c == "\t" else on_vga(c)
            screen.append(row[:79].rstrip())
        return rows(*screen)


def test_random_undo(image):
    random_undo(image, 2)


def random_undo(image, seed):
    rng = random.Random(seed)
    line = "some words to edit, in line"
    files = {
        "lf.txt": "".join(f"{line} {n}\n" for n in range(60)),
        "crlf.txt": "".join(f"{line} {n}\r\n" for n in range(60)),
        "mixed.txt": "".join(f"{line} {n}" + rng.choice(
            ["\n", "\r\n", "\r", "\r\r\n", "\t\n", "\n\r"])
            for n in range(60)) + "\r",
    }
    files = {name: text.encode() for name, text in files.items()}
    # Characters of up to 4 bytes, and parts of some that can meet others.
    pieces = [b"a", b"\t", *(c.encode() for c in "\u00e4\u03c0\u0436\u20ac\u65e5\U0001f419"),
              b"\xc3", b"\xa4", b"\xe2\x82", b"\xac", b"\xf0\x9f", b"\x90\x99", b"\r"]
    files["utf8.txt"] = b"".join(
        b"".join(rng.choices(pieces, k=30)) + b"\n" for _ in range(40))
    edits = [BACKSPACE, DELETE, CUT, PASTE, "\r", "x", "\t", "\xe9", "word ",
             "\xc3", "\xe2", "\x82", utf8("\u00f6"), utf8("\u20ac"),
             utf8("\U0001f419")]
    with disk_with(image, files) as img, VM(img) as v:
        want = {}
        for name, text in files.items():
            e, m = Editor(v, name), Model(text)
            for _ in range(25):
                keys = []
                for _ in range(rng.randrange(1, 12)):
                    key = rng.choice([UNDO, UNDO, UNDO, REDO, REDO, SAVE, LEFT,
                                      RIGHT, HOME, END, *edits, *edits])
                    # Many keys at once look like a paste, where an Enter
                    # belongs to the text around it, so keep them apart.
                    # And the first bytes of a character from those that
                    # would complete it: that would be one key.
                    times = rng.randrange(1, 5)
                    keys += [NOTHING, key, NOTHING] if key == "\r" else \
                        [*key] * times if key == "word " else \
                        [key] * times + [NOTHING] * (key in "\xc3\xe2\xe9")
                for key in keys + [HOME]:       # not scrolled to the right
                    m.press(key)
                e.type(*keys)
                e.type(HOME)
                row = m.text.count(b"\n", 0, m.cur)
                e.wait(lambda s: s[STATUS].endswith(f" Line {row + 1}  Col 1")
                       and ("[modified]" in s[STATUS]) == (m.saved != m.done)
                       and any(s[:STATUS] == m.shown(top)
                               for top in range(max(row - 22, 0), row + 1)))
            e.same_on_serial()
            e.type(SAVE)
            e.says(f"Saved {len(m.text)} bytes")
            e.quit()
            want[name] = m.text
        v.poweroff()
        for name, text in want.items():
            assert v.disk_file("/" + name) == text, name
        assert v.fsck()[0]


def model_keys(rng, text, count):
    """Random keys and what they make of the text, by a simple model."""
    keys, cur, kill, last = [], 0, b"", None
    for _ in range(count):
        start = text.rfind(b"\n", 0, cur) + 1
        end = text.find(b"\n", cur)
        end = len(text) if end < 0 else end
        key = rng.choice([LEFT, RIGHT, HOME, END, DELETE, BACKSPACE, "\r",
                          CUT, PASTE, "char", "char", "char", "word"])
        if key == LEFT:
            cur = max(cur - 1, 0)
        elif key == RIGHT:
            cur = min(cur + 1, len(text))
        elif key == HOME:
            cur = start
        elif key == END:
            cur = end
        elif key == DELETE:
            text = text[:cur] + text[cur + 1:]
        elif key == BACKSPACE:
            text = text[:max(cur - 1, 0)] + text[cur:]
            cur = max(cur - 1, 0)
        elif key == CUT:
            if start < len(text):
                old = kill if last == CUT else b""
                kill = old + text[start:end + 1]
                text = text[:start] + text[end + 1:]
                cur = start
        elif key == PASTE:
            line = kill
            if kill and cur < len(text) and not kill.endswith(b"\n"):
                line += b"\n"
            text = text[:cur] + line + text[cur:]
            cur += len(line)
        else:
            if key == "char":
                key = chr(rng.randrange(32, 127))
            elif key == "word":
                key = "word " * rng.randrange(1, 12)
            typed = key.replace("\r", "\n").encode()
            text = text[:cur] + typed + text[cur:]
            cur += len(typed)
        last = key
        keys.append(key)
    line = text.count(b"\n", 0, cur) + 1
    return keys, text, line, cur - (text.rfind(b"\n", 0, cur) + 1) + 1


def test_random_editing(image):
    rng = random.Random(1)
    with VM(image) as v:
        original = "".join(
            f"line {n} of a file big enough to span several clusters\n"
            for n in range(1, 701)).encode()
        keys, text, line, col = model_keys(rng, original, 300)
        e = Editor(v, "lorem.txt")
        e.type(*keys)
        s = e.at(line, col)
        e.same_on_serial()
        e.redraw()                              # from scratch
        assert e.at(line, col) == s
        e.save()
        e.quit()
        v.poweroff()
        assert v.disk_file("/LOREM.TXT") == text
        assert v.fsck()[0]
