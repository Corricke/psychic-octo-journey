"""Programs in BASIC on the desktop: writing them in Notes, and the windows in
which they run."""

import re
from textwrap import wrap

from desktop import (AWAY, BAR, SMALL, SYSTEM, TERMINAL, answer, asks_where,
                     choose, inverted, is_grey, open_menu, place, reads, see,
                     start, trim, type_text)
from octo import PROMPT, VM
from test_desktop import RTC
from test_files import (click as click_icon, no_pages, pointer_in_bar, slow,
                        wait_for_work)
from test_float import NO_FPU
from test_games import heard
from test_make import ROOT
from test_notes import LINE, MARGIN, TOP
from test_paint import in_pattern, make_bmp, read_bmp
from test_storage import check, fill
from test_settings import text_screen
from test_time import speaker
from test_windows import FIRST, is_active, rows

W, H = 384, 256                 # of a new picture
EDGE = 3                        # around the text in it
ENDED = " – ended"
ENDLESS = "DO\ni = i + 1\nLOOP\n"


def is_front(v, name, picture=None):
    """Is this the whole title of the active window? Then where. This doesn't
    wait until the desktop rests."""
    picture, width = picture or v.picture(), len(SYSTEM.draw(name)[0])
    places = [(x, y) for x, y in SYSTEM.find(picture, name) if y > 20 and
              picture[y + 3][x - 14:x - 8] == "######" and
              picture[y + 3][x + width + 8:x + width + 14] == "######"]
    return places[0] if places else None


def corner(v, *names):
    """Where the inner part of the active window with one of these names
    begins. All of it has to be in the same picture."""
    found = []

    def look():
        picture = v.picture()
        for name in names:
            x, y = is_front(v, name, picture) or (0, 0)
            box = picture[y + 1].rfind(".#" + "." * 9 + "#.", 0, x)
            if box >= 0:
                found[:] = box - 7, y + 14
                return True
        return False
    v.wait_for(look, 20)
    return tuple(found)


class Text:
    """A program in the active window of Notes."""

    def __init__(self, v, name):
        self.v = v
        x, y = corner(v, name)
        self.left, self.top = x + MARGIN, y + TOP + 1

    def shows(self, *lines):
        """These are the first rows, and there is no other after them."""
        def right():
            picture = self.v.picture()
            return all(reads(picture, self.left, self.top + i * LINE, 380, 10,
                             line, TERMINAL)
                       for i, line in enumerate([*lines, ""]))
        self.v.wait_for(right)

    def selected(self, row, line):
        """That line is white on black, and it only."""
        def right():
            picture = inverted(self.v.picture())
            return TERMINAL.find(picture, line) == \
                [(self.left, self.top + row * LINE)]
        self.v.wait_for(right)


class Program:
    """The window in which one runs, active now."""

    def __init__(self, v, name):
        self.v = v
        self.left, self.top = corner(v, name, name + ENDED)

    def says(self, *lines, first=0):
        """These are the rows of text from this one on. A caret at the end
        doesn't count."""
        def right():
            picture = self.v.picture()
            return all(reads(picture, self.left + EDGE,
                             self.top + EDGE + (first + i) * 10, 379, 10,
                             line, TERMINAL)
                       for i, line in enumerate(lines))
        self.v.wait_for(right, 20)

    def mistake(self, row, line):
        """White on black in that row, from edge to edge."""
        def right():
            y = self.top + EDGE + row * 10
            rows = [r[self.left:self.left + W]
                    for r in self.v.picture()[y:y + 10]]
            return {r[:EDGE] + r[-EDGE:] for r in rows} == {"######"} and \
                trim(inverted(rows)) == trim(TERMINAL.draw(line))
        self.v.wait_for(right)

    def at(self, x, y):
        return self.left + x, self.top + y

    def dots(self, w=W, h=H):
        """The picture. The pointer isn't over it, or doesn't matter."""
        return [row[self.left:self.left + w]
                for row in self.v.picture()[self.top:self.top + h]]


def put(v, *programs, folder=""):
    for name, text in programs:
        v.put(f"{folder}/{name}.bas", text.encode())


def open_program(v, name):
    """From the window with the disk's files, which is active."""
    click_icon(v, name + ".bas", 2)
    return Text(v, name + ".bas")


def find_now(v, text, font=SYSTEM):
    """Where a text is, while a program never lets the desktop rest. What is
    above it can be on the screen a little earlier."""
    places = []
    v.wait_for(lambda: places.extend(font.find(v.picture(), text)) or places)
    return places[0]


def place_now(v, text):
    x, y = find_now(v, text)
    return x + 5, y + 6


def run(v, name):
    """Run what is in the active window. A program without end never lets the
    desktop rest, so nothing here waits for that."""
    v.press("ctrl-g")
    return Program(v, name)


def bring(v, name):
    """To the front, by the Windows menu. The names of others can begin with
    this one."""
    open_menu(v, "Windows")
    picture, width = v.picture(), len(SYSTEM.draw(name)[0])
    x, y = next((x, y) for x, y in SYSTEM.find(picture, name) if y > 50 and
                "#" not in "".join(row[x + width:x + width + 9]
                                   for row in picture[y:y + 12]))
    v.click(x + 5, y + 6)
    v.move_to(*AWAY)
    v.wait_for(lambda: is_front(v, name))


def ended(v, name, rests=True):
    """Its title says so, and all below that is drawn, too. If another program
    goes on, the desktop never rests."""
    v.wait_for(lambda: SYSTEM.find(v.picture(), name + ENDED), 30)
    if rests:
        v.settle()


def close(v, times=1):
    """The windows in front."""
    v.press(*["ctrl-w"] * times)
    v.settle()


# ---- writing ----------------------------------------------------------------

def test_from_the_menu_to_the_disk(image):
    with VM(image, args=RTC) as v:
        start(v)
        choose(v, "OctoOS", "BASIC")
        note = Text(v, "New Program")
        v.press("ctrl-g")                       # there is nothing to be run
        v.settle()
        assert is_active(v, "New Program")
        # A new line begins like the one before.
        type_text(v, 'for i = 1 to 3\n  print i;\nprint "x"\n')
        v.press("backspace", "backspace")
        type_text(v, "next\n")
        written = ["for i = 1 to 3", "  print i;", '  print "x"']
        note.shows(*written, "next")
        # But only with those in front of the caret.
        v.press("up", "up", "home", "right", "ret")
        note.shows(*written[:2], "", *written[2:], "next")
        assert see(v, 'print "x"', TERMINAL) == \
            (note.left + 2 * 6, note.top + 3 * LINE)
        v.press("ctrl-z")
        note.shows(*written, "next")
        v.press("ctrl-end", "ctrl-z")
        note.shows(*written)
        v.press("ctrl-y")
        note.shows(*written, "next")
        run(v, "New Program").says("1x", "2x", "3x", "")
        ended(v, "New Program")

        v.press("ctrl-e", "ctrl-s")
        assert asks_where(v, "Save this program in", "OctoOS")
        type_text(v, "count\n")
        v.wait_for(lambda: is_active(v, "count.bas"))
        # Its window has the new name at once.
        open_menu(v, "Windows")
        assert rows(v, *FIRST, "✓count.bas", "count" + ENDED)
        v.press("esc")
        # What is in the window runs, saved or not.
        v.press("up", "end")
        type_text(v, ": print 7")
        run(v, "count").says("1x", "2x", "3x", "7")
        ended(v, "count")

        # From its own window, it runs the newest text.
        v.press("ctrl-e")
        type_text(v, "; 8")
        v.press("ctrl-e")
        run(v, "count").says("1x", "2x", "3x", "78")
        ended(v, "count")
        # Without that window as well: the one that it had.
        v.press("ctrl-e", "ctrl-w")
        answer(v, "Don't Save")
        v.settle()
        assert not see(v, "count.bas") and is_active(v, "count" + ENDED)
        run(v, "count").says("1x", "2x", "3x", "78")
        ended(v, "count")

        # Opened again, the text belongs to the same window, also for Run
        # from there.
        click_icon(v, "OctoOS", 2)
        open_program(v, "count").shows(*written, "next")
        v.press("ctrl-end")
        type_text(v, "print 9")
        bring(v, "count" + ENDED)
        run(v, "count").says("1x", "2x", "3x", "9")
        ended(v, "count")
        bring(v, "• count.bas")
        v.press("ctrl-z", "ctrl-z")
        v.wait_for(lambda: is_front(v, "count.bas"))
        run(v, "count").says("1x", "2x", "3x", "")
        ended(v, "count")
        open_menu(v, "Windows")
        assert rows(v, *FIRST, "✓count" + ENDED, "OctoOS", "count.bas")
        v.press("esc")
        text_screen(v)
        v.poweroff()
        assert v.disk_file("/count.bas") == \
            b'for i = 1 to 3\n  print i;\n  print "x"\nnext\n'


def test_the_name_says_what_it_is(image):
    """A program is a text with a name that ends in .bas, and no other."""
    def setup(v):
        v.put("/letter.txt", b"Dear Ada,\n")
        put(v, ("small", "PRINT 1\n"))

    with VM(image, args=RTC, setup=setup) as v:
        start(v)
        click_icon(v, "OctoOS", 2)
        click_icon(v, "small.bas")
        v.press("ctrl-i")
        assert place(v, "Kind: program in BASIC")
        v.press("ret")
        note = open_program(v, "small")
        note.shows("PRINT 1")
        open_menu(v, "File")
        assert see(v, "Run")
        v.press("esc")

        def save_as(name):
            choose(v, "File", "Save As…")
            type_text(v, name + "\n")
            v.settle()
        save_as("plain.txt")
        v.wait_for(lambda: SMALL.find(v.picture(), "PRINT 1"))
        assert not TERMINAL.find(v.picture(), "PRINT 1")
        v.press("ctrl-g")
        v.settle()
        assert is_active(v, "plain.txt")
        choose(v, "File", "Save As…")
        assert asks_where(v, "Save this text in", "OctoOS")
        type_text(v, "/examples/again.BAS\n")
        Text(v, "again.BAS").shows("PRINT 1")
        # Another name from elsewhere does the same.
        run(v, "again").says("1")
        ended(v, "again")
        close(v, 2)
        click_icon(v, "letter.txt", 2)
        v.wait_for(lambda: SMALL.find(v.picture(), "Dear Ada,"))
        v.press("ctrl-a")
        type_text(v, "print 5")
        v.press("ctrl-s", "ctrl-e")
        v.wait_for(lambda: is_front(v, "OctoOS"))
        click_icon(v, "letter.txt")
        v.press("ctrl-r", "ctrl-a")
        type_text(v, "sum.bas\n")
        bring(v, "sum.bas")
        v.wait_for(lambda: TERMINAL.find(v.picture(), "print 5"))
        run(v, "sum").says("5")


def test_the_next_program(image):
    """New makes a program where one is in front, and in a folder Run opens
    and runs one."""
    def setup(v):
        v.mtools("mmd", "::/mine")
        put(v, ("one", 'PRINT "one"\n'), ("wrong", "PRINT 1\nNEXT\n"),
            ("empty", ""), folder="/mine")
        v.put("/mine/letter.txt", b"Dear Ada,\n")

    with VM(image, args=RTC, setup=setup) as v:
        start(v)
        click_icon(v, "OctoOS", 2)
        click_icon(v, "mine", 2)
        # Nothing, a text or two things can't be run.
        for names in "", "l", "lo":
            for name in names[:1]:
                v.press(name)
            if names[1:]:
                v.key("shift", 1)
                click_icon(v, "one.bas")
                v.key("shift", 0)
            open_menu(v, "File")
            x, y = see(v, "New Folder")
            assert is_grey(v.picture(), x, y + 6 * 16, 120, 12), names
            v.press("esc", "ctrl-g")
            v.settle()
            assert is_active(v, "mine")
        click_icon(v, "one.bas")
        choose(v, "File", "Run")
        ended(v, "one")
        Program(v, "one").says("one")
        # Once more: it is the same window.
        bring(v, "mine")
        v.press("o")
        run(v, "one").says("one")
        ended(v, "one")
        open_menu(v, "Windows")
        assert rows(v, *FIRST, "OctoOS", "mine", "one.bas", "✓one" + ENDED)
        v.press("esc")

        # The next one, from the program's window and from that of a text.
        open_menu(v, "File")
        item = see(v, "New Program")
        assert item
        v.press("esc", "ctrl-n")
        type_text(v, "print 2")
        Text(v, "• New Program").shows("print 2")
        run(v, "New Program").says("2")
        ended(v, "New Program")
        v.press("ctrl-e")
        bring(v, "• New Program")
        open_menu(v, "File")
        assert item in SYSTEM.find(v.picture(), "New Program")
        v.press("esc", "ctrl-n")
        type_text(v, "print 3")
        run(v, "New Program 2").says("3")
        bring(v, "• New Program 2")
        # A text is followed by a text.
        choose(v, "File", "Save As…")
        type_text(v, "/words.txt\n")
        v.wait_for(lambda: is_front(v, "words.txt"))
        open_menu(v, "File")
        assert see(v, "New Note")
        v.press("esc", "ctrl-n")
        type_text(v, "print 4")
        v.wait_for(lambda: SMALL.find(v.picture(), "print 4"))

        # What is wrong is shown in the text, as with Run from there.
        bring(v, "mine")
        v.press("w", "ctrl-g")
        assert place(v, "Line 2: there is no FOR for this NEXT.")
        v.press("ret")
        Text(v, "wrong.bas").selected(1, "NEXT")
        # There is nothing to be run in this one.
        bring(v, "mine")
        v.press("e", "ctrl-g")
        v.settle()
        assert is_active(v, "empty.bas")


# ---- mistakes ---------------------------------------------------------------

def test_mistakes(image):
    programs = [
        ("early", 'PRINT "x"\nPRNIT 5\n'),
        ("late", 'PRINT "a"; "b"\nPAUSE 0.3\nPRINT 1/0\nPRINT\n'),
        ("busy", 'PRINT "go"\nDO: PAUSE 0.02: LOOP UNTIL MOUSEX = WIDTH - 1\n'
         'PRINT 1/0: PRINT "much more behind it"\nPRINT\n'),
        ("other", 'INPUT a$\nPRINT 1/0\n'),
        ("text", 'a = 1\nname = "Ada, countess of Lovelace"\n'),
        ("long", 'LOCATE 25, 1\nPRINT "at the foot"\nPICTURE "' +
         "a very long name " * 5 + 'for it.bmp", 1, 1\n'),
        ("form", "BOX 10, 10, 50\n"),
        ("place", 'PICTURE "photos/tree.bmp", 1, 1\n'),
        # The program's share is 1 MB, however much there is.
        ("huge", "DIM a(100000)\nDIM b(150000)\n")]
    def setup(v):
        v.mtools("mmd", "::/mine")
        put(v, *programs, folder="/mine")

    with VM(image, args=RTC, setup=setup) as v:
        start(v)
        click_icon(v, "OctoOS", 2)
        click_icon(v, "mine", 2)
        # Before it runs: there is no window for it.
        note = open_program(v, "early")
        v.press("ctrl-g")
        assert place(v, "Line 2: PRNIT isn't known.")
        note.selected(1, "PRNIT 5")             # nothing covers it
        v.press("ret")
        note.selected(1, "PRNIT 5")
        assert is_active(v, "early.bas")
        type_text(v, "print 5")
        run(v, "early").says("x", "5", "")
        ended(v, "early")
        # In the window of a program that ran, Run tells it in the text.
        v.press("ctrl-e", "ctrl-a")
        type_text(v, "NEXT")
        bring(v, "early" + ENDED)
        v.press("ctrl-g")
        assert place(v, "Line 1: there is no FOR for this NEXT.")
        v.press("ret")
        note.selected(0, "NEXT")
        v.wait_for(lambda: is_front(v, "• early.bas"))
        v.press("ctrl-w")
        answer(v, "Don't Save")
        close(v)

        # While it runs: in the picture, and the text stays behind it.
        note = open_program(v, "late")
        program = run(v, "late")
        ended(v, "late")
        program.says("ab")
        program.mistake(1, "Line 3: 1 / 0 has no result.")
        assert is_active(v, "late" + ENDED)
        bring(v, "late.bas")
        note.selected(2, "PRINT 1/0")
        close(v, 2)

        # If somebody is writing there just now, the line isn't selected, or
        # the next letter would replace it. It is when that is over.
        note = open_program(v, "busy")
        run(v, "busy").says("go")
        v.press("ctrl-e", "ctrl-end")
        v.move_to(500, 200)
        v.settle(10)                    # it looks every 2 ticks: it has ended
        v.press("x", "backspace")
        lines = programs[2][1].splitlines()
        note.shows(*lines)
        bring(v, "busy" + ENDED)
        bring(v, "• busy.bas")
        note.selected(2, lines[2])
        v.press("ctrl-w")
        answer(v, "Don't Save")
        close(v)

        # If the text isn't what ran, nobody knows which line it was.
        open_program(v, "other")
        program = run(v, "other")
        program.says("?")
        v.press("ctrl-e", "ret")
        bring(v, "other")
        type_text(v, "x\n")
        ended(v, "other")
        program.mistake(1, "Line 2: 1 / 0 has no result.")
        bring(v, "• other.bas")
        Text(v, "• other.bas").shows("", "INPUT a$", "PRINT 1/0")
        v.press("ctrl-w")
        answer(v, "Don't Save")
        close(v)

        open_program(v, "text")
        v.press("ctrl-g")
        assert place(v, "Line 2: name is for a number. The")
        v.press("ret")
        close(v)

        # A long one, below the last line.
        open_program(v, "long")
        program = run(v, "long")
        ended(v, "long")
        program.says("at the foot", first=22)
        program.mistake(23, "Line 3: there is no file a very long name a "
                        "very long name a")
        program.mistake(24, "very long name a very long name a very long name "
                        "for it.bmp.")
        close(v, 2)

        # What it should look like isn't broken in the middle.
        open_program(v, "form")
        v.press("ctrl-g")
        assert place(v, "Line 1: something is missing:")
        assert place(v, "BOX x, y, w, h")
        v.press("ret")
        close(v)
        for name, line in (
                ("place", "Line 1: there is no file photos/tree.bmp."),
                ("huge", "Line 2: there isn't enough memory for the array "
                 "b.")):
            open_program(v, name)
            program = run(v, name)
            ended(v, name)
            program.mistake(0, line)
            close(v, 2)


# ---- text and keys ----------------------------------------------------------

def test_typing(image):
    programs = [
        ("ask", 'INPUT "Name"; n$\nINPUT "How many? ", a, b\n'
         'PRINT n$; a + b\nk$ = INKEY$: PRINT "<"; k$; ">"\n'
         'FOR i = 1 TO 20: PRINT "line"; i: NEXT\nINPUT "", l$\n'
         'PRINT LEN(l$); RIGHT$(l$, 2)\n'),
        ("keys", 'DO\n  k$ = INKEY$\n  IF k$ <> "" THEN PRINT k$; " ";\n'
         '  PAUSE 0.02\nLOOP UNTIL k$ = "q"\n'
         'DO: PAUSE 0.02: LOOP UNTIL MOUSEX > 300\nINPUT "Now: ", a$\n'
         'PRINT "["; a$; "]"\n'),
        ("count", "INPUT a$: PRINT LEN(a$)"),
        ("small", 'WINDOW 64, 64\nDO\n  INPUT a$\n  PRINT LEN(a$)\n'
         'LOOP UNTIL a$ = ""'),
        # The same in one piece and in many.
        ("lines", 'FOR i = 1 TO 80\n  a$ = a$ + STR$(i * i) + CHR$(10)\nNEXT\n'
         'FILLBOX 0, 0, 384, 256: PRINT a$;: one = dots()\n'
         'FILLBOX 0, 0, 384, 256: FOR i = 1 TO 80: PRINT i * i: NEXT\n'
         'PRINT dots() = one; one > 0\nFUNCTION dots()\n  LOCAL x, y, n\n'
         '  FOR x = 0 TO 40\n    FOR y = 0 TO 255\n'
         '      n = n + POINT(x, y) * (x * 256 + y)\n    NEXT\n  NEXT\n'
         '  RETURN n\nEND FUNCTION\n'),
        # Nor does it matter if there are no ends of lines in it.
        ("wide", 'FOR i = 1 TO 900\n  a$ = a$ + STR$(i) + "é"\nNEXT\n'
         'PRINT "x";: PRINT a$;: one = dots()\n'
         'CLS: PRINT "x";: FOR i = 1 TO 900: PRINT i; "é";: NEXT\n'
         'two = dots()\n'
         'CLS: PRINT: PRINT: PRINT two = one; one > 0\nFUNCTION dots()\n'
         '  LOCAL x, y, n\n  FOR x = 0 TO 383 STEP 2\n'
         '    FOR y = 0 TO 255\n      n = n + POINT(x, y) * (x * 256 + y)\n'
         '    NEXT\n  NEXT\n  RETURN n\nEND FUNCTION\n')]

    def setup(v):
        no_pages(v)
        put(v, *programs)

    with VM(image, args=RTC, setup=setup) as v:
        start(v)
        click_icon(v, "OctoOS", 2)
        open_program(v, "ask")
        program = run(v, "ask")
        program.says("Name?")
        type_text(v, "Adz")
        v.press("backspace", "left", "esc")     # only the first one counts
        type_text(v, "a\n")
        program.says("Name? Ada", "How many?")
        # What isn't right is asked again. Typed ahead, it isn't lost.
        type_text(v, "many\n4, 5\n")
        # So much has been printed that the picture has moved up. Nothing of
        # the line above is left.
        program.says("This isn't a number. Please try again.",
                     "How many? 4, 5", "Ada9", "<>", "line1")
        program.says("line18", "line19", "line20", first=21)
        assert {*program.dots()[:EDGE]} == {"." * W}
        # The line goes on in the next row, and moves it as well.
        type_text(v, "a" * 60 + "bcdefg")
        program.says("line19", "line20", "a" * 60 + "bcd", "efg", first=21)
        v.press(*["backspace"] * 5)
        program.says("line19", "line20", "a" * 60 + "b", "", first=21)
        type_text(v, "x\n")
        ended(v, "ask")
        program.says("a" * 60 + "bx", "62bx", first=23)
        close(v, 2)

        # One by one, with those of the menus left out.
        open_program(v, "keys")
        program = run(v, "keys")
        v.press("a", "up", "left", "ret", "esc", "backspace", "ctrl-c",
                "shift-b", "home", "pgdn", "delete", "tab")
        program.says("a UP LEFT ENTER ESC BACKSPACE B HOME PAGEDOWN DELETE "
                     "TAB")
        # What was typed for that isn't in the line for the question.
        v.press("q", "y", "ret", "z")
        v.move_to(*program.at(350, 200))
        v.wait_for(lambda: TERMINAL.find(v.picture(), "Now:"))
        type_text(v, "w\n")
        ended(v, "keys")
        assert TERMINAL.find(v.picture(), "[w]")
        close(v, 2)

        # Only so much that all of it can be seen: 9 letters in 4 rows.
        open_program(v, "small")
        v.press("ctrl-g")
        v.settle()
        x, y = TERMINAL.find(v.picture(), "?")[0]
        type_text(v, "0123456789" * 5 + "\n")
        v.wait_for(lambda: TERMINAL.find(v.picture(), "36") ==
                   [(x, y + 40 - 10)])
        v.press("ret")
        v.settle()
        close(v, 2)

        # Otherwise 250 letters, not bytes: an € has three.
        v.cmd("keys de")
        open_program(v, "count")
        program = run(v, "count")
        program.says("?")
        v.press(*["alt_r-e"] * 90, "ret")
        program.says("90", first=2)
        close(v, 2)
        v.cmd("keys us")

        open_program(v, "lines")
        program = run(v, "lines")
        ended(v, "lines")
        program.says("6241", "6400", "-1-1", first=22)
        close(v, 2)
        open_program(v, "wide")
        run(v, "wide").says("-1-1", first=2)


def test_tables(image):
    """Columns are straight, also below a row that was full. TAB counts in the
    row where the last letter is."""
    text = """FOR i = 1 TO 9: PRINT i,: NEXT: PRINT
PRINT "a", "b", "c", STRING$(15, "d"), "e"
PRINT STRING$(70, "="); TAB(10); CHR$(7); "x", "y"
LOCATE 9, 99: PRINT "1", "2"
INPUT "", a$
WINDOW 480, 300: PRINT 1, 2, 3, 4, 5, 6
"""
    with VM(image, args=RTC, setup=lambda v: put(v, ("table", text))) as v:
        start(v)
        click_icon(v, "OctoOS", 2)
        open_program(v, "table")
        program = run(v, "table")
        gap = 15 * " "
        program.says(
            f"1{gap}2{gap}3{gap}4", f"5{gap}6{gap}7{gap}8", "9",
            f"a{gap}b{gap}c{gap}" + 15 * "d", "e", 63 * "=",
            "=======  x      y", "", 62 * " " + "1", "2")
        v.press("ret")
        ended(v, "table")
        assert TERMINAL.find(v.picture(), f"1{gap}2{gap}3{gap}4{gap}5")
        x, y = TERMINAL.find(v.picture(), "1")[0]
        assert (x, y + 10) in TERMINAL.find(v.picture(), "6")


# ---- the picture ------------------------------------------------------------

def test_drawing(image):
    """Dot by dot, with a picture that is painted here in the same way."""
    text = """COLOR 5: FILLBOX 200, 20, 100, 50
COLOR 1: BOX 200, 20, 100, 50
PEN 3: BOX 310, 20, 40, 30: LINE 200, 90, 300, 90
COLOR 13: LINE 200, 100, 300, 100: OVAL 210, 110, 11, 9
COLOR 0: FILLBOX 220, 30, 10, 10: TEXT 260, 40, "in white"
COLOR 9: PAINT 320, 30
COLOR 1: FILLOVAL -10, 250, 20, 20: FILLBOX 380, 0, 9, 9
TEXT 20, 200, "Small": TEXT 20, 215, "Large", 1
PICTURE "tree.bmp", 100, 200: PICTURE "/there/on.bmp", 370, 250
PICTURE "tree.bmp", 150, 201
LOCATE 20, 10: PRINT "on it"
PRINT POINT(201, 25); POINT(200, 25); WIDTH; HEIGHT
' What is white in a picture leaves the ground as it is, and with COLOR 0 the
' black dots are white.
PICTURE "tree.bmp", 240, 30
COLOR 0: PICTURE "tree.bmp", 100, 200: PICTURE "tree.bmp", 330, 25
"""
    def tree(x, y):
        return int((x * y) % 5 != 0)

    def setup(v):
        v.mtools("mmd", "::/there")
        put(v, ("draw", text), ("sizes", """WINDOW 100, 80
FILLBOX 0, 0, 100, 80: INPUT "", a$
WINDOW 480, 300
BOX 0, 0, 480, 300: INPUT "", a$
CLS: PRINT "1": PRINT "2": PRINT "3"
LINE 0, 299, 479, 299: LOCATE 99, 99: PRINT "xy";
INPUT "", a$: WINDOW 384, 256
"""), folder="/there")
        v.put("/there/tree.bmp", make_bmp(40, 30, 1, tree, (0, 0xFFFFFF)))
        v.put("/there/on.bmp", make_bmp(40, 30, 1, lambda x, y: 0,
                                        (0, 0xFFFFFF)))

    want = [["."] * W for _ in range(H)]

    def fill(x, y, w, h, color):
        for j in range(max(y, 0), min(y + h, H)):
            for i in range(max(x, 0), min(x + w, W)):
                want[j][i] = ".#"[in_pattern(color, i, j)]

    def box(x, y, w, h, pen, color=1):
        fill(x, y, w, pen, color)
        fill(x, y + h - pen, w, pen, color)
        fill(x, y, pen, h, color)
        fill(x + w - pen, y, pen, h, color)

    def write(x, y, line, font, dot="#"):
        for j, row in enumerate(font.draw(line)):
            for i, c in enumerate(row):
                if c == "#":
                    want[y + j][x + i] = dot

    with VM(image, args=RTC, setup=setup) as v:
        start(v)
        click_icon(v, "OctoOS", 2)
        click_icon(v, "there", 2)
        open_program(v, "draw")
        program = run(v, "draw")
        ended(v, "draw")
        fill(200, 20, 100, 50, 5)
        box(200, 20, 100, 50, 1)
        box(310, 20, 40, 30, 3)
        fill(199, 89, 103, 3, 1)
        fill(199, 99, 103, 3, 13)
        fill(220, 30, 10, 10, 0)
        write(260, 42, "in white", SMALL, ".")
        fill(313, 23, 34, 24, 9)
        fill(380, 0, 9, 9, 1)
        write(20, 202, "Small", SMALL)
        write(20, 218, "Large", SYSTEM)
        for y in range(30):
            for x in range(40):
                want[201 + y][150 + x] = "#."[tree(x, y)]
                if not tree(x, y):
                    want[30 + y][240 + x] = "#"
                    want[25 + y][330 + x] = "."
        fill(370, 250, 14, 6, 1)
        fill(EDGE + 9 * 6, EDGE + 190, 30, 10, 0)
        write(EDGE + 9 * 6, EDGE + 190, "on it", TERMINAL)
        fill(EDGE, EDGE + 200, 48, 10, 0)
        write(EDGE, EDGE + 200, "01384256", TERMINAL)
        got = program.dots()
        # The two round ones are looked at with their outline only.
        assert trim(row[210:221] for row in got[110:119])[0].strip(".")
        assert got[255][:8] == "#" * 8 and got[250][:8] != "#" * 8
        for rows in want, got:
            for y in range(H):
                line = list(rows[y])
                if 110 <= y < 119:
                    line[210:221] = "." * 11
                if y >= 250:
                    line[:10] = "." * 10
                rows[y] = "".join(line)
        assert [y for y in range(H) if want[y] != got[y]] == []

        # For Paint, and from there to the disk.
        v.press("ctrl-c")
        choose(v, "OctoOS", "Paint")
        v.press("ctrl-v", "ctrl-s")
        v.settle()
        type_text(v, "/copy\n")
        v.settle()
        close(v, 3)

        # Other sizes, always on the screen as a whole.
        open_program(v, "sizes")
        v.press("ctrl-g")
        v.settle()
        # Black from the frame to the shadow, in all its rows and those of the
        # frame above and below them.
        rows = [row[57:57 + 103] for row in v.picture()[60:200]]
        assert rows.count("#" * 103) == 80 + 2
        v.press("ret")
        v.move_to(300, BAR)                     # it reaches down to the foot
        v.settle()
        program = Program(v, "sizes")
        rows = program.dots(480, 300)
        assert program.left + 480 < 512 and program.top + 300 < 342
        assert rows[0] == rows[299] == "#" * 480 and \
            {row[0] + row[479] for row in rows} == {"##"} and \
            {row[100] for row in rows[1:299]} == {"."}
        v.press("ret")
        # The end of a line behind the last place moves the picture up, once.
        program.says("3", first=1)

        def moved():
            rows = program.dots(480, 300)
            return rows[289][20:] == "#" * 460 and rows[299] == "." * 480
        v.wait_for(moved)
        v.press("ret")
        ended(v, "sizes")
        assert Program(v, "sizes").left > 0
        close(v, 4)
        text_screen(v)
        check(v)
        assert read_bmp(v.disk_file("/copy.bmp"))[:110] == want[:110]


# ---- the mouse --------------------------------------------------------------

def test_the_mouse(image):
    text = """DO
  x = MOUSEX: y = MOUSEY: b = MOUSEB
  LOCATE 1, 1: PRINT x; " "; y; " "; b; "    "
  n = n + b
  IF b THEN LOCATE 2, 1: PRINT "at"; x; " "; y; "    "
  LOCATE 3, 1: PRINT "in all"; SGN(n)
  PAUSE 0.02
LOOP
"""
    slow = """PRINT "wait"
DO: PAUSE 0.02: LOOP WHILE INKEY$ = ""
PRINT MOUSEB; MOUSEB
"""
    little = 'WINDOW 200, 80: PRINT "hi": DO: PAUSE 0.02: LOOP'
    with VM(image, args=RTC, setup=lambda v: put(
            v, ("mouse", text), ("slow", slow), ("little", little))) as v:
        start(v)
        click_icon(v, "OctoOS", 2)
        open_program(v, "mouse")
        program = run(v, "mouse")
        v.move_to(*program.at(100, 90))
        program.says("100 90 0", "", "in all0")
        # Outside, it is at the edge.
        v.move_to(*program.at(-50, 262))
        program.says("0 255 0")
        v.move_to(*program.at(200, 100))
        v.button(1)
        program.says("200 100 1", "at200 100")
        v.move_to(*program.at(210, 105))
        program.says("210 105 1", "at210 105")
        v.button(0)
        program.says("210 105 0", "at210 105")
        # A click on the title isn't one for the program, nor one that only
        # brings it to the front.
        v.press("ctrl-g")
        ended(v, "mouse")
        program = run(v, "mouse")
        program.says("210 105 0", "", "in all0")
        v.move_to(*program.at(150, -17))
        v.button(1)
        program.says("150 0 0", "", "in all0")
        v.button(0)
        v.press("ctrl-e")
        v.click(*program.at(150, 250))
        v.move_to(*program.at(120, 100))
        program.says("120 100 0", "", "in all0")
        close(v, 2)

        # One that is over before the program looks isn't lost, and counts
        # once.
        open_program(v, "slow")
        program = run(v, "slow")
        program.says("wait")
        v.click(*program.at(50, 50))
        v.press("spc")
        ended(v, "slow")
        program.says("wait", "10")
        close(v, 2)

        # A small window stays where it was put when its program runs again.
        open_program(v, "little")
        program = run(v, "little")
        v.wait_for(lambda: TERMINAL.find(v.picture(), "hi"))
        v.drag(*program.at(60, -10), *program.at(210, 110))
        v.move_to(*AWAY)
        for _ in range(2):
            moved = Program(v, "little")
            assert (moved.left, moved.top) == program.at(150, 120)
            v.press("ctrl-g")
            ended(v, "little")
            v.press("ctrl-g")
            v.wait_for(lambda: is_front(v, "little") and
                       TERMINAL.find(v.picture(), "hi"))


# ---- time -------------------------------------------------------------------

def test_only_complete_pictures(image):
    """What is drawn before a PAUSE is seen as a whole, and neither with a
    tone nor right after a long PAUSE only in part."""
    programs = [
        ("tone", "DO: CLS: SOUND 440, 0.05: FILLBOX 0, 0, 384, 256\n"
         "PAUSE 0.02: LOOP"),
        ("wait", "DO: CLS: t = TIMER: WHILE TIMER - t < 0.05: WEND\n"
         "FILLBOX 0, 0, 384, 256: PAUSE 0.1: LOOP")]
    with VM(image, args=RTC, setup=lambda v: put(v, *programs)) as v:
        start(v)
        click_icon(v, "OctoOS", 2)
        for name, _ in programs:
            open_program(v, name)
            program = run(v, name)

            def black():
                """Often enough that chance can't be the reason. But if the
                machine stands still meanwhile, a part may be seen, as a tenth
                of a second has gone."""
                return all(row == "#" * 100 for _ in range(40)
                           for row in program.dots(100, 100))
            v.wait_for(black, 60)
            v.press("ctrl-w", "ctrl-w")
            v.wait_for(lambda: is_front(v, "OctoOS"))


def test_short_pauses(image):
    """Without anything else to do, a pause isn't longer than it should be:
    many short ones are over before a few long ones. If only the clock let the
    desktop look, that is every half a second, they wouldn't be."""
    begin = "DO UNTIL MOUSEX > 300: PAUSE 0.02: LOOP\n"
    programs = [
        ("many", begin + "FOR i = 1 TO 50: PAUSE 0.02: NEXT\nSOUND 440\n"
         "INPUT a$"),
        ("few", begin + "FOR i = 1 TO 8: PAUSE 1: NEXT")]
    with VM(image, args=RTC, setup=lambda v: put(v, *programs)) as v:
        start(v)
        click_icon(v, "OctoOS", 2)
        for name, _ in programs:
            open_program(v, name)
            run(v, name)
            v.click(478, 50, 2)
            v.wait_for(lambda: is_front(v, "OctoOS"))
        v.move_to(5, 330)
        v.move_to(500, 200)
        v.wait_for(lambda: speaker(v), 60)
        open_menu(v, "Windows")
        assert see(v, "few.bas") and not see(v, "few" + ENDED)


# ---- several at once --------------------------------------------------------

def test_an_endless_loop_disturbs_nobody(image):
    programs = [
        ("endless", 'PRINT "here"\n' + ENDLESS),
        ("count", "DO\ni = i + 1\nLOCATE 1, 1: PRINT i\nPAUSE 0.02\nLOOP"),
        ("short", "DO: PAUSE 0.02: LOOP UNTIL MOUSEX > 300\n"
         "LOCATE 20, 1: PRINT 5\n")]
    with VM(image, args=RTC, setup=lambda v: put(v, *programs)) as v:
        start(v)
        click_icon(v, "OctoOS", 2)
        open_program(v, "endless")
        first = run(v, "endless")
        first.says("here")                      # it is shown without a pause
        # Two of them, and one that has to go on meanwhile.
        v.click(478, 50, 2)
        v.wait_for(lambda: is_front(v, "OctoOS"))
        x, y = find_now(v, "count.bas", SMALL)
        v.click(x + 20, y - 15, 2)
        v.wait_for(lambda: is_front(v, "count.bas"))
        second = run(v, "count")

        def number():
            return trim(row[EDGE:100] for row in
                        second.dots(100, EDGE + 10)[EDGE:])
        before = number()
        v.wait_for(lambda: number() != before)

        # In a menu,
        v.click(*place_now(v, "Edit"))
        v.wait_for(lambda: SYSTEM.find(v.picture(), "Copy"))
        before = number()
        v.wait_for(lambda: number() != before)
        v.press("esc")
        # and while its window is dragged: only when the button is let go, that
        # goes to the outline.
        x, y = second.at(60, -10)
        v.move_to(x, y)
        v.button(1)
        v.move_to(x - 30, y - 5)
        before = number()
        v.wait_for(lambda: number() != before)
        v.button(0)
        v.wait_for(lambda: Program(v, "count").at(30, 5) ==
                   (second.left, second.top))

        # Writing goes on as well.
        choose_now(v, "OctoOS", "Notes")
        v.wait_for(lambda: is_front(v, "New Note"))
        type_text(v, "Dear Ada, it is quick")
        v.wait_for(lambda: SMALL.find(v.picture(), "Dear Ada, it is quick"))
        v.press("ctrl-a", "backspace", "ctrl-w")
        v.wait_for(lambda: is_front(v, "count"))

        # Stop, by the menu and by its key; then there is Run in its place.
        choose_now(v, "File", "Stop")
        ended(v, "count", rests=False)
        v.click(*place_now(v, "File"))
        v.wait_for(lambda: SYSTEM.find(v.picture(), "Run"))
        assert not SYSTEM.find(v.picture(), "Stop")
        v.press("esc", "ctrl-w", "ctrl-w", "ctrl-w")
        v.wait_for(lambda: is_front(v, "endless"))
        v.press("ctrl-g")
        ended(v, "endless")
        v.settle(20)                    # and the computer rests
        close(v, 2)

        # If it ends while the menu is open, Stop stays there, and does
        # nothing: it isn't Run.
        click_icon(v, "OctoOS", 2)
        open_program(v, "short")
        program = run(v, "short")
        v.click(*place_now(v, "File"))
        v.move_to(*program.at(350, 220))
        program.says("5", first=19)
        v.settle(5)
        assert see(v, "Stop") and not see(v, "Run")
        v.click(*place(v, "Stop"))
        ended(v, "short")
        v.settle()
        program.says("5", first=19)


def test_it_goes_on_while_files_are_copied(image):
    """Also in the first second, when there is no dialog yet that says how far
    that is."""
    def setup(v):
        put(v, ("count", "DO\ni = i + 1\nLOCATE 20, 1: PRINT i\n"
                "PAUSE 0.02\nLOOP"))
        v.mtools("mmd", "::/docs")
        for i in range(60):
            v.put(f"/docs/{i}", b"x")

    with VM(image, args=RTC, setup=setup) as v:
        start(v)
        click_icon(v, "OctoOS", 2)
        open_program(v, "count")
        program = run(v, "count")
        v.click(478, 50, 2)
        v.wait_for(lambda: is_front(v, "OctoOS"))
        x, y = find_now(v, "docs", SMALL)
        v.click(x + 10, y - 15)
        v.wait_for(lambda: SMALL.find(inverted(v.picture()), "docs"))
        arrow, clock = pointer_in_bar(v), None

        def copy():
            """The numbers that the program shows until the dialog comes. That
            the work has begun is seen by the pointer."""
            numbers = set()
            slow(v, 100)
            v.press("ctrl-d")
            while not SYSTEM.find(picture := v.picture(), "Stop"):
                if [row[390:420] for row in picture[1:19]] == clock:
                    x, y = program.at(EDGE, EDGE + 190)
                    numbers.add("".join(row[x:x + 60]
                                        for row in picture[y:y + 10]))
            return numbers

        def stop():
            v.press("esc")
            slow(v, 0)
            v.wait_for(lambda: pointer_in_bar(v) == arrow, 60)
        copy()
        wait_for_work(v, "Copying “docs”")
        clock = pointer_in_bar(v)
        stop()
        # If this computer stands still for that second, once more.
        for _ in range(20):
            if len(copy()) > 2:
                break
            stop()
        else:
            assert False, "it stood still"


def choose_now(v, menu, item):
    """In a menu, while a program never rests."""
    v.click(*((14, BAR) if menu == "OctoOS" else place_now(v, menu)))
    v.wait_for(lambda: SYSTEM.find(v.picture(), item))
    v.click(*place_now(v, item))


def test_sound(image):
    """There is one speaker for all: the last tone is heard, and nobody ends
    those of others."""
    wav = ("-drive format=raw,file={} -audiodev wav,id=snd,path={dir}/wav "
           "-machine pcspk-audiodev=snd")
    programs = [
        ("low", 'SOUND 300\nPRINT "low": INPUT a$: SOUND 0\nINPUT a$\n'),
        ("high", 'SOUND 900\nPRINT "high": INPUT a$: SOUND 1500\nINPUT a$'),
        ("tune", 'PLAY "T255 O5 L8 C E G"\n')]
    with VM(image, args=RTC, drive=wav, setup=lambda v: put(
            v, *programs)) as v:
        start(v)
        click_icon(v, "OctoOS", 2)
        open_program(v, "low")
        run(v, "low").says("low")
        assert speaker(v)
        v.click(478, 50, 2)
        v.settle()
        open_program(v, "high")
        run(v, "high").says("high")
        # The first one ends its tone, which nobody hears any more, and closes
        # its window.
        bring(v, "low")
        v.press("ret")
        v.settle()
        assert speaker(v)
        close(v)
        assert speaker(v)
        # So can the shell and its programs, unless they make a tone.
        assert v.cmd("test/timing.elf t 0 0") == "tone 0\ntone 0\n"
        assert speaker(v)
        bring(v, "high")
        v.press("ret")
        v.settle()
        assert speaker(v)
        v.press("ctrl-g")
        ended(v, "high")
        assert not speaker(v)
        run(v, "high")
        v.wait_for(lambda: speaker(v))
        close(v)
        assert not speaker(v)
        v.click(478, 50, 2)
        v.settle()
        open_program(v, "tune")
        run(v, "tune")
        ended(v, "tune")
        # With the text screen everything ends.
        run(v, "tune")
        choose_now(v, "System", "Text Screen")
        v.wait_for(v.is_text)
        assert not speaker(v)
        v.poweroff()
        notes = heard(v)
    for want in 300, 900, 1500, 523, 659, 784:
        assert any(abs(n - want) < want * 0.04 for n in notes), (want, notes)


# ---- files ------------------------------------------------------------------

SCORE = """IF EXISTS("best.txt") THEN
  OPEN "best.txt" FOR INPUT AS #1: INPUT #1, best: CLOSE
END IF
PRINT "It was"; best
OPEN "best.txt" FOR OUTPUT AS #1
PRINT #1, best + 10
INPUT a$
"""
WRONG = r"""INPUT c
IF c = 1 THEN OPEN "no/x.txt" FOR OUTPUT AS #1
IF c = 2 THEN OPEN "/games" FOR OUTPUT AS #1
IF c = 3 THEN OPEN "/trash" FOR APPEND AS #1
IF c = 4 THEN OPEN "C:\X.TXT" FOR OUTPUT AS #1
IF c = 5 THEN OPEN "old" FOR OUTPUT AS #1
IF c = 6 THEN KILL "old"
IF c = 7 THEN KILL "../bin/hello.elf"
IF c = 8 THEN OPEN "gone.txt" FOR INPUT AS #1
IF c = 9 THEN OPEN "huge" FOR INPUT AS #1
IF c = 10 THEN OPEN "../games/" FOR APPEND AS #1
IF c = 11 THEN OPEN "old " FOR APPEND AS #1
IF c = 12 THEN OPEN STRING$(60, "o") + "/x" FOR OUTPUT AS #1
IF c = 13 THEN OPEN "a" + CHR$(10) + "b" FOR INPUT AS #1
IF c = 14 THEN KILL STRING$(400, "a/") + "x"
OPEN "full" FOR OUTPUT AS #1
FOR i = 1 TO 4000: PRINT #1, "This needs its place on the disk.": NEXT
"""


def test_files(image):
    """They are in the folder of the program, and a program that is stopped
    changes nothing."""
    def setup(v):
        v.mtools("mmd", "::/games")
        put(v, ("score", SCORE), folder="/games")

    with VM(image, args=RTC, setup=setup) as v:
        start(v)
        click_icon(v, "OctoOS", 2)
        click_icon(v, "games", 2)
        open_program(v, "score")
        program = run(v, "score")
        program.says("It was0", "?")
        assert v.disk_file("/games/best.txt") is None
        v.press("ret")                          # the end saves it
        ended(v, "score")
        assert v.disk_file("/games/best.txt") == b"10\n"
        for way in "Stop", "close":
            v.press("ctrl-g")
            program.says("It was10", "?")
            if way == "close":
                v.press("ctrl-w")
            else:
                choose(v, "File", "Stop")
                ended(v, "score")
            v.settle()
            assert v.disk_file("/games/best.txt") == b"10\n"
        # Its folder gets another name, and then the program itself, while
        # it runs without its text.
        run(v, "score").says("It was10", "?")
        bring(v, "score.bas")
        v.press("ctrl-w")
        bring(v, "OctoOS")
        click_icon(v, "games")
        v.press("ctrl-r", "p", "l", "a", "y", "ret")
        bring(v, "play")
        click_icon(v, "score.bas")
        v.press("ctrl-r", "ctrl-a")
        type_text(v, "result.bas\n")
        bring(v, "result")
        v.press("ret")
        ended(v, "result")
        assert v.disk_file("/play/best.txt") == b"20\n"
        # It isn't in the way of others.
        v.press("ctrl-w")
        v.settle()
        click_icon(v, "best.txt", 2)
        assert see(v, "20", SMALL)
        v.press("ctrl-w")
        # A program that isn't saved yet has its files beside all others.
        choose(v, "OctoOS", "BASIC")
        type_text(v, 'open "x.txt" for append as 1\nprint #1, "new"\n')
        run(v, "New Program")
        ended(v, "New Program")
        assert v.disk_file("/x.txt") == b"new\n"


def test_mistakes_with_files(image):
    """They are told in the words of the desktop."""
    def setup(v):
        v.mtools("mmd", "::/games")
        put(v, ("wrong", WRONG), folder="/games")
        v.put("/games/old", b"old")
        v.mtools("mattrib", "+r", "::/games/old")
        v.put("/games/huge", 1200000 * b"x")
        fill(v, 90000)

    with VM(image, args=RTC, setup=setup) as v:
        start(v)
        click_icon(v, "OctoOS", 2)
        click_icon(v, "games", 2)
        open_program(v, "wrong")
        locked = "It is protected against changes."
        bad_name = 'a name can\'t contain " * : < > ? \\ | or end with a dot ' \
            "or a space."
        for i, sentence in enumerate([
                "Line 2: there is no folder no.",
                "Line 3: there is a folder games already.",
                "Line 4: only the trash can be called trash.",
                f"Line 5: {bad_name}",
                "Line 6: old couldn't be saved. " + locked,
                "Line 7: old couldn't be deleted. " + locked,
                "Line 8: programs in BASIC can't change what is in /bin.",
                "Line 9: there is no file gone.txt. EXISTS(\"gone.txt\") tells "
                "whether there is one.",
                "Line 10: huge is too large: there isn't enough memory for it.",
                "Line 11: there is a folder games already.",
                f"Line 12: {bad_name}",
                f"Line 13: there is no folder ...{44 * 'o'}.",
                "Line 14: there is no file a b. EXISTS(\"a b\") tells whether "
                "there is one.",
                "Line 15: there is no file ...{0}. EXISTS(\"...{0}\") tells "
                "whether there is one.".format("/a" * 21 + "/x"),
                "Line 17: full couldn't be saved. The disk is full."]):
            program = run(v, "wrong")
            program.says("?")
            type_text(v, f"{i + 1}\n")
            ended(v, "wrong")
            for row, line in enumerate(wrap(sentence, 63)):
                program.mistake(1 + row, line)
        text_screen(v)
        assert v.cmd("ls games") == \
            f".  <DIR>\n..  <DIR>\nwrong.bas  {len(WRONG)} bytes\n" \
            "old  3 bytes\nhuge  1200000 bytes\n"
        check(v)


HANDLED = """ON ERROR RESUME NEXT
PICTURE "none.bmp", 1, 1: say
PICTURE "handled.bas", 1, 1: say
COLOR 16: say
WINDOW 5, 5: say
DIM big(200000): say
OPEN "no/x" FOR OUTPUT AS #1: say
OPEN "a?b" FOR OUTPUT AS #1: say
OPEN "/examples" FOR OUTPUT AS #1: say
OPEN "/bin/x" FOR OUTPUT AS #1: say
OPEN "none" FOR INPUT AS #1: say
OPEN "x" FOR OUTPUT AS #1: PRINT #1, 5
CLOSE #1: say
END
SUB say: PRINT ERR; " "; ERROR$: END SUB
"""


def test_a_program_goes_on_after_mistakes(image):
    """Also a game that can't save anything."""
    def setup(v):
        put(v, ("handled", HANDLED))
        fill(v, 0)

    with VM(image, args=RTC, setup=setup) as v:
        start(v)
        click_icon(v, "OctoOS", 2)
        open_program(v, "handled")
        program = run(v, "handled")
        ended(v, "handled")
        said = [
            "53 there is no file none.bmp.",
            "71 handled.bas isn't a picture that Paint can read.",
            "5 COLOR goes from 0 to 15.",
            "5 WINDOW goes from 64, 64 to 480, 300.",
            "7 there isn't enough memory for the array big.",
            "76 there is no folder no.",
            "64 a name can't contain \" * : < > ? \\ | or end with a dot or a "
            "space.",
            "70 there is a folder examples already.",
            "70 programs in BASIC can't change what is in /bin.",
            "53 there is no file none.",
            "61 x couldn't be saved. The disk is full."]
        program.says(*(line[i:i + 63] for line in said
                       for i in range(0, len(line), 63)))
        close(v, 2)

        click_icon(v, "examples", 2)
        open_program(v, "bricks")
        program = run(v, "bricks")

        def says(*texts):
            picture = v.picture()
            return all(SYSTEM.find(picture, text) for text in texts)
        v.wait_for(lambda: says("Click to throw the ball."))
        assert not says("The best result couldn't be saved.")
        for balls in 2, 1:              # beside the ball, so that it is lost
            def throw():
                v.click(*program.at(180, 200))
                return not says("Click")
            v.wait_for(throw)
            v.click(*program.at(1, 200))
            v.wait_for(lambda: says(f"Balls: {balls}", "Click to throw the "
                                    "ball.", "The best result couldn't be "
                                    "saved."), 60)
        assert v.disk_file("/examples/bricks.txt") is None
        v.press("ctrl-w", "ctrl-w")
        v.settle()
        check(v)


# ---- limits -----------------------------------------------------------------

def test_a_computer_with_little_memory(image):
    programs = [
        ("small", 'PRINT "It works."\nCIRCLE 100, 100, 50\n'),
        ("greedy", 'PRINT "x"\nDIM a(200000)\nPRINT "never"\n'),
        ("grows", 'DIM t$(30000)\nDO\n  t$(i) = STRING$(500, "x") + STR$(i)\n'
         '  i = i + 1\nLOOP\n'),
        ("photo", 'PICTURE "photo.bmp", 0, 0: INPUT a$\n')]
    full = "Line 2: there isn't enough memory for the array a."

    def setup(v):
        put(v, *programs)
        v.put("/photo.bmp", make_bmp(1024, 1024, 1, lambda x, y: 1,
                                     (0, 0xFFFFFF)))

    with VM(image, args=[*RTC, "-m", "4"], setup=setup) as v:
        start(v)
        click_icon(v, "OctoOS", 2)
        open_program(v, "small")
        program = run(v, "small")
        program.says("It works.")
        ended(v, "small")
        close(v, 2)
        open_program(v, "greedy")
        program = run(v, "greedy")
        ended(v, "greedy")
        program.says("x")
        program.mistake(1, full)
        close(v, 2)
        open_program(v, "grows")
        program = run(v, "grows")
        ended(v, "grows")
        program.mistake(0, "Line 3: there isn't enough memory for this.")
        # All of it is back.
        close(v, 2)
        choose(v, "OctoOS", "Paint")
        v.wait_for(lambda: is_active(v, "New Picture"))
        close(v)
        # So is that of pictures, each time that a program ends.
        open_program(v, "photo")
        for _ in range(30):
            v.press("ctrl-g")
            v.wait_for(lambda: is_front(v, "photo"))
            v.press("ret")
            ended(v, "photo")


def test_without_an_fpu(image):
    with VM(image, args=[*RTC, *NO_FPU], setup=lambda v: put(
            v, ("small", "PRINT 1\n"))) as v:
        start(v)
        click_icon(v, "OctoOS", 2)
        open_program(v, "small").shows("PRINT 1")
        v.press("ctrl-g")
        assert place(v, "BASIC needs a computer with a")
        v.press("ret")
        v.settle()
        assert is_active(v, "small.bas")


# ---- the examples -----------------------------------------------------------

def test_the_first_one_in_the_readme(image):
    text = (ROOT / "README.md").read_text()
    text = re.search(r"```\n(' Balls\n.*?)```", text, re.S)[1]
    with VM(image, args=RTC, setup=lambda v: put(v, ("balls", text))) as v:
        start(v)
        click_icon(v, "OctoOS", 2)
        open_program(v, "balls").shows(*text.splitlines())
        program = run(v, "balls")
        ended(v, "balls")
        assert TERMINAL.find(v.picture(), "That was all.")
        assert sum(row.count("#") for row in program.dots()) > 5000


def test_the_examples(image):
    """Each of them begins as it should. More of it only people can judge."""
    with VM(image, args=RTC) as v:
        start(v)
        click_icon(v, "OctoOS", 2)
        click_icon(v, "examples", 2)

        def example(name):
            open_program(v, name)
            return run(v, name)

        def leave():
            v.press("ctrl-w", "ctrl-w")
            v.settle()
        program = example("guess")
        program.says("I am thinking of a number from 1 to 100.", "",
                     "What is it?")
        low, high, row = 1, 100, 3
        while low < high:       # until it is found
            guess = (low + high) // 2
            type_text(v, f"{guess}\n")
            v.settle()
            if TERMINAL.find(v.picture(), "Yes, it is"):
                break
            if reads(v.picture(), *program.at(EDGE, EDGE + row * 10), 379, 10,
                     "More than that.", TERMINAL):
                low = guess + 1
            else:
                program.says("Less than that.", first=row)
                high = guess - 1
            row += 2
        else:
            type_text(v, f"{low}\n")
        v.wait_for(lambda: TERMINAL.find(v.picture(), "Once more (y or n)?"))
        type_text(v, "n\n")
        ended(v, "guess")
        leave()

        def black(program, x=0, y=0, w=W, h=H):
            return sum(row[x:x + w].count("#")
                       for row in program.dots()[y:y + h])
        program = example("curves")
        v.wait_for(lambda: black(program) > 1500, 30)
        leave()

        program = example("mirror")
        v.wait_for(lambda: SMALL.find(v.picture(), "Draw with the mouse."))
        v.move_to(*program.at(220, 100))
        v.button(1)
        v.wait_for(lambda: black(program, 160, 155, 10, 5))
        v.move_to(*program.at(260, 110))
        v.wait_for(lambda: black(program, 120, 140, 50, 20) > 50)
        v.button(0)
        v.move_to(*AWAY)
        # The line went by 48 to the right and 23 up from the middle.
        v.wait_for(lambda: all(
            black(program, 192 + x - 10, 128 + y - 10, 20, 20) > 20
            for a in (-1, 1) for b in (-1, 1)
            for x, y in ((48 * a, 23 * b), (23 * a, 48 * b))))
        v.press("c")
        v.wait_for(lambda: black(program, 0, 0, W, 236) == 0)
        leave()

        program = example("tune")
        v.wait_for(lambda: speaker(v))
        v.wait_for(lambda: SYSTEM.find(v.picture(), "Ode to Joy"))
        leave()
        assert not speaker(v)

        program = example("bricks")
        v.wait_for(lambda: SYSTEM.find(v.picture(),
                                       "Click to throw the ball."))

        def says(*texts):
            picture = v.picture()
            return all(SYSTEM.find(picture, text) for text in texts)

        def waits(balls):
            """The ball lies on the paddle, wherever that is moved."""
            v.wait_for(lambda: says(f"Balls: {balls}"), 60)
            v.move_to(*program.at(100, 200))
            v.wait_for(lambda: says(f"Balls: {balls}", "Click to throw") and
                       black(program, 104, 236, 8, 6) > 30)

        def throw():
            v.click(*program.at(180, 200))
            return not says("Click")
        # Beside the ball, so that it falls down three times. A click while it
        # flies isn't one for the next.
        for left in 2, 1, 0:
            v.wait_for(throw)
            v.click(*program.at(1, 200))
            if left:
                waits(left)
        v.wait_for(lambda: says("Balls: 0", "Game over."), 60)
        # The best result was written down after each ball.
        best = v.disk_file("/examples/bricks.txt").decode().strip()
        assert int(best) > 0
        assert says(f"Points: {best}", f"Best: {best}", "Your best so far!")
        v.settle(10)                    # it has seen that the button is up
        v.button(1)                     # and doesn't throw while a hand holds
        waits(3)
        assert says("Points: 0", f"Best: {best}")
        v.button(0)
        leave()
        example("bricks")
        v.wait_for(lambda: says("Points: 0", f"Best: {best}"))
        leave()

        program = example("shopping")
        v.wait_for(lambda: says("Shopping list"))
        type_text(v, "milj")
        v.press("backspace")
        type_text(v, "k\ntea, green\nsoap\nbr")
        v.wait_for(lambda: says("milk", "tea, green", "soap", "br_"))
        assert v.disk_file("/examples/shopping.txt") == \
            b"milk\ntea, green\nsoap\n"
        v.click(*program.at(200, 50))           # that is the second one
        v.wait_for(lambda: v.disk_file("/examples/shopping.txt") ==
                   b"milk\nsoap\n")
        v.wait_for(lambda: says("milk", "soap", "br_") and not says("tea"))
        leave()
        program = example("shopping")
        v.wait_for(lambda: says("milk", "soap", "_"))
        assert not says("br") and not says("tea")
        # There can be more than are to be seen.
        type_text(v, "\n".join("abcdefghijklmn") + "\n")
        v.wait_for(lambda: says("milk", "j", "and 4 more"))
        v.click(*program.at(200, 34))
        v.wait_for(lambda: v.disk_file("/examples/shopping.txt").decode()
                   .split() == ["soap", *"abcdefghijklmn"])
        v.wait_for(lambda: says("and 3 more"))
        leave()

        program = example("life")
        v.wait_for(lambda: black(program, 0, 0, W, 240) > 1000 and
                   SMALL.find(v.picture(), "Draw with the mouse. Space: stop, "
                                           "go on. N: new. C: clear."))
        v.press("c")
        v.wait_for(lambda: black(program, 0, 0, W, 240) == 0)
        # What is drawn stays, until the time goes on. A click on the line
        # below does nothing.
        v.click(*program.at(100, 250))
        for x, y in (100, 100), (108, 100), (116, 100):
            v.click(*program.at(x + 4 - 100 % 8, y + 4 - 100 % 8))
            v.wait_for(lambda: black(program, x - 4, 96, 8, 8) > 20)
        v.settle(20)
        assert black(program, 96, 96, 24, 8) > 90
        v.press("spc")
        # Three in a row turn round, and back.
        v.move_to(*AWAY)
        v.wait_for(lambda: black(program, 104, 88, 8, 24) > 90)
        v.wait_for(lambda: black(program, 96, 96, 24, 8) > 90)


def test_switching_off_while_one_runs(image):
    """The shell asks first. When it has ended, or there are no windows any
    more, nobody has to be asked."""
    with VM(image, args=RTC, setup=lambda v: put(v, ("loop", ENDLESS))) as v:
        for stop in True, False:
            start(v)
            click_icon(v, "OctoOS", 2)
            open_program(v, "loop")
            run(v, "loop")
            said = v.cmd("reboot")
            assert "a program runs there" in said and "type 'reboot'" in said
            if stop:
                v.press("ctrl-g")
                ended(v, "loop")
            else:
                v.click(*place_now(v, "System"))
                v.click(*place_now(v, "Text Screen"))
                v.wait_for(v.is_text)
                v.expect("Type 'desktop' to go back to the windows.")
                v.expect(PROMPT)
            v.poweroff()
            v.start()
