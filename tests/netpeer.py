"""The other end of the network cable: a small Ethernet, IP and TCP stack
that behaves as a test wants, however bad that is.

QEMU hands each frame over as one packet on a pair of sockets, so nothing
here can reach any real network.
"""

import queue
import random
import socket
import struct
import threading
import time
from collections import namedtuple

from octo import Timeout

GUEST_MAC = bytes.fromhex("525400123456")
PEER_MAC = bytes.fromhex("020000000001")
BROADCAST = b"\xff" * 6
FIN, SYN, RST, PSH, ACK = 1, 2, 4, 8, 16

Segment = namedtuple("Segment", "sport dport seq ack flags win options data")


def ip(text):
    return socket.inet_aton(text)


def checksum(data):
    if len(data) % 2:
        data += b"\0"
    total = sum(struct.unpack(f">{len(data) // 2}H", data))
    while total >> 16:
        total = (total & 0xFFFF) + (total >> 16)
    return total ^ 0xFFFF


def seq_diff(a, b):
    """a - b for numbers that wrap around."""
    return (a - b + 2 ** 31) % 2 ** 32 - 2 ** 31


class Peer:
    """Stands for everybody on the network. By default it answers ARP for
    all addresses but the guest's, DHCP, pings, and DNS for `names`."""

    IP, GUEST, MASK = "10.9.0.1", "10.9.0.2", "255.255.255.0"

    def __init__(self, arp=True, dhcp=True, ping=True, names=None,
                 lease=3600, card="e1000"):
        self.arp, self.dhcp, self.ping = arp, dhcp, ping
        self.names = {} if names is None else names
        self.lease = lease
        self.sock, self.guest_end = socket.socketpair(socket.AF_UNIX,
                                                      socket.SOCK_DGRAM)
        for s in (self.sock, self.guest_end):
            s.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 1 << 20)
        self.fds = (self.guest_end.fileno(),)
        self.args = ["-netdev", "dgram,id=n0,local.type=fd,local.str="
                     f"{self.guest_end.fileno()}",
                     "-device", f"{card},netdev=n0,mac=52:54:00:12:34:56"]
        self.frames = []        # all that the guest has sent
        self.changed = threading.Condition()
        self.streams = {}       # (guest's port, ours): Stream
        self.servers = {}       # our port: what makes a Stream for it
        self.ident = 0
        self.wire = lambda frame: [frame]       # what becomes of ours
        self.lose = lambda frame: False         # and of the guest's
        self.closed = False
        threading.Thread(target=self._run, daemon=True).start()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.closed = True
        for s in self.streams.values():
            s.stop()
        # This wakes the thread. Closing alone doesn't, and later its recv()
        # could take something from another socket with the same number.
        self.sock.shutdown(socket.SHUT_RDWR)
        self.sock.close()
        self.guest_end.close()

    # ---- sending -----------------------------------------------------

    def send(self, frame):
        """Put a frame on the wire as it is."""
        try:
            if frame:           # QEMU would take nothing for the end
                self.sock.send(frame)
        except OSError:
            if not self.closed:
                raise

    def eth(self, kind, data, dst=GUEST_MAC, src=PEER_MAC):
        return dst + src + struct.pack(">H", kind) + data

    def ipv4(self, proto, data, src=None, dst=None, flags=0, ttl=64,
             options=b"", total=None, mac=GUEST_MAC):
        self.ident = (self.ident + 1) % 65536
        size = 20 + len(options)
        header = struct.pack(
            ">BBHHHBBH4s4s", 0x40 | size // 4, 0,
            size + len(data) if total is None else total, self.ident, flags,
            ttl, proto, 0, ip(src or self.IP), ip(dst or self.GUEST)) + options
        header = header[:10] + struct.pack(">H", checksum(header)) + header[12:]
        return self.eth(0x0800, header + data, dst=mac)

    def udp(self, sport, dport, data, src=None, dst=None, mac=GUEST_MAC):
        packet = struct.pack(">HHHH", sport, dport, 8 + len(data), 0) + data
        pseudo = ip(src or self.IP) + ip(dst or self.GUEST) + \
            struct.pack(">HH", 17, len(packet))
        packet = packet[:6] + \
            struct.pack(">H", checksum(pseudo + packet) or 0xFFFF) + data
        return self.ipv4(17, packet, src, dst, mac=mac)

    def tcp(self, sport, dport, seq, ack, flags, data=b"", win=65535,
            options=b"", src=None):
        packet = struct.pack(">HHIIBBHHH", sport, dport, seq % 2 ** 32,
                             ack % 2 ** 32, (20 + len(options)) // 4 << 4,
                             flags, win, 0, 0) + options + data
        pseudo = ip(src or self.IP) + ip(self.GUEST) + \
            struct.pack(">HH", 6, len(packet))
        packet = packet[:16] + struct.pack(">H", checksum(pseudo + packet)) + \
            packet[18:]
        return self.ipv4(6, packet, src)

    def ping_guest(self, ident, seq, data=b"abc", src=None):
        packet = struct.pack(">BBHHH", 8, 0, 0, ident, seq) + data
        packet = packet[:2] + struct.pack(">H", checksum(packet)) + packet[4:]
        self.send(self.ipv4(1, packet, src))

    # ---- receiving ---------------------------------------------------

    def _run(self):
        while not self.closed:
            try:
                frame = self.sock.recv(65536)
            except OSError:
                return
            if not frame:
                return
            with self.changed:
                self.frames.append(frame)
                self.changed.notify_all()
            if not self.lose(frame):
                self.handle(frame)

    def wait(self, want, timeout=20, start=0):
        """Wait for a frame from the guest, from number `start` on, for which
        want() returns something, and return that."""
        deadline = time.time() + timeout
        i = start
        with self.changed:
            while True:
                while i < len(self.frames):
                    found = want(self.frames[i])
                    if found:
                        return found
                    i += 1
                if not self.changed.wait(deadline - time.time()):
                    raise Timeout(f"no such frame among {len(self.frames)}")

    def handle(self, frame):
        kind = struct.unpack(">H", frame[12:14])[0]
        p = frame[14:]
        if kind == 0x0806 and p[7] == 1 and self.arp:
            asked = socket.inet_ntoa(p[24:28])
            if asked != self.GUEST and \
                    (self.arp is True or self.arp(asked)):
                self.send(self.arp_reply(asked))
        elif kind == 0x0800:
            size = (p[0] & 15) * 4
            total = struct.unpack(">H", p[2:4])[0]
            assert checksum(p[:size]) == 0 and total <= len(p)
            src, dst = socket.inet_ntoa(p[12:16]), socket.inet_ntoa(p[16:20])
            data = p[size:total]
            if p[9] == 1:
                assert checksum(data) == 0
                if data[0] == 8 and self.ping and \
                        (self.ping is True or self.ping(dst)):
                    data = b"\0\0\0\0" + data[4:]
                    data = data[:2] + struct.pack(">H", checksum(data)) + \
                        data[4:]
                    self.send(self.ipv4(1, data, dst))
            else:
                pseudo = p[12:20] + struct.pack(">HH", p[9], len(data))
                assert checksum(pseudo + data) == 0
                if p[9] == 17:
                    self.handle_udp(src, dst, data)
                elif p[9] == 6:
                    self.handle_tcp(dst, data)

    def arp_reply(self, who, mac=PEER_MAC, op=2, target=None):
        return self.eth(0x0806, struct.pack(
            ">HHBBH6s4s6s4s", 1, 0x0800, 6, 4, op, mac, ip(who), GUEST_MAC,
            ip(target or self.GUEST)), src=mac)

    def handle_udp(self, src, dst, data):
        sport, dport = struct.unpack(">HH", data[:4])
        if dport == 67 and self.dhcp:
            answer = self.dhcp_answer(data[8:])
            if answer:
                self.send(self.udp(67, 68, answer))
        elif dport == 53:
            answer = self.dns_answer(data[8:])
            if answer:
                self.send(self.udp(53, sport, answer, dst))

    # ---- DHCP and DNS ------------------------------------------------

    @staticmethod
    def dhcp_type(frame):
        """1 for DISCOVER, 3 for REQUEST, 0 if it isn't DHCP."""
        if frame[12:14] == b"\x08\0" and frame[23] == 17 and \
                frame[36:38] == b"\0\x43":
            return frame[42 + 242]
        return 0

    def dhcp_answer(self, question, kind=None, **options):
        """OFFER or ACK. Options are given as _51=b"...", None for none."""
        if kind is None:
            kind = {1: 2, 3: 5}[question[242]]
        values = {53: bytes([kind]), 54: ip(self.IP), 1: ip(self.MASK),
                  3: ip(self.IP), 6: ip(self.IP),
                  51: struct.pack(">I", self.lease)}
        values.update((int(k[1:]), v) for k, v in options.items())
        return b"\2\1\6\0" + question[4:8] + bytes(8) + ip(self.GUEST) + \
            bytes(8) + question[28:44] + bytes(192) + b"\x63\x82\x53\x63" + \
            b"".join(bytes([k, len(v)]) + v
                     for k, v in values.items() if v is not None) + b"\xff"

    @staticmethod
    def dns_name(question):
        parts, i = [], 12
        while question[i]:
            parts.append(question[i + 1:i + 1 + question[i]].decode())
            i += 1 + question[i]
        return ".".join(parts), i + 5

    def dns_answer(self, question):
        """`names` has an address, or the raw records with their number, or
        an error code, or a function that makes the whole answer."""
        name, end = self.dns_name(question)
        found = self.names.get(name.lower(), 3)
        if callable(found):
            return found(question)
        if isinstance(found, int):
            return question[:2] + bytes([0x81, 0x80 | found]) + question[4:]
        if isinstance(found, str):
            found = 1, b"\xc0\x0c" + self.record(1, ip(found))
        count, records = found
        return question[:2] + b"\x81\x80\0\1" + struct.pack(">H", count) + \
            bytes(4) + question[12:end] + records

    @staticmethod
    def record(kind, data):
        return struct.pack(">HHIH", kind, 1, 60, len(data)) + data

    # ---- TCP ---------------------------------------------------------

    @staticmethod
    def parse_tcp(data):
        sport, dport, seq, ack, size, flags, win = \
            struct.unpack(">HHIIBBH", data[:16])
        size = size // 16 * 4
        return Segment(sport, dport, seq, ack, flags & 31, win,
                       data[20:size], data[size:])

    def handle_tcp(self, dst, data):
        s = self.parse_tcp(data)
        key = s.sport, s.dport
        call = s.flags & (SYN | ACK) == SYN
        old = self.streams.get(key)
        if old and call and old.first != s.seq:
            # The guest has chosen, by chance, the same port once more.
            self.streams[object(), s.dport] = self.streams.pop(key)
        if key not in self.streams:
            if not call or s.dport not in self.servers:
                return
            self.streams[key] = self.servers[s.dport](self, s.dport, s.sport,
                                                      dst)
        self.streams[key].arrived(s)

    def connect(self, port, sport=None):
        """A Tcp that calls the guest; the test does the rest."""
        sport = sport or 40000 + len(self.streams)
        t = Tcp(self, sport, port)
        self.streams[port, sport] = t
        return t

    def listen(self, port):
        """Connections to this port become Tcps, to be had from accept()."""
        self.servers[port] = Tcp

    def accept(self, port, timeout=30, skip=0):
        """The Tcp for a call to this port, its SYN not yet answered."""
        def called():
            found = [t for (_, p), t in list(self.streams.items())
                     if p == port]
            return found[skip] if len(found) > skip else None
        deadline = time.time() + timeout
        with self.changed:
            while not (t := called()):
                if not self.changed.wait(min(deadline - time.time(), 0.1)) \
                        and time.time() > deadline:
                    raise Timeout(f"nobody has called port {port}")
        return t


class Tcp:
    """One TCP connection, a segment at a time, as the test says. `seq` is
    the next number of ours and `ack` the next one expected from the guest.
    """

    def __init__(self, peer, port, guest_port, addr=None):
        self.peer, self.port, self.guest_port = peer, port, guest_port
        self.addr = addr
        self.first = None       # the number of their first segment
        self.seq, self.ack = random.randrange(2 ** 32), 0
        self.got = []           # segments nobody has looked at yet
        self.all = []
        self.over = False       # whatever comes is told that it's over

    def stop(self):
        pass

    def arrived(self, s):
        with self.peer.changed:
            if self.first is None:
                self.first = s.seq
            self.got.append(s)
            self.all.append(s)
            self.peer.changed.notify_all()
        if self.over and not s.flags & RST:
            self.send(RST, seq=s.ack)

    def frame(self, flags, data=b"", seq=None, ack=None, **more):
        return self.peer.tcp(self.port, self.guest_port,
                             self.seq if seq is None else seq,
                             self.ack if ack is None else ack, flags, data,
                             src=self.addr, **more)

    def send(self, flags, data=b"", seq=None, ack=None, **more):
        """Send a segment. It counts as the next one if seq isn't given."""
        self.peer.send(self.frame(flags, data, seq, ack, **more))
        if seq is None:
            self.seq = (self.seq + len(data) + bool(flags & SYN) +
                        bool(flags & FIN)) % 2 ** 32

    def expect(self, flags=None, timeout=20, **fields):
        """Wait for a segment with exactly these flags (PSH aside) and
        fields, skipping others. If it is the next one, `ack` moves on."""
        deadline = time.time() + timeout
        seen = []
        while True:
            with self.peer.changed:
                while not self.got:
                    if not self.peer.changed.wait(deadline - time.time()):
                        raise Timeout(f"no segment with {flags} {fields}; "
                                      f"came: {seen}")
                s = self.got.pop(0)
            seen.append(s)
            if flags is not None and s.flags & ~PSH != flags:
                continue
            if any(getattr(s, k) != v for k, v in fields.items()):
                continue
            size = len(s.data) + bool(s.flags & SYN) + bool(s.flags & FIN)
            if s.flags & SYN or s.seq == self.ack:
                self.ack = (s.seq + size) % 2 ** 32
            return s

    def data(self, n, timeout=20):
        """Take n bytes from the guest, confirming all of them."""
        out = b""
        while len(out) < n:
            before = self.ack
            s = self.expect(timeout=timeout)
            at = seq_diff(before, s.seq)
            if s.data and 0 <= at < len(s.data):
                self.ack = (s.seq + len(s.data)) % 2 ** 32
                out += s.data[at:]
                self.send(ACK)
        return out

    def handshake(self, **more):
        """Finish it from our side, whoever began."""
        more = {"options": b"\2\4\5\xb4", **more}         # our MSS
        s = self.expect()
        self.ack = (s.seq + 1) % 2 ** 32
        if s.flags == SYN:
            self.send(SYN | ACK, **more)
            self.expect(ACK, ack=self.seq)
        else:
            assert s.flags == SYN | ACK, s
            self.send(ACK)
        return self


class Stream(threading.Thread):
    """A server's side of a connection that copes with what the wire does to
    it. serve(request) gets what the guest sent up to an empty line, and
    returns what to answer before closing."""

    MSS, WINDOW, PATIENCE = 1460, 65535, 0.25

    def __init__(self, serve, peer, port, guest_port, addr=None):
        super().__init__(daemon=True)
        self.serve = serve
        self.tcp = Tcp(peer, port, guest_port, addr)
        self.peer = peer
        self.stopped = False
        self.start()

    @staticmethod
    def server(serve, **settings):
        """For Peer.servers."""
        kind = type("Server", (Stream,), settings)
        return lambda *args: kind(serve, *args)

    def stop(self):
        self.stopped = True

    @property
    def first(self):
        return self.tcp.first

    def arrived(self, s):
        self.tcp.arrived(s)

    def transmit(self, flags, data=b"", seq=None, **more):
        frame = self.tcp.frame(flags, data, seq, win=self.WINDOW, **more)
        for f in self.peer.wire(frame):
            self.peer.send(f)

    def next(self, timeout):
        """The next segment from the guest, or None."""
        deadline = time.time() + timeout
        with self.peer.changed:
            while not self.tcp.got and not self.stopped:
                if not self.peer.changed.wait(deadline - time.time()):
                    return None
            return self.tcp.got.pop(0) if self.tcp.got else None

    def run(self):
        t, request = self.tcp, b""
        while not t.got and not self.stopped:
            time.sleep(0.001)
        first = self.next(1)
        t.ack = (first.seq + 1) % 2 ** 32
        base = (t.seq + 1) % 2 ** 32
        self.transmit(SYN | ACK, options=b"\2\4\5\xb4")
        out, una, sent = None, 0, 0     # una, sent: positions in out
        their_fin = False
        repeats = 0
        while not self.stopped:
            s = self.next(self.PATIENCE)
            if s is None:               # lost? again from una on
                if out is None:
                    if not request:
                        self.transmit(SYN | ACK, options=b"\2\4\5\xb4")
                    continue
                if una > len(out) and their_fin:
                    break
                sent = una
            elif s.flags & RST:
                break
            elif s.flags & SYN:
                self.transmit(SYN | ACK, options=b"\2\4\5\xb4")
                continue
            else:
                if s.seq == t.ack:
                    request += s.data
                    t.ack = (t.ack + len(s.data)) % 2 ** 32
                    if s.flags & FIN:
                        their_fin = True
                        t.ack = (t.ack + 1) % 2 ** 32
                if s.data or s.flags & FIN:
                    self.transmit(ACK, seq=(base + sent) % 2 ** 32)
                at = seq_diff(s.ack, base)
                if out is not None and at > una:
                    una, repeats = at, 0
                    sent = max(sent, una)
                elif out is not None and at == una and not s.data:
                    repeats += 1
                    if repeats == 3:
                        self.piece(out, base, una)
                window = s.win
            if out is None:
                if self.complete(request):
                    out, window = self.serve(request), s.win
                else:
                    continue
            while sent < len(out) + 1 and sent - una < window:
                sent += self.piece(out, base, sent, una + window - sent)
        t.over = True       # if our last answer got lost, they ask again
        self.request = request

    def complete(self, request):
        return b"\r\n\r\n" in request

    def piece(self, out, base, at, room=65535):
        data = out[at:at + min(self.MSS, room)]
        fin = at + len(data) == len(out)
        self.transmit(ACK | (FIN if fin else 0), data,
                      seq=(base + at) % 2 ** 32)
        return len(data) + fin



class Bridge:
    """Connections to a real server on this computer: with
    peer.servers[443] = Bridge.to(n), one that the guest makes to port 443 of
    anybody ends at port n of 127.0.0.1. It can't get anywhere else, and never
    to another computer. This doesn't cope with a bad wire."""

    MSS = 1460

    def __init__(self, port, peer, *names):
        self.tcp = Tcp(peer, *names)
        self.first = None
        self.lock = threading.Condition()
        self.sock = socket.socket()
        self.port = port
        self.una = self.window = 0      # what the guest has, and has room for
        self.held = b""                 # sent, but not confirmed
        self.said = queue.Queue()       # by the guest

    @staticmethod
    def to(port):
        """For Peer.servers."""
        return lambda *args: Bridge(port, *args)

    def stop(self):
        with self.lock:
            self.window = None
            self.lock.notify_all()
        self.said.put(None)
        try:
            self.sock.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass                        # it wasn't connected yet

    def arrived(self, s):
        t = self.tcp
        if self.first is None:
            self.first, t.ack = s.seq, (s.seq + 1) % 2 ** 32
            threading.Thread(target=self.listen, daemon=True).start()
            return
        if s.flags & RST:
            self.stop()
            return
        with self.lock:
            if self.window is None:
                return
            n = seq_diff(s.ack, self.una)
            if n >= 0:
                self.una, self.held = s.ack, self.held[n:]
                self.window = s.win
                self.lock.notify_all()
            if s.data and s.seq == t.ack:
                t.ack = (t.ack + len(s.data)) % 2 ** 32
                self.said.put(s.data)
            if s.flags & FIN and (s.seq + len(s.data)) % 2 ** 32 == t.ack:
                t.ack = (t.ack + 1) % 2 ** 32
                self.said.put(None)
            if s.data or s.flags & (FIN | SYN):
                t.send(ACK)

    def talk(self):
        """What the guest says, for the server."""
        try:
            while (data := self.said.get()) is not None:
                self.sock.sendall(data)
            self.sock.shutdown(socket.SHUT_WR)
        except OSError:
            pass

    def send(self, data):
        """Wait until the guest has room for it. False if it's gone."""
        t = self.tcp
        with self.lock:
            while self.window is not None and \
                    len(self.held) + max(1, len(data)) > self.window:
                if not self.lock.wait(1) and self.held:
                    t.send(ACK, self.held[:self.MSS], seq=self.una)
            if self.window is None:
                return False
            self.held += data
            t.send(ACK | PSH, data)
            return True

    def listen(self):
        """What the server says, for the guest."""
        t = self.tcp
        try:
            self.sock.connect(("127.0.0.1", self.port))
        except OSError:
            t.send(RST | ACK)
            return
        with self.lock:
            self.una, self.window = (t.seq + 1) % 2 ** 32, 0
            t.send(SYN | ACK, options=b"\2\4\5\xb4")
        threading.Thread(target=self.talk, daemon=True).start()
        try:
            while data := self.sock.recv(65536):
                for i in range(0, len(data), self.MSS):
                    if not self.send(data[i:i + self.MSS]):
                        return
            with self.lock:
                while self.held and self.window is not None:
                    if not self.lock.wait(1):
                        t.send(ACK, self.held[:self.MSS], seq=self.una)
                if self.window is not None:
                    t.send(FIN | ACK)
        except OSError:
            if self.window is not None:
                t.send(RST | ACK)
        finally:
            self.sock.close()


def bad_wire(seed, lose=0.0, double=0.0, swap=0.0, damage=0.0):
    """For Peer.wire: what a bad cable does to frames."""
    r, held = random.Random(seed), []

    def wire(frame):
        if r.random() < lose:
            out = []
        elif r.random() < damage:
            i = r.randrange(14, len(frame))
            out = [frame[:i] + bytes([frame[i] ^ 1 << r.randrange(8)]) +
                   frame[i + 1:]]
        else:
            out = [frame] * (2 if r.random() < double else 1)
        if held:
            out += [held.pop()]
        elif out and r.random() < swap:
            held.append(out.pop())
        return out
    return wire
