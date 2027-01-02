"""Lists to choose from in the forms of Web, which open like a menu."""

from desktop import (AWAY, SMALL, SYSTEM, choose, inverted, is_grey, place,
                     see, start, type_text)
from octo import VM
from test_desktop import RTC
from test_fetch import page, web
from test_web import (BOLD, HTML, LEFT, OFFLINE, WIDTH, X, Y, Slow, at, comes,
                      follow, go, has_address, pages, press, shows)
from test_web_pictures import all_there, gif, is_coming, noise, places

FORM = """<title>Form</title><form action="found.html">
<p>In: <select name="in"><option value="a">All</option>
<option value="b" selected>Books &amp; more</option><option>Maps
<option value="">Nothing at all</select> <button>Look</button>
<p>Kind: <select name=kind><option disabled selected value=x>Choose one
<optgroup label="Large"><option>Ship<option disabled>Raft</optgroup>
<optgroup label=Small disabled><option>Bath</optgroup>
<option label="Boat">A long one</select>
<p>Colours: <select name=c multiple><option selected>Red<option>Green
<option value=3>Blue</select>
<select name=none multiple size=3><option>One</select>
<select name=line size=3><option>Two<option>Three</select>
<select name=off disabled><option>Off</select>
<p>Far below<p>Number: <select name=n>""" + "".join(
    f"<option>{i}" for i in range(1000)) + "</select></form>"


def row_of(v, text, font=SYSTEM):
    """Is this the row of the list that would be chosen?"""
    v.settle()
    return len(font.find(inverted(v.picture()), text)) == 1


def corner(v, text):
    """In the control that shows this, or in its row of the list: near the
    right edge, where the pointer doesn't cover any text."""
    v.settle()
    x, y = place(v, text)
    picture = v.picture()
    while not all(picture[y + j][x] == "#" for j in range(-6, 7)):
        x += 1
    return x - 13, y


def box_around(v, text):
    """The frame of the open list that has this text in it: from its left and
    top edge on the screen to its size. If it is there twice, the other one is
    the title of a window further up."""
    v.settle()
    picture = v.picture()
    x, y = max(SYSTEM.find(picture, text), key=lambda at: at[1])
    y += SYSTEM.rows // 2
    left = max(i for i in range(x) if all(
        picture[y + j][i] == "#" for j in range(-7, 8)))
    top = y
    while picture[top][left] == "#":
        top -= 1
    bottom = y
    while picture[bottom][left] == "#":
        bottom += 1
    right = left + 1
    while picture[top + 1][right] == "#":
        right += 1
    return left, top + 1, right - left, bottom - top - 1


def test_with_the_mouse(image):
    with VM(image, args=OFFLINE, setup=pages({
            "form.html": FORM, "found.html": "<title>Found</title>"})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, "/web/form.html")
        before = v.picture()
        # Only what is chosen can be seen, in a frame with room for the
        # longest one.
        for text in "All", "Maps", "Ship", "Green", "Bath":
            assert not see(v, text), text
        for text in "Books & more", "Choose one", "Red":
            assert see(v, text), text
        # Those that want to show several lines needn't have any chosen.
        assert len(SYSTEM.find(v.picture(), "None chosen")) == 2
        x, y = see(v, "Books & more")
        w = 8 + len(SYSTEM.draw("Nothing at all")[0]) + 1 + 26
        rows = [row[x - 8:x - 8 + w] for row in v.picture()]
        assert rows[y - 4] == "#" * (w - 1) + "."
        assert rows[y + 13] == "#" * w
        assert rows[y + 14] == ".." + "#" * (w - 2)     # its shadow

        # A click opens the list. The one that is chosen has a tick, and lies
        # where it was.
        v.click(*corner(v, "Books & more"))
        v.settle()
        assert row_of(v, "Books & more") and row_of(v, "✓")
        assert inverted(v.picture())[y][x:x + 40] == before[y][x:x + 40]
        left, top, wide, high = box_around(v, "All")
        assert high == 4 * 16 + 2 and see(v, "All")[1] == y - 16
        assert see(v, "Maps")[1] == y + 16 and see(v, "All")[0] == x
        assert left < x - 8 and left + wide >= x - 8 + w
        # Another click chooses.
        v.click(*place(v, "Maps"))
        v.move_to(*AWAY)
        v.settle()
        assert see(v, "Maps") and not see(v, "Books & more")

        # Press, move, and let go.
        x, y = corner(v, "Maps")
        v.move_to(x, y)
        v.button(1)
        v.settle()
        v.move_to(x, y - 32)
        assert row_of(v, "All") and see(v, "Maps")
        v.button(0)
        v.move_to(*AWAY)
        v.settle()
        assert see(v, "All") and not see(v, "Maps")
        # Outside of the list, that is nothing. Nor is a click there.
        x, y = corner(v, "All")
        now = v.picture()
        v.move_to(x, y)
        v.button(1)
        v.settle()
        v.move_to(x + 150, y)
        v.button(0)
        v.move_to(*AWAY)
        v.settle()
        assert v.picture() == now
        v.click(x, y)
        v.settle()
        assert see(v, "Maps")
        v.click(*place(v, "Look"))
        v.move_to(*AWAY)
        v.settle()
        assert v.picture() == now

        # A group has a name that can't be chosen, and neither can what is
        # grey.
        x, y = corner(v, "Choose one")
        v.click(x, y)
        v.settle()
        assert not see(v, "Large", SMALL)
        for text in "Large", "Small":
            v.move_to(*corner(v, text))
            assert see(v, text) and not row_of(v, text)
        assert see(v, "Small")[0] < see(v, "Ship")[0]
        left, top, wide, high = box_around(v, "Ship")
        # Raft, and Bath in a group that can't be used.
        for row in 3, 5:
            assert is_grey(v.picture(), left + 1, top + 1 + 16 * row, wide - 2,
                           16)
            v.click(left + wide - 10, top + 9 + 16 * row)
            v.settle()
            assert see(v, "Choose one") and not see(v, "Ship")
            v.click(x, y)
            v.settle()
        v.click(*place(v, "Boat"))
        v.move_to(*AWAY)
        v.settle()
        assert see(v, "Boat") and not see(v, "A long one")
        now = v.picture()
        x, y = see(v, "Far below", SMALL)       # the grey one is above it
        assert is_grey(now, X + LEFT + 5, y - 26, 40, 12)
        v.click(X + LEFT + 50, y - 22)
        v.move_to(*AWAY)
        v.settle()
        assert v.picture() == now

        # Of these any number can be chosen: the list stays.
        v.click(*corner(v, "Red"))
        v.settle()
        v.click(*corner(v, "Blue"))
        v.settle()
        assert len(SYSTEM.find(v.picture(), "✓")) == 1 and row_of(v, "✓")
        v.click(*corner(v, "Green"))
        v.click(*corner(v, "Red"))
        v.settle()
        assert row_of(v, "Red") and not row_of(v, "✓")
        assert len(SYSTEM.find(v.picture(), "✓")) == 2
        v.press("esc")
        v.move_to(*AWAY)
        v.settle()
        assert see(v, "2 chosen")

        press(v, place(v, "Look"))
        assert has_address(v, "/web/found.html?in=a&kind=A+long+one&c=Green&"
                           "c=3&n=0")


def test_a_long_one(image):
    """It scrolls while the mouse is at its edge, and with keys."""
    with VM(image, args=RTC, setup=pages({
            "form.html": FORM, "found.html": "<title>Found</title>"})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, "/web/form.html")
        v.press("end")
        x, y = place(v, "Number:", SMALL)
        v.click(x + 40, y)
        v.settle()
        left, top, wide, high = box_around(v, "16")
        assert high == 19 * 16 + 2 and top >= 20 and top + high < 342
        assert row_of(v, "0") and see(v, "16")
        assert not see(v, "18")                 # an arrow has its place
        v.move_to(left + 30, top + high - 9)
        v.wait_for(lambda: SYSTEM.find(v.picture(), "998"), 60)
        # It stops there: the last row isn't an arrow any more.
        assert see(v, "982") and not see(v, "981")
        v.move_to(left + 30, top + 9)
        v.wait_for(lambda: not SYSTEM.find(v.picture(), "982"), 30)
        v.move_to(left + 30, top + 60)
        v.settle()
        chosen = v.picture()[top + 53:top + 69]
        assert "#" * (wide - 40) in chosen[0]

        # The keys. A letter leads to the next one that begins with it.
        v.press("home")
        assert row_of(v, "0")
        v.press("up")
        assert row_of(v, "999")
        v.press("down", "down")
        assert row_of(v, "1")
        v.press("7", "7")
        assert row_of(v, "70")
        v.press("pgdn")
        assert row_of(v, "87")
        v.press("pgup", "up")
        assert row_of(v, "69")
        v.press("end", "ret")
        v.move_to(*AWAY)
        v.settle()
        assert see(v, "999") and not see(v, "998")


def test_with_the_keys(image):
    with VM(image, args=RTC, setup=pages({
            "form.html": FORM, "found.html": "<title>Found</title>"})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, "/web/form.html")
        v.press("tab")
        assert row_of(v, "Books & more")
        for key in "spc", "down", "up":
            v.press(key)
            assert row_of(v, "Books & more") and see(v, "Maps")
            v.press("esc")
            v.settle()
            assert not see(v, "Maps") and row_of(v, "Books & more")
        v.press("spc", "n", "spc")
        v.settle()
        assert row_of(v, "Nothing at all")
        # What can't be chosen is left out.
        v.press("tab", "spc")
        assert not row_of(v, "Choose one") and see(v, "Ship")
        v.press("down")
        assert row_of(v, "Ship")
        v.press("down")
        assert row_of(v, "Boat")
        v.press("down")
        assert row_of(v, "Ship")
        v.press("b")                    # not Bath
        assert row_of(v, "Boat")
        v.press("home")
        assert row_of(v, "Ship")
        v.press("ret")
        v.settle()
        assert row_of(v, "Ship") and not see(v, "Boat")
        # Many of them: Enter changes one after the other.
        v.press("tab", "spc", "ret", "down", "down", "ret")
        assert row_of(v, "Blue") and see(v, "Green")
        v.press("esc", "tab", "tab", "tab")     # what is off isn't there
        v.settle()
        assert row_of(v, "0") and at(v, "Far below", SMALL)
        v.press("ret")                  # sends the form
        v.settle()
        assert see(v, "Found")
        assert has_address(v, "/web/found.html?in=&kind=Ship&c=3&n=0")


def test_as_people_write_them(image):
    """With slips. What follows isn't lost."""
    with VM(image, args=RTC, setup=pages({
            "no end.html": "<title>No end</title><form action=x>"
                           "<select name=a><option>First<option>  Sec<b>on</b>d &lt; third "
                           "<p>Text after it. <select name=b><option>Other"
                           "<input name=c value=field><select name=d><option "
                           "disabled selected>Not yet</form>",
            "empty.html": "<title>Empty</title>Here <select name=x></select>"
                          "<select name=y><optgroup label=Only></select> it is"
                          "<table><tr><td><select><option>In a cell<td>Next"
                          "</table><select><option>Last",
            "years.html": """<title>Years</title><form action=x><select name=a>
<script>for (i = 1; i < 9; i++) document.write("<option>" + i + "</option>");
</script><option>Green<option>Blue</select> <select name=b><option>Red<script>
document.write("<option>From a script");</script><option>Black</select>
<select name=c><option><img src=it.gif> Italy<option><img src=fr.gif> France
</select> <select name=d><option>Up<option>In</select> <b>End</b></form>""",
            "wide.html": "<title>Wide</title><select><option>" +
                         "very long " * 30 + "</select> <b>Behind</b>"})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, "/web/no end.html")
        assert shows(v, "Text after it.", "field") and see(v, "Other")
        v.click(*corner(v, "First"))
        v.click(*place(v, "Second < third"))
        v.move_to(*AWAY)
        v.settle()
        v.press("tab", "ret")
        v.settle()
        assert has_address(v, "/web/x?a=Second+%3C+third&b=Other&c=field")
        go(v, "/web/empty.html")
        assert shows(v, "Here", "Next")
        assert see(v, "In a cell") and see(v, "Last")
        v.click(*corner(v, "Last"))
        v.settle()
        assert row_of(v, "Last")
        v.press("esc")
        # Scripts aren't items, and pictures in them are left out.
        go(v, "/web/years.html")
        assert shows(v, "End", font=BOLD)
        for text in "Green", "Red", "Italy", "Up":
            assert see(v, text), text
        v.click(*corner(v, "Red"))
        v.settle()
        assert box_around(v, "Black")[3] == 2 * 16 + 2
        v.press("esc")
        # No wider than its longest item.
        x, y = see(v, "Up")
        w = 8 + len(SYSTEM.draw("Up")[0]) + 1 + 26
        assert v.picture()[y + 13][x - 9:x - 8 + w + 1] == \
            "." + "#" * w + "."
        v.press("tab", "ret")
        v.settle()
        assert has_address(v, "/web/x?a=Green&b=Red&c=Italy&d=Up")
        # As wide as there is room, and the list on the screen as well.
        go(v, "/web/wide.html")
        rows = [row[X + LEFT:X + WIDTH - LEFT] for row in v.picture()]
        assert "#" * (WIDTH - 2 * LEFT - 1) + "." in rows
        v.click(X + 100, Y + 16)
        v.settle()
        picture = v.picture()
        assert any("#" * 400 in row for row in picture[Y:Y + 40])
        v.press("esc")


def test_a_long_item(image):
    """What is sent is all of it."""
    text = " ".join(f"word{i}" for i in range(200))
    with web(image, {
            "/form": page(f"""<title>Form</title><form action=found><select
name=a><option>{text}<option>Short</select> <button>Look</button>""".encode(),
                          "Content-Type: text/html"),
            "/found?a=" + text.replace(" ", "+"):
                page(b"<title>Found</title>", "Content-Type: text/html")},
             RTC) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, v.url[7:] + "/form")
        comes(v, "Form")
        press(v, place(v, "Look"))
        comes(v, "Found")


def test_what_comes_meanwhile(image):
    """While a list is open its page stays, however much of the next one is
    here. But pictures come, if the lines have room for them already."""
    slow, rows, late = Slow(), noise(70, 50), noise(40, 40)
    with web(image, {
            "/form": page(b"""<title>Form</title><form action=found>
<select name=a><option>One<option>Two<option>Three</select> <a href=next>Next
</a><p>Below<p>that list<p>are some<p>words
<p><img src=a.gif width=70 height=50> <img src=b.gif></form>""", HTML),
            "/a.gif": slow, "/b.gif": slow, "/next": slow}, RTC) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, v.url[7:] + "/form")
        comes(v, "Form")
        calls = {call.path: call for call in (slow.call(), slow.call())}

        def bring(name, rows):
            calls[name].send(page(gif(rows)))
            calls[name].hang_up()
        v.click(*corner(v, "One"))
        v.settle()
        assert see(v, "Three") and is_coming(v)
        bring("/a.gif", rows)
        v.wait_for(lambda: places(v, rows))
        bring("/b.gif", late)
        all_there(v)
        assert see(v, "Three") and not places(v, late)
        v.press("esc")
        v.wait_for(lambda: places(v, late))

        follow(v, "Next")
        call = slow.call()
        v.click(*corner(v, "One"))
        v.settle()
        call.send(page(b"<title>Later</title>" + b"<p>Words" * 99, HTML))
        call.hang_up()
        v.settle(ticks=5)
        assert see(v, "Form") and see(v, "Three") and see(v, "Two")
        assert row_of(v, "One")
        v.click(*place(v, "Two"))
        comes(v, "Later")
        assert has_address(v, v.url + "/next") and not see(v, "Two")
