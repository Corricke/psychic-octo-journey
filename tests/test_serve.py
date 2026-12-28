"""serve, asked by programs on this computer through a port that QEMU
forwards. The guest can't reach anything else."""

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
from test_make import Project
from test_names import patch_name
from test_net import echo_reply
from test_usb import SLOW, uptime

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
        v.expect("the files are at http://10.0.2.15/ now, until you press "
                 "Ctrl-C", 30)
        yield v


def get(v, path, method="GET", body=None):
    c = http.client.HTTPConnection("127.0.0.1", v.port, timeout=30)
    c.request(method, path, body)
    r = c.getresponse()
    return r.status, dict(r.getheaders()), r.read()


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
        assert '<a href="/docs/">docs/</a>' in text
        assert '<a href="/hello.txt">hello.txt</a>' in text
        assert text.endswith("</table>\n") and "34\n" in text
        # Every link leads somewhere.
        for path in ("/docs", "/docs/", "//docs//"):
            links = re.findall('href="([^"]*)"',
                               get(v, path)[2].decode())
            assert len(links) == 5 and links[0] == "/", links
            for link in links:
                assert get(v, link)[0] == 200, link
        assert "/docs/%7Bb%7D%26%20100%25.html" in links
        assert "{b}&amp; 100%.html<" in get(v, "/docs")[2].decode()
        assert get(v, "/docs/{b}%26%20100%25.html")[2] == b"<p>hi\n"
        assert get(v, "/docs/deep/x.txt")[2] == b"deep\n"
        assert get(v, "/docs/nothing.txt")[2] == b""
        assert '"/docs/"' in get(v, "/docs/deep/")[2].decode()
        assert get(v, "/docs/big.bin")[2] == BIG

        # Letters outside ASCII, and a directory whose path has more than
        # 255 bytes.
        path = "/" + quote("Größe") + "/"
        assert f'"{path}">Größe/<' in get(v, "/")[2].decode()
        path += quote(long) + "/"
        assert f'"{path}">{long}/<' in \
            get(v, "/" + quote("Größe"))[2].decode()
        path += quote("Жуки") + "/"
        links = re.findall('href="([^"]*)">([^<]*)<',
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
        "empty.csv": (b"", text),
        "late.dat": (b"x" * 1024 + b"\0", text),        # nobody looks there
        "zero.dat": (b"text\0", other),
        "old.asc": (b"Gr\xfc\xdfe\n", other),           # not in UTF-8
        "end.asc": (b"Gr\xff", other),
        "red.asc": (b"\x1b[31mred\n", other),
        "zero.txt": (b"text\0", text),          # that's what it says
        "page.HTM": (b"<p>\n", "text/html; charset=utf-8"),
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


def test_head_reads_no_file(image):
    """Not even one that would need more memory than there is."""
    with server(image, lambda v: v.put("/big", bytes(5 << 20)),
                ["-m", "8M"]) as v:
        assert get(v, "/big")[0] == 500
        status, head, body = get(v, "/big", "HEAD")
        assert (status, body) == (200, b"")
        assert head["Content-Length"] == str(5 << 20)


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
        for method in ("POST", "PUT", "DELETE", "OPTIONS"):
            out = raw(v, method.encode() + b" /hello.txt HTTP/1.1\r\n"
                      b"Content-Length: 0\r\n\r\n")
            assert out.startswith(b"HTTP/1.1 405 ") and b"Allow: GET" in out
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
            v.expect("GET /big.bin")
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

    with server(image, lambda v: v.put("/big", bytes(6 << 20)),
                drive=SLOW) as v:
        # The first one has the first place, so the others are looked at in
        # the same round, after his file.
        with ask("/big") as first, ask("/hello.txt") as quick, \
                ask("/hello.txt") as slow:
            first.sendall(b"\r\n")
            time.sleep(0.5)             # so that it's reading that
            quick.sendall(b"\r\n")
            assert first.recv(12) == b"HTTP/1.1 200"
            assert quick.recv(12) == b"HTTP/1.1 200"
            assert slow.recv(12) == b""


def test_visitors_who_take_nothing(image):
    """A file that is being sent is in the kernel's memory. So there are only
    a few at a time, and whoever takes nothing for 20 seconds has to go if
    others need the memory, or his place."""
    big = random.Random(5).randbytes(1_600_000)         # two are too much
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

        def came(t):
            return [s for s in t.all if s.data or s.flags & FIN]

        v.mark = len(v.out)
        v.send("serve &\r")
        v.expect("now, until you stop serve with kill\r\n", 30)
        stuck("/lorem.txt"), stuck("/lorem.txt"), stuck("/big")
        start = uptime(v)
        gone, second = ask("/big"), ask("/big")
        # That makes room for one more, and the third gets a place before the
        # second. But it's not his turn before him.
        gone.send(ACK | FIN)
        assert answer(ask("/hello.txt"), 34).startswith(b"Hello")
        third = ask("/big")
        assert "copied" in v.cmd("cp lorem.txt copy.txt")
        assert not came(second) and not came(third)
        assert uptime(v) - start < 15   # so /big hasn't had to go yet
        assert answer(second, len(big)) == big
        assert answer(third, len(big)) == big

        # Three places are free again. The others are for those who come
        # now, although nobody needs the memory. (TCP gives up after 60 s.)
        start = uptime(v)
        for _ in range(3):
            stuck("/lorem.txt")
        assert answer(ask("/hello.txt"), 34).startswith(b"Hello")
        assert uptime(v) - start < 15


def test_no_memory_for_a_visitor(image):
    """Then he has to wait, but that's no reason to stop."""
    sizes = [1 << i for i in range(17, 9, -1)] + [1]

    def setup(v):
        v.put("/hold", bytes(5 << 19))
        for n in sizes:
            v.put(f"/{n}", bytes(n))

    # The kernel has less than 4 MiB for itself then.
    with Peer() as p, VM(image, args=["-m", "8M", *p.args], fds=p.fds,
                         setup=setup) as v:
        v.mark = len(v.out)
        v.send("serve &\r")
        v.expect("now, until", 30)
        v.cmd("sleep 9999 < hold &", 60)
        v.send(f"test/hog.elf {' '.join(map(str, sizes))}\r")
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


def test_make_run_web(image):
    """The way it is meant to be used, somewhere to the east."""
    with VM(image) as v:
        v.poweroff()
        with socket.socket() as s:      # to find a port that is free
            s.bind(("127.0.0.1", 0))
            v.port = s.getsockname()[1]
        p = subprocess.Popen(
            ["make", "-s", "-o", "os.img", f"WEB_PORT={v.port}",
             f"QEMU={QEMU} {' '.join(QEMU_ARGS)}", "run-web"],
            cwd=Project(v).dir, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT, start_new_session=True,
            env={**{k: x for k, x in os.environ.items()
                    if not k.startswith("MAKE")}, "TZ": "XYZ-9"})
        # If something never comes, end it: then the reading below fails.
        too_long = threading.Timer(60, os.killpg, (p.pid, signal.SIGKILL))
        too_long.start()
        try:
            out = b""

            def read_to(end):
                nonlocal out
                while end not in out:
                    part = p.stdout.read1()
                    assert part, out
                    out += part

            read_to(b"at http://127.0.0.1:%d/" % v.port)
            assert b"octo:/> " not in out
            read_to(b"octo:/> ")
            p.stdin.write(b"date\rserve\r")
            p.stdin.flush()
            read_to(b"the files are at http://")
            clock = re.search(rb"\n(\d+-\d+-\d+ \d+:\d+:\d+)", out)[1]
            clock = datetime.strptime(clock.decode() + " +0900",
                                      "%Y-%m-%d %H:%M:%S %z")
            assert abs(clock - datetime.now(timezone.utc)) < \
                timedelta(minutes=5)
            assert get(v, "/hello.txt")[2].startswith(b"Hello from")
            p.stdin.write(b"\x03shutdown\r")
            p.stdin.flush()
            p.wait(30)
        finally:
            too_long.cancel()
            if p.poll() is None:
                os.killpg(p.pid, signal.SIGKILL)        # QEMU too
                p.wait()
