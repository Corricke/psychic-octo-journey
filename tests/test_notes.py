"""Notes: texts in windows of the desktop, on the real screen."""

import random

from desktop import (AWAY, H, SMALL, SYSTEM, answer, asks_where, choose, drag,
                     inverted, open_menu, place, reads, see, start, type_text)
from octo import LITTLE, VM
from test_desktop import FORM, RTC
from test_storage import check, fill

LINE, MARGIN, TOP = 12, 8, 4    # as in user/desktop/notes.c
WIDTH = 384 - 2 * MARGIN        # of a row in a new window

LETTER = b"""Dear Ada,

thank you for your letter. We have been walking all day long on the hills \
behind the village, and in the evening the lights of the little harbour came \
up one by one.

With love, Grace
"""


def wrap(text, width=WIDTH):
    """The rows of a text whose lines end in a newline, by another way than in
    document.c."""
    def wide(s):
        return len(SMALL.draw(s.rstrip(" "))[0])
    rows = []
    for line in text.split("\n"):
        row = ""
        for word in line.replace(" ", " \0").split("\0"):
            if row and wide(row + word) > width:
                rows.append(row)
                row = ""
            while wide(row + word) > width:
                n = next(n for n in range(len(word), 0, -1)
                         if wide(word[:n]) <= width)
                rows.append(word[:n])
                word = word[n:]
            row += word
        rows.append(row)
    return rows


class Note:
    """The active window, found by its title."""

    def __init__(self, v, name):
        self.v = v
        v.wait_for(lambda: SYSTEM.find(v.picture(), name))
        v.settle()
        picture = v.picture()
        # It has a close box at the left of its title.
        x, y = next((x, y) for x, y in SYSTEM.find(picture, name) if
                    "#" * 18 in picture[y + 3][:x])
        box = picture[y + 1].rindex(".#" + "." * 9 + "#.", 0, x) + 1
        self.left, self.top = box - 8 + MARGIN, y + 14 + TOP
        self.box = box + 5, y + 5
        self.size = self.left + 384 + 2, self.top + 18 * LINE - 8

    def rows(self, first, *lines, width=WIDTH):
        """Are these the rows from the given one on? The caret touches the
        letters, so it has to be gone."""
        def right():
            picture = self.v.picture()
            return all(reads(picture, self.left, self.top + (first + i) * LINE,
                             width, LINE, line, SMALL)
                       for i, line in enumerate(lines))
        self.v.wait_for(right)

    def shows(self, text, rows=18):
        """This text, and nothing else."""
        lines = wrap(text)
        assert len(lines) <= rows, lines
        self.rows(0, *lines, *[""] * (rows - len(lines)))

    def caret(self, row, before):
        """It blinks behind a text in that row."""
        x = self.left - 1 + (width(before) if before else 0)
        y = self.top + row * LINE
        self.v.wait_for(lambda: all(
            line[x] == "#" for line in self.v.picture()[y:y + LINE]))

    def at(self, row, before):
        """The place behind a text in that row, for the mouse."""
        return (self.left + len(SMALL.draw(before)[0]),
                self.top + row * LINE + 6)

    def black(self, row):
        """What is inverted in a row: from which dot of the text on, and how
        many."""
        self.v.settle()
        y = self.top + row * LINE
        line = [a + b for a, b in zip(self.v.picture()[y],
                                      self.v.picture()[y + LINE - 1])]
        columns = [x for x in range(self.left - MARGIN,
                                    self.left - MARGIN + 384)
                   if line[x] == "##"]
        if len(columns) < 2:        # that is the caret
            return None
        assert columns == list(range(columns[0], columns[-1] + 1)), columns
        return columns[0] - self.left, len(columns)


def width(text):
    """With the free dot at its end."""
    return len(SMALL.draw(text)[0]) + 1


def says(v, text):
    v.settle()
    return see(v, text)


def is_changed(v):
    """The dot in a title says so."""
    return says(v, "•")


def new_note(v, name="New Note"):
    choose(v, "OctoOS", "Notes")
    return Note(v, name)


def tell_form(v, text, button):
    """What the window for files would tell Notes."""
    v.click(60, 41)
    v.press("ctrl-o")
    assert place(v, "What?")
    type_text(v, text)
    answer(v, button)


def begin(v):
    start(v, FORM)
    v.click(*place(v, "OctoOS", SMALL), 2)
    v.move_to(*AWAY)
    assert place(v, "Form") == (239, 42)


def open_text(v, path):
    tell_form(v, path, "Text")
    return Note(v, path.rpartition("/")[2])


# ---- writing, and what happens to it ----------------------------------------

def test_writing_and_saving(image):
    with VM(image, args=RTC) as v:
        start(v)
        note = new_note(v)
        note.shows("")
        note.caret(0, "")
        text = "Dear Ada,\n\nthank you for your letter. It has made me glad " \
            "on a grey day, and I have read it twice.\n\tGrace"
        type_text(v, text)
        assert says(v, "• New Note")
        rows = wrap(text[:text.index("\t")])[:-1]
        assert len(rows) == 4
        note.rows(0, *rows)
        # A tab leads to the next multiple of 32 dots.
        assert see(v, "Grace", SMALL) == (note.left + 32,
                                          note.top + 4 * LINE + 2)

        # Without a name, Save asks for one. A second text has another name,
        # and each window has its own text.
        open_menu(v, "File")
        assert len(SYSTEM.find(v.picture(), "New Note")) == 2   # and its title
        assert not see(v, "New Folder")
        v.press("esc", "ctrl-n")
        second = Note(v, "New Note 2")
        type_text(v, "ab")
        v.press("ctrl-s")
        assert asks_where(v, "Save this text in", "OctoOS")
        v.press("esc", "ctrl-w")
        assert says(v, "Save changes to “New Note 2”?")
        answer(v, "Cancel")
        second.shows("ab")
        v.press("ctrl-z")
        second.shows("")
        v.press("ctrl-w")           # there is nothing in it to be lost
        assert not says(v, "New Note 2") and place(v, "• New Note")
        second = new_note(v, "New Note 2")
        v.press("ctrl-s")
        type_text(v, "empty")
        v.press("ret")
        assert says(v, "empty.txt") and not says(v, "New Note 2")
        v.press("ctrl-w")

        v.press("ctrl-s")
        v.settle()
        assert SYSTEM.find(inverted(v.picture()), "New Note.txt")
        type_text(v, "/bin/../Letter.txt")
        v.press("ret")
        note = Note(v, "Letter.txt")
        assert not is_changed(v)
        assert v.cmd("wc Letter.txt").endswith(f", {len(text)} bytes\n")

        # The question when closing: stay, save, or throw it away.
        type_text(v, ".")
        v.click(*note.box)
        assert says(v, "Save changes to “Letter.txt”?")
        v.press("esc")
        assert place(v, "• Letter.txt")
        choose(v, "System", "Shut Down")
        answer(v, "Cancel")
        assert v.alive() and place(v, "• Letter.txt")
        v.press("ctrl-w", "ret")
        assert not says(v, "Letter.txt")
        note = new_note(v)
        type_text(v, "gone")
        v.press("ctrl-w")
        answer(v, "Don't Save")
        assert not says(v, "New Note") and not says(v, "Save")

        # A new text goes into the folder in front, but not to the programs.
        v.cmd("mkdir letters")
        v.click(*place(v, "OctoOS", SMALL), 2)
        for name, folder in ("letters", "letters"), ("bin", "OctoOS"):
            v.press(name[0], "ret")
            assert place(v, name)
            new_note(v)
            v.press("x", "ctrl-s")
            assert asks_where(v, "Save this text in", folder)
            type_text(v, name + ".txt\n")
            Note(v, name + ".txt")
            v.press("ctrl-w", "ctrl-w")
        check(v)
        assert v.disk_file("/Letter.txt") == text.encode() + b"."
        assert v.disk_file("/New Note.txt") is None
        assert v.disk_file("/empty.txt") == b""
        assert v.disk_file("/letters/letters.txt") == b"x"
        assert v.disk_file("/bin.txt") == b"x"


def test_selecting(image):
    lines = LETTER.decode()
    rows = wrap(lines)
    with VM(image, args=RTC, setup=lambda v: v.put("/Ada.txt", LETTER)) as v:
        begin(v)
        note = open_text(v, "/Ada.txt")
        note.shows(lines)
        assert rows[2].endswith("behind ")

        # With the mouse over several rows: black to the edge of the window,
        # and from the other one on.
        drag(v, *note.at(0, "Dear"), *note.at(3, "the vill"))
        assert note.black(0) == (width("Dear") - 1,
                                 WIDTH + MARGIN - width("Dear") + 1)
        assert note.black(1) == note.black(2) == (-MARGIN, 384)
        assert note.black(3) == (-MARGIN, MARGIN + width("the vill"))
        assert note.black(4) is None
        assert SMALL.find(inverted(v.picture()), "thank you for your letter.")

        # Shift goes on from there, and the arrows end it at both ends.
        v.press("shift-up", "shift-end", "shift-left")
        assert note.black(3) is None
        assert note.black(2) == (-MARGIN, MARGIN + width(rows[2][:-2]))
        v.press("right")
        assert note.black(2) is None
        note.caret(2, rows[2][:-2])
        # The last letter of a wrapped row, and then the first of the next.
        v.press("right", "right")
        note.caret(3, "")
        v.press("left")
        note.caret(2, rows[2][:-1])

        # Up and down stay under the same dot, also over an empty row.
        v.press("home", "up", "up", "end", "down", "down")
        note.caret(2, "thank you")
        # After a click, that is where they come from.
        v.press("up")
        note.caret(1, "")
        v.click(*note.at(1, ""))
        v.move_to(*AWAY)
        v.press("down")
        note.caret(2, "")
        v.press("ctrl-end", "up", "end", "up", "up")
        note.caret(len(rows) - 4, rows[-4])
        v.press("ctrl-home", "up", "shift-down", "shift-down")
        assert note.black(1) == (-MARGIN, 384) and note.black(2) is None

        # A word, and a click with Shift.
        v.click(*note.at(2, "thank yo"), 2)
        v.move_to(*AWAY)
        assert note.black(2) == (width("thank ") - 1, width("you") + 1)
        v.press("ctrl-c", "end")
        v.key("shift", 1)
        v.click(*note.at(3, ""))
        v.key("shift", 0)
        v.move_to(*AWAY)
        assert note.black(2) == (width(rows[2][:-1]) - 1,
                                 WIDTH + MARGIN - width(rows[2][:-1]) + 1)
        assert note.black(3) is None

        # What is typed or pasted takes its place, in another window as well.
        v.press("ctrl-home", "shift-end")
        type_text(v, "Hi ")
        v.press("ctrl-v", "ctrl-v")
        lines = lines.replace("Dear Ada,", "Hi youyou", 1)
        note.shows(lines)
        v.press("ctrl-a", "ctrl-x")
        note.shows("")
        other = new_note(v)
        v.press("ctrl-v")
        other.shows(lines)
        other.caret(len(rows) - 1, "")

        # Undo leads back step by step, and Redo there again.
        v.press("ctrl-z")
        other.shows("")
        v.press("ctrl-w")
        note = Note(v, "• Ada.txt")
        v.press("ctrl-z", "ctrl-z")
        note.shows(lines.replace("youyou", "you"))
        v.press("ctrl-z", "ctrl-z")
        note.rows(1, *rows[1:])
        assert note.black(0) == (-MARGIN, MARGIN + width("Dear Ada,"))
        assert not is_changed(v)
        v.press("ctrl-y", "ctrl-y", "ctrl-y")
        note.shows(lines)
        choose(v, "Edit", "Undo")
        note.shows(lines.replace("youyou", "you"))
        v.press("ctrl-s")
        assert not is_changed(v)
        check(v)
        assert v.disk_file("/Ada.txt").decode() == \
            lines.replace("youyou", "you")


def test_long_texts(image):
    """Typing at the start and at the end, scrolling, and a window of another
    size, in a text as long as they can be."""
    line = "%d is the number of this line, which is only a little too wide " \
        "for one row of the window"
    long = "\n".join(line % i for i in range(13000)).encode()[:1024 * 1024]
    assert len(long) == 1024 * 1024

    def begins(new, width=WIDTH):
        """The first rows, with something new before all of them."""
        return wrap(new + "\n".join(line % i for i in range(20)), width)

    def setup(v):
        v.put("/long.txt", long[:-3])
        v.put("/longer.txt", long + b"!")
        v.put("/zero.txt", b"a text\0")

    with VM(image, args=RTC, setup=setup) as v:
        begin(v)
        for name, why in (("longer.txt", "is too long. A text can"),
                          ("zero.txt", "isn't a text."),
                          ("bin", "can't be opened."),
                          ("no.txt", "It isn't there any more.")):
            tell_form(v, "/" + name, "Text")
            assert says(v, why) and says(v, f"“{name}”"), name
            v.press("ret")
        note = open_text(v, "/long.txt")
        note.rows(0, *begins("")[:18])
        type_text(v, "ab")
        rows = begins("ab")
        note.rows(0, *rows[:18])
        v.press("ctrl-end")
        last = wrap(long[:-3].decode()[-2000:])
        note.rows(0, *last[-18:])
        type_text(v, "cd")
        assert says(v, "This text would get too long. It can")
        v.press("ret", "backspace")
        note.rows(17, last[-1])

        # The scroll bar, and dragging out of the window.
        x, y = note.size
        v.drag(x, y - 25 - LINE, x, 60)
        note.rows(0, *rows[:18])
        v.click(x, y - 14)
        v.move_to(*AWAY)
        note.rows(0, *rows[1:19])
        a, b = note.at(17, rows[18][:2])
        v.move_to(a, b)
        v.button(1)
        v.move_to(a, H - 20)
        v.wait_for(lambda: not reads(v.picture(), note.left, note.top, WIDTH,
                                     LINE, rows[1], SMALL))
        v.button(0)
        v.press("ctrl-home", "pgdn")
        note.rows(0, *rows[17:35])
        note.caret(0, "")
        v.press("pgup")
        note.rows(0, *rows[:18])

        # The rows are broken again. The one at the top stays there, or what
        # it begins with.
        v.click(x, y - 14)
        v.drag(x, y, x - 160, y - 100)
        v.move_to(*AWAY)
        height = (18 * LINE - 100) // LINE
        narrow = begins("ab", WIDTH - 160)
        assert rows[1] == "the window" and narrow[1].endswith("the window")
        note.rows(0, *narrow[1:1 + height], width=WIDTH - 160)
        v.press("ctrl-s")
        assert not is_changed(v)
        check(v)
        assert v.disk_file("/long.txt") == b"ab" + long[:-3]


def test_small_and_low_windows(image):
    lines = [f"Line {i} of a letter" for i in range(300)]

    def top():
        """The number of the first line in the window. It may be selected."""
        v.settle()
        picture = v.picture()
        if picture[note.top][note.left - 2] == "#":
            picture = inverted(picture)
        return next(i for i, line in enumerate(lines) if
                    reads(picture, note.left, note.top, 100, LINE, line,
                          SMALL))

    with VM(image, args=RTC, setup=lambda v: v.put(
            "/lines.txt", "\n".join(lines).encode())) as v:
        begin(v)
        note = open_text(v, "/lines.txt")
        # The smallest one still has some way for the thumb.
        drag(v, *note.size, 20, 30)
        note.rows(0, *lines[:7], width=100)
        x, y = note.left + 122, note.top + 20
        drag(v, x, y, x, y + 10)
        assert 50 < top() < 200
        drag(v, x, note.top + 76, x + 264, note.top + 76 + 11 * LINE)
        v.press("ctrl-home")

        # One that goes on below the screen: while the mouse is at the end of
        # that, a selection goes on, and it ends where the mouse does.
        x, y = note.box
        drag(v, x + 60, y, x + 60, y + 150)
        note = Note(v, "lines.txt")
        v.move_to(*note.at(2, ""))
        v.button(1)
        v.move_to(note.left, H - 1)
        v.wait_for(lambda: top() >= 5)
        v.move_to(*note.at(4, "Line"))
        v.button(0)
        v.move_to(*AWAY)
        assert top() < 200
        assert note.black(3) == (-MARGIN, 384)
        assert note.black(4) == (-MARGIN, MARGIN + width("Line"))
        assert note.black(5) is None

        # The row with the caret is out of the window, just above it. Nothing
        # of that is seen when the other window has its caret.
        v.press("ctrl-home", *["down"] * 16)
        v.click(note.size[0], note.top + 60)
        v.move_to(*AWAY)
        assert top() == 17
        v.wait_for(lambda: not see(v, "caret", SMALL))
        v.wait_for(lambda: see(v, "caret", SMALL))
        v.settle()
        assert not any("#" in row[note.left - MARGIN:note.left + WIDTH]
                       for row in v.picture()[note.top - TOP:note.top])

        # Where the button is let go counts, also if Notes has had no turn to
        # see how the mouse got there.
        for _ in range(8):
            v.spin()
        v.press("ctrl-home")
        v.drag(*note.at(1, ""), *note.at(3, "Line"))
        v.move_to(*AWAY)
        v.wait_for(lambda: note.black(3) ==
                   (-MARGIN, MARGIN + width("Line")))


def test_unusual_bytes_survive(image):
    """CR LF, tabs, bytes that aren't UTF-8, and no newline at the end."""
    odd = b"\xef\xbb\xbfone\r\n\ttwo \xff\xc3(\r\n\r\ncaf\xc3\xa9\r" \
          b"\xce\xa9 \xf0\x9f\x90\x99 \xe2\x82\r\n  end\x01"

    def setup(v):
        v.put("/odd.txt", odd)
        v.put("/plain.txt", b"")

    with VM(image, args=RTC, setup=setup) as v:
        begin(v)
        open_text(v, "/odd.txt")
        v.press("a", "ctrl-s")
        v.settle()
        # Over all of it and back, one key for each character: they are 33.
        v.press(*["right"] * 32, "b", *["left"] * 34, "ctrl-s")
        assert not is_changed(v)
        # Enter ends a line as the others do, and it is one character.
        v.press("ret", "c", "backspace", "backspace", "ret")
        v.press("shift-down", "ctrl-c", "ctrl-s")
        v.settle()

        # On the clipboard there are only newlines.
        open_text(v, "/plain.txt")
        v.press("ctrl-v", "ctrl-s")
        v.settle()
        Note(v, "plain.txt")
        v.press("ctrl-a", "ctrl-c", "ctrl-w")
        open_text(v, "/odd.txt")            # it is there already
        v.press("ctrl-end", "ctrl-v", "ctrl-s")
        v.settle()
        check(v)
        plain = v.disk_file("/plain.txt")
        new = v.disk_file("/odd.txt")
        assert new == b"\r\na" + odd[:-1] + b"b" + odd[-1:] + \
            plain.replace(b"\n", b"\r\n"), new
        assert plain == b"a" + odd[:odd.index(b"\r")] + b"\n", plain


def test_cancel_leaves_all_windows_open(image):
    """Also those that were asked about before, and the ones without changes
    in front of them."""
    with VM(image, args=RTC) as v:
        start(v)
        for name in "New Note", "New Note 2":
            new_note(v, name)
            type_text(v, name[-1] + " is here")
        choose(v, "OctoOS", "Paint")
        # The one that is asked about comes to the front.
        for item, *names in (("Shut Down", "New Note 2", "New Note"),
                             ("Text Screen", "New Note", "New Note 2")):
            choose(v, "System", item)
            for name, button in zip(names, ("Don't Save", "Cancel")):
                assert says(v, f"Save changes to “{name}”?")
                answer(v, button)
            Note(v, "• " + name).rows(0, name[-1] + " is here")
        for name in "New Note 2", "New Note":
            Note(v, "• " + name).rows(0, name[-1] + " is here")
            v.press("ctrl-w")
            answer(v, "Don't Save")
        assert place(v, "New Picture")         # the picture
        open_menu(v, "System")
        v.click(*place(v, "Text Screen"))
        v.wait_for(v.is_text)


# ---- when saving isn't so simple --------------------------------------------

def test_what_a_new_name_becomes(image):
    """Without spaces around it, and nobody loses the ending by typing over
    it."""
    def setup(v):
        v.put("/plain", b"one")
        v.put("/page.html", b"two")
        v.put("/Memo.txt", b"three")
        v.mtools("mmd", "::/docs")

    with VM(image, args=RTC, setup=setup) as v:
        begin(v)
        for path, *names in (
                (None, ("  Letter to Zoe", "Letter to Zoe.txt"),
                 ("docs/ann ", "ann.txt"), ("/dr. no", "dr. no.txt"),
                 ("trash", "trash.txt"), ("read.me", "read.me")),
                ("/page.html", ("more", "more.html"),
                 ("list.markdown", "list.markdown"), ("x.txt", "x.txt")),
                ("/plain", ("simple", "simple"), ("simple.txt", "simple.txt"))):
            note = open_text(v, path) if path else new_note(v)
            for typed, name in names:
                choose(v, "File", "Save As…")
                type_text(v, typed + "\n")
                Note(v, name)
                assert not says(v, "Save this text")
            v.press("ctrl-w")

        # What is there already is meant as it is, and the place of the trash
        # is for nothing else.
        open_text(v, "/plain")
        for typed, sentence in (
                ("docs", "There is a folder “docs” already."),
                ("trash", "This name belongs to the trash.")):
            choose(v, "File", "Save As…")
            type_text(v, typed + "\n")
            assert says(v, sentence)
            v.press("ret", "esc")
        # And it is written as in its directory.
        for typed, name in ("plain", "plain"), ("memo", "Memo.txt"):
            new_note(v)
            v.press("ctrl-s")
            type_text(v, typed + "\n")
            assert says(v, f"There is a file “{name}” already.")
            answer(v, "Replace")
            Note(v, name)
        check(v)
        new = {"/" + name for name in v.mtools(
            "mdir", "-b", "::/").decode().replace("::/", "").split("\n")}
        assert new >= {
            "/Letter to Zoe.txt", "/dr. no.txt", "/read.me", "/trash.txt",
            "/more.html", "/x.txt", "/simple", "/simple.txt"}, new
        assert v.disk_file("/docs/ann.txt") == b"" == v.disk_file("/plain")


def test_saving_fails(image):
    def setup(v):
        v.put("/locked.txt", b"locked")
        v.mtools("mattrib", "+r", "::/locked.txt")
        v.put("/taken.txt", b"taken")
        v.put("/full.txt", b"old")
        v.mtools("mmd", "::/docs")
        fill(v, 9000)

    with VM(image, args=RTC, setup=setup) as v:
        begin(v)
        open_text(v, "/locked.txt")
        v.press("a", "ctrl-s")
        assert says(v, "“locked.txt” couldn't be saved.")
        assert says(v, "It is protected against changes.")
        v.press("ret")
        assert place(v, "• locked.txt")

        # Another name, but not that of something else.
        choose(v, "File", "Save As…")
        type_text(v, "docs")
        v.press("ret")
        assert says(v, "There is a folder “docs” already.")
        v.press("ret", "ctrl-a")
        type_text(v, "what?")
        v.press("ret")
        assert says(v, "A name can't contain any of these:")
        v.press("ret", "ctrl-a")
        type_text(v, "nowhere/x")
        v.press("ret")
        assert says(v, "There is no folder “nowhere”.")
        v.press("ret", "ctrl-a")
        type_text(v, "TAKEN.txt")
        v.press("ret")
        assert says(v, "There is a file “taken.txt” already.")
        v.press("ret", "ctrl-a")            # Enter mustn't be the loss
        type_text(v, "/DOCS/mine.txt")
        v.press("ret")
        Note(v, "mine.txt")
        assert not is_changed(v)
        choose(v, "File", "Save As…")
        assert asks_where(v, "Save this text in", "docs")
        v.press("esc")

        # A full disk leaves the old text there, and the new one here.
        note = open_text(v, "/full.txt")
        v.press("ctrl-a")
        type_text(v, "a long text ")
        for _ in range(10):
            v.press("ctrl-a", "ctrl-c", "ctrl-v", "ctrl-v")
        v.press("ctrl-w", "ret")
        assert says(v, "“full.txt” couldn't be saved.")
        assert says(v, "The disk is full, or something is wrong")
        v.press("ret")
        note.rows(17, wrap("a long text " * 1024)[-1])
        assert v.cmd("cat full.txt") == "old"
        v.press("ctrl-a", "x", "ctrl-s")
        assert not is_changed(v)
        assert v.cmd("cat full.txt") == "x"
        check(v)
        assert v.disk_file("/docs/mine.txt") == b"alocked"
        assert v.disk_file("/taken.txt") == b"taken"


def test_what_others_do_to_a_file(image):
    def setup(v):
        v.mtools("mmd", "::/docs")
        v.put("/docs/a.txt", b"one\n")

    with VM(image, args=RTC, setup=setup) as v:
        begin(v)
        note = open_text(v, "/docs/a.txt")
        # It is open already, and names don't care about capitals.
        tell_form(v, "/DOCS/A.txt", "Text")
        assert place(v, "a.txt")

        # Somebody writes to it meanwhile.
        v.cmd("write docs/a.txt from the shell")
        v.press("x", "ctrl-s")
        assert says(v, "“a.txt” has changed on the disk since")
        v.press("ret")
        assert place(v, "• a.txt")
        assert v.cmd("cat docs/a.txt") == "from the shell\n"
        v.press("ctrl-s")
        answer(v, "Replace")
        assert not is_changed(v)
        assert v.cmd("cat docs/a.txt") == "xone\n"

        # Its folder gets another name, and then it does.
        v.cmd("mv docs papers")
        tell_form(v, "/docs:/papers", "Moved")
        v.cmd("mv papers/a.txt papers/b.txt")
        tell_form(v, "/papers/a.txt:/papers/b.txt", "Moved")
        tell_form(v, "/papers/b:/papers/c", "Moved")
        # The other window is in front of its title.
        v.click(*note.at(15, ""))
        assert place(v, "b.txt")
        v.press("ctrl-end", "y", "ctrl-s")
        assert not is_changed(v)
        assert v.cmd("cat papers/b.txt") == "xone\ny"

        # Opened again, it shows what the shell has written to it.
        v.cmd("write papers/b.txt from the shell")
        tell_form(v, "/papers/b.txt", "Text")
        note = Note(v, "b.txt")
        note.shows("from the shell\n")
        assert not is_changed(v)

        # The shell deletes it, and Save writes it again.
        v.cmd("rm papers/b.txt")
        v.wait_for(lambda: see(v, "• b.txt"))
        v.press("ctrl-s")
        assert not is_changed(v)
        assert v.cmd("cat papers/b.txt") == "from the shell\n"
        v.cmd("rm papers/b.txt")
        v.press("ctrl-w")
        assert says(v, "Save changes to “b.txt”?")
        v.press("esc", "ctrl-s")
        assert not is_changed(v)

        # Without its folder that isn't possible.
        v.cmd("mv papers other")
        v.wait_for(lambda: see(v, "• b.txt"))
        v.press("ctrl-s")
        assert says(v, "“b.txt” couldn't be saved.")
        assert says(v, "The folder isn't there any more.")
        v.press("ret")
        choose(v, "File", "Save As…")
        assert asks_where(v, "Save this text in", "OctoOS")
        v.press("esc")
        v.cmd("mv other papers")
        v.press("ctrl-s")
        assert not is_changed(v)

        # In the trash it would be lost with that.
        v.cmd("mkdir Trash")
        v.cmd("mv papers/b.txt Trash/b.txt")
        tell_form(v, "/papers/b.txt:/Trash/b.txt", "Moved")
        v.click(*note.at(15, ""))
        v.press("z", "ctrl-s")
        assert says(v, "“b.txt” is in the trash.")
        assert asks_where(v, "Save this text in", "OctoOS")
        type_text(v, "/papers/b.txt")
        v.press("ret")
        assert not is_changed(v)
        assert v.cmd("cat papers/b.txt") == "zfrom the shell\n"

        # Gone for good: now the text is only here.
        v.cmd("rm papers/b.txt")
        tell_form(v, "/papers/b.txt", "Gone")
        v.click(*note.at(15, ""))
        assert place(v, "• b.txt")
        v.press("ctrl-w")
        assert says(v, "Save changes to “b.txt”?")
        v.press("ret")
        assert asks_where(v, "Save this text in", "OctoOS")
        v.press("ret")
        assert not says(v, "b.txt")
        check(v)
        assert v.disk_file("/b.txt") == b"zfrom the shell\n"
        assert v.disk_file("/Trash/b.txt") == b"from the shell\n"


def test_a_change_in_the_same_moment(image):
    """The time of a file has steps of two seconds. Even if the clock stands
    still, and the size is the same, a change is noticed."""
    with VM(image, args=RTC, setup=lambda v: v.put("/a.txt", b"0")) as v:
        # Bit 7 of the clock's register 11 is for whoever wants to set it.
        v.monitor("stop\no /b 0x70 0x0b\no /b 0x71 0x82\ncont")
        v.cmd("write a.txt one")
        first = v.cmd("ls -l a.txt")
        begin(v)
        open_text(v, "/a.txt")
        v.cmd("write a.txt two")
        assert v.cmd("ls -l a.txt") == first
        v.press("x", "ctrl-s")
        assert says(v, "“a.txt” has changed on the disk since")
        v.press("esc", "ctrl-w")
        answer(v, "Don't Save")

        # But moving it is no change of the text.
        open_text(v, "/a.txt")
        v.cmd("mkdir box")
        v.cmd("mv a.txt box/b.txt")
        tell_form(v, "/a.txt:/box/b.txt", "Moved")
        v.click(400, 200)
        v.press("ctrl-end", "x", "ctrl-s")
        assert not is_changed(v)
        assert v.cmd("cat box/b.txt") == "two\nx"


def test_little_memory(image):
    """Small texts are no problem and big ones say so."""
    def setup(v):
        v.put("/some.txt", b"The first\n" + b"a line of text\n" * 2000)
        v.put("/long.txt", b"a long line of text\n" * 45000)

    with VM(image, args=(*RTC, *LITTLE), setup=setup) as v:
        begin(v)
        note = open_text(v, "/some.txt")
        note.rows(0, "The first", "a line of text")
        type_text(v, "Hello ")
        note.rows(0, "Hello The first", "a line of text")
        tell_form(v, "/long.txt", "Text")
        assert says(v, "“long.txt” can't be opened.") or \
            says(v, "“long.txt” needs more memory")
        v.press("ret")
        v.click(*note.at(17, ""))
        v.move_to(*AWAY)

        def paste():
            """Until there is no more room. Returns how often that went."""
            for n in range(60):
                v.press("ctrl-v")
                if says(v, "This text would get too long. It can") or \
                        says(v, "There isn't enough memory for this."):
                    v.press("ret")
                    return n
            assert False, "there was always room"

        v.press("ctrl-a", "ctrl-c")
        long = paste()
        assert long > 5
        # What is left can still be enough for a copy of all that, so another
        # text takes it. That one is much shorter.
        v.press("ctrl-n")
        assert paste() < long
        v.press("ctrl-e")
        assert place(v, "• some.txt")
        v.press("ctrl-a", "ctrl-c")
        assert says(v, "There isn't enough memory for the")
        v.press("ret", "x")
        assert says(v, "There isn't enough memory to undo")
        v.press("esc")
        assert place(v, "• some.txt")
        type_text(v, "S")
        v.press("ret")
        type_text(v, "hort")
        note.shows("Short")
        v.press("ctrl-s")
        assert not is_changed(v)
        assert "isn't saved" in v.cmd("shutdown")       # the other text
        check(v)
        assert v.disk_file("/some.txt") == b"Short"


# ---- anything at all --------------------------------------------------------

def test_random_writing(image):
    """Keys in any order, against what they should do to the text. The rows on
    the screen are those of the whole text."""
    rng = random.Random(1984)
    words = "a in the letter evening, harbour. walking \n".split(" ")
    text, at = "", 0
    with VM(image, args=RTC) as v:
        start(v)
        note = new_note(v)
        for turn in range(15):
            kind = rng.randrange(8)
            n = rng.randrange(1, 5)
            if kind < 4 and len(text) < 500:
                new = " ".join(rng.choices(words, k=n))
                type_text(v, new)
                text, at = text[:at] + new + text[at:], at + len(new)
            elif kind == 4:
                v.press(*["left"] * n)
                at = max(at - n, 0)
            elif kind == 5:
                v.press(*["backspace"] * n)
                text, at = text[:max(at - n, 0)] + text[at:], max(at - n, 0)
            elif kind == 6:
                v.press(*["delete"] * n)
                text = text[:at] + text[at + n:]
            else:
                end = rng.random() < 0.5
                v.press("ctrl-end" if end else "ctrl-home")
                at = len(text) if end else 0
            if turn % 3 == 2:
                note.shows(text)

        # All the way back, and there again.
        steps = 0
        while is_changed(v):
            v.press("ctrl-z", "ctrl-z")
            steps += 2
        note.shows("")
        v.press(*["ctrl-y"] * steps)
        note.shows(text)
        v.press("ctrl-s", "ret")
        v.settle()
        check(v)
        assert v.disk_file("/New Note.txt") == text.encode()


def test_finding(image):
    """From the caret or what is selected, around the end to the beginning.
    Blanks and line ends are all the same, also those of CR LF."""
    lines = [f"Line {i}." for i in range(60)]
    lines[2:5] = ("a Blue  whale and a red\tone, an", "other blue",
                  "WHALE. cafe café CAFÉ")
    lines[50] = "the last blue whale, aaaab"
    lines[55] = "line 57.\u00a0"         # a space that no line ends at
    text = "\r\n".join(lines).encode() + b"\r\n\xff end"

    def setup(v):
        v.mtools("mdeltree", "::/examples", "::/web")
        v.put("/notes.txt", text)
        v.put("/sums.bas", b"10 PRINT 1\n20 GOTO  10\n30 goto 20\n")

    with VM(image, args=RTC, setup=setup) as v:
        def find(word):
            v.press("ctrl-f")
            type_text(v, word + "\n")
            v.settle()

        def found(row, before, text):
            """Just this is selected, in one row and behind another text."""
            v.settle()
            return note.black(row) == (width(before) - 1, width(text) + 1) and \
                not note.black(row - 1) and not note.black(row + 1)

        start(v)
        v.click(*place(v, "OctoOS", SMALL), 2)
        x, y = place(v, "notes.txt", SMALL)
        v.click(x, y - 20, 2)
        v.move_to(*AWAY)
        note = Note(v, "notes.txt")
        find("BLUE Whale")
        assert found(2, "a ", "Blue  whale")
        v.press("ctrl-k")
        assert note.black(3)[0] == width("other ") - 1
        assert note.black(4) == (-MARGIN, MARGIN + width("WHALE"))
        # It comes into the middle.
        v.press("ctrl-k")
        assert found(9, "the last ", "blue whale")
        note.rows(8, "Line 49.")
        v.press("ctrl-k")
        assert found(2, "a ", "Blue  whale")
        # From the caret, which is behind the first one of them.
        v.click(*note.at(3, "ot"))
        v.move_to(*AWAY)
        find("blue")
        assert found(3, "other ", "blue")
        v.press("ctrl-home", "ctrl-k")
        assert found(2, "a ", "Blue")
        find("red one, an other")
        assert note.black(3) == (-MARGIN, MARGIN + width("other"))
        assert note.black(2)
        find("cafe")                    # not those with an accent
        assert found(4, "WHALE. ", "cafe")
        v.press("ctrl-k")
        assert says(v, "“cafe” is only here.")
        assert SMALL.find(inverted(v.picture()), "cafe")
        v.press("ret")
        find("aaab")
        assert found(9, "the last blue whale, a", "aaab")
        find("line 53")                 # what can be seen stays where it is
        v.settle()
        assert note.black(12) == (-MARGIN, MARGIN + width("Line 53"))
        find("aaab")
        find("no such thing")
        assert says(v, "“no such thing” isn't here.")
        v.press("ret")
        assert found(9, "the last blue whale, a", "aaab")
        # What is found can be written over.
        find("end")
        assert not is_changed(v)
        type_text(v, "End")
        # A blank at the end of the word is never half a line end.
        v.press("ctrl-end", "up", "up", "up", "up", "up", "home", "shift-end")
        v.press("ctrl-c", "ctrl-f", "ctrl-v", "ret")
        v.settle()
        assert note.black(14) == (-MARGIN, MARGIN + width("Line 57."))
        v.press("delete")
        v.press("ctrl-s", "ctrl-w")
        v.settle()

        # A program has another font.
        x, y = place(v, "sums.bas", SMALL)
        v.click(x, y - 20, 2)
        v.move_to(*AWAY)
        note = Note(v, "sums.bas")
        find("goto 1")
        row = note.black(1)
        assert row == (3 * 6 - 1, 7 * 6 + 1), row
        v.press("ctrl-w")
        check(v)
        assert v.disk_file("/notes.txt") == \
            text[:-3].replace(b"Line 57.", b"") + b"End"
