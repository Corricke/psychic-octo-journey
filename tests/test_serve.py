"""serve, asked by programs on this computer through a port that QEMU
forwards. The guest can't reach anything else."""

import html
import http.client
import random
import os
import re
import signal
import socket
import subprocess
import threading
import time
from concurrent.futures import ThreadPoolExecutor
from contextlib import contextmanager
from datetime import datetime, timedelta, timezone
from urllib.parse import quote

from netpeer import ACK, FIN, RST, SYN, Peer
from octo import QEMU, QEMU_ARGS, VM, PROMPT
from test_files import files
from test_make import Project
from test_names import patch_name
from test_net import HOG_ROOM, TAKE_ALL, echo_reply, files_for_hog
from test_storage import fill, free_bytes
from test_usb import XHCI, uptime

BIG = random.Random(8).randbytes(1 << 20)


@contextmanager
def server(image, setup=None, args=(), **options):
    with VM(image, setup=setup, args=[
            "-nic", "user,restrict=on,hostfwd=tcp:127.0.0.1:0-:80", *args],
            **options) as v:
        port, = re.findall(r"HOST_FORWARD\] +\d+ +127\.0\.0\.1 +(\d+)",
                           v.monitor("info usernet"))
        v.port = int(port)
        v.mark = len(v.out)
        v.send("serve\r")
        v.expect("the files are at http://localhost:8080/files/ now, until "
                 "you press Ctrl-C", 30)
        yield v


def get(v, path, method="GET", body=None, head={}):
    c = http.client.HTTPConnection("127.0.0.1", v.port, timeout=30)
    c.request(method, path, body, head)
    r = c.getresponse()
    return r.status, dict(r.getheaders()), r.read()


def put(v, path, data, **head):
    """Send a file there. What has become of it?"""
    c = http.client.HTTPConnection("127.0.0.1", v.port, timeout=60)
    c.request("PUT", path, data, head)
    r = c.getresponse()
    return r.status, r.read().decode()


def has_come(name):
    return 201, f"“{name}” is in the folder Downloads now.\n"


NO_ROOM = 507, "There isn't enough room for it on the disk.\n"


@contextmanager
def sending(v, path, size, data=b""):
    """Somebody who sends a file, and has sent only this of it. Ends with him
    gone, if he hasn't sent the rest before."""
    with socket.create_connection(("127.0.0.1", v.port), 60) as s:
        s.sendall(f"PUT {path} HTTP/1.1\r\nHost: localhost\r\n"
                  f"Content-Length: {size}\r\nExpect: 100-continue\r\n\r\n"
                  .encode())
        if data is not None:
            assert s.recv(100) == b"HTTP/1.1 100 Continue\r\n\r\n"
            s.sendall(data)
        yield s


def rest(s, data=b""):
    """He sends this as well, and gets an answer: a number and the text."""
    s.sendall(data)
    r = http.client.HTTPResponse(s)
    r.begin()
    return r.status, r.read().decode()


def stop(v):
    """Out of serve, and off."""
    v.send("\x03")
    v.expect(PROMPT)
    v.poweroff()
    assert v.fsck()[0], v.fsck()[1]


def downloads(v):
    return {path.removeprefix("/Downloads"): data
            for path, data in files(v, "/Downloads").items()
            if path != "/"}


def raw(v, data, timeout=30):
    """Send this, and return all that comes back."""
    with socket.create_connection(("127.0.0.1", v.port), timeout) as s:
        s.sendall(data)
        out = b""
        try:
            while part := s.recv(65536):
                out += part
        except ConnectionResetError:
            pass
        return out


def test_files_and_directories(image):
    def setup(v):
        v.mtools("mmd", "::docs", "::docs/deep", "::empty")
        v.put("/docs/big.bin", BIG)
        v.put("/docs/{b}& 100%.html", b"<p>hi\n")
        v.put("/docs/deep/x.txt", b"deep\n")
        v.put("/docs/nothing.txt", b"")
        v.mtools("mmd", "::Größe", f"::Größe/{long}", f"::Größe/{long}/Жуки")
        v.put(f"/Größe/{long}/Жуки/Жук 日本.txt", b"beetle\n")
        v.put(f"/Größe/{long}/Жуки/Жук €.txt", b"one, too\n")

    long = "ю" * 120
    with server(image, setup) as v:
        status, head, body = get(v, "/hello.txt")
        assert (status, body) == (200, b"Hello from the OctoOS filesystem!\n")
        assert head["Content-Type"].startswith("text/plain")
        assert head["Content-Length"] == "34"
        assert get(v, "/HELLO.TXT?x=y")[2] == body
        v.expect("10.0.2.2  GET /hello.txt HTTP/1.1  200 OK")

        status, head, body = get(v, "/")
        text = body.decode()
        assert status == 200 and head["Content-Type"].startswith("text/html")
        assert '<a href="/files/docs/">docs/</a>' in text
        assert '<a href="/files/hello.txt">hello.txt</a>' in text
        assert text.endswith("</table>\n") and "34\n" in text
        # Every link leads somewhere.
        for path in ("/docs", "/docs/", "//docs//"):
            links = re.findall('href="(/[^"]*)"',
                               get(v, path)[2].decode())
            assert len(links) == 5 and links[0] == "/files/", links
            for link in links:
                assert get(v, link)[0] == 200, link
        assert "/files/docs/%7Bb%7D%26%20100%25.html" in links
        assert "{b}&amp; 100%.html<" in get(v, "/docs")[2].decode()
        assert get(v, "/docs/{b}%26%20100%25.html")[2] == b"<p>hi\n"
        assert get(v, "/docs/deep/x.txt")[2] == b"deep\n"
        assert get(v, "/docs/nothing.txt")[2] == b""
        assert '"/files/docs/"' in get(v, "/docs/deep/")[2].decode()
        assert get(v, "/docs/big.bin")[2] == BIG

        # Letters outside ASCII, and a directory whose path has more than
        # 255 bytes.
        path = "/files/" + quote("Größe") + "/"
        assert f'"{path}">Größe/<' in get(v, "/")[2].decode()
        path += quote(long) + "/"
        assert f'"{path}">{long}/<' in \
            get(v, "/" + quote("Größe"))[2].decode()
        path += quote("Жуки") + "/"
        links = re.findall('href="(/[^"]*)">([^<]*)<',
                           get(v, path)[2].decode())
        assert (path + quote("Жук €.txt"), "Жук €.txt") in links
        assert sorted(get(v, link)[2] for link, name in links[1:]) == \
            [b"beetle\n", b"one, too\n"], links

        status, head, body = get(v, "/hello.txt", "HEAD")
        assert (status, body) == (200, b"") and head["Content-Length"] == "34"
        assert get(v, "/", "HEAD")[2] == b""

        # Several at the same time.
        with ThreadPoolExecutor(8) as pool:
            for r in pool.map(lambda i: get(v, "/docs/big.bin" if i % 3 == 0
                                            else "/lorem.txt"), range(12)):
                assert r[0] == 200 and int(r[1]["Content-Length"]) == \
                    len(r[2])
        v.send("\x03")
        v.expect("^C")
        v.expect(PROMPT)
        with socket.create_connection(("127.0.0.1", v.port), 30) as s:
            try:
                assert s.recv(10) == b""        # nobody is there now
            except ConnectionResetError:
                pass
        assert "OctoOS" in v.cmd("about")


def test_names_in_another_case(image):
    """As everywhere: it only matters if there are two such files, which
    Linux can make."""
    def setup(v):
        v.mtools("mmd", "::Größe")
        v.put("/Größe/Äpfel.TXT", b"apples\n")
        for name in "QRS":              # those for Ä and ä are next to it
            v.put(f"/{name} long name.txt", name.encode())
        patch_name(v, "Q lon", "Ä")
        patch_name(v, "R lon", "ä")

    with server(image, setup) as v:
        for path, want in (("/größe/äpfel.txt", b"apples\n"),
                           ("/GRÖßE/ÄPFEL.txt", b"apples\n"),
                           ("/Ä long name.txt", b"Q"),
                           ("/ä long name.txt", b"R"),
                           ("/ä long NAME.txt", b"Q"),          # the first
                           ("/s LONG name.txt", b"S")):
            assert get(v, quote(path))[::2] == (200, want), path
        for path in ("/größe/apfel.txt", "/größe/äpfel.tx",
                     "/größe/äpfel.txtt", "/gr%f6%dfe", "/größe/%c3"):
            assert get(v, quote(path, "/%"))[0] == 404, path


def test_types(image):
    """A file whose name doesn't say so can have text in it, too."""
    text, other = "text/plain; charset=utf-8", "application/octet-stream"
    types = {
        "notes": ("Grüße\r\n\t€\n".encode(), text),
        "cut.log": (b"x" * 1023 + "ä".encode() * 9, text),       # at 1024
        "empty": (b"", text),
        "prices.csv": (b"a,1\n", text),
        "costs.sheet": (b"OctoOS sheet 1\nA1: 5\n", text),
        "late.dat": (b"x" * 1024 + b"\0", text),        # nobody looks there
        "zero.dat": (b"text\0", other),
        "old.asc": (b"Gr\xfc\xdfe\n", other),           # not in UTF-8
        "end.asc": (b"Gr\xff", other),
        "red.asc": (b"\x1b[31mred\n", other),
        "zero.txt": (b"text\0", text),          # that's what it says
        "page.HTM": (b"<p>\n", "text/html; charset=utf-8"),
        "letter.pdf": (b"%PDF-1.4\n", "application/pdf"),
        "big": (b"y" * 100_000, text),
    }

    def setup(v):
        for name, (data, _) in types.items():
            v.put("/" + name, data)

    with server(image, setup) as v:
        for name, (data, want) in types.items():
            status, head, body = get(v, "/" + name)
            assert (status, body) == (200, data), name
            assert head["Content-Type"] == want, (name, head)
        assert get(v, "/bin/serve.elf")[1]["Content-Type"] == other
        # HEAD doesn't look into the file, so it can't always tell.
        assert get(v, "/page.htm", "HEAD")[1]["Content-Type"] == \
            "text/html; charset=utf-8"
        head = get(v, "/notes", "HEAD")[1]
        assert "Content-Type" not in head
        assert head["Content-Length"] == str(len(types["notes"][0]))


def test_more_than_there_is_memory(image):
    """Two at once, of a file that is larger than the memory. The head alone
    comes without it."""
    big = random.Random(4).randbytes(9 << 20)
    with server(image, lambda v: v.put("/big", big), ["-m", "8M"]) as v:
        status, head, body = get(v, "/big", "HEAD")
        assert (status, body) == (200, b"")
        assert head["Content-Length"] == str(len(big))
        with ThreadPoolExecutor(2) as pool:
            assert all(answer[2] == big for answer in
                       pool.map(lambda _: get(v, "/big"), range(2)))


def test_strange_requests(image):
    with server(image) as v:
        def status(data):
            out = raw(v, data)
            assert not out or out.startswith(b"HTTP/1.1 "), out
            return int(out[9:12]) if out else 0

        for path in (b"/..", b"/../hello.txt", b"/bin/../hello.txt",
                     b"/bin/%2e%2e/hello.txt", b"/bin/..%2fhello.txt",
                     b"/./hello.txt", b"/hello.txt/", b"/hello.txt/x",
                     b"/missing", b"/hello", b"/" + b"a" * 200, b"/ hello.txt",
                     b"/*", b"/hello.tx?", b"/bin/", b"/hello.txt%20"):
            want = 200 if path == b"/bin/" else 404
            if path in (b"/ hello.txt",):
                want = 400
            assert status(b"GET " + path + b" HTTP/1.1\r\n\r\n") == want, path
        assert status(b"GET /hello.txt HTTP/1.0\n\n") == 200
        for line in (b"GET hello.txt HTTP/1.1", b"GET /%00 HTTP/1.1",
                     b"GET /%zz HTTP/1.1", b"GET /% HTTP/1.1",
                     b"GET /%2 HTTP/1.1", b"GET /a\\b HTTP/1.1",
                     b"GET /a\x1b[2J HTTP/1.1", b"GET / HTTP/2.0", b"GET /",
                     b"GET", b"GET ", b"", b"\x16\x03\x01\x02\0\1\0",
                     b"GET /" + b"a" * 800 + b" HTTP/1.1",
                     b"GET http://10.0.2.15/ HTTP/1.1"):
            got = status(line + b"\r\n\r\n")
            assert got == (400 if line.startswith(b"GET ") else 405) or \
                not line and got in (400, 405), (line, got)
        for method in ("POST", "DELETE", "OPTIONS", "PATCH"):
            out = raw(v, method.encode() + b" /hello.txt HTTP/1.1\r\n"
                      b"Content-Length: 0\r\n\r\n")
            assert out.startswith(b"HTTP/1.1 405 ") and \
                b"Allow: GET, HEAD, PUT\r\n" in out and b"curl -T" in out
        assert status(b"GET /" + b"a" * 5000) in (0, 431)
        assert status(b"GET / HTTP/1.1\r\n" + b"X: y\r\n" * 20000) in (0, 431)

        # Those that hang up, or say nothing, don't stop it. The last are
        # more than it can take care of at the same time.
        idle = [socket.create_connection(("127.0.0.1", v.port), 30)
                for _ in range(4)]
        idle[0].sendall(b"GET /lorem")
        for data in (b"", b"GET / HT", b"GET /lorem.txt HTTP/1.1\r\n\r\n"):
            with socket.create_connection(("127.0.0.1", v.port), 30) as s:
                s.sendall(data)
        assert get(v, "/hello.txt")[0] == 200
        idle += [socket.create_connection(("127.0.0.1", v.port), 30)
                 for _ in range(4)]
        assert get(v, "/hello.txt")[0] == 200
        for s in idle:
            s.close()

        # What they say is shown, but does nothing to the screen.
        assert b"\x1b[2J" not in v.out and b"GET /a?[2J HTTP/1.1" in v.out
        v.send("\x03")
        v.expect("^C")
        v.expect(PROMPT)
        assert v.cmd("cat hello.txt") == "Hello from the OctoOS filesystem!\n"
        assert "usage" in v.cmd("serve x") and "usage" in v.cmd("serve 0")
        assert "usage" in v.cmd("serve 80 81")
        v.poweroff()
        assert v.fsck()[0]


def test_new_files(image):
    """All go into one folder, whatever the address says, and none takes the
    place of another one."""
    long = "ä" * 300

    def setup(v):
        v.mtools("mmd", "::Downloads", "::Downloads/folder.d")
        v.put("/Downloads/a long name.txt", b"first")   # also ALONGN~1.TXT
        v.put("/settings", b"sound on\n")

    with server(image, setup) as v:
        there = {"/": None, "/folder.d/": None, "/a long name.txt": b"first"}
        for path, name in (
                ("/files/a.txt", "a.txt"), ("/files/a.txt", "a 2.txt"),
                ("/A.TXT", "A 3.TXT"), ("/files/a%202.txt", "a 2 2.txt"),
                ("/files/", None), ("/files", None), ("/files/..", None),
                ("/files/%00", None), ("/files/%20.%20.", None),
                ("/files/bin/serve.elf", "serve.elf"),
                ("/startup", "startup"), ("/settings", "settings"),
                ("/files/examples/life.bas", "life.bas"),
                ("/files/a%20LONG%20name.txt", "a LONG name 2.txt"),
                ("/files/ALONGN~1.TXT", "ALONGN~1 2.TXT"),
                ("/files/folder.d", "folder 2.d"),
                ("/files/Gr%C3%B6%C3%9Fe%20100%25%20%231.txt",
                 "Größe 100% #1.txt"),
                ("/files/GR%C3%96%C3%9FE%20100%25%20%231.txt",
                 "GRÖßE 100% #1 2.txt"),
                ("/files/a%3Fb%2A%22%3C%3E%7C%5C%09.txt", "a_b_______.txt"),
                ("/files/..%2Fup.txt", "up.txt"), ("/files/end.", "end"),
                ("/files/.hidden", ".hidden"),
                ("/files/%E5%86%99%E7%9C%9F.jpg", "__.jpg"),
                ("/files/e%CC%81%FF.txt", "e_.txt"),    # an accent of its own
                (f"/files/{quote(long)}.txt", "ä" * 118 + ".txt"),
                (f"/files/{quote(long)}.txt", "ä" * 117 + " 2.txt")):
            data = (path.encode() * 9999)[:len(there) % 3 * 9999 + 1]
            got = put(v, path, data)
            if name:
                assert got == has_come(name), (path, got)
                there["/" + name] = data
            else:
                assert got[0] == 400, (path, got)
        assert put(v, "/files/nothing.txt", b"") == has_come("nothing.txt")
        there["/nothing.txt"] = b""
        v.expect("10.0.2.2  PUT /files/nothing.txt HTTP/1.1  201 Created")
        assert get(v, "/files/Downloads/a%202.txt")[2] == there["/a 2.txt"]
        assert v.disk_file("/settings") == b"sound on\n"

        # Without its size, curl sends one in pieces that nobody here knows.
        out = raw(v, b"PUT /x HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n"
                  b"1\r\nx\r\n0\r\n\r\n")
        assert out.startswith(b"HTTP/1.1 411 ") and b"send it from a" in out
        stop(v)
        assert downloads(v) == there
        assert v.disk_file("/startup") is None
        assert len(v.disk_file("/examples/life.bas")) > 1000


def test_where_new_files_go_when_there_is_something_else(image):
    """A file of that name is somebody's own."""
    with server(image, lambda v: v.put("/Downloads", b"my list")) as v:
        assert put(v, "/a.txt", b"x") == \
            (500, "It can't be saved in the folder Downloads.\n")
        stop(v)
        assert v.disk_file("/Downloads") == b"my list"


def test_half_a_file(image):
    """It never is on the disk, whoever ends it."""
    half = BIG[:300_000]
    with server(image) as v:
        assert put(v, "/a.txt", b"all") == has_come("a.txt")
        before = get(v, "/")[2]                         # with the free room
        for _ in range(2):
            with sending(v, "/a.bin", len(BIG), half):
                pass
        v.wait_for(lambda: get(v, "/")[2] == before)

        # Two at once for the same name, and a third one from the shell.
        with sending(v, "/b.bin", len(BIG), half) as first, \
                sending(v, "/b.bin", len(half), half[:-1]) as second:
            assert rest(second, half[-1:]) == has_come("b 2.bin")
            assert rest(first, BIG[len(half):]) == has_come("b.bin")
        v.send("\x03")
        v.expect(PROMPT)
        v.mark = len(v.out)
        v.send("serve &\r")
        v.expect("now, until", 30)
        with sending(v, "/c.bin", len(half), half[:-1]) as s:
            v.cmd("write /Downloads/c.bin mine")
            assert rest(s, half[-1:]) == \
                (409, "There is something of that name already.\n")
        with sending(v, "/d.bin", len(BIG), half):
            v.cmd("kill 2")
            v.poweroff()
        assert downloads(v) == {"/": None, "/a.txt": b"all", "/b.bin": BIG,
                                "/b 2.bin": half, "/c.bin": b"mine\n"}
        assert v.fsck()[0], v.fsck()[1]


def test_no_room_for_a_new_file(image):
    """He hears about it before he sends it, if he asks first as curl does, or
    at least after it, as browsers don't look for an answer before."""
    data = BIG[:700_000]
    with server(image, lambda v: fill(v, 1_200_000)) as v:
        with sending(v, "/a.bin", 1_300_000, None) as s:
            assert rest(s) == NO_ROOM
        assert put(v, "/a.bin", bytes(5_000_000)) == NO_ROOM
        for size in "4294967396", "1" * 30:             # 2^32 + 100
            with socket.create_connection(("127.0.0.1", v.port), 30) as s:
                assert rest(s, b"PUT /a.bin HTTP/1.1\r\nContent-Length: "
                            + size.encode() + b"\r\n\r\n" + bytes(100)
                            ) == NO_ROOM, size

        # What others are still sending needs room as well.
        with sending(v, "/a.bin", len(data), data[:1000]) as s:
            assert put(v, "/b.bin", data) == NO_ROOM
            assert put(v, "/c.bin", data[:1000]) == has_come("c.bin")
            assert rest(s, data[1000:]) == has_come("a.bin")
        v.send("\x03")
        v.expect(PROMPT)
        v.cmd("rm /Downloads/a.bin")

        # Somebody else takes it while the file comes.
        v.mark = len(v.out)
        v.send("serve &\r")
        v.expect("now, until", 30)
        with sending(v, "/d.bin", len(data), data[:1000]) as s:
            v.cmd("cp /README.md /1")
            for i in range(6):
                v.cmd(f"cp /README.md /{i}")
            assert rest(s, data[1000:]) == NO_ROOM
        assert put(v, "/e.bin", b"small") == has_come("e.bin")
        v.poweroff()
        assert downloads(v) == {"/": None, "/c.bin": data[:1000],
                                "/e.bin": b"small"}
        assert v.fsck()[0], v.fsck()[1]


def test_by_which_name_it_is_reached(image):
    """Anybody can have a name of his own lead to this computer, and then his
    pages could read what is here."""
    with server(image) as v:
        def asks(*hosts):
            status = [int(raw(v, f"{what} /files/hello.txt HTTP/1.1\r\n"
                              "Content-Length: 1\r\n".encode()
                              + b"".join(b"Host: " + h + b"\r\n"
                                         for h in hosts) + b"\r\nx")[9:12])
                      for what in ("GET", "PUT")]
            assert status in ([200, 201], [403, 403]), (hosts, status)
            return status[0] == 200

        for host in (b"localhost", b"localhost:8080", b"LocalHost:1",
                     b"127.0.0.1", b"127.0.0.1:8080", b"10.0.2.15",
                     b"[::1]:8080"):
            assert asks(host), host
        assert asks()                   # no browser does that
        for host in (b"evil.example", b"evil.example:8080", b"", b"localhos",
                     b"localhost.evil.example", b"localhost.evil.example:80",
                     b"127.0.0.1.evil.example", b"127.0.0.1x", b"127.0.0",
                     b"127.0.0.1.2", b"evil.example:127.0.0.1",
                     b"localhost" * 20):
            assert not asks(host), host
        assert not asks(b"localhost", b"evil.example")
        assert not asks(b"evil.example", b"localhost")
        stop(v)
        assert len(downloads(v)) == 1 + 8


def test_what_browsers_may_do_with_it(image):
    """A page from the disk can't run anything that reads the others, and the
    page of another site can't show or ask for what is here."""
    def setup(v):
        v.put("/page.html", b"<script>alert(1)</script>")
        v.put("/paper.pdf", b"%PDF-1.4\n")
        v.put("/a.svg", b"<svg xmlns='http://www.w3.org/2000/svg'/>")

    with server(image, setup) as v:
        for path in ("/files/", "/files/page.html", "/files/paper.pdf",
                     "/files/a.svg", "/hello.txt", "/missing"):
            head = get(v, path)[1]
            assert head["X-Content-Type-Options"] == "nosniff"
            assert head["X-Frame-Options"] == "SAMEORIGIN"
            assert head["Cross-Origin-Resource-Policy"] == "same-origin"
            assert not any("access-control" in name.lower() for name in head)
            rules = head.get("Content-Security-Policy", "").split()
            if path in ("/files/", "/files/paper.pdf", "/missing"):
                assert not rules, path
            else:
                assert rules == ["sandbox", "allow-same-origin",
                                 "allow-downloads", "allow-forms",
                                 "allow-popups"], rules
        # Browsers show it by themselves, but not all do so in a sandbox.
        assert get(v, "/files/paper.pdf")[1]["Content-Type"] == \
            "application/pdf"
        # Before they send a file for another site, they ask with this.
        assert get(v, "/files/a.txt", "OPTIONS")[0] == 405


def test_what_another_site_can_find_out(image):
    """A browser shows a text, saves a program, and does neither if there is
    nothing of that name. The page that has led it there notices which, so it
    always gets the same. Browsers say so if it's such a page."""
    with server(image) as v:
        def asks(path, site, method="GET", body=None):
            return get(v, path, method, body, {"Sec-Fetch-Site": site})

        def connects(path):
            """With a WebSocket, for which they don't say it."""
            return raw(v, f"GET {path} HTTP/1.1\r\nHost: localhost\r\n"
                       "Connection: Upgrade\r\nUpgrade: websocket\r\n"
                       "Sec-WebSocket-Key: eA==\r\n\r\n".encode())

        no = asks("/files/hello.txt", "cross-site")
        assert no[0] == 403 and b"only lead to the first page" in no[2], no
        for site in "cross-site", "same-site", "":
            for path in ("/files/none.txt", "/files/bin/serve.elf", "/none",
                         "/files/web/", "/files/none/", "/hello.txt"):
                assert asks(path, site) == no, (path, site)
            assert asks("/files/a.txt", site, "PUT", b"x") == no
            for path in "/files/", "/files", "/":
                assert asks(path, site)[0] == 200, path
        out = connects("/files/hello.txt")
        assert out.startswith(b"HTTP/1.1 403 ") and out.endswith(no[2])
        assert connects("/files/none.txt") == out
        # Our own pages, or somebody has typed it.
        for site in "same-origin", "none":
            assert asks("/files/hello.txt", site)[0] == 200
            assert asks("/files/none.txt", site)[0] == 404
            assert asks("/files/a.txt", site, "PUT", b"x")[0] == 201
        stop(v)
        assert downloads(v) == {"/": None, "/a.txt": b"x", "/a 2.txt": b"x"}


def test_the_page_of_a_large_folder(image):
    """It comes in many pieces, with each name once, and ends with the KB that
    are free."""
    names = [f"{'&<long>' * (i % 30)} {i}.txt".strip() for i in range(700)]
    deep = "ä" * 120
    deepest = f"{deep}/{deep}/{deep}"

    def setup(v):
        out = v.dir + "/files"
        os.mkdir(out)
        for name in names:
            open(f"{out}/{name}".replace("<", "(").replace(">", ")"), "w") \
                .close()
        v.mtools("mcopy", "-s", out, "::/")
        v.mtools("mmd", "::Trash", "::files/Trash", "::files/bin", "::" + deep,
                 f"::{deep}/{deep}", "::" + deepest)
        v.put("/files.txt", b"a list")
        for letter in "abc":            # each of them nearly fills a piece
            v.put(f"/{deep}/{letter}{'&' * 239}", b"")
        v.put(f"/{deepest}/{'&' * 240}", b"")

    with server(image, setup) as v:
        text = get(v, "/files/files/")[2].decode()
        rows = re.findall('<tr><td><a href="([^"]*)">([^<]*)</a>(.*)', text)
        assert rows[0] == ("/files/", "..", "")
        assert sorted(rows[1:]) == sorted([
            ("/files/files/Trash/", "Trash/", ""),
            ("/files/files/bin/", "bin/", "")] + [
                (f"/files/files/{quote(name)}", html.escape(name), "<td>0")
                for name in (n.replace("<", "(").replace(">", ")")
                             for n in names)])
        end = r"<script>show\((\d+)\)</script>\n</table>\n$"
        assert re.search(end, text)
        rows = re.findall('<tr><td><a href="([^"]*)">([^<]*)</a><td>0\n',
                          get(v, f"/files/{quote(deep)}/")[2].decode())
        assert sorted(rows) == [
            (f"/files/{quote(deep)}/{letter}{'%26' * 239}",
             letter + "&amp;" * 239) for letter in "abc"]
        # Nobody can ask for that path: it's longer than the kernel takes.
        text = get(v, f"/files/{quote(deepest)}/")[2].decode()
        assert "&" not in text and re.search(end, text), text
        # As windows show it, the disk has no /bin and no trash.
        top = [name for _, name in re.findall(
            '<tr><td><a href="(/[^"]*)">([^<]*)</a>',
            get(v, "/files/")[2].decode())]
        assert "files/" in top and "hello.txt" in top
        assert not {"bin/", "Trash/"} & set(top), top
        assert get(v, "/files/bin/")[0] == 200
        assert get(v, "/files.txt")[2] == get(v, "/files/files.txt")[2] == \
            b"a list"
        v.send("\x03")
        v.expect(PROMPT)
        # What the page looks like is a file, too. Without it, there are still
        # the rows.
        v.cmd("rm /bin/server.html")
        v.mark = len(v.out)
        v.send("serve\r")
        v.expect("now, until", 30)
        text = get(v, "/files/")[2].decode()
        assert text.startswith("<tr><td><a href="), text
        stop(v)
        assert int(re.search(end, text)[1]) == free_bytes(v) // 1024


def test_slow_readers(image):
    """Somebody who doesn't take what he asked for."""
    def setup(v):
        v.put("/big.bin", BIG)

    with server(image, setup) as v:
        slow = socket.socket()
        slow.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)
        with slow:
            slow.connect(("127.0.0.1", v.port))
            slow.sendall(b"GET /big.bin HTTP/1.1\r\n\r\n")
            v.expect("GET /big.bin", 60)
            assert get(v, "/big.bin")[2] == BIG
            out = b""
            while part := slow.recv(65536):
                out += part
            assert out.endswith(BIG)


def test_a_slow_disk(image):
    """It can take longer than the 10 seconds that a visitor has to ask. That
    counts only for one who hasn't done so when it is over."""
    def ask(path):
        """Somebody who has a place, but still has to end his request."""
        s = socket.create_connection(("127.0.0.1", v.port), 60)
        s.sendall(f"GET {path} HTTP/1.0\r\n".encode())
        assert get(v, "/hello.txt")[0] == 200   # who comes after him
        return s

    def reads():
        return int(re.search(r"stick.* rd_operations=(\d+)",
                             v.monitor("info blockstats"))[1])

    def setup(v):
        out = v.dir + "/Downloads"
        os.mkdir(out)
        for n in range(800):
            open(f"{out}/one of a lot of files, number {n}", "w").close()
        v.mtools("mcopy", "-s", out, "::/")

    with server(image, setup, drive=XHCI) as v:
        # The first one has the first place. When his file is there, the
        # kernel looks through all those names, a few times and in one go, and
        # the others have to wait for that. No single read takes so long that
        # the BIOS gives up.
        with sending(v, "/new.txt", 2, b"a") as first, \
                ask("/hello.txt") as quick, ask("/hello.txt") as slow:
            v.monitor("block_set_io_throttle stick 0 0 0 8 0 0")
            before = reads()
            first.sendall(b"b")
            v.wait_for(lambda: reads() > before)        # it has begun
            quick.sendall(b"\r\n")
            assert rest(first) == has_come("new.txt")
            assert quick.recv(12) == b"HTTP/1.1 200"
            assert slow.recv(12) == b""


def test_visitors_who_take_nothing(image):
    """Others get the same large file meanwhile. But whoever takes nothing
    for 20 seconds has to go if others need his place."""
    big = random.Random(5).randbytes(1_600_000)
    with Peer() as p, VM(image, args=p.args, fds=p.fds,
                         setup=lambda v: v.put("/big", big)) as v:
        def ask(path):
            t = p.connect(80)
            t.send(SYN)
            t.handshake().send(ACK, f"GET {path} HTTP/1.0\r\n\r\n".encode())
            return t

        def stuck(path):
            """Somebody who takes nothing but the head."""
            t = ask(path)
            while not t.expect(timeout=60).data:
                pass
            t.send(ACK, win=0)
            return t

        def answer(t, size):
            """After the head, which begins with the first segment."""
            while not (first := t.expect(timeout=60).data):
                pass
            head, _, rest = first.partition(b"\r\n\r\n")
            assert head.startswith(b"HTTP/1.1 200 "), head
            t.send(ACK)
            return rest + t.data(size - len(rest))

        v.mark = len(v.out)
        v.send("serve &\r")
        v.expect("now, until you stop serve with kill\r\n", 30)
        start = uptime(v)               # before the time of the first begins
        stuck("/lorem.txt"), stuck("/lorem.txt"), stuck("/big")
        second, third = ask("/big"), ask("/big")
        assert answer(second, len(big)) == big
        assert answer(third, len(big)) == big

        # That leaves two places. With these all are taken, and there is one
        # for somebody else only when the first three have to go. (TCP gives
        # up after 60 s.)
        stuck("/lorem.txt"), stuck("/lorem.txt")
        assert answer(ask("/hello.txt"), 34).startswith(b"Hello")
        assert 20 <= uptime(v) - start < 60


def test_no_memory_for_a_visitor(image):
    """Then he has to wait, but that's no reason to stop."""
    with Peer() as p, VM(image, args=["-m", "8M", *p.args], fds=p.fds,
                         setup=files_for_hog) as v:
        v.mark = len(v.out)
        v.send("serve &\r")
        v.expect("now, until", 30)
        v.hold_memory(HOG_ROOM)
        v.send(TAKE_ALL + "\r")
        v.expect("ready", 30)
        # Five have all places. After 2 seconds without a request the next
        # one can have a place, but by then there's no memory for him. (If
        # this computer is too slow for that, there may be none for his file.)
        for _ in range(6):
            t = p.connect(80)
            t.send(SYN)
            t.handshake()
        t.send(ACK, b"GET /hello.txt HTTP/1.0\r\n\r\n")
        v.send("\r")
        v.expect("full", 60)
        while not (data := t.expect(timeout=60).data):
            pass
        assert data.startswith(b"HTTP/1.1 "), data


def test_somebody_hangs_up_before_his_turn(image):
    """While serve is busy with another one. It doesn't wait for him then,
    but goes on with those who are there."""
    question = b"HEAD /big.bin HTTP/1.0\r\n\r\n"
    with Peer() as p, VM(image, args=p.args, fds=p.fds,
                         setup=lambda v: v.put("/big.bin", BIG)) as v:
        def call():
            t = p.connect(80)
            t.send(SYN)
            return t.handshake()

        def answered(t):
            t.expect(ACK | FIN)
            t.send(ACK | FIN)

        v.mark = len(v.out)
        v.send("serve\r")
        v.expect("the files are at", 30)
        r = random.Random(9)
        for _ in range(10):             # each has a good chance to hit it
            first, last, gone = call(), call(), p.connect(80)
            gone.send(SYN)
            gone.expect(SYN | ACK)
            first.send(ACK, question)
            gone.send(ACK)
            time.sleep(r.random() * 0.02)
            gone.send(RST)
            answered(first)
            last.send(ACK, question)
            answered(last)


def test_many_visitors_at_once(image):
    """More than serve can take care of have to wait, and nobody is sent
    away. It takes them some time to confirm a connection."""
    r = random.Random(10)
    with Peer() as p, VM(image, args=p.args, fds=p.fds) as v:
        def call():
            t = p.connect(80)
            t.send(SYN)
            return t

        def forged(n):
            for _ in range(n):
                p.send(p.tcp(r.randrange(1024, 65536), 80, r.randrange(2**32),
                             0, SYN, src=f"1.2.3.{r.randrange(1, 255)}"))

        def ask(t):
            t.send(ACK, b"GET /hello.txt HTTP/1.0\r\n\r\n")

        def answered(t):
            said = b""
            while b"filesystem!\n" not in said:
                s = t.expect()
                assert not s.flags & RST, (said, s)
                said += s.data
            t.send(ACK | FIN)

        v.mark = len(v.out)
        v.send("serve\r")
        v.expect("the files are at", 30)
        p.ping_guest(77, 1)             # so it knows our address
        echo_reply(p, 1, 0)
        for _ in range(3):
            callers = [call() for _ in range(16)]
            for t in callers:
                t.ack = t.expect(SYN | ACK).seq + 1
            for t in callers:
                ask(t)
            for t in callers:
                answered(t)
        # Somebody floods it with calls from addresses that don't exist.
        for _ in range(5):
            forged(30)
            t = call()
            t.ack = t.expect(SYN | ACK).seq + 1
            forged(15)
            ask(t)
            answered(t)


# What "make run" takes for QEMU. It writes down how it was called, sees to it
# that nothing can reach the internet, and needs no screen for run-vga.
INSTEAD = """#!/bin/sh
echo "scale $GDK_SCALE $*" >> "$0.log"
for arg; do
    shift
    case $arg in user,*) arg=user,restrict=on,${arg#user,} ;; esac
    set -- "$@" "$arg"
done
exec %s -display none "$@"
"""


class Made:
    """OctoOS as make starts it from this folder, somewhere to the east."""

    def __init__(self, folder, target, port, **env):
        self.qemu = folder + "/qemu"
        with open(self.qemu, "w") as f:
            f.write(INSTEAD % " ".join([QEMU, *QEMU_ARGS]))
        os.chmod(self.qemu, 0o755)
        self.out = b""
        self.p = subprocess.Popen(
            ["make", "-s", "-o", "os.img", f"WEB_PORT={port}",
             f"QEMU={self.qemu}", target],
            cwd=folder, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT, start_new_session=True,
            env={**{k: x for k, x in os.environ.items()
                    if not k.startswith("MAKE")}, "TZ": "XYZ-9", **env})
        # If something never comes, end it: then the reading below fails.
        self.too_long = threading.Timer(60, self.kill)
        self.too_long.start()

    def kill(self):
        os.killpg(self.p.pid, signal.SIGKILL)           # QEMU too

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.too_long.cancel()
        if self.p.poll() is None:
            self.kill()
            self.p.wait()

    def read_to(self, end):
        """All that came before it."""
        while end not in self.out:
            part = self.p.stdout.read1()
            assert part, self.out
            self.out += part
        before, _, self.out = self.out.partition(end)
        return before

    def type(self, text):
        self.p.stdin.write(text)
        self.p.stdin.flush()

    def called(self):
        """How QEMU was started: the first time only to try the port."""
        with open(self.qemu + ".log") as f:
            return f.read().splitlines()


def test_make_run(image):
    """The way it is meant to be used."""
    with VM(image) as v:
        v.poweroff()
        folder = Project(v).dir
        # Somebody else has the port.
        with socket.socket() as s:
            s.bind(("127.0.0.1", 0))
            s.listen()
            v.port = s.getsockname()[1]
            with Made(folder, "run-vga", v.port) as made:
                said = made.read_to(b"octo:/> ")
                assert b"The port %d can't be used" % v.port in said and \
                    b"make run-vga WEB_PORT=9000\n" in said, said
                assert b"http" not in said
                made.type(b"serve\r")
                made.read_to(b"the files are at http://10.0.2.15/files/ now")
                made.type(b"\x03shutdown\r")
                made.p.wait(30)
                call = made.called()[-1]
                assert call.startswith("scale 2 ") and \
                    "-display none" not in call and "-nic" not in call, call

        address = b"its files at http://localhost:%d/files/\n" % v.port
        with Made(folder, "run", v.port) as made:
            assert b"Type 'serve' in OctoOS, and a browser on this computer " \
                b"finds " + address in made.read_to(b"octo:/> ")
            assert "-display none" in made.called()[-1]
            made.type(b"date\rserve\r")
            clock = re.search(rb"\n(\d+-\d+-\d+ \d+:\d+:\d+)",
                              made.read_to(b"the files are at http://localhost"
                                           b":%d/files/ now" % v.port))[1]
            clock = datetime.strptime(clock.decode() + " +0900",
                                      "%Y-%m-%d %H:%M:%S %z")
            assert abs(clock - datetime.now(timezone.utc)) < \
                timedelta(minutes=5)
            assert get(v, "/files/hello.txt")[2].startswith(b"Hello from")
            made.type(b"\x03shutdown\r")
            made.p.wait(30)

        # Somebody has a screen with fine dots, and knows what he wants.
        with Made(folder, "run-vga", v.port, GDK_SCALE="1") as made:
            assert b"Open Share in OctoOS, and a browser on this computer " \
                b"finds " + address in made.read_to(b"octo:/> ")
            made.type(b"shutdown\r")
            made.p.wait(30)
            assert made.called()[-1].startswith("scale 1 ")

        # The name that it had in older versions, and no port at all.
        with Made(folder, "run-web", "9000x") as made:
            said = made.read_to(b"octo:/> ")
            assert b"The port 9000x can't be used" in said, said
            made.type(b"shutdown\r")
            made.p.wait(30)
