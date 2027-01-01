"""user/http.h, which asks web servers without waiting for them: test/http.elf
has several requests open in one loop. fetch, which is built on the same, has
its own tests."""

import contextlib
import re
import threading
import time

from netpeer import ACK, RST, SYN, Stream
from octo import VM, PROMPT, utf8
from test_fetch import TEXT, chunks, page, web
from test_net import machine, nothing_leaked, total, used

NOTHING = "left over: 0 files, 0 bytes\n"


def came(data):
    """What test/http.elf says about data."""
    return total(data)[:-2]


def results(text):
    """What it says about each request, by its number."""
    found = {int(n): said for n, said in re.findall(r"(?m)^(\d): (.*)\n", text)}
    assert text.endswith(NOTHING), text
    return found


def asks_for_a_name(frame):
    return frame[23] == 17 and frame[36:38] == b"\0\x35"


# ---- addresses -------------------------------------------------------------

NO_HTTP = "only addresses with http:// or https:// work"
BAD_HOST = "bad host name in the address"
NO_HOST = "no host name in the address"
BAD_PORT = "bad port in the address"
TOO_LONG = "the address is too long"
PAGE = "http://a.test:81/x/y.html?q=/1/../2"
SAFE = "https://a.test/x/y.html"

ADDRESSES = [
    # What somebody types.
    ("-", "example.com", "http://example.com/"),
    ("-", "Example.COM/Some/Page", "http://example.com/Some/Page"),
    ("-", "http://example.com", "http://example.com/"),
    ("-", "HTTP://example.com?q", "http://example.com/?q"),
    ("-", "  example.com/a  ", "http://example.com/a"),
    ("-", "localhost:8080", "http://localhost:8080/"),
    ("-", "a.test:80/", "http://a.test/"),
    ("-", "a.test:0081/", "http://a.test:81/"),
    ("-", "10.0.2.2/a b?c d#e f", "http://10.0.2.2/a%20b?c%20d"),
    ("-", utf8("a.test/é%41"), "http://a.test/%C3%A9%41"),
    ("-", 'a.test/"<b>"\x7f', "http://a.test/%22%3Cb%3E%22%7F"),
    ("-", "a.test/a/./b/../../../c/.", "http://a.test/c/"),
    ("-", "a.test/..", "http://a.test/"),
    ("-", "a.test/.../..a/a..", "http://a.test/.../..a/a.."),
    ("-", "a.test//b//../c?/../d", "http://a.test//b/c?/../d"),
    ("-", "", NO_HOST),
    ("-", "#there", NO_HOST),
    ("-", "http://", NO_HOST),
    ("-", "http:a.test", NO_HOST),
    ("-", "http://:80/", NO_HOST),
    ("-", "me@a.test", BAD_HOST),
    ("-", "a b.test", BAD_HOST),
    ("-", utf8("é.test"), BAD_HOST),
    ("-", "http://[::1]/", BAD_HOST),
    ("-", "a" * 255 + "/", "http://" + "a" * 255 + "/"),
    ("-", "a" * 256 + "/", BAD_HOST),
    ("-", "a.test:0", BAD_PORT),
    ("-", "a.test:65536", BAD_PORT),
    ("-", "a.test:65535", "http://a.test:65535/"),
    ("-", "a.test:" + "9" * 30, BAD_PORT),
    ("-", "http://a.test:/", BAD_PORT),
    ("-", "mailto:me@a.test", NO_HTTP),
    ("-", "javascript:alert(1)", NO_HTTP),
    ("-", "ftp://a.test/", NO_HTTP),
    ("-", "https://a.test/b", "https://a.test/b"),
    ("-", "HTTPS://A.test:443", "https://a.test/"),
    ("-", "https://a.test:80", "https://a.test:80/"),
    ("-", "http://a.test:443", "http://a.test:443/"),
    ("-", "https://a.test:8443?q", "https://a.test:8443/?q"),
    ("-", "a.test:443", "http://a.test:443/"),
    ("-", "https://a b/", BAD_HOST),
    ("-", "https:", NO_HOST),
    ("-", "https:a.test", NO_HOST),
    ("-", "https://a.test:0/", BAD_PORT),
    ("-", "httpsx://a.test/", NO_HTTP),
    # A link in a page.
    (PAGE, "", PAGE),
    (PAGE, "#part", PAGE),
    (PAGE, "z.html", "http://a.test:81/x/z.html"),
    (PAGE, "z.html?r#s", "http://a.test:81/x/z.html?r"),
    (PAGE, "?r", "http://a.test:81/x/y.html?r"),
    (PAGE, "/z", "http://a.test:81/z"),
    (PAGE, "../z", "http://a.test:81/z"),
    (PAGE, "../../../z/", "http://a.test:81/z/"),
    (PAGE, ".", "http://a.test:81/x/"),
    (PAGE, "..", "http://a.test:81/"),
    (PAGE, "./a:b", "http://a.test:81/x/a:b"),
    (PAGE, "//b.test/z", "http://b.test/z"),
    (PAGE, "//b.test", "http://b.test/"),
    (PAGE, "http://b.test:80/z", "http://b.test/z"),
    (PAGE, "\t z\t.html ", "http://a.test:81/x/z.html"),
    (PAGE, "https://b.test/z", "https://b.test/z"),
    (SAFE, "", SAFE),
    (SAFE, "../z", "https://a.test/z"),
    (SAFE, "/z?r", "https://a.test/z?r"),
    (SAFE, "?r", SAFE + "?r"),
    (SAFE, "//b.test/z", "https://b.test/z"),
    (SAFE, "//b.test:443", "https://b.test/"),
    (SAFE, "//b.test:80", "https://b.test:80/"),
    (SAFE, "http://b.test/z", "http://b.test/z"),
    ("HTTPS://a.test:8443", "z", "HTTPS://a.test:8443/z"),
    (PAGE, "mailto:me", NO_HTTP),
    (PAGE, "tel:555", NO_HTTP),
    (PAGE, "//", NO_HOST),
    (PAGE, "//b test/", BAD_HOST),
    # In the base, a # is no more than its end.
    (PAGE + "#a/b?c", "", PAGE),
    (PAGE + "#a/b?c", "?r", "http://a.test:81/x/y.html?r"),
    ("http://a.test/x/#a/b", "z", "http://a.test/x/z"),
    # Bases that aren't as they should be.
    ("http://a.test", "z", "http://a.test/z"),
    ("http://a.test", "", "http://a.test/"),
    ("/web/start.html", "z", NO_HTTP),
    ("/web/start.html", "//b.test", "http://b.test/"),
    ("https:/a.test/", "z", NO_HTTP),
    # The longest there is has 2047 characters.
    ("-", "a.test/" + "x" * 2033, "http://a.test/" + "x" * 2033),
    ("-", "a.test/" + "x" * 2034, TOO_LONG),
    ("-", "https://a.test/" + "x" * 2032, "https://a.test/" + "x" * 2032),
    ("-", "https://a.test/" + "x" * 2033, TOO_LONG),
    ("-", "a.test/" + "x" * 2030 + '"',
     "http://a.test/" + "x" * 2030 + "%22"),
    ("-", "a.test/" + "x" * 2031 + '"', TOO_LONG),
    ("-", "a.test/" + "../" * 4000, TOO_LONG),
    ("http://a.test/" + "x" * 1000 + "/", "y" * 1040, TOO_LONG),
    ("http://a.test/" + "x" * 2033, "", "http://a.test/" + "x" * 2033),
    ("http://a.test/" + "x" * 2034, "", TOO_LONG),
    ("http://" + "a" * 2040, "", TOO_LONG),
]


def test_addresses(image):
    lines = "".join(f"{base} {link}\n" for base, link, _ in ADDRESSES)
    with VM(image, setup=lambda v: v.put("/links", lines.encode("latin1"))) \
            as v:
        said = v.cmd("test/http.elf - < links", 30).replace("\r", "") \
            .split("\n")
        assert said.pop() == "" and len(said) == len(ADDRESSES)
        for (base, link, want), got in zip(ADDRESSES, said):
            assert got == want, (base, link, got)
        assert "net" not in v.cmd("ps")         # and nothing has been sent


# ---- requests --------------------------------------------------------------


def test_many_at_once(image):
    """The slow ones don't hold up the others, whatever these are."""
    go_on = threading.Event()
    asked = threading.Semaphore(0)
    big = bytes(range(256)) * 1000

    def slow(handler):
        """Half of the head, and the rest when all others are done."""
        handler.wfile.write(page(TEXT)[:20])
        asked.release()
        go_on.wait(60)
        for c in page(TEXT)[20:]:
            handler.wfile.write(bytes([c]))

    def slow_data(handler):
        handler.wfile.write(chunks(TEXT)[:-9])
        asked.release()
        go_on.wait(60)
        handler.wfile.write(chunks(TEXT)[-9:])

    pages = {
        "/page": page(TEXT, "Content-Type: text/html; charset=utf-8"),
        "/slow": slow,
        "/chunks": chunks(TEXT, b"!"),
        "/moved": page(b"x", "Location: sub/../page#there", status="302 F"),
        "/big": page(big, length=False),
        "/slow_data": slow_data,
        "/none": page(b"what the server says about it\n",
                      "content-type:\ttext/plain", status="404 \x1b[2J \xe9"),
    }
    with web(image, pages) as v:
        v.mark = len(v.out)
        v.send(f"test/http.elf {v.url}/ page slow chunks moved big slow_data "
               "none http://10.0.2.2:1/\r")
        v.expect("8 open", 30)
        said = "".join(v.expect(re.compile(rb"\d: [^\r]*\r\n"), 30)
                       for _ in range(6))
        for _ in range(2):
            assert asked.acquire(timeout=30)
        go_on.set()
        said = results(said + v.expect(PROMPT, 30).rsplit("octo:", 1)[0])
        fine = "200 OK, length 14, "
        assert said == {
            1: f"{v.url}/page, {fine}text/html; charset=utf-8, "
               f"{came(TEXT)}, end",
            2: f"{v.url}/slow, {fine}{came(TEXT)}, end",
            3: f"{v.url}/chunks, 200 OK, length 0, {came(TEXT + b'!')}, end",
            4: f"{v.url}/page, {fine}text/html; charset=utf-8, "
               f"{came(TEXT)}, end",
            5: f"{v.url}/big, 200 OK, length 0, {came(big)}, end",
            6: f"{v.url}/slow_data, 200 OK, length 0, {came(TEXT)}, end",
            7: f"{v.url}/none, 404 ?[2J ??, length 30, text/plain, "
               f"{came(pages['/none'][-30:])}, end",
            8: "10.0.2.2: connection refused",
        }, said
        # A few bytes at a time give the same.
        said = results(v.cmd(f"test/http.elf -n 3 {v.url}/ page chunks big "
                             "none", 60))
        assert [s.split(", ")[-2:] for _, s in sorted(said.items())] == \
            [[came(d).split(", ")[1], "end"] for d in
             (TEXT, TEXT + b"!", big, pages["/none"][-30:])]


def test_answers_that_are_odd(image):
    """What isn't an error, though it looks a bit like one, and what is."""
    head = b"HTTP/1.1 200 OK\r\n"
    broken = page(TEXT)[:-5]
    cases = [
        ("/empty", page(b"", status="204 Nothing", length=False) + b"junk",
         "204 Nothing, length 0, 0 bytes, sum 0, end"),
        ("/same", page(b"", "Transfer-Encoding: chunked",
                       status="304 Not Modified", length=False) + b"junk",
         "304 Not Modified, length 0, 0 bytes, sum 0, end"),
        ("/both", chunks(TEXT).replace(b"\r\n", b"\r\nContent-Length: 0\r\n",
                                       1),
         f"200 OK, length 0, {came(TEXT)}, end"),
        ("/packed", page(b"\x1f\x8b", "Content-Encoding: gzip"),
         f"200 OK, length 2, packed, {came(bytes([0x1f, 0x8b]))}, end"),
        ("/not_packed", page(TEXT, "content-encoding: Identity"),
         f"200 OK, length 14, {came(TEXT)}, end"),
        ("/type", page(TEXT, "Content-Type: \x07" + "t" * 200),
         f"200 OK, length 14, ?{'t' * 78}, {came(TEXT)}, end"),
        ("/short", broken, f"200 OK, length 14, {came(TEXT[:-5])}, "
         "10.0.2.2: the connection ended too early"),
        ("/huge", head + b"Content-Length: 4294967296\r\n\r\nabc",
         f"200 OK, length 4294967294, {came(b'abc')}, "
         "10.0.2.2: the connection ended too early"),
        ("/size", chunks(TEXT, end=b"100000000\r\n"),
         f"200 OK, length 0, {came(TEXT)}, 10.0.2.2: its answer makes no "
         "sense"),
    ]
    more = [
        ("/https", page(b"", "Location: https://10.0.2.2:1/", status="301 x"),
         "10.0.2.2: connection refused"),
        ("/bad", page(b"", "Location: http://a b/", status="301 x"),
         BAD_HOST),
        ("/loop", page(b"", "Location: loop", status="301 x"),
         "10.0.2.2: it only sends us from one place to the next"),
        ("/early", b"HTTP/1.1 103 Early\r\nLocation: https://x/\r\n\r\n" +
         page(TEXT), f"200 OK, length 14, {came(TEXT)}, end"),
        ("/for_ever", b"HTTP/1.1 100 Go on\r\n\r\n" * 4000,
         "10.0.2.2: its answer makes no sense"),
        ("/nobody", page(b"", "Location: http://10.0.2.2:1/", status="301 x"),
         "10.0.2.2: connection refused"),
        ("/choice", page(b"", "Location: https://x/", "Location: empty",
                         status="300 x"),
         "/empty, 204 Nothing, length 0, 0 bytes, sum 0, end"),
    ]
    pages = {path: answer for path, answer, _ in cases + more}
    with web(image, pages) as v:
        for some in cases[:5], cases[5:], more:
            said = results(v.cmd(f"test/http.elf {v.url}/ " + " ".join(
                path for path, _, _ in some), 60))
            for i, (path, _, want) in enumerate(some):
                got = said[i + 1].replace(v.url, "").removeprefix(path + ", ")
                assert got == want, (path, got)


# ---- closing ---------------------------------------------------------------


def test_closing_in_every_phase(image):
    """The key 1 closes the first one. The second isn't disturbed by that, and
    nothing is left behind."""
    names = {"quiet.test": lambda question: None}
    with machine(image, names=names, dhcp=False) as (p, v):
        go_on = threading.Event()

        def answer(request):
            go_on.wait(60)
            return page(TEXT)

        @contextlib.contextmanager
        def closing(address):
            """While both are open. The second one gets its answer later."""
            go_on.clear()
            v.mark = len(v.out)
            v.send(f"test/http.elf {address} {address} http://10.9.0.1:81/\r")
            v.expect("2 open", 30)
            yield
            v.send("1")
            v.expect("1: closed")
            p.dhcp = True
            go_on.set()
            v.expect(f"200 OK, length 14, {came(TEXT)}, end", 30)
            v.expect(NOTHING.strip())
            v.expect(PROMPT)

        p.servers[81] = Stream.server(answer)
        p.listen(80)

        # The network has no address yet.
        with closing("http://quiet.test/"):
            p.wait(lambda f: p.dhcp_type(f) == 1)
        assert not any(map(asks_for_a_name, p.frames))
        before = used(v)

        # The name server says nothing.
        with closing("http://quiet.test/"):
            p.wait(asks_for_a_name)
        nothing_leaked(v, before)

        # The server doesn't answer our call. If it does later, it is told.
        with closing("http://10.9.0.1/"):
            t = p.accept(80)
            call = t.expect(SYN)
        t.ack = call.seq + 1
        t.send(SYN | ACK)
        assert t.expect(RST).seq == (call.seq + 1) % 2 ** 32
        nothing_leaked(v, before)

        whole = page(b"0123456789", "Content-Type: text/plain")
        for i, sent in enumerate((b"", whole[:whole.index(b"Type")],
                                  whole[:-10], whole[:-5], chunks(TEXT)[:-9],
                                  chunks(TEXT)[:-7])):
            with closing("http://10.9.0.1/"):
                t = p.accept(80, skip=i + 1).handshake()
                assert t.expect(ACK).data.startswith(b"GET / HTTP/1.1\r\n")
                if sent:
                    t.send(ACK, sent)
                    t.expect(ACK, ack=t.seq)
            t.expect(RST | ACK)         # so it doesn't send the rest
            nothing_leaked(v, before)

        # A program that is stopped, with one of each kind.
        v.send("test/http.elf http://quiet.test/ http://10.9.0.1/ x y\r")
        v.expect("3 open")
        v.send("\x03")
        v.expect(PROMPT)
        nothing_leaked(v, before)


# ---- when nobody answers ---------------------------------------------------


def test_nobody_on_the_way(image):
    """Not even the first step works, or a later one. All that wait for the
    same are told, and later it works again."""
    with VM(image, args=["-nic", "none"]) as v:
        said = results(v.cmd("test/http.elf http://10.9.0.1/ a b"))
        assert set(said.values()) == {
            "there is no network card that OctoOS knows"} and len(said) == 2

    names = {"quiet.test": lambda question: None}
    with machine(image, names=names, dhcp=False) as (p, v):
        def ask(*links):
            return results(v.cmd("test/http.elf http://10.9.0.1/ " +
                                 " ".join(links), 90))

        v.monitor("set_link n0 off")
        why = "the network cable is not connected"
        assert ask("a", "b") == {1: why, 2: why} and p.frames == []
        v.monitor("set_link n0 on")
        why = "the network gives us no address (no answer to DHCP)"
        assert ask("a", "b") == {1: why, 2: why}
        p.dhcp = True
        p.servers[80] = Stream.server(lambda request: page(TEXT))
        p.listen(81)                    # and answers no call
        assert ask("http://quiet.test/", "http://none.test/", "/", ":81",
                   "http://10.9.0.1:81/", "http://10.9.0.255/") == {
            1: "quiet.test: no name server answers",
            2: "none.test: there is no such host",
            3: f"http://10.9.0.1/, 200 OK, length 14, {came(TEXT)}, end",
            4: f"http://10.9.0.1/:81, 200 OK, length 14, {came(TEXT)}, end",
            5: "10.9.0.1: no answer",
            6: "10.9.0.255: that address can't be reached"}


def test_nine_names_at_once(image):
    """Web may look for so many. Nobody gets an answer before all have asked."""
    names, asked = {}, set()

    def ask(question):
        asked.add(p.dns_name(question)[0])
        if len(asked) == 9:
            names.update(dict.fromkeys(names, p.IP))
            for frame in filter(asks_for_a_name, list(p.frames)):
                p.handle(frame)

    names.update((f"{i}.test", ask) for i in range(1, 10))
    with machine(image, names=names) as (p, v):
        p.servers[80] = Stream.server(lambda request: page(TEXT))
        urls = [f"http://{name}/" for name in names]
        said = results(v.cmd(f"test/http.elf {urls[0]} " + " ".join(urls), 60))
        assert said == {i: f"{url}, 200 OK, length 14, {came(TEXT)}, end"
                        for i, url in enumerate(urls, 1)}


def test_silent_servers(image):
    """None can take for ever, and with the head one that says something now
    and then can't either. But the data may take as long as they do."""
    def then_silent(start):
        def answer(handler):
            handler.wfile.write(start)
            handler.rfile.read()
        return answer

    def drip(start, count):
        def answer(handler):
            handler.wfile.write(start)
            for _ in range(count):
                handler.wfile.write(b"x")
                time.sleep(1)
        return answer

    head = b"HTTP/1.1 200 OK\r\n"
    pages = {
        "/": then_silent(b""),
        "/head": then_silent(head + b"X: y"),
        "/data": then_silent(page(TEXT)[:-5]),
        "/size": then_silent(chunks(TEXT, end=b"")),
        "/long_head": drip(head, 200),
        "/long_data": drip(head + b"Content-Length: 35\r\n\r\n", 35),
    }
    with web(image, pages) as v:
        said = v.cmd(f"test/http.elf {v.url} " + " ".join(pages), 200)
        assert said[:-len(NOTHING)].split("\n")[-2].startswith("5: ")
        silent = "10.0.2.2: it has stopped answering"
        assert results(said) == {
            1: silent, 2: silent,
            3: f"{v.url}/data, 200 OK, length 14, {came(TEXT[:-5])}, {silent}",
            4: f"{v.url}/size, 200 OK, length 0, {came(TEXT)}, {silent}",
            5: "10.0.2.2: it takes too long to answer",
            6: f"{v.url}/long_data, 200 OK, length 35, {came(b'x' * 35)}, "
               "end"}, said


def test_too_many_for_the_memory(image):
    """Each connection takes 64 KiB of the kernel's memory. Those that get
    none say so, and the others are fine."""
    with web(image, {"/": page(TEXT)}, ["-m", "6M"],
             setup=lambda v: v.files_to_hold()) as v:
        v.cmd("net", 30)
        v.hold_memory(300)
        before = v.cmd("heap")
        said = results(v.cmd(f"test/http.elf {v.url} / / / / / / / /", 60))
        fine = f"{v.url}/, 200 OK, length 14, {came(TEXT)}, end"
        none = "10.0.2.2: out of memory, or too many connections"
        assert set(said.values()) == {fine, none} and len(said) == 8, said
        assert results(v.cmd(f"test/http.elf {v.url} /", 60)) == {1: fine}
        v.wait_for(lambda: v.cmd("heap") == before)
