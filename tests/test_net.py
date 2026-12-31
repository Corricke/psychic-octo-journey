"""The network, seen from the other end of the cable (see netpeer.py), which
is not always friendly."""

import random
import re
import socket
import struct
import subprocess
import sys
import tempfile
import time
from contextlib import contextmanager

from octo import VM, PROMPT, Timeout
from netpeer import ACK, FIN, PEER_MAC, RST, SYN, Peer, Stream, bad_wire, \
    checksum, ip, seq_diff


@contextmanager
def machine(image, args=(), **settings):
    with Peer(**settings) as p, \
            VM(image, args=[*p.args, *args], fds=p.fds) as v:
        yield p, v


def pattern(n):
    """What test/tcp.elf writes, in pieces of 64 KiB."""
    return b"".join(bytes(i % 251 for i in range(at, min(at + 65536, n)))
                    for at in range(0, n, 65536))


def total(data):
    """What test/tcp.elf says about it."""
    n = 0
    for c in data:
        n = (n * 31 + c) & 0xFFFFFF
    return f"{len(data)} bytes, sum {n}, "


def used(v):
    return v.cmd("heap").split("used: ")[1].split(" ")[0]


def nothing_leaked(v, before):
    """A connection may take a moment to end when its program has."""
    for _ in range(100):
        if used(v) == before:
            return
        time.sleep(0.1)
    raise AssertionError(f"used {used(v)}, not {before}")


# ---- bringing it up --------------------------------------------------------


def test_nothing_is_sent_until_it_is_needed(image):
    with machine(image) as (p, v):
        for line in ("ls", "help", "ps", "wc lorem.txt", "disk"):
            v.cmd(line)
        assert "net" not in v.cmd("ps")
        time.sleep(1)
        assert p.frames == []
        out = v.cmd("net", 30)
        assert "Intel 82540EM" in out
        assert "MAC address  52:54:00:12:34:56\n" in out
        assert "address      10.9.0.2/24, ours for 60 minutes\n" in out
        assert "gateway      10.9.0.1\n" in out
        assert "name server  10.9.0.1\n" in out
        kinds = [p.dhcp_type(f) for f in p.frames]
        assert kinds == [1, 3], kinds
        pid = re.search(r"(\d+) +\w+ +net\n", v.cmd("ps")).group(1)
        assert "part of the kernel" in v.cmd("kill " + pid)
        assert v.cmd("fg") == "no background program\n"


def test_no_card(image):
    with VM(image, args=["-nic", "none"]) as v:
        for line in ("net", "ping 10.0.2.2", "fetch http://10.0.2.2/",
                     "test/tcp.elf 10.0.2.2 80"):
            assert "no network card" in v.cmd(line), line


def test_no_memory_for_the_card(image):
    """Later, when there is some again, it works."""
    for card in ("e1000", "rtl8139"):
        with Peer(card=card) as p, VM(
                image, args=[*p.args, "-m", "6M"], fds=p.fds,
                setup=lambda v: v.files_to_hold()) as v:
            holding = v.hold_memory(40)
            assert "no network card" in v.cmd("net", 30)
            for pid in holding:
                v.cmd("kill " + pid)
            assert "10.9.0.2/24" in v.cmd("net", 30)


def test_nobody_gives_us_an_address(image):
    with machine(image, dhcp=False) as (p, v):
        out = v.cmd("fetch http://10.9.0.1/", 60)
        assert "waiting for the network" in out and "DHCP" in out, out
        assert len(p.frames) >= 3 and all(p.dhcp_type(f) == 1
                                          for f in p.frames)
        v.mark = len(v.out)
        v.send("net\r")
        v.expect("waiting")
        v.send("\x03")
        v.expect("^C")
        p.dhcp = True                   # and later there is somebody
        assert "10.9.0.2/24" in v.cmd("net", 30)


def test_no_cable(image):
    with machine(image) as (p, v):
        v.monitor("set_link n0 off")
        out = v.cmd("ping 10.9.0.1", 60)
        assert "cable" in out and p.frames == [], out
        v.monitor("set_link n0 on")
        assert "4 of 4 answered" in v.cmd("ping 10.9.0.1", 60)
        # Later it is named as the reason why nobody answers.
        v.monitor("set_link n0 off")
        assert "cable        not connected\n" in v.cmd("net")
        for line in ("ping 10.9.0.1 -n 1", "fetch 10.9.0.7",
                     "fetch www.example.test"):
            assert "the network cable is not connected" in v.cmd(line, 60), \
                line
        v.monitor("set_link n0 on")
        assert "1 of 1 answered" in v.cmd("ping 10.9.0.1 -n 1", 60)


def test_strange_dhcp_answers(image):
    """Only an answer to our question counts, and only if it makes sense."""
    with machine(image, dhcp=False) as (p, v):
        def answer(frame, change=lambda a: a, **options):
            q = frame[42:]
            p.send(p.udp(67, 68, change(p.dhcp_answer(q, **options))))

        def question(kind, start=0):
            return p.wait(lambda f: p.dhcp_type(f) == kind and f, start=start)

        v.mark = len(v.out)
        v.send("net\r")
        q = question(1)
        whole = p.dhcp_answer(q[42:])
        for change in (lambda a: b"\1" + a[1:],                 # a question
                       lambda a: a[:4] + b"evil" + a[8:],       # for others
                       lambda a: a[:28] + b"\2" + a[29:],
                       lambda a: a[:16] + bytes(4) + a[20:],    # no address
                       lambda a: a[:16] + b"\xe0\0\0\1" + a[20:],
                       lambda a: a[:236] + b"\0" + a[237:],     # no cookie
                       lambda a: a[:240] + b"\x35\xff\2" + a[243:],
                       lambda a: a[:240] + b"\1\4\xff",
                       lambda a: a[:240] + b"\x35",
                       lambda a: a[:240]):
            answer(q, change)
        for n in range(0, len(whole), 7):
            p.send(p.udp(67, 68, whole[:n]))
        answer(q, _54=None)                             # from nobody
        time.sleep(0.3)
        assert not any(p.dhcp_type(f) == 3 for f in p.frames)

        # An offer at last. It is refused, once, and then it is good.
        answer(q)
        q = question(3)
        assert q[42 + 243:42 + 255] == b"\x32\4" + ip(p.GUEST) + b"\x36\4" + \
            ip(p.IP)
        n = len(p.frames)
        answer(q, kind=6)
        answer(question(1, n))
        # A mask with holes, a lease of nothing, 60 name servers, a gateway
        # that is us, and an option we don't know.
        answer(question(3, n), _1=b"\xff\0\xff\0", _51=bytes(4), _3=ip(p.GUEST),
               _6=ip("10.9.0.7") * 60, _99=b"x" * 200)
        out = v.expect(PROMPT, 30)
        assert "10.9.0.2/24" in out and "gateway      none" in out and \
            out.count("10.9.0.7") == 2, out
        assert "can't be reached" in v.cmd("ping 192.0.2.1 -n 1")


def test_lease_is_extended_and_lost(image):
    """The shortest lease we believe in has 10 seconds."""
    with machine(image, lease=10) as (p, v):
        p.listen(9)
        v.mark = len(v.out)
        v.send("test/tcp.elf 10.9.0.1 9 r9 w99999 a\r")
        t = p.accept(9)
        t.handshake()
        v.expect("connected")
        # It asks the server itself for more, with its address in place.
        f = p.wait(lambda f: p.dhcp_type(f) == 3 and f[26:30] == ip(p.GUEST)
                   and f, 40)
        assert f[30:34] == ip(p.IP) and f[42 + 12:42 + 16] == ip(p.GUEST)
        p.wait(lambda f: p.dhcp_type(f) == 3 and f[26:30] == ip(p.GUEST), 40,
               p.frames.index(f) + 1)
        p.dhcp = False
        v.expect("address back", 60)
        v.expect(PROMPT, 30)
        # The last tries went to everybody.
        assert any(p.dhcp_type(f) == 3 and f[26:34] == ip(p.GUEST) +
                   b"\xff" * 4 for f in p.frames)
        n = len(p.frames)
        t.send(ACK, b"x")
        p.ping_guest(1, 1)
        time.sleep(0.3)
        assert len(p.frames) == n
        # The next one is ended by the server when we ask for more time.
        p.dhcp = True
        v.mark = len(v.out)
        v.send("test/tcp.elf 10.9.0.1 9 a\r")
        p.accept(9, skip=1).handshake()
        p.dhcp = False
        f = p.wait(lambda f: p.dhcp_type(f) == 3 and f[26:30] == ip(p.GUEST)
                   and f, 40, len(p.frames))
        p.send(p.udp(67, 68, p.dhcp_answer(f[42:], kind=6)))
        v.expect("address back", 5)
        v.expect(PROMPT)
        p.dhcp = True
        assert "1 of 1" in v.cmd("ping 10.9.0.1 -n 1", 30)


# ---- packets ---------------------------------------------------------------


def echo_reply(p, seq, start, timeout=20):
    def want(f):
        return f[12:14] == b"\x08\0" and f[23] == 1 and f[34] == 0 and \
            struct.unpack(">HH", f[38:42]) == (77, seq) and f
    return p.wait(want, timeout, start)


def test_arp(image):
    with machine(image, arp=lambda asked: asked == Peer.IP) as (p, v):
        out = v.cmd("ping 10.9.0.5 -n 1", 30)
        assert "10.9.0.5: no answer" in out
        asked = p.wait(lambda f: f[12:14] == b"\x08\x06" and f)
        assert asked[:6] == b"\xff" * 6 and asked[38:42] == ip("10.9.0.5")

        # An answer that nobody asked for changes nothing.
        p.send(p.arp_reply("10.9.0.6"))
        p.ping_guest(77, 1)
        echo_reply(p, 1, 0)
        n = len(p.frames)
        v.mark = len(v.out)
        v.send("ping 10.9.0.6 -n 1\r")

        def asks(f):
            return f[12:14] == b"\x08\x06" and f[38:42] == ip("10.9.0.6")

        n = p.frames.index(p.wait(lambda f: asks(f) and f, start=n))
        for bad in (p.arp_reply("10.9.0.6", mac=b"\1" + PEER_MAC[1:]),
                    p.arp_reply("10.9.0.6", target="10.9.0.9"),
                    p.arp_reply("10.9.0.6")[:41]):
            p.send(bad)
        # What waited for the answer is sent when it comes.
        p.wait(asks, start=n + 1)
        p.send(p.arp_reply("10.9.0.6", mac=b"\2\2\2\2\2\2"))
        v.expect("1 of 1 answered", 20)
        assert any(f[:6] == b"\2\2\2\2\2\2" and f[23] == 1
                   for f in p.frames[n:])
        p.send(p.arp_reply("10.9.0.6", mac=b"\2\6\6\6\6\6"))   # not asked
        p.ping_guest(77, 2)
        echo_reply(p, 2, 0)
        n = len(p.frames)
        assert "1 of 1 answered" in v.cmd("ping 10.9.0.6 -n 1")
        assert {f[:6] for f in p.frames[n:]} == {b"\2\2\2\2\2\2"}

        # Others may ask for us, but for nobody else.
        n = len(p.frames)
        p.send(p.arp_reply("10.9.0.7", op=1, target="10.9.0.8"))
        p.send(p.arp_reply("10.9.0.7", op=1))
        f = p.wait(lambda f: f[12:14] == b"\x08\x06" and f[21] == 2 and f,
                   start=n)
        assert f[:6] == PEER_MAC and f[28:32] == ip(p.GUEST)
        assert len(p.frames) == n + 1

        # Somebody without an address asks if ours is free. It isn't.
        p.send(p.arp_reply("0.0.0.0", op=1))
        f = p.wait(lambda f: f[12:14] == b"\x08\x06" and f, start=n + 1)
        assert f[21] == 2 and f[28:32] == ip(p.GUEST)


def test_answers_while_programs_compute(image):
    with machine(image) as (p, v):
        v.cmd("net", 30)
        v.spin()
        v.spin()
        for seq, size in enumerate((0, 1, 33, 1472)):
            data = bytes(random.randrange(256) for _ in range(size))
            n = len(p.frames)
            p.ping_guest(77, seq, data)
            assert echo_reply(p, seq, n)[42:42 + size] == data
        assert v.cmd("echo still here") == "still here\n"


def test_bad_packets_are_dropped(image):
    with machine(image) as (p, v):
        v.cmd("net", 30)

        def bad():
            return int(re.search(r"(\d+) bad", v.cmd("net")).group(1))

        ping = b"\x08\0\0\0\0\x4d\0\x63" + b"abcd"
        ping = ping[:2] + struct.pack(">H", checksum(ping)) + ping[4:]
        good = p.ipv4(1, ping)

        def header(at, new):
            """good with another IP header, which has a correct checksum."""
            h = bytearray(good[14:34])
            h[at:at + len(new)] = new
            h[10:12] = bytes(2)
            h[10:12] = struct.pack(">H", checksum(bytes(h)))
            return good[:14] + bytes(h) + good[34:]

        before, n = bad(), len(p.frames)
        frames = [
            p.ipv4(1, ping, flags=0x2000), p.ipv4(1, ping, flags=1),
            header(0, b"\x44"), header(0, b"\x65"), header(0, b"\x4f"),
            header(2, b"\0\x13"), header(2, b"\xff\xff"),
            header(2, struct.pack(">H", len(good) - 13)),
            good[:24] + b"\xff" + good[25:],
            p.ipv4(1, ping[:2] + b"\0\0" + ping[4:]), p.ipv4(1, ping[:7]),
            good[:14], good[:20], good[:33],
            p.udp(53, 50000, b"abc")[:-1] + b"\xff",
            p.tcp(1, 2, 3, 4, SYN)[:-1] + b"\xff",
        ]
        for f in frames:
            p.send(f)
        # These aren't damaged, but nothing for us either.
        for f in (p.ipv4(1, ping, dst="10.9.0.3"), p.ipv4(1, ping, src=p.GUEST),
                  p.ipv4(1, ping, src="255.255.255.255"),
                  p.ipv4(1, ping, src="127.0.0.1"),
                  p.ipv4(1, ping, src="224.0.0.1"),
                  p.ipv4(1, ping, mac=b"\xff" * 6),
                  p.ipv4(1, ping, mac=b"\2" * 6), p.ipv4(99, ping),
                  p.eth(0x86DD, bytes(60)), b"x" * 14):
            p.send(f)
        p.ping_guest(77, 1)
        echo_reply(p, 1, n)
        assert len([f for f in p.frames[n:] if f[23] == 1]) == 1
        assert bad() == before + len(frames)

        # Options in the header, and something behind the packet, are fine.
        n = len(p.frames)
        p.send(p.ipv4(1, ping, options=b"\x94\4\0\0"))
        p.send(good + b"padding" * 5)
        p.wait(lambda f: f[23] == 1 and f[34:36] == b"\0\0", start=n)
        p.wait(lambda f: f[23] == 1 and f[34:36] == b"\0\0" and
               f is not p.frames[n], start=n)


def test_a_router_says_no(image):
    with machine(image) as (p, v):
        v.cmd("net", 30)

        def refuse(kind, protocol, change=lambda q: q):
            """An ICMP error about each packet of that protocol."""
            def lose(f):
                if f[12:14] == b"\x08\0" and f[23] == protocol and \
                        f[34] != 3 and not p.dhcp_type(f):
                    data = b"\3" + bytes([kind]) + bytes(6) + \
                        change(f[14:42])
                    data = data[:2] + struct.pack(">H", checksum(data)) + \
                        data[4:]
                    p.send(p.ipv4(1, data, "10.9.0.99"))
                    return protocol == 17       # and it gets no answer
                return False
            p.lose = lose

        p.ping = False
        refuse(1, 1)
        assert "can't be reached" in v.cmd("ping 192.0.2.1 -n 1")
        refuse(3, 6)
        assert "refused" in v.cmd("test/tcp.elf 192.0.2.1 80")
        refuse(3, 17)                   # the name server
        assert "name server" in v.cmd("ping some.test")
        # One about a connection of somebody else doesn't end ours.
        refuse(3, 6, lambda q: q[:-4] + b"\0\0\0\0")
        p.listen(80)
        v.mark = len(v.out)
        v.send("test/tcp.elf 192.0.2.1 80\r")
        tcp = p.accept(80)
        time.sleep(0.2)
        tcp.handshake()
        v.expect("connected")


# ---- names -----------------------------------------------------------------


def test_names(image):
    r = Peer.record
    names = {
        "www.test": "10.9.0.1",
        "alias.test": (3, b"\xc0\x0c" + r(5, b"\5other\xc0\x12") +
                       b"\5OTHER\4test\0" + r(16, b"\3hey") +
                       b"\xc0\x28" + r(1, ip("10.9.0.7"))),
        "late.test": (2, b"\1x\4test\0" + r(1, ip("10.9.0.8")) +
                      b"\xc0\x0c" + r(5, b"\1x\xc0\x11")),
        "loop.test": (1, b"\xc0\x0c" + r(5, b"\xc0\x0c")),
        "none.test": (0, b""),
        "broken.test": 2,
        "knot.test": (1, b"\xc0\x1b" + r(1, ip("10.9.0.9"))),
        "long.test": (1, b"\x3f" + b"a" * 20),
        "off.test": (1, b"\xc0\x0c" + struct.pack(">HHIH", 1, 1, 60, 500)),
        "ptr.test": (1, b"\xff\xff" + r(1, ip("10.9.0.9"))),
        "six.test": (1, b"\xc0\x0c" + r(1, bytes(16))),
        "lies.test": (65535, b"\xc0\x0c" + r(1, b"\1\2")),
    }
    with machine(image, names=names) as (p, v):
        for name, address in (("www.test", "10.9.0.1"),
                              ("WWW.Test.", "10.9.0.1"),
                              ("alias.test", "10.9.0.7"),
                              ("late.test", "10.9.0.8")):
            assert f"{address}: " in v.cmd(f"ping {name} -n 1", 30), name
        for name in ("loop.test", "none.test", "knot.test", "long.test",
                     "off.test", "ptr.test", "six.test", "lies.test",
                     "missing.test", "a..test", ".", "x" * 64 + ".test",
                     "1.2.3", "1.2.3.4.5", "1.2.3.256"):
            assert "no such host" in v.cmd(f"ping {name}"), name
        assert "name server" in v.cmd("ping broken.test", 30)


def test_name_server_that_lies_or_is_silent(image):
    with machine(image) as (p, v):
        def evil(question):
            """Wrong answers from somebody who guesses, then the right one."""
            sport = struct.unpack(">H", p.frames[-1][34:36])[0]
            p.names["a.test"] = "6.6.6.6"
            bad = p.dns_answer(question)
            other = p.dns_answer(question.replace(b"\1a\4test", b"\1b\4test"))
            for f in (p.udp(53, sport, bytes([bad[0] ^ 1]) + bad[1:]),
                      p.udp(53, sport ^ 1, bad),
                      p.udp(54, sport, bad),
                      p.udp(53, sport, bad, "10.9.0.66"),
                      p.udp(53, sport, question),
                      p.udp(53, sport, other),
                      *(p.udp(53, sport, bad[:n]) for n in range(12))):
                p.send(f)
            p.names["a.test"] = "10.9.0.3"
            return p.dns_answer(question)

        p.names["a.test"] = evil
        assert "10.9.0.3: " in v.cmd("ping a.test -n 1", 30)
        assert not any(ip("6.6.6.6") in f for f in p.frames)

        # No id and no port comes twice in a row, or one after the other.
        p.names["a.test"] = "10.9.0.3"
        for _ in range(8):
            v.cmd("ping a.test -n 1", 30)
        asked = [struct.unpack(">H", f[34:36]) + struct.unpack(">H", f[42:44])
                 for f in p.frames if f[23] == 17 and f[36:38] == b"\0\x35"]
        assert len(asked) >= 9
        for k in range(2):
            steps = {abs(a[k] - b[k]) for a, b in zip(asked, asked[1:])}
            assert len(steps) > 6 and len(steps & {0, 1}) < 2, asked

        p.names["a.test"] = lambda question: None
        n = len(p.frames)
        assert "no name server answers" in v.cmd("ping a.test", 30)
        assert len(p.frames) == n + 2
        assert "used" in v.cmd("heap")


# ---- TCP, one segment after the other --------------------------------------


def start(p, v, steps, port=9, **more):
    """Run test/tcp.elf until it is connected."""
    p.listen(port)
    v.mark = len(v.out)
    n = len([1 for _, ours in p.streams if ours == port])
    v.send(f"test/tcp.elf 10.9.0.1 {port} {steps}\r")
    t = p.accept(port, skip=n).handshake(**more)
    v.expect("connected\r\n")
    return t


def test_connecting(image):
    with machine(image) as (p, v):
        assert v.cmd("net", 30)
        before = used(v)
        p.listen(9)

        # An answer to somebody else's question first, then a refusal.
        v.mark = len(v.out)
        v.send("test/tcp.elf 10.9.0.1 9\r")
        t = p.accept(9)
        s = t.expect(SYN, win=32768, options=b"\2\4\5\xb4")
        t.ack = s.seq + 1
        t.send(SYN | ACK, ack=s.seq + 77, seq=5)
        assert t.expect(RST).seq == (s.seq + 77) % 2 ** 32
        t.send(ACK, seq=5)
        t.send(RST, seq=5)              # it doesn't confirm our SYN
        t.expect(SYN, seq=s.seq)
        t.send(RST | ACK, seq=5)
        v.expect("tcp: connection refused", 20)
        v.expect(PROMPT)

        # Both call at the same moment.
        p.streams.clear()
        v.send("test/tcp.elf 10.9.0.1 9 a\r")
        t = p.accept(9)
        s = t.expect(SYN)
        t.send(SYN, ack=0)
        t.expect(SYN | ACK, seq=s.seq, ack=t.seq)
        t.ack = s.seq + 1
        t.send(ACK)
        v.expect("connected")
        t.send(ACK | FIN, b"hi")
        v.expect(total(b"hi") + "end")
        t.expect(ACK | FIN)
        t.send(ACK)
        v.expect(PROMPT)

        # Nobody there: asks again and again, and not for too long.
        p.streams.clear()
        v.send("test/tcp.elf 10.9.0.1 9\r")
        v.expect("tcp: no answer", 60)
        v.expect(PROMPT)
        asked = p.accept(9).all
        assert len(asked) == 4 and len({s.seq for s in asked}) == 1, asked

        # Ctrl-C at any time. Whoever answers later is told.
        p.streams.clear()
        v.send("test/tcp.elf 10.9.0.1 9\r")
        t = p.accept(9)
        s = t.expect(SYN)
        v.send("\x03")
        v.expect("^C")
        t.ack = s.seq + 1
        t.send(SYN | ACK)
        assert t.expect(RST).seq == (s.seq + 1) % 2 ** 32
        v.expect(PROMPT)
        assert "can't be reached" in v.cmd("test/tcp.elf 10.9.0.255 9")
        assert "can't be reached" in v.cmd("test/tcp.elf 127.0.0.1 9")
        assert "can't be reached" in v.cmd("test/tcp.elf 10.9.0.1 0")
        nothing_leaked(v, before)


def test_connecting_without_waiting(image):
    """The program gets its descriptor before anybody has answered."""
    with machine(image) as (p, v):
        assert v.cmd("net", 30)
        before = used(v)
        p.listen(9)
        calls = 0

        def begin(steps):
            nonlocal calls
            v.mark = len(v.out)
            v.send(f"test/tcp.elf begin 10.9.0.1 9 {steps}\r")
            v.expect("begun")
            calls += 1
            return p.accept(9, skip=calls - 1)

        # It can be written to as soon as it is there, but not before that.
        t = begin("o0 p0 k o3000 p0 w10 r9 c")
        v.expect("not yet\nnothing\n".replace("\n", "\r\n"))
        t.handshake()
        v.send(" ")
        v.expect("open\r\nnothing\r\nwrote 10")
        assert t.data(10) == pattern(10)
        t.send(ACK | FIN, b"hi")
        v.expect("read 2: hi")
        t.expect(ACK | FIN)
        t.send(ACK)
        v.expect(PROMPT)

        # Who writes or reads all the same waits until then.
        t = begin("w10 c")
        s = t.expect(SYN)
        t.expect(SYN, seq=s.seq)        # and nothing else goes out meanwhile
        t.got.insert(0, s)
        t.handshake()
        assert t.data(10) == pattern(10)
        t.expect(ACK | FIN)
        t.send(ACK | FIN)
        v.expect(PROMPT)
        t = begin("r9 c")
        t.handshake()
        t.send(ACK, b"hello")
        v.expect("read 5: hello")
        t.expect(ACK | FIN)
        t.send(ACK | FIN)
        v.expect(PROMPT)

        # Both of them say why it has failed.
        t = begin("o3000 p0 r9 w9 c")
        t.ack = t.expect(SYN).seq + 1
        t.send(RST | ACK)
        v.expect("open\r\nready\r\nread: connection refused\r\n"
                 "write: connection refused\r\nclosed 0")
        v.expect(PROMPT)

        # Both call at the same moment.
        t = begin("o3000 w3 c")
        s = t.expect(SYN)
        t.send(SYN, ack=0)
        t.expect(SYN | ACK, seq=s.seq, ack=t.seq)
        assert "open" not in v.tail(8)
        t.ack = s.seq + 1
        t.send(ACK)
        v.expect("open")
        assert t.data(3) == pattern(3)
        t.expect(ACK | FIN)
        t.send(ACK | FIN)
        v.expect(PROMPT)

        # Closed, ended or stopped too early. Whoever answers later is told.
        for steps in "c k", "k", "r9":
            t = begin(steps)
            s = t.expect(SYN)
            v.send("\x03" if steps == "r9" else " ")
            v.expect(PROMPT)
            t.ack = s.seq + 1
            t.send(SYN | ACK)
            assert t.expect(RST).seq == (s.seq + 1) % 2 ** 32
        # The same between their call and their answer to ours.
        t = begin("k c")
        t.expect(SYN)
        t.send(SYN, ack=0)
        t.expect(SYN | ACK)
        v.send(" ")
        t.expect(RST | ACK)
        v.expect(PROMPT)
        nothing_leaked(v, before)


def test_as_many_connections_as_a_program_can_have(image):
    """It can wait for each of them, and one more is refused."""
    with machine(image) as (p, v):
        assert v.cmd("net", 30)
        before = used(v)
        p.listen(9)
        v.mark = len(v.out)
        v.send("test/tcp.elf begin 10.9.0.1 9" + 12 * " b" + " o3000 w10 k\r")
        v.expect(12 * "begun\r\n" + "out of memory, or too many connections")
        streams = [p.accept(9, skip=i).handshake() for i in range(12)]
        v.expect("open\r\nwrote 10")

        # It has written to the one it began last. That isn't always the last to
        # call: the first packets can be lost, as it doesn't know our MAC yet.
        def writers():
            return [t for t in streams if any(s.data for s in t.all)]
        v.wait_for(writers)
        t, = writers()
        assert t.data(10) == pattern(10)
        v.send(" ")
        for t in streams:
            t.expect(ACK | FIN)
            t.send(ACK | FIN)
        v.expect(PROMPT)
        nothing_leaked(v, before)


def test_numbers_are_hard_to_guess(image):
    with machine(image) as (p, v):
        p.listen(9)
        found = []
        for i in range(8):
            v.mark = len(v.out)
            v.send("test/tcp.elf 10.9.0.1 9\r")
            t = p.accept(9, skip=i)
            s = t.expect(SYN)
            found.append((s.seq, s.sport))
            t.ack = s.seq + 1
            t.send(RST | ACK)
            v.expect("refused")
            v.expect(PROMPT)
        seqs = sorted(s for s, _ in found)
        assert all(b - a > 1000 for a, b in zip(seqs, seqs[1:])), found
        ports = [port for _, port in found]
        assert len(set(ports)) >= 7, found      # by chance one may repeat
        assert sum(abs(a - b) < 2 for a, b in zip(ports, ports[1:])) < 2


def first_numbers(p, port, n=1):
    """Call the guest's port 7 n times from the same port, up to 20 times in a
    row, and hang up at once. Returns the first numbers of its answers."""
    before = len(p.frames)
    p.ping_guest(77, 1)                 # then it knows our address
    echo_reply(p, 1, before)
    t, found = p.connect(7, port), []
    while len(found) < n:
        some = min(20, n - len(found))
        for _ in range(some):
            t.send(SYN)
            t.send(RST)
        found += [t.expect(SYN | ACK).seq for _ in range(some)]
    return found


def test_the_same_ports_again(image):
    """The numbers of a new connection come after those of the last one with
    the same ports, or the other side would take it for that one."""
    with machine(image) as (p, v):
        v.send("test/tcp.elf listen 7 c\r")
        v.expect("listening", 30)

        same = first_numbers(p, 40001, 3000)
        steps = [seq_diff(b, a) for a, b in zip(same, same[1:])]
        assert min(steps) > 0, [s for s in steps if s <= 0]
        others = [first_numbers(p, 41000 + i)[0] for i in range(12)]
        steps = [(b - a) % 2 ** 32 for a, b in zip(others, others[1:])]
        assert max(steps) > 2 ** 31, others     # these are unrelated


def test_numbers_have_a_secret(image):
    """Two starts, and the same ports. Without a secret only the time would be
    another one, and everybody could compute the numbers."""
    def numbers():
        with machine(image) as (p, v):
            v.send("test/tcp.elf listen 7 c\r")
            v.expect("listening", 30)
            return [first_numbers(p, 40001 + i)[0] for i in range(8)]

    steps = [seq_diff(b, a) for a, b in zip(numbers(), numbers())]
    # That is 8 seconds.
    assert any(abs(seq_diff(s, steps[0])) > 2 ** 27 for s in steps), steps


def test_the_card_says_when_a_packet_comes(image):
    """The network's task looks by itself in every tick, too. But if that were
    all, each packet would be handled at the same point between two ticks.
    TCP's first numbers tell the time: 16 for each microsecond."""
    r = random.Random(7)
    for card in "e1000", "rtl8139":
        with machine(image, card=card) as (p, v):
            v.send("test/tcp.elf listen 7 c\r")
            v.expect("listening", 30)
            found = []
            for _ in range(40):
                time.sleep(r.random() * 0.01)
                found += first_numbers(p, 40001)
            points = [(n - found[0]) % 2 ** 32 // 16 % 10000 for n in found]
            assert sum(2500 < us < 7500 for us in points) > 5, (card, points)


def test_waiting_ends_when_something_comes(image):
    """And not only when the time is over, which here is half a minute."""
    with machine(image) as (p, v):
        t = start(p, v, "p3000")
        time.sleep(0.3)
        t.send(ACK, b"hi")
        v.expect("ready", 15)


def test_data_in_any_order(image):
    """Early, late, double, overlapping, and with things that can't be."""
    data = bytes(random.Random(5).randbytes(20000))
    with machine(image) as (p, v):
        v.cmd("net", 30)
        before = used(v)
        t = start(p, v, "a")
        first = t.seq

        def piece(a, b, flags=ACK, **more):
            t.send(flags, data[a:b], seq=first + a, **more)

        def confirmed(n):
            t.expect(ACK, ack=(first + n) % 2 ** 32)

        piece(1000, 2000)
        confirmed(0)
        piece(3000, 4000)
        confirmed(0)
        piece(0, 500)
        confirmed(500)
        piece(200, 1100)                # closes the first gap
        confirmed(2000)
        piece(100, 300)                 # old
        confirmed(2000)
        piece(1900, 3100)               # part old, part new, part known
        confirmed(4000)

        # More gaps than it remembers. They all are filled in the end.
        for k in range(5000, 19000, 1000):
            piece(k, k + 500)
            confirmed(4000)
        for f in (p.tcp(9, t.guest_port, first + 4000, t.ack + 5, ACK, b"evil"),
                  p.tcp(9, t.guest_port, first + 4000, t.ack, 0, b"evil"),
                  p.tcp(9, t.guest_port, first + 4000 + 40000, t.ack, ACK,
                        b"evil"),
                  p.tcp(9, t.guest_port, first - 5, t.ack, ACK, b"evil"),
                  p.tcp(8, t.guest_port, first + 4000, t.ack, ACK, b"evil")):
            p.send(f)
        # The end before what is missing, and something after the end.
        piece(20000, 20000, ACK | FIN)
        t.send(ACK, b"after the end", seq=first + 20000)
        for k in range(4000, 20000, 1000):
            piece(k, k + 1000)
        confirmed(20001)
        v.expect(total(data) + "end")
        t.expect(ACK | FIN)
        t.send(ACK, seq=first + 20001)
        v.expect(PROMPT)
        nothing_leaked(v, before)


def test_closing(image):
    with machine(image) as (p, v):
        v.cmd("net", 30)
        before = used(v)

        # We end it first. They still send something, which goes nowhere.
        t = start(p, v, "w10 c s1")
        assert t.data(10) == pattern(10)
        t.expect(ACK | FIN)
        v.expect("closed 0")
        v.expect(PROMPT)
        t.send(ACK)
        t.send(ACK | FIN)
        t.expect(ACK, ack=t.seq)
        t.send(ACK | FIN, seq=t.seq - 1)        # our answer was lost
        t.expect(ACK, ack=t.seq)

        # Both at the same moment.
        t = start(p, v, "c")
        fin = t.expect(ACK | FIN)
        t.send(ACK | FIN, ack=fin.seq)
        t.expect(ACK, ack=t.seq)
        v.expect(PROMPT)
        t.send(ACK)

        # They end it first; the program goes on writing.
        t = start(p, v, "a w3000 s30 c")
        t.send(ACK | FIN, b"bye")
        v.expect(total(b"bye") + "end")
        assert t.data(3000) == pattern(3000)
        v.expect("closed 0")
        fin = t.expect(ACK | FIN)
        again = t.expect(ACK | FIN, seq=fin.seq)        # we didn't answer
        t.send(ACK)
        v.expect(PROMPT)
        t.send(ACK)                                     # it's forgotten
        t.expect(RST)

        # A reset after their end doesn't take away what came before it.
        t = start(p, v, "k r9 r9 w9")
        t.send(ACK | FIN, b"all")
        t.expect(ACK, ack=t.seq)
        t.send(RST)
        n = len(p.frames)
        p.ping_guest(77, 1)             # so it has seen that before
        echo_reply(p, 1, n)
        v.send(" ")
        v.expect("read 3: all")
        v.expect("read 0: ")
        v.expect("write: connection broken")
        v.expect(PROMPT)

        # They leave when we do, but without a word about it. While they
        # only confirm our end, the connection takes no memory.
        t = start(p, v, "c")
        fin = t.expect(ACK | FIN)
        v.expect(PROMPT)
        t.send(ACK)
        nothing_leaked(v, before)
        t.send(ACK, b"more", ack=fin.seq + 1)
        t.expect(RST | ACK)

        # Not everything was read: they have to know.
        t = start(p, v, "p500 r3 c")
        t.send(ACK, b"abcdef")
        v.expect("read 3: abc")
        t.expect(RST | ACK)
        v.expect(PROMPT)
        nothing_leaked(v, before)


def test_a_connection_breaks(image):
    with machine(image) as (p, v):
        v.cmd("net", 30)
        before = used(v)

        # What came before the end can still be read. Then writing fails.
        t = start(p, v, "k r9 r9 w9 r9 c")
        t.send(ACK, b"hello")
        t.send(RST | ACK)
        n = len(p.frames)
        p.ping_guest(77, 1)             # so it has seen those before
        echo_reply(p, 1, n)
        v.send(" ")
        v.expect("read 5: hello")
        v.expect("read: connection broken")
        v.expect("write: connection broken")
        v.expect("read: connection broken")
        v.expect("closed 0")
        v.expect(PROMPT)

        # Somebody who only guesses numbers can't do that.
        t = start(p, v, "r9 r9 a")
        t.send(RST, seq=t.seq + 100)
        t.expect(ACK, ack=t.seq)
        t.send(RST, seq=t.seq - 1)
        t.send(RST, seq=t.seq + 100000)
        time.sleep(0.05)
        t.send(SYN, seq=t.seq + 5)
        t.expect(ACK, ack=t.seq)
        time.sleep(0.05)
        t.send(SYN | ACK, seq=t.seq)
        t.expect(ACK, ack=t.seq)
        t.send(ACK, b"alive")
        v.expect("read 5: alive")

        # The program is stopped.
        v.send("\x03")
        t.expect(RST | ACK)
        v.expect("^C")
        v.expect(PROMPT)

        # In each state of closing.
        for state in ("FIN_WAIT_1", "FIN_WAIT_2", "CLOSING", "LAST_ACK"):
            t = start(p, v, "a c" if state == "LAST_ACK" else "c")
            if state == "LAST_ACK":
                t.send(ACK | FIN)
            fin = t.expect(ACK | FIN)
            if state == "FIN_WAIT_2":
                t.send(ACK)
            elif state == "CLOSING":
                t.send(ACK | FIN, ack=fin.seq)
                t.expect(ACK, ack=t.seq)
            t.send(RST)
            v.expect(PROMPT)
            t.send(ACK)
            t.expect(RST)               # so it is gone
        nothing_leaked(v, before)


def test_windows(image):
    data = bytes(random.Random(6).randbytes(40000))
    with machine(image) as (p, v):
        # The program doesn't read: it takes 32 KiB and no more.
        t = start(p, v, "k r1 k r1 a")
        for k in range(0, 32768, 1024):
            t.send(ACK, data[k:k + 1024])
        s = t.expect(ACK, ack=t.seq)
        assert s.win == 0, s
        t.send(ACK, data[32768:32769], seq=t.seq)
        t.expect(ACK, ack=t.seq, win=0)
        # Room for one byte isn't worth a packet, so there still is none.
        v.send(" ")
        v.expect("read 1: ")
        t.send(ACK, seq=t.seq - 1)
        assert t.expect(ACK, ack=t.seq).win == 0
        v.send(" ")
        s = t.expect(ACK, ack=t.seq)
        assert s.win == 32768, s
        for k in range(32768, 40000, 1024):
            t.send(ACK, data[k:k + 1024])
        t.send(ACK | FIN)
        v.expect(total(data[2:]) + "end")
        t.expect(ACK | FIN)
        t.send(ACK)
        v.expect(PROMPT)

        # And we don't read. It asks from time to time, with one byte.
        t = start(p, v, "w9000", win=1000)
        s = t.expect(ACK)
        assert len(s.data) == 1000
        t.send(ACK, win=0)
        s = t.expect(ACK, seq=t.ack)
        assert len(s.data) == 1
        t.ack = s.seq                   # no, not even that one
        t.send(ACK, win=0)
        s = t.expect(ACK, seq=t.ack)
        assert len(s.data) == 1
        t.ack = s.seq
        t.send(ACK, win=65535)
        assert t.data(8000) == pattern(9000)[1000:]
        t.expect(ACK | FIN)
        t.send(ACK | FIN)
        v.expect(PROMPT)

        # What gets lost just before they have no room is sent again when
        # they have, although there is nothing else to send.
        t = start(p, v, "w2000 a")
        assert len(t.expect(ACK).data) == 1460
        lost = t.expect(ACK)
        t.ack = lost.seq
        t.send(ACK, win=0)
        t.send(ACK)
        assert t.expect(ACK, seq=t.ack).data == lost.data
        t.send(RST | ACK)
        v.expect(PROMPT)


def test_what_gets_lost_is_sent_again(image):
    """Also when the program doesn't care any more, and others compute."""
    with machine(image) as (p, v):
        v.cmd("net", 30)
        v.spin()
        t = start(p, v, "w5000 x")
        v.expect("computing")
        assert len(t.data(1460)) == 1460
        # And then we only listen.
        base, times = t.ack, []
        while len(times) < 5:
            t.expect(ACK, seq=base)
            times.append(time.time())
        gaps = [b - a for a, b in zip(times, times[1:])]
        assert gaps[3] > gaps[0] * 2, gaps              # longer and longer
        t.ack = base
        assert t.data(5000 - 1460) == pattern(5000)[1460:]

        # Three times the same answer: one is missing. It is sent again at
        # once, before the answer to what comes after them.
        v.send("\x03")
        v.expect(PROMPT)
        t = start(p, v, "w9000")
        got = {}
        while sum(map(len, got.values())) < 9000:
            s = t.expect(ACK)
            got[s.seq] = s.data
        t.ack = min(got, key=lambda seq: seq_diff(seq, s.seq))
        n = len(p.frames)
        for _ in range(3):
            t.send(ACK)
        p.ping_guest(77, 1)
        echo_reply(p, 1, n)
        assert t.expect(seq=t.ack, timeout=0.1).data == pattern(1460)
        # And then all of it is confirmed at once.
        t.ack = (t.ack + 9000 - 1460) % 2 ** 32
        t.send(ACK)
        t.expect(ACK | FIN)
        t.send(ACK | FIN)
        v.expect(PROMPT)


def test_tiny_segments_are_not_accepted_for_long(image):
    with machine(image) as (p, v):
        t = start(p, v, "w1000", options=b"\2\4\0\1")
        s = t.expect(ACK)
        assert len(s.data) == 88, s
        t.send(RST | ACK)
        v.expect(PROMPT)
        # Options that are no options, and one that says nothing.
        for options in (b"\2\0\0\0", b"\2\xff\5\xb4", b"\1\1\1\2", b"\0" * 40):
            t = start(p, v, "w1000", options=options)
            assert len(t.expect(ACK).data) == 536
            t.send(RST | ACK)
            v.expect(PROMPT)


def test_silence_ends_it(image):
    """Somebody pulls the plug. But one who says now and then that he has
    no room yet isn't silent, and gets the rest in the end."""
    with machine(image) as (p, v):
        full = start(p, v, "w9000 a &", port=10, win=1000)
        assert len(full.expect(ACK).data) == 1000
        full.send(ACK, win=0)
        began = time.time()

        def answer_probes(until):
            while not until():
                if full.got:
                    s = full.expect(ACK, seq=full.ack)
                    full.ack = s.seq            # we don't take that byte
                    full.send(ACK, win=0)
                time.sleep(0.05)

        t = start(p, v, "w100 a")
        answer_probes(lambda: b"0 bytes, sum 0, no answer" in v.out or
                      time.time() > began + 200)
        v.expect("0 bytes, sum 0, no answer")
        t.expect(RST | ACK)
        v.expect(PROMPT)
        answer_probes(lambda: time.time() > began + 70)
        full.send(ACK)
        assert full.data(8000) == pattern(9000)[1000:]


def test_listening(image):
    with machine(image) as (p, v):
        v.cmd("net", 30)
        before = used(v)
        v.mark = len(v.out)
        t = p.connect(7)                # nobody listens there
        t.send(SYN)
        assert t.expect(RST | ACK).ack == t.seq
        v.send("test/tcp.elf listen 7 r9 w3 c n a c n r9 c\r")
        v.expect("listening")

        # Half a call, a call that ends at once, and a real one.
        half = p.connect(7)
        half.send(SYN)
        half.expect(SYN | ACK)
        half.expect(SYN | ACK, seq=half.ack - 1)        # it asks again
        gone = p.connect(7)
        gone.send(SYN)
        gone.handshake()
        time.sleep(0.05)
        t = p.connect(7)
        t.send(SYN, options=b"\2\4\5\xb4")
        s = t.expect(SYN | ACK)
        t.send(SYN, seq=t.seq - 1)
        t.expect(SYN | ACK, seq=s.seq)
        t.send(ACK, b"hello")
        gone.send(ACK, b"first")
        v.expect("read 5: first")
        assert gone.data(3) == b"\0\1\2"
        v.expect("connected")
        t.send(ACK | FIN)
        v.expect("5 bytes, sum", 20)
        t.expect(ACK | FIN)
        t.send(ACK)

        # More of them than it lets wait. The newest is let in.
        callers = [p.connect(7) for _ in range(30)]
        for t in callers:
            t.send(SYN)
        t = callers[-1]
        t.handshake()
        t.send(ACK, b"me too")
        v.expect("read 6: me too")
        t.expect(ACK | FIN)
        t.send(ACK | FIN)
        v.expect(PROMPT)
        gone.expect(ACK | FIN)
        gone.send(ACK | FIN)
        t = p.connect(7)
        t.send(SYN)
        t.expect(RST | ACK)

        # Somebody who has hung up again isn't waited for.
        v.send("test/tcp.elf listen 7 k t n c\r")
        v.expect("listening")
        callers = [p.connect(7) for _ in range(3)]
        for t in callers:
            t.send(SYN)
            t.handshake()
            if t == callers[1]:
                t.send(RST)
                n = len(p.frames)
                p.ping_guest(77, 1)     # so it has seen that before
                echo_reply(p, 1, n)
                v.send(" ")
                v.expect("not ready")
        v.expect(PROMPT)
        for t in callers[0], callers[2]:
            t.expect(ACK | FIN)
            t.send(ACK | FIN)

        # We end one, and they use the same port again for the next.
        v.send("test/tcp.elf listen 7 c n w3 c\r")
        v.expect("listening")
        t = p.connect(7)
        t.send(SYN)
        t.handshake()
        t.expect(ACK | FIN)
        t.send(ACK | FIN)
        t.expect(ACK, ack=t.seq)
        t.send(SYN, seq=t.seq - 1000)           # that is from before
        t.expect(ACK, ack=t.seq)
        t.seq += 1000
        t.send(SYN)
        t.expect(SYN | ACK, ack=t.seq)
        t.send(ACK)
        assert t.data(3) == b"\0\1\2"
        t.expect(ACK | FIN)
        t.send(ACK | FIN)
        v.expect(PROMPT)
        nothing_leaked(v, before)


def test_two_ports_share_the_table(image):
    """Many calls to both from addresses that don't exist keep nobody out.
    And those who wait for the program don't need much memory."""
    with machine(image) as (p, v):
        def used():
            v.send("heap\r")            # the others print something, too
            n = v.expect("bytes, free").split()[-3]
            v.expect(PROMPT)
            return int(n)

        for port in 7, 8:
            v.send(f"test/tcp.elf listen {port} s30000 &\r")
            v.expect("listening", 30)
        p.ping_guest(77, 1)             # so it knows our address
        echo_reply(p, 1, 0)
        for i in range(60):
            p.send(p.tcp(5000, 7 + i % 2, i, 0, SYN, src=f"1.2.3.{i + 1}"))
        start(p, v, "c")
        v.expect(PROMPT)
        before = used()
        for i in range(16):
            t = p.connect(7 + i % 2)
            t.send(SYN)
            t.handshake()
        n = len(p.frames)
        p.ping_guest(77, 2)             # so it has seen the last one, too
        echo_reply(p, 2, n)
        # Only the two that have been taken have a buffer for each direction.
        assert used() - before < 20 * 32768


# What test/hog.elf opens until the kernel has no room left for the buffers of
# a connection. One program can't open enough for that, so hold_memory comes
# first and leaves it HOG_ROOM.
HOG_ROOM = 600
HOG = [131072, 65536, 32768]
TAKE_ALL = f"test/hog.elf {' '.join(map(str, HOG))}"


def files_for_hog(v):
    v.files_to_hold()
    for n in HOG:
        v.put(f"/{n}", bytes(n))


def test_no_memory_for_who_waits(image):
    """The last of them has to go then, or it might stay like that forever.
    But who is alone can wait until there is some."""
    with Peer() as p, VM(image, args=["-m", "8M", *p.args], fds=p.fds,
                         setup=files_for_hog) as v:
        def call():
            t = p.connect(7)
            t.send(SYN)
            return t.handshake()

        v.hold_memory(HOG_ROOM)
        v.send("test/tcp.elf listen 7 k t t c t r9 &\r")
        pid = re.search(r"\[(\d+)\]", v.expect("listening", 30))[1]
        call()
        v.expect("connected")
        first, second, third = call(), call(), call()
        v.send(TAKE_ALL + " < hello.txt &\r")
        v.expect("full", 60)
        v.send(f"fg {pid}\r")
        v.expect(f"fg {pid}\x1b[?2004l")
        v.send("\r")
        v.expect("go on\r\nconnected\r\n"
                 "out of memory, or too many connections\r\n"
                 "closed 0\r\nconnected\r\n")
        third.expect(RST | ACK)
        second.send(ACK, b"fine")
        v.expect("read 4: fine")
        first.expect(ACK | FIN)


def test_limits(image):
    with machine(image) as (p, v):
        v.cmd("net", 30)
        before = used(v)
        # Everybody leaves without a word from the other side. Of 48 such
        # connections the oldest is forgotten when there is a new one.
        for i in range(56):
            start(p, v, "c")
            v.expect(PROMPT)
        t = start(p, v, "a")
        t.send(ACK | FIN, b"fine")
        v.expect(total(b"fine") + "end")
        v.expect(PROMPT)
        assert int(used(v)) > int(before) + 20 * 32768
        for c in p.streams.values():
            c.send(RST, seq=c.seq)
        nothing_leaked(v, before)

        v.send("test/tcp.elf listen 7 &\r")
        v.expect("listening")
        v.send("test/tcp.elf listen 7\r")
        v.expect("port is in use\r\nexit code 1\r\n")
        v.expect(PROMPT)
        assert "tcp: failed" in v.cmd("test/tcp.elf listen 0")
        assert "tcp: failed" in v.cmd("test/tcp.elf listen 65536")
        assert "can't be reached" in v.cmd("test/tcp.elf 10.9.0.1 65537")

        # Four can wait for a ping, and be stopped while they do.
        p.ping = False
        v.cmd("kill " + re.search(r"(\d+) .*tcp", v.cmd("ps")).group(1))
        for i in range(4):
            v.cmd(f"ping 10.9.0.1 -n 100 > said{i} &")
        assert "too many" in v.cmd("ping 10.9.0.1 -n 1")
        for pid in re.findall(r"(\d+) .*ping", v.cmd("ps")):
            v.cmd("kill " + pid)
        p.ping = True
        assert "1 of 1" in v.cmd("ping 10.9.0.1 -n 1")


def test_another_device_on_the_same_interrupt(image):
    """It asks for attention all the time, and nobody knows it."""
    with Peer() as p, tempfile.TemporaryDirectory(prefix="octo-") as d:
        args = [a.replace("e1000,", "e1000,addr=3,") for a in p.args]
        with VM(image, args=[*args, "-device", "e1000,addr=7,id=other",
                             "-gdb", f"unix:{d}/gdb,server=on,wait=off"],
                fds=p.fds) as v:
            assert "1 of 1" in v.cmd("ping 10.9.0.1 -n 1", 30)
            irqs = re.findall(r"IRQ (\d+), pin A", v.monitor("info pci"))
            assert len(irqs) >= 2 and irqs[-1] == irqs[-2], irqs
            at = int(re.findall(r"32 bit memory at 0x(\w+)",
                                v.monitor("info pci"))[-2], 16)

            # Tell that card to interrupt for a reason that stays. QEMU's
            # debugger can write to its registers.
            with socket.socket(socket.AF_UNIX) as gdb:
                gdb.settimeout(10)
                gdb.connect(d + "/gdb")
                for command in ("Qqemu.PhyMemMode:1", f"M{at + 0xD0:x},4:"
                                "04000000", f"M{at + 0xC8:x},4:04000000"):
                    code = sum(command.encode()) % 256
                    gdb.sendall(f"${command}#{code:02x}".encode())
                    said = b""
                    while not said.endswith(b"$OK#9a"):
                        part = gdb.recv(100)
                        assert part, said
                        said += part
                    gdb.sendall(b"+")
                gdb.sendall(b"+$D#44")
                gdb.recv(100)
            assert v.cmd("echo alive") == "alive\n"
            assert "3 of 3" in v.cmd("ping 10.9.0.1 -n 3", 30)


# ---- much of it ------------------------------------------------------------


def page(body, head=b"", version=b"1.0"):
    return b"HTTP/" + version + b" 200 OK\r\n" + head + b"\r\n" + body


def test_download_on_a_bad_line(image):
    """And with both kinds of cards."""
    big = random.Random(1).randbytes(1 << 20)
    for card, name in (("e1000", "Intel 82540EM"),
                       ("rtl8139", "Realtek RTL8139")):
        with machine(image, card=card) as (p, v):
            p.servers[80] = Stream.server(lambda request: page(big))
            assert name in v.cmd("net", 30)
            before = used(v)
            took = time.time()
            assert "1048576 bytes saved" in \
                v.cmd("fetch 10.9.0.1/x good.bin", 120)
            took = time.time() - took
            assert took < 40, took          # on a busy computer

            r = random.Random(2)
            p.lose = lambda frame: r.random() < 0.02
            p.wire = bad_wire(3, lose=0.02, double=0.03, swap=0.05,
                              damage=0.01)
            assert "1048576 bytes saved" in \
                v.cmd("fetch 10.9.0.1/x bad.bin", 120)
            p.lose, p.wire = lambda frame: False, lambda frame: [frame]
            nothing_leaked(v, before)
            v.poweroff()
            assert v.disk_file("/GOOD.BIN") == big
            assert v.disk_file("/BAD.BIN") == big


def test_upload_on_a_bad_line(image):
    with machine(image) as (p, v):
        v.cmd("net", 30)
        r = random.Random(4)
        p.lose = lambda frame: r.random() < 0.03
        p.wire = bad_wire(5, lose=0.03, double=0.03, swap=0.05, damage=0.01)
        p.servers[9] = Stream.server(
            lambda request: b"thanks",
            complete=lambda self, request: len(request) >= 200000)
        out = v.cmd("test/tcp.elf 10.9.0.1 9 w200000 a", 120)
        assert "wrote 200000\n" + total(b"thanks") + "end\n" in out
        s, = p.streams.values()
        p.lose, p.wire = lambda frame: False, lambda frame: [frame]
        s.join(20)
        assert s.request == pattern(200000)


def flood(image, card):
    """More packets than the system can look at, from two programs that do
    nothing else, while one in OctoOS computes."""
    with machine(image, card=card) as (p, v):
        v.cmd("net", 30)
        v.spin()
        # Large, and its checksum is only found to be wrong at the end.
        frame = p.ipv4(1, bytes([8, 0]) + bytes(1478))
        senders = []
        try:
            for _ in range(2):
                senders.append(subprocess.Popen(
                    [sys.executable, "-c", "import socket, sys\n"
                     "s = socket.socket(fileno=int(sys.argv[1]))\n"
                     "frame = sys.stdin.buffer.read()\n"
                     "while True: s.send(frame)", str(p.sock.fileno())],
                    stdin=subprocess.PIPE, pass_fds=(p.sock.fileno(),)))
                senders[-1].stdin.write(frame)
                senders[-1].stdin.close()
            v.wait_for(lambda: int(re.search(
                r"(\d+) bad", v.cmd("net", 60)).group(1)) > 1000, 60)
            for _ in range(5):
                assert v.cmd("echo alive", 30) == "alive\n"
            assert "700 lines" in v.cmd("wc lorem.txt", 60)
        finally:
            for s in senders:
                s.kill()
                s.wait()
        assert "1 of 1" in v.cmd("ping 10.9.0.1 -n 1", 60)


def test_a_flood_does_not_stop_the_system(image):
    flood(image, "e1000")


def test_a_flood_with_the_other_card(image):
    flood(image, "rtl8139")


# ---- nonsense --------------------------------------------------------------


def fix_checksums(frame):
    """Make the checksums right again, so that more of it is looked at."""
    f = bytearray(frame)
    if len(f) < 34 or f[12:14] != b"\x08\0":
        return frame
    size = (f[14] & 15) * 4
    f[24:26] = bytes(2)
    f[24:26] = struct.pack(">H", checksum(bytes(f[14:14 + size])))
    end = min(14 + struct.unpack(">H", f[16:18])[0], len(f))
    data = 14 + size
    at = {1: 2, 6: 16, 17: 6}.get(f[23])
    if at is None or end < data + at + 2:
        return bytes(f)
    f[data + at:data + at + 2] = bytes(2)
    pseudo = b"" if f[23] == 1 else bytes(f[26:34]) + \
        struct.pack(">HH", f[23], end - data)
    f[data + at:data + at + 2] = struct.pack(
        ">H", checksum(pseudo + bytes(f[data:end])))
    return bytes(f)


def spoil(r, frame):
    """Change something in a frame, but leave our addresses alone, mostly."""
    f = bytearray(frame)
    for _ in range(r.choice((0, 1, 1, 1, 2, 3, 8))):
        at = r.randrange(0 if r.random() < 0.05 else 14, len(f))
        if 26 <= at < 34 and r.random() < 0.9:
            continue
        kind = r.randrange(4)
        if kind == 0:
            f[at] = r.choice((0, 1, 0x7F, 0x80, 0xFF, r.randrange(256)))
        elif kind == 1:
            f[at] ^= 1 << r.randrange(8)
        elif kind == 2:
            f[at:at + 2] = struct.pack(">H", r.choice(
                (0, 1, 2, 3, 4, 7, 8, 0x7FFF, 0x8000, 0xFFFF)))[:len(f) - at]
        else:
            f[at] = (f[at] + r.choice((-1, 1))) % 256
    if r.random() < 0.2:
        f = f[:r.randrange(len(f) + 1)]
    elif r.random() < 0.1:
        f += r.randbytes(r.choice((1, 4, 100, 1400, 9000, 60000)))
    return fix_checksums(bytes(f)) if r.random() < 0.7 else bytes(f)


def nonsense(p, r, connections):
    """An endless mixture of all that could arrive, right and wrong."""
    ping = struct.pack(">BBHHH", 8, 0, 0, 1, 1) + b"0123456789"
    while True:
        ours = [p.arp_reply("10.9.0.1"), p.arp_reply("10.9.0.7", op=1),
                fix_checksums(p.ipv4(1, ping)),
                fix_checksums(p.ipv4(1, ping, options=b"\7\7\4" + bytes(5))),
                fix_checksums(p.ipv4(1, bytes([3, r.randrange(16)]) +
                                     bytes(6) + r.choice(p.frames)[14:60])),
                p.udp(67, 68, p.dhcp_answer(bytes(300), kind=5)),
                p.udp(53, r.randrange(49152, 65536), r.randbytes(40))]
        for t in connections:
            for _ in range(4):
                flags = r.choice((ACK,) * 20 + (SYN, SYN | ACK, RST, 0, 31,
                                                RST | ACK, ACK | FIN))
                near = r.choice((0, 0, 1, -1, r.randrange(-70000, 70000)))
                if flags & RST and r.random() < 0.8:
                    near = near or 1    # or nothing would live for long
                back = r.choice((0, 0, 0, 1, r.randrange(-70000, 70000)))
                ours.append(p.tcp(
                    t.port, t.guest_port, t.seq + near, t.ack + back, flags,
                    r.randbytes(r.choice((0, 0, 1, 10, 536, 1460))),
                    win=r.choice((0, 1, 100, 65535)),
                    options=r.choice((b"", b"\2\4\5\xb4", b"\2\4\0\0",
                                      b"\1\1\1\0", b"\3\3\x0e\0",
                                      r.randbytes(40)))))
        for frame in ours:
            yield spoil(r, frame)


def test_nonsense(image, seed=1, rounds=8, count=2000, card="e1000"):
    """Many thousands of packets that are more or less wrong."""
    r = random.Random(seed)
    with machine(image, card=card) as (p, v):
        v.cmd("net", 30)
        before = used(v)
        p.servers[80] = Stream.server(lambda request: page(b"fine\n"))

        for round in range(rounds):
            # Connections in several states: one is read, one written, one
            # not looked at, one half open, and one comes in.
            t = [start(p, v, "a &", 9), start(p, v, "w99999999 &", 10),
                 start(p, v, "s999999 &", 11)]
            p.listen(12)
            v.send("test/tcp.elf 10.9.0.1 12 &\r")
            t.append(p.accept(12, skip=round))
            v.send(f"test/tcp.elf listen {20 + round} a c n a &\r")
            v.expect("listening")
            for flags in (SYN, SYN, ACK):
                t.append(p.connect(20 + round))
                t[-1].send(flags)
            packets = nonsense(p, r, t)
            for i in range(count):
                p.send(next(packets))
                if i % 200 == 199:
                    # Everything up to here has been dealt with after this.
                    # It may get lost if the card was too busy.
                    n, answered = len(p.frames), None
                    for _ in range(20):
                        try:
                            p.ping_guest(77, i)
                            answered = echo_reply(p, i, n, timeout=2)
                            break
                        except Timeout:
                            pass
                    assert answered, v.tail()
                    for c in t:         # follow them where they are now
                        c.got.clear()
                        for s in c.all[-1:]:
                            c.seq, c.ack = s.ack, s.seq + len(s.data)
            # The shell shows its prompt again if one of them has said
            # something, so that isn't the end of a command.
            v.send("echo alive\r")
            v.expect("\nalive\r\n", 30)
            for c in t:
                c.over = True
            v.send("ps\r")
            for pid in re.findall(r"(\d+) +\w+ +test/tcp",
                                  v.expect("free frames", 30)):
                v.cmd("kill " + pid, 30)
            v.send("echo all gone\r")
            v.expect("\nall gone\r\n", 30)
            v.expect(PROMPT)
            assert b"PANIC" not in v.out and b"killed at" not in v.out
        nothing_leaked(v, before)
        assert v.cmd("fetch 10.9.0.1/", 30) == "fine\n"


def test_nonsense_for_the_other_card(image):
    test_nonsense(image, seed=4, rounds=3, card="rtl8139")


def test_nonsense_from_the_dhcp_server(image, seed=2):
    r = random.Random(seed)
    with machine(image, dhcp=False) as (p, v):
        for round in range(4):
            n = len(p.frames)
            v.mark = len(v.out)
            v.send("net\r")
            for kind in (1, 3):
                q = p.wait(lambda f: p.dhcp_type(f) == kind and f, start=n)
                good = p.udp(67, 68, p.dhcp_answer(
                    q[42:], _6=r.randbytes(16), _99=r.randbytes(100)))
                for _ in range(300):
                    p.send(spoil(r, good))
                for k in range(42 + 240, len(good)):    # each option cut off
                    p.send(fix_checksums(good[:k] + b"\xff" * (len(good) - k)))
                p.send(good)
            assert "card" in v.expect(PROMPT, 60)
            v.cmd("ping 10.9.0.77 -n 1", 30)
            assert v.cmd("echo alive") == "alive\n"
            v.poweroff()
            v.start()


def test_nonsense_from_the_name_server(image, seed=3):
    r = random.Random(seed)
    answer = (4, b"\xc0\x0c" + Peer.record(5, b"\5other\xc0\x12") +
              b"\5OTHER\4test\0" + Peer.record(16, b"\3hey") +
              b"\xc0\x0c" + Peer.record(2, b"\2ns\xc0\x12") +
              b"\xc0\x28" + Peer.record(1, ip("10.9.0.7")))
    with machine(image) as (p, v):
        v.cmd("net", 30)
        before = used(v)

        def spoiled(question):
            sport = struct.unpack(">H", p.frames[-1][34:36])[0]
            p.names["alias.test"] = answer
            good = p.udp(53, sport, p.dns_answer(question))
            p.names["alias.test"] = spoiled
            for _ in range(4):
                p.send(spoil(r, good))
            return None

        p.names["alias.test"] = spoiled
        for i in range(60):
            out = v.cmd("ping alias.test -n 1", 30)
            assert "answered" in out or \
                out.startswith("ping: alias.test: "), out
            assert "killed" not in out, out
        p.names["alias.test"] = answer
        assert "10.9.0.7: " in v.cmd("ping alias.test -n 1", 30)
        assert used(v) == before
