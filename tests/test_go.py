"""The menu Go of Web with the pages that somebody has kept, the history, and
finding a word in a page."""

import re
import time

from desktop import (AWAY, SMALL, SYSTEM, answer, choose, drag, inverted,
                     open_menu, place, see, start, type_text)
from octo import VM, utf8
from test_fetch import page, web
from test_files import click as click_icon, says
from test_paint import make_bmp
from test_storage import check, fill
from test_web import (ADDRESS, BACK, BOLD, HEIGHT, HOME, HTML, LINK, OFFLINE,
                      RELOAD, WIDTH, X, Y, Slow, comes, follow, go,
                      has_address, pages, press, shows)
from test_windows import rows

FIXED = "~Back", "~Forward", "Start Page", "-", "History"


def site(title, body="x", status="200 OK"):
    return page(f"<title>{title}</title>{body}".encode(),
                HTML + "; charset=utf-8", status=status)


def menu(v, *names):
    """Open the menu Go. Is that all there is in it?"""
    open_menu(v, "Go")
    there = rows(v, *names, title="Go")
    v.press("esc")
    v.settle()
    return there


def reads(v):
    """How often something was read from the disk."""
    return int(re.search(r"ide0-hd0: .*?rd_operations=(\d+)",
                         v.monitor("info blockstats"))[1])


# ---- the kept pages ---------------------------------------------------------

def test_the_menu(image):
    """It has the links of the list in the start page, however and by whomever
    they are written, and follows each change of that file."""
    first = """<title>Mine</title><p><a href=/web/a.html>Not in the list</a>
<UL class=x id="kept">
<LI>To <A HREF='a.html'>Ants &amp; <b>bees</b></A>, which are small
<li><a class="x" href=/web/b.html>Two
lines</a><!-- <a href="c.html">Gone</a> -->
<li>More: <ul><li><a href=/web/c.html>Deeper</a></ul>
<li><a href="/web/d.html"><img src=d.gif alt="A picture"></a>
<li><a href=e.html></a><a href="mailto:ada@b.test">Ada</a>
</UL><p><a href="/web/a.html">Behind it</a>"""
    names = "Ants & bees", "Two lines", "Deeper", "A picture", "Ada"
    there = {name + ".html": f"<title>Page {name}</title>{name}"
             for name in "abcd"}
    with VM(image, args=OFFLINE,
            setup=pages({"start.html": first, **there})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        assert menu(v, *FIXED, "-", *names)
        # Nothing has changed, so nothing is read again.
        before = reads(v)
        assert menu(v, *FIXED, "-", *names) and reads(v) == before
        for name, title in zip(names, "abcd"):
            choose(v, "Go", name)
            assert see(v, f"Page {title}"), name
            assert has_address(v, f"/web/{title}.html")
        choose(v, "Go", "Ada")
        says(v, "This is an address for mail:")
        choose(v, "Go", "Back")
        assert see(v, "Page c")
        assert menu(v, "Back", "Forward", *FIXED[2:], "-", *names)
        choose(v, "Go", "Forward")
        assert see(v, "Page d")
        choose(v, "Go", "Start Page")
        assert see(v, "Mine")
        now = "Back", *FIXED[1:]
        assert menu(v, *now, "-", *names)

        # Something else on the disk has changed, and then the page itself: in
        # Notes, and by the shell.
        v.cmd("write /other.txt x")
        assert menu(v, *now, "-", *names)
        v.press("ctrl-g")               # Edit
        v.settle()
        v.press("ctrl-a")
        type_text(v, '<base href=/web/x/><ul id="kept"><a href=../b.html>'
                     'New</a></ul>')
        v.press("ctrl-s", "ctrl-e")
        assert menu(v, *now, "-", "New")
        choose(v, "Go", "New")
        assert see(v, "Page b") and has_address(v, "/web/b.html")
        for text in ("<ul id='kept'><a href=a.html>Other quotes</a></ul>",
                     "<a href=a.html>No list</a>"):
            v.cmd(f'write /web/start.html "{text}"')
            assert menu(v, *now), text
        v.cmd("rm /web/start.html")
        assert menu(v, *now)
        # The window in front has the menu, and others have none.
        v.press("ctrl-w")
        choose(v, "OctoOS", "Clock")
        assert see(v, "View") and not see(v, "Go")


def test_many_kept_pages(image):
    """More than fit on the screen, and more than a menu can have."""
    links = "".join(f"<li><a href=/web/p.html?{i}>Page number {i}</a>\n"
                    for i in range(1, 231))
    with VM(image, args=OFFLINE, setup=pages({
            "start.html": f'<title>Mine</title><ul id="kept">{links}</ul>',
            "p.html": "<title>One of them</title>"})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        open_menu(v, "Go")
        assert rows(v, *FIXED, "-", *(f"Page number {i}" for i in range(1, 13)),
                    "▼", title="Go")
        v.press("up")
        v.settle()
        assert rows(v, "▲", *(f"Page number {i}" for i in range(173, 190)),
                    ">Page number 190", title="Go")
        v.press("ret")
        v.settle()
        assert see(v, "One of them") and has_address(v, "/web/p.html?190")


def test_taking_a_page_off(image):
    """Only the line that Web has written itself goes."""
    with VM(image, args=OFFLINE, setup=pages({
            "a&b.html": "<title>Mine & <yours></title>x",
            "other.html": "<title>Other</title>x"})) as v:
        old = v.cmd("cat /web/start.html")

        def asks(*lines):
            """What is there after that? Enter means that all stays."""
            before = v.cmd("cat /web/start.html")
            v.press("ctrl-s")
            says(v, *lines)
            assert v.cmd("cat /web/start.html") == before

        def take_off():
            v.press("ctrl-s")
            answer(v, "Take It Off")
            return v.cmd("cat /web/start.html")

        start(v)
        choose(v, "OctoOS", "Web")
        for name in "a&b.html", "other.html":
            go(v, "/web/" + name)
            v.press("ctrl-s", "ret")
            v.settle()
        assert menu(v, "Back", *FIXED[1:], "-", "info.cern.ch",
                    "en.wikipedia.org", "wiby.me", "frogfind.com",
                    "Mine & <yours>", "Other")
        both = v.cmd("cat /web/start.html")
        asks("This page is on the start page already.", "Take It Off")
        v.press("ctrl-s", "esc")        # that isn't the other button
        v.settle()
        assert v.cmd("cat /web/start.html") == both
        press(v, BACK)
        line = '<li><a href="/web/a&amp;b.html">Mine &amp; &lt;yours></a>\n'
        assert line in both
        now = take_off()
        assert now == both.replace(line, "")
        # It can come back, to the end of the list.
        v.press("ctrl-s")
        says(v, "“Mine & <yours>” is on the start")
        assert v.cmd("cat /web/start.html") == \
            now.replace("</ul>", line + "</ul>")
        assert take_off() == now
        go(v, "/web/other.html")
        assert take_off() == old

        # What somebody else has written stays: in the list, with something more
        # in the line, and a line like ours that isn't in the list.
        ours = '<li><a href="/web/other.html">Other</a>'
        for text in (f'<ul id="kept">\n{ours}, my favourite\n</ul>\n',
                     f'<ul id="kept">\n<b>{ours[4:]}</b>\n</ul>\n',
                     f'<ul id="kept">\n</ul><ul>\n{ours}\n</ul>\n'):
            v.cmd("rm /web/start.html")
            for part in text.splitlines():
                v.cmd(f"echo '{part}' >> /web/start.html")
            assert v.cmd("cat /web/start.html") == text
            v.press("ctrl-s")
            v.settle()
            assert see(v, "This page is on the start page already.")
            assert not see(v, "Take It Off"), text
            v.press("ret")
            v.settle()
            assert v.cmd("cat /web/start.html") == text
        v.press("ctrl-w")
        check(v)


def test_taking_off_in_an_odd_page(image):
    """The lines end in CR LF, there is a list in the list, and no line end
    after its end."""
    page_ = ('<ul id="kept">\r\n<li>a <ul>\r\n<li>b</ul>\r\n'
             '%s<li>c\r\n</ul>').encode()
    line = b'<li><a href="/web/other.html">Its old title</a>\r\n'
    with VM(image, args=OFFLINE, setup=pages({
            "start.html": page_ % line,
            "other.html": "<title>Other</title>x"})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, "/web/other.html")
        v.press("ctrl-s")
        answer(v, "Take It Off")
        v.press("ctrl-s")
        says(v, "“Other” is on the start page now.")
        v.press("ctrl-w")
        v.settle()
        check(v)
        assert v.disk_file("/web/start.html") == (page_ % b"").replace(
            b"c\r\n</ul>",
            b'c\r\n<li><a href="/web/other.html">Other</a>\n</ul>')


# ---- the history ------------------------------------------------------------

def day(v, date):
    """The computer is switched off, and on again on that day."""
    v.poweroff()
    v.args[v.args.index("-rtc") + 1] = f"base={date},clock=vm"
    v.start()
    v.cmd("net", 30)
    start(v)
    choose(v, "OctoOS", "Web")
    comes(v, "Start")


def links(v, *names):
    """The links with these names, from the top to the bottom, and only
    these."""
    v.settle()
    picture = v.picture()
    found = {at: name for name in names for at in LINK.find(picture, name)}
    return [found[at] for at in sorted(found, key=lambda at: at[1])]


def test_history(image):
    picture = make_bmp(9, 9, 1, lambda x, y: x % 2, [0, 0xFFFFFF])
    there = {
        "/": site("Boats &amp; more", "<a href=/old>Old ones</a>"
                  "<img src=/a.bmp><p><a name=b>B"),
        "/old": page(b"", "Location: /new", status="302 Found"),
        "/new": site("New boats", "<a href=/>Home</a>"),
        "/a.bmp": page(picture, "Content-Type: image/bmp"),
        "/gone": site("Not here", status="404 Not Found"),
        "/find?q=red+fish": site("red fish: 2 results"),
        "/plain": page(b"text", "Content-Type: text/plain"),
        "/save": page(b"\0\1", "Content-Type: application/zip"),
    }
    with web(image, there, ("-rtc", "base=2026-12-28T23:10:00,clock=vm"),
             setup=pages({"mine.html": "<title>Mine</title>x"})) as v:
        host = v.url[7:]
        v.cmd("net", 30)
        start(v)
        choose(v, "OctoOS", "Web")
        choose(v, "Go", "History")
        assert see(v, "History") and has_address(v, "/web/history")
        assert shows(v, "There is no page from the network in this list yet.")
        assert not see(v, "Clear History")
        assert "history" not in v.cmd("ls /web")

        # Only what is shown counts, and only the first time.
        go(v, host + "/#b")
        comes(v, "Boats & more")
        press(v, RELOAD)
        v.wait_for(lambda: len(v.asked) >= 4)
        v.settle()
        follow(v, "Old ones")
        comes(v, "New boats")
        press(v, BACK)
        comes(v, "Boats & more")
        choose(v, "Go", "Forward")
        comes(v, "New boats")
        for path, title in (("/gone", "Not here"),
                            ("/save", "This isn't a page"),
                            ("/find?q=red+fish", "red fish: 2 results")):
            go(v, host + path)
            comes(v, title)
        go(v, "/web/mine.html")
        go(v, "10.0.2.2:9/x")
        comes(v, "There is no web server")
        lines = [f"2026-12-28 23:1{{}} {v.url}/ Boats & more",
                 f"2026-12-28 23:1{{}} {v.url}/new New boats",
                 f"2026-12-28 23:1{{}} {v.url}/find?q=red+fish "
                 "red fish: 2 results"]

        def is_kept(*lines):
            text = v.cmd("cat /web/history")
            assert re.sub(r"(?m)^([\d-]+ \d+:\d)\d ", r"\1{} ", text) == \
                "".join(line + "\n" for line in lines), text
            return True
        assert is_kept(*lines)

        # A page that hasn't worked before is new when it does.
        there["/late"] = page(b"", "Location: http://10.0.2.2:9/",
                              status="302 Found")
        go(v, host + "/late")
        comes(v, "There is no web server")
        assert is_kept(*lines)

        # The next day, and one two days later. Each page is there once a day.
        day(v, "2026-12-29T08:00:00")
        for path, title in (("/plain", "plain"), ("/", "Boats & more"),
                            ("/new", "New boats"), ("/", "Boats & more")):
            go(v, host + path)
            comes(v, title)
        choose(v, "Go", "History")
        titles = "Boats & more", "New boats", "plain", "red fish: 2 results"
        newest = ["Boats & more", "New boats", "plain"]
        before = ["red fish: 2 results", "New boats", "Boats & more"]
        assert links(v, *titles) == newest + before
        assert see(v, "Today")[1] < see(v, "Yesterday")[1]
        assert len(SMALL.find(v.picture(), "10.0.2.2")) == 6
        follow(v, "red fish: 2 results")
        comes(v, "red fish: 2 results")
        assert has_address(v, v.url + "/find?q=red+fish")
        press(v, BACK)
        comes(v, "History")
        day(v, "2026-12-31T08:00:00")
        choose(v, "Go", "History")
        assert links(v, *titles) == [titles[3]] + newest + before
        assert see(v, "29 Dec 2026")[1] < see(v, "28 Dec 2026")[1]
        assert not see(v, "Today") and not see(v, "Yesterday")

        # It is like any page: a word can be found in it, and its text be
        # copied and saved, but not in the place of the file. That leads there
        # from a window for files as well.
        v.press("ctrl-f")
        type_text(v, "RED fish\n")
        v.settle()
        assert SMALL.find(inverted(v.picture()), "red fish")
        choose(v, "File", "Save As…")
        v.press("ret")
        v.settle()
        assert "<h1>History</h1>" in v.cmd("cat /history.html")
        v.press("ctrl-w")
        click_icon(v, "OctoOS", 2)
        click_icon(v, "web", 2)
        click_icon(v, "history", 2)
        assert shows(v, "/web/history")
        assert links(v, *titles) == [titles[3]] + newest + before

        # And it can be forgotten.
        v.click(*place(v, "Clear History"))
        says(v, "All pages in this list will be", "forgotten.")
        assert "red fish" in v.cmd("cat /web/history")
        v.click(*place(v, "Clear History"))
        answer(v, "Clear")
        assert "history" not in v.cmd("ls /web")
        assert shows(v, "There is no page from the network in this list yet.")
        v.press("ctrl-w", "ctrl-w", "ctrl-w")
        check(v)


def test_an_odd_history(image):
    """Somebody else has written into the file."""
    good = "2026-12-29 9:05 http://a.test/x?<\"&amp;'> <b>Bold</b> & \"more\""
    odd = "\n".join((
        "2026-12-27 10:00 http://a.test/ Old", "", "what is this?",
        "2026-13-29 10:00 http://a.test/ No month",
        "2026-12-29 10:00 /web/start.html From the disk",
        "2026-12-29 10:00 javascript:alert(1) No",
        "2026-12-29", "2026-12-29 10:0", "0-0-0 0:0 http://a.test/ Zero",
        good, "2026-12-29 10:00 https://b.test:8080\r", "\0\1\2\xff\r",
        "2027-02-28 10:00 http://c.test/a Later",
        "2026-12-29 23:59 http://d.test/a naïve")).encode("latin1")
    names = ("Old", '<b>Bold</b> & "more"', "https://b.test:8080", "Later",
             "No", "No month", "From the disk", "Zero")
    with web(image, {"/": site("New")}, OFFLINE[:2],
             setup=pages({"history": odd})) as v:
        v.cmd("net", 30)
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, "/web/history")
        assert links(v, *names) == ["Later", "https://b.test:8080", names[1]]
        assert shows(v, "c.test", "d.test")
        picture = v.picture()
        assert [len(SYSTEM.find(picture, text)) for text in
                ("28 Feb 2027", "Today", "Clear History")] == [1, 2, 1]
        v.move_to(*place(v, names[1], LINK))
        assert has_address(v, "→ http://a.test/x?%3C%22&amp;'%3E")

        v.press("end")
        v.settle()
        assert links(v, *names)[-2:] == [names[1], "Old"]
        assert see(v, "27 Dec 2026")

        # The last line has no end: the next one gets a line of its own.
        go(v, v.url[7:])
        comes(v, "New")
        v.press("ctrl-w")
        check(v)
        now = v.disk_file("/web/history")
        assert now.startswith(odd + b"\n2026-12-29 14:0")
        assert re.fullmatch(rb"2026-12-29 14:0\d %s/ New\n" % v.url.encode(),
                            now[len(odd) + 1:]), now[len(odd):]


def test_the_history_has_an_end(image):
    """When it gets larger than 64 KB, the older half goes. If it can't be
    written, nobody says anything."""
    lines = b"".join(b"2026-12-2%d 10:00 http://a.test/%d%s A page\n" %
                     (i // 200, i, b"x" * 30) for i in range(1000))
    old = lines[:65536]
    with web(image, {"/": site("New"), "/2": site("Second")}, OFFLINE[:2],
             setup=pages({"history": old})) as v:
        assert len(old) == 65536

        def visit(path, title):
            v.cmd("net", 30)
            start(v)
            choose(v, "OctoOS", "Web")
            go(v, v.url[7:] + path)
            comes(v, title)
            v.press("ctrl-w")
            check(v)
            return v.disk_file("/web/history")

        now = visit("/", "New")
        kept, _, last = now.partition(b"2026-12-29 14:0")
        # It begins with a whole line in the middle of the old one, whose last
        # line had no end.
        assert (old + b"\n").endswith(b"\n" + kept)
        assert 32768 - 100 < len(kept) <= 32769 and last.endswith(b"/ New\n")

        # A full disk.
        v.put("/web/history", old)
        fill(v, 0)
        v.start()
        assert visit("/2", "Second") == old
        # Something else of that name, or no folder for it.
        v.mtools("mdel", "::/web/history", "::/FILLER.BIN")
        v.mtools("mmd", "::/web/history")
        v.start()
        visit("/2", "Second")
        v.mtools("mdeltree", "::/web")
        v.start()
        v.cmd("net", 30)
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, v.url[7:] + "/2")
        comes(v, "Second")
        assert "web" not in v.cmd("ls /").split()
