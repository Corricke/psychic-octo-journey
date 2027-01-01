"""fetch, against a server on this computer (10.0.2.2 for the guest) and its
real TCP. Hosts are only given by address, so no name server is asked."""

import random
import re
import socket
import socketserver
import struct
import threading
import time
from contextlib import contextmanager

from octo import VM, PROMPT
from test_storage import fill


@contextmanager
def web(image, pages, args=(), nic="user", **options):
    """A machine and a server that answers GET <path> with the bytes in
    pages, or lets a function there have the connection."""
    asked = []

    class Handler(socketserver.StreamRequestHandler):
        def handle(self):
            head = b""
            while not head.endswith(b"\r\n\r\n"):
                line = self.rfile.readline()
                if not line:
                    return
                head += line
            asked.append(head.decode("latin1"))
            self.path = head.decode("latin1").split(" ")[1]
            answer = pages.get(self.path, b"HTTP/1.1 404 No\r\n"
                               b"Content-Length: 3\r\n\r\nno\n")
            if callable(answer):
                answer(self)
            else:
                self.wfile.write(answer)

    class Server(socketserver.ThreadingTCPServer):
        daemon_threads = True

        def handle_error(self, *args):
            pass                        # the guest has hung up

    with Server(("127.0.0.1", 0), Handler) as server:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        try:
            with VM(image, args=["-nic", nic, *args], **options) as v:
                v.url = f"http://10.0.2.2:{server.server_address[1]}"
                v.asked = asked
                yield v
        finally:
            server.shutdown()


def page(body, *head, status="200 OK", version="1.1", length=True):
    if length:
        head += (f"Content-Length: {len(body)}",)
    return "\r\n".join([f"HTTP/{version} {status}", *head, "", ""]) \
        .encode() + body


def chunks(*parts, end=b"0\r\n\r\n"):
    return b"HTTP/1.1 200 OK\r\nTransfer-Encoding: Chunked\r\n\r\n" + \
        b"".join(b"%x\r\n%s\r\n" % (len(p), p) for p in parts) + end


TEXT = b"one\ntwo\nthree\n"
FAILED = "exit code 1\n"


def test_get_a_page(image):
    pages = {
        "/": page(TEXT),
        "/old": page(TEXT, version="1.0", length=False),
        "/none": page(b""),
        "/pieces": chunks(TEXT[:5], TEXT[5:]),
        "/odd": b"HTTP/1.1 100 Continue\r\nX: y\r\n\r\n"
                b"HTTP/1.1 200 OK\ntransfer-encoding:chunked\n\n"
                b"00004;name=\"value\"\r\none\n\r\nA \r\ntwo\nthree\n\r\n"
                b"000\r\nTrailer: x\r\n\r\n",
        "/crumbs": chunks(*(b"%d" % (i % 10) for i in range(30000))),
        "/more": page(TEXT) + b"and what doesn't belong to it",
        "/a%20b?q=1&c=%2F": page(b"found\n"),
        "/%C3%A9": page(b"accent\n"),
    }
    with web(image, pages) as v:
        v.cmd("net", 30)                # it may say that this takes long
        text = TEXT.decode()
        for path in ("", "/", "/old", "/pieces", "/odd", "/more", "/#part"):
            assert v.cmd(f"fetch {v.url}{path}", 30) == text, path
        assert v.cmd(f"fetch {v.url[7:]}") == text      # without http://
        assert v.cmd(f"fetch HTTP://{v.url[7:]}") == text
        assert v.cmd(f"fetch '{v.url}/a b?q=1&c=%2F#x'") == "found\n"
        assert v.cmd(f"fetch {v.url}/none") == ""
        assert v.cmd(f"fetch {v.url}/crumbs | grep 0123456789 | wc") == \
            "1 lines, 1 words, 30001 bytes\n"
        head = v.asked[0].split("\r\n")
        assert head[0] == "GET / HTTP/1.1"
        assert f"Host: {v.url[7:]}" in head and "Connection: close" in head

        # Its output goes where that of any program goes.
        assert v.cmd(f"fetch {v.url}/ | grep t") == "two\nthree\n"
        assert v.cmd(f"fetch {v.url}/pieces | wc") == \
            "3 lines, 3 words, 14 bytes\n"
        assert v.cmd(f"fetch {v.url}/ > page.txt") == ""
        assert v.cmd("cat page.txt") == text
        assert v.cmd(f"fetch {v.url}/ | head -n 1") == "one\n"


def test_redirects(image):
    def moved(to, status="302 Found"):
        return page(b"elsewhere", f"location: {to}", status=status)

    pages = {
        "/a/start": moved("next?x=1", "301 Moved"),
        "/a/next?x=1": moved("/b/c/d", "303 See Other"),
        "/b/c/d": moved("?only=this", "307 Temporary"),
        "/b/c/d?only=this": moved("//{}/end#there", "308 Permanent"),
        "/end": page(TEXT),
        "/loop": moved("/loop"),
        "/safe": moved("https://10.0.2.2/safe"),
        "/ftp": moved("ftp://10.0.2.2/file"),
        "/bad": moved("http://\x1b[2J/"),
        "/nowhere": page(b"", status="302 Found"),
        "/odd": moved("/", "300 Multiple Choices"),
        "/same": page(b"", status="304 Not Modified"),
    }
    with web(image, pages) as v:
        v.cmd("net", 30)
        pages["/b/c/d?only=this"] = moved("//" + v.url[7:] + "/end#there")
        assert v.cmd(f"fetch {v.url}/a/start", 30) == TEXT.decode()
        assert [a.split(" ")[1] for a in v.asked] == [
            "/a/start", "/a/next?x=1", "/b/c/d", "/b/c/d?only=this", "/end"]
        n = len(v.asked)
        assert "from one place to the next" in v.cmd(f"fetch {v.url}/loop")
        assert len(v.asked) == n + 6
        assert "https" in v.cmd(f"fetch {v.url}/safe")
        assert "only addresses with http://" in v.cmd(f"fetch {v.url}/ftp")
        assert "bad host name" in v.cmd(f"fetch {v.url}/bad")
        assert "302 Found" in v.cmd(f"fetch {v.url}/nowhere")
        assert "304 Not Modified" in v.cmd(f"fetch {v.url}/same")


def test_bad_addresses(image):
    """They are refused without any packet."""
    with web(image, {}) as v:
        for url, why in (("https://10.0.2.2/", "without encryption"),
                         ("HTTPS://10.0.2.2/", "without encryption"),
                         ("ftp://10.0.2.2/", "only addresses with http://"),
                         ("mailto:me@example.test", "only addresses"),
                         ("http://", "no host name"),
                         ("http:///x", "no host name"),
                         ("http://me@10.0.2.2/", "bad host name"),
                         ("http://10.0.2.2:0/", "bad port"),
                         ("http://10.0.2.2:99999/", "bad port"),
                         ("http://10.0.2.2:8x/", "bad port"),
                         ("http://[::1]/", "bad host name"),
                         ("", "usage"), ("-x", "usage"), ("a b c", "usage")):
            assert why in v.cmd("fetch " + url), url
        assert "net" not in v.cmd("ps")
        assert v.asked == []


def endless(handler):
    handler.wfile.write(b"HTTP/1.0 200 OK\r\n\r\n")
    while True:
        handler.wfile.write(b"again and again\n" * 1000)


def test_big_files(image):
    big = random.Random(7).randbytes(1 << 20)
    k64 = [big[i:i + 65536] for i in range(0, 1 << 20, 65536)]
    slow = threading.Event()

    def drip(handler):
        """Half of it, and the rest when the guest has reported that."""
        handler.wfile.write(page(big)[:-(1 << 19)])
        slow.wait(60)
        handler.wfile.write(big[1 << 19:])

    pages = {"/big": page(big), "/pieces": chunks(*k64), "/slow": drip,
             "/more": page(big + b"!"), "/pieces2": chunks(*k64, b"!"),
             "/no_length": page(big + b"!", length=False),
             "/endless": endless,
             "/huge": page(b"x", "Content-Length: 99999999999999",
                           length=False)}
    # What isn't needed of the disk is full, or /endless would take long.
    with web(image, pages, setup=lambda v: fill(v, 7_300_000)) as v:
        def fetch(path, name, says):
            """If it takes more than a second, it shows how far it is first."""
            said = v.cmd(f"fetch {v.url}/{path} {name}", 120)
            assert said.split("\x1b[K")[-1] == says, (path, said)

        v.cmd("net", 30)
        start = time.time()
        fetch("big", "a.bin", "1048576 bytes saved\n")
        took = time.time() - start
        assert took < 40, took              # on a busy computer
        fetch("pieces", "b.bin", "1048576 bytes saved\n")
        assert v.cmd(f"fetch {v.url}/more | wc", 60).endswith(
            ", 1048577 bytes\n")

        for path in ("more", "pieces2", "no_length"):
            fetch(path, path, "1048577 bytes saved\n")
        # What is too big doesn't take the place of the old file, and if the
        # server says how big it is, that needs no trying.
        fetch("huge", "a.bin", "fetch: a.bin: there isn't enough room for it "
              "on the disk\n" + FAILED)
        assert v.cmd(f"fetch {v.url}/endless a.bin", 120).endswith(
            "disk full or write error: /a.bin not saved\n"
            "fetch: cannot save a.bin\n" + FAILED)

        v.mark = len(v.out)
        v.send(f"fetch {v.url}/slow c.bin\r")
        v.expect(re.compile(rb"\r[45]\d\d of 1024 KiB "), 30)
        slow.set()
        v.expect("\r\x1b[K1048576 bytes saved", 60)
        v.expect(PROMPT)
        v.poweroff()
        for name in ("A", "B", "C"):
            assert v.disk_file(f"/{name}.BIN") == big, name
        for name in ("more", "pieces2", "no_length"):
            assert v.disk_file("/" + name) == big + b"!", name
        assert v.fsck()[0]


def test_in_the_background(image):
    """It doesn't write over what is being typed."""
    def drip(handler):
        handler.wfile.write(page(TEXT)[:-4])
        time.sleep(2.5)                 # it would report that every second
        handler.wfile.write(page(TEXT)[-4:])

    with web(image, {"/": drip}) as v:
        v.cmd("net", 30)
        v.cmd(f"fetch {v.url}/ got &")
        start = len(v.out)
        v.send("echo mine")
        v.expect("14 bytes saved", 30)
        assert b"KiB" not in v.out[start:]
        assert any(row.startswith("octo:/> echo mine") for row in v.screen())


def test_a_small_machine(image):
    """The network, and a file that is larger than the memory."""
    big = random.Random(9).randbytes(7 << 20)
    with web(image, {"/big": page(big)}, ["-m", "6M"]) as v:
        assert v.cmd(f"fetch {v.url}/big big.bin", 200).endswith(
            "7340032 bytes saved\n")
        v.poweroff()
        assert v.disk_file("/BIG.BIN") == big


def test_servers_that_misbehave(image):
    def reset(handler):
        """Break the connection after a part."""
        handler.wfile.write(page(TEXT * 2)[:-14])
        handler.wfile.flush()
        time.sleep(0.2)
        handler.connection.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER,
                                      struct.pack("ii", 1, 0))
        handler.connection.close()

    def silent(handler):
        handler.wfile.write(page(TEXT * 2)[:-14])
        handler.rfile.read()

    head = b"HTTP/1.1 200 OK\r\n"
    many = head + b"X: y\r\n" * 20000 + b"\r\n"
    no_sense = "makes no sense"
    cases = {
        "/missing": (None, "404 No"),
        "/error": (page(b"x", status="500 \x1b[31mOh\x07 no"),
                   "500 ?[31mOh? no"),
        "/short": (page(TEXT * 2)[:-14], "ended too early"),
        "/broken": (reset, "broken off by the other side"),
        "/chunk1": (chunks(TEXT, end=b""), "ended too early"),
        "/chunk2": (chunks(TEXT, end=b"5\r\nab"), "ended too early"),
        "/chunk3": (chunks(TEXT, end=b"xyz\r\n"), no_sense),
        "/chunk4": (chunks(TEXT, end=b"5\r\nabcdefg\r\n"), no_sense),
        "/chunk5": (chunks(TEXT, end=b"fffffffff\r\n"), no_sense),
        "/chunk6": (chunks(TEXT, end=b"\r\n"), no_sense),
        "/nothing": (b"", "hung up without an answer"),
        "/half": (b"HTTP/1.1 200 OK\r\nContent-", "middle of its answer"),
        "/other": (b"SSH-2.0-OpenSSH\r\n", "not a web server"),
        "/noise": (bytes(range(256)) * 500, "not a web server"),
        "/status": (b"HTTP/1.1 2000 OK\r\n\r\n", "not a web server"),
        "/length1": (head + b"Content-Length: -5\r\n\r\nhello", no_sense),
        "/length2": (head + b"Content-Length:\r\n\r\nhello", no_sense),
        "/length3": (head + b"Content-Length: 5, 5\r\n\r\nhello", no_sense),
        "/length4": (head + b"Content-Length: 5x\r\n\r\nhello", no_sense),
        "/many": (many, no_sense),
        "/line": (head + b"X: " + b"y" * 100000 + b"\r\n\r\n", no_sense),
        "/long": (page(b"", "Location: /" + "y" * 5000, status="301 x"),
                  "too long"),
    }
    pages = {path: answer for path, (answer, _) in cases.items() if answer
             is not None}
    pages["/silent"] = silent
    with web(image, pages) as v:
        v.cmd("write keep.txt old")
        v.cmd("net", 30)
        before = v.cmd("heap")
        for path, (_, why) in cases.items():
            out = v.cmd(f"fetch {v.url}{path} keep.txt", 30)
            assert out.startswith("fetch: ") and why in out and \
                out.endswith("\n" + FAILED) and "\x1b" not in out, (path, out)
        assert v.cmd("cat keep.txt") == "old\n"
        assert "refused" in v.cmd("fetch 10.0.2.2:1")

        v.mark = len(v.out)
        v.send(f"fetch {v.url}/silent\r")
        v.expect("three\r\n")
        v.send("\x03")
        v.expect("^C")
        v.expect(PROMPT)
        assert v.cmd("heap") == before


def test_a_server_falls_silent(image):
    """It is given 30 seconds."""
    def silent(handler):
        handler.wfile.write(page(TEXT * 2)[:-14])
        handler.rfile.read()

    with web(image, {"/": silent}) as v:
        out = v.cmd(f"fetch {v.url}/ keep.txt", 90)
        assert "has stopped answering" in out and "KiB" in out
        assert "keep.txt" not in v.cmd("ls")


def test_nobody_reads_on(image):
    """head leaves after a line. The rest of an endless answer doesn't
    keep fetch running."""
    with web(image, {"/": endless}, setup=lambda v: fill(v, 1 << 20)) as v:
        v.cmd("net", 30)
        assert v.cmd(f"fetch {v.url}/ | head -n 2", 30) == \
            "again and again\n" * 2
        # In the background it goes on until the disk is full.
        v.cmd(f"fetch {v.url}/ > all.txt &")
        v.wait_for(lambda: b"disk full or write error: /all.txt not saved" in
                   v.out, 90)
        assert "all.txt" not in v.cmd("ls")
