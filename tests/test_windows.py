"""The Windows menu: it finds the windows that lie below others."""

from desktop import (AWAY, BAR, SMALL, SYSTEM, Faint, choose, inverted,
                     is_grey, open_menu, place, reads, see, start, trim,
                     type_text)
from octo import VM
from test_files import click as click_icon, no_examples

ROW, MOST = 16, 19              # the height of a row, and how many can be seen
UP = ["#" * n for n in (1, 3, 5, 7, 9)]
FIRST = "Next Window", "-"


def rows(v, *names, title="Windows"):
    """Does the open menu have exactly these rows? > is before the name of the
    one that is chosen, and then comes a tick if it has one. - is a line, and
    ▲ and ▼ are the arrows. What is grey has a ~ before its name."""
    picture = v.picture()
    title = SYSTEM.find(inverted(picture), title)
    if not title:
        return False                    # it isn't open yet
    left = title[0][0] - 8
    # One of the first two rows isn't chosen: it is white above its name.
    right = next((picture[y].index("#", left + 1) for y in (20, 20 + ROW)
                  if picture[y][left + 1] == "."), left + 1)
    # Further to the right there can be the pointer.
    foot = picture[20 + ROW * len(names)][left:min(right, left + 100)]

    def is_there(i, name):
        inside = [row[left + 1:right] for row in
                  picture[20 + ROW * i:20 + ROW * (i + 1)]]
        if name in ("▲", "▼"):
            return [row.strip(".") for row in inside[6:11]] == \
                (UP if name == "▲" else UP[::-1])
        if name == "-":
            return "".join(inside).count("#") == inside[7].count("#") >= \
                len(inside[7]) // 2
        if name[0] == ">":
            inside, name = inverted(inside), name[1:]
        if name[0] == "~":
            return trim(inside) in [trim(Faint(SYSTEM, odd).draw(name[1:]))
                                    for odd in (0, 1)]
        tick, name = "✓" * (name[0] == "✓"), name.lstrip("✓")
        return reads(inside, 0, 0, 15, ROW, tick) and \
            reads(inside, 15, 0, len(SYSTEM.draw(name)[0]) + 9, ROW, name)
    return set(foot) == {"#"} and all(map(is_there, *zip(*enumerate(names))))


def move_to(v, row):
    """With the pointer into this row, but not over its name."""
    v.move_to(330, 20 + ROW * row + 8)


def is_chosen(v, name):
    return bool(SYSTEM.find(inverted(v.picture()), name))


def is_active(v, name):
    """Has the window with this title the stripes?"""
    v.settle()
    picture = v.picture()
    return any(picture[y + 3][x - 14:x - 8] == "#" * 6
               for x, y in SYSTEM.find(picture, name) if y > 20)


def test_finding_windows(image):
    with VM(image) as v:
        start(v)
        # Without two windows there is no next one, and without any no line.
        v.press("ctrl-e")
        open_menu(v, "Windows")
        x, y = SYSTEM.find(inverted(v.picture()), "Windows")[0]
        assert is_grey(v.picture(), x - 7, 20, 138, 15)
        assert "#" * 130 in v.picture()[36] and is_grey(v.picture(), 0, 40,
                                                        440, 280)
        v.press("down", "ret")
        choose(v, "OctoOS", "Clock")
        open_menu(v, "Windows")
        assert is_grey(v.picture(), x - 7, 20, 138, 15)
        assert see(v, "✓") and is_chosen(v, "Windows")
        v.press("esc", "ctrl-e")
        assert is_active(v, "Clock")

        # The window for files covers it. The names have the order in which
        # they were opened.
        click_icon(v, "OctoOS", 2)
        choose(v, "OctoOS", "Paint")
        open_menu(v, "Windows")
        assert rows(v, *FIRST, "Clock", "OctoOS", "✓New Picture")
        assert see(v, "^E")
        v.click(*place(v, "Clock"))
        assert is_active(v, "Clock")
        open_menu(v, "Windows")
        assert rows(v, *FIRST, "✓Clock", "OctoOS", "New Picture")

        # The first of them goes behind the others, each time.
        v.press("down", "ret")
        assert is_active(v, "New Picture") and not see(v, "Clock")
        v.press("ctrl-e")
        assert is_active(v, "OctoOS")
        v.press("ctrl-e")
        assert is_active(v, "Clock")
        v.press("ctrl-e", "ctrl-e")
        assert is_active(v, "OctoOS")

        # Beside all windows, none is active.
        v.click(490, 200)
        open_menu(v, "Windows")
        assert rows(v, *FIRST, "Clock", "OctoOS", "New Picture")
        v.press("up", "up", "ret")
        assert is_active(v, "OctoOS")
        v.click(490, 200)
        v.press("ctrl-e")
        assert is_active(v, "Clock")

        # Those behind one that is closed move up. A question isn't in the
        # list, and what hasn't been saved has its dot there.
        v.press("ctrl-e", "ctrl-e", "ctrl-w")
        choose(v, "OctoOS", "Notes")
        type_text(v, "x")
        open_menu(v, "Windows")
        assert rows(v, *FIRST, "Clock", "New Picture", "✓• New Note")
        v.press("esc", "ctrl-w", "ctrl-e")
        assert place(v, "Cancel")
        v.press("esc")

        # In the Terminal the keys belong to the program.
        choose(v, "OctoOS", "Terminal")
        open_menu(v, "Windows")
        assert rows(v, *FIRST, "Clock", "New Picture", "• New Note",
                    "✓Terminal")
        assert not see(v, "^E")
        v.press("esc", "ctrl-e")
        assert is_active(v, "Terminal")
        open_menu(v, "Windows")
        v.click(*place(v, "Next Window"))
        assert is_active(v, "• New Note")


def test_changes_while_it_is_open(image):
    wide = "what makes it wide.txt"
    name = "a name that is too long for the menu.txt"
    cut = "a name that is…or the menu.txt"

    def setup(v):
        no_examples(v)
        v.mtools("mmd", "::/Letters")
        v.put("/" + wide, b"w\n")
        v.put("/" + name, b"a\n")
    with VM(image, setup=setup) as v:
        start(v)
        click_icon(v, "OctoOS", 2)
        v.press("w", "ret")
        assert is_active(v, wide)

        # A text whose file is gone has changed, and its name gets a dot. This
        # makes the menu wider.
        open_menu(v, "Windows")
        assert rows(v, *FIRST, "OctoOS", "✓" + wide)
        v.cmd(f"rm '/{wide}'")
        v.wait_for(lambda: rows(v, *FIRST, "OctoOS", "✓• " + wide))
        v.settle()

        def menu():
            return [row[215:450] for row in v.picture()[:90]]
        shown = menu()
        v.press("esc")
        open_menu(v, "Windows")
        assert menu() == shown
        v.press("down", "down", "ret")
        assert is_active(v, "OctoOS")

        # A window whose folder is gone closes, but not yet: each row still
        # belongs to the window that it names. The disk's window tells when
        # they have noticed.
        click_icon(v, "Letters", 2)
        choose(v, "Windows", "OctoOS")
        v.press("a", "ret")
        assert is_active(v, name)
        choose(v, "Windows", "OctoOS")
        names = *FIRST, "✓OctoOS", "• " + wide, "Letters", cut
        open_menu(v, "Windows")
        assert rows(v, *names)
        assert see(v, "Letters", SMALL)
        v.cmd("rm /Letters")
        v.wait_for(lambda: not see(v, "Letters", SMALL))
        v.settle()
        assert rows(v, *names)
        v.click(*place(v, cut))
        v.move_to(*AWAY)
        assert is_active(v, name)

        def has_closed():
            open_menu(v, "Windows")
            found = rows(v, *FIRST, "OctoOS", "• " + wide, "✓" + cut)
            v.press("esc")
            return found
        v.wait_for(has_closed)


def test_new_ones_say_what_they_are(image):
    """In their titles, in this menu, and when they are saved."""
    with VM(image) as v:
        start(v)
        new = []
        for application, name, ending in (
                ("Notes", "New Note", ".txt"),
                ("BASIC", "New Program", ".bas"),
                ("Paint", "New Picture", ".bmp"),
                ("Sheet", "New Sheet", ".sheet"),
                ("BASIC", "New Program 2", ".bas"),
                ("Notes", "New Note 2", ".txt")):
            choose(v, "OctoOS", application)
            assert is_active(v, name)
            new.append(name)
            open_menu(v, "Windows")
            assert len(new) < 2 or rows(v, *FIRST, *new[:-1], "✓" + name)
            v.press("esc", "ctrl-s")
            v.settle()
            assert SYSTEM.find(inverted(v.picture()), name + ending)
            v.press("esc")
        # A PDF gets the same one, and a name that is free again is used.
        v.press("x", "ctrl-p")
        v.settle()
        assert SYSTEM.find(inverted(v.picture()), "New Note 2.pdf")
        v.press("esc", "backspace")
        open_menu(v, "Windows")
        v.press("down", "down", "ret")
        assert is_active(v, "New Note")
        v.press("ctrl-w")
        assert is_active(v, "• New Note 2")
        v.press("ctrl-n")
        assert is_active(v, "New Note")


def test_more_than_fit(image):
    with VM(image) as v:
        start(v)
        choose(v, "OctoOS", "Notes")
        v.press(*["ctrl-n"] * 29)
        names = ["Next Window", "-", "New Note",
                 *(f"New Note {i}" for i in range(2, 30)), "✓New Note 30"]
        begin = *names[:MOST - 1], "▼"
        end = "▲", *names[1 - MOST:]
        title = place(v, "Windows")[0] + 30, BAR        # right of its name

        # The arrow moves them for as long as the pointer is there. A click
        # on it isn't a choice. On a slow computer the last row may be there
        # before the click, and is chosen: then once more.
        def click_on_arrow():
            v.click(*title)
            v.settle()
            assert rows(v, *begin)
            v.click(330, 20 + ROW * MOST - 8)
            v.settle()
            return is_chosen(v, "Windows")
        v.wait_for(click_on_arrow)
        v.wait_for(lambda: rows(v, *end[:-1], ">" + end[-1]))
        move_to(v, MOST - 3)
        v.settle()
        assert rows(v, *end[:-3], ">New Note 28", *end[-2:])
        v.click(100, 200)               # beside it
        assert is_active(v, "New Note 30")

        # With the button down it can also be too far below. Then up again.
        v.move_to(*title)
        v.button(1)
        v.move_to(330, 340)
        v.wait_for(lambda: rows(v, *end))
        move_to(v, 0)
        v.wait_for(lambda: rows(v, ">Next Window", *begin[1:]))
        v.move_to(100, 200)
        v.settle()
        assert rows(v, *begin)
        move_to(v, 3)
        v.button(0)
        assert is_active(v, "New Note 2")

        # The keys move them as well: from the first row up to the last one,
        # and down from there.
        names[3], names[-1] = "✓New Note 2", "New Note 30"
        v.click(*title)
        v.press("down", "up")
        v.settle()
        assert rows(v, *end[:-1], ">New Note 30")
        v.press(*["up"] * (MOST - 2))
        v.settle()
        assert rows(v, "▲", ">New Note 13", *names[-MOST + 2:])
        v.press("up")
        v.settle()
        assert rows(v, "▲", ">New Note 12", *names[-MOST + 1:-2], "▼")
        v.press(*["down"] * (MOST - 1))
        v.settle()
        assert rows(v, "▲", *names[-MOST + 1:-1], ">New Note 30")
        v.press("ret")
        assert is_active(v, "New Note 30")
