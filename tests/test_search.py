"""Find, in the windows for files: what is in a folder and further down."""

from desktop import (AWAY, OCTOPUS, SMALL, SYSTEM, inverted, open_menu, place,
                     see, type_text)
from octo import LITTLE, VM
from test_desktop import RTC
from test_files import (click, find, no_examples, on_name, open_disk, says,
                        slow)
from test_notes import Note
from test_storage import check
from test_windows import is_active


def found(v, *names):
    """Which of these are in the list, from the top to the bottom? Each only
    once: the window covers the one of the disk."""
    v.settle()
    rows = {}
    for name in names:
        at = find(v, name)
        if at:
            rows[at[1]] = name
    return [rows[y] for y in sorted(rows)]


def choose_now(v, application):
    """From the first menu, also while the desktop doesn't rest."""
    v.click(*OCTOPUS)
    v.wait_for(lambda: SYSTEM.find(v.picture(), application))
    x, y = min(SYSTEM.find(v.picture(), application))
    v.click(x + 5, y + 5)
    v.move_to(*AWAY)


def look_for(v, word):
    v.press("ctrl-f")
    assert place(v, "Find what?")
    type_text(v, word)
    v.press("ret")
    v.wait_for(lambda: SYSTEM.find(v.picture(), f"“{word}”"))


def test_names_and_texts(image):
    """In the middle of everything that can be in a file."""
    def setup(v):
        no_examples(v)
        v.mtools("mmd", "::/home", "::/home/below", "::/home/Gateway",
                 "::/home/below/deep", "::/Trash")
        for path, data in {
                "/home/1.txt": b"Through the GATE.\n",
                "/home/gate 2": b"",
                "/home/below/3.sheet": b"OctoOS sheet 1\nA1: gate\n",
                # Over the end of a piece, and of a line.
                "/home/below/4": b"x" * 4094 + b"gate",
                "/home/below/deep/5.md": b"y" * 8190 + b"to the\r\n gate",
                "/home/below/deep/gate.elf": b"\x7fELF" + bytes(100),
                # These have it, but no texts.
                "/home/no1.bmp": b"BM" + bytes(20) + b"gate",
                "/home/no2": b"gate\0", "/home/no3.pdf": b"%PDF- gate",
                # And these don't.
                "/home/no4.txt": b"gat e, get, ate\n", "/no5.txt": b"gate",
                "/Trash/no6.txt": b"gate", "/more.txt": b"gate"}.items():
            v.put(path, data)

    yes = ("1.txt", "gate 2", "3.sheet", "4", "5.md", "gate.elf", "Gateway")
    no = tuple(f"no{i}" for i in range(1, 7))
    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        click(v, "home", 2)
        look_for(v, "gate")
        v.wait_for(lambda: see(v, "in home", SMALL) and
                   not see(v, "Looking in home", SMALL))
        assert see(v, "7 items", SMALL) and is_active(v, "“gate”")
        # (What is called only 4 can't be looked for: a date has one, too.)
        assert set(found(v, *yes[:3], *yes[4:], *no)) == {*yes} - {"4"}
        # Where it is, and when it was changed.
        picture = v.picture()
        x, y, _ = find(v, "5.md")
        assert [1 for a, b in SMALL.find(picture, "home/below/deep")
                if b == y and a > x + 80]
        assert sum(b == y for _, b in SMALL.find(picture, "202")) == 1

        # Nothing here changes a file. Open is there for one that is
        # selected.
        open_menu(v, "File")
        assert not see(v, "Open") and not see(v, "Duplicate")
        v.press("esc")
        v.click(*on_name(v, "1.txt"))
        v.move_to(*AWAY)
        assert find(v, "1.txt")[2]
        open_menu(v, "File")
        assert see(v, "Open")
        for item in "Rename", "Move to Trash", "Duplicate", "Get Info":
            assert not see(v, item)
        v.press("esc", "delete")
        assert find(v, "1.txt")

        # Find Next goes to the place in the text.
        v.click(*on_name(v, "1.txt"), 2)
        v.move_to(*AWAY)
        Note(v, "1.txt")
        v.press("ctrl-k")
        v.settle()
        assert SMALL.find(inverted(v.picture()), "GATE")
        v.press("ctrl-w")
        # With the keys, too. A folder gets its window.
        rows = found(v, *yes[:3], *yes[4:])
        v.press("home", *["down"] * 20, "up", "home")
        v.settle()
        assert find(v, rows[0])[2]
        v.click(*on_name(v, "Gateway"))
        v.press("ret")
        assert is_active(v, "Gateway")
        v.press("ctrl-w")
        # Something is gone: that is said when it is wanted.
        v.cmd("rm home/1.txt")
        v.click(*on_name(v, "1.txt"), 2)
        v.move_to(*AWAY)
        says(v, "“1.txt” can't be opened.", "It isn't there any more.")
        v.press("ctrl-w")
        v.settle()

        # On the whole disk, but without the trash, and nowhere.
        v.press("ctrl-w")
        v.settle()
        look_for(v, "gate")
        v.wait_for(lambda: see(v, "8 items", SMALL))
        assert found(v, *no) == ["no5"]
        # The same once more is no other window. It is a new list.
        v.cmd("rm no5.txt")
        v.press("ctrl-e")
        look_for(v, "GATE")
        v.wait_for(lambda: see(v, "7 items", SMALL))
        open_menu(v, "Windows")
        assert see(v, "OctoOS") and not SYSTEM.find(v.picture(), "“gate”")
        v.press("esc", "ctrl-w")
        click(v, "Trash", 2)
        look_for(v, "gate")
        v.wait_for(lambda: see(v, "1 item", SMALL))
        assert found(v, *no) == ["no6"]
        check(v)


def test_it_holds_up_nobody(image):
    """It goes on while others work, and ends when its window is closed."""
    big = b"nothing in here, and a lot of it\n" * 30_000       # 1 MB

    def setup(v):
        no_examples(v)
        v.mtools("mmd", "::/a", "::/b")
        for name in "abc":
            v.put(f"/a/{name}.txt", big)
        v.put("/b/last.txt", big + "Die ÄPFEL".encode())
        v.put("/b/old.txt", "äpfel".encode("latin1"))
        # Its first letter is in two pieces.
        v.put("/b/over.txt", b"z" * 4095 + "äpfel".encode())

    with VM(image, args=(*RTC, *LITTLE), setup=setup) as v:
        open_disk(v)
        v.press("ctrl-f")
        type_text(v, "nowhere\n")
        # Most of these have a file open when they are closed. There is room
        # for 16, and for hardly any in the memory.
        v.press(*["ctrl-w", "ctrl-k"] * 30, "ctrl-w")
        v.settle(timeout=60)            # all of these wait for their turn
        slow(v, 60)
        v.press("ctrl-k")
        v.wait_for(lambda: see(v, "Looking in OctoOS", SMALL))
        choose_now(v, "Notes")
        type_text(v, "It is quick")
        v.wait_for(lambda: SMALL.find(v.picture(), "It is quick"))
        slow(v, 0)
        v.press("ctrl-a", "backspace", "ctrl-w")
        v.wait_for(lambda: see(v, "in OctoOS", SMALL) and
                   not see(v, "Looking in OctoOS", SMALL), 60)
        assert see(v, "0 items", SMALL)
        v.press("ctrl-w")
        # Small and capital letters are the same, in old texts as well.
        v.cmd("keys de")
        v.press("ctrl-f", "apostrophe")         # an ä
        type_text(v, "pfel\n")
        v.wait_for(lambda: see(v, "3 items", SMALL), 60)
        assert found(v, "last.txt", "old.txt", "over.txt") == \
            ["last.txt", "old.txt", "over.txt"]
        check(v)
