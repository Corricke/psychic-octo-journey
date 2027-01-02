"""Web: pages in a window of the desktop, from the disk and from servers on
this computer."""

import html.entities
import queue
import random
import re
import threading

from desktop import (AWAY, SMALL, SYSTEM, TERMINAL, answer, choose, drag,
                     inverted, open_menu, place, see, start, trim, type_text)
from netpeer import Bridge, Stream
from octo import LITTLE, VM, utf8
from test_desktop import RTC
from test_fetch import chunks, page, web
from test_files import click as click_icon, on_icon, says
from test_make import ROOT
from test_net import machine, nothing_leaked, used
from test_paint import make_bmp
from test_program import EDGE, close, ended, open_program, run
from test_storage import FAULTY, check, fail_to_read, fill

OFFLINE = *RTC, "-nic", "none"

X, Y = 24, 73                   # where the page is in the first window, and
WIDTH, HEIGHT = 406, 240        # how large
ADDRESS = X + 110, Y - 12       # in the header
BACK, FORWARD, HOME, RELOAD = ((X + 11 + 23 * i, Y - 12) for i in range(4))
LEFT = 10                       # the margin


class Link:
    """A font whose texts are underlined."""

    def __init__(self, font):
        self.font, self.rows, self.foot = font, font.rows, font.rows - 2

    def draw(self, text):
        """The line has gaps where letters hang down. If there is hardly
        anything else, it is further down."""
        rows = self.font.draw(text)
        below = ["#" in {row[i] for row in rows[self.foot:]}
                 for i in range(len(rows[0]))]
        line = [not any(below[max(i - 1, 0):i + 2]) for i in range(len(below))]
        if 2 * sum(line) <= len(line):
            return rows + ["." * len(line), "#" * len(line)]
        rows[self.foot + 1] = "".join(
            "#" if c == "#" or gap else "."
            for c, gap in zip(rows[self.foot + 1], line))
        return rows

    find = type(SMALL).find


class Bold:
    """A font with every dot twice as wide."""

    def __init__(self, font):
        self.font, self.rows = font, font.rows

    def draw(self, text):
        rows = [""] * self.rows
        for c in text:
            for i, row in enumerate(self.font.draw(c)):
                row += "."
                rows[i] += "".join("#" if "#" in row[max(x - 1, 0):x + 1]
                                   else "." for x in range(len(row))) + "."
        return [row[:-1] for row in rows]

    find = type(SMALL).find


class Faint:
    """A font with only every other dot of its letters, as for what can't be
    chosen: these, or with `odd` the others."""

    def __init__(self, font, odd):
        self.font, self.rows, self.odd = font, font.rows, odd

    def draw(self, text):
        return ["".join("." if (x + y) % 2 == self.odd else c
                        for x, c in enumerate(row))
                for y, row in enumerate(self.font.draw(text))]

    find = type(SMALL).find


LINK, BOLD, HEADING = Link(SMALL), Bold(SMALL), Bold(SYSTEM)


def pages(files):
    """For the disk: what is in the folder /web."""
    def setup(v):
        for name, text in files.items():
            v.put("/web/" + name,
                  text.encode() if isinstance(text, str) else text)
    return setup


def go(v, address):
    """Type it into the header, which selects what was there."""
    v.click(*ADDRESS)
    type_text(v, address + "\n")
    v.move_to(*AWAY)
    v.settle(timeout=60)


def follow(v, link):
    v.click(*place(v, link, LINK))
    v.move_to(*AWAY)
    v.settle()


def press(v, button):
    v.click(*button)
    v.move_to(*AWAY)
    v.settle()


def shows(v, *texts, font=SMALL):
    """All of these, each once."""
    v.settle()
    for text in texts:
        assert see(v, text, font), text
    return True


def at(v, text, font=SMALL):
    """Where a text is in the page, of a window that hasn't been moved: from
    the left and the top."""
    v.settle()
    found = see(v, text, font)
    assert found, text
    return found[0] - X, found[1] - Y


def address(v):
    v.settle()
    return [row[X + 92:X + WIDTH + 16] for row in v.picture()[Y - 22:Y - 1]]


def has_address(v, text):
    """At the left end, or behind the lock. An arrow there belongs to the text:
    it leads somewhere, and isn't the address of this page."""
    header = address(v)

    def begins(x, text):
        rows = SMALL.draw(text)
        return any(all(row[x:x + len(rows[0])] == want and "#" not in
                       row[x + len(rows[0]):x + len(rows[0]) + 12]
                       for row, want in zip(header[y:], rows))
                   for y in range(8))
    lock = len(SMALL.draw("→ x")[0]) - len(SMALL.draw("x")[0])
    return begins(5, text) or \
        begins(5 + lock, text) and not begins(5, "→ " + text)


def is_grey(v, button):
    """Has it only every other dot?"""
    v.settle()
    x, y = button
    picture = v.picture()
    # The arrows have a line up, one down and one across.
    return not any(picture[y + j][x + i:x + i + 3] == "###"
                   for j in range(-8, 9) for i in range(-8, 6))


def has_pointer(v, name):
    """Does the mouse look like this now? It is drawn with # and spaces."""
    v.settle()
    source = (ROOT / "user/desktop/art.c").read_text()
    rows = re.findall(r'"(.*)"', source.split(f"{name}[] = {{")[1]
                      .split("}")[0])
    x, y = v.pointer()
    hot_x, hot_y = {"arrow": (1, 1), "finger": (5, 1), "beam": (3, 7)}[name]
    picture = v.picture()
    return all(dot == "." or (dot == "#") ==
               (picture[y - hot_y + j][x - hot_x + i] == "#")
               for j, row in enumerate(rows) for i, dot in enumerate(row))


def test_the_window(image):
    with VM(image, args=OFFLINE, setup=pages({
            "more.html": "<title>More</title><p>More of it.",
            "no title.htm": "<p>Nothing <b>else</b>."})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        assert see(v, "Start") and at(v, "Web", HEADING) == (LEFT, 12)
        assert has_address(v, "/web/start.html")
        assert is_grey(v, BACK) and is_grey(v, FORWARD)

        # A link says where it leads to, while the mouse is on it.
        v.move_to(*place(v, "info.cern.ch", LINK))
        assert has_address(v, "→ http://info.cern.ch/")
        assert has_pointer(v, "finger")
        v.move_to(*place(v, "Where to go"))
        assert has_pointer(v, "arrow")
        v.move_to(*ADDRESS)
        assert has_pointer(v, "beam")
        v.move_to(*AWAY)
        assert has_address(v, "/web/start.html")

        # To another page and back, in all ways.
        follow(v, "it isn't hard to write one")
        assert see(v, "Writing a Page") and has_address(v, "/web/page.html")
        assert not is_grey(v, BACK) and is_grey(v, FORWARD)
        press(v, BACK)
        assert see(v, "Start") and not is_grey(v, FORWARD)
        press(v, FORWARD)
        assert see(v, "Writing a Page")
        v.press("backspace")
        assert shows(v, "it isn't hard to write one", font=LINK)
        go(v, "/web/more.html")
        assert shows(v, "More of it.") and see(v, "More")
        assert is_grey(v, FORWARD)
        press(v, HOME)
        assert see(v, "Start") and not see(v, "More")

        # The name of the file, if a page has no title.
        go(v, "/web/no title.htm")
        assert see(v, "no title.htm") and shows(v, "Nothing")

        # What is wrong is a page as well, with the address to be corrected.
        go(v, "/web/non.html")
        assert see(v, "There is no such page")
        assert has_address(v, "/web/non.html")
        v.click(*ADDRESS)
        v.press("end", *["backspace"] * 6)
        v.press("m", "minus", "backspace")
        type_text(v, "ore.html")
        v.press("esc")                  # not that
        v.move_to(*AWAY)
        assert has_address(v, "/web/non.html")
        for name, title in (("/web", "This is a folder"),
                            ("/bin/calc.elf", "This isn't a page"),
                            ("/a/../web/./x/../more.html", "More")):
            go(v, name)
            assert see(v, title), name
        assert has_address(v, "/web/more.html")
        # Somebody writes it, and Enter looks once more. Then one step leads
        # back.
        go(v, "/web/new.html#there")
        assert see(v, "There is no such page")
        v.cmd("write /web/new.html '<title>New</title><p id=there>Now.'")
        v.click(*ADDRESS)
        v.press("ret")
        v.move_to(*AWAY)
        assert shows(v, "Now.") and see(v, "New")
        assert has_address(v, "/web/new.html#there")
        # And once more, as somebody has changed it: this isn't only a way to
        # a place in it.
        v.cmd("write /web/new.html '<title>New</title><p id=there>Later.'")
        v.click(*ADDRESS)
        v.press("ret")
        v.move_to(*AWAY)
        assert shows(v, "Later.")
        assert has_address(v, "/web/new.html#there")
        press(v, BACK)
        assert see(v, "More")

        for where in "http://example.com/a?b", "https://example.com/a?b":
            go(v, where)
            assert has_address(v, where)
            assert see(v, "This page can't be loaded")
            assert shows(v, "There is no network card that OctoOS knows.")
            assert not see(v, "encryption", SMALL)
        go(v, "/web/more.html")

        # Two windows, one of them with a file from the window for files.
        v.press("ctrl-n")
        v.settle()
        assert see(v, "Start") and see(v, "More")
        v.press("ctrl-w", "ctrl-w")
        v.settle()
        assert not see(v, "Start") and not see(v, "More")


def test_files(image):
    with VM(image, args=RTC, setup=pages({
            "my cats#1.html": "<title>Cats</title><p>Two cats."})) as v:
        start(v)
        click_icon(v, "OctoOS", 2)
        click_icon(v, "web", 2)
        click_icon(v, "my cats#1.html")
        v.press("ctrl-i")
        v.settle()
        assert see(v, "Kind: page for Web")
        v.press("ret", "ctrl-o")
        v.settle()
        assert see(v, "Cats") and shows(v, "Two cats.")

        # Once more shows what is in it now, in the same window.
        v.cmd("write '/web/my cats#1.html' '<title>Cats</title><p>Three.'")
        choose(v, "Windows", "web")
        v.press("ret")
        v.settle()
        assert shows(v, "Three.") and not see(v, "Two cats.", SMALL)
        open_menu(v, "Windows")
        assert see(v, "Cats", SYSTEM) or len(
            SYSTEM.find(v.picture(), "Cats")) == 2


def test_a_file_with_another_name(image):
    with VM(image, args=RTC, setup=pages({
            "a#1.html": "<p>My page.<p><a href=start.html#x>Start</a>"})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, "/web/start.html")
        go(v, "/web/a%231.html#top")
        assert see(v, "a#1.html") and shows(v, "My page.")
        click_icon(v, "OctoOS", 2)
        click_icon(v, "web", 2)
        click_icon(v, "a#1.html")
        v.press("ctrl-r")
        type_text(v, "home#2\n")
        v.settle()
        v.press("ctrl-w")
        v.settle()
        click_icon(v, "web")
        v.press("ctrl-r")
        type_text(v, "pages\n")
        v.settle()
        v.press("ctrl-w")

        # The page isn't read again, but its address and its links lead to
        # where they are now. So do the pages before it.
        v.move_to(*AWAY)
        assert see(v, "home#2.html")
        assert has_address(v, "/pages/home%232.html#top")
        v.move_to(*place(v, "Start", LINK))
        assert has_address(v, "→ /pages/start.html#x")
        v.press("ctrl-g")
        v.settle()
        assert SMALL.find(v.picture(), "<p>My page.")
        v.press("ctrl-w")
        v.move_to(*AWAY)
        press(v, RELOAD)
        assert shows(v, "My page.") and see(v, "home#2.html")
        press(v, BACK)
        assert see(v, "Start") and has_address(v, "/pages/start.html")


def test_folders_and_pictures(image):
    picture = make_bmp(60, 40, 1, lambda x, y: 9 < x < 50 and y == 20,
                       palette=(0xFFFFFF, 0))
    with VM(image, args=RTC, setup=pages({
            "tree.bmp": picture, "odd.html": "<title>Odd</title>"
            "<a href=tree.bmp>My tree</a> <a href=../web/>Folder</a>"})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, "/web/odd.html")
        follow(v, "My tree")
        assert has_address(v, "/web/tree.bmp") and see(v, "tree.bmp")
        assert any("." + 40 * "#" + "." in row for row in v.picture())
        v.press("ctrl-g")               # Edit
        v.press("ctrl-w")               # this window is one of Paint
        press(v, BACK)
        follow(v, "Folder")
        assert see(v, "This is a folder")
        press(v, place(v, "Show the Folder"))
        assert see(v, "web") and see(v, "tree.bmp", SMALL)


LOOK = """<title>Look</title>
<h1>First</h1><h2>Second</h2><h3>Third</h3>
<p>A paragraph that is too long for a line of this window, so that it goes on
in the <a href="x.html">next   one</a>.</p>
<ul><li>One<li>Two<ul><li>Inside</ul></ul>
<ol start=9><li>Nine<li><p>Ten</p></ol>
<dl><dt>Term<dd>Meaning</dl>
<pre>
  two
    four
</pre><hr>
<p><code>code</code> up<sup>2</sup> <del>old</del></p>
"""


def test_how_a_page_looks(image):
    with VM(image, args=RTC, setup=pages({
            "look.html": LOOK, "low.html": "<title>Low</title><code>" +
            "x<br>" * 8 + "</code>" + "a<sub>g</sub><br>" * 40})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, "/web/look.html")

        assert at(v, "First", HEADING) == (LEFT, 12)
        second = at(v, "Second", SYSTEM)
        third = at(v, "Third", BOLD)
        assert second[0] == third[0] == LEFT and 12 < second[1] < third[1]

        # The line ends where the next word has no room.
        first = "A paragraph that is too long for a line of this window, so " \
                "that it goes on in the"
        x, y = at(v, first)
        width = len(SMALL.draw(first)[0])
        assert x == LEFT and width <= WIDTH - 2 * LEFT < width + \
            len(SMALL.draw(" next")[0])
        assert at(v, "next one", LINK) == (LEFT, y + 13)

        # Lists: the marks are outside of the text.
        one, two, inside = at(v, "One"), at(v, "Two"), at(v, "Inside")
        assert one[0] == two[0] == LEFT + 20 == inside[0] - 20
        assert two[1] - one[1] == inside[1] - two[1] == 15
        assert at(v, "9.")[1] == at(v, "Nine")[1]
        assert at(v, "10.")[1] == at(v, "Ten")[1]
        # Their dots are below each other.
        assert at(v, "9.")[0] + len(SMALL.draw("9.")[0]) == \
            at(v, "10.")[0] + len(SMALL.draw("10.")[0]) == LEFT + 20 - 7

        v.press("end")
        assert at(v, "Meaning")[0] == at(v, "Term")[0] + 20
        assert at(v, "two", TERMINAL)[0] == LEFT + 12
        assert at(v, "four", TERMINAL)[0] == LEFT + 24
        assert at(v, "four", TERMINAL)[1] - at(v, "two", TERMINAL)[1] == 12
        picture = v.picture()
        lines = [y for y in range(Y, Y + HEIGHT)
                 if picture[y][X:X + WIDTH] == "." * LEFT +
                 "#" * (WIDTH - 2 * LEFT) + "." * LEFT]
        assert len(lines) == 1 and at(v, "four", TERMINAL)[1] + 10 < \
            lines[0] - Y < at(v, "code", TERMINAL)[1]
        x, y = at(v, "up")
        assert at(v, "2") == (x + len(SMALL.draw("up")[0]) + 1, y - 3)
        x, y = X + x, Y + y
        assert "#" * 12 in picture[y + 4][x:x + 60]     # through "old"

        # What is lowered reaches into the line below. So a little of it can
        # be seen when its own line is just above the window.
        go(v, "/web/low.html")
        v.press(*["down"] * 5)
        v.settle()
        tail = [row[X:X + 50] for row in v.picture()[Y:Y + 3]]
        assert ["#" in row for row in tail] == [True, False, False]


TABLES = """<title>Tables</title>
<table border=1><tr><th>Train<th>Leaves<th>Remarks
<tr><td colspan=3>To the hill<br>and back
<tr><td>101<td>6:05<td>&nbsp;
<tr><td>A long name<td>12:00<td>This one has quite a lot of remarks, more of
them than there is room for in a line</table>
<table width="100%"><tr><td>Menu<br><a href=a>Item</a></td>
<td><h2>Layout</h2><p>Text</p></td></tr></table>
"""


def test_tables(image):
    with VM(image, args=RTC, setup=pages({"tables.html": TABLES})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, "/web/tables.html")

        # Columns below each other. The last one can have several lines.
        train, leaves = at(v, "Train", BOLD), at(v, "Leaves", BOLD)
        remarks = at(v, "Remarks", BOLD)
        assert train[1] == leaves[1] == remarks[1]
        assert at(v, "101")[0] == at(v, "A long name")[0] == LEFT
        assert at(v, "6:05")[0] == at(v, "12:00")[0] == leaves[0]
        name = len(SMALL.draw("A long name")[0]) + 1
        assert leaves[0] == LEFT + name + 14
        first = at(v, "This one has quite a lot of")
        assert first == (remarks[0], at(v, "12:00")[1])
        # And a table that is only there for the layout is none.
        menu, item = at(v, "Menu"), at(v, "Item", LINK)
        layout, text = at(v, "Layout", SYSTEM), at(v, "Text")
        assert menu[0] == item[0] == layout[0] == text[0] == LEFT
        assert first[1] < menu[1] < item[1] < layout[1] < text[1]


def test_what_leads_elsewhere(image):
    with VM(image, args=OFFLINE, setup=pages({
            "frames.html": """<title>Frames</title><frameset>
<frame src="more.html" name="left"><frame src="other.html"></frameset>
<noframes><p>Without frames.</noframes>""",
            "more.html": """<title>More</title>
<meta http-equiv="refresh" content="3; URL='sub/last.html'">
<p>Write to <a href="mailto:me@example.org">me</a>, or see
<a href="http://example.org/">that</a>, <a href="//example.org/x">this</a>
and <a href="javascript:x()">nothing</a>."""})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, "/web/frames.html")
        assert len(SMALL.find(v.picture(), "A part of this page:")) == 2
        assert shows(v, "Without frames.") and see(v, "other.html", LINK)
        follow(v, "left")
        assert see(v, "More")
        follow(v, "me")
        assert see(v, "This is an address for mail:")
        assert see(v, "OctoOS can't send mail.")
        v.press("ret")
        v.move_to(*place(v, "this", LINK))
        assert has_address(v, "→ http://example.org/x")
        assert shows(v, "and nothing.")     # it isn't a link
        follow(v, "that")
        assert see(v, "This page can't be loaded")
        assert has_address(v, "http://example.org/")
        v.press("backspace")
        follow(v, "sub/last.html")
        assert has_address(v, "/web/sub/last.html")
        assert see(v, "There is no such page")


def test_letters(image):
    soup = """<TITLE>AT&amp;T &#8211; caf&eacute;</TITLE><script>if (1 < 2)
document.write("<p>No script");</script><style>p { color: red }</style>
<!-- <p>No comment --><P ALIGN=CENTER>Middle</P>
<p>1 &lt; 2 & 3 > 2, &#65;&#x42;C &unknown; &copy 1984&#133;
<h2>Never ended<p>But this is <b>bold <i>and</b> not</i> any more.
<ul><li>In a list</ul></div></table></b>
<a href="x"><img src="y"></a> <img src="z" alt="A drawing"> <img src="q">
<unknown thing>Known.</unknown><textarea>Nothing</textarea>
<a href="a.html>x</a>"y">The end</a>
<p><a href=1>One</a><a href=2>Two</a><img alt="Three">four <a href=5>gypy</a>
"""
    latin = "<title>Grüße</title><meta http-equiv=Content-Type " \
        "content='text/html; charset=iso-8859-1'><p>Köln – 5 €, “schön”"
    utf8 = "<meta charset=utf-8><title>Übung</title><p>Šálek čaje, 日本."
    plain = "a < b &amp; c\n\n\tx = 1;\n"
    with VM(image, args=RTC, setup=pages({
            "soup.html": soup, "latin.html": latin.encode("cp1252"),
            "bare.html": latin.replace("charset", "x").encode("cp1252"),
            "utf8.html": utf8, "plain.c": plain})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, "/web/soup.html")
        assert SYSTEM.find(v.picture(), "AT&T – caf")
        x, _ = at(v, "Middle")
        width = len(SMALL.draw("Middle")[0])
        assert abs(2 * x + width - WIDTH) <= 2
        assert shows(v, "1 < 2 & 3 > 2, ABC &unknown; © 1984…", "But this is",
                     "not any more.", "In a list", "A drawing", "Known.",
                     "picture")
        assert shows(v, "Never ended", font=SYSTEM)
        assert shows(v, "bold and", font=BOLD)
        # What touches in the source has a space around it.
        assert shows(v, "The end", "One", "Two", "gypy", font=LINK)
        assert shows(v, "Three", "four")
        for text in "script", "comment", "color":
            assert not see(v, text, SMALL), text

        # Letters with accents are put together: only the others are looked
        # for.
        for name in "latin.html", "bare.html":
            go(v, "/web/" + name)
            assert shows(v, "ln – 5 €, “sch"), name
            assert SYSTEM.find(v.picture(), "Gr")
        go(v, "/web/utf8.html")
        assert shows(v, "lek", "aje,")
        x, y = X + at(v, "aje,")[0], Y + at(v, "aje,")[1]
        box = SMALL.draw("□")
        for i in range(2):              # no font has these
            left = x + len(SMALL.draw("aje, ")[0]) + 1 + i * (len(box[0]) + 1)
            assert [row[left:left + len(box[0])] for row in
                    v.picture()[y:y + 9]] == box

        go(v, "/web/plain.c")
        x, y = at(v, "a < b &amp; c", TERMINAL)
        assert at(v, "x = 1;", TERMINAL) == (x + 48, y + 25)


def test_pages_as_people_write_them(image):
    """With slips, or for what Web doesn't have."""
    nothing = "There is no text in this page."
    with VM(image, args=RTC, setup=pages({
            "cats.html": "<title>My Cats\n<h1>Two cats</h1>\n<p>Mia, Tom",
            "blank.html": "<title>&nbsp;</title><p>One",
            "none.html": "<title>None</title><p>&nbsp;<ul><li></ul><hr>",
            "made.html": "<title>Made</title><script src=a.js></script>"
                         "<div id=root></div>",
            "map.html": "<title>Map</title><img src=a.gif usemap=#m><map>"
                        "<area href=north.html alt=North><area alt=Nowhere>"
                        "<area href='south.html' alt=' '></map>of it",
            "list.html": """<title>List</title><pre>
<img src="a.gif" alt="Icon "> <a href="?N">Name</a>    Size
<img src="b.gif" alt="[DIR]"> <a href="old/">old/</a>    none
<img src="c.gif" alt="[   ]"> <a href="a.zip">a.zip</a>   48K
<a href="b"><img alt="[PIC]"></a></pre>""",
            "buttons.html": """<title>Buttons</title>
<button aria-label="Menu"><span></span></button><button>Reject</button>
<p>Text <a href="map.html"><button type="button">Go</button></a>
<input type="submit" value="Send"> <input name="q" value="field">
<form action="map.html"><button type="button">Try</button>
<label><input type="checkbox"> Yes <button>Search</button></form>""",
            "label.html": "<title>Label</title><p><label>"
                          "<input type=checkbox> Yes<p>Other words"})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, "/web/cats.html")
        assert see(v, "My Cats") and see(v, "Two cats", HEADING)
        assert shows(v, "Mia, Tom")
        go(v, "/web/blank.html")
        assert see(v, "blank.html") and shows(v, "One")
        go(v, "/web/none.html")
        assert shows(v, nothing) and not see(v, "It is made", SMALL)
        go(v, "/web/made.html")
        assert shows(v, nothing + " It is made by scripts, which Web doesn't "
                     "have.")

        go(v, "/web/map.html")
        assert at(v, "North", LINK)[0] == LEFT and shows(v, "of it")
        assert see(v, "south.html", LINK) and not see(v, "Nowhere", SMALL)
        follow(v, "North")
        assert has_address(v, "/web/north.html")

        # Columns stay below each other, and only a link has a frame.
        go(v, "/web/list.html")
        for i, line in enumerate(("Icon  ", "[DIR] ", "[   ] ")):
            assert at(v, line, TERMINAL) == (LEFT, 9 + 12 * i), line
        for text, column in ("Size", 14), ("none", 14), ("48K", 14):
            assert at(v, text, TERMINAL)[0] == LEFT + 6 * column, text
        assert see(v, "[PIC]", SMALL)

        # Without a form, a button is good for nothing, unless it is a link.
        go(v, "/web/buttons.html")
        for text in "Submit", "Reject", "Send", "Try":
            assert not see(v, text), text
        v.click(*place(v, "field", SMALL))
        v.press("ret")
        v.move_to(*AWAY)
        assert see(v, "Buttons") and see(v, "Search") and see(v, "Yes", SMALL)
        v.click(*place(v, "Go", SMALL))
        v.move_to(*AWAY)
        v.settle()
        assert see(v, "Map")

        # The words for a box end with their paragraph.
        def line():
            return [row[X:X + WIDTH] for row in v.picture()[Y:Y + 24]]
        go(v, "/web/label.html")
        before = line()
        press(v, place(v, "Other", SMALL))
        assert line() == before
        press(v, place(v, "Yes", SMALL))
        assert line() != before


def test_names_of_letters(image):
    """All that HTML 4 has mean the same as their numbers."""
    names = html.entities.name2codepoint
    page = "<title>Names</title>" + "".join(
        f"<br>{name}: x&{name};x=x&#{code};x" for name, code in names.items())
    with VM(image, args=RTC, setup=pages({"names.html": page})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, "/web/names.html")
        v.press("ctrl-a", "ctrl-c")
        choose(v, "OctoOS", "Notes")
        v.press("ctrl-v", "ctrl-s")
        v.settle()
        type_text(v, "names\n")
        v.settle()
        lines = v.cmd("cat names.txt").encode("latin1").decode().split("\n")
        assert len(lines) == len(names) and "alpha: xαx=xαx" in lines
        for line in lines:
            name, _, both = line.partition(": ")
            by_name, by_number = both.split("=")
            assert by_name == by_number and len(by_name) in (2, 3), line


def long_page(n):
    text = "<title>Long</title><h1>Long</h1>\n<ul>\n" + "".join(
        f'<li><a href="#part{i}">Go to {i}</a>\n' for i in range(n)) + "</ul>"
    words = "one two three four five six seven eight nine ten".split()
    for i in range(n):
        text += f'\n<h2 id="part{i}">Part {i}</h2>\n'
        text += "".join(f"<p>{i}.{j}: {' '.join(words * 4)}.\n"
                        for j in range(5))
    return text + '<p><a href="#top">To the top</a> <a href="#no">No</a>'


def test_places_and_the_way_back(image):
    with VM(image, args=RTC, setup=pages({"long.html": long_page(12)})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, "/web/long.html")
        follow(v, "Go to 7")
        assert has_address(v, "/web/long.html#part7")
        assert at(v, "Part 7", SYSTEM) == (LEFT, 12)

        # Page keys, arrows, the space bar.
        before = v.picture()
        v.press("spc")
        assert shows(v, "7.4: one two three four") and not see(v, "Part 7")
        v.press("shift-spc")
        v.settle()
        assert v.picture() == before
        y = at(v, "7.0: one")[1]
        v.press("down")
        assert at(v, "7.0: one")[1] == y - 26
        v.press("up")
        assert at(v, "Part 7", SYSTEM) == (LEFT, 12)

        # Back is where one was, and forward too.
        v.press("pgdn")
        v.settle()
        there = v.picture()
        v.press("backspace")
        assert has_address(v, "/web/long.html")
        assert shows(v, "Go to 7", font=LINK) and is_grey(v, BACK) is False
        press(v, FORWARD)
        assert v.picture() == there
        press(v, HOME)
        assert see(v, "Start")
        v.press("backspace")            # that loads it once more
        v.settle()
        now = v.picture()
        assert now[Y:Y + HEIGHT] == there[Y:Y + HEIGHT]
        assert not is_grey(v, FORWARD)

        # In a smaller window the same text is at the top.
        press(v, RELOAD)
        assert v.picture()[Y:Y + HEIGHT] == there[Y:Y + HEIGHT]
        v.press("home")
        follow(v, "Go to 3")
        v.press("pgdn")
        v.settle()
        first = min((y, i) for i in range(5)
                    for x, y in SMALL.find(v.picture(), f"3.{i}: one two"))
        drag(v, X + WIDTH + 8, Y + HEIGHT - 8, X + 300, Y + 200)
        assert abs(min(y for x, y in SMALL.find(
            v.picture(), f"3.{first[1]}: one two")) - first[0]) < 30
        drag(v, X + 300, Y + 200, X + WIDTH + 8, Y + HEIGHT - 8)
        v.settle()

        v.press("end")
        follow(v, "To the top")
        assert at(v, "Go to 0", LINK)[1] < 60


def test_selecting(image):
    page = "<title>Words</title><p>One <b>two</b> three four." \
        "<ul><li>five<li>six</ul><p>seven&nbsp;eight" \
        "<table><tr><td>a<td>b</table>"
    with VM(image, args=RTC, setup=pages({"words.html": page})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, "/web/words.html")

        def copied():
            """Into a new note, and back."""
            v.press("ctrl-c")
            choose(v, "OctoOS", "Notes")
            v.press("ctrl-v", "ctrl-s")
            v.settle()
            v.press("ctrl-a")
            type_text(v, "copy\n")
            v.settle()
            v.press("ctrl-w")
            v.settle()
            text = v.cmd("cat copy.txt")
            v.cmd("rm copy.txt")
            return text.replace(utf8("•"), "*")

        x, y = see(v, "One", SMALL)
        x2, y2 = see(v, "six", SMALL)
        drag(v, x, y + 4, x2 + 40, y2 + 4)
        assert not see(v, "One", SMALL)
        assert SMALL.find(inverted(v.picture()), "three four.")
        assert see(v, "seven", SMALL)
        assert copied() == "One two three four.\n\n* five\n* six"

        # A word, and with Shift up to another place. Then all of it.
        v.click(X + 200, Y + 200)
        v.click(*place(v, "four", SMALL), 2)
        v.move_to(*AWAY)
        v.settle()
        assert SMALL.find(inverted(v.picture()), "four")
        assert see(v, "three", SMALL)
        assert copied() == "four"
        v.press("ctrl-a")
        assert copied() == \
            "One two three four.\n\n* five\n* six\n\nseven eight\n\na\tb"
        v.click(X + 200, Y + 200)
        v.move_to(*AWAY)
        assert shows(v, "One", "three four.", "eight")

        # A link that isn't followed, because the mouse has left it.
        go(v, "/web/start.html")
        x, y = place(v, "it isn't hard to write one", LINK)
        v.move_to(x, y)
        v.button(1)
        v.settle()
        assert not see(v, "it isn't", LINK)
        assert LINK.find(inverted(v.picture()), "it isn't")
        v.move_to(x, y - 40)
        v.settle()
        v.button(0)
        v.move_to(*AWAY)
        assert has_address(v, "/web/start.html")


FORM = """<title>Form</title><form action="found.html">
<p>Words: <input name="q" value="fish"> <input type="submit">
<p><input type="checkbox" name="old"> old
<input type="radio" name="s" value="s"> small
<input type="radio" name="s" value="l" checked> large
<label><input type="checkbox" name="new"> new, <b>too</b></label>
<input type=radio name=s value=m id=mid> <label for=mid>middle</label>
<input type="hidden" name="t" value="de">
<select name="in"><option>others<option value="b" selected>books</select>
<p>Place: <input name="p" size="10" placeholder="Town"></form>
<form method="post" action="found.html"><textarea name="more">Some
more</textarea><input type="submit" value="Send"></form>
<form action="found.html"><input type="password" name="w"><button>Enter</button>
</form>"""


def test_forms(image):
    with VM(image, args=RTC, setup=pages({
            "form.html": FORM,
            "found.html": "<title>Found</title><p>Here."})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, "/web/form.html")
        # Of a list, there is only what is chosen: see test_lists.py.
        assert shows(v, "fish", "Some more")
        assert see(v, "books") and not see(v, "others")
        press(v, place(v, "Submit"))
        assert see(v, "Found")
        assert has_address(v, "/web/found.html?q=fish&s=l&t=de&in=b&p=")
        v.press("backspace")
        v.settle()

        # The words behind a box are as good as the box.
        for text, font in ("too", BOLD), ("middle", SMALL):
            v.click(*place(v, text, font))
            v.move_to(*AWAY)
        press(v, place(v, "Submit"))
        assert has_address(v, "/web/found.html?q=fish&new=on&s=m&t=de&in=b&p=")
        v.press("backspace")
        v.settle()

        # One that is empty says what it is for, until somebody types there.
        def has_hint():
            v.settle()
            return any(see(v, "Town", Faint(SYSTEM, i)) for i in (0, 1))
        assert has_hint()
        v.press("tab", "tab")
        assert has_hint()
        v.press("tab")
        assert not has_hint()
        v.press("tab", "tab", "tab", "tab")
        assert has_hint() and has_address(v, "/web/form.html")

        # Tab goes from field to field, and then to the address.
        v.press("tab")
        type_text(v, "red & fish")
        v.press("tab", "tab")
        type_text(v, "x")
        v.press("tab", "tab", "tab", "tab")
        assert shows(v, "red & fish", "x") and has_address(v, "/web/form.html")
        x, y = place(v, "old", SMALL)
        v.click(x - 18, y)
        x, y = place(v, "small", SMALL)
        v.click(x - 24, y)
        v.click(*place(v, "red & fish", SMALL))
        v.press("home", "delete", "ret")
        v.move_to(*AWAY)
        v.settle()
        assert see(v, "Found")
        assert has_address(v, "/web/found.html?q=ed+%26+fish&old=on&s=s&"
                           "t=de&in=b&p=x")
        v.press("backspace")

        # Nor does a password go into an address.
        for button in "Send", "Enter":
            press(v, place(v, button))
            says(v, "This form can't be sent.")
            assert see(v, "Form")


def test_large_pages(image):
    words = "<p>" + "all these words are in a very large page " * 20
    big = "<title>Large</title>" + words * 1300
    links = "<title>Links</title><ul>" + "".join(
        f'<li><a href="{i}.html">Page {i}</a>' for i in range(5000))
    assert len(big) > 1024 * 1024
    not_all = "The rest of this page isn't shown."
    with VM(image, args=RTC, setup=pages({
            "big.html": big, "links.html": links,
            "w.html": "<title>Before</title>w",
            "lines.html": "<title>Lines</title>" + "a<br>" * 150_000 +
                          "<table><tr><td>x</table>"})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        for name, title, last, font in (
                ("links", "Links", "Page 4999", LINK),
                ("lines", "Lines", not_all, SMALL),
                ("big", "Large", not_all, SMALL)):
            go(v, f"/web/{name}.html")
            assert see(v, title)
            v.press("end")
            assert shows(v, last, font=font)
            assert last != not_all or at(v, last)[0] == LEFT
        # With other lines, its end is still its end.
        drag(v, X + WIDTH + 8, Y + HEIGHT - 8, X + 300, Y + 200)
        v.settle(timeout=60)
        v.press("end")
        assert shows(v, not_all)

        # A page that is still coming is opened once more, from its folder: it
        # doesn't take the place of the one before it.
        drag(v, X + 300, Y + 200, X + 230, Y + 100)
        go(v, "/web/w.html")
        click_icon(v, "OctoOS", 2)
        click_icon(v, "web", 2)
        x, y = place(v, "web")
        drag(v, x, y, x + 190, y + 130)
        icon, title = on_icon(v, "big.html"), place(v, "web")
        v.click(*place(v, "Before"))
        v.press("tab")
        type_text(v, "/web/big.html\n")
        v.click(*title)
        v.click(*icon, 2)
        v.move_to(*AWAY)
        comes(v, "Large", timeout=60)
        v.press("backspace")
        v.settle(timeout=60)
        assert see(v, "Before") and has_address(v, "/web/w.html")


def test_little_memory(image):
    big = "<title>Large</title>" + "<p>a few words</p>" * 60000
    lines = "<title>Lines</title>" + "a<br>" * 60000
    short = "<title>Short</title>" + "a<br>" * 30000 + "The end."
    with VM(image, args=(*RTC, *LITTLE),
            setup=pages({"big.html": big, "small.html": "<p>Small.",
                         "words.html": big[:200_000], "short.html": short,
                         "lines.html": lines})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        assert see(v, "Start")
        # It ends where the memory does, and leaves some of that for others.
        go(v, "/web/lines.html")
        assert see(v, "Lines")
        v.press("end")
        assert shows(v, "The rest of this page isn't shown.")
        v.press("ctrl-n")
        v.settle()
        assert see(v, "Start")
        v.press("ctrl-w")

        # On the way back, a page has all its lines if the one that is shown
        # makes room for it.
        go(v, "/web/short.html")
        v.press("end")
        assert shows(v, "The end.")
        go(v, "/web/words.html")
        press(v, BACK)
        assert see(v, "Short") and shows(v, "The end.")
        go(v, "/web/big.html")
        assert SYSTEM.find(v.picture(), "This page is too large")
        assert has_address(v, "/web/big.html")
        go(v, "/web/small.html")
        assert shows(v, "Small.")
        for _ in range(4):
            press(v, BACK)
        assert see(v, "Start")


def test_without_a_start_page(image):
    def setup(v):
        v.mtools("mdeltree", "::/web")
        v.put("/mine.html", b"<title>Mine</title><p>Still here.")

    with VM(image, args=RTC, setup=setup) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        assert see(v, "There is no start page")
        assert has_address(v, "/web/start.html")
        go(v, "/mine.html")
        assert see(v, "Mine") and shows(v, "Still here.")
        press(v, HOME)
        assert see(v, "There is no start page")


def test_a_bad_disk(image):
    def setup(v):
        v.put("/worn.htm", b"<title>Worn</title>" + b"<p>word</p>\n" * 9000)
        fail_to_read(v, b"WORN    HTM", 60_000)

    with VM(image, args=RTC, setup=setup, drive=FAULTY) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, "/worn.htm")
        assert see(v, "This page can't be read")
        assert SMALL.find(v.picture(), "worn.htm” can't be read.")
        press(v, BACK)
        assert see(v, "Start")


def test_pages_that_mean_harm(image):
    rng = random.Random(8)
    tags = """a b p br h1 h2 ul ol li dl dt dd table tr td th pre div center
        font img form input select option textarea button blockquote hr title
        script style frame meta base code sup""".split()
    signs = ["<", ">", "&", '"', "'", "=", "&#", ";", "<!--", "-->", "\0",
             "\xff", " ", "\n", "x" * 300, "href=", "name=a", "colspan=99"]
    soup = "".join(rng.choice((
        lambda: f"<{rng.choice(tags)}>", lambda: f"</{rng.choice(tags)}>",
        lambda: rng.choice(signs), lambda: "word "))() for _ in range(40000))
    harm = {
        "deep": "<title>Deep</title>" +
                "".join(f"<{tag}>" * 3000 + "x" for tag in tags[:-8]),
        "tables": "<title>Tables</title>" + "<table><tr><td>" * 9000 + "in",
        "tag": "<title>Tag</title>x<a " + "b=c " * 100000,
        "lines": "<title>Lines</title><pre>" + "x\n" * 200000,
        "tabs": "<title>Tabs</title><pre>" + "\t" * 400000,
        "word": "<title>Word</title>" + "endless" * 60000,
        "bytes": b"<title>Bytes</title>" + rng.randbytes(300000),
        "soup": b"<title>Soup</title>" + soup.encode("latin1"),
    }
    too_much = "The rest of this page isn't shown."
    there = {"tables": "in", "lines": too_much, "word": "endless",
             "tag": "x", "tabs": too_much}
    with VM(image, args=RTC, setup=pages(
            {name + ".html": text for name, text in harm.items()})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        for name in harm:
            go(v, f"/web/{name}.html")
            assert see(v, name.capitalize())
            assert not see(v, "There isn't enough memory", SMALL)
            v.press("end")
            v.settle()
            if name in there:
                assert SMALL.find(v.picture(), there[name]), name
            v.press("pgup")
            drag(v, X + 20, Y + 30, X + 300, Y + 150)
            v.press("ctrl-c")
            v.settle(timeout=60)
        press(v, HOME)
        assert see(v, "Start")


# ---- from the network ------------------------------------------------------


def comes(v, title, font=SYSTEM, timeout=30):
    """Wait for a page with this title, or for another text."""
    v.wait_for(lambda: font.find(v.picture(), title), timeout)
    v.settle()


def visit(v, address, title):
    """The keys work in any window: from the page to its address."""
    v.press("tab")
    type_text(v, address + "\n")
    comes(v, title)


HTML = "Content-Type: text/html"

FRONT = """<html><head><title>Small Boats</title></head><body>
<table width="100%"><tr><td><img src="logo.gif" alt="Boats"></td><td>
<a href="/find">Search</a> | <a href="plans">Plans</a></td></tr></table>
<h1>Plans for small boats</h1>
<ul><li><a href="plans#canoe">A canoe</a>
<li><a href="../tools.txt?all">Which tools</a>
<li><a href="//ponds.test/deep/page.html">Ponds</a>
<li><a href="https://boats.test/new">News</a>
<li><a href="old">Old news</a></ul>
<p>Sch\xf6ne Gr\xfc\xdfe!""".encode("latin1")

PLANS = "<title>Plans</title>" + "".join(
    f"<h2 id={name}>For a {name}</h2>" + "<p>Some wood.</p>" * 20
    for name in ("dinghy", "canoe", "ferry"))


def boats(request):
    """A small site, and another one."""
    line, *head = request.decode("latin1").split("\r\n")
    path = line.split(" ")[1]
    host = next(h[6:] for h in head if h.startswith("Host: "))
    if host == "ponds.test":
        return page(b"<title>Ponds</title><base href='http://boats.test/x/'>"
                    b"<p id=a><a href='find?q=pond'>Find</a> <a href='#b'>"
                    b"Down</a><p>" + b"<br>." * 40 + b"<h2 id=b>Below</h2>",
                    HTML) if path == "/deep/page.html" else b""
    where, _, question = path.partition("?")
    if where == "/x/find":
        return page(b"", f"Location: /find?{question}", status="302 Found")
    if where == "/find":
        found = question.removeprefix("q=")
        return page(f"""<title>{found or "Search"}</title><form action="find">
<input name="q" value="{found}"> <input type="submit" value="Go"></form>
<p>Found: <a href="{found}.html">{found}</a>""".encode(), HTML)
    return {
        "/": page(FRONT, HTML + "; charset=ISO-8859-1"),
        "/plans": page(b"", "Location: plans/", status="301 Moved"),
        "/plans/": page(PLANS.encode(), HTML),
        "/tools.txt": page("saw\t<b>wood</b>\n½ &amp;\n".encode(),
                           "Content-Type: text/plain; charset=utf-8"),
        "/old": page(b"", "Location: https://boats.test/old",
                     status="301 Moved"),
        "/fish.html": page(b"<h1>Gone fishing</h1>", HTML, status="404 No"),
    }.get(where, page(b"", status="404 Not Found"))


def test_a_site(image):
    names = {"boats.test": "10.9.0.1", "ponds.test": "10.9.0.1"}
    with machine(image, RTC, names=names) as (p, v):
        p.servers[80] = Stream.server(boats)
        p.servers[443] = Bridge.to(1)           # there is none
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, "Boats.test")
        comes(v, "Small Boats")
        assert has_address(v, "http://boats.test/")
        assert shows(v, "Boats") and see(v, "Plans", LINK)
        assert SMALL.find(v.picture(), "ne Gr")     # with their two dots

        # The server says that it is elsewhere. The place in it stays.
        follow(v, "A canoe")
        comes(v, "Plans")
        assert has_address(v, "http://boats.test/plans/#canoe")
        assert at(v, "For a canoe", SYSTEM) == (LEFT, 12)
        v.press("backspace")
        comes(v, "Small Boats")
        press(v, FORWARD)
        comes(v, "Plans")
        assert at(v, "For a canoe", SYSTEM) == (LEFT, 12)
        press(v, BACK)
        comes(v, "Small Boats")

        follow(v, "Which tools")
        comes(v, "tools.txt")
        assert has_address(v, "http://boats.test/tools.txt?all")
        x, y = at(v, "saw     <b>wood</b>", TERMINAL)
        assert at(v, "½ &amp;", TERMINAL) == (x, y + 12) == (LEFT, 21)
        press(v, BACK)
        comes(v, "Small Boats")

        # In this page all links begin somewhere else, but for places in it.
        follow(v, "Ponds")
        comes(v, "Ponds")
        follow(v, "Down")
        assert has_address(v, "http://ponds.test/deep/page.html#b")
        assert see(v, "Below")
        press(v, BACK)
        v.move_to(*place(v, "Find", LINK))
        assert has_address(v, "→ http://boats.test/x/find?q=pond")
        v.click(*v.pointer())
        v.move_to(*AWAY)
        comes(v, "pond")

        # A search.
        v.press("tab")
        type_text(v, "fish\n")
        comes(v, "fish")
        assert has_address(v, "http://boats.test/find?q=fish")
        assert shows(v, "Found:")
        follow(v, "fish")               # what the server says about it
        comes(v, "Gone fishing", HEADING)
        assert see(v, "fish.html")

        # What isn't there: a page, and a server for https, to which a link
        # leads, or the other server.
        go(v, "boats.test/new")
        comes(v, "There is no such page")
        assert shows(v, "The server says: 404 Not Found")
        go(v, "boats.test")
        comes(v, "Small Boats")
        for link, where in (("News", "https://boats.test/new"),
                            ("Old news", "https://boats.test/old")):
            follow(v, link)
            comes(v, "There is no web server")
            assert has_address(v, where)
            # One can try it without that, but not if he has sent us there.
            assert bool(see(v, "Perhaps it has one without encryption:",
                            SMALL)) == (link == "News")
            press(v, BACK)
            comes(v, "Small Boats")

        go(v, "baots.test")
        comes(v, "There is no such site")
        assert shows(v, "There is no computer called “baots.test”. Is its "
                     "name spelled right? It can")
        assert not see(v, "On this disk", SMALL)
        assert not see(v, "A page on this disk", SMALL)
        # Perhaps it was meant to be a file.
        go(v, "web/cats.html")
        comes(v, "There is no computer called “web”.", SMALL)
        slash = "A page on this disk begins with a slash, such as " \
            "/web/start.html."
        assert shows(v, slash)
        go(v, "my cats.html")
        comes(v, "“my cats.html” can't be the name of a site.", SMALL)
        assert shows(v, slash)
        go(v, "web/page.html")
        comes(v, "On this disk there is", SMALL)
        follow(v, "/web/page.html")
        comes(v, "Writing a Page")
        assert has_address(v, "/web/page.html")
        # With a slash or a colon too few, it is clear what was meant.
        for typed in "http:/boats.test/find", "http//boats.test/find", \
                "HTTP:boats.test/find", "http:///boats.test/find":
            go(v, typed)
            comes(v, "Search")
            assert has_address(v, "http://boats.test/find")
            press(v, HOME)
        go(v, "https:/boats.test/new")
        comes(v, "There is no web server")
        assert has_address(v, "https://boats.test/new")
        go(v, "https//boats.test/old")
        comes(v, "There is no web server")
        assert has_address(v, "https://boats.test/old")

        # What can't be an address stays there as well.
        for typed, name in ("red fish", "red fish"), ("me@boats.test", None), \
                ("boats,test", None), ("boats.test:99999", None):
            go(v, typed)
            comes(v, f"“{name or typed}” can't be the name of a site.", SMALL)
            assert see(v, "There is no such site")
            assert has_address(v, "http://" + typed)
        for typed in "htp://boats.test", "about:blank", "C:\\web\\start.html":
            go(v, typed)
            comes(v, f"“{typed}” is neither.", SMALL)
            assert see(v, "This isn't for Web") and has_address(v, typed)

        # Without a cable, and with it again.
        v.monitor("set_link n0 off")
        go(v, "boats.test")
        comes(v, "boats.test: the network cable is not connected.", SMALL, 60)
        v.monitor("set_link n0 on")
        go(v, "boats.test/find")
        comes(v, "Search", timeout=60)


def test_what_servers_send(image):
    """Much of it isn't as it should be."""
    pages = {
        "/latin": page("<title>Latin</title><meta charset=utf-8><p>Å: 5 €"
                       .encode("cp1252"), HTML + ";charset=windows-1252"),
        "/plain.asp": page(b"\n<title>No type</title><p>Fine"),
        "/words": page(b"just <words>"),
        "/data": page(b'{"a": 1}', "Content-Type: application/json"),
        "/xhtml": page(b"<title>X</title><p>Page",
                       "Content-Type: application/xhtml+xml"),
        "/empty": page(b"", HTML),
        "/packed": page(b"\x1f\x8b", HTML, "Content-Encoding: gzip"),
        "/broken": page(b"<title>Broken</title><p>Half of" + b" it" * 30,
                        HTML)[:-20],
        "/error": page(b"", HTML, status="500 It's broken"),
        "/picture": page(b"GIF89a", "Content-Type: image/gif",
                         status="403 Forbidden"),
        "/odd": b"SSH-2.0-OpenSSH\r\n",
        "/loop": page(b"", "Location: loop", status="302 Found"),
        "/ftp": page(b"", "Location: ftp://10.0.2.2/", status="302 Found"),
        "/file": page(b"", "Location: file:///web/start.html",
                      status="302 Found"),
        "/marked": page(b"\xef\xbb\xbf <title>Marked</title><p>By three"),
        **{f"/lie{i}": page(b"<title>Lie %d</title><p>Ten words" % i, HTML,
                            "Content-Length: 1048576", length=False)
           for i in range(3)},
        "/slash": page(b"<title>Slash</title><base href='file:///'><p>"
                       b"<a href='/web/start.html'>There</a>", HTML),
        "/evil": page(b"<title>\x1b[2J&lt;/title&gt;\x07</title><p>\x00\x01"
                      b"Harmless", HTML),
    }
    failed = "This page can't be loaded"
    with web(image, pages, RTC) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        for path, title, text in (
                ("latin", "Latin", ": 5 €"),
                ("plain.asp", "No type", "Fine"),
                ("words", "words", None), ("data", "data", None),
                ("xhtml", "X", "Page"),
                ("empty", "This page is empty", "There is nothing in “"),
                ("packed", "This page can't be shown", "is compressed, and"),
                ("broken", "Broken", "The rest of this page hasn't come. "
                 "10.0.2.2: the connection ended too early."),
                ("error", failed, "The server says: 500 It's broken"),
                ("picture", failed, "The server says: 403 Forbidden"),
                ("odd", failed, "10.0.2.2: that is not a web server."),
                ("loop", failed, "10.0.2.2: it only sends us from one place "
                 "to the next."),
                ("ftp", failed,
                 "Only addresses with http:// or https:// work."),
                ("file", failed,
                 "Only addresses with http:// or https:// work."),
                ("nothing", "nothing", None), ("marked", "Marked", "By three"),
                ("evil", "</title>", "Harmless")):
            go(v, f"{v.url[7:]}/{path}")
            if text:                    # the title can be there already
                comes(v, text, SMALL)
            comes(v, title)
        go(v, "10.0.2.2:1/x")
        comes(v, "There is no web server")
        assert shows(v, "The computer “10.0.2.2” is there, but it has no web "
                     "server at this address.")
        # A page from there never leads to the disk.
        go(v, v.url[7:] + "/slash")
        comes(v, "Slash")
        follow(v, "There")
        comes(v, "start.html")
        assert has_address(v, v.url + "/web/start.html")
        assert v.asked[-1].startswith("GET /web/start.html ")
        # Three pages say that they have 1 MB, but don't keep that much once
        # they have ended, which is perhaps a little after they are shown.
        before = free_frames(v)
        for i in range(3):
            v.press("ctrl-n")
            v.settle()
            visit(v, v.url[7:] + f"/lie{i}", f"Lie {i}")
        v.wait_for(lambda: before - free_frames(v) < 400)


def free_frames(v):
    """Memory, in pages of 4 KB."""
    return int(re.search(r"free frames: (\d+)", v.cmd("ps"))[1])


class Slow:
    """A path at which the test itself answers, when it wants to."""

    def __init__(self):
        self.calls = queue.Queue()

    def __call__(self, handler):
        call = Call(handler)
        self.calls.put(call)
        call.over.wait(120)

    def call(self):
        """The next request. Many can wait at a time."""
        return self.calls.get(timeout=30)


class Call:
    def __init__(self, handler):
        self.handler, self.over = handler, threading.Event()
        self.path = handler.path

    def send(self, data):
        self.handler.wfile.write(data)

    def hang_up(self):
        self.over.set()

    def is_ended(self):
        """Web has hung up."""
        self.handler.connection.settimeout(30)
        try:
            assert self.handler.rfile.read() == b""
        except ConnectionError:
            pass
        self.over.set()
        return True


def test_while_a_page_comes(image):
    whole = page(b"<title>Slow</title><p>At last." + b" " * 20000, HTML)
    size = whole.index(b"<title>")
    slow = Slow()
    counter = "DO\ni = i + 1\nLOCATE 1, 1: PRINT i\nPAUSE 0.02\nLOOP"

    def setup(v):
        pages({"long.html": long_page(12)})(v)
        v.put("/count.bas", counter.encode())

    with web(image, {"/slow": slow, "/quick": page(b"<title>Quick</title>x",
                                                   HTML)},
             RTC, setup=setup) as v:
        v.cmd("net", 30)
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, "/web/long.html")
        before = used(v)
        x, y = at(v, "Go to 4", LINK)
        go(v, v.url[7:] + "/slow")
        first = slow.call()
        comes(v, "Waiting…", SMALL)
        # The old page can be used as ever, and so can the menus.
        assert has_address(v, f"→ {v.url}/slow") and see(v, "Long")
        v.press("down")
        assert at(v, "Go to 4", LINK) == (x, y - 26)
        open_menu(v, "File")
        assert see(v, "New Web Window")
        v.press("esc")
        first.send(whole[:size + 4096])
        comes(v, "4 KB of 20 KB", SMALL)
        v.move_to(*place(v, "Go to 4", LINK))
        assert has_address(v, "→ /web/long.html#part4")
        v.move_to(*AWAY)

        # Esc, the button, another page, or closing the window ends it.
        v.press("esc")
        assert first.is_ended()
        assert has_address(v, "/web/long.html")
        assert at(v, "Go to 4", LINK) == (x, y - 26)
        assert not see(v, "4 KB of 20 KB", SMALL)
        go(v, v.url[7:] + "/slow")
        second = slow.call()
        press(v, RELOAD)
        assert second.is_ended() and has_address(v, "/web/long.html")
        go(v, v.url[7:] + "/slow")
        third = slow.call()
        go(v, v.url[7:] + "/quick")
        comes(v, "Quick")
        assert third.is_ended()
        v.press("backspace")
        comes(v, "Long")

        # Two windows at once.
        go(v, v.url[7:] + "/slow")
        first = slow.call()
        v.press("ctrl-n")
        v.settle()
        visit(v, v.url[7:] + "/quick", "Quick")
        v.press("tab")
        type_text(v, v.url[7:] + "/slow\n")
        second = slow.call()
        v.press("ctrl-w")
        assert second.is_ended()
        first.send(whole)
        first.hang_up()
        comes(v, "Slow")
        assert shows(v, "At last.")
        nothing_leaked(v, before)

        # Another one, while a program runs in another window in front.
        press(v, RELOAD)
        first = slow.call()
        click_icon(v, "OctoOS", 2)
        open_program(v, "count")
        program = run(v, "count")

        def number():
            return trim(row[EDGE:100] for row in
                        program.dots(100, EDGE + 10)[EDGE:])
        later = whole.replace(b"Slow", b"Next").replace(b"At last", b"Behind")
        for part in later[:9000], later[9000:]:
            last = number()
            v.wait_for(lambda: number() != last)
            first.send(part)
        first.hang_up()
        v.wait_for(lambda: SYSTEM.find(v.picture(), "Next"), 30)
        last = number()
        v.wait_for(lambda: number() != last)
        v.press("ctrl-g")
        ended(v, "count")
        close(v, 3)
        assert see(v, "Next") and shows(v, "Behind.")
        assert not is_grey(v, BACK)


def test_a_page_gives_way_to_a_large_one(image):
    """There isn't enough memory for both. Somebody has the button down on the
    old one just then."""
    huge, slow = page(b"<title>Huge</title>" + b"<p>words " * 100_000, HTML), \
        Slow()
    there = {
        "/form": page(b"<title>Form</title><a href=huge>Next</a> <form action="
                      b"found><input name=q> <button>Search</button></form>"
                      b"<p>Some words", HTML),
        "/huge": slow,
    }
    with web(image, there, (*RTC, "-m", "4M")) as v:
        start(v)
        choose(v, "OctoOS", "Web")

        def send_huge(call):
            try:
                call.send(huge)
            except ConnectionError:     # it has seen that it is too much
                pass
            call.hang_up()

        for thing, font in (("Search", SYSTEM), ("Next", LINK),
                            ("Some words", SMALL)):
            go(v, v.url[7:] + "/form")
            comes(v, "Form")
            x, y = place(v, thing, font)
            follow(v, "Next")
            first = slow.call()
            v.move_to(x, y)
            v.button(1)
            v.move_to(x + 5, y)
            send_huge(first)
            # Then it asks once more, without the old page. Let go before that,
            # the button would follow the link.
            second = slow.call()
            v.wait_for(lambda: not see(v, "Next", LINK))
            v.move_to(x, y)
            v.button(0)
            v.move_to(*AWAY)
            send_huge(second)
            comes(v, "This page is too large")
        go(v, "/web/start.html")
        assert see(v, "Start")


def test_many_pages_at_once(image):
    """The desktop can have 13 files and connections, and not only Web needs
    some of them."""
    end = threading.Event()

    def drip(handler):
        """It never stops for long, so that nobody takes it for dead."""
        handler.wfile.write(page(b"<title>Drip</title>", HTML, length=False))
        while not end.wait(1):
            handler.wfile.write(b" ")

    with web(image, {"/drip": drip}, RTC) as v:
        v.cmd("net", 30)
        v.cmd("mkdir many")
        for i in range(20):
            v.cmd(f"write many/{i + 10}.html <p>Page {i + 10}. "
                  f"<a href={v.url}/drip>Go</a>")
        start(v)
        click_icon(v, "OctoOS", 2)
        click_icon(v, "many", 2)
        v.press("ctrl-a", "ctrl-o")
        v.settle(timeout=60)
        for i in range(20):             # Ctrl-E leads to the one before it
            x, y = place(v, f"Page {29 - i}.", SMALL)
            v.click(x + 30, y)
            v.move_to(*AWAY)
            v.press("ctrl-e")
        v.wait_for(lambda: len(v.asked) == 9, 30)
        choose(v, "OctoOS", "Notes")
        type_text(v, "text")
        v.press("ctrl-s")
        v.settle()
        type_text(v, "/note\n")
        v.settle()
        assert v.cmd("cat note.txt") == "text"
        choose(v, "OctoOS", "Web")      # nor does the disk have to wait
        assert see(v, "Start") and see(v, "Where to go")
        v.press("ctrl-w")
        assert len(v.asked) == 9
        end.set()                       # now it is the turn of the others
        v.wait_for(lambda: len(v.asked) == 20, 60)
        v.press("ctrl-w", "ctrl-w", "ctrl-w")   # the note and two folders
        comes(v, "Drip")


def test_servers_that_mean_harm(image):
    """Pages without an end, and nonsense in place of heads and pages."""
    rng = random.Random(5)

    def endless(head, piece):
        def answer(handler):
            handler.wfile.write(head)
            while True:                 # until Web has had enough
                handler.wfile.write(piece)
        return answer

    ok = page(b"", HTML, length=False)
    harm = {
        "words": endless(ok, b"<title>Words</title>" + b"<p>on and on" * 999),
        "tag": endless(ok + b"<title>Tag</title>x<p ", b"a=b " * 999),
        "crumbs": endless(chunks(end=b""), b"1\r\n<\r\n" * 999),
        "head": endless(b"HTTP/1.1 200 OK\r\n", b"A: b\r\n" * 999),
        "bytes": page(rng.randbytes(99999), HTML),
        "types": page(b"<title>Types</title>", "Content-Type: text/html" +
                      ";charset=" * 300, length=False),
        "nonsense": rng.randbytes(99999),
        "half": page(b"<title>Half</title><" + rng.randbytes(9999), HTML)[:-1],
    }
    with web(image, {"/" + name: answer for name, answer in harm.items()},
             RTC) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        for name in harm:
            go(v, "/web/page.html")
            go(v, f"{v.url[7:]}/{name}")
            v.wait_for(lambda: has_address(v, f"{v.url}/{name}") and
                       not see(v, "Writing a Page"), 60)
            v.settle(timeout=60)
            if name in ("words", "tag", "types", "half"):
                assert SYSTEM.find(v.picture(), name.capitalize()), name
            assert bool(see(v, "This page can't be loaded")) == (
                name in ("nonsense", "head")), name
            if name == "crumbs":
                assert SMALL.find(v.picture(), "<<<<<<<<")
        go(v, "/web/start.html")
        assert see(v, "Start")


def test_saving_files(image):
    rng = random.Random(4)
    data, music = rng.randbytes(150_000), rng.randbytes(5000)
    slow = Slow()

    def kind(name, *more):
        return f"Content-Type: application/{name}", *more

    def once(handler):
        """The second time, it isn't there any more."""
        times = sum(" /once.zip " in head for head in v.asked)
        handler.wfile.write(page(data, *kind("zip")) if times == 1 else page(
            b"<title>Too late</title>x", HTML, status="404 No"))

    odd = "/dir/%22my%20tune%22.mp3?a/b"
    whole = page(data, *kind("zip"))
    there = {
        "/boats.zip": whole, "/slow.zip": slow, "/half.zip": whole[:-1],
        "/once.zip": once,
        odd: page(music, *kind("octet-stream"), length=False),
        "/moved": page(b"", "Location: " + odd, status="302 Found"),
        "/huge.zip": page(b"x", *kind("zip", "Content-Length: 99999999"),
                          length=False),
        "/dvd.iso": page(b"x", *kind("zip", "Content-Length: 5000000000"),
                         length=False),
        "/files": page("<title>Files</title><a href='資料.zip'>In Japan</a> "
                       f"<a href='{'long' * 100}.zip'>Long</a> "
                       "<a href='Re\u0301sume\u0301.zip'>From a Mac</a>"
                       .encode(), HTML),
        "/%E8%B3%87%E6%96%99.zip": page(b"1", *kind("zip")),
        f"/{'long' * 100}.zip": page(b"22", *kind("zip")),
        "/Re%CC%81sume%CC%81.zip": page(b"333", *kind("zip")),
    }

    def save(title="The file is saved"):
        press(v, place(v, "Save"))
        if title:
            comes(v, title)

    def offered(name):
        go(v, f"{host}/{name}")
        comes(v, "This isn't a page")

    def folder():
        return {name: int(size) for name, size in re.findall(
            r"(?m)^(.*)  (\d+) bytes$", v.cmd("ls /Downloads"))}

    with web(image, there, RTC, setup=lambda v: fill(v, 1_000_000)) as v:
        host = v.url[7:]
        start(v)
        choose(v, "OctoOS", "Web")
        offered("boats.zip")
        assert shows(v, "“boats.zip” (147 KB) isn't a page. It can be saved "
                     "in the folder Downloads.")
        assert "Downloads" not in v.cmd("ls /")
        v.cmd("write /Downloads x")
        save("The file can't be saved")
        assert shows(v, "There can't be a folder Downloads for it.",
                     "There is something of that name already.")
        v.cmd("rm /Downloads")
        offered("boats.zip")
        save()
        assert shows(v, "“boats.zip” (147 KB) is in the folder Downloads now.")
        assert folder() == {"boats.zip": len(data)}
        assert has_address(v, v.url + "/boats.zip")
        press(v, place(v, "Show the Folder"))
        assert see(v, "Downloads") and see(v, "boats.zip", SMALL)
        v.press("ctrl-w")
        v.settle()

        # Another one of that name gets a number, and the next has an odd one.
        press(v, RELOAD)
        comes(v, "This isn't a page")
        save()
        offered("moved")
        assert shows(v, "“_my tune_.mp3” isn't a page. It can be saved in the "
                     "folder Downloads.")
        save()
        assert folder() == {"boats.zip": len(data), "boats 2.zip": len(data),
                            "_my tune_.mp3": len(music)}

        # What isn't complete leaves nothing: it is stopped,
        go(v, host + "/slow.zip")
        call = slow.call()
        call.send(whole)
        call.hang_up()
        comes(v, "This isn't a page")
        save(None)
        call = slow.call()
        call.send(whole[:-5000])
        comes(v, "142 KB of 147 KB", SMALL)
        assert len(folder()) == 3 and see(v, "The file is being saved")
        assert see(v, "“slow.zip” (147 KB) is on its way to the folder "
                   "Downloads. The button beside the", SMALL)
        v.press("esc")
        assert call.is_ended()
        v.settle()
        assert see(v, "This isn't a page") and see(v, "Save")
        # or something else is loaded, which asks first,
        save(None)
        call = slow.call()
        call.send(whole[:-5000])
        comes(v, "142 KB of 147 KB", SMALL)
        question = "“slow.zip” isn't complete yet. Stop", "saving it?"
        v.press("backspace")
        says(v, *question)
        assert see(v, "The file is being saved")
        # or the window is closed.
        v.press("ctrl-w")
        says(v, *question)

        # Another window can save something of the same name meanwhile.
        v.press("ctrl-n")
        v.settle()
        v.press("tab")
        type_text(v, host + "/slow.zip\n")
        other = slow.call()
        other.send(whole)
        other.hang_up()
        comes(v, "This isn't a page")
        save(None)
        other = slow.call()
        other.send(whole)
        other.hang_up()
        comes(v, "The file is saved")
        assert see(v, "“slow 2.zip” (147 KB) is in the folder Downloads now.",
                   SMALL)
        v.press("ctrl-w")
        call.send(whole[-5000:])
        call.hang_up()
        comes(v, "The file is saved")
        now = folder()
        assert now.pop("slow.zip") == now.pop("slow 2.zip") == len(data)
        assert len(now) == 3

        # So can somebody else, whose file stays.
        go(v, host + "/slow.zip")
        call = slow.call()
        call.send(whole)
        call.hang_up()
        comes(v, "This isn't a page")
        save(None)
        call = slow.call()
        call.send(whole[:-5000])
        comes(v, "142 KB of 147 KB", SMALL)
        v.cmd("write '/Downloads/slow 3.zip' mine")
        call.send(whole[-5000:])
        call.hang_up()
        comes(v, "The file can't be saved")
        assert shows(v, "“slow 3.zip” can't be saved.",
                     "There is something of that name already.")
        assert v.cmd("cat '/Downloads/slow 3.zip'") == "mine\n"
        v.cmd("rm '/Downloads/slow 3.zip'")

        # The rest doesn't come, there is no room, or it is gone.
        for name, title, text in (
                ("half", "The file isn't complete", "The rest of “half.zip” "
                 "hasn't come, so nothing of it was saved."),
                ("huge", "The file can't be saved",
                 "There isn't enough room for it on the disk."),
                ("once", "Too late", "x")):
            offered(name + ".zip")
            save(title)
            assert SMALL.find(v.picture(), text), name
        offered("dvd.iso")
        assert shows(v, "“dvd.iso” (more than 4 GB) isn't a page. It can be "
                     "saved in the folder Downloads.")
        save("The file can't be saved")
        assert len(folder()) == 5

        # Names that OctoOS can't have become some that it can.
        for link, name, size in (("In Japan", "__.zip", 1),
                                 ("Long", ("long" * 100)[:236] + ".zip", 2),
                                 ("From a Mac", "Resume.zip", 3)):
            go(v, host + "/files")
            comes(v, "Files")
            follow(v, link)
            comes(v, "This isn't a page")
            save()
            assert folder()[name] == size

        # The disk gets full while it is written.
        go(v, host + "/slow.zip")
        call = slow.call()
        call.send(whole)
        call.hang_up()
        comes(v, "This isn't a page")
        save(None)
        call = slow.call()
        call.send(whole[:-100_000])
        comes(v, "49 KB of 147 KB", SMALL)
        for name in "one", "two":
            v.cmd(f"cat /Downloads/boats.zip > /{name}")
        call.send(whole[-100_000:])
        call.hang_up()
        comes(v, "The file can't be saved")
        assert shows(v, "“slow 3.zip” can't be saved.",
                     "The disk is full, or something is wrong with it.")
        assert len(folder()) == 8
        v.press("ctrl-w")
        v.settle()
        check(v)
        assert v.mtools("mtype", "::/Downloads/boats 2.zip") == data
        assert v.mtools("mtype", "::/Downloads/_my tune_.mp3") == music


def test_keeping_pages(image):
    title = 'Cats & "Dogs" <3'
    slow = Slow()
    there = {
        "/slow": slow,
        "/cats?a=1&b=2": page(
            b"<title>Cats &amp; &quot;Dogs&quot; &lt;3</title><p>All about "
            b"<a href='more.html'>them</a>.", HTML),
        "/more.html": page(b"<title>More</title>x", HTML),
        "/notes": page("naïve\n".encode(), "Content-Type: text/plain"),
        "/half": page(b"<title>Half</title>x", HTML)[:-1],
        "/deep/based": page(b"<title>Based</title><base href='sub/'>"
                            b"<a href=x.html>Below</a>", HTML),
    }
    with web(image, there, RTC, setup=pages({
            "mine.html": "<title>Mine</title><p>My own."})) as v:
        old = v.cmd("cat /web/start.html")

        def kept():
            """The new lines of the start page."""
            new = v.cmd("cat /web/start.html")
            before, line, after = old.partition("</ul>")
            assert new.startswith(before) and new.endswith(line + after)
            return new[len(before):-len(line + after)].splitlines()

        start(v)
        choose(v, "OctoOS", "Web")
        v.press("ctrl-s")               # the start page can't be kept
        v.settle()
        assert see(v, "Start") and kept() == []
        go(v, v.url[7:] + "/cats?a=1&b=2")
        comes(v, title)
        choose(v, "File", "Keep This Page")
        says(v, "“" + title + "” is on the")
        v.press("ctrl-s")
        says(v, "This page is on the start page already.")
        go(v, "/web/mine.html")
        v.press("ctrl-s")
        says(v, "“Mine” is on the start page now.")
        assert kept() == [
            f'<li><a href="{v.url}/cats?a=1&amp;b=2">'
            'Cats &amp; &quot;Dogs&quot; &lt;3</a>',
            '<li><a href="/web/mine.html">Mine</a>']
        press(v, HOME)
        follow(v, title)
        comes(v, title)
        assert has_address(v, v.url + "/cats?a=1&b=2")

        # The start page has no such list any more, or it is gone.
        for change, begins in (
                ("write /web/start.html <h1>Hello</h1></BODY>",
                 "<h1>Hello</h1>\n<h2>Kept pages</h2>"),
                ("rm /web/start.html", "<title>Start</title>")):
            v.cmd(change)
            v.press("ctrl-s")
            says(v, "“" + title + "” is on the")
            now = v.cmd("cat /web/start.html")
            assert now.startswith(begins) and "&lt;3</a>\n</ul>" in now, now
            press(v, HOME)
            assert see(v, title, LINK)
            press(v, BACK)
            comes(v, title)

        # A page can be saved. Its links go on leading to where it was.
        choose(v, "File", "Save As…")
        assert see(v, "Save this page in “OctoOS” as:")
        type_text(v, "/web/cats\n")
        v.settle()
        assert see(v, title) and has_address(v, v.url + "/cats?a=1&b=2")
        go(v, "/web/cats.html")
        assert has_address(v, "/web/cats.html") and see(v, title)
        follow(v, "them")
        comes(v, "More")
        assert has_address(v, v.url + "/more.html")
        # What comes has to wait while somebody types the name.
        go(v, v.url[7:] + "/slow")
        call = slow.call()
        choose(v, "File", "Save As…")
        call.send(page(b"<title>Another</title>x", HTML))
        call.hang_up()
        v.settle(ticks=10)
        type_text(v, "/web/more\n")
        comes(v, "Another")
        assert v.cmd("cat /web/more.html").endswith("<title>More</title>x")

        go(v, v.url[7:] + "/deep/based")
        comes(v, "Based")
        choose(v, "File", "Save As…")
        type_text(v, "/web/based\n")
        v.settle()
        go(v, "/web/based.html")
        v.move_to(*place(v, "Below", LINK))
        assert has_address(v, "→ " + v.url + "/deep/sub/x.html")
        go(v, v.url[7:] + "/notes")
        comes(v, "notes")
        choose(v, "File", "Save As…")
        v.press("ret")
        v.settle()
        assert v.cmd("cat /notes.txt") == utf8("naïve\n")
        go(v, v.url[7:] + "/half")
        comes(v, "Half")
        choose(v, "File", "Save As…")
        says(v, "Only the beginning of this page is")
        assert not see(v, "Save this page in “OctoOS” as:")


def test_writing_a_page(image):
    """Back and forth between Notes and Web."""
    with VM(image, args=OFFLINE, setup=pages({
            "cats.html": "<h1>Cats</h1>"})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, "/web/cats.html")
        open_menu(v, "File")
        x, y = SYSTEM.find(v.picture(), "Edit")[-1]     # and one is a menu
        v.click(x + 5, y + 5)
        v.settle()
        v.press("ctrl-end")
        type_text(v, "Two of them")
        choose(v, "File", "Show")
        says(v, "Save changes to “cats.html” first?", key="esc")
        assert v.cmd("cat /web/cats.html") == "<h1>Cats</h1>"
        v.press("ctrl-g", "ret")
        v.settle()
        assert v.cmd("cat /web/cats.html") == "<h1>Cats</h1>Two of them"
        assert has_address(v, "/web/cats.html")
        assert see(v, "Cats", HEADING) and shows(v, "Two of them")

        # Back in Notes. Without changes, there is no question.
        v.press("ctrl-g")
        v.settle()
        assert SMALL.find(v.picture(), "<h1>Cats</h1>Two of them")
        v.press("backspace", "ctrl-s")
        v.settle()
        v.press("ctrl-g")
        v.settle()
        assert has_address(v, "/web/cats.html") and shows(v, "Two of the")
