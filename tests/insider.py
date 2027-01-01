"""Somebody between the guest and a server on this computer who knows the keys,
since the server writes them down. So he can change what is encrypted, too, and
make all that follows from it right again: then it is wrong in one way only."""

import hashlib
import hmac
import re
import socket
import ssl
import struct
import subprocess
import tempfile
import threading
import time

from certificates import Site, certificates, context

AGAIN, HELLO, EXTENSIONS, CERTIFICATE, KEY, REQUEST, PROOF, FINISHED, UPDATE = \
    0, 2, 8, 11, 12, 13, 15, 20, 24
HANDSHAKE, DATA = 22, 23


# ---- ChaCha20-Poly1305 and the keys, as in RFC 8439, 8446 and 5246 -----------


# Four columns, then four diagonals.
QUARTERS = [(0, 4, 8, 12), (1, 5, 9, 13), (2, 6, 10, 14), (3, 7, 11, 15),
            (0, 5, 10, 15), (1, 6, 11, 12), (2, 7, 8, 13), (3, 4, 9, 14)]


def chacha20(key, count, nonce, data):
    out = bytearray()
    for i in range(0, len(data), 64):
        first = [*struct.unpack("<4I", b"expand 32-byte k"),
                 *struct.unpack("<8I", key), count + i // 64,
                 *struct.unpack("<3I", nonce)]
        x = first[:]
        for a, b, c, d in QUARTERS * 10:
            for p, q, r, turn in ((a, b, d, 16), (c, d, b, 12), (a, b, d, 8),
                                  (c, d, b, 7)):
                x[p] = (x[p] + x[q]) % 2 ** 32
                x[r] ^= x[p]
                x[r] = (x[r] << turn | x[r] >> 32 - turn) % 2 ** 32
        block = struct.pack("<16I", *((u + v) % 2 ** 32
                                      for u, v in zip(x, first)))
        out += bytes(u ^ v for u, v in zip(data[i:i + 64], block))
    return bytes(out)


def seal(key, nonce, extra, text):
    data = chacha20(key, 1, nonce, text)
    once = chacha20(key, 0, nonce, bytes(32))
    r = int.from_bytes(once[:16], "little") & \
        0x0ffffffc0ffffffc0ffffffc0fffffff
    total = 0
    padded = b"".join(part + bytes(-len(part) % 16) for part in (extra, data))
    padded += struct.pack("<QQ", len(extra), len(data))
    for i in range(0, len(padded), 16):
        total = (total + int.from_bytes(padded[i:i + 16] + b"\1", "little")) \
            * r % (2 ** 130 - 5)
    total += int.from_bytes(once[16:], "little")
    return data + (total % 2 ** 128).to_bytes(16, "little")


def mac(key, data):
    return hmac.digest(key, data, "sha256")


def expand(secret, label, size=32):
    label = b"tls13 " + label.encode()
    return mac(secret, struct.pack(">HB", size, len(label)) + label +
               b"\0\1")[:size]


def prf(secret, label, seed, size):
    seed, out = label.encode() + seed, b""
    a = seed
    while len(out) < size:
        a = mac(secret, a)
        out += mac(secret, a + seed)
    return out[:size]


class Flow:
    """What the server sends, from one key on. It can be read, or written in its
    place."""

    def __init__(self, secret=None, key=None, iv=None):
        self.secret, self.old = secret, not secret
        self.key = key or expand(secret, "key")
        self.iv = iv or expand(secret, "iv", 12)
        self.number = 0

    def nonce(self):
        n = self.number
        self.number += 1
        return bytes(u ^ v for u, v in zip(self.iv, n.to_bytes(12, "big")))

    def read(self, record):
        text = chacha20(self.key, 1, self.nonce(), record[5:-16])
        if self.old:
            return record[0], text
        text = text.rstrip(b"\0")
        return text[-1], text[:-1]

    def write(self, kind, text):
        """With a number for the kind, or in 1.3 with the very bytes that stand
        at the end."""
        if self.old:
            head = struct.pack(">QBHH", self.number, kind, 0x303, len(text))
        else:
            text += bytes([kind]) if isinstance(kind, int) else kind
            kind = DATA
            head = struct.pack(">BHH", kind, 0x303, len(text) + 16)
        data = seal(self.key, self.nonce(), head, text)
        return struct.pack(">BHH", kind, 0x303, len(data)) + data

    def next(self):
        return Flow(expand(self.secret, "traffic upd"))


# ---- the one in between ------------------------------------------------------


def message(kind, body):
    return struct.pack(">I", kind << 24 | len(body)) + body


def split(data):
    """The messages in it, each as (kind, body)."""
    found = []
    while data:
        size = int.from_bytes(data[1:4], "big")
        found.append((data[0], data[4:4 + size]))
        data = data[4 + size:]
    return found


class Insider:
    """`site` is the port for the guest. The server is `real`, with the
    certificate `name` and version 1.3, or 1.2 if `old`.

    greeting(self, messages) gets what the server has said from the first
    encrypted message on, each as (kind, body), and gives what is to be sent in
    its place: the same, where a body can also be a function that makes it from
    all messages before it (see proof and finished), or a function that makes a
    record. In 1.2 it's only about the last one, Finished.

    later(flow, records) gets the records after that, as an iterator of (kind,
    text), and yields what the guest gets."""

    def __init__(self, greeting=None, later=None, name="good", old=False,
                 answer=b"hello\n"):
        self.greeting, self.later, self.old = greeting, later, old
        c = context(name, versions=("TLSv1_2" if old else "TLSv1_3",) * 2,
                    ciphers="ECDHE+CHACHA20" if old else None, num_tickets=0)
        c.options &= ~ssl.OP_CIPHER_SERVER_PREFERENCE   # so it is ChaCha20
        self.keys = tempfile.NamedTemporaryFile(dir=certificates())
        c.keylog_filename = self.keys.name
        self.real = Site(answer, c)
        self.site = Site(self.serve)

    def secret(self, name):
        """What the server has written down before it used it."""
        want = rb"%s %s (\w+)" % (name.encode(), self.first[11:43].hex()
                                  .encode())
        for _ in range(1000):
            with open(self.keys.name, "rb") as f:
                if found := re.search(want, f.read()):
                    return bytes.fromhex(found[1].decode())
            time.sleep(0.01)
        raise AssertionError(name)

    def finished(self, before):
        key = expand(self.secret("SERVER_HANDSHAKE_TRAFFIC_SECRET"),
                     "finished")
        return mac(key, hashlib.sha256(before).digest())

    @staticmethod
    def proof(name, scheme=0x0403, hash="sha256"):
        """What somebody signs with the key of `name`."""
        def sign(before):
            what = b" " * 64 + b"TLS 1.3, server CertificateVerify\0" + \
                hashlib.sha256(before).digest()
            signed = subprocess.run(
                ["openssl", "dgst", f"-{hash}", "-sign", f"{name}.key"],
                cwd=certificates(), input=what, capture_output=True,
                check=True).stdout
            return struct.pack(">HH", scheme, len(signed)) + signed
        return sign

    def made(self, messages):
        """The records for what greeting() wants."""
        out, before = b"", self.first[5:] + self.hello
        for one in messages:
            if callable(one):
                out += one(before)
                continue
            kind, body = one
            whole = message(kind, body(before) if callable(body) else body)
            before += whole
            out += self.mine.write(HANDSHAKE, whole)
        return out

    def serve(self, guest):
        with socket.create_connection(("127.0.0.1", self.real.port)) as server:
            f = guest.makefile("rb")
            self.first = self.record(f)
            server.sendall(self.first)
            threading.Thread(target=self.copy, args=(f, server),
                             daemon=True).start()
            theirs = server.makefile("rb")
            records = iter(lambda: self.record(theirs), b"")
            self.hello = next(records)
            guest.sendall(self.hello)
            self.hello = self.hello[5:]
            if self.old:
                self.serve_old(guest, records)
            else:
                self.serve_new(guest, records)
            guest.shutdown(socket.SHUT_WR)
            guest.recv(1)

    def serve_new(self, guest, records):
        guest.sendall(next(records))            # ChangeCipherSpec
        secret = self.secret("SERVER_HANDSHAKE_TRAFFIC_SECRET")
        theirs, self.mine = Flow(secret), Flow(secret)
        said = b""
        while not said or split(said)[-1][0] != FINISHED:
            said += theirs.read(next(records))[1]
        said = split(said)
        guest.sendall(self.made(self.greeting(self, said) if self.greeting
                                else said))
        secret = self.secret("SERVER_TRAFFIC_SECRET_0")
        self.serve_rest(guest, records, Flow(secret), Flow(secret))

    def serve_rest(self, guest, records, theirs, mine):
        rest = (theirs.read(one) for one in records)
        for data in self.later(mine, rest) if self.later else \
                (mine.write(*one) for one in rest):
            guest.sendall(data)

    def serve_old(self, guest, records):
        for one in records:
            guest.sendall(one)
            if one[0] == 20:
                break
        master = self.secret("CLIENT_RANDOM")
        keys = prf(master, "key expansion", self.hello[6:38] +
                   self.first[11:43], 88)
        how = {"key": keys[32:64], "iv": keys[76:88]}
        theirs, mine = Flow(**how), Flow(**how)
        kind, text = theirs.read(next(records))
        if self.greeting:
            [(what, body)] = self.greeting(self, split(text))
            text = message(what, body)
        guest.sendall(mine.write(kind, text))
        self.serve_rest(guest, records, theirs, mine)

    @staticmethod
    def record(f):
        head = f.read(5)
        return head + f.read(struct.unpack(">H", head[3:])[0]) if head else b""

    def copy(self, f, server):
        try:
            while one := self.record(f):
                server.sendall(one)
            server.shutdown(socket.SHUT_WR)
        except (OSError, struct.error):
            pass
