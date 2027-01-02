"""The windows for files: what they show, and what they do to the disk."""

import os
import time

from desktop import (AWAY, SMALL, SYSTEM, TERMINAL, answer, choose, drag,
                     inverted, is_grey, open_menu, place, see, start,
                     start_and_read, type_text)
from octo import VM, utf8
from test_desktop import RTC
from test_float import NO_FPU
from test_names import patch_name
from test_storage import FAULTY, check, fail_to_read, fill, rules_from
from test_usb import XHCI


# What the program itself says, when the shell doesn't know that it is that.
ALREADY = "the desktop is running already, or this computer can't show it\n" \
    "exit code 1\n"


def shows(v, text, font=SYSTEM):
    """Is it there when everything is done?"""
    v.settle()
    return see(v, text, font)


def find(v, name):
    """Where a name in a window or on the ground begins, once at most, and
    whether it is selected."""
    v.settle()
    picture = v.picture()
    plain = [(*at, False) for at in SMALL.find(picture, name)]
    both = plain + [(*at, True) for at in SMALL.find(inverted(picture), name)]
    assert len(both) < 2, (name, both)
    return both[0] if both else None


def names(v, *several):
    """Which of these names can be seen?"""
    return [name for name in several if find(v, name)]


def selected(v, *several):
    return [name for name in several if (find(v, name) or (0, 0, 0))[2]]


def on_name(v, name):
    v.move_to(*AWAY)
    found = find(v, name)
    assert found, f"no {name!r} on the screen"
    x, y, _ = found
    return x + len(SMALL.draw(name)[0]) // 2, y + SMALL.rows // 2


def on_icon(v, name):
    x, y = on_name(v, name)
    return x, y - 20


def click(v, name, times=1):
    v.click(*on_icon(v, name), times)
    v.move_to(*AWAY)
    v.settle()


def open_disk(v, start=start):
    start(v)
    click(v, "OctoOS", 2)
    assert shows(v, "OctoOS")


def says(v, *lines, key="ret"):
    """There is a dialog with these lines. Then this key ends it, if any."""
    v.move_to(*AWAY)
    v.settle()
    for line in lines:
        assert shows(v, line), line
    if key:
        v.press(key)
        v.settle()


def is_renaming(v, base):
    """Is this part of a name selected in a field, and the rest isn't?"""
    picture = v.picture()
    width = len(SMALL.draw(base)[0]) + 1
    return any((x + width, y) in SMALL.find(picture, ".txt")
               for x, y in SMALL.find(inverted(picture), base))


def files(v, path=""):
    """What there is on the disk, while it is off, with the contents."""
    out = v.dir + "/all"
    os.makedirs(out)
    v.mtools("mcopy", "-s", "-Q", "::" + path, out)
    found = {}
    for where, _, inside in os.walk(out):
        at = where[len(out):]
        found[at + "/"] = None
        for name in inside:
            with open(f"{where}/{name}", "rb") as f:
                found[f"{at}/{name}"] = f.read()
    return found


# ---- looking at them --------------------------------------------------------

def no_pages(v):
    """Then there is room for one more icon at the top."""
    v.mtools("mdeltree", "::/web")


def no_examples(v):
    """These tests know the place of everything else at the top."""
    no_pages(v)
    v.mtools("mdeltree", "::/examples")


def test_windows(image):
    def setup(v):
        no_examples(v)
        v.mtools("mmd", "::/docs", "::/docs/inside", "::/Zoo", "::/Trash")
        for name, size in (("some", 10), ("more.md", 5000), ("b.dat", 70)):
            v.put("/docs/" + name, b"text\n" * size)
        v.put("/docs/data", bytes(3000))
        v.put("/docs/Übung.txt", b"")
        v.put("/docs/αβγ", b"greek")
        v.put("/Letter.txt", b"Dear A.")

    with VM(image, args=RTC, setup=setup) as v:
        v.cmd("rm lorem.txt")
        v.cmd("write docs/new.txt hello")
        open_disk(v)
        # In order, folders first, and without the trash.
        shown = [find(v, name)[1::-1] for name in
                 ("bin", "docs", "test", "Zoo", "hello.txt", "Letter.txt")]
        assert shown == sorted(shown)
        assert shows(v, "6 items", SMALL) and shows(v, "MB free", SMALL)
        assert find(v, "Trash")[0] > 450

        # Click, with Shift, a frame over the white, all, and none.
        def those():
            return "".join(name[0] for name in
                           selected(v, "bin", "docs", "test", "hello.txt"))

        click(v, "docs")
        assert those() == "d"
        v.key("shift", 1)
        v.click(*on_icon(v, "test"))
        assert those() == "dt"
        v.click(*on_icon(v, "docs"))
        v.key("shift", 0)
        assert those() == "t"
        x, y = on_name(v, "docs")
        drag(v, x + 40, y + 12, x - 90, y - 5)
        assert those() == "bd"
        v.press("ctrl-a")
        assert those() == "bdth"
        v.click(x + 40, y + 12)
        assert those() == ""

        # The arrows, and the first letter of a name.
        v.press("right", "right")
        assert those() == "d"
        v.press("down", "left")
        assert selected(v, "hello.txt", "Letter.txt") == ["hello.txt"]
        v.press("up", "z")
        assert selected(v, "bin", "Zoo") == ["Zoo"]
        v.press("left", "shift-d", "ret")   # or it would be a name with "zd"
        assert shows(v, "docs") and shows(v, "8 items", SMALL)
        assert names(v, "inside", "some", "data", "bung.txt", "□□□") == \
            ["inside", "some", "data", "bung.txt", "□□□"]

        # As a list, in columns.
        open_menu(v, "View")
        assert shows(v, "✓")[1] == shows(v, "as Icons")[1]
        v.click(*place(v, "as List"))
        v.move_to(*AWAY)
        v.settle()
        picture = v.picture()
        ends, rows = set(), []
        for size, name in (("1 KB", "b.dat"), ("3 KB", "data"),
                           ("25 KB", "more.md"), ("0 KB", "bung.txt")):
            y = find(v, name)[1]
            row = [x for x, line in SMALL.find(picture, size) if line == y]
            ends.add(row[0] + len(SMALL.draw(size)[0]))
            rows.append(y)
        assert len(ends) == 1 and rows == sorted(rows)
        y = find(v, "new.txt")[1]
        for text in "29", "Dec", "2026", "14:05":
            assert y in [line for _, line in SMALL.find(picture, text)], text
        assert not SMALL.find(picture, "2026,")     # that is for sentences

        # What is opened from there is a list as well. Each folder has only
        # one window.
        v.click(*on_name(v, "inside"), 2)
        v.move_to(*AWAY)
        assert shows(v, "inside") and shows(v, "0 items", SMALL)
        choose(v, "View", "as Icons")
        v.press("ctrl-w")
        v.press("i", "ret")
        assert shows(v, "inside")
        open_menu(v, "View")
        assert shows(v, "✓")[1] == shows(v, "as List")[1]
        v.press("esc", "ctrl-w", "ctrl-w")
        assert shows(v, "OctoOS") and not shows(v, "docs")

        # Opened again, a window is where it was, also if there are others.
        # One that isn't opened from another has the view that was chosen
        # last.
        choose(v, "View", "as List")
        before = shows(v, "OctoOS")
        for others in 0, 1, 1:
            if others:
                choose(v, "OctoOS", "Clock")
                assert shows(v, "Clock")
                v.click(300, 41)
            v.press("ctrl-w")
            assert not shows(v, "OctoOS")
            click(v, "OctoOS", 2)
            assert shows(v, "OctoOS") == before
            open_menu(v, "View")
            assert shows(v, "✓")[1] == shows(v, "as List")[1]
            v.press("esc")


def test_by_date(image):
    """The newest first. And how such a window looks is kept."""
    early, late = "base=2022-05-05T10:00:00", RTC[1]

    def setup(v):
        v.mtools("mmd", "::/box")
        for name, when in (("same", 1_600_000_000), ("Same 2", 1_600_000_000),
                           ("Zebra", 1_700_000_000), ("apple", 1_700_000_000),
                           ("zoo", 1_700_000_010)):     # the same minute
            path = f"{v.dir}/{name}"
            with open(path, "w") as f:
                f.write(name)
            os.utime(path, (when, when))        # 2020 and 2023
            v.mtools("mcopy", "-m", path, "::/box/")
        v.put("/settings", b"# by hand\n\tview\tlist\nviewer 3\n")

    def rows():
        """The names from the top to the bottom."""
        there = {find(v, name)[1]: name for name in
                 ("same", "Zebra", "apple", "Same 2", "folder", "new.txt",
                  "zoo")
                 if find(v, name)}
        return [there[y] for y in sorted(there)]

    def ticked():
        open_menu(v, "View")
        at = shows(v, "✓")[1]
        name, = (name for name in ("as Icons", "as List", "by Date")
                 if see(v, name)[1] == at)
        v.press("esc")
        return name

    with VM(image, args=["-rtc", early], setup=setup) as v:
        v.cmd("mkdir box/folder")
        start(v)
        click(v, "OctoOS", 2)
        assert ticked() == "as List"
        # What is opened from there looks the same.
        v.click(*on_name(v, "box"), 2)
        v.move_to(*AWAY)
        by_name = ["folder", "apple", "same", "Same 2", "Zebra", "zoo"]
        assert rows() == by_name
        v.press("home", "s")
        # What is selected stays that, and what is next is below it.
        choose(v, "View", "by Date")
        by_date = ["zoo", "apple", "Zebra", "folder", "same", "Same 2"]
        assert rows() == by_date
        assert selected(v, *by_date) == ["same"] and ticked() == "by Date"
        v.press("down")
        assert selected(v, *by_date) == ["Same 2"]
        choose(v, "View", "as List")
        assert rows() == by_name and selected(v, *by_name) == ["Same 2"]
        choose(v, "View", "by Date")
        # The other window keeps what it has.
        v.click(200, 41)
        assert ticked() == "as List"
        v.poweroff()
        assert v.disk_file("/settings") == \
            b"# by hand\nview date\nviewer 3\n"

        v.args[v.args.index(early)] = late
        v.start()
        start(v)
        click(v, "OctoOS", 2)
        assert ticked() == "by Date"
        v.click(*on_name(v, "box"), 2)
        v.move_to(*AWAY)
        assert rows() == by_date
        # What is new comes to the top, and nothing else moves.
        v.press("home", "z", "e")
        v.cmd("write box/new.txt x")
        v.wait_for(lambda: SMALL.find(v.picture(), "new.txt"))
        assert rows() == ["new.txt", *by_date]
        assert selected(v, *by_date) == ["Zebra"]
        v.press("delete", "ctrl-z")
        v.wait_for(lambda: len(rows()) == 7)
        assert rows() == ["new.txt", *by_date]
        assert selected(v, *by_date) == ["Zebra"]
        choose(v, "View", "as Icons")
        assert v.cmd("cat settings") == "# by hand\nview icons\nviewer 3\n"
        check(v)


def test_they_follow_the_shell(image):
    with VM(image, args=RTC, setup=no_pages) as v:
        v.cmd("mkdir docs")
        v.cmd("write docs/a.txt x")
        v.cmd("write docs/b.txt x")
        open_disk(v)
        click(v, "docs", 2)
        click(v, "b.txt")
        v.cmd("write docs/more x")
        v.wait_for(lambda: see(v, "3 items", SMALL))
        assert selected(v, "a.txt", "b.txt") == ["b.txt"]
        v.cmd("rm docs/b.txt")
        v.wait_for(lambda: see(v, "2 items", SMALL))
        # The folder itself goes, and its window with it. But a menu that is
        # open stays the one of that window, or it would throw away what is
        # selected in the next one.
        v.press("ctrl-w")
        for item, done in (("Move to Trash", "moved to the trash"),
                           ("Duplicate", "copied")):
            click(v, "docs", 2)
            drag(v, *place(v, "docs"), 230, 230)
            v.press("a")
            v.click(200, 41)
            v.press("h")
            v.click(400, 228)
            assert selected(v, "a.txt") == ["a.txt"]
            open_menu(v, "File")
            v.move_to(*place(v, item))
            v.cmd("mv docs zoo")
            v.wait_for(lambda: see(v, "zoo", SMALL))
            v.click(*v.pointer())
            says(v, f"“a.txt” can't be {done}.", "isn't there any more.")
            v.wait_for(lambda: not see(v, "docs"))
            assert shows(v, "OctoOS")
            assert selected(v, "hello.txt") == ["hello.txt"]
            v.cmd("mv zoo docs")
            v.wait_for(lambda: see(v, "docs", SMALL))


def test_an_open_menu_follows_them(image):
    """Its commands are grey as soon as there is nothing for them any more.
    Here the window isn't read again at once, but some time after all else has
    been drawn: that is so if the disk is slow and has just changed."""
    def setup(v):
        v.mtools("mmd", *(f"::/n{i}" for i in range(150)))
        v.put("/a letter", b"Dear Ada,\n")

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        drag(v, *place(v, "OctoOS"), 400, 100)  # not below the menu
        v.press("a")
        open_menu(v, "File")
        x, y = place(v, "Duplicate")
        x -= 30
        assert not is_grey(v.picture(), x, y - 6, 60, 12)
        slow(v, 30)
        v.cmd("mkdir new", 60)
        v.wait_for(lambda: see(v, "158 items", SMALL), 60)
        v.cmd("rm 'a letter'", 60)
        slow(v, 0)
        v.wait_for(lambda: is_grey(v.picture(), x, y - 6, 60, 12), 60)


# ---- opening ----------------------------------------------------------------

def test_opening(image):
    def setup(v):
        no_examples(v)
        v.put("/letter.txt", b"Dear reader\n")
        v.put("/notes", "Gr\u00fc\u00dfe\n".encode())
        v.put("/music.mp3", bytes(range(256)))
        v.put("/unknown", bytes(range(256)))
        v.mtools("mmd", "::/it's here")
        v.mtools("mcopy", "-i", f"{v.img}@@1M", "::/bin/hello.elf",
                 v.dir + "/h")
        with open(v.dir + "/h", "rb") as f:
            v.put("/it's here/my program.elf", f.read())
        # Two that are one for Windows, but not for Linux.
        v.mtools("mmd", "::/Q folder", "::/R folder")
        v.put("/Q folder/big", b"")
        v.put("/R folder/small", b"")
        v.put("/Q folder/text", b"the first")
        v.put("/R folder/text", b"and other")
        v.put("/it's here/Q text", b"one")
        v.put("/it's here/R text", b"two")
        for old, new in (("Q fol", "\u00c9"), ("R fol", "\u00e9"),
                         ("Q tex", "\u00c9"), ("R tex", "\u00e9")):
            patch_name(v, old, new)

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        # Notes gets the texts, whatever they are called.
        for name in "letter.txt", "notes":
            click(v, name, 2)
            v.wait_for(lambda: see(v, name))
            v.press("ctrl-w")
        for name in "music.mp3", "unknown":
            click(v, name, 2)
            says(v, f"“{name}” can't be shown.",
                 "OctoOS only knows texts, sheets,", "and .bmp).")
        # Each of these two has a window of its own.
        for name in "big", "small":
            v.press("t", "right", *["right"] * (name == "small"), "ret")
            assert names(v, "big", "small") == [name]
            v.click(200, 41)            # the disk's window again
        # So has each of the texts in them, and it stays where it is if the
        # other folder gets a new name.
        for name in "the first", "and other":
            v.press("t", "right", *["right"] * (name[0] == "a"), "ret")
            v.press("t", "ret")
            assert shows(v, name, SMALL)
            v.click(50, 41)
        v.press("t", "right", "ctrl-r", "x", "ret")
        v.click(400, 200)
        v.press("x", "ctrl-s")
        assert not shows(v, "•")
        assert v.cmd("cat x/text") == "the first"
        assert v.cmd(utf8("cat 'é folder/text'")) == "xand other"
        v.press("ctrl-w")
        v.click(50, 41)
        v.press("home")
        # And the Terminal the programs, with quotes around their paths.
        click(v, "it's here", 2)
        # What happens to the other one is nothing to ask about.
        v.press("m", "right", "right", "ret")
        assert shows(v, "two", SMALL)
        v.cmd(utf8("write \"it's here/É text\" longer"))
        v.press("x", "ctrl-s")
        assert not shows(v, "•")
        assert v.cmd(utf8("cat \"it's here/é text\"")) == "xtwo"
        # Nor can that one take its place if it is gone.
        v.cmd(utf8("rm \"it's here/é text\""))
        v.wait_for(lambda: see(v, "•"))
        v.press("ctrl-s", "ret")
        assert v.cmd(utf8("cat \"it's here/É text\"")) == "longer\n"
        v.press("ctrl-w")
        answer(v, "Don't Save")
        click(v, "my program.elf", 2)
        v.wait_for(lambda: see(v, "Terminal"))
        v.expect("\"/it's here/my program.elf\"")
        v.expect("Hello from ring 3!")
        # Not even the desktop itself ends without a word.
        assert v.cmd("/bin/desktop.elf") == ALREADY


def type_fast(v, letters):
    """With less than a second between them, however slow this computer is."""
    before = v.screen_state()["queued"]
    v.monitor("\n".join(f"sendkey {letter} 20" for letter in letters))
    v.wait_for(lambda: v.screen_state()["queued"] == before + len(letters))


def test_finding_by_name(image):
    def setup(v):
        for name in "letter", "lorry", "lost", "note", "Owl":
            v.put(f"/{name}.txt", b"")
        v.mtools("mmd", "::/yard")
        v.put("/yard/apple.txt", b"")

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        choose(v, "View", "as List")
        all_of_them = ("letter.txt", "lorem.txt", "lorry.txt", "lost.txt",
                       "note.txt", "Owl.txt")
        for letters, name in (("l", "letter"), ("lo", "lorem"),
                              ("lorr", "lorry"), ("los", "lost"),
                              ("ow", "Owl"), ("lx", "letter")):
            type_fast(v, letters)
            assert selected(v, *all_of_them) == [name + ".txt"]
            # After something else, or a second, it is another name.
            v.press("right")
        type_fast(v, "l")
        v.run_for(1.2)
        type_fast(v, "o")
        assert selected(v, *all_of_them) == ["Owl.txt"]

        # Keys that type nothing are no part of a name, and what is typed in
        # another window begins one.
        for keys, name in ((("esc", "n"), "note"), (("tab", "o"), "Owl"),
                           (("x", "backspace", "l"), "letter"),
                           (("end", "n"), "note")):
            type_fast(v, keys)
            assert selected(v, *all_of_them) == [name + ".txt"]
        v.press("right", "y", "ret")
        assert shows(v, "yard")
        v.click(200, 41)
        type_fast(v, "l")
        v.click(395, 61)
        type_fast(v, "a")
        assert selected(v, "apple.txt") == ["apple.txt"]


def test_clicking_and_dragging_at_once(image):
    def setup(v):
        v.mtools("mmd", "::/box")
        v.put("/letter.txt", b"Dear reader\n")

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        x, y = on_icon(v, "letter.txt")
        to = on_icon(v, "box")
        # Drag something away and click: that doesn't open what is there now.
        v.drag(x, y, *to)
        v.click(x, y)
        v.move_to(*AWAY)
        assert not find(v, "letter.txt") and selected(v, "lorem.txt")
        assert not see(v, "lorem.txt")
        # Click and drag: the second press doesn't open it, it is moved.
        v.run_for(0.6)
        v.click(x, y)
        v.drag(x, y, *to)
        v.move_to(*AWAY)
        assert not find(v, "lorem.txt") and not see(v, "lorem.txt")
        listing = v.cmd("ls box")
        assert "letter.txt" in listing and "lorem.txt" in listing
        # What is in the trash can be deleted at once.
        drag(v, *on_icon(v, "box"), *on_icon(v, "Trash"))
        choose(v, "System", "Empty Trash…")
        says(v, "The trash has 1 item. Delete it for")
        assert "box" not in v.cmd("ls")


def test_opening_many(image):
    def setup(v):
        path = ""
        for group in "abcd":            # each in the last folder of another
            path += "/z"
            v.mtools("mmd", "::" + path,
                     *(f"::{path}/{group}{n}" for n in range(19)))
        v.mtools("mmd", f"::{path}/a first", f"::{path}/last")

    with VM(image, args=RTC, setup=setup) as v:
        # Step by step there can be any number of windows.
        open_disk(v)
        v.press("z", "ret")
        for group in "abc":
            assert shows(v, "z") and find(v, group + "0")
            v.press("ctrl-a", "ret")
        # But nobody wants to close more of them than this one by one.
        v.press("ctrl-a", "ret")
        says(v, "21 items are selected. Up to 20 can be")
        assert shows(v, "z") and find(v, "d0")
        v.key("shift", 1)
        v.click(*on_icon(v, "a first"))
        v.key("shift", 0)
        v.press("ret")
        assert shows(v, "last")
        v.press("ctrl-w")
        assert shows(v, "d9") and not shows(v, "last")
        open_menu(v, "System")
        v.click(*place(v, "Text Screen"))
        v.wait_for(v.is_text)
        assert "a18" in v.cmd("ls z")


# ---- new names --------------------------------------------------------------

def test_renaming(image):
    def setup(v):
        no_pages(v)
        v.mtools("mmd", "::/docs")
        v.put("/text.txt", b"text")
        v.put("/docs/other.txt", b"other")
        v.put("/ space.txt", b"space")
        v.mtools("mattrib", "+r", "::/text.txt")

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        click(v, "docs", 2)
        drag(v, *place(v, "docs"), 230, 230)

        # A click on the name of what is selected, but not a double click.
        # The end of the name stays unless it is meant.
        click(v, "other.txt")
        v.click(*on_name(v, "other.txt"))
        v.move_to(*AWAY)
        v.wait_for(lambda: is_renaming(v, "other"))
        v.press("n", "e", "w", "ret")
        assert selected(v, "new.txt") == ["new.txt"]
        v.press("ctrl-r", "x", "esc")
        assert selected(v, "new.txt") == ["new.txt"]
        # Nothing and spaces are no names.
        v.press("ctrl-r", "ctrl-a", "spc", "ret")
        assert selected(v, "new.txt") == ["new.txt"]

        # A click somewhere else takes the name: in its own window, and in
        # another one, which comes to the front then.
        v.press("ctrl-r", "a")
        v.click(300, 320)
        assert names(v, "a.txt", "new.txt") == ["a.txt"]
        v.press("a", "ctrl-r", "b")
        v.click(200, 41)
        v.move_to(*AWAY)
        # Until the next tick it is only the text of a field, not inverted.
        v.wait_for(lambda: SMALL.find(inverted(v.picture()), "b.txt"))

        # Its folder gets a new name, and the window with it. Then only the
        # case of the letters is another one.
        for name, keys in ("Dot", ("shift-d", "o", "t")), ("dot", "dot"):
            v.press("d", "ctrl-r", *keys, "ret")
            assert selected(v, name) == [name]
            v.click(400, 228)
            v.move_to(*AWAY)
            assert shows(v, name) and names(v, "b.txt") == ["b.txt"]
            v.click(200, 41)
            v.move_to(*AWAY)

        # These can't be names. What was typed stays there, to go on with.
        taken = "There is something of that name already."
        for keys, line in (("a/b", "A name can't contain any of these:"),
                           ("a.", "It can't end with a dot either."),
                           ("hello.txt", taken), ("test", taken),
                           ("text.txt", taken),     # this is read-only
                           ("test  ", taken),
                           ("trash", "This name belongs to the trash.")):
            v.press("ctrl-r")
            type_text(v, keys + "\n")
            says(v, line)
            v.press("x")
            v.settle()
            assert SMALL.find(v.picture(), keys + "x"), keys
            v.press("esc")
        assert selected(v, "dot") == ["dot"]

        # Another system may begin a name with a space. Without a new one that
        # stays.
        v.press("spc", "ctrl-r", "ret")

        # New folders get their names at once.
        for name in "one", "two":
            v.press("ctrl-n", *name, "ret")
        v.press("ctrl-n")
        v.settle()
        assert SMALL.find(inverted(v.picture()), "New Folder")
        v.press("ret", "ctrl-n", "esc")
        assert selected(v, "New Folder 2") == ["New Folder 2"]

        # If no name would do, the old one stays at once. Closing the window
        # doesn't wait for a better one either.
        click(v, "lorem.txt")
        v.press("ctrl-r", "x")
        v.cmd("rm lorem.txt")
        v.press("ret")
        says(v, "“lorem.txt” can't be renamed.", "It isn't there any more.")
        # The next tick reads the folder again. Then all is in its place.
        v.wait_for(lambda: not names(v, "x.txt", "lorem.txt"))
        # text.txt is there now, and a second click there would open it.
        click(v, "bin")
        click(v, "text.txt")
        v.press("ctrl-r", "ctrl-a")
        type_text(v, "test")
        v.press("ctrl-w")
        says(v, "“text.txt” can't be renamed.", taken)
        assert not shows(v, "OctoOS")
        check(v)
        there = files(v)
        assert there["/text.txt"] == b"text"
        assert there["/dot/b.txt"] == b"other"
        assert there["/ space.txt"] == b"space"
        assert {"/one/", "/two/", "/New Folder/",
                "/New Folder 2/"} <= set(there)


# ---- moving, copying and deleting -------------------------------------------

def test_moving(image):
    def setup(v):
        v.mtools("mmd", "::/docs", "::/letters")
        for name in ("one.txt", "zwei.txt", "docs/one.txt", "letters/x.txt",
                     "docs/TRASH"):
            v.put("/" + name, name.encode())

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)

        # Two of them onto a folder, which is lit meanwhile. One name is
        # taken there.
        click(v, "one.txt")
        v.key("shift", 1)
        v.click(*on_icon(v, "zwei.txt"))
        v.key("shift", 0)
        x, y = on_icon(v, "one.txt")
        to = on_icon(v, "docs")
        v.move_to(x, y)
        v.button(1)
        v.move_to(to[0] + 60, to[1] + 26)       # between the icons
        assert selected(v, "docs") == []
        assert v.picture()[y].count("#") > 20
        v.move_to(to[0] + 10, to[1])
        v.settle()
        assert v.picture()[to[1] + 2][to[0] - 4:to[0] + 6] == "#" * 10
        v.button(0)
        says(v, "“one.txt” can't be moved.",
             "There is something of that name already.",
             "1 other has been moved.")
        assert v.cmd("cat docs/zwei.txt") == "zwei.txt"
        v.cmd("mv one.txt alone")

        # A folder into its own window, and then something out of there onto
        # the disk's icon. The line at the top of a window shows that it is
        # the target.
        click(v, "docs", 2)
        drag(v, *place(v, "docs"), 230, 230)
        v.click(200, 41)
        x, y = on_icon(v, "docs")
        v.move_to(x, y)
        v.button(1)
        v.move_to(300, 320)
        v.settle()
        assert SMALL.find(inverted(v.picture()), "free")
        v.button(0)
        says(v, "“docs” can't be moved.", "A folder can't go into itself.")
        v.click(400, 228)
        # The disk was selected last on the ground. That isn't to be seen now,
        # so it is only inverted while it is the target.
        assert selected(v, "OctoOS") == []
        x, y = on_icon(v, "OctoOS")
        v.move_to(*on_icon(v, "zwei.txt"))
        v.button(1)
        v.move_to(x, y - 14)            # the outlines don't touch its name
        assert selected(v, "OctoOS") == ["OctoOS"]
        v.move_to(x - 40, y - 14)
        assert selected(v, "OctoOS") == []
        v.move_to(x, y)
        v.button(0)
        v.move_to(*AWAY)
        v.settle()
        assert v.cmd("cat zwei.txt") == "zwei.txt"
        # It would be the trash then.
        drag(v, *on_icon(v, "TRASH"), x, y)
        says(v, "“TRASH” can't be moved.", "This name belongs to the trash.")

        # Where it is already, nothing happens.
        before = v.cmd("ls -l")
        v.click(200, 41)
        x, y = on_icon(v, "zwei.txt")
        drag(v, x, y, 200, 240)
        drag(v, x, y, *on_icon(v, "OctoOS"))
        assert v.cmd("ls -l") == before

        # Into the trash, once more with the same name, and out again.
        drag(v, x, y, *on_icon(v, "Trash"))
        v.cmd("write zwei.txt new")
        v.wait_for(lambda: SMALL.find(v.picture(), "zwei.txt"))
        v.press("z")
        choose(v, "File", "Move to Trash")
        assert v.cmd("cat 'Trash/zwei 2.txt'") == "new\n"
        click(v, "Trash", 2)
        assert names(v, "zwei.txt", "zwei 2.txt") == ["zwei.txt", "zwei 2.txt"]
        v.press("right", "right")
        assert selected(v, "zwei.txt") == ["zwei.txt"]
        open_menu(v, "File")
        assert shows(v, "Rename") and not shows(v, "Move to Trash")
        v.press("esc")
        drag(v, *on_icon(v, "zwei.txt"), *on_icon(v, "OctoOS"))
        assert v.cmd("cat zwei.txt") == "zwei.txt"
        v.press("ctrl-w")

        # The shell is in there, and OctoOS needs the other one.
        v.click(200, 41)
        v.cmd("cd letters")
        drag(v, *on_icon(v, "letters"), *on_icon(v, "Trash"))
        says(v, "“letters” can't be moved to the trash.",
             "The Terminal is in this folder now.")
        v.cmd("cd /")
        x, y = on_icon(v, "bin")
        for key in "esc", "ret":        # none of them is the dangerous one
            drag(v, x, y, *on_icon(v, "Trash"))
            says(v, "OctoOS looks for its programs in “bin”.", key=key)
            assert v.cmd("hello") == "Hello from ring 3!\n"
        drag(v, *on_icon(v, "letters"), *on_icon(v, "Trash"))
        check(v)
        there = files(v)
        for path, content in (
                ("alone", "one.txt"), ("docs/one.txt", "docs/one.txt"),
                ("zwei.txt", "zwei.txt"), ("Trash/zwei 2.txt", "new\n"),
                ("Trash/letters/x.txt", "letters/x.txt")):
            assert there["/" + path] == content.encode(), path


def test_copies(image):
    big = os.urandom(1 << 20)

    def setup(v):
        v.mtools("mmd", "::/docs", "::/docs/in", "::/docs/in/deep", "::/e")
        v.put("/docs/a.txt", b"a")
        v.put("/docs/in/b", b"b" * 5000)
        v.put("/docs/in/deep/empty", b"")
        v.put("/v1.2.txt", b"v")
        v.put("/big.bin", big)
        v.put("/bigger", big + b"!")
        fill(v, 1_100_000)

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        for _ in range(2):              # a copy, and then one of that
            v.press("d", "ctrl-d")
            v.settle()
        v.press("left", "ctrl-d")
        assert selected(v, "docs copy 3") == ["docs copy 3"]
        v.press("v", "ctrl-d")
        assert selected(v, "v1.2 copy.txt") == ["v1.2 copy.txt"]
        v.press("home")
        click(v, "big.bin")
        v.press("ctrl-d")
        v.wait_for(lambda: SMALL.find(inverted(v.picture()), "big copy.bin"),
                   60)

        # That is said at once. If there is no room for all that is in a
        # folder, nothing of it is left, not even in the trash.
        click(v, "bigger")
        v.press("ctrl-d")
        says(v, "“bigger” can't be copied.",
             "There isn't enough room on the disk.")
        v.press("d", "ctrl-d")
        says(v, "“docs” can't be copied.",
             "The disk is full, or something is wrong")
        assert "docs copy 4" not in v.cmd("ls")
        check(v)
        there = files(v)
        assert there["/big copy.bin"] == there["/big.bin"] == big
        for copy in "docs", "docs copy", "docs copy 2", "docs copy 3":
            assert there[f"/{copy}/a.txt"] == b"a"
            assert there[f"/{copy}/in/b"] == b"b" * 5000
            assert there[f"/{copy}/in/deep/empty"] == b""
        assert not any("4" in path or "Trash" in path for path in there)


def test_emptying_the_trash(image):
    deep = "/Trash/deep" + "/folder in a folder" * 12

    def setup(v):
        v.mtools("mmd", "::/Trash", "::/Trash/a", "::/Trash/deep",
                 *["::" + deep[:11 + 19 * (n + 1)] for n in range(12)])
        v.put(deep + "/bottom", b"x")
        v.put(deep + "/locked", b"x")
        v.put("/Trash/deep/file", b"x")
        v.put("/Trash/a/b", b"x")
        v.mtools("mattrib", "+r", "::" + deep + "/locked", "::/Trash/a")

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        click(v, "Trash", 2)
        choose(v, "System", "Empty Trash…")
        says(v, "The trash has 2 items. Delete them for", "good?",
             key="esc")
        assert "b" in v.cmd("ls Trash/a")

        # The shell keeps a folder from going, but nothing else.
        v.cmd("cd '/Trash/deep/folder in a folder'")
        choose(v, "System", "Empty Trash…")
        says(v, "The trash has 2 items. Delete them for")
        v.wait_for(lambda: see(v, "“folder in a folder” can't be"))
        says(v, "The Terminal is in this folder now.",
             "16 others have been deleted.")
        v.cmd("cd /")
        assert "deep" in v.cmd("ls Trash")
        choose(v, "System", "Empty Trash…")
        says(v, "The trash has 1 item. Delete it for good?")
        v.wait_for(lambda: "deep" not in v.cmd("ls Trash"))
        assert shows(v, "0 items", SMALL)
        check(v)
        assert files(v, "/Trash") == {"/": None, "/Trash/": None}


def test_long_names_and_the_delete_key(image):
    with VM(image, args=RTC, setup=lambda v: v.put(
            "/Haus am Meer.bmp", b"no picture")) as v:
        open_disk(v)
        # As icons, too, copies can be told apart: the end of a name is there.
        v.press("ctrl-n")
        type_text(v, "Holidays 2026\n")
        v.press("ctrl-d")
        assert len(selected(v, "copy")) == 1
        v.press("left", "ctrl-d")
        assert selected(v, "copy 2") == ["copy 2"]
        assert len(SMALL.find(v.picture(), "copy")) == 1
        found = find(v, ".bmp")
        assert found and find(v, "Haus")[1] == found[1]
        # In a list there is room for all of it.
        choose(v, "View", "as List")
        assert selected(v, "Holidays 2026 copy 2")
        assert find(v, "Haus am Meer.bmp")

        # Delete puts what is selected into the trash, once and not from
        # there. Backspace may be meant for a letter.
        v.press("backspace", "delete", "delete")
        v.settle()
        assert list_of(v, "/Trash") == {"Holidays 2026 copy 2"}
        assert {"Holidays 2026", "Holidays 2026 copy"} <= list_of(v, "/")
        click(v, "Trash", 2)
        v.press("h", "delete")
        assert selected(v, "Holidays 2026 copy 2")
        assert not see(v, "OK")
        check(v)


def test_a_move_that_was_cut_short(image):
    """The disk refuses to write in the middle of it, for a folder into the
    trash and a file out of there. Then they are in both places, and emptying
    the trash must take nothing from the other one: at once, if the disk works
    again, and after the next start, which has put it right."""
    want = {"/letters/dear.txt": b"dear" * 999, "/letters/old/x": b"x",
            "/diary.txt": b"diary" * 999}

    def setup(v):
        v.mtools("mmd", "::/Trash", "::/letters", "::/letters/old")
        v.put("/Trash/letters", b"")        # so there it is "letters 2"
        for path, content in want.items():
            v.put(path if path[1] == "l" else "/Trash" + path, content)

    for name, writes, icon, restart in (("letters", 2, "Trash", True),
                                        ("letters", 2, "Trash", False),
                                        ("diary.txt", 1, "OctoOS", True),
                                        ("diary.txt", 1, "OctoOS", False)):
        def with_rules(v):
            setup(v)
            error = 'iotype = "write"\nerrno = "5"\n'
            with open(v.dir + "/rules", "w") as f:
                if restart:             # it never writes again
                    f.write(rules_from("write_aio", writes + 1, error))
                    return
                # Neither this write nor the two that should undo it.
                error += 'once = "on"\n'
                f.write(rules_from("write_aio", writes + 3, error))
                for n in writes + 2, writes + 3:
                    f.write('[inject-error]\nevent = "write_aio"\n'
                            f'state = "{n}"\n' + error)

        with VM(image, args=RTC, setup=with_rules, drive=FAULTY) as v:
            open_disk(v)
            if icon == "OctoOS":
                click(v, "Trash", 2)
            drag(v, *on_icon(v, name), *on_icon(v, icon))
            says(v, f"“{name}” can't be moved", "be in both places now")
            if restart:
                v.poweroff()
                with open(v.dir + "/rules", "w"):
                    pass                    # a disk without errors again
                v.start()
                open_disk(v, start_and_read)
            elif icon == "Trash":           # the disk's window is in front
                v.settle()
            else:
                v.press("ctrl-w")
                v.settle()
            assert names(v, name) == [name]
            choose(v, "System", "Empty Trash…")
            says(v, "The trash has")
            v.wait_for(lambda: not {"letters", "diary.txt"} &
                       set(v.cmd("ls Trash").split()))
            check(v)
            there = files(v)
            assert not [path for path in there
                        if path.startswith("/Trash/") and path != "/Trash/"]
            for path, content in want.items():
                if path != "/diary.txt" or name == "diary.txt":
                    assert there[path] == content, (name, path)


def test_a_full_disk_and_one_that_is_write_protected(image):
    def setup(v):
        v.mtools("mmd", "::/docs")
        v.put("/docs/a", b"x" * 3000)
        v.put("/text.txt", b"x")
        fill(v, 0)

    with VM(image, args=RTC, setup=setup) as v:
        # No room for a trash. But there has to be a way to get some.
        open_disk(v)
        assert shows(v, "0 KB free", SMALL)
        v.press("ctrl-n")
        says(v, "There can't be a new folder here.")
        for key in "esc", "ret", None:
            click(v, "docs")
            choose(v, "File", "Move to Trash")
            says(v, "The disk is full, so there is no room for",
                 "a trash. Delete “docs” for good instead?", key=key)
            assert "a" in v.cmd("ls docs")
        answer(v, "Delete")
        v.wait_for(lambda: SMALL.find(v.picture(), "6 KB free"))
        click(v, "text.txt")
        choose(v, "File", "Move to Trash")
        assert v.cmd("cat Trash/text.txt") == "x"
        check(v)

    drive = XHCI.replace("file={}", "readonly=on,file={}")
    with VM(image, args=RTC, drive=drive) as v:
        open_disk(v)
        for keys, line in ((["ctrl-n"], "There can't be a new folder here."),
                           (["h", "ctrl-d"], "“hello.txt” can't be copied."),
                           (["ctrl-r", "x", "ret"],
                            "“hello.txt” can't be renamed.")):
            v.press(*keys)
            says(v, line, "The disk can only be read. Perhaps it is")
        assert selected(v, "hello.txt") == ["hello.txt"]
        choose(v, "File", "Move to Trash")
        says(v, "There is no trash, and none can be made.")
        assert v.cmd("cat hello.txt").startswith("Hello")


def test_many_files_in_little_memory(image):
    def setup(v):
        v.mtools("mmd", "::/many")
        out = v.dir + "/many"
        os.mkdir(out)
        for n in range(300):
            with open(f"{out}/number {n:03}" + ".txt" * (n % 2), "w") as f:
                f.write("x" * n)
        v.mtools("mcopy", *[f"{out}/{name}" for name in os.listdir(out)],
                 "::/many/")
        # More than there is memory. Only the name of the first one tells
        # what it is.
        for name, first in ("music.mp3", b""), ("film.xyz", b"\0"), \
                ("story", b"a"):
            v.put("/" + name, first + b"b" * (3 << 20))

    with VM(image, args=(*RTC, "-m", "4M"), setup=setup) as v:
        open_disk(v)
        for name in "music.mp3", "film.xyz":
            click(v, name, 2)
            says(v, f"“{name}” can't be shown.",
                 "OctoOS only knows texts, sheets,", "and .bmp).")
        click(v, "story", 2)
        says(v, "“story” is too long. A text can have")
        click(v, "many", 2)
        assert shows(v, "300 items", SMALL)
        assert names(v, "number 000", "number 007.txt") == \
            ["number 000", "number 007.txt"]
        # Of the fourth row only the icons can be seen. A click there leaves
        # everything where it is.
        x, y = on_icon(v, "number 008")
        v.click(x, y + 52)
        assert names(v, "number 000", "number 004") == \
            ["number 000", "number 004"]
        v.press("right", "left")
        assert selected(v, "number 012") == ["number 012"]
        # Nor does one that ends the renaming, though that scrolls.
        v.press("home", "n", "ctrl-r", "z")
        v.click(*on_icon(v, "number 006"))
        v.move_to(*AWAY)
        assert selected(v, "number 299.txt", "z") == ["z"]
        assert shows(v, "300 items", SMALL)
        v.press("home", "end")
        assert names(v, "number 001.txt", "number 298", "number 299.txt") == \
            ["number 298", "number 299.txt"]
        choose(v, "View", "as List")
        v.press("ctrl-a")
        open_menu(v, "File")
        v.click(*place(v, "Move to Trash"))
        # Meanwhile the shell only gets a turn between two of them.
        v.wait_for(lambda: "number" not in v.cmd("ls many", 60), 60)
        click(v, "Trash", 2)
        assert shows(v, "300 items", SMALL)
        check(v)


def test_no_memory_to_look_again(image):
    """A window that can't show what has changed says so, until it can."""
    def setup(v):
        out = v.dir + "/many"
        os.mkdir(out)
        for n in range(350):
            with open(f"{out}/a file with a rather long name {n}", "w"):
                pass
        v.mtools("mcopy", "-s", out, "::/")

    sentence = "Not enough memory to show what has changed"
    with VM(image, args=(*RTC, "-m", "4M"), setup=setup) as v:
        open_disk(v)
        click(v, "many", 2)
        assert shows(v, "350 items", SMALL)
        choose(v, "OctoOS", "Paint")
        for _ in range(200):
            v.press("ctrl-n")
            if shows(v, "There isn't enough memory for another"):
                break
        else:
            assert False, "there was always room"
        v.press("ret")
        click(v, "OctoOS", 2)
        click(v, "many", 2)
        v.press("ctrl-n")
        assert shows(v, sentence, SMALL) and not see(v, "350 items", SMALL)
        assert "New Folder" in list_of(v, "many")
        for _ in range(8):
            v.click(300, 335)           # a picture that is behind it
            v.press("ctrl-w")
        v.wait_for(lambda: see(v, "351 items", SMALL), 30)
        assert not see(v, sentence, SMALL)
        assert find(v, "New Folder")


# ---- work that takes long ---------------------------------------------------

def slow(v, n, only_writes=False):
    """Only n reads and writes of the disk in a second, or with 0 as many as it
    can. So work takes long, however fast this computer is."""
    n = f"0 0 {n}" if only_writes else f"{n} 0 0"
    v.monitor(f"block_set_io_throttle ide0-hd0 0 0 0 {n}")


def bar(v, text):
    """How much of the bar below this text is black. All of it is 256."""
    picture = v.picture()
    for x, y in SYSTEM.find(picture, text):
        row = picture[y + 28][x + 3:]
        return len(row) - len(row.lstrip("#"))
    return 0


def wait_for_work(v, text, black=0):
    """Until there is a dialog that says this, and the bar is so long."""
    v.wait_for(lambda: see(v, "Stop") and see(v, text), 60)
    v.wait_for(lambda: not black or bar(v, text) >= black, 60)


def hold_stop(v):
    """Press the button Stop, but don't let it go yet. The work stands still
    meanwhile. Until then the disk hardly does anything, or all could be done
    before the button is down."""
    slow(v, 10)
    x, y = see(v, "Stop")
    v.move_to(x + 10, y + 5)
    v.button(1)
    slow(v, 60)
    v.settle()


def let_go(v, stop):
    """On the button, or beside it: then it hasn't been pressed."""
    if not stop:
        v.move_to(*AWAY)
    v.button(0)


def press_esc(v):
    """That is the button Stop, too. The disk stays slow until it has worked: a
    fast one could be done with all the rest before anybody looks for a key."""
    v.press("esc")
    v.wait_for(lambda: not SYSTEM.find(v.picture(), "Stop"), 60)
    slow(v, 0)


def pointer_in_bar(v):
    """What the pointer looks like in the menu bar, where nothing else is. A
    picture can be taken while it is being drawn, so two have to be the same."""
    v.move_to(400, 10)
    looks = before = [""]
    while looks != before or "#" not in "".join(looks):
        before = looks
        looks = [row[390:420] for row in v.picture()[1:19]]
    return looks


def list_of(v, path):
    """The names in a folder, also while the disk is slow. But if it gets more
    and more of them, this doesn't end."""
    lines = v.cmd(f"ls '{path}'", 60).splitlines()
    return {line.rsplit("  ", 1)[0] for line in lines} - {".", ".."}


def before_and_after(v):
    """What there is on the disk now, for a comparison."""
    there = files(v)
    os.rename(v.dir + "/all", v.dir + "/before")
    return there


def watch_a_copy(v):
    """Duplicate what is selected. Returns how long it takes, by this
    computer's clock, and the pictures of the screen meanwhile."""
    start, pictures = time.time(), []
    v.press("ctrl-d")
    # The key has come, so from now on it only rests when all is done.
    before = v.screen_state()["quiet"]
    while v.screen_state()["quiet"] < before + 5:
        pictures.append(v.picture())
    return time.time() - start, pictures


def test_stopping_a_copy(image):
    def setup(v):
        no_examples(v)
        v.mtools("mmd", "::/few", "::/letters", "::/letters/old",
                 "::/letters/old/older")
        v.put("/few/words", b"few")
        v.put("/test/lines", b"0123456789 " * 7000)
        v.put("/test/much", b"cat test/lines\n" * 1000)
        for folder in "", "old/", "old/older/":
            for n in range(20):
                v.put(f"/letters/{folder}{n}", f"{folder}{n}".encode() * 300)
        v.before = before_and_after(v)

    clock = "-rtc", "base=2026-12-29T14:05:54,clock=vm"
    with VM(image, args=clock, setup=setup) as v:
        open_disk(v)
        choose(v, "OctoOS", "Terminal")
        drag(v, *place(v, "Terminal"), 300, 200)
        v.click(100, 60)
        click(v, "few")
        v.key("shift", 1)
        v.click(*on_icon(v, "letters"))
        v.key("shift", 0)
        arrow = pointer_in_bar(v)
        slow(v, 100)
        # The Esc comes before there is a dialog, so it doesn't stop anything.
        before = v.screen_state()["queued"]
        v.monitor("sendkey ctrl-d 20\nsendkey esc 20")
        v.wait_for(lambda: v.screen_state()["queued"] == before + 2)

        # Everything else goes on: the clock and the Terminal. But it can't be
        # used, as the pointer shows. Enter isn't meant for this dialog.
        wait_for_work(v, "Copying 2 items")
        assert pointer_in_bar(v) != arrow
        v.press("ret")
        v.send("ticker\r")
        v.wait_for(lambda: TERMINAL.find(v.picture(), "[tick]"), 30)
        v.wait_for(lambda: see(v, "14:06"), 30)
        v.wait_for(lambda: b"ticker done" in v.out, 30)
        wait_for_work(v, "Copying", 30)

        # Nothing happens while the button is down, nor if it isn't let go
        # there. The folders come first, as they are the oldest there.
        hold_stop(v)
        first = "letters copy/old/older"
        there, black = list_of(v, first), bar(v, "Copying")
        assert there and list_of(v, first) == there
        let_go(v, stop=False)
        v.wait_for(lambda: bar(v, "Copying") > black, 60)

        # The folder that is complete stays, the other one goes away again.
        # What somebody else has made isn't selected with the copy.
        hold_stop(v)
        v.cmd("write few2 x", 60)
        slow(v, 30)
        let_go(v, stop=True)
        v.wait_for(lambda: see(v, "Removing the unfinished copy"), 30)
        assert not see(v, "Stop")
        black = bar(v, "Removing")
        v.press("esc")
        v.wait_for(lambda: bar(v, "Removing") < black, 30)
        slow(v, 0)
        v.settle()
        assert not see(v, "Removing the unfinished copy")
        assert selected(v, "few copy", "few2", "letters", "bin") == \
            ["few copy"]
        assert shows(v, "8 items", SMALL)
        assert pointer_in_bar(v) == arrow

        # Looking into a folder can be stopped as well. Esc is the button.
        click(v, "letters")
        slow(v, 10)
        v.press("ctrl-i")
        wait_for_work(v, "Looking into “letters”")
        press_esc(v)
        v.settle()
        assert not see(v, "Stop") and not see(v, "Kind: folder")
        assert selected(v, "few copy", "letters") == ["letters"]
        v.press("ctrl-i")
        says(v, "Kind: folder", "in 62 items")

        # A program that prints without end leaves time for the work. (It isn't
        # slowed down itself, as only writing is slow now.)
        v.send("do test/much\r")
        slow(v, 60, only_writes=True)
        v.press("ctrl-d")
        wait_for_work(v, "Copying “letters”", 40)
        press_esc(v)
        v.send("\x03")
        v.expect("^C")
        v.settle()
        assert shows(v, "8 items", SMALL)
        check(v)
        assert files(v) == v.before | {"/few2": b"x\n", "/few copy/": None,
                                       "/few copy/words": b"few"}


def test_one_large_file(image):
    """The bar moves within it, and so does Stop. A program in the background
    and the clock go on."""
    film = os.urandom(4 << 20)

    def setup(v):
        v.put("/film.avi", film)
        v.put("/other", b"other")
        v.before = before_and_after(v)

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        for how in "stop", "taken", "done":
            click(v, "film.avi")
            slow(v, 5000)
            v.press("ctrl-d")
            wait_for_work(v, "Copying “film.avi”", 20)
            # It is in the first line, and not once more below the bar.
            x, y = see(v, "Copying “film.avi”")
            assert not any(row[x:x + 100].count("#") for row in
                           v.picture()[y + 40:y + 60])
            assert "film copy.avi" not in v.cmd("ls", 60)
            if how == "stop":
                hold_stop(v)
                black = bar(v, "Copying")
                assert 20 < black < 230
                let_go(v, stop=True)
                slow(v, 0)
                v.settle()
                assert not see(v, "Stop")
                assert "film copy.avi" not in v.cmd("ls")
            elif how == "taken":
                # Somebody else is faster. What he has made stays.
                v.cmd("write 'film copy.avi' mine", 60)
                slow(v, 0)
                v.wait_for(lambda: see(v, "“film.avi” can't be copied."), 120)
                says(v, "There is something of that name already.")
                assert v.cmd("cat 'film copy.avi'") == "mine\n"
                v.cmd("rm 'film copy.avi'")
                # The icons behind it move when the window follows.
                v.wait_for(lambda: not find(v, "film copy.avi"))
            else:
                # The copy is one of what was there at the start.
                v.cmd("cp other film.avi", 60)
                slow(v, 0)
                v.wait_for(lambda: "film copy.avi" in v.cmd("ls", 60), 120)
                v.settle()
                assert selected(v, "film copy.avi") == ["film copy.avi"]
        check(v)
        assert files(v) == v.before | {"/film.avi": b"other",
                                       "/film copy.avi": film}


def test_half_a_file(image):
    """What can't be read to its end isn't copied, and isn't shown."""
    def setup(v):
        v.put("/STORY.TXT", b"a line of text\n" * 10_000)
        v.put("/tale", b"a line of text\n" * 10_000)
        v.before = before_and_after(v)
        fail_to_read(v, b"STORY   TXT", 100_000)

    with VM(image, args=RTC, setup=setup, drive=FAULTY) as v:
        open_disk(v)
        click(v, "STORY.TXT")
        v.press("ctrl-d")
        says(v, "“STORY.TXT” can't be copied.",
             "Something is wrong with the disk.")
        click(v, "STORY.TXT", 2)
        says(v, "“STORY.TXT” can't be read.")
        # A large one without an ending is only looked into if somebody opens
        # it, as a folder may be full of them.
        click(v, "tale")
        v.press("ctrl-i")
        says(v, "Kind: document")
        click(v, "tale", 2)
        assert shows(v, "tale") and SMALL.find(v.picture(), "a line of text")
        check(v)
        assert files(v) == v.before


def test_no_room_for_a_copy(image):
    """If that is clear from the beginning, it is said before anything is
    done."""
    def setup(v):
        v.mtools("mmd", "::/docs")
        v.put("/docs/a", bytes(90_000))
        v.put("/docs/b", bytes(90_000))
        v.put("/film.avi", bytes(400_000))
        fill(v, 150_000)
        v.before = before_and_after(v)

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        for names, line in ((["film.avi"], "“film.avi” can't be copied."),
                            (["docs", "hello.txt"],
                             "“docs” and 1 more can't be copied."),
                            (["docs"], "“docs” can't be copied.")):
            click(v, names[0])
            v.key("shift", 1)
            for name in names[1:]:
                v.click(*on_icon(v, name))
            v.key("shift", 0)
            v.press("ctrl-d")
            says(v, line, "There isn't enough room on the disk.")
            assert selected(v, *names) == names
        check(v)
        assert files(v) == v.before


def test_stopping_moves_and_deletions(image):
    def setup(v):
        v.mtools("mmd", "::/many", "::/many/box")
        for n in range(40):
            v.put(f"/many/n{n:02}", b"%d" % n * 500)
        v.put("/many/box/n00", b"old")
        v.before = before_and_after(v)

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        click(v, "many", 2)
        v.press("ctrl-a")
        v.key("shift", 1)
        v.click(*on_icon(v, "box"))
        v.key("shift", 0)
        slow(v, 60)
        v.drag(*on_icon(v, "n00"), *on_icon(v, "box"))
        v.move_to(*AWAY)
        wait_for_work(v, "Moving 40 items", 40)
        hold_stop(v)
        let_go(v, stop=True)
        slow(v, 0)

        # What wasn't possible is still told.
        v.wait_for(lambda: see(v, "“n00” can't be moved."))
        moved = list_of(v, "many/box")
        says(v, "There is something of that name already.",
             f"{len(moved) - 1} others have been moved.")
        rest = list_of(v, "many")
        assert moved | rest == {"box", *(f"n{n:02}" for n in range(40))}
        assert moved & rest == {"n00"} and len(rest) > 2
        assert shows(v, f"{len(rest)} items", SMALL)

        # All of it into the trash, and only a part of that is deleted.
        v.press("ctrl-a")
        choose(v, "File", "Move to Trash")
        v.wait_for(lambda: not list_of(v, "many"))
        click(v, "Trash")
        choose(v, "System", "Empty Trash…")
        slow(v, 20)
        v.press("ret")
        wait_for_work(v, "Looking through the disk")
        wait_for_work(v, "Emptying the trash", 20)
        press_esc(v)
        v.settle()
        assert not see(v, "Stop") and selected(v, "Trash") == ["Trash"]
        left = list_of(v, "Trash")
        click(v, "Trash", 2)
        assert shows(v, "Trash") and shows(v, f"{len(left)} items", SMALL)
        check(v)
        there = files(v, "/Trash")
        assert {path.split("/")[2] for path in there if path[1:]} == \
            {"", *left}
        assert 3 < len(there) < 44, len(there)
        for path in there:
            if path[-1] != "/":     # it was in there, or has been moved there
                at = path.replace("Trash", "many")
                assert there[path] == \
                    v.before.get(at, v.before[at.replace("box/", "")])


def test_a_folder_that_cannot_be_read(image):
    """A copy without what is in it would be no copy. All else is copied, and
    can be stopped as before."""
    songs = {f"song {n}" for n in range(40)}

    def setup(v):
        v.mtools("mmd", "::/letters", "::/music")
        v.put("/letters/dear.txt", b"dear")
        v.mtools("mmd", "::/letters/old")
        v.put("/letters/old/FINDME", b"x")
        for name in songs:
            v.put("/music/" + name, name.encode())
        with open(v.img, "rb") as f:
            sector = f.read().index(b"FINDME") // 512
        with open(v.dir + "/rules", "w") as f:
            f.write(f'[inject-error]\nevent = "read_aio"\n'
                    f'sector = "{sector}"\nerrno = "5"\n')

    def copies_songs():
        picture = v.picture()
        return SMALL.find(picture, "song") and all(
            SYSTEM.find(picture, text) for text in ("Copying 2 items", "Stop"))

    with VM(image, args=RTC, setup=setup, drive=FAULTY) as v:
        open_disk(v, start_and_read)
        click(v, "letters")
        v.key("shift", 1)
        v.click(*on_icon(v, "music"))
        v.key("shift", 0)
        slow(v, 60)
        v.press("ctrl-d")
        v.wait_for(copies_songs, 60)
        slow(v, 0)
        says(v, "“letters” can't be copied.",
             "Something is wrong with the disk.", "1 other has been copied.")
        assert "letters copy" not in list_of(v, "/")
        assert list_of(v, "music copy") == songs


def test_others_change_what_is_worked_on(image):
    """The shell does it while the button is held, so nothing depends on who
    is faster."""
    all_names = {f"n{n:02}" for n in range(20)}
    old = {f"{n}" for n in range(100)}

    def setup(v):
        v.mtools("mmd", "::/letters", "::/Trash", "::/Trash/more")
        for name in all_names:
            v.put(f"/letters/{name}", name.encode())
        v.put("/Trash/more/x", b"x")
        # So many that they aren't gone before the button is pressed, however
        # long that takes.
        os.mkdir(v.dir + "/old")
        for name in old:
            with open(f"{v.dir}/old/{name}", "w") as f:
                f.write("old")
        v.mtools("mcopy", "-s", v.dir + "/old", "::/Trash")

    def begin_a_copy(v):
        slow(v, 60)
        v.press("l", "ctrl-d")
        wait_for_work(v, "Copying “letters”", 60)
        hold_stop(v)

    def end(v, stop):
        let_go(v, stop)
        slow(v, 0)
        v.settle()

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        begin_a_copy(v)
        v.cmd("mv letters elsewhere", 60)
        end(v, stop=False)
        says(v, "“letters” can't be copied.",
             "Something in it has changed meanwhile.")
        assert "letters copy" not in list_of(v, "/")
        v.cmd("mv elsewhere letters")
        v.wait_for(lambda: SMALL.find(v.picture(), "letters"))

        # Of the copy, only what belongs to it goes away again.
        begin_a_copy(v)
        v.cmd("mv letters 'letters copy'", 60)
        end(v, stop=False)
        says(v, "“letters” can't be copied.",
             "A part of the copy is still there.",
             "There is something else in it now.")
        assert list_of(v, "letters copy") == {"letters"}
        v.cmd("mv 'letters copy/letters' .")
        v.cmd("rm 'letters copy'")
        assert list_of(v, "letters") == all_names
        v.wait_for(lambda: SMALL.find(v.picture(), "letters") and
                   not SMALL.find(v.picture(), "copy"))

        # A copy that isn't complete and can't be found is told as well.
        begin_a_copy(v)
        v.cmd("mv 'letters copy' part", 60)
        end(v, stop=True)
        says(v, "“letters” can't be copied.",
             "The copy has been moved or changed.", "It isn't complete.")
        assert len(list_of(v, "part")) > 2
        assert "letters copy" not in list_of(v, "/")

        # Nor does a copy replace anything.
        click(v, "letters", 2)
        v.press("ctrl-a")
        slow(v, 60)
        v.press("ctrl-d")
        wait_for_work(v, "Copying 20 items")
        x, y = see(v, "Stop")
        hold_stop(v)
        name, = [name for name in all_names if any(
            at[0] < x and abs(at[1] - y) < 9
            for at in SMALL.find(v.picture(), name))]
        v.cmd(f"write 'letters/{name} copy' mine", 60)
        end(v, stop=False)
        says(v, f"“{name}” can't be copied.",
             "There is something of that name already.",
             "19 others have been copied.")
        assert v.cmd(f"cat 'letters/{name} copy'") == "mine\n"

        # What is taken out of the trash in time isn't deleted, and nothing
        # else is left there.
        def is_full():
            """The menu doesn't know at once what the shell has done."""
            open_menu(v, "System")
            v.settle()
            full = see(v, "Empty Trash…")
            v.press("esc")
            return full

        def begin_to_empty(v):
            v.wait_for(is_full)
            choose(v, "System", "Empty Trash…")
            slow(v, 40, only_writes=True)
            v.press("ret")
            wait_for_work(v, "Emptying the trash", 5)
            hold_stop(v)

        begin_to_empty(v)
        v.cmd("mv Trash/old saved", 60)
        end(v, stop=False)
        assert not see(v, "Stop") and not list_of(v, "Trash")
        saved = list_of(v, "saved")
        assert 1 < len(saved) < len(old)

        # What is put there in the place of something that is gone already is
        # noticed at the end.
        v.cmd("mv saved Trash")
        begin_to_empty(v)
        v.cmd("write Trash/saved/new x", 60)
        end(v, stop=False)
        says(v, "“saved” can't be deleted.", "There is still something in it.",
             f"{len(saved)} others have been deleted.")
        v.cmd("mv Trash/saved .")
        check(v)
        there = files(v)
        assert {path: there[path] for path in there if "saved" in path} == \
            {"/saved/": None, "/saved/new": b"x\n"}
        for n in all_names:
            assert there[f"/letters/{n}"] == n.encode()
            assert there[f"/letters/{n} copy"] == (
                b"mine\n" if n == name else n.encode())


def test_long_work_without_an_fpu(image):
    """How far it is can be calculated on every computer."""
    def setup(v):
        v.mtools("mmd", "::/letters")
        for n in range(60):
            v.put(f"/letters/{n}", b"x")

    with VM(image, args=(*RTC, *NO_FPU), setup=setup) as v:
        open_disk(v)
        click(v, "letters")
        slow(v, 60)
        v.press("ctrl-d")
        wait_for_work(v, "Copying “letters”", 30)
        assert bar(v, "Copying") < 256
        press_esc(v)
        v.settle()
        assert shows(v, "OctoOS") and not see(v, "Stop")
        assert "letters copy" not in list_of(v, "/")


def test_quick_work_shows_no_dialog(image):
    with VM(image, args=RTC, setup=lambda v: v.put("/few", b"x")) as v:
        open_disk(v)
        # Long enough for some pictures: something that flashes up could be
        # seen. If this computer is too busy for that, it doesn't count.
        slow(v, 50)
        count = 0
        for _ in range(40):
            v.press("f")
            v.settle()
            took, pictures = watch_a_copy(v)
            if took < 1:
                assert not any(SYSTEM.find(picture, "Stop")
                               for picture in pictures)
                count += len(pictures)
            if count >= 30:
                break
            # With each copy that is there, it takes longer to find a name.
            v.cmd("rm 'few copy'")
        else:
            assert False, "this computer is too slow for the test"


def test_work_that_is_nearly_done_shows_no_dialog(image):
    """The large file takes more than a second, but only to write. After that
    there isn't much left. How fast the disk has to be for that depends on this
    computer, so it is tried. A slow one needs too long for so much, however
    fast the disk is."""
    sizes = [300_000, 150_000, 75_000]

    def setup(v):
        v.mtools("mmd", "::/two")
        v.put("/two/b", b"x")
        for size in sizes:
            v.put(f"/{size}", bytes(size))

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        v.cmd(f"cp {sizes[0]} two/a", 30)
        click(v, "two", 2)
        writes, tries = 300, []
        for _ in range(16):
            if writes > 1500 and len(sizes) > 1:
                sizes.pop(0)
                v.cmd(f"cp {sizes[0]} two/a", 30)
                v.settle()
                writes = 300
            v.press("ctrl-a")
            slow(v, writes, only_writes=True)
            took, pictures = watch_a_copy(v)
            dialog = any(SYSTEM.find(picture, "Stop") for picture in pictures)
            if took > 1 and not dialog:
                break
            tries.append((sizes[0], writes, took, dialog))
            writes = int(writes * 1.3 if dialog else writes / 1.3)
            slow(v, 0)
            choose(v, "File", "Move to Trash")
        else:
            assert False, tries
