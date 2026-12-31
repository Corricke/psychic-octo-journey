"""Web: pages in a window of the desktop, with files from the disk."""

import random

from desktop import (AWAY, SMALL, SYSTEM, TERMINAL, choose, drag, inverted,
                     open_menu, place, see, start, type_text)
from octo import VM, utf8
from test_desktop import RTC
from test_files import click as click_icon
from test_storage import FAULTY, fail_to_read

X, Y = 24, 73                   # where the page is in the first window, and
WIDTH, HEIGHT = 400, 240        # how large
ADDRESS = X + 110, Y - 12       # in the header
BACK, FORWARD, HOME, RELOAD = ((X + 11 + 23 * i, Y - 12) for i in range(4))
LEFT = 10                       # the margin


class Link:
    """A font whose texts are underlined."""

    def __init__(self, font):
        self.font, self.rows, self.foot = font, font.rows, font.rows - 2

    def draw(self, text):
        """The line has gaps where letters hang down."""
        rows = self.font.draw(text)
        below = ["#" in {row[i] for row in rows[self.foot:]}
                 for i in range(len(rows[0]))]
        rows[self.foot + 1] = "".join(
            "#" if c == "#" or not any(below[max(i - 1, 0):i + 2]) else "."
            for i, c in enumerate(rows[self.foot + 1]))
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
    """Whatever is behind the arrow shows a link."""
    v.settle()
    return [row[X + 92:X + WIDTH + 16] for row in v.picture()[Y - 22:Y - 1]]


def has_address(v, text):
    rows = SMALL.draw(text)
    return any(all(row[x:x + len(rows[0])] == want and "#" not in
                   row[x + len(rows[0]):x + len(rows[0]) + 12]
                   for row, want in zip(address(v)[y:], rows))
               for x in (5, 5 + len(SMALL.draw("→ x")[0]) -
                         len(SMALL.draw("x")[0]))
               for y in range(8))


def is_grey(v, button):
    """Has it only every other dot?"""
    v.settle()
    x, y = button
    picture = v.picture()
    # The arrows have a line up, one down and one across.
    return not any(picture[y + j][x + i:x + i + 3] == "###"
                   for j in range(-8, 9) for i in range(-8, 6))


def test_the_window(image):
    with VM(image, args=RTC, setup=pages({
            "more.html": "<title>More</title><p>More of it.",
            "no title.htm": "<p>Nothing <b>else</b>."})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        assert see(v, "Start") and at(v, "Web", HEADING) == (LEFT, 12)
        assert has_address(v, "/web/start.html")
        assert is_grey(v, BACK) and is_grey(v, FORWARD)

        # A link says where it leads to, while the mouse is on it.
        v.move_to(*place(v, "info.cern.ch", LINK))
        assert has_address(v, "http://info.cern.ch/")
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
                            ("https://example.com", "This page is encrypted"),
                            ("/a/../web/./x/../more.html", "More")):
            go(v, name)
            assert see(v, title), name
        assert has_address(v, "/web/more.html")
        # Perhaps it is there without encryption.
        go(v, "https://example.com/a?b")
        follow(v, "http://example.com/a?b")
        assert has_address(v, "http://example.com/a?b")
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
    with VM(image, args=RTC, setup=pages({"look.html": LOOK})) as v:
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
    with VM(image, args=RTC, setup=pages({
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
        assert has_address(v, "http://example.org/x")
        assert shows(v, "and nothing.")     # it isn't a link
        follow(v, "that")
        assert see(v, "This page is on another computer")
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
<a href="a.html>x</a>"y">The end</a>"""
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
        assert shows(v, "The end", font=LINK)
        for text in "script", "comment", "color", "Nothing":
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
<input type="hidden" name="t" value="de">
<select name="in"><option>all<option selected>books</select>
<p>Place: <input name="p" size="10"></form>
<form method="post" action="found.html"><input type="submit" value="Send">
</form>"""


def test_forms(image):
    with VM(image, args=RTC, setup=pages({
            "form.html": FORM,
            "found.html": "<title>Found</title><p>Here."})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, "/web/form.html")
        assert shows(v, "fish") and not see(v, "books", SMALL)
        press(v, place(v, "Submit"))
        assert see(v, "Found")
        assert has_address(
            v, "/web/found.html?q=fish&s=l&t=de&in=books&p=")
        v.press("backspace")
        v.settle()

        # Tab goes from field to field, and then to the address.
        v.press("tab")
        type_text(v, "red & fish")
        v.press("tab")
        type_text(v, "x")
        v.press("tab", "tab")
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
                           "t=de&in=books&p=x")
        v.press("backspace")

        press(v, place(v, "Send"))
        assert see(v, "This form can't be sent.")
        v.press("ret")
        v.settle()
        assert see(v, "Form")


def test_large_pages(image):
    words = "<p>" + "all these words are in a very large page " * 20
    big = "<title>Large</title>" + words * 1300
    links = "<title>Links</title><ul>" + "".join(
        f'<li><a href="{i}.html">Page {i}</a>' for i in range(5000))
    assert len(big) > 1024 * 1024
    with VM(image, args=RTC, setup=pages({"big.html": big, "last.html": "x",
                                          "links.html": links})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        for name, title, last, font in (
                ("links", "Links", "Page 4999", LINK),
                ("big", "Large", "The rest of this page isn't shown.",
                 SMALL)):
            go(v, f"/web/{name}.html")
            assert see(v, title)
            v.press("end")
            assert shows(v, last, font=font)
        # With other lines, its end is still its end.
        drag(v, X + WIDTH + 8, Y + HEIGHT - 8, X + 300, Y + 200)
        v.settle(timeout=60)
        v.press("end")
        assert shows(v, "The rest of this page isn't shown.")


def test_little_memory(image):
    big = "<title>Large</title>" + "<p>a few words</p>" * 60000
    with VM(image, args=(*RTC, "-m", "4M"),
            setup=pages({"big.html": big, "small.html": "<p>Small."})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        assert see(v, "Start")
        go(v, "/web/big.html")
        assert SYSTEM.find(v.picture(), "This page is too large")
        assert has_address(v, "/web/big.html")
        go(v, "/web/small.html")
        assert shows(v, "Small.")
        press(v, BACK)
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
    with VM(image, args=RTC, setup=pages(
            {name + ".html": text for name, text in harm.items()})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        for name in harm:
            go(v, f"/web/{name}.html")
            assert see(v, name.capitalize())
            v.press("end", "pgup")
            drag(v, X + 20, Y + 30, X + 300, Y + 150)
            v.press("ctrl-c")
            v.settle(timeout=60)
        press(v, HOME)
        assert see(v, "Start")
