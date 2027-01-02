"""The folder in the question for a name: a list to choose another one."""

from desktop import (AWAY, SYSTEM, W, asks_where, choose, inverted, see, trim,
                     type_text)
from octo import LITTLE, VM
from test_desktop import RTC
from test_files import click, list_of, no_examples, open_disk, says
from test_lists import box_around, row_of
from test_storage import check

LONG = "A folder with a name that is so long that nobody would want to type " \
    "all of it, but somebody has done it all the same"
TITLE = "Open windows"


def shows(v, anchor, *names):
    """Does the open list have exactly these rows? A space before a name means
    that it is a step further to the right, and ✓ that it is the folder that is
    chosen now. The anchor is one of them that is only there."""
    left, top, _, high = box_around(v, anchor)
    rows = v.picture()[top + 1:top + high - 1]
    right = next(x for x in range(left + 1, W)
                 if all(row[x] == "#" for row in rows))
    inside = [row[left + 1:right] for row in rows]
    assert len(inside) == 16 * len(names), (len(inside) / 16, names)
    for i, name in enumerate(names):
        rows = inside[16 * i:16 * i + 16]
        if rows[0][0] == "#":                   # where the keys are
            rows = inverted(rows)
        text = name.lstrip("✓ ")
        step = len(name.lstrip("✓")) - len(text)
        at = 4 if text == TITLE else 15 + 12 * step
        assert trim(row[at:] for row in rows) == trim(SYSTEM.draw(text)), name
        assert all("#" not in row[1 if name[0] != "✓" else 14:at]
                   for row in rows), name
        assert any("#" in row[:14] for row in rows) == \
            (name[0] == "✓" or text == TITLE), name


def open_list(v):
    """A click on its arrow, which is in front of this."""
    x, y = see(v, "as:")
    v.click(x - 20, y + 5)
    v.move_to(*AWAY)
    v.settle()


def test_choosing_a_folder(image):
    def setup(v):
        v.mtools("mmd", "::/Letters", "::/Letters/2026", "::/Letters/2025",
                 "::/Letters/2026/May", "::/Pictures", "::/Trash",
                 "::/Pictures/Ships")
        v.put("/Letters/a file.txt", b"x")

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        click(v, "Pictures", 2)
        click(v, "Ships", 2)
        choose(v, "OctoOS", "Notes")
        type_text(v, "Dear Ada")
        v.press("ctrl-s")
        assert asks_where(v, "Save this text in", "Ships")
        type_text(v, "ada")

        # With the mouse: what is around it, and the other windows. Programs
        # and the trash are in no list.
        open_list(v)
        shows(v, "Pictures", "OctoOS", " Pictures", "✓  Ships")
        x, y = max(SYSTEM.find(v.picture(), "OctoOS"), key=lambda at: at[1])
        v.click(x + 5, y + 5)               # (the other one is a title)
        v.move_to(*AWAY)
        assert asks_where(v, "Save this text in", "OctoOS")
        open_list(v)
        everything = ("✓OctoOS", " examples", " Letters", " Pictures", " test",
                      " web", TITLE, " Pictures/Ships")
        shows(v, "Letters", *everything)
        # Beside it, nothing changes.
        v.click(300, 335)
        assert asks_where(v, "Save this text in", "OctoOS")

        # With the keys, as in Web.
        v.press("down", "l", "ret", "up")
        v.settle()
        shows(v, "2025", "OctoOS", "✓ Letters", "  2025",
              "  2026", TITLE, " Pictures/Ships", " Pictures")
        v.press("down", "down", "ret")
        assert asks_where(v, "Save this text in", "2026")
        v.press("down", "down", "esc")
        assert asks_where(v, "Save this text in", "2026")
        # What has been typed is still there, and so is the caret.
        type_text(v, "!")
        v.press("ret")
        v.settle()
        assert list_of(v, "/Letters/2026") == {"May", "ada!.txt"}
        assert v.cmd("cat /Letters/2026/ada!.txt") == "Dear Ada"

        # The next time it begins there. A path starts from what is chosen.
        choose(v, "File", "Save As…")
        assert asks_where(v, "Save this text in", "2026")
        v.press("down", "up", "ret")
        assert asks_where(v, "Save this text in", "Letters")
        type_text(v, "2025/b\n")
        v.settle()
        assert list_of(v, "/Letters/2025") == {"b.txt"}
        choose(v, "File", "Save As…")
        type_text(v, "/c\n")
        v.settle()
        assert "c.txt" in list_of(v, "/")

        # It can go away while the question is there.
        v.cmd("mkdir gone")
        choose(v, "File", "Save As…")
        v.press("down", "g", "ret")
        assert asks_where(v, "Save this text in", "gone")
        v.cmd("rm gone")
        v.press("ret")
        says(v, "There is no folder “gone”.")
        assert asks_where(v, "Save this text in", "gone")
        v.press("down", "up", "ret")
        type_text(v, "d\n")
        v.settle()
        assert "d.txt" in list_of(v, "/")
        check(v)


def test_the_same_for_all(image):
    """Whatever is saved. And PDF files, too."""
    def setup(v):
        no_examples(v)
        v.mtools("mmd", "::/here")

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        for application, what, keys in (
                ("BASIC", "program", "x"), ("Paint", "picture", ""),
                ("Sheet", "sheet", "1\n"), ("Notes", "text", "x")):
            choose(v, "OctoOS", application)
            type_text(v, keys)
            for key, kind in ("ctrl-s", ""), ("ctrl-p", " as PDF"):
                v.press(key)
                if kind and what == "text":
                    what = "note"
                assert asks_where(v, f"Save this {what}{kind} in", "OctoOS")
                v.press("down", "h", "ret")
                assert asks_where(v, f"Save this {what}{kind} in", "here")
                v.press("esc" if not kind else "ret")
                v.settle()
        assert list_of(v, "/here") == {
            "New Program.pdf", "New Picture.pdf", "New Sheet.pdf",
            "New Note.pdf"}


def test_long_names_and_many_folders(image):
    """In as little memory as there can be."""
    inside = LONG[::-1].strip()

    def setup(v):
        no_examples(v)
        v.mtools("mmd", "::/many", f"::/{LONG}", f"::/{LONG}/{inside}",
                 f"::/{LONG}/{inside}/deep")
        v.mtools("mmd", *[f"::/many/number {n:03}" for n in range(200)])

    with VM(image, args=(*RTC, *LITTLE), setup=setup) as v:
        open_disk(v)
        choose(v, "OctoOS", "Notes")
        v.press("x", "ctrl-s", "down", "shift-a", "ret")
        v.settle()
        # It is as wide as it can be, and the sentence goes on beside it.
        def is_long(begin, end):
            v.settle()
            x, y = see(v, "Save this text in")
            picture = v.picture()
            return (x + 8, y + 20) in SYSTEM.find(picture, begin) and \
                SYSTEM.find(picture, end) and \
                (x + 236, y + 20) in SYSTEM.find(picture, "as:")
        assert is_long("A folder", "the same")
        v.press("down", "down", "ret")
        assert is_long(inside[:7], inside[-7:])
        v.press("down", "down", "ret")
        assert asks_where(v, "Save this text in", "deep")
        # The open list is no wider than the screen.
        v.press("up")
        left, _, wide, _ = box_around(v, "OctoOS")
        assert left >= 1 and 500 < wide < 512 - left
        v.press("home", "ret")
        assert asks_where(v, "Save this text in", "OctoOS")
        type_text(v, "deep")
        v.press("down", "m", "ret", "down", "end")
        assert row_of(v, "number 199")
        v.press("pgup", "ret")
        v.settle()
        name, = (n for n in range(200) if see(v, f"number {n:03}"))
        assert 170 < name < 190
        v.press("ret")
        v.settle()
        assert list_of(v, f"/many/number {name:03}") == {"deep.txt"}
        check(v)
