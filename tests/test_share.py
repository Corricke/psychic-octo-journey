"""Share, a window of the desktop: as long as it is open, programs on this
computer get at the files. What goes over the wire, test_serve.py knows."""

import http.client
import random
import re
import socket
import threading
import time
from concurrent.futures import ThreadPoolExecutor
from contextlib import contextmanager

from desktop import SMALL, choose, open_menu, place, see, start, type_text
from netpeer import ACK, SYN, ip
from octo import VM
from test_fetch import page, web
from test_net import machine
from test_serve import NO_ROOM, downloads, get, has_come, put, rest, sending
from test_web import comes, visit

ADDRESS = "http://localhost:8080/files/"
NIC = "user,hostfwd=tcp:127.0.0.1:0-:80"
NOBODY = "Nobody has taken or put anything yet."
DATA = random.Random(11).randbytes(1_500_000)
# More than there is room for on the way to somebody who doesn't take it: that
# can be 4 MB.
BIG = DATA * 4


def find_port(v):
    v.port = int(re.findall(r"HOST_FORWARD\] +\d+ +127\.0\.0\.1 +(\d+)",
                            v.monitor("info usernet"))[0])


@contextmanager
def windows(image, args=(), **options):
    with VM(image, args=["-nic", NIC + ",restrict=on", *args],
            **options) as v:
        find_port(v)
        start(v)
        yield v


def share(v):
    choose(v, "OctoOS", "Share")
    shows(v, NOBODY)
    place(v, ADDRESS)


def shows(v, *lines):
    v.wait_for(lambda: all(see(v, line, SMALL) for line in lines), 30)


@contextmanager
def taking(v, path):
    """Somebody who has asked for a file, and takes his time."""
    with socket.socket() as s:
        s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)
        s.connect(("127.0.0.1", v.port))
        s.sendall(f"GET {path} HTTP/1.1\r\n\r\n".encode())
        yield s


def answers(v):
    try:
        return get(v, "/files/")[0] == 200
    except (http.client.RemoteDisconnected, ConnectionResetError):
        return False


def test_while_the_window_is_open(image):
    """And not before or after that."""
    with windows(image, setup=lambda v: v.put("/big.bin", BIG)) as v:
        v.cmd("net", 30)                # or nobody even says no
        assert not answers(v)
        share(v)
        assert answers(v)               # he has only looked
        assert get(v, "/files/hello.txt", "GET", None,
                   {"Sec-Fetch-Site": "cross-site"})[0] == 403
        shows(v, NOBODY)
        assert get(v, "/files/hello.txt")[2].startswith(b"Hello")
        shows(v, "“hello.txt” was taken.")
        assert put(v, "/files/a.jpg", DATA) == has_come("a.jpg")
        shows(v, "“a.jpg” has come.")
        assert put(v, "/files/a.jpg", DATA) == has_come("a 2.jpg")
        shows(v, "“a 2.jpg” has come.")
        with sending(v, "/files/film.avi", 90_000_000, None) as s:
            assert rest(s) == NO_ROOM
        shows(v, "“film.avi” hasn't come.", NO_ROOM[1].strip())

        with sending(v, "/files/b.jpg", len(DATA), DATA[:100_000]):
            shows(v, "“b.jpg” is coming…")
        shows(v, "“b.jpg” hasn't come.", "The connection was broken off.")
        with taking(v, "/files/big.bin"):
            shows(v, "“big.bin” is being taken…")
        shows(v, "“big.bin” was taken only in part.",
              "The connection was broken off.")
        with taking(v, "/files/Downloads/a.jpg") as s:
            out = b""
            while part := s.recv(65536):
                out += part
            assert out.endswith(DATA)
        shows(v, "“a.jpg” was taken.")

        # Nothing of a file is left if the window is closed meanwhile.
        with sending(v, "/files/b.jpg", len(DATA), DATA[:100_000]):
            shows(v, "“b.jpg” is coming…")
            v.press("ctrl-w")
            v.wait_for(lambda: not see(v, ADDRESS))
            assert not answers(v)
        share(v)
        assert answers(v)
        with sending(v, "/files/c.jpg", len(DATA), DATA[:100_000]):
            shows(v, "“c.jpg” is coming…")
            open_menu(v, "System")
            v.click(*place(v, "Shut Down"))
            v.proc.wait(30)
        assert downloads(v) == {"/": None, "/a.jpg": DATA, "/a 2.jpg": DATA}
        assert v.fsck()[0], v.fsck()[1]


def test_somebody_types_meanwhile(image):
    """Files go out and in all the time, and the desktop has no time to wait
    for that."""
    over, moved = threading.Event(), [0, 0]

    def take():
        while not over.is_set():
            assert get(v, "/files/big.bin")[2] == DATA
            moved[0] += 1

    def bring():
        while not over.is_set() and moved[1] < 40:
            assert put(v, f"/files/{moved[1]}.bin", DATA[:200_000])[0] == 201
            moved[1] += 1

    with windows(image, setup=lambda v: v.put("/big.bin", DATA)) as v, \
            ThreadPoolExecutor(2) as pool:
        share(v)
        choose(v, "OctoOS", "Notes")
        place(v, "New Note")
        others = [pool.submit(f) for f in (take, bring)]
        try:
            for i in range(8):
                v.wait_for(lambda: moved[0] * 2 > i and moved[1] > i or
                           any(f.done() for f in others), 60)
                type_text(v, f"line {i} is here\n")
                v.wait_for(lambda: see(v, f"line {i} is here", SMALL))
        finally:
            over.set()
        for f in others:
            f.result(60)
        assert "isn't saved" in v.cmd("shutdown")       # what was typed
        v.poweroff()
        there = downloads(v)
        assert there.pop("/") is None and len(there) == moved[1] >= 8
        assert all(data == DATA[:200_000] for data in there.values())
        assert v.fsck()[0], v.fsck()[1]


def test_it_leaves_the_desktop_alone(image):
    """While nobody can go on, the desktop sleeps until the next key, and not
    until a visitor does something."""
    def rests():
        """Does it at a third of the next 300 ticks or more? Some megabytes
        fit on the way to the visitor, so it has something to do at first."""
        before = v.screen_state()["quiet"]
        v.cmd("sleep 3", 60)
        return v.screen_state()["quiet"] - before > 100

    with windows(image, setup=lambda v: v.put("/big.bin", BIG)) as v:
        share(v)
        v.wait_for(rests, 60)
        with taking(v, "/files/big.bin") as s:
            assert s.recv(10)
            with sending(v, "/files/a.bin", len(DATA), DATA[:1000]):
                shows(v, "“a.bin” is coming…")
                v.wait_for(rests, 60)


@contextmanager
def web_hangs(image):
    """Web can open pages here that begin, and don't end as long as their first
    letter is in v.hang."""
    def never(handler):
        handler.wfile.write(page(b"", "Content-Length: 99999", length=False))
        v.here.append(handler.path)
        while handler.path[1] in v.hang:
            handler.wfile.write(b" ")           # or Web gives up
            time.sleep(0.5)

    pictures = "".join(f'<img src="/{i}.gif" width=9 height=9>'
                       for i in range(9))
    pages = {"/": page(f"<title>Front</title>{pictures}".encode(),
                       "Content-Type: text/html"),
             **{f"/{i}.gif": never for i in range(9)},
             **{f"/{c}": never for c in "abcdefghi"}}
    with web(image, pages, nic=NIC,
             setup=lambda v: v.put("/big.bin", BIG)) as v:
        v.here, v.hang = [], set("012345678abcdefghi")
        try:
            find_port(v)
            start(v)
            yield v
        finally:
            v.hang.clear()


def open_all(v, names):
    for name in names:
        v.press("ctrl-n")
        comes(v, "Start")
        v.press("tab")
        type_text(v, f"{v.url[7:]}/{name}\n")


def two_visitors(v):
    with taking(v, "/files/big.bin") as s:
        assert s.recv(10)
        assert get(v, "/files/hello.txt")[2].startswith(b"Hello")
        assert put(v, "/files/a.txt", b"x") == has_come("a.txt")


def test_beside_web(image):
    """A program can have 16 files and connections. Web has as many as it gets,
    but two visitors of Share have a place nevertheless."""
    with web_hangs(image) as v:
        share(v)
        choose(v, "OctoOS", "Web")
        comes(v, "Start")
        visit(v, v.url[7:] + "/", "Front")
        open_all(v, "abcdefghi")
        v.wait_for(lambda: len(v.here) > 2)
        v.settle(100)                   # so it has all that it gets
        two_visitors(v)


def test_web_was_there_first(image):
    """Then it can have so much that not all of this is left. Nobody is let in
    before it is, as there would be errors instead of files."""
    with web_hangs(image) as v:
        choose(v, "OctoOS", "Web")
        comes(v, "Start")
        open_all(v, "abcdefgh")
        v.wait_for(lambda: len(v.here) == 8, 30)
        choose(v, "OctoOS", "Share")
        shows(v, "Share can't work: out of memory, or too")
        assert not answers(v)
        v.hang.remove("a")
        shows(v, NOBODY)
        two_visitors(v)


def test_before_it_can_begin(image):
    """The window says what is missing, and nothing that isn't true then. It
    begins by itself when it can."""
    def says(*lines):
        shows(v, *lines)
        place(v, "Share")
        assert not see(v, ADDRESS)
        assert not see(v, "It works as long as this window is open.", SMALL)

    with VM(image, args=["-nic", "none"]) as v:
        start(v)
        choose(v, "OctoOS", "Share")
        says("Share can't work: there is no network card that", "OctoOS knows.")
    with windows(image) as v:
        cable = "set_link " + re.search(r"(\S+): index=0,type=nic",
                                        v.monitor("info network"))[1]
        v.monitor(cable + " off")
        choose(v, "OctoOS", "Share")
        says("Share can't work: the network cable is not connected.")
        v.monitor(cable + " on")
        shows(v, NOBODY)
        assert answers(v)
        v.monitor(cable + " off")
        says("Share can't work: the network cable is not connected.")
        v.monitor(cable + " on")
        shows(v, NOBODY)
        place(v, ADDRESS)
        assert answers(v)
        v.press("ctrl-w")
        v.settle()
        v.mark = len(v.out)
        v.send("serve &\r")
        v.expect("now, until", 30)
        choose(v, "OctoOS", "Share")
        shows(v, "The command “serve” in the Terminal does this",
              "When that ends, this window takes over.")
        place(v, ADDRESS)
        assert not see(v, NOBODY, SMALL)
        v.cmd("kill " + re.search(r"\[(\d+)\] serve", v.tail())[1])
        shows(v, NOBODY)
        assert answers(v)


def test_by_which_port_others_get_there(image):
    """make and the container write it down when they start."""
    with windows(image) as v:
        for port in "9000", "80":
            v.cmd("write /bin/web-port " + port)
            choose(v, "OctoOS", "Share")
            shows(v, NOBODY)
            place(v, f"http://localhost:{port}/files/")
            v.press("ctrl-w")
        v.cmd("write /bin/web-port none")
        choose(v, "OctoOS", "Share")
        shows(v, "Share can't work: its port couldn't be used when",
              "OctoOS was started. The terminal on your")
        assert not answers(v)


def test_in_another_network(image):
    """There the address is its own. If the network takes it back, the window
    begins again when there is a new one."""
    def asks_again(f):
        return p.dhcp_type(f) == 3 and f[26:30] == ip(p.GUEST) and f

    with machine(image, lease=10) as (p, v):
        start(v)
        choose(v, "OctoOS", "Share")
        shows(v, NOBODY)
        place(v, f"http://{p.GUEST}/files/")

        def ask():
            t = p.connect(80)
            t.send(SYN)
            t.handshake().send(ACK, f"HEAD /files/ HTTP/1.1\r\nHost: {p.GUEST}"
                               "\r\n\r\n".encode())
            while not (said := t.expect().data):
                pass
            assert said.startswith(b"HTTP/1.1 200 OK"), said

        ask()
        p.dhcp = False
        p.send(p.udp(67, 68, p.dhcp_answer(p.wait(asks_again, 40)[42:],
                                           kind=6)))
        shows(v, "Waiting for the network…")
        p.dhcp = True
        shows(v, NOBODY)
        ask()


def test_in_little_memory(image):
    with windows(image, ["-m", "4M"]) as v:
        share(v)
        assert put(v, "/files/a.bin", BIG) == has_come("a.bin")
        assert get(v, "/files/Downloads/a.bin")[2] == BIG
        shows(v, "“a.bin” was taken.")
