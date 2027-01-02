"""Undo and Redo in the windows for files, and copies that are made by
dragging."""

from desktop import (AWAY, SMALL, SYSTEM, answer, choose, drag, inverted,
                     open_menu, place, see, type_text)
from octo import VM
from test_desktop import RTC
from test_files import (before_and_after, click, files, find, hold_stop,
                        let_go, list_of, names, no_examples, on_icon, open_disk,
                        says, selected, shows, slow, wait_for_work)
from test_storage import check, fill


def possible(v):
    """Which of the two can be chosen in the menu?"""
    open_menu(v, "Edit")
    found = [item for item in ("Undo", "Redo") if see(v, item)]
    v.press("esc")
    return found


def undo(v, *now, times=1):
    """The step back. Then there are these files and folders, and all that came
    back is selected."""
    v.press(*["ctrl-z"] * times)
    for path in now:
        v.wait_for(lambda: path.split("/")[-1] in
                   list_of(v, path[:path.rindex("/")] or "/"), 30)
    v.settle()


def comes(v, name):
    """Until the window has seen what the shell has done."""
    v.wait_for(lambda: SMALL.find(v.picture(), name))


# ---- taking back ------------------------------------------------------------

def test_one_thing_after_the_other(image):
    def setup(v):
        no_examples(v)
        v.mtools("mmd", "::/docs", "::/docs/in", "::/Trash")
        v.put("/docs/a.txt", b"in docs")
        v.put("/a.txt", b"the letter")
        v.put("/Trash/a.txt", b"older")
        v.before = before_and_after(v)

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        assert possible(v) == []
        v.press("ctrl-z")

        # Into the trash, where it gets another name, and back with its own.
        click(v, "a.txt")
        v.press("delete")
        v.settle()
        assert list_of(v, "/Trash") == {"a.txt", "a 2.txt"}
        assert possible(v) == ["Undo"] and not find(v, "a.txt")
        undo(v, "/a.txt")
        assert v.cmd("cat a.txt") == "the letter"
        assert selected(v, "a.txt") == ["a.txt"]
        assert list_of(v, "/Trash") == {"a.txt"}
        # Once more is Redo, and so is the menu.
        assert possible(v) == ["Undo", "Redo"]
        undo(v, "/Trash/a 2.txt")
        assert possible(v) == ["Undo"]
        undo(v, "/a.txt")
        choose(v, "Edit", "Redo")
        assert v.cmd("cat 'Trash/a 2.txt'") == "the letter"
        choose(v, "Edit", "Undo")
        assert v.cmd("cat a.txt") == "the letter"

        # A folder that is moved. Its windows, and what is written in it, go
        # along both ways.
        click(v, "docs", 2)
        click(v, "a.txt", 2)
        v.press("end")
        type_text(v, ", more")
        v.click(440, 320)               # the ground: also from there
        v.cmd("mkdir 'a b'")
        v.click(25, 180)                # the disk's window
        comes(v, "a b")
        drag(v, *on_icon(v, "docs"), *on_icon(v, "a b"))
        assert list_of(v, "/a b") == {"docs"}
        v.click(440, 320)
        undo(v, "/docs")
        v.cmd("rm 'a b'")
        choose(v, "Windows", "• a.txt")
        v.press("ctrl-s")
        v.settle()
        assert v.cmd("cat docs/a.txt") == "in docs, more"
        # There it is about what is written, not about files.
        v.press("ctrl-z", "ctrl-z", "ctrl-z", "ctrl-s")
        v.settle()
        assert v.cmd("cat docs/a.txt") == "in docs"
        assert possible(v) == ["Redo"]
        v.press("ctrl-w")

        # Another name, and then a new folder with the name that it gets at
        # once, which is a part of the same step.
        v.click(25, 180)
        click(v, "a.txt")
        v.press("ctrl-r")
        type_text(v, "b\n")
        undo(v, "/a.txt")
        v.press("ctrl-y", "ctrl-n")
        assert v.cmd("cat b.txt") == "the letter"
        type_text(v, "Letters\n")
        v.wait_for(lambda: "Letters" in list_of(v, "/"))
        v.press("ctrl-z")
        v.wait_for(lambda: "Letters" not in list_of(v, "/"))
        assert "New Folder" not in list_of(v, "/")
        undo(v, "/Letters")
        assert selected(v, "Letters") == ["Letters"]
        # While the name is typed, too: first it gets that.
        v.press("ctrl-n", "x", "ctrl-z")
        v.wait_for(lambda: not {"x", "New Folder"} & list_of(v, "/"))
        v.press("esc")

        # A copy goes into the trash.
        click(v, "docs")
        v.press("ctrl-d")
        v.wait_for(lambda: "docs copy" in list_of(v, "/"))
        undo(v, "/Trash/docs copy")
        assert "docs copy" not in list_of(v, "/")
        undo(v, "/docs copy")
        undo(v, "/Trash/docs copy")

        check(v)
        there = files(v)
        assert there["/Trash/docs copy/a.txt"] == b"in docs"
        v.before["/b.txt"] = v.before.pop("/a.txt")
        v.before["/Letters/"] = None
        assert {path: data for path, data in there.items()
                if not path.startswith("/Trash/docs copy")} == v.before


def test_a_name_that_is_still_typed(image):
    """It gets it before anything is done in another window, and then that is
    the last thing."""
    def setup(v):
        no_examples(v)
        v.mtools("mmd", "::/docs")
        v.put("/docs/x.txt", b"x")

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        click(v, "docs", 2)
        x, y = place(v, "docs")
        drag(v, x, y, x, 215)
        click(v, "x.txt")
        # At once, before anything else can have happened.
        v.press("ctrl-e", "ctrl-n", *"new", "ctrl-e", "delete")
        v.wait_for(lambda: "x.txt" in list_of(v, "/Trash"))
        v.settle()
        assert "new" in list_of(v, "/")
        undo(v, "/docs/x.txt")
        assert "new" in list_of(v, "/") and not list_of(v, "/Trash")
        # From the ground, it is that which is undone.
        v.press("ctrl-e")
        click(v, "new")
        v.press("ctrl-r", *"old")
        v.settle()
        v.click(440, 320)
        undo(v, "/new")
        assert "old" not in list_of(v, "/") and possible(v) == ["Undo", "Redo"]
        assert list_of(v, "/docs") == {"x.txt"}     # that was before
        check(v)


def test_something_has_changed(image):
    """Then it is said, and nothing is lost."""
    def setup(v):
        no_examples(v)
        v.mtools("mmd", "::/docs", "::/box", "::/Trash")
        for name in "abc":
            v.put(f"/{name}.txt", name.encode() * 9)
        v.put("/docs/x", b"x")

    def again(*keys):
        """Something is done, and undone when the shell has done these."""
        *keys, command = keys
        v.press(*keys)
        v.settle()
        for line in command.split(";"):
            assert v.cmd(line.strip()) in ("", "ok\n")
        v.press("ctrl-z")

    def pick(name):
        """Select it. The last click can have been there, too, only just now:
        then it would open."""
        click(v, "bin")
        click(v, name)

    gone = "It isn't there any more."
    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        # Something else has its place.
        click(v, "a.txt")
        again("delete", "write a.txt new")
        says(v, "“a.txt” can't be put back.",
             "There is something of that name already.")
        assert v.cmd("cat a.txt") == "new\n"
        assert v.cmd("cat Trash/a.txt") == "a" * 9
        # When it is gone, the same works.
        v.cmd("rm a.txt")
        undo(v, "/a.txt")
        assert v.cmd("cat a.txt") == "a" * 9

        # It isn't there any more, or the folder that it came from, or now it is
        # another one.
        again("ctrl-z", "rm Trash/a.txt")
        says(v, "“a.txt” can't be put back.", gone)
        assert possible(v) == ["Undo"]
        click(v, "docs", 2)
        click(v, "x")
        again("delete", "rm docs")
        says(v, "“x” can't be put back.", "The folder isn't there any more.")
        assert v.cmd("cat Trash/x") == "x"
        v.wait_for(lambda: not SYSTEM.find(v.picture(), "docs"))  # its window
        v.cmd("mkdir docs")
        comes(v, "docs")
        click(v, "docs")
        again("delete", "rm Trash/docs; mkdir Trash/docs; "
              "write Trash/docs/y another folder")
        says(v, "“docs” can't be put back.", gone)
        assert "docs" not in list_of(v, "/")
        assert v.cmd("cat Trash/docs/y") == "another folder\n"

        click(v, "b.txt")
        again("ctrl-r", "d", "ret", "write b.txt another b")
        says(v, "“d.txt” can't be renamed.",
             "There is something of that name already.")
        v.cmd("rm b.txt")
        undo(v, "/b.txt")

        # A folder has its name now.
        pick("b.txt")
        again("ctrl-r", "d", "ret", "rm d.txt; mkdir d.txt")
        says(v, "“d.txt” can't be renamed.", gone)
        assert "d.txt" in list_of(v, "/")
        v.cmd("rm d.txt")
        v.cmd("write b.txt b")
        comes(v, "b.txt")

        # A new folder isn't empty any more, or a file has its name now.
        again("ctrl-n", "ret", "write 'New Folder/z' z")
        says(v, "“New Folder” can't be removed.",
             "There is still something in it.")
        v.cmd("rm 'New Folder/z'")
        v.cmd("rm 'New Folder'")
        v.cmd("write 'New Folder' not a folder")
        v.press("ctrl-z")
        says(v, "“New Folder” can't be removed.", gone)
        assert v.cmd("cat 'New Folder'") == "not a folder\n"

        # That was so before it got its name.
        v.press("ctrl-n")
        v.settle()
        v.cmd("rm 'New Folder 2'")
        v.cmd("write 'New Folder 2' nor is this")
        type_text(v, "kept\n")
        v.wait_for(lambda: "kept" in list_of(v, "/"))
        undo(v, "/New Folder 2")
        assert v.cmd("cat 'New Folder 2'") == "nor is this\n"

        # A copy that somebody has changed is work of somebody.
        pick("b.txt")
        again("ctrl-d", "write 'b copy.txt' changed")
        says(v, "“b copy.txt” can't be moved to the trash.",
             "It has been changed since then.")
        v.cmd("write box/inside one")
        click(v, "box")
        again("ctrl-d", "write 'box copy/inside' two")
        says(v, "“box copy” can't be moved to the trash.",
             "It has been changed since then.")
        assert v.cmd("cat 'box copy/inside'") == "two\n"
        # Something else may change.
        v.cmd("rm 'box copy/inside'")
        v.cmd("rm 'box copy'")
        v.wait_for(lambda: not find(v, "box copy"))
        pick("box")
        again("ctrl-d", "write box/inside three")
        v.wait_for(lambda: "box copy" in list_of(v, "/Trash"))
        v.cmd("rm 'b copy.txt'")
        v.wait_for(lambda: not find(v, "b copy.txt"))
        click(v, "b.txt")
        again("ctrl-d", "mv 'b copy.txt' 'B Copy.txt'")
        v.wait_for(lambda: {"b copy.txt", "B Copy.txt"} &
                   list_of(v, "/Trash"))

        # Of several, those that are still there go back.
        v.cmd("write c.txt c")
        v.press("ctrl-a")
        v.settle()
        # (All but bin, which would only make a question of it.)
        v.key("shift", 1)
        v.click(*on_icon(v, "bin"))
        v.key("shift", 0)
        before = list_of(v, "/")
        again("delete", "rm 'Trash/c.txt'; write box hello")
        says(v, "“box” and 1 more can't be put back.",
             "There is something of that name already.",
             f"{len(before) - 4} others have been put back.")
        assert list_of(v, "/") == before - {"c.txt"}
        assert "box" in list_of(v, "/Trash") and v.cmd("cat box") == "hello\n"
        assert possible(v) == ["Undo", "Redo"]
        check(v)


def test_what_can_not_be_taken_back(image):
    def setup(v):
        no_examples(v)
        v.mtools("mmd", "::/docs")
        v.put("/docs/a.txt", b"a" * 3000)
        v.put("/b.txt", b"b")
        fill(v, 0)

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        click(v, "b.txt")
        v.press("ctrl-r", "c", "ret")
        v.settle()
        # The disk is full, so this is gone. What came before isn't the last
        # thing any more.
        click(v, "docs")
        v.press("delete")
        says(v, "The disk is full, so there is no room for", key=None)
        answer(v, "Delete")
        v.wait_for(lambda: "docs" not in list_of(v, "/"))
        assert possible(v) == []

        # What was in the trash, either way.
        click(v, "c.txt")
        v.press("delete")
        v.settle()
        for button, left in ("Cancel", ["Undo"]), ("Delete", []):
            choose(v, "System", "Empty Trash…")
            answer(v, button)
            v.settle()
            assert possible(v) == left
        # But not what was outside of it.
        v.press("ctrl-n", "ret")
        click(v, "hello.txt")
        v.press("ctrl-r", "o", "ret")
        click(v, "Trash", 2)
        v.cmd("cp o.txt Trash/o.txt")
        v.wait_for(lambda: see(v, "1 item", SMALL))
        choose(v, "System", "Empty Trash…")
        answer(v, "Delete")
        undo(v, "/hello.txt")
        check(v)


def test_no_room_for_a_trash(image):
    """Undo never deletes, so a copy stays that has taken the last room."""
    def setup(v):
        no_examples(v)
        v.put("/b.txt", b"b")
        fill(v, 2048)

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        click(v, "b.txt")
        v.press("ctrl-d")
        v.wait_for(lambda: "b copy.txt" in list_of(v, "/"))
        v.press("ctrl-z")
        says(v, "There is no trash, and none can be made.")
        assert v.cmd("cat 'b copy.txt'") == "b"
        v.cmd("rm hello.txt")
        undo(v, "/Trash/b copy.txt")
        assert "b copy.txt" not in list_of(v, "/")
        check(v)


def test_many_and_stop(image):
    def setup(v):
        v.mtools("mmd", "::/many")
        for n in range(60):
            v.put(f"/many/n{n:02}", b"%d" % n * 500)
        v.before = before_and_after(v)

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        click(v, "many", 2)
        v.press("ctrl-a")
        choose(v, "File", "Move to Trash")
        v.wait_for(lambda: not list_of(v, "many"), 30)
        slow(v, 60)
        v.press("ctrl-z")
        wait_for_work(v, "Moving 60 items", 30)
        hold_stop(v)
        let_go(v, stop=True)
        slow(v, 0)
        v.wait_for(lambda: not see(v, "Moving 60 items"))
        v.settle()
        back = list_of(v, "many")
        assert 2 < len(back) < 58 and not see(v, "OK")
        assert len(list_of(v, "Trash")) == 60 - len(back)
        # Now there is something for both, and each does only its own.
        assert possible(v) == ["Undo", "Redo"]
        v.press("ctrl-y")
        v.wait_for(lambda: not list_of(v, "many"), 30)
        v.settle()
        assert possible(v) == ["Undo"]
        undo(v)
        v.wait_for(lambda: len(list_of(v, "many")) == 60, 30)
        assert shows(v, "60 items", SMALL) and possible(v) == ["Undo", "Redo"]
        check(v)
        assert files(v) == {**v.before, "/Trash/": None}


def test_names_that_can_not_be_shown(image):
    """Such a file has a short name in OctoOS. Where there is another one like
    that already it gets a new one, and must be found all the same."""
    def setup(v):
        no_examples(v)
        v.mtools("mmd", "::/box")
        for path in "/box/火火火火火火", "/水水水水水水":
            v.put(path + "火火.txt", path.encode())
        v.before = before_and_after(v)

    with VM(image, args=RTC, setup=setup) as v:
        name, = list_of(v, "/box")
        assert name in list_of(v, "/")
        open_disk(v)
        drag(v, *on_icon(v, name), *on_icon(v, "box"))
        there = list_of(v, "/box")
        assert len(there) == 2 and name not in list_of(v, "/"), there
        v.press("ctrl-z")
        v.wait_for(lambda: list_of(v, "/box") == {name})
        # It has kept its own name both times.
        check(v)
        assert files(v) == v.before


# ---- copies by dragging -----------------------------------------------------

def drag_with(v, key, start, to):
    """The key is only held while the button is let go."""
    v.move_to(*start)
    v.button(1)
    v.move_to(*to)
    if key:
        v.key(key, 1)
    v.settle()
    v.button(0)
    if key:
        v.key(key, 0)
    v.move_to(*AWAY)
    v.settle()


def test_dragging_makes_copies(image):
    white = 300, 190                    # in the disk's window, below all

    def setup(v):
        no_examples(v)
        v.mtools("mmd", "::/docs", "::/docs/in", "::/box", "::/box/Trash")
        v.put("/docs/in/b", b"b" * 5000)
        v.put("/a.txt", b"a")
        v.before = before_and_after(v)

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        # With both keys. The second time there is one of that name, and so
        # there is beside it, on the white ground.
        drag_with(v, "ctrl", on_icon(v, "a.txt"), on_icon(v, "box"))
        drag_with(v, "alt", on_icon(v, "a.txt"), on_icon(v, "box"))
        assert list_of(v, "/box") == {"a.txt", "a copy.txt", "Trash"}
        drag_with(v, None, on_icon(v, "a.txt"), white)
        assert "a copy.txt" not in list_of(v, "/")
        drag_with(v, "alt", on_icon(v, "a.txt"), white)
        assert selected(v, "a.txt", "a copy.txt") == ["a copy.txt"]
        # All of these are in the trash after Undo.
        undo(v, "/Trash/a copy.txt")
        assert v.cmd("cat 'Trash/a copy.txt'") == "a" == v.cmd("cat a.txt")
        v.cmd("rm 'Trash/a copy.txt'")

        # A folder with what is in it, and both ways. It is selected in the
        # window where it is now, if there is one.
        click(v, "box", 2)
        x, y = place(v, "box")
        drag(v, x, y, x, 210)
        v.click(200, 41)
        drag_with(v, "ctrl", on_icon(v, "docs"), (x, 290))
        assert list_of(v, "/box/docs/in") == {"b"}
        assert find(v, "a copy.txt") and not selected(v, "a copy.txt")
        undo(v, "/Trash/docs")
        undo(v, "/box/docs")
        assert list_of(v, "/box/docs/in") == {"b"}
        v.press("ctrl-e", "ctrl-w")

        # Into the trash it goes itself. And there is only one trash.
        drag_with(v, "ctrl", on_icon(v, "a.txt"), on_icon(v, "Trash"))
        assert "a.txt" not in list_of(v, "/")
        undo(v, "/a.txt")
        for name in "/docs/in/b", "/docs/in", "/docs", "":
            v.cmd(f"rm Trash{name}")
        click(v, "box", 2)
        x, y = min(SMALL.find(v.picture(), "Trash"))
        drag_with(v, "ctrl", (x + 10, y - 20), on_icon(v, "OctoOS"))
        assert [n for n in list_of(v, "/") if "Tra" in n] == ["Trash copy"]

        # Not into itself. Then there is nothing new to be taken back.
        v.press("ctrl-w")
        v.settle()
        click(v, "docs", 2)
        x, y = place(v, "docs")
        drag(v, x, y, x, 210)
        v.click(200, 41)
        drag_with(v, "alt", on_icon(v, "docs"), (x, 290))
        says(v, "“docs” can't be copied.", "A folder can't go into itself.")
        undo(v, "/Trash/Trash copy")
        v.cmd("rm 'Trash/Trash copy'")
        v.cmd("rm Trash")
        check(v)
        v.before |= {"/box/a.txt": b"a", "/box/a copy.txt": b"a",
                     "/box/docs/": None, "/box/docs/in/": None,
                     "/box/docs/in/b": b"b" * 5000}
        assert files(v) == v.before


def test_no_copies_in_the_trash(image):
    """Undo would only put them there."""
    def setup(v):
        no_examples(v)
        v.mtools("mmd", "::/Trash", "::/Trash/old")
        v.put("/a.txt", b"a")
        v.before = before_and_after(v)

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        click(v, "Trash", 2)
        x, y = min(SYSTEM.find(v.picture(), "Trash"))
        drag(v, x + 5, y + 5, x + 5, 215)
        click(v, "old")
        open_menu(v, "File")
        assert see(v, "Rename") and not see(v, "Duplicate")
        v.press("esc", "ctrl-d")
        v.click(200, 41)
        drag_with(v, "ctrl", on_icon(v, "a.txt"), on_icon(v, "old"))
        assert list_of(v, "/Trash/old") == {"a.txt"}
        assert "a.txt" not in list_of(v, "/")
        undo(v, "/a.txt")
        check(v)
        assert files(v) == v.before


def test_the_key_is_seen_at_once(image):
    """Where the copy would go is lit as soon as the key is down, also while
    the mouse rests, and not any longer."""
    def setup(v):
        no_examples(v)
        v.put("/a.txt", b"a")

    def is_lit():
        return bool(SMALL.find(inverted(v.picture()), "items"))

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        there = list_of(v, "/")
        v.move_to(*on_icon(v, "a.txt"))
        v.button(1)
        v.move_to(300, 190)
        v.settle()
        for key in "alt", "ctrl":
            assert not is_lit()
            v.key(key, 1)
            v.wait_for(is_lit)
            v.key(key, 0)
            v.wait_for(lambda: not is_lit())
        v.button(0)
        v.settle()
        assert list_of(v, "/") == there


def test_dragging_with_the_keyboard(image):
    """Ctrl is a part of the button then, so it isn't a copy. With Alt it is
    one."""
    def setup(v):
        no_examples(v)
        v.mtools("mmd", "::/box")
        v.put("/a.txt", b"a")

    with VM(image, args=(*RTC, "-machine", "vmport=off"), setup=setup) as v:
        open_disk(v)
        for mods in ("ctrl", "alt"), ("ctrl",):
            to, _ = on_icon(v, "box")           # both are in the first row
            x, y = on_icon(v, "a.txt")
            v.move_to(x, y)
            for key in *mods, "spc":
                v.key(key, 1)
            v.wait_for(lambda: v.screen_state()["buttons"])
            for _ in range((x - to) // 8):      # one key, 8 dots
                before = v.pointer()
                v.monitor("sendkey left 20")
                v.wait_for(lambda: v.pointer() != before)
            for key in "spc", *reversed(mods):
                v.key(key, 0)
            v.settle()
            assert ("a.txt" in list_of(v, "/")) == ("alt" in mods)
            assert "a.txt" in list_of(v, "/box")
            v.cmd("rm box/a.txt")
        check(v)
