"""The menu Go of Web with the pages that somebody has kept, the history, and
finding a word in a page."""

import re

from desktop import (AWAY, SMALL, SYSTEM, answer, asks_where, choose, inverted,
                     open_menu, place, reads, see, start, type_text)
from octo import VM, utf8
from pdf import Pdf
from test_fetch import page, web
from test_files import click as click_icon, says
from test_paint import make_bmp
from test_storage import check, fill
from test_web import (ADDRESS, BACK, HEIGHT, HTML, LINK, OFFLINE, RELOAD, WIDTH,
                      X, Y, Slow, comes, follow, go, has_address, pages, press,
                      shows)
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


def disk_reads(v):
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
<li><a class="x" href=/web/b.html>Two<br>
lines</a><!-- <a href="c.html">Gone</a> -->
<li>More: <ul><li><a href=/web/c.html>Deeper <ul><li>and deeper</ul></a></ul>
<li><a href="/web/d.html"><img src=d.gif alt="A picture"></a>
<li><a href=e.html></a><a href=e.html>&nbsp;</a>
<a href="mailto:ada@b.test">Ada</a>
<li><label><input type=checkbox> Seen</label>
<li><a href=d.html>This is a name that is too long for a menu: its end goes</a>
</UL><p><a href="/web/a.html">Behind it</a>"""
    names = ("Ants & bees", "Two lines", "Deeper", "A picture", "Ada",
             "This is a name that is too lon…")
    there = {name + ".html": f"<title>Page {name}</title>{name}"
             for name in "abcd"}
    with VM(image, args=OFFLINE,
            setup=pages({"start.html": first, **there})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        assert menu(v, *FIXED, "-", *names)
        # Nothing has changed, so nothing is read again.
        before = disk_reads(v)
        assert menu(v, *FIXED, "-", *names) and disk_reads(v) == before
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
    """More than fit on the screen, and more than a menu can have, in a page
    that is so long that there is no room for it twice."""
    links = "".join(f"<li><a href=/web/p.html?{i}>Page number {i}</a>\n"
                    for i in range(1, 231))
    with VM(image, args=OFFLINE, setup=pages({
            "start.html": "<title>Mine</title>" + 16000 *
                          "<p>Some words, and there are many more of them.\n" +
                          f'<ul id="kept">{links}</ul>',
            "p.html": "<title>One of them</title>"})) as v:
        def reading():
            """How much of the disk does it need to open the menu?"""
            v.settle()
            before = disk_reads(v)
            open_menu(v, "Go")
            return disk_reads(v) - before

        start(v)
        choose(v, "OctoOS", "Web")
        comes(v, "Mine")
        first = reading()
        v.press("esc")
        v.cmd("write /other.txt x")     # only a look into the folder
        assert reading() < first / 2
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
                     f'<ul id="kept">\n{ours[:-4]}<br>\n</a></ul>\n',
                     '<ul id="kept">\n' + ours.replace(">O", " class=x>O") +
                     "\n</ul>\n",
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
    after its end. What is in a comment doesn't count."""
    page_ = ('<a href=a.html>Above</a><!-- <ul id="kept">\r\n'
             '<li><a href="/web/other.html">Gone</a>\r\n</ul> -->'
             '<ul id="kept">\r\n<li>a <ul>\r\n<li>b</ul>\r\n'
             '<li><a href="/web/other.html?all">Not this one</a>\r\n'
             '<!-- </ul><li><a href=a.html>Nor this</a> -->\r\n'
             '%s<li>c\r\n</ul>').encode()
    line = b'<li><a href="/web/other.html">Its old title</a>\r\n'
    with VM(image, args=OFFLINE, setup=pages({
            "start.html": page_ % line,
            "other.html": "<title>Other</title>x"})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, "/web/other.html")
        assert menu(v, "Back", *FIXED[1:], "-", "Not this one",
                    "Its old title")
        v.press("ctrl-s")
        answer(v, "Take It Off")
        v.press("ctrl-s")
        says(v, "“Other” is on the start page now.")
        assert menu(v, "Back", *FIXED[1:], "-", "Not this one", "Other")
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
        "/late": b"",
    }
    with web(image, there, ("-rtc", "base=2027-02-28T23:10:00,clock=vm"),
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
        lines = [f"2027-02-28 23:1{{}} {v.url}/ Boats & more",
                 f"2027-02-28 23:1{{}} {v.url}/new New boats",
                 f"2027-02-28 23:1{{}} {v.url}/find?q=red+fish "
                 "red fish: 2 results"]

        def is_kept(*lines):
            text = v.cmd("cat /web/history")
            assert re.sub(r"(?m)^([\d-]+ \d+:\d)\d ", r"\1{} ", text) == \
                "".join(line + "\n" for line in lines), text
            return True
        assert is_kept(*lines)

        # A page that hasn't worked before is new when it does.
        go(v, host + "/late")
        comes(v, "This page can't be loaded")
        assert is_kept(*lines)
        there["/late"] = site("Late")
        press(v, RELOAD)
        comes(v, "Late")
        press(v, RELOAD)
        v.wait_for(lambda: v.asked[-1].startswith("GET /late") and
                   v.asked[-2].startswith("GET /late"))
        v.settle()
        assert is_kept(*lines, f"2027-02-28 23:1{{}} {v.url}/late Late")

        # The next day, and one two days later. Each page is there once a day.
        day(v, "2027-03-01T08:00:00")
        for path, title in (("/plain", "plain"), ("/", "Boats & more"),
                            ("/new", "New boats"), ("/", "Boats & more")):
            go(v, host + path)
            comes(v, title)
        choose(v, "Go", "History")
        titles = ("Boats & more", "New boats", "plain", "red fish: 2 results",
                  "Late")
        newest = ["Boats & more", "New boats", "plain"]
        before = ["Late", "red fish: 2 results", "New boats", "Boats & more"]
        assert links(v, *titles) == newest + before
        assert see(v, "Today")[1] < see(v, "Yesterday")[1]
        assert len(SMALL.find(v.picture(), "10.0.2.2")) == 7
        follow(v, "red fish: 2 results")
        comes(v, "red fish: 2 results")
        assert has_address(v, v.url + "/find?q=red+fish")
        press(v, BACK)
        comes(v, "History")
        day(v, "2027-03-03T08:00:00")
        choose(v, "Go", "History")
        now = [titles[3]] + newest + before     # and the last is below
        assert links(v, *titles) == now[:-1]
        assert see(v, "1 Mar 2027")[1] < see(v, "28 Feb 2027")[1]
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
        v.press("ctrl-p")
        assert asks_where(v, "Save this page as PDF in", "web")
        type_text(v, "/seen.pdf\n")
        v.settle(timeout=60)
        pdf = Pdf(v.disk_file("/seen.pdf"))
        assert pdf.title == "History"
        lines = pdf.draw(0)[0].text()
        assert "1 Mar 2027" in lines and any("red fish" in s for s in lines)
        v.press("ctrl-w")
        click_icon(v, "OctoOS", 2)
        click_icon(v, "web", 2)
        click_icon(v, "history", 2)
        assert shows(v, "/web/history")
        assert links(v, *titles) == now[:-1]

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


def test_a_page_that_works_at_last(image):
    """It is remembered when it is shown for the first time, also by Reload or
    Back, if there has only been a page that says why it isn't there."""
    there = {"/none": b"", "/busy": site("Busy", status="503 Busy"),
             "/a": site("Ants", "<a href=#b>Further down</a><p><a name=b>B")}
    with web(image, there, OFFLINE[:2]) as v:
        host = v.url[7:]

        def remembered():
            return [line.split(" ", 3)[3] for line in
                    v.cmd("cat /web/history").splitlines()]

        v.cmd("net", 30)
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, host + "/none")
        comes(v, "This page can't be loaded")
        go(v, host + "/busy")
        comes(v, "Busy")
        assert "history" not in v.cmd("ls /web")
        there["/none"], there["/busy"] = site("Nothing"), site("Free")
        press(v, RELOAD)
        comes(v, "Free")
        press(v, BACK)
        comes(v, "Nothing")
        choose(v, "Go", "Forward")
        comes(v, "Free")
        assert remembered() == ["Free", "Nothing"]
        # Another place in a page is no other page.
        go(v, host + "/a")
        comes(v, "Ants")
        follow(v, "Further down")
        v.settle()
        assert has_address(v, v.url + "/a#b")
        press(v, RELOAD)
        v.wait_for(lambda: sum(a.startswith("GET /a") for a in v.asked) == 2)
        v.settle()
        assert remembered() == ["Free", "Nothing", "Ants"]


def test_a_page_comes_during_a_question(image):
    """What is done then is about the page that the question was about."""
    slow = Slow()
    with web(image, {"/a": slow, "/b": slow, "/x": site("x")},
             OFFLINE[:2]) as v:
        def answer_with(title):
            call = slow.call()
            call.send(site(title))
            call.hang_up()

        def comes_during(title, button):
            """This page comes while the question with this button is there."""
            v.wait_for(lambda: see(v, button))
            answer_with(title)
            v.cmd(f"fetch {v.url}/x")   # by then it is there, most likely
            v.settle()

        v.cmd("net", 30)
        start(v)
        choose(v, "OctoOS", "Web")
        old = v.cmd("cat /web/start.html")
        go(v, v.url[7:] + "/a")
        answer_with("First")
        comes(v, "First")
        v.press("ctrl-s", "ret")
        v.settle()
        assert v.cmd("cat /web/start.html") != old
        press(v, RELOAD)
        v.press("ctrl-s")
        comes_during("Once more", "Take It Off")
        assert see(v, "First")          # it has to wait
        answer(v, "Take It Off")
        comes(v, "Once more")
        assert v.cmd("cat /web/start.html") == old

        choose(v, "Go", "History")
        assert links(v, "First", "Once more") == ["First"]
        go(v, v.url[7:] + "/b")
        v.click(*place(v, "Clear History"))
        comes_during("Second", "Cancel")
        answer(v, "Clear")
        comes(v, "Second")
        assert has_address(v, v.url + "/b")
        assert "history" not in v.cmd("ls /web")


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
        # Without a folder for it there is none.
        v.mtools("mdeltree", "::/web", "::/FILLER.BIN")
        v.start()
        v.cmd("net", 30)
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, v.url[7:] + "/2")
        comes(v, "Second")
        assert "web" not in v.cmd("ls /").split()


# ---- finding a word ---------------------------------------------------------

def find(v, word):
    v.press("ctrl-f")
    type_text(v, word + "\n")
    v.move_to(*AWAY)
    v.settle(timeout=60)


def black(v):
    """Where something is inverted in the page of the first window: one
    rectangle for each line, with its left, upper, right and lower edge."""
    rows_, found, y = v.picture()[Y:Y + HEIGHT], [], 0
    while y < HEIGHT:
        line = re.search("#{6,}", rows_[y][X:X + WIDTH])
        end = y + 1
        while line and end < HEIGHT and \
                rows_[end][X + line.start():X + line.end()].count("#") > 3:
            end += 1
        if line and end - y > 9:
            found.append((X + line.start(), Y + y, X + line.end(), Y + end))
        y = end
    return found


def selected(v, *texts, font=SMALL):
    """Is just that selected? One text for each line."""
    v.settle()
    there, picture = black(v), inverted(v.picture())
    return len(there) == len(texts) and all(
        reads(picture, left, top, right - left, bottom - top, text, font)
        for (left, top, right, bottom), text in zip(there, texts))


WORDS = """<title>Words</title><h1>A page</h1>
<p>Some <b>bold wo</b>rds, and a <a href=x.html>li</a>nk. The blue<br>whale
&nbsp; swims. CAFÉ, cafe, café.
<table><tr><td>left<td>right<tr><td>below<td>it</table>
<ul><li>Milk<li>Bread</ul><pre>if  a
then  b</pre>
<form>Name: <input name=n value=secret> <button>Press</button>
<select><option>List</select> done. <img src=none.gif alt="A red fish"> <img
src=none.gif>aaaab
<p>Four<img src=dot.bmp alt=and>teen, Six<img src=none.gif alt=teen>th
<p>It&rsquo;s &ldquo;new&rdquo;"""


def test_what_can_be_found(image):
    """The words of a page, as they are read, whatever is between them."""
    accents = "CAFÉ", "café", "CAFÉ"
    words = (("BOLD Words", "bold words"), ("a link", "a link"),
             ("blue   whale swims", "blue\nwhale   swims"),
             ("left right below", "left\tright\nbelow"),
             ("if a then b", "if  a\nthen  b"), (" milk ", "Milk"),
             ("cafe", "cafe"), ("aaab", "aaab"),
             ("name: done", "Name:    done"),
             ("fish aaaab", "A red fish aaaab"),
             ("six teen th", "Six teen th"), ('it\'s "NEW"', "It’s “new”"),
             ("swims", "swims"))

    def setup(v):
        dot = make_bmp(8, 8, 1, lambda x, y: 0, [0, 0xFFFFFF])
        pages({"words.html": WORDS, "dot.bmp": dot})(v)
        v.put("/cafe.txt", "caFÉ".encode())
        v.put("/soft.txt", "\u00ad".encode())

    with VM(image, args=OFFLINE, setup=setup) as v:
        def note_down():
            """What is selected goes to the end of a text in Notes."""
            v.press("ctrl-c", "ctrl-e", "ctrl-v", "ret", "ctrl-e")

        start(v)
        choose(v, "OctoOS", "Notes")
        choose(v, "OctoOS", "Web")
        v.press("tab")
        type_text(v, "/cafe.txt\n")
        v.settle()
        v.press("ctrl-a", "ctrl-c", "tab")
        type_text(v, "/web/words.html\n")
        v.settle()
        open_menu(v, "Edit")
        assert see(v, "Find…") and not see(v, "Find Next")     # no word yet
        v.press("esc")
        # An accent counts, but not whether its letter is a capital one.
        v.press("ctrl-f", "ctrl-v", "ret")
        note_down()
        for _ in accents[1:]:
            v.press("ctrl-k")
            note_down()
        v.press("tab")                  # into the field
        for word, _ in words:
            v.press("ctrl-f")
            type_text(v, word + "\n")
            note_down()
        # What is there to use has no words, and the title isn't in the page.
        # Nor is the text for a picture that can be seen.
        for word in ("secret", "press", "list", "swims cafe", "wordss",
                     "words a page", "fourteen", "four and", "sixteen",
                     "page some bold words, and a link. the blue ab"):
            find(v, word)
            assert see(v, "isn't here.") or len(word) > 30, word
            v.press("ret")
        note_down()                     # the last one is still selected
        # A hyphen that nobody sees isn't in any page, and no picture either.
        v.press("tab", "tab", "tab")    # past the field and the list
        type_text(v, "/soft.txt\n")
        v.settle()
        v.press("ctrl-g", "ctrl-a", "ctrl-c", "ctrl-w", "backspace")
        v.settle()
        v.press("ctrl-f", "ctrl-v", "ret")
        v.settle()
        assert see(v, "isn't here.")
        v.press("ret")
        v.press("ctrl-e", "ctrl-s")
        v.settle()
        type_text(v, "/found\n")
        v.settle()
        assert v.cmd("cat /found.txt") == utf8(
            "".join(text + "\n" for text in accents) +
            "".join(text + "\n" for _, text in words) + "swims\n")


def test_the_way_through_the_page(image):
    """From what is selected, or from the top of the window, around the end to
    the beginning. What can't be seen comes into the middle."""
    def text(a, b):
        return "".join(f"<p>Line {i}." for i in range(a, b))
    with VM(image, args=OFFLINE, setup=pages({
            "long.html": "<title>Long</title><p>One fish" + text(1, 5) +
                         "<p>Far from the edge of the window there is a whale" +
                         text(6, 30) +
                         "<p>Two fish" + text(31, 60) + "<p>Three fish, and "
                         "four fish" + text(61, 90) + "<p>A cat"})) as v:
        def middle(*texts):
            return selected(v, *texts) and abs(
                sum(black(v)[0][1::2]) / 2 - Y - HEIGHT / 2) < 20

        start(v)
        choose(v, "OctoOS", "Web")
        go(v, "/web/long.html")
        find(v, "dog")
        usual = see(v, "“dog” isn't here.")
        assert usual
        v.press("ret")
        find(v, " ")                    # that is no word
        assert not see(v, "isn't here.")
        find(v, "fish")                 # nothing moves for this one
        assert selected(v, "fish") and shows(v, "One", "Line 1.")
        v.press("ctrl-k")
        assert middle("fish") and shows(v, "Two", "Line 31.")
        v.press("ctrl-k")
        assert middle("fish") and shows(v, "Line 61.")
        three = black(v)[0]
        v.press("ctrl-k")
        assert selected(v, "fish")
        four = black(v)[0]
        assert three[1::2] == four[1::2] and three[2] < four[0]
        v.press("ctrl-k")
        assert selected(v, "fish") and shows(v, "One", "Line 1.")
        # A word that is somewhere, and what somebody has selected.
        v.press("end")
        v.settle()
        v.click(*place(v, "Line 80.", SMALL), 2)
        v.press("ctrl-k")
        assert selected(v, "fish") and shows(v, "One")
        v.press("ctrl-k")
        assert middle("fish") and shows(v, "Two")
        v.click(X + 300, Y + 100)
        v.move_to(*AWAY)
        v.press("end")
        v.settle()
        find(v, "line 8")
        assert selected(v, "Line 8") and shows(v, "0.", "Line 81.")
        last = see(v, "Line 85.", SMALL)
        v.press("ctrl-k", "ctrl-k")     # what can be seen stays where it is
        assert selected(v, "Line 8") and shows(v, "2.", "Line 81.")
        assert see(v, "Line 85.", SMALL) == last
        # The first line is just above the window.
        v.click(X + 300, Y + 100)
        v.press("home", "down")
        find(v, "fish")
        assert middle("fish") and shows(v, "Two")
        # It is the only one. The question doesn't hide it, and it comes back
        # into the window.
        find(v, "A CAT")
        assert selected(v, "A cat")
        v.press("home", "ctrl-k")
        v.settle()
        assert see(v, "“A CAT” is only here.")
        assert SMALL.find(inverted(v.picture()), "A cat")
        v.press("ret")
        # The next question has its usual place again.
        find(v, "dog")
        assert see(v, "“dog” isn't here.") == usual
        v.press("ret")
        find(v, "whale")
        assert selected(v, "whale")
        v.press("ctrl-k")
        v.settle()
        assert see(v, "“whale” is only here.")
        assert SMALL.find(inverted(v.picture()), "whale")
        # Nothing can be found where there is no text.
        v.press("ret", "ctrl-w")
        v.settle()
        open_menu(v, "Edit")
        assert not see(v, "Find…")


def test_finding_in_a_page_that_goes_on_coming(image):
    """Its lines may not be there yet, and they move when pictures come, but
    what was found doesn't."""
    slow = Slow()
    picture = page(make_bmp(40, 150, 1, lambda x, y: (x + y) % 2,
                            [0, 0xFFFFFF]),
                   "Content-Type: image/bmp")
    far = "<p>Some words and <b>some more</b> of them.\n" * 20000
    there = {"/far": site("Far away", far + "<p>Needle in the hay"),
             "/boats": site("Boats", "<img src=/1.bmp><br>" * 3 +
                            "<p>An anchor<p>" + "<br>x" * 99),
             "/1.bmp": slow}
    with web(image, there, OFFLINE[:2]) as v:
        v.cmd("net", 30)
        start(v)
        choose(v, "OctoOS", "Web")
        v.click(*ADDRESS)
        type_text(v, v.url[7:] + "/far\n")
        v.move_to(*AWAY)
        v.wait_for(lambda: SYSTEM.find(v.picture(), "Far away"), 60)
        v.press("ctrl-f")
        type_text(v, "needle IN\n")
        v.wait_for(lambda: SMALL.find(inverted(v.picture()), "Needle in"), 60)
        v.settle(timeout=60)
        assert selected(v, "Needle in")
        find(v, "needle")
        assert selected(v, "Needle") and shows(v, "in the hay")

        go(v, v.url[7:] + "/boats")
        comes(v, "Boats")
        find(v, "ANCHOR")
        assert selected(v, "anchor")
        where = black(v)
        bar = [row[X + WIDTH:X + WIDTH + 16] for row in v.picture()]
        call = slow.call()
        call.send(picture)
        call.hang_up()
        # The bar shows that there is more above it now.
        v.wait_for(lambda: bar != [row[X + WIDTH:X + WIDTH + 16]
                                   for row in v.picture()])
        v.settle()
        assert selected(v, "anchor") and black(v) == where
        find(v, "an")
        assert selected(v, "An")


def test_two_windows(image):
    """Each has its own place, and they share the word."""
    with VM(image, args=OFFLINE, setup=pages({
            "a.html": "<title>First</title><p>A red fish, and a blue fish",
            "b.html": "<title>Second</title><p>No fish"})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, "/web/a.html")
        find(v, "fish")
        v.press("ctrl-n")
        v.settle()
        v.press("tab")
        type_text(v, "/web/b.html\n")
        v.settle()
        v.press("ctrl-k")
        v.settle()
        assert SMALL.find(inverted(v.picture()), "fish")
        v.press("ctrl-k")
        v.settle()
        assert see(v, "“fish” is only here.")
        v.press("ret", "ctrl-e")
        v.settle()
        assert selected(v, "fish") and shows(v, ", and a blue fish")
        v.press("ctrl-k")
        assert selected(v, "fish") and shows(v, "A red fish, and a blue")
