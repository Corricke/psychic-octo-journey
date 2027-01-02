"""Pictures in the pages of Web, from the disk and from servers on this
computer. How a file becomes dots is tested in test_pictures.py: here most of
them are black and white, and stay as they are."""

import random
import struct
import threading
import zlib

from desktop import (AWAY, SMALL, SYSTEM, answer, asks_where, choose, drag,
                     inverted, open_menu, place, see, start, type_text)
from octo import LITTLE, VM
from test_desktop import RTC
from test_fetch import page, web
from test_files import click as click_icon
from test_net import nothing_leaked, used
from test_paint import make_bmp
from test_pictures import make_gif, make_jpeg, make_png
from test_program import EDGE, Program, bring, open_program, put, run
from test_web import (ADDRESS, HEIGHT, HTML, LEFT, LINK, OFFLINE, RELOAD, WIDTH,
                      X, Y, Slow, at, comes, follow, free_frames, go,
                      has_address, pages, press, shows)

FOOT = 7                        # rows from the top of a text to its foot


def noise(w, h, seed=1):
    """Rows of # and . that are nowhere else, with a black one around them."""
    rng = random.Random(seed * 1000 + w)
    return ["#" * w, *("#" + "".join(rng.choice("#.") for _ in range(w - 2)) +
                       "#" for _ in range(h - 2)), "#" * w]


def gif(rows):
    return make_gif(len(rows[0]), len(rows), lambda x, y: rows[y][x] == "#",
                    [(255, 255, 255), (0, 0, 0)])


def png(rows):
    return make_png(len(rows[0]), len(rows), 0, 1,
                    lambda x, y: [rows[y][x] == "."])


def bmp(rows):
    """As Paint writes it."""
    return make_bmp(len(rows[0]), len(rows), 1,
                    lambda x, y: int(rows[y][x] == "#"), (0xFFFFFF, 0))


def times(rows, n):
    """Each dot n x n times."""
    return ["".join(c * n for c in row) for row in rows for _ in range(n)]


def places(v, rows):
    """Where this is in the page, each from its left and its top."""
    picture, found = v.picture(), []
    for y in range(Y, Y + HEIGHT - len(rows) + 1):
        x = picture[y].find(rows[0], X)
        while x >= 0:
            if all(picture[y + i].startswith(row, x)
                   for i, row in enumerate(rows)):
                found.append((x - X, y - Y))
            x = picture[y].find(rows[0], x + 1)
    return found


def spot(v, rows):
    """The same if it is there once."""
    v.settle()
    found = places(v, rows)
    assert len(found) == 1, found
    return found[0]


def box(w, h):
    """The room for a picture without any text."""
    return ["#" * w, *["#" + "." * (w - 2) + "#"] * (h - 2), "#" * w]


def around(rows):
    """The line around a link."""
    w = len(rows[0]) + 2
    return ["#" * w, *("#" + row + "#" for row in rows), "#" * w]


def width(text, font=SMALL):
    return len(font.draw(text)[0])


SPACE = 4                       # and each letter has a free dot behind it


def test_where_they_stand(image):
    """All in one page from the disk. Two of them touch if they do so in the
    source, but not a picture and a letter."""
    one, two, wide, piece = noise(20, 30), noise(16, 16), noise(200, 12), \
        noise(30, 10)
    with VM(image, args=OFFLINE, setup=pages({
            "one.gif": gif(one), "two.png": png(two), "wide.bmp": bmp(wide),
            "piece.gif": gif(piece), "dot.gif": gif(["#"]),
            "stand.html": """<title>Stand</title>
<p>In <img src="one.gif"> text, <a href="x">a <img src="two.png"></a>link.
<p>Three<img src=two.png><img src=two.png>times
<p><img src=dot.gif>No<img src=dot.gif alt="nothing">dots<img src=one.gif
width=1 height=2><img src=one.gif width=0 height=0><img src=one.gif width="0">
<p>Beside <img src=wide.bmp alt="Wide"> it
<p><img src=piece.gif><br><img src=piece.gif><br>
<img src=piece.gif> <img src=piece.gif><br>Below""",
            "large.html": """<title>Large</title><center>
<img src="two.png" width=48> <img src="two.png" height="32"> <img src=two.png
width=16 height=32> <img src=two.png width=16></center>
<p><img src=one.gif width=5000>"""})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, "/web/stand.html")
        # On the foot of the letters, with a space on each side.
        x, y = at(v, "In")
        assert (x, y) == (LEFT, 8 + 30 - FOOT)
        assert spot(v, one) == (LEFT + width("In") + 1 + SPACE, y + FOOT - 30)
        # In a link with a line around it, without its dot of room.
        x, y = at(v, "link.")
        assert places(v, around(two)) == [(x - SPACE - 18, y + FOOT - 18)]
        # What touches.
        x, y = at(v, "Three")
        x += width("Three") + 1 + SPACE
        assert (x, y + FOOT - 16) in places(v, two)
        assert (x + 16, y + FOOT - 16) in places(v, two)
        assert at(v, "times") == (x + 32 + SPACE, y)
        # Those of one dot or none are nothing, and nor do they make a line
        # high.
        assert shows(v, "Nodots")
        y = at(v, "Nodots")[1]
        assert y - at(v, "times")[1] == 13 + 7
        # One that takes more than half of the width stands alone.
        x, y = at(v, "Beside")
        assert spot(v, wide) == (LEFT, y + 9 + 3)
        assert at(v, "it") == (LEFT, y + 9 + 3 + 12 + 2 + 3)
        # The pieces of one picture make one, but if there is a space between
        # them, they aren't that.
        x, y = at(v, "it")
        y += 10 + 7
        assert places(v, piece) == [(LEFT, y), (LEFT, y + 10), (LEFT, y + 22),
                                    (LEFT + 30 + SPACE, y + 22)]

        go(v, "/web/large.html")
        spots = [spot(v, rows) for rows in (
            times(two, 3), times(two, 2),
            [row for row in two for _ in range(2)], two)]
        left = (WIDTH - 48 - 32 - 16 - 16 - 3 * SPACE) // 2
        assert spots == [(left, 8), (left + 48 + SPACE, 24),
                         (left + 48 + 32 + 2 * SPACE, 24),
                         (left + 48 + 32 + 16 + 3 * SPACE, 40)]
        # Never wider than a text can be there.
        columns = "".join(row[X + LEFT] for row in v.picture()[Y + 60:])
        assert "#" * (HEIGHT - 63 - 8) in columns
        v.press("end")
        v.settle()
        rows = [row[X:X + WIDTH] for row in v.picture()[Y:Y + HEIGHT]]
        assert rows[-11] == "." * LEFT + "#" * (WIDTH - 2 * LEFT) + "." * LEFT
        assert set("".join(rows[-10:])) == {"."}


def test_what_is_below_lost_ones(image):
    """When large ones can't be had, others come up into the window, and are
    asked for then. On a long page that takes some time."""
    rows = noise(50, 50)
    with web(image, {
            "/page": page(b"<title>Long</title>" + b"".join(
                b"<p><img src=none%d.gif width=300 height=470 alt=Gone>" % i
                for i in range(3)) + b"<p><img src=good.gif width=50 "
                b"height=50>" + b"<p>Words that fill a line" * 9000, HTML),
            "/good.gif": page(gif(rows))}, RTC) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, v.url[7:] + "/page")
        v.wait_for(lambda: places(v, rows), 60)
        assert len(v.asked) == 5


def test_what_can_be_seen(image):
    """A dot makes bars and lines. But what is only white is its text."""
    dot, line, white = gif(["#"]), gif(["#" * 200] * 2), gif(["." * 60] * 20)
    with VM(image, args=OFFLINE, setup=pages({
            "dot.gif": dot, "line.gif": line, "white.gif": white,
            "clear.gif": gif(["."]), "seen.html": """<title>Seen</title>
<p>May <img src=dot.gif width=50 height=9> 50
<p><img src=line.gif width=200 height=2><p>Be<img src=clear.gif width=90
height=40>low<p>By <img src=white.gif alt="Our firm"> and <a href=x><img
src=white.gif width=60 height=20></a>""",
            "drawing.bmp": bmp(noise(384, 256)),
            "link.html": "<title>Link</title><a href=x>"
                         "<img src=drawing.bmp></a>"})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, "/web/seen.html")
        all_there(v)
        x, y = at(v, "May")
        x += width("May") + 1 + SPACE
        bar = ["." + "#" * 50 + "."]
        assert (x - 1, y + FOOT - 10) in places(
            v, ["." * 52, *bar * 9, "." * 52])
        assert at(v, "50") == (x + 50 + SPACE, y)
        # The line on its own, and no room for what only makes some.
        y += 10 + 7
        assert (LEFT - 1, y) in places(v, ["." + "#" * 200 + "."] * 2 +
                                       ["." * 202])
        assert at(v, "Below") == (LEFT, y + 2 + 7 + 3)
        # There would only be a white place.
        x, y = at(v, "Our firm")
        w = width("Our firm") + 8
        assert (x - 4, y - 3) in places(v, ["#" * w, "#" + "." * (w - 2) + "#"])
        assert at(v, "picture")[1] == y

        # A whole drawing from Paint fits into a new window as it is, also if
        # it is a link.
        drawing = noise(384, 256)
        go(v, "/web/drawing.bmp")
        all_there(v)
        assert spot(v, drawing[:HEIGHT - 8]) == (LEFT, 8)
        go(v, "/web/link.html")
        all_there(v)
        assert spot(v, around(drawing)[:HEIGHT - 8]) == (LEFT, 8)

        # As long as the button is down, it is inverted, and nothing else.
        v.move_to(X + 100, Y + 100)
        v.settle()
        before = v.picture()
        v.button(1)
        v.settle()
        now = v.picture()
        assert all((a == b) == (not (X + LEFT <= x < X + LEFT + 386 and
                                     Y + 8 <= y < Y + HEIGHT))
                   for y, rows in enumerate(zip(before, now))
                   for x, (a, b) in enumerate(zip(*rows))
                   if not (90 < x - X < 120 and 90 < y - Y < 120))
        v.move_to(*AWAY)
        v.button(0)


def is_coming(v):
    """The last button is a cross as long as there is something to stop. In the
    middle of the other sign is nothing."""
    x, y = RELOAD
    return "#" in v.picture()[y][x - 1:x + 2]


def all_there(v, timeout=30):
    """Wait until no picture comes any more."""
    v.wait_for(lambda: not is_coming(v), timeout)
    v.settle()


def visit(v, path, title):
    go(v, v.url[7:] + path)
    comes(v, title)
    all_there(v)


def test_what_cannot_be_had(image):
    """There is the text that describes it, or nothing."""
    cut, lie = noise(40, 40), noise(30, 20)
    huge = png(noise(8, 8)).replace(b"\0\0\0\x08\0\0\0\x08",
                                    b"\0\1\x86\xa0\0\1\x86\xa0")
    with web(image, {
            "/bad": page(b"""<title>Bad</title>
<p>One <img src=none.gif alt="Missing" width=200 height=100> thing,
<img src=none.gif> and nothing. <a href=x><img src=none.gif></a>
<p><img src=text.gif width=300 alt="A text"> <img src=new.webp alt="New">
<img src=half.png alt="Half"> <img src=huge.png alt="Huge">
<img src=empty.gif alt="Empty"> <img alt="No address">
<img src="mailto:x" alt="Mail">
<p><img src=cut.gif alt="Cut"> <img src=lie.txt alt="Lie">
<p>Touch<img alt="Both">them""", HTML),
            "/text.gif": page(b"<p>This isn't one", "Content-Type: image/gif"),
            "/new.webp": page(b"RIFF\0\0\0\0WEBPVP8 " + bytes(99),
                              "Content-Type: image/webp"),
            "/half.png": page(png(cut)[:20]), "/huge.png": page(huge),
            "/empty.gif": page(b""), "/cut.gif": page(gif(cut))[:-150],
            "/lie.txt": page(gif(lie), HTML)}, RTC) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        visit(v, "/bad", "Bad")
        # Its room is gone as well: the frame is as large as the text.
        y = at(v, "One")[1]
        assert at(v, "thing, and nothing.")[1] == y
        for text in ("Missing", "A text", "New", "Half", "Huge", "Empty",
                     "No address", "Mail"):
            x, y = at(v, text)
            w = width(text) + 8
            top = ["#" * w, "#" + "." * (w - 2) + "#"]
            assert (x - 4, y - 3) in places(v, top), text
        assert see(v, "picture", SMALL)         # it is all that the link has
        # A frame doesn't touch the words beside it, as a picture would.
        x, y = at(v, "Touch")
        assert at(v, "Both") == (x + width("Touch") + 1 + 4 + 4, y)
        x, y = at(v, "Both")
        assert at(v, "them") == (x + width("Both") + 1 + 4 + 4, y)
        paths = [head.split(" ")[1] for head in v.asked]
        assert sorted(paths) == ["/bad", "/cut.gif", "/empty.gif",
                                 "/half.png", "/huge.png", "/lie.txt",
                                 "/new.webp", "/none.gif", "/text.gif"]
        # What has come of one is shown, and the rest is white.
        x, y = spot(v, cut[:12])
        assert x == LEFT and not see(v, "Cut", SMALL)
        assert [row[X + x:X + x + 40] for row in
                v.picture()[Y + y + 36:Y + y + 40]] == ["." * 40] * 4
        # A picture is one, whatever the server calls it.
        assert spot(v, lie) == (LEFT + 40 + SPACE, y + 20)


def test_the_text_stays(image):
    """Room is kept, and what somebody reads doesn't move when pictures above
    it need more."""
    slow = Slow()
    rows = {"/one.gif": noise(200, 120), "/two.gif": noise(100, 60),
            "/three.gif": noise(120, 90)}
    text = "".join(f"<p>Words {i} to read." for i in range(40))
    with web(image, {
            "/page": page(f"""<title>Slow</title><p>Above
<p><img src=one.gif width=200 height=120 alt="Two words"> <img src=two.gif>
{text}<p><img src=three.gif alt="Later">""".encode(), HTML),
            **{name: slow for name in rows}}, RTC) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, v.url[7:] + "/page")
        comes(v, "Slow")
        calls = {}
        for _ in range(2):
            call = slow.call()
            calls[call.path] = call

        def bring(name):
            calls[name].send(page(gif(rows[name])))
            calls[name].hang_up()

        # Room with the text in it, and a small sign where nobody knows how
        # large it is.
        x, y = at(v, "Above")
        top = y + 9 + 1 + 7
        room = box(200, 120)
        assert (LEFT, top) in places(v, room[:3])
        assert (LEFT, top + 119) in places(v, room[-1:])
        assert at(v, "Two words") == (LEFT + 4, top + 4)
        before = at(v, "Words 0 to read.")[1]
        bring("/one.gif")
        v.wait_for(lambda: places(v, rows["/one.gif"]))
        assert spot(v, rows["/one.gif"]) == (LEFT, top)
        assert at(v, "Words 0 to read.")[1] == before

        # The second one needs more, but the text stays in the window, though
        # a part of its sign can still be seen above that.
        v.press(*["down"] * 6)
        assert places(v, ["#" * 14] * 2 + ["." * 14] * 3)
        there = {i: at(v, f"Words {i} to read.") for i in (4, 7, 9)}
        assert is_coming(v)
        bring("/two.gif")
        all_there(v)
        assert {i: at(v, f"Words {i} to read.") for i in there} == there
        v.press("home")
        two = spot(v, rows["/two.gif"])
        assert two == (LEFT, top + 120 + 2 + 2)
        assert at(v, "Words 0 to read.")[1] > before

        # The third one is only asked for when somebody comes near it. At the
        # end of the page, the end stays there.
        assert len(v.asked) == 3
        v.press("end")
        call = slow.call()
        calls[call.path] = call
        there = at(v, "Words 39 to read.")
        bring("/three.gif")
        all_there(v)
        assert at(v, "Words 39 to read.") == there
        assert spot(v, rows["/three.gif"][:20]) == (LEFT, there[1] + 17)


def test_what_is_under_the_mouse_stays(image):
    """While the button is down, nothing moves: whoever lets it go means what
    was there."""
    slow, rows = Slow(), noise(150, 90)
    with web(image, {
            "/page": page(b"<title>Page</title><p><img src=a.gif><p>"
                          b"<a href=first>First of all links</a><p>" +
                          b"More words. " * 300, HTML),
            "/a.gif": slow, "/first": page(b"<title>First</title>", HTML)},
             RTC) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, v.url[7:] + "/page")
        comes(v, "Page")
        call = slow.call()
        x, y = place(v, "links", LINK)
        v.move_to(x, y)
        v.button(1)
        v.settle()
        call.send(page(gif(rows)))
        assert call.is_ended()          # Web has all of it
        v.settle(ticks=5)
        assert not places(v, rows)
        assert len(LINK.find(inverted(v.picture()), "First of")) == 1
        v.move_to(x + 100, y)
        v.button(0)                     # not that link
        v.wait_for(lambda: places(v, rows))
        v.move_to(*AWAY)
        assert place(v, "links", LINK) == (x, y + 90 - 16)
        follow(v, "links")
        comes(v, "First")


def test_the_line_with_the_picture_stays(image):
    """Also if that is the first one in the window."""
    slow = Slow()
    with web(image, {
            "/page": page(b"<title>Line</title><p>One<p>Two<p>Three<p>Four<p>"
                          b"Reading this <img src=late.gif> now." +
                          b"".join(b"<p>Line %d" % i for i in range(30)), HTML),
            "/late.gif": slow}, RTC) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, v.url[7:] + "/page")
        comes(v, "Line")
        call = slow.call()
        v.press("down", "down", "down")
        texts = "Reading this", "now."
        there = [at(v, text) for text in texts]
        assert 0 <= there[0][1] < 20
        call.send(page(gif(noise(60, 50))))
        call.hang_up()
        all_there(v)
        now = [at(v, text) for text in texts]
        assert [y for _, y in now] == [y for _, y in there]
        assert spot(v, noise(60, 50)[50 - there[0][1] - FOOT:])[1] == 0


def path_of(head):
    return head.split(" ")[1]


def test_which_are_asked_for(image):
    """Those in the window, and shortly below it, from the top on. At most four
    at a time, and each of them once."""
    slow, rows = Slow(), noise(50, 80)
    names = [f"/{i}.gif" for i in range(40)]
    with web(image, {"/page": page(("<title>Many</title>" + "".join(
            f"<p><img src={name} width=50 height=80> <img src={name}>"
            for name in names)).encode(), HTML), **dict.fromkeys(names, slow)},
            RTC) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, v.url[7:] + "/page")
        comes(v, "Many")
        first = sorted((slow.call() for _ in range(4)),
                       key=lambda call: call.path)
        assert [call.path for call in first] == names[:4]
        accept = "Accept: image/png, image/jpeg, image/gif, image/bmp"
        assert all(accept in head.split("\r\n") for head in v.asked[1:])
        v.run_for(0.5)
        assert len(v.asked) == 5
        # When one is there, it is the turn of the next one.
        for call in first[1], first[0]:
            call.send(page(gif(rows)))
            call.hang_up()
        more = [slow.call() for _ in range(2)]
        assert {call.path for call in more} == set(names[4:6])
        v.wait_for(lambda: len(places(v, rows)) == 4)
        assert is_coming(v)

        # Whoever goes to the end doesn't wait for all that is between.
        v.press("end")
        v.move_to(*AWAY)
        for call in *first[2:], *more:
            assert call.is_ended()
        last = [slow.call() for _ in range(3)]
        assert {call.path for call in last} == set(names[-3:])
        for call in last:
            call.send(page(gif(rows)))
            call.hang_up()
        all_there(v)
        assert len(places(v, rows)) == 4 and len(v.asked) == 10

        # Those that were there are still there.
        v.press("home")
        v.settle()
        assert len(places(v, rows)) == 4
        assert {slow.call().path for _ in range(4)} == set(names[2:6])


def test_stop(image):
    """And whatever else can happen before a picture is there."""
    slow, rows = Slow(), noise(60, 60)
    there = b"<title>Two</title><a href=other>Other</a><p><img src=a.gif " \
        b"width=60 height=60 alt=First><p><img src=b.gif alt=Second>" + \
        b"<p>Words" * 60 + b"<p><img src=c.gif>"
    with web(image, {"/page": page(there, HTML), "/a.gif": page(gif(rows)),
                     "/b.gif": slow, "/c.gif": slow, "/other": slow,
                     "/long": page(b"<title>Long</title><img src=b.gif>" +
                                   b"<p>Words" * 2000, HTML)},
             RTC) as v:
        v.cmd("net", 30)
        start(v)
        choose(v, "OctoOS", "Web")
        v.settle()
        before = used(v)

        def open_it():
            go(v, v.url[7:] + "/page")
            comes(v, "Two")
            call = slow.call()
            call.send(page(gif(rows))[:200])
            v.wait_for(lambda: places(v, rows))
            assert is_coming(v)
            return call

        # With the button, and with Esc. Then no other one comes either.
        for how in "button", "key":
            call = open_it()
            if how == "key":
                v.press("esc")
            else:
                press(v, RELOAD)
            assert call.is_ended()
            v.wait_for(lambda: not is_coming(v))
            assert at(v, "Second") and spot(v, rows)
            n = len(v.asked)
            v.press("end")
            v.settle(ticks=5)
            assert len(v.asked) == n and not is_coming(v)
        # But the page can be loaded again.
        v.press("home")
        press(v, RELOAD)
        again = slow.call()
        v.press("end")
        third = slow.call()
        assert (again.path, third.path) == ("/b.gif", "/c.gif")

        # While another page comes, the pictures wait. If it is stopped, they
        # go on.
        v.press("home")
        follow(v, "Other")
        other = slow.call()
        assert other.path == "/other"
        assert again.is_ended() and third.is_ended()
        v.press("esc")
        assert other.is_ended()
        again = slow.call()
        assert again.path == "/b.gif" and is_coming(v)
        follow(v, "Other")
        other = slow.call()
        other.send(page(b"<title>Other</title>", HTML))
        comes(v, "Other")
        assert again.is_ended() and not is_coming(v)
        v.press("backspace")
        comes(v, "Two")
        call = slow.call()
        # The button is about the page that is shown, not the one before it,
        # though some of its lines come first.
        go(v, v.url[7:] + "/long")
        comes(v, "Long")
        assert call.is_ended()
        call = slow.call()
        assert is_coming(v)
        press(v, RELOAD)
        assert call.is_ended() and not is_coming(v)
        v.press("backspace")
        comes(v, "Two")
        call = slow.call()
        v.press("ctrl-w")
        assert call.is_ended()
        nothing_leaked(v, before)

        # Two windows with the same page, and one of them goes away.
        choose(v, "OctoOS", "Web")
        first = open_it()
        v.press("ctrl-n")
        v.settle()
        v.press("tab")
        type_text(v, v.url[7:] + "/page\n")
        second = slow.call()
        v.press("ctrl-w")
        assert second.is_ended()
        first.send(page(gif(rows))[200:])
        first.hang_up()
        all_there(v)
        assert len(places(v, rows)) == 2


def test_the_way_back(image):
    """It leads to the same place, though the pictures aren't there at
    first."""
    tall, first = noise(120, 900), noise(100, 150)
    with web(image, {
            "/page": page(b"<title>Tall</title><p><img src=first.gif><p>Above"
                          b"<p><img src=tall.gif><p>" +
                          b"".join(b"<p>Below %d" % i for i in range(40)),
                          HTML),
            "/first.gif": page(gif(first)), "/tall.gif": page(gif(tall)),
            "/other": page(b"<title>Other</title>", HTML)}, RTC) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        visit(v, "/page", "Tall")
        for keys in ["pgdn"] * 3, ["pgdn"] * 2:         # in the middle of the
            v.press(*keys)                              # picture, and below it
            v.settle()
            there = [row[X:X + WIDTH] for row in v.picture()[Y:Y + HEIGHT]]
            assert bool(SMALL.find(v.picture(), "Below")) == (len(keys) == 2)
            visit(v, "/other", "Other")
            v.press("backspace")
            comes(v, "Tall")
            all_there(v)
            assert [row[X:X + WIDTH] for row in
                    v.picture()[Y:Y + HEIGHT]] == there


def test_another_width(image):
    """What was made smaller is made again, from the file that is there
    already."""
    small, slow = noise(30, 30), Slow()
    black = make_png(800, 400, 0, 1, lambda x, y: [0])

    def is_black(v, x, y, w, h):
        """This, and nothing around it."""
        rows = [row[X + x - 1:X + x + w + 1]
                for row in v.picture()[Y + y - 1:Y + y + h + 1]]
        return rows == ["." * (w + 2), *["." + "#" * w + "."] * h,
                        "." * (w + 2)]

    with web(image, {
            "/page": page(b"<title>Large</title><p>Above<p><img src=large.png>"
                          b"<p><img src=small.gif><blockquote><img "
                          b"src=large.png width='50%'></blockquote>", HTML),
            "/stop": page(b"<title>Stop</title><p>Above<p><img src=large.png>"
                          b"<p><img src=slow.gif>", HTML), "/slow.gif": slow,
            "/large.png": page(black), "/small.gif": page(gif(small))},
             RTC) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        visit(v, "/page", "Large")
        last = X + WIDTH + 8
        all_of_it = WIDTH - 2 * LEFT, X + WIDTH + 8
        for wide, corner in all_of_it, (280, X + 308), all_of_it:
            drag(v, last, Y + 232, corner, Y + 232)
            last = corner
            all_there(v)
            v.press("home")
            v.settle()
            top = at(v, "Above")[1] + 17
            assert is_black(v, LEFT, top, wide, wide // 2)
            # One for which there is less room, on both sides.
            v.press("end")
            all_there(v)
            half = (wide - 40) // 2
            y = spot(v, small)[1] + 30 + 7
            assert is_black(v, LEFT + 20, y, half, (half + 1) // 2)
        assert len(v.asked) == 3

        # Also if somebody has stopped those that hadn't come.
        go(v, v.url[7:] + "/stop")
        comes(v, "Stop")
        call = slow.call()
        top = at(v, "Above")[1] + 17
        v.wait_for(lambda: is_black(v, LEFT, top, 386, 193))
        v.press("esc")
        assert call.is_ended()
        drag(v, last, Y + 232, X + 308, Y + 232)
        assert is_black(v, LEFT, top, 280, 140)
        assert len(v.asked) == 6 and not is_coming(v)
        # Or while another page is on its way.
        go(v, v.url[7:] + "/slow.gif")
        call = slow.call()
        drag(v, X + 308, Y + 232, last, Y + 232)
        assert see(v, "Stop") and is_black(v, LEFT, top, 386, 193)
        v.press("esc")
        assert call.is_ended() and len(v.asked) == 7


def test_a_picture_alone(image):
    """Its own address is a page with nothing else, and Save As gives the file
    as it came."""
    first, second, third = (noise(90, 50, seed) for seed in range(3))
    photo = make_jpeg(64, 64, lambda x, y: (255 * (x > 31), 128, 128))
    with web(image, {
            "/a": page(gif(first), "Content-Type: application/octet-stream"),
            "/b.txt": page(png(second), "Content-Type: text/plain"),
            "/c%20d.jpg?x": page(photo),
            "/broken.png": page(png(first)[:40] + bytes(99)),
            "/large.gif": page(gif(first) + bytes(2 * 1024 * 1024),
                               "Content-Type: image/gif"),
            "/new.webp": page(b"RIFF\0\0\0\0WEBPVP8 " + bytes(99),
                              "Content-Type: image/webp"),
            "/html": page(b"GIF89a is a kind of picture", HTML)}, RTC,
             setup=lambda v: (v.put("/web/drawing.bmp", bmp(third)),
                              v.put("/web/photo.jpeg", photo),
                              v.put("/web/unknown", png(second)),
                              v.put("/web/words.gif", b"Some words."))) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        for path, title, rows in ("/a", "a", first), ("/b.txt", "b.txt",
                                                      second):
            visit(v, path, title)
            assert spot(v, rows) == (LEFT, 8)
        v.press("backspace")
        comes(v, "a")
        choose(v, "File", "Save As…")
        assert asks_where(v, "Save this picture in", "OctoOS")
        v.press("ret")
        v.settle()
        assert spot(v, first) == (LEFT, 8)

        # Black at the left, white at the right.
        visit(v, "/c%20d.jpg?x", "c d.jpg")
        rows = [row[X + LEFT:X + LEFT + 80] for row in
                v.picture()[Y + 8:Y + 8 + 64]]
        assert all(row.startswith("#" * 31) and "#" not in row[33:]
                   for row in rows)

        visit(v, "/broken.png", "This picture can't be shown")
        assert shows(v, "“broken.png” ends too early.")
        visit(v, "/new.webp", "This picture can't be shown")
        assert shows(v, "“new.webp” (1 KB) can't be shown. OctoOS only knows "
                     ".gif, .png, .jpg and .bmp.")
        assert see(v, "Save")
        visit(v, "/html", "html")
        assert shows(v, "GIF89a is a kind of picture")
        visit(v, "/large.gif", "This picture is too large")
        press(v, place(v, "Save"))
        comes(v, "The file is saved", timeout=60)

        # From the disk.
        click_icon(v, "OctoOS", 2)
        click_icon(v, "web", 2)
        for name in "photo.jpeg", "unknown", "words.gif", "drawing.bmp":
            click_icon(v, name)
            v.press("ctrl-i")
            v.settle()
            assert see(v, "Kind: picture"), name
            v.press("ret", "ctrl-o")
            v.settle()
            if name == "words.gif":
                assert see(v, "This picture can't be shown")
                assert shows(v, "“words.gif” isn't a picture that OctoOS can "
                             "read.")
            else:
                assert see(v, name) and not see(v, "This picture")
            v.press("ctrl-w")
        v.press("ctrl-w", "ctrl-w")     # the folders
        v.settle()
        go(v, "/web/drawing.bmp")
        assert see(v, "drawing.bmp") and spot(v, third) == (LEFT, 8)
        v.press("ctrl-g")               # Edit leads to Paint
        v.settle()
        open_menu(v, "Windows")
        assert len(SYSTEM.find([row[X + WIDTH - 200:] for row in
                                v.picture()], "drawing.bmp")) >= 2
        v.poweroff()
        assert v.disk_file("/a.gif") == gif(first)
        assert v.disk_file("/Downloads/large.gif") == \
            gif(first) + bytes(2 * 1024 * 1024)


def test_from_the_page_to_the_picture(image):
    """Two clicks lead to its own page, and Copy takes it to Paint."""
    first, second = noise(90, 50), noise(60, 30)
    with web(image, {
            "/page": page(b"<title>Page</title><base href=pics/><p>Words "
                          b"<img src=a%20b.gif alt=Boat> and <a href=../other>"
                          b"<img src=c.gif></a><p><img src=none.gif alt=Lost>",
                          HTML),
            "/pics/a%20b.gif": page(gif(first)), "/pics/c.gif":
                page(gif(second)),
            "/nothing": page(b"<title>Nothing</title><img src=none.gif>",
                             HTML)}, RTC) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        visit(v, "/page", "Page")
        x, y = spot(v, first)
        v.click(X + x + 20, Y + y + 20, 2)
        v.move_to(*AWAY)
        comes(v, "a b.gif")
        all_there(v)
        assert has_address(v, v.url + "/pics/a%20b.gif")
        assert spot(v, first) == (LEFT, 8)
        # There it is at its end.
        n = len(v.asked)
        v.click(X + 30, Y + 30, 2)
        v.move_to(*AWAY)
        v.settle()
        assert spot(v, first) == (LEFT, 8) and len(v.asked) == n
        v.press("backspace")
        comes(v, "Page")
        all_there(v)
        v.click(*place(v, "Lost", SMALL), 2)    # to hear why
        v.wait_for(lambda: has_address(v, v.url + "/pics/none.gif"))
        v.press("backspace")
        comes(v, "Page")
        all_there(v)

        # Alone it is copied as it is, and among words as its text.
        x, y = spot(v, first)
        v.drag(X + x + 5, Y + y + 20, X + x + 88, Y + y + 20)
        v.press("ctrl-c")
        choose(v, "OctoOS", "Paint")
        v.press("ctrl-v")
        v.move_to(*AWAY)
        v.settle()
        assert len(places(v, [row[2:-2] for row in first[2:-2]])) == 1
        v.press("ctrl-w")
        answer(v, "Don't Save")

        def pasted(text):
            choose(v, "OctoOS", "Notes")
            v.press("ctrl-v")
            v.settle()
            there = see(v, text, SMALL)
            v.press("ctrl-a", "backspace", "ctrl-w")
            v.settle()
            return there
        v.press("ctrl-a", "ctrl-c")
        assert pasted("Words Boat and")
        # What has neither leaves there what was there.
        visit(v, "/nothing", "Nothing")
        v.press("ctrl-a", "ctrl-c")
        open_menu(v, "Edit")
        assert see(v, "Select All") and not see(v, "Copy")
        v.press("esc")
        assert pasted("Words Boat and")


def test_ways_to_name_them(image):
    """Pages for newer browsers have several sizes of a picture, or leave it to
    a script to bring it. And the same one for those who have no scripts."""
    rows = {name: noise(w, 24) for name, w in (
        ("small", 100), ("middle", 390), ("large", 900), ("late", 40),
        ("old", 50), ("own", 60))}
    with web(image, {"/page": page(b"""<title>Ways</title>
<p><img src=large.gif srcset="small.gif 100w,large.gif 900w, middle.gif 390w,"
sizes="100vw">
<p><img srcset="own.gif, large.gif 2x">
<p>A<img src="data:image/gif;base64,R0lGODlhAQABAAAAACw=" data-src="late.gif">
<noscript><img src="late.gif"></noscript>B
<p><picture><source srcset="new.webp" type="image/webp"><img src=old.gif
loading=lazy></picture>
<p>C<img src="data:image/gif;base64,R0lGODlhAQABAAAAACw=">D""", HTML),
                     **{f"/{name}.gif": page(gif(r))
                        for name, r in rows.items()}}, RTC) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        visit(v, "/page", "Ways")
        assert {path_of(head) for head in v.asked[1:]} == {
            "/middle.gif", "/own.gif", "/late.gif", "/old.gif"}
        assert spot(v, rows["own"])[0] == spot(v, rows["old"])[0] == LEFT
        x, y = spot(v, rows["late"])            # only once
        assert at(v, "B") == (x + 40 + SPACE, y + 24 - FOOT)
        assert shows(v, "CD")

        # In a wider window, the page already knows which one it wants.
        drag(v, X + WIDTH + 8, Y + HEIGHT - 8, X + WIDTH + 38, Y + HEIGHT - 8)
        all_there(v)
        assert spot(v, rows["middle"]) == (LEFT, 8)


def test_in_a_table(image):
    """Its columns are as wide as its pictures are in the end."""
    slow, small, large = Slow(), noise(20, 20), noise(70, 40)
    wide, face = noise(330, 20), noise(50, 60)
    with web(image, {
            "/page": page(b"""<title>Table</title>
<table><tr><th>What<th>Name<th>Price
<tr><td><img src=small.gif alt="A long text for this"><td>Fish<td>Cheap
<tr><td><img src=large.gif><td>Boat<td>Dear</table>""", HTML),
            "/small.gif": slow, "/large.gif": slow,
            "/long": page(b"""<title>Long</title>
<table><tr><td>Two<br>lines<td><img src=wide.gif width=150> and some words
<td>Next</table>""", HTML),
            "/wide": page(b"<title>Wide</title><table><tr><td>A few words, "
                          b"more than that<td><img src=wide.gif></table>", HTML),
            "/wide.gif": page(gif(wide)),
            "/six": page(b"<title>Six</title><table><tr>" +
                          b"<td><img src=ship.gif>" * 6 + b"</table><table><tr>"
                          b"<td><img src=face.gif><td>Her name<br>Her room"
                          b"</table>", HTML),
            "/ship.gif": page(gif(large)), "/face.gif": page(gif(face))},
             RTC) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, v.url[7:] + "/page")
        comes(v, "Table")
        calls = {call.path: call for call in (slow.call(), slow.call())}
        text = width("A long text for this") + 1 + 8
        first = LEFT + text + 14
        assert at(v, "Fish")[0] == at(v, "Boat")[0] == first
        for name, rows in ("/small.gif", small), ("/large.gif", large):
            calls[name].send(page(gif(rows)))
            calls[name].hang_up()
        all_there(v)
        assert spot(v, small)[0] == LEFT
        x, y = at(v, "Boat")
        assert x == at(v, "Fish")[0] == LEFT + 70 + 14
        assert spot(v, large) == (LEFT, y + FOOT - 40)
        assert at(v, "Cheap")[0] == at(v, "Dear")[0] > x + width("Boat") + 14

        # Where the cells follow each other, a long one has its own line, and
        # what is long is known only now.
        visit(v, "/long", "Long")
        assert at(v, "Next") == (LEFT, at(v, "and some words")[1] + 13)
        # Where there is no room for the next cell, it doesn't touch the
        # pictures in those above it. A text beside a picture would begin at its
        # foot, so it is below that.
        visit(v, "/six", "Six")
        y = 8 + 40 + 7
        found = places(v, large)
        assert found == [*((LEFT + 84 * i, 8) for i in range(4)),
                         *((LEFT + 84 * i, y) for i in range(2))]
        x, y = spot(v, face)
        assert x == LEFT and at(v, "Her name") == (LEFT, y + 60 + 7 + 3)
        # A picture that has no room beside the first column is below that.
        visit(v, "/wide", "Wide")
        x, y = at(v, "A few words, more than that")
        assert spot(v, wide) == (LEFT, y + 12)


def test_little_memory(image):
    """Not all of a gallery can be there at once: what hasn't been seen for
    long is loaded once more. What is too much for this computer is
    its text."""
    names = [f"/{i}.gif" for i in range(60)]
    rows = [noise(300, 200, seed) for seed in range(3)]
    parts = [noise(60, 60, seed) for seed in range(4)]
    with web(image, {
            "/page": page(("<title>Gallery</title>" + "".join(
                f"<p><img src={name} alt='No {i}'>"
                for i, name in enumerate(names))).encode(), HTML),
            **{name: page(gif(rows[i % 3])) for i, name in enumerate(names)},
            "/heavy": page(b"<title>Heavy</title><p><img src=heavy.gif "
                           b"alt=Heavy><p><img src=0.gif>", HTML),
            "/heavy.gif": page(gif(rows[0]) + bytes(1_500_000)),
            "/four": page(b"<title>Four</title>" + b"".join(
                b"<img src=part%d.gif alt=Part> " % i for i in range(4)),
                HTML),
            **{f"/part{i}.gif": page(gif(part) + bytes(280_000))
               for i, part in enumerate(parts)}},
             (*RTC, *LITTLE)) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        visit(v, "/page", "Gallery")
        for _ in range(20):
            # Of the one or two in the window, some part this high is there.
            assert any(places(v, r[top:top + 30]) for r in rows
                       for top in range(0, 180, 30))
            assert not SMALL.find(v.picture(), "No ")
            for _ in range(3):          # one by one, or some never come
                v.press("pgdn")
                all_there(v)
        assert len(v.asked) >= 61
        v.press("home")
        all_there(v)
        assert spot(v, rows[0]) == (LEFT, 8)
        again = [path_of(head) for head in v.asked].count("/0.gif")
        assert again == 2, again

        visit(v, "/heavy", "Heavy")
        assert at(v, "Heavy") and places(v, rows[0][:100])
        # All of these together are too much as well, but one after the other
        # isn't.
        visit(v, "/four", "Four")
        assert [len(places(v, part)) for part in parts] == [1] * 4
        # There is still enough for others.
        choose(v, "OctoOS", "Notes")
        type_text(v, "still there")
        v.settle()
        assert see(v, "still there", SMALL)


def type_path(v, path, title):
    """Go there from the address, while the desktop may have much to do."""
    type_text(v, v.url[7:] + path + "\n")
    v.wait_for(lambda: see(v, title), 60)


def open_another(v, path, title):
    """The same in a window of its own."""
    v.press("ctrl-n")
    v.wait_for(lambda: see(v, "Start"), 60)
    v.press("tab")
    type_path(v, path, title)


def test_others_have_memory_too(image):
    """Small pictures take little of it, however many there are, and what a
    server only promises takes none. What is there already is given back if
    somebody else needs it, and not loaded again for the sake of a large one."""
    slow, size = Slow(), 1_720_000
    small, parts = noise(9, 9), [noise(50, 50, seed) for seed in range(4)]
    large = gif(noise(60, 60)) + bytes(1_300_000)
    with web(image, {
            "/icons": page(b"<title>Icons</title>" + b"".join(
                b"<img src=i%d.gif width=9 height=9> " % i
                for i in range(400)), HTML),
            **{f"/i{i}.gif": page(gif(small)) for i in range(400)},
            "/long": page(b"<title>Long</title>" +
                          b"<p>Many words that fill a page." * 24000, HTML),
            "/four": page(b"<title>Four</title>" + b"".join(
                b"<img src=p%d.gif width=50 height=50> " % i
                for i in range(4)), HTML),
            **{f"/p{i}.gif": slow for i in range(4)},
            "/end": page(b"<title>End</title>" + b"".join(
                b"<img src=s%d.gif> " % i for i in range(8)) +
                b"<p>Words" * 60 + b"<p><img src=large.gif>", HTML),
            **{f"/s{i}.gif": page(gif(parts[0])) for i in range(8)},
            "/large.gif": page(large)}, RTC,
             setup=lambda v: v.put("/text.txt", b"A line of it.\n" * 15000)
             ) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        visit(v, "/icons", "Icons")
        assert len(v.asked) == 401
        open_another(v, "/long", "Long")        # 700 KB
        v.press("ctrl-w")
        v.settle()

        # Four that say that they are large, and then hardly anything comes.
        visit(v, "/end", "End")         # first, as all else is over then
        n = len(v.asked)
        v.press("end")
        v.wait_for(lambda: places(v, noise(60, 60)[:20]), 60)
        v.press("home")
        all_there(v)
        assert len(places(v, parts[0])) == 8 and len(v.asked) == n + 1
        go(v, v.url[7:] + "/four")
        comes(v, "Four")
        calls = [slow.call() for _ in range(4)]
        for call in calls:
            part = gif(parts[int(call.path[2])]).ljust(size, b"\0")
            call.rest = page(part)[10000:]
            call.send(page(part)[:10000])
        open_another(v, "/long", "Long")
        v.press("ctrl-w")
        v.settle()
        click_icon(v, "OctoOS", 2)
        click_icon(v, "text.txt", 2)
        comes(v, "text.txt")
        assert not see(v, "needs more memory")
        v.press("ctrl-w", "ctrl-w")
        v.settle()
        # Then all of them come at once, and have to wait for each other.
        threads = [threading.Thread(target=call.send, args=(call.rest,))
                   for call in calls]
        for thread in threads:
            thread.start()
        all_there(v, 60)
        assert [len(places(v, part)) for part in parts] == [1] * 4
        assert len([1 for head in v.asked if "/p" in path_of(head)]) == 4
        for call, thread in zip(calls, threads):
            call.hang_up()
            thread.join()


def test_who_waits_for_memory(image):
    """A program in BASIC that asks for more than there is, again and again,
    doesn't keep the pictures from coming."""
    slow, rows = Slow(), noise(50, 50)
    with web(image, {
            "/page": page(b"<title>Page</title><img src=a.gif>", HTML),
            "/a.gif": slow}, (*RTC, *LITTLE), setup=lambda v: put(v, (
                "wait", "ON ERROR GOTO wait\nDIM a(130000)\nEND\n"
                        "wait: n = n + 1: LOCATE 1, 1: PRINT n\n"
                        "PAUSE 0.1\nRESUME"))) as v:
        start(v)
        click_icon(v, "OctoOS", 2)
        open_program(v, "wait")
        x, y = run(v, "wait").at(60, -10)
        drag(v, x, y, x + 200, y + 170)
        choose(v, "OctoOS", "Web")
        v.press("tab")
        type_path(v, "/page", "Page")
        call = slow.call()
        whole = page(gif(rows) + bytes(100_000))
        call.send(whole[:50_000])
        bring(v, "wait")
        program = Program(v, "wait")
        for _ in range(3):
            last = program.dots(60, EDGE + 10)
            v.wait_for(lambda: program.dots(60, EDGE + 10) != last)
        call.send(whole[50_000:])
        call.hang_up()
        v.wait_for(lambda: places(v, rows), 30)
        assert slow.calls.empty()


def leave(v, size):
    """From now on, so many KB are all that is left for who needs some."""
    v.send(f"test/leave.elf {size} &\r")
    v.expect("are left", 30)


def test_others_get_as_much_as_they_need(image):
    """Of four files that come, more than one has to go for a program in BASIC.
    They come once more when it is over."""
    slow, parts = Slow(), [noise(50, 50, seed) for seed in range(4)]
    with web(image, {
            "/four": page(b"<title>Four</title>" + b"".join(
                b"<img src=%d.gif width=50 height=50> " % i
                for i in range(4)), HTML),
            **{f"/{i}.gif": slow for i in range(4)}}, (*RTC, "-m", "4M"),
             setup=lambda v: put(v, (
                 "take", "INPUT n\nDIM a(n)\nPRINT \"All of it\""))) as v:
        start(v)
        click_icon(v, "OctoOS", 2)
        open_program(v, "take")
        run(v, "take")
        choose(v, "OctoOS", "Web")
        leave(v, 600)
        go(v, v.url[7:] + "/four")
        comes(v, "Four")
        calls = [slow.call() for _ in range(4)]
        whole = [page(gif(part) + bytes(100_000)) for part in parts]
        for call in calls:
            call.send(whole[int(call.path[1])][:50_000])
        v.settle(ticks=5)
        bring(v, "take")
        type_text(v, f"{240 * 1024 // 8}\n")
        Program(v, "take").says(f"? {240 * 1024 // 8}", "All of it")
        v.press("ctrl-w")
        for call in calls:
            try:
                call.send(whole[int(call.path[1])][50_000:])
            except ConnectionError:
                pass                    # one of those that had to go
            call.hang_up()

        def all_here():
            while not slow.calls.empty():
                calls.append(slow.call())
                calls[-1].send(whole[int(calls[-1].path[1])])
                calls[-1].hang_up()
            return all(places(v, part) for part in parts)
        v.wait_for(all_here, 30)
        assert len(calls) <= 8


def test_one_that_needs_more_than_there_is(image):
    """It is found out while it is read, when nobody has anything to give back:
    only this one is lost."""
    one, two = noise(50, 50), noise(40, 40)
    large = make_jpeg(8, 8, lambda x, y: [x * 9], ((1, 1),), scans=[
        ((0,), 0, 0, 0, 0), ((0,), 1, 63, 0, 0)])
    at = large.index(b"\xff\xc2") + 5
    large = large[:at] + struct.pack(">HH", 900, 1000) + large[at + 4:]
    with web(image, {
            "/page": page(b"<title>Page</title><img src=one.gif><p><img "
                          b"src=large.jpg width=300 alt=Large><p>"
                          b"<img src=two.gif>", HTML),
            "/one.gif": page(gif(one)), "/two.gif": page(gif(two)),
            "/large.jpg": page(large)}, (*RTC, "-m", "4M")) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        leave(v, 300)
        visit(v, "/page", "Page")
        all_there(v)
        assert see(v, "Large", SMALL)
        assert spot(v, one) and spot(v, two)


def test_servers_that_stop_in_the_middle(image):
    """What has come is shown, also if it had to wait for memory before that:
    nobody is asked for it again."""
    slow, parts = Slow(), [noise(50, 50, seed) for seed in range(2)]
    whole = [page(gif(part) + bytes(1_200_000)) for part in parts]
    with web(image, {"/page": page(b"<title>Two</title><img src=0.gif> "
                                   b"<img src=1.gif>", HTML),
                     "/0.gif": slow, "/1.gif": slow}, RTC) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, v.url[7:] + "/page")
        comes(v, "Two")
        calls = {call.path: call for call in (slow.call(), slow.call())}
        first, second = calls["/0.gif"], calls["/1.gif"]
        # The first one has most of what there may be for all of them.
        first.send(whole[0][:900_000])
        v.settle(ticks=5)
        sending = threading.Thread(target=second.send,
                                   args=(whole[1][:600_000],))
        sending.start()
        v.settle(ticks=5)
        first.send(whole[0][900_000:])
        v.wait_for(lambda: places(v, parts[0]), 30)
        sending.join()
        assert is_coming(v) and not places(v, parts[1])
        # Nothing more comes, for 30 seconds.
        v.wait_for(lambda: places(v, parts[1]), 60)
        assert not is_coming(v) and slow.calls.empty()


def test_reading_takes_turns(image):
    """A page whose pictures take long to read doesn't keep those of another one
    waiting. And those that come meanwhile don't make it begin again."""
    slow, rows = Slow(), noise(40, 30)
    many = [f"/{i}.gif" for i in range(60)]

    def black(w, h):
        data = zlib.compress(bytes((w // 8 + 1) * h), 9)
        return b"\x89PNG\r\n\x1a\n" + b"".join(
            struct.pack(">I", len(data)) + name + data +
            struct.pack(">I", zlib.crc32(name + data)) for name, data in (
                (b"IHDR", struct.pack(">IIBBBBB", w, h, 1, 0, 0, 0, 0)),
                (b"IDAT", data), (b"IEND", b"")))
    with web(image, {
            "/first": page(b"<title>First</title><p><img src=photo.png "
                           b"width=300 height=100><p>" + b"".join(
                               b"<img src=%d.gif> " % i for i in range(60)),
                           HTML),
            "/photo.png": page(black(4000, 4000)),
            **dict.fromkeys(many, slow),
            "/sizes": page(b"<title>Sizes</title>" + b"".join(
                b"<img src=large.png width=%d height=9> " % (20 + i)
                for i in range(100)), HTML),
            "/large.png": page(black(6000, 6600)),
            "/other": page(b"<title>Other</title><img src=small.gif>", HTML),
            "/small.gif": page(gif(rows))}, RTC) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        v.click(*ADDRESS)
        type_path(v, "/first", "First")
        photo = ["#" * 300] * 50
        for i in range(60):
            if places(v, photo):
                break
            call = slow.call()
            call.send(page(gif(rows)))
            call.hang_up()
            v.wait_for(lambda: places(v, photo) or len(places(v, rows)) > i)
        assert i < 59, "the photo came last"
        v.click(*ADDRESS)
        type_path(v, "/sizes", "Sizes")
        v.wait_for(lambda: places(v, ["#" * 20] * 9), 60)
        open_another(v, "/other", "Other")
        v.wait_for(lambda: places(v, rows), 60)
        v.press("ctrl-w")
        v.wait_for(lambda: not see(v, "Other"))
        assert is_coming(v)             # there is much more to do


def test_pages_come_first(image):
    """The desktop can't have more than nine files and connections for Web. If
    a page needs one, a picture gives its own away for a while."""
    slow = Slow()
    with web(image, {
            "/page": page(b"<title>Four</title>" + b"".join(
                b"<img src=%d.gif width=50 height=50> " % i for i in range(4)),
                HTML), "/slow": slow,
            **{f"/{i}.gif": slow for i in range(4)}}, RTC) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, v.url[7:] + "/page")
        comes(v, "Four")
        pictures = [slow.call() for _ in range(4)]
        waiting = []
        for i in range(9):
            v.press("ctrl-n")
            v.settle()
            v.press("tab")
            type_text(v, v.url[7:] + "/slow\n")
            waiting.append(slow.call())
            assert waiting[-1].path == "/slow"
        for call in pictures:
            assert call.is_ended()
        n = len(v.asked)
        v.run_for(0.3)
        assert len(v.asked) == n == 14
        # When the pages are there, the pictures come at last: two of them as
        # soon as there are two connections for them, and then the others.
        asked = set()
        for some in waiting[:5], waiting[5:]:
            for call in some:
                call.send(page(b"<title>Page</title>", HTML))
                call.hang_up()
            asked |= {slow.call().path for _ in range(2)}
        assert asked == {f"/{i}.gif" for i in range(4)}


def test_pages_that_mean_harm(image):
    """With pictures that want to be everything at once."""
    rng = random.Random(7)
    dot = gif(["#" * 9] * 9)
    tags = """<table> <tr> <td> </table> <a href=x> </a> <center> <p> <br> <ul>
        <li> </ul> <pre> word <h1> <blockquote>""".split()

    def picture():
        size = rng.choice(["", "width=99999 height=99999", "width=100%",
                           "height=30000", "width=1 height=9999", "height=50%",
                           "width=3 height=3", "width=-5"])
        return f"<img src={rng.randrange(15)}.gif {size}>"
    many = "<title>Many</title>" + "".join(
        rng.choice(tags + [picture()] * 9) for _ in range(4000))
    small = "<title>Small</title>" + "".join(
        f"<img src=x{i}.gif width=5 height=5>" + "<p>and<p>" * (i > 200)
        for i in range(5000))
    deep = "<title>Deep</title>" + "".join(
        f"<table><tr><td><img src={i % 15}.gif><td>" for i in range(200)) + \
        "<p>In"

    class Pages(dict):
        def get(self, path, other):
            return self[path] if path in self else page(dot)
    with web(image, Pages({f"/{name}": page(text.encode(), HTML)
                           for name, text in (("many", many), ("small", small),
                                              ("deep", deep))}), RTC) as v:
        v.cmd("net", 30)
        start(v)
        before = free_frames(v)
        choose(v, "OctoOS", "Web")
        for name in "many", "small", "deep":
            visit(v, "/" + name, name.capitalize())
            assert not see(v, "There isn't enough memory", SMALL)
            for key in "pgdn", "end", "pgup", "home":
                v.press(key)
                all_there(v, 60)
            drag(v, X + 20, Y + 30, X + 300, Y + 150)
            v.press("ctrl-c")
            v.settle(timeout=60)
        v.press("ctrl-w")
        v.settle()
        assert before - free_frames(v) < 60
