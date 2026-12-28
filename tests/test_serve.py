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
from urllib.parse import quote

from netpeer import ACK, FIN, RST, SYN, Peer
from octo import QEMU, QEMU_ARGS, VM, PROMPT
from test_make import Project
from test_net import echo_reply

BIG = random.Random(8).randbytes(1 << 20)


@contextmanager
def server(image, setup=None):
    with VM(image, setup=setup, args=[
            "-nic", "user,restrict=on,hostfwd=tcp:127.0.0.1:0-:80"]) as v:
        port, = re.findall(r"HOST_FORWARD\] +\d+ +127\.0\.0\.1 +(\d+)",
                           v.monitor("info usernet"))
        v.port = int(port)
        v.mark = len(v.out)
        v.send("serve\r")
        v.expect("the files are at http://10.0.2.15/ now", 30)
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
        v.mtools("mmd", "::Größe", f"::Größe/{long}")
        v.put(f"/Größe/{long}/Жук 日本.txt", b"beetle\n")
        v.put(f"/Größe/{long}/Жук €.txt", b"one, too\n")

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

        # Letters outside ASCII, up to the longest path there is.
        path = "/" + quote("Größe") + "/"
        assert f'"{path}">Größe/<' in get(v, "/")[2].decode()
        path += quote(long) + "/"
        assert f'"{path}">{long}/<' in \
            get(v, "/" + quote("Größe"))[2].decode()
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
                assert s.flags & (SYN | RST) == 0, (said, s)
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
    """The way it is meant to be used."""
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
            env={k: x for k, x in os.environ.items()
                 if not k.startswith("MAKE")})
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

            read_to(b"octo:/> ")
            p.stdin.write(b"serve\r")
            p.stdin.flush()
            read_to(b"the files are at http://")
            assert get(v, "/hello.txt")[2].startswith(b"Hello from")
            p.stdin.write(b"\x03shutdown\r")
            p.stdin.flush()
            p.wait(30)
        finally:
            too_long.cancel()
            if p.poll() is None:
                os.killpg(p.pid, signal.SIGKILL)        # QEMU too
                p.wait()
