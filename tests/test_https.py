"""https, where somebody uses it: http.c with several of them at once, fetch,
and Web. (test_tls.py has the encryption and the certificates.)"""

import random
import re
import socket
import threading

from certificates import Site, context, pem, roots, secure
from desktop import AWAY, SMALL, choose, place, see, start, type_text
from netpeer import Bridge, Stream
from octo import PROMPT
from test_desktop import RTC
from test_files import click as click_icon
from test_fetch import FAILED, TEXT, chunks, page
from test_http import came, results
from test_make import ROOT
from test_net import nothing_leaked, used
from test_storage import fill
from test_web import (BACK, HTML, LINK, RELOAD, address, comes, follow, go,
                      has_address, press, shows)

GOOD = "https://good.test"
NOBODY = "nobody whom OctoOS knows vouches for its certificate"


def moved(to, status="301 Moved"):
    return page(b"elsewhere", f"Location: {to}", status=status)


def plain(pages):
    """The same for port 80, without encryption."""
    def answer(request):
        path, host = re.match(rb"GET (\S+) .*\r\nHost: (\S+)",
                              request).groups()
        return pages.get((host + path).decode(), Site.NOTHING)
    return Stream.server(answer)


# ---- fetch -----------------------------------------------------------------


def test_fetch(image):
    big = random.Random(3).randbytes(1 << 20)
    safe = {
        "good.test/": page(TEXT),
        "good.test/big": page(big),
        "good.test/pieces": chunks(big[:70000], big[70000:]),
        "good.test/down": moved("http://good.test/old"),
        "good.test/there": moved("//a.many.test/x/../y?z"),
        "good.test/far": moved(GOOD + ":8443/" + "x" * 2000),
        "a.many.test/y?z": moved("last"),
        "a.many.test/last": page(b"at last\n"),
    }
    site = Site(safe, context())
    other = Site(page(TEXT), context(versions=("TLSv1_2",) * 2,
                                     ciphers="ECDHE+AES128+AESGCM"))
    others = {444: Site(context=context("ended")),
              445: Site(context=context("lost")),
              446: Site(context=context(versions=("TLSv1", "TLSv1_1")))}
    with secure(image, {443: site, 8443: other, **others},
                ["a.many.test", "bad.test"],
                setup=lambda v: fill(v, 6_000_000)) as v:
        v.peer.servers[80] = plain({
            "good.test/": moved(GOOD + "/"),
            "good.test/old": page(b"without\n"),
            "good.test/loop": moved("http://good.test/loop")})
        v.cmd("net", 30)
        before = used(v)
        assert v.cmd(f"fetch {GOOD}", 30) == TEXT.decode()
        [head] = site.asked
        assert head == ("GET / HTTP/1.1\r\nHost: good.test\r\nUser-Agent: "
                        "OctoOS\r\nAccept: */*\r\nAccept-Encoding: identity"
                        "\r\nConnection: close\r\n\r\n")
        assert site.said[0][2] == "http/1.1"
        assert v.cmd("fetch https://good.test:8443/", 30) == TEXT.decode()
        assert "\r\nHost: good.test:8443\r\n" in other.asked[0]
        # That is too much for one record.
        assert v.cmd(f"fetch {GOOD}/far", 30) == TEXT.decode()
        assert other.asked[1].startswith("GET /" + "x" * 2000 + " HTTP/1.1") \
            and other.asked[1].endswith("\r\nConnection: close\r\n\r\n")
        # From one to the other, and to another host with the same.
        assert v.cmd("fetch good.test", 30) == TEXT.decode()
        assert v.cmd(f"fetch {GOOD}/down", 30) == "without\n"
        assert v.cmd(f"fetch {GOOD}/there", 30) == "at last\n"
        for path in "big", "pieces":
            assert v.cmd(f"fetch {GOOD}/{path} {path}", 60).endswith(
                "1048576 bytes saved\n")

        # One line that says who, and why.
        v.cmd("write keep.txt old")
        for url, why in (
                (GOOD + ":444/", "good.test: its certificate ended on "
                 "2026-12-01 (today is 2026-12-29 by this computer's clock)"),
                (GOOD + ":445/", "good.test: " + NOBODY),
                (GOOD + ":446/", "good.test: it only has old encryption that "
                 "isn't safe"),
                ("https://bad.test/", "bad.test: its certificate is for "
                 "good.test and others"),
                (GOOD + "/none", "good.test: 404 No")):
            assert v.cmd(f"fetch {url} keep.txt", 30) == \
                f"fetch: {why}\n{FAILED}", url
        assert not any(other.asked for other in others.values())
        assert v.cmd("cat keep.txt") == "old\n"
        nothing_leaked(v, before)
        v.poweroff()
        for name in "/BIG", "/PIECES":
            assert v.disk_file(name) == big, name


def test_the_first_time_of_all(image):
    """With the roots that OctoOS brings, on a computer that has just been
    started and is small. The desktop needs more than twice as much."""
    real = (ROOT / "certificates/roots.pem").read_bytes()
    site = Site(page(TEXT), context("rsa"))
    with secure(image, {443: site}, trusted=real + pem("root"),
                args=("-m", "4M")) as v:
        assert v.cmd(f"fetch {GOOD}/", 60) == TEXT.decode()


# ---- several at once ---------------------------------------------------------


def test_many_at_once(image):
    """Nine, of all kinds, in one loop that reads them bit by bit."""
    big = bytes(range(256)) * 1000

    def crumbs(s):
        for c in page(TEXT):
            s.sendall(bytes([c]))
        s.unwrap()

    names = "good", "ec", "rsa"
    sites = {443 + i: Site(answer, context(names[i % 3], versions=(
        "TLSv1_2", ("TLSv1_2", "TLSv1_3")[i % 2]))) for i, answer in enumerate(
            [page(TEXT), page(big, length=False), crumbs, chunks(big),
             page(b""), moved(GOOD + ":443/"), moved("http://good.test/")])}
    sites[450] = Site(context=context("alone"))
    with secure(image, sites) as v:
        v.peer.servers[80] = plain({"good.test/": page(TEXT)})
        v.cmd("net", 30)
        before = used(v)
        ports = [*(f"{GOOD}:{port}/" for port in sites), "http://good.test/"]
        for size in 4096, 700:
            said = results(v.cmd(f"test/http.elf -n {size} " + " ".join(
                ["http://good.test/", *ports]), 60))
            fine = f"200 OK, length 14, {came(TEXT)}, end"
            assert said == {
                1: f"{GOOD}/, {fine}",
                2: f"{GOOD}:444/, 200 OK, length 0, {came(big)}, end",
                3: f"{GOOD}:445/, {fine}",
                4: f"{GOOD}:446/, 200 OK, length 0, {came(big)}, end",
                5: f"{GOOD}:447/, 200 OK, length 0, 0 bytes, sum 0, end",
                6: f"{GOOD}/, {fine}", 7: f"http://good.test/, {fine}",
                8: f"good.test: {NOBODY} (unproven)",
                9: f"http://good.test/, {fine}"}, said
        nothing_leaked(v, before)


def test_answers_that_are_cut(image):
    """What was read is right, but it isn't called complete unless something
    says how much there should be."""
    head = page(b"", length=False)

    def cut(*pieces, bye=False):
        """Each in a record of its own. Then the server says that it is the end,
        or the line is only cut."""
        def answer(s):
            for data in pieces:
                s.sendall(data)
            if bye:
                s.unwrap()
            s.shutdown(socket.SHUT_WR)
        return answer

    early = "good.test: the connection ended too early"
    data = came(TEXT)
    ways = [
        (cut(head, TEXT, bye=True), f"200 OK, length 0, {data}, end"),
        (cut(head, TEXT), f"200 OK, length 0, {data}, {early}"),
        (cut(page(TEXT)), f"200 OK, length 14, {data}, end"),
        (cut(page(TEXT)[:-1], bye=True),
         f"200 OK, length 14, {came(TEXT[:-1])}, {early}"),
        (cut(chunks(TEXT)), f"200 OK, length 0, {data}, end"),
        (cut(chunks(TEXT, end=b""), bye=True),
         f"200 OK, length 0, {data}, {early}"),
        (cut(head[:-2]), "good.test: it hung up in the middle of its answer"),
        (cut(bye=True), "good.test: it hung up without an answer"),
        (cut(), "good.test: it hung up without an answer"),
    ]
    for version in "TLSv1_2", "TLSv1_3":
        sites = {443 + i: Site(what, context(versions=(version,) * 2))
                 for i, (what, _) in enumerate(ways)}
        with secure(image, sites) as v:
            said = results(v.cmd("test/http.elf " + " ".join(
                f"{GOOD}:{port}/" for port in [443, *sites]), 60))
            for i, (_, want) in enumerate(ways, 1):
                got = re.sub(r"^https://good.test(:\d+)?/, ", "", said[i])
                assert got == want, (version, i, got)


def test_servers_that_keep_us_waiting(image):
    """At any point of it. None can take for ever, also not one that always has
    a little more to say."""
    over = threading.Event()

    def after(n):
        """Silent when the guest has said something for the nth time."""
        def answer(s):
            for _ in range(n):
                s.recv(4096)
            over.wait(120)
        return answer

    def drip(s):
        """A greeting that never ends."""
        s.recv(4096)
        s.sendall(b"\x16\3\3\x10\0\2\0\x0f\xf0\3\3")
        while not over.wait(2):
            s.sendall(b"x")

    def asked(s):
        s.sendall(page(TEXT)[:-4])
        over.wait(120)

    sites = {443: Site(after(0)), 444: Site(after(1)), 445: Site(drip),
             446: Site(lambda s: over.wait(120), context()),
             447: Site(asked, context())}
    with secure(image, sites) as v:
        said = results(v.cmd("test/http.elf " + " ".join(
            f"{GOOD}:{port}/" for port in [443, *sites]), 150))
        silent = "good.test: it has stopped answering"
        assert said == {
            1: silent, 2: silent, 3: "good.test: it takes too long to answer",
            4: silent,
            5: f"{GOOD}:447/, 200 OK, length 14, {came(TEXT[:-4])}, {silent}"
        }, said
    over.set()


def test_without_enough_memory(image):
    """However little there is: it works, or it says why not. And never does it
    ask without encryption."""
    site = Site(page(TEXT), context())
    with secure(image, {443: site}) as v:
        seen = set()
        for room in (*range(12, 36, 8), *range(36, 60, 3), 100):
            said = v.cmd(f"test/http.elf -m {room} {GOOD}/ a", 60)
            if said.startswith("0 open"):   # not even for the request
                continue
            why = results(said)[1].split(", ", 2)[-1]
            assert why in (
                f"length 14, {came(TEXT)}, end",
                "there isn't enough memory for the encryption",
                "good.test: there isn't enough memory",
                "good.test: there isn't enough memory to check its "
                "certificate"), (room, said)
            seen.add(why)
        assert why.endswith("end") and len(seen) > 2, seen


def test_closing_in_every_phase(image):
    """The key 1 closes the first one, wherever it is."""
    go_on = threading.Event()

    def later(s):
        s.sendall(page(TEXT)[:-4])
        go_on.wait(60)
        s.sendall(page(TEXT)[-4:])
        s.unwrap()

    with secure(image, {443: Site(later, context()),
                        444: Site(later, context("rsa"))}) as v:
        v.cmd("net", 30)
        before = used(v)
        r = random.Random(4)
        for _ in range(8):
            go_on.clear()
            v.mark = len(v.out)
            v.send(f"test/http.elf {GOOD}:444/ {GOOD}:444/ {GOOD}/\r")
            v.expect("2 open", 30)
            v.run_for(r.random() / 8)
            v.send("1")
            v.expect("1: closed", 30)
            go_on.set()
            v.expect(f"200 OK, length 14, {came(TEXT)}, end", 30)
            v.expect("left over: 0 files, 0 bytes")
            v.expect(PROMPT)
        nothing_leaked(v, before)


# ---- Web -------------------------------------------------------------------


def lock():
    source = (ROOT / "user/desktop/art.c").read_text()
    return re.findall(r'"(.*)"', source.split("lock_sign[] = {")[1]
                      .split("}")[0])


def has_lock(v):
    """The lock, on the line of the letters behind it."""
    rows = address(v)
    drawing = [row.replace(" ", ".") for row in lock()]
    y = next(y for y, row in enumerate(rows) if y and "#" in row[2:-2])
    return [row[5:12] for row in rows[y:y + 7]] == drawing and \
        "#" not in "".join(row[2:14] for row in rows[y + 7:-2])


FRONT = page(b"""<title>Boats</title><h1>Boats</h1>
<p><a href=/old>Down</a> <a href=http://good.test/up>Up</a>
<a href="//a.many.test/sails#red">Sails</a> <a href=/boats.zip>All</a>
<form action=find><input name=q size=9> <button>Find</button></form>""", HTML)


def test_a_site(image):
    safe = {
        "good.test/": FRONT,
        "good.test/old": moved("http://good.test/old"),
        "good.test/new": page(b"<title>New</title><p>Only here.", HTML),
        "a.many.test/sails": page(
            b"<title>Sails</title><base href='http://good.test/x/'><p>White."
            b"<p><a href=y>There</a><h2 id=red>Red</h2>", HTML),
        "good.test/find?q=a+pier": page(b"<title>Found</title>One.", HTML),
        "good.test/dir/words.txt": page(b"words", "Content-Type: text/plain"),
        "good.test/none": page(b"<title>Lost</title>Not here", HTML,
                               status="404 No"),
    }
    site = Site(safe, context())
    with secure(image, {443: site}, ["a.many.test"], args=RTC) as v:
        v.peer.servers[80] = plain({
            "good.test/": moved(GOOD + "/"),
            "good.test/up": moved(GOOD + "/new"),
            "good.test/old": page(b"<title>Old</title><p>Without.", HTML)})
        start(v)
        choose(v, "OctoOS", "Web")
        assert not has_lock(v)
        # Whoever types no http gets https if the site wants it.
        go(v, "good.test")
        comes(v, "Boats")
        assert has_address(v, GOOD + "/") and has_lock(v)
        # It is that of the page: not of a link, or of what is typed.
        v.move_to(*place(v, "Up", LINK))
        assert has_address(v, "http://good.test/up") and not has_lock(v)
        v.move_to(*place(v, "Down", LINK))
        assert has_address(v, GOOD + "/old") and not has_lock(v)
        v.move_to(*AWAY)
        assert has_lock(v)
        v.press("tab", "tab")
        v.settle()
        assert not has_lock(v)
        v.press("tab")
        v.settle()
        assert has_lock(v)

        follow(v, "Down")
        comes(v, "Old")
        assert has_address(v, "http://good.test/old") and not has_lock(v)
        press(v, BACK)
        comes(v, "Boats")
        assert has_lock(v)
        follow(v, "Up")
        comes(v, "New")
        assert has_address(v, GOOD + "/new") and has_lock(v)
        press(v, BACK)
        comes(v, "Boats")
        v.press("tab")
        type_text(v, "a pier\n")
        comes(v, "Found")
        assert has_address(v, GOOD + "/find?q=a+pier") and has_lock(v)
        press(v, BACK)
        comes(v, "Boats")
        follow(v, "Sails")
        comes(v, "Sails")
        assert has_address(v, "https://a.many.test/sails#red") and has_lock(v)
        v.move_to(*place(v, "There", LINK))
        assert has_address(v, "http://good.test/x/y")

        go(v, GOOD + "/dir/words.txt")
        comes(v, "words.txt")
        assert has_lock(v)
        go(v, GOOD + "/none")
        comes(v, "Lost")
        assert has_lock(v)
        # A page of ours about something isn't one that came from there.
        go(v, GOOD + "/nothing")
        comes(v, "There is no such page")
        assert shows(v, "The server says: 404 No") and not has_lock(v)
        # Its link in the start page.
        go(v, GOOD + "/new")
        comes(v, "New")
        v.press("ctrl-s")
        v.settle()
        v.press("ret")
        assert f'<a href="{GOOD}/new">New</a>' in v.cmd("cat /web/start.html")


def test_who_it_is(image):
    """What Web says about those who can't prove it, or have other encryption,
    or only one of http and https."""
    proof = "This site can't prove who it is"
    between = "Somebody could be in between, and read or change what is sent."
    sites = {443: Site(FRONT, context()),
             444: Site(FRONT, context("ended")),
             445: Site(FRONT, context("alone")),
             446: Site(FRONT, context(versions=("TLSv1", "TLSv1_1"))),
             8443: Site(FRONT, context())}
    names = ["bad.test", "weak.test", "only.many.test", "quiet.many.test"]
    with secure(image, sites, names, args=RTC) as v:
        v.peer.names["weak.test"] = "10.9.0.7"
        v.peer.names["quiet.many.test"] = "10.9.0.8"
        good, tcp = v.peer.servers[443], v.peer.handle_tcp

        def by_address(*args):
            return Bridge.to(sites[446].port)(*args) \
                if args[-1] == "10.9.0.7" else good(*args)

        def not_all(dst, data):
            """Nobody answers there."""
            if dst != "10.9.0.8":
                tcp(dst, data)
        v.peer.servers[443] = by_address
        v.peer.servers[80] = v.peer.servers[81] = Bridge.to(1)  # not there
        v.peer.handle_tcp = not_all
        start(v)
        choose(v, "OctoOS", "Web")

        # Without the list nobody can be believed, but that isn't his fault.
        v.cmd("mv /bin/roots.pem /roots.pem")
        go(v, GOOD)
        comes(v, "This page can't be loaded")
        assert shows(v, "good.test: OctoOS can't check its certificate without "
                     "the file /bin/roots.pem.")
        assert not has_lock(v) and not see(v, "Perhaps", SMALL)
        v.cmd("mv /roots.pem /bin/roots.pem")
        press(v, RELOAD)
        comes(v, "Boats")

        for where, why in (
                (GOOD + ":444/", "good.test: its certificate ended on "
                 "2026-12-01 (today is 2026-12-29 by this"),
                (GOOD + ":445/", f"good.test: {NOBODY}."),
                ("https://bad.test/", "bad.test: its certificate is for "
                 "good.test and others.")):
            go(v, "/web/start.html")
            go(v, where)
            comes(v, proof)
            assert shows(v, why)
            assert SMALL.find(v.picture(), between)
            assert has_address(v, where) and not has_lock(v)
            assert not see(v, "Perhaps", SMALL)
        assert not sites[444].asked and not sites[445].asked

        # Not for this port, but where another one makes sense.
        go(v, GOOD + ":446/a")
        comes(v, "This page can't be loaded")
        assert shows(v, "good.test: it only has old encryption that isn't "
                     "safe.")
        assert not see(v, "Perhaps", SMALL)
        go(v, "/web/start.html")
        go(v, "https://weak.test/a?b#c")
        comes(v, "This page can't be loaded")
        assert shows(v, "weak.test: it only has old encryption that isn't "
                     "safe.", "Perhaps it works without encryption:")
        follow(v, "http://weak.test/a?b#c")
        comes(v, "There is no web server")
        assert has_address(v, "http://weak.test/a?b#c")

        go(v, "only.many.test")
        comes(v, "There is no web server")
        assert shows(v, "Perhaps it has one with encryption:")
        follow(v, "https://only.many.test/")
        comes(v, "Boats")
        assert has_lock(v)
        go(v, "only.many.test:81")
        comes(v, "There is no web server")
        assert not see(v, "Perhaps", SMALL)
        # With https there would be more, but not the other way round.
        go(v, "quiet.many.test/x")
        v.press("ctrl-n")
        v.settle()
        v.press("tab")
        type_text(v, "https://quiet.many.test/y\n")
        comes(v, "“https://quiet.many.test/y” can't be loaded.", SMALL, 60)
        assert shows(v, "quiet.many.test: no answer.")
        assert not see(v, "Perhaps it answers with encryption:", SMALL)
        v.press("ctrl-w")
        comes(v, "“http://quiet.many.test/x” can't be loaded.", SMALL, 60)
        assert shows(v, "Perhaps it answers with encryption:")
        assert see(v, "https://quiet.many.test/x", LINK)

        # Whoever sends us from one to the other doesn't have it.
        v.peer.servers[80] = plain({
            "weak.test/": moved("https://weak.test/"),
            "good.test/": moved(GOOD + ":444/")})
        go(v, "weak.test")
        comes(v, "This page can't be loaded")
        assert has_address(v, "http://weak.test/")
        assert not see(v, "Perhaps", SMALL)
        go(v, "good.test")
        comes(v, proof)
        assert has_address(v, "http://good.test/")


def test_a_page_gives_way_to_encryption(image):
    """On a small computer there may not be enough memory for that and for the
    old page, however large that is."""
    sizes = range(300, 480, 20)
    large = {f"good.test/{n}": page(
        f"<title>Page {n}</title>".encode() + (b"<p>" + b"words " * 80) *
        (n * 1024 // 483), HTML) for n in sizes}
    site = Site({"good.test/": FRONT}, context())
    with secure(image, {443: site}, args=(*RTC, "-m", "4M")) as v:
        v.peer.servers[80] = plain(large)
        start(v)
        choose(v, "OctoOS", "Web")
        shown = 0
        for n in sizes:
            go(v, f"http://good.test/{n}")
            v.wait_for(lambda: see(v, f"Page {n}") or
                       see(v, "This page is too large"), 60)
            shown += see(v, f"Page {n}") is not None
            go(v, GOOD)
            comes(v, "Boats")
            assert has_lock(v)
        assert 0 < shown < len(sizes)


def test_nine_windows(image):
    """All of them talk to their server at the same time, and the rest of the
    desktop goes on."""
    end = threading.Event()

    def later(s):
        end.wait(120)
        s.sendall(page(b"<title>Later</title><p>There it is.", HTML))
        s.unwrap()

    site = Site(later, context())
    with secure(image, {443: site}, args=RTC) as v:
        v.cmd("net", 30)
        v.cmd("mkdir many")
        for i in range(9):
            v.cmd(f"write many/{i}.html <p>Page {i}. <a href={GOOD}/{i}>Go</a>")
        start(v)
        click_icon(v, "OctoOS", 2)
        click_icon(v, "many", 2)
        v.press("ctrl-a", "ctrl-o")
        v.settle(timeout=60)
        for i in reversed(range(9)):    # Ctrl-E leads to the one before it
            x, y = place(v, f"Page {i}.", SMALL)
            v.click(x + 25, y)
            v.move_to(*AWAY)
            v.press("ctrl-e")
        v.wait_for(lambda: len(site.asked) == 9, 60)
        choose(v, "OctoOS", "Notes")
        type_text(v, "text")
        v.press("ctrl-s")
        v.settle()
        type_text(v, "/note\n")
        v.settle()
        assert v.cmd("cat note.txt") == "text"
        v.press("ctrl-w", "ctrl-w", "ctrl-w")   # and two folders
        v.settle()
        end.set()
        for _ in range(9):
            comes(v, "Later")
            v.press("ctrl-w")
            v.settle()
        assert not see(v, "There it is.", SMALL)
        assert {head.split()[1] for head in site.asked} == \
            {f"/{i}" for i in range(9)}


def test_files_and_pages_that_break_off(image):
    data = random.Random(8).randbytes(300_000)
    go_on = threading.Event()

    def cut(s):
        s.sendall(page(b"<title>Half</title><p>Some of it.<p>x", HTML,
                       length=False))
        s.shutdown(socket.SHUT_WR)

    def slow(s):
        whole = page(data, "Content-Type: application/zip")
        s.sendall(whole[:200_000])
        go_on.wait(60)
        s.sendall(whole[200_000:])
        s.unwrap()

    def broken(s):
        s.sendall(page(data, "Content-Type: application/zip")[:200_000])
        s.shutdown(socket.SHUT_WR)

    site = Site({"good.test/half": cut, "good.test/boats.zip": slow,
                 "good.test/silent": lambda s: go_on.wait(60),
                 "good.test/broken.zip": broken}, context())
    with secure(image, {443: site}, args=RTC) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, GOOD + "/half")
        comes(v, "Half")
        assert has_lock(v) and shows(v, "Some of it.")
        assert SMALL.find(v.picture(), "The rest of this page hasn't come. "
                          "good.test: the connection ended too early.")
        # What comes has its address there already, but no lock yet.
        go(v, GOOD + "/silent")
        v.wait_for(lambda: len(site.asked) == 2, 30)
        assert has_address(v, GOOD + "/silent") and not has_lock(v)
        assert see(v, "Half")
        v.press("esc")
        assert has_address(v, GOOD + "/half") and has_lock(v)

        go(v, GOOD + "/boats.zip")
        comes(v, "This isn't a page")
        assert not has_lock(v)
        press(v, place(v, "Save"))
        comes(v, "of 293 KB", SMALL)
        assert see(v, "The file is being saved") and not has_lock(v)
        go_on.set()
        comes(v, "The file is saved")
        go(v, GOOD + "/broken.zip")
        comes(v, "This isn't a page")
        press(v, place(v, "Save"))
        comes(v, "The file isn't complete")
        assert shows(v, "good.test: the connection ended too early.")
        assert "broken" not in v.cmd("ls /Downloads")
        v.poweroff()
        assert v.disk_file("/Downloads/boats.zip") == data
