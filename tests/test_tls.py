"""user/tls: what test/tls.elf gets from servers on this computer that Python
or openssl run, and from some that are no good."""

import random
import re
import socket
import ssl
import struct
import subprocess
import threading
from contextlib import contextmanager

from certificates import (Site, certificates, chain, context, pem, roots,
                          secure, sign)
from insider import (AGAIN, CERTIFICATE, DATA, EXTENSIONS, FINISHED, HANDSHAKE,
                     KEY, PROOF, REQUEST, UPDATE, Insider, message)
from netpeer import Bridge
from octo import PROMPT
from test_make import ROOT
from test_net import nothing_leaked, pattern, total, used

NOTHING = "left over: 0 files, 0 bytes\n"
RULES = "broken: its encryption doesn't follow the rules "
NOBODY = "unproven: nobody whom OctoOS knows vouches for its certificate"
UNREADABLE = "unproven: its certificate can't be read"
WRONG = "unproven: a signature on its certificate is wrong"
SIGNED = "unproven: a certificate is signed in a way that OctoOS doesn't know"
UNKNOWN = "unproven: a certificate that vouches for it has something that " \
    "OctoOS doesn't know"
MAY_NOT = "unproven: whoever vouches for its certificate may not do that"
NOT_THIS = MAY_NOT + " for this name"
TODAY = " (today is 2026-12-29 by this computer's clock)"


def came(data, how="end"):
    return total(data) + how


def results(said):
    """What test/tls.elf says about each connection, by its number."""
    assert said.endswith(NOTHING), said
    return {int(n): text for n, text in re.findall(r"(?m)^(\d): (.*)\n", said)}


def ask(v, *ports, host="good.test", options="", timeout=60):
    """Connections to all of these at the same time."""
    found = results(v.cmd(f"test/tls.elf {options} " + " ".join(
        port if isinstance(port, str) else f"{host}:{port}"
        for port in ports), timeout))
    assert sorted(found) == list(range(1, len(ports) + 1)), found
    return found


# ---- certificates and the protocol ------------------------------------------


# Who has a right to be good.test, and what is said about the others.
SITES = {
    "good": "end",
    "ec": "end",
    "rsa": "end",
    "today": "end",             # that day isn't over everywhere,
    "tomorrow": "end",          # and this one has begun somewhere
    "more": NOT_THIS,
    "few": "unproven: its certificate is for www.few.test",
    "ended": "unproven: its certificate ended on 2026-12-01" + TODAY,
    "yesterday": "unproven: its certificate ended on 2026-12-28" + TODAY,
    "future": "unproven: its certificate begins only on 2027-01-10" + TODAY,
    "later": "unproven: its certificate begins only on 2026-12-30" + TODAY,
    "old-mid": "unproven: a certificate that vouches for it ended on "
               "2026-04-01" + TODAY,
    "old-root": "unproven: a certificate that vouches for it ended on "
                "2026-04-01" + TODAY,
    "lost": NOBODY,
    "alone": NOBODY,
    "too-deep": MAY_NOT,
    "by-deep": MAY_NOT,
    "by-site": MAY_NOT,
    "by-odd": UNKNOWN,
    "by-idle": NOBODY,
    "by-soft": NOBODY,
    "by-mail": MAY_NOT,
    "net": "end",
    "not-net": NOT_THIS,
    "no-net": NOT_THIS,
    "long-net": NOT_THIS,
    "odd-name": NOT_THIS,
    "cut-name": NOT_THIS,
    "by-mask": NOT_THIS,
    "same": NOT_THIS,
    "end": NOT_THIS,
    "dir": "end",
    "not-dir": NOT_THIS,
    "crowd": "unproven: there are too many names to check in its "
             "certificates",
    "all": "unproven: its certificate is for *.test",
    "nameless": "unproven: its certificate is for somebody else",
    "other": "unproven: its certificate is for somebody else",
    "beyond": "unproven: its certificate is for somebody else and others",
    "far-beyond": "unproven: its certificate is for somebody else and others",
    "client": "unproven: its certificate isn't one for a server",
    "any": "unproven: its certificate isn't one for a server",
    "authority": "unproven: its certificate isn't one for a server",
    "both": "unproven: its certificate isn't one for a server",
    "encrypts": "unproven: its certificate isn't one for a server",
    "signs": UNREADABLE,        # although it is no CA
    "odd": "unproven: its certificate has a condition that OctoOS doesn't "
           "know",
    "p521": "foreign: it knows no encryption that OctoOS knows",
    "short": "unproven: its certificate has a key that is too short, or of a "
             "kind that OctoOS doesn't know",
    "sha1": SIGNED,
}


def showing(name, sends):
    """A site that shows these certificates. Some are so wrong that not every
    OpenSSL takes them for its own: they are put in on the way, where TLS 1.2
    isn't encrypted yet."""
    try:
        return Site(context=context(name, sends))
    except ssl.SSLError:
        true = Site(context=context(versions=("TLSv1_2",) * 2))

    def sized(data):
        return struct.pack(">I", len(data))[1:] + data
    shown = b"".join(sized(ssl_bytes(text.encode())) for text in re.findall(
        "-----BEGIN.+?-----END CERTIFICATE-----\n", sends.decode(), re.S))
    shown = record(HANDSHAKE, message(CERTIFICATE, sized(shown)))
    return Between(true.port, lambda n, one: shown if n == 1 else one).site


def test_certificates(image):
    """Of each kind one that is wrong in one way only: nothing is sent to it."""
    sites = {port: showing(name, chain(name))
             for port, name in enumerate(SITES, 443)}
    with secure(image, sites) as v:
        ports = list(sites)
        for i in range(0, len(ports), 9):
            found = ask(v, *ports[i:i + 9])
            for n, port in enumerate(ports[i:i + 9], 1):
                name = list(SITES)[port - 443]
                fine = SITES[name] == "end"
                assert found[n] == came(b"hello\n" if fine else b"",
                                        SITES[name]), (name, found[n])
                assert len(sites[port].asked) == fine, name


def test_names(image):
    hosts = {"good.test": True, "GOOD.test": None, "a.many.test": True,
             "many.test": False, "a.b.many.test": False, "10.9.0.1": True,
             "10.9.0.3": False, "test": False, "agood.test": False,
             "good.test.many.test": False}
    sites = {443: Site(context=context()),
             444: Site(context=context("few")),
             445: Site(context=context("not-few")),
             446: Site(context=context("any-few")),
             447: Site(context=context("other"))}
    names = []

    def hear(connection, name, _):
        names.append(name)
    sites[443].context.sni_callback = hear
    with secure(image, sites, [*hosts, "good.test.", "www.few.test",
                               "www.not.few.test"]) as v:
        for host, fine in hosts.items():
            if fine is None:
                continue
            said = ask(v, 443, host=host)[1]
            assert said == (came(b"hello\n") if fine else came(
                b"", "unproven: its certificate is for good.test and others")
                ), (host, said)
            # An address isn't a name that one could ask for.
            assert names.pop() == (None if host[0] == "1" else host)
        assert ask(v, 443, host="good.test.")[1] == came(b"hello\n")
        assert names.pop() == "good.test"
        # Whoever vouches for these may do that only for some names.
        assert ask(v, 444, host="www.few.test")[1] == came(b"hello\n")
        assert ask(v, 445, host="www.not.few.test")[1] == came(b"", NOT_THIS)
        assert ask(v, 446, host="www.few.test")[1] == came(b"", NOT_THIS)
        # These bytes are there, but not as an address.
        assert ask(v, 447, host="48.49.50.51")[1] == came(b"", SITES["other"])


def test_chains(image):
    """What servers send isn't always the shortest way to a root."""
    # The middle one again, for the same key, but by somebody unknown; and the
    # root as if somebody else had vouched for it, but not any more.
    sign(certificates(), "mid", "stranger", "mid-other.pem")
    sign(certificates(), "root", "stranger", "root-other.pem",
         end="20260401000000Z")
    sign(certificates(), "mid", None, "mid-self.pem")
    sign(certificates(), "mid", "root", "mid-pss.pem",
         more=("-sigopt", "rsa_padding_mode:pss", "-sigopt",
               "rsa_pss_saltlen:32"))
    good, mid, pss = pem("good"), pem("mid"), pem("mid-pss")
    broken = ssl_text(flip(ssl_bytes(mid), -1))
    # Inside, it says that it is signed with SHA-256.
    inside, outside, rest = ssl_bytes(mid).rpartition(
        bytes.fromhex("2a864886f70d01010b"))
    twofold = ssl_text(inside + outside[:-1] + b"\x0c" + rest)
    sends = {
        "backwards, with others": (good + pem("mid-ec", "root", "mid"), "end"),
        "a root that somebody vouches for": (good + mid + pem("root-other"),
                                             "end"),
        "two ways, one of them to nobody": (good + pem("mid-other") + mid,
                                            "end"),
        "one that is changed first": (good + broken + mid, "end"),
        "the same ten times": (good + mid * 10, "end"),
        "one more than we look at": (good + mid * 16, "end"),
        "one that is signed with PSS": (good + pss, "end"),
        "none in between": (good, NOBODY),
        "one in between that is changed": (good + broken, WRONG),
        # Anybody can write that his is from "mid", but not sign it.
        "its own that is changed": (
            ssl_text(flip(ssl_bytes(good), -1)) + mid, WRONG),
        "only one to nobody": (good + pem("mid-other", "stranger"), NOBODY),
        "one that vouches for itself, again and again": (
            good + pem("mid-self") * 15,
            "unproven: it has too many certificates to check"),
        "one that says two things": (good + twofold, NOBODY),
    }
    # Something else in one of them, and what is said about it. The signature
    # doesn't fit any more then, but that is found out last of all.
    until, sha256 = b"270228235959Z", b"\1\x0b\5\0"
    for what, first, old, new, want in (
            ("a month 13", good, until, b"271328235959Z", UNREADABLE),
            ("a 29th of February", good, until, b"270229235959Z", UNREADABLE),
            ("an hour 24", good, until, b"270228240000Z", UNREADABLE),
            ("a letter in a date", good, until, b"27021:235959Z", UNREADABLE),
            ("a date without a Z", good, until, b"2702282359590", UNREADABLE),
            ("a year of 1999", good, until, b"991231235959Z",
             "unproven: its certificate ended on 1999-12-31" + TODAY),
            # Its extendedKeyUsage is called as the next one is.
            ("two lists of names", good, b"\x55\x1d\x25", b"\x55\x1d\x11",
             UNREADABLE),
            ("an unknown curve", mid, b"\x3d\3\1\7", b"\x3d\3\1\6", UNKNOWN),
            ("a key without its last bit", mid, b"\x03\x42\0\4",
             b"\x03\x42\1\4", NOBODY),
            ("a path shorter than none", mid, b"\xff\2\1\0", b"\xff\2\1\x80",
             NOBODY),
            ("something behind SHA-256", mid, sha256, b"\1\x0b\4\0", SIGNED),
            ("another salt of PSS", pss, b"\xa2\3\2\1\x20",
             b"\xa2\3\2\1\x30", SIGNED),
            ("another mask of PSS", pss, b"\1\1\x08", b"\1\1\x09", SIGNED),
            ("another hash in the mask", pss, b"\2\1\5\0\xa2",
             b"\2\2\5\0\xa2", SIGNED),
            ("an unknown hash of PSS", pss, b"\x65\3\4\2\1", b"\x65\3\5\2\1",
             SIGNED)):
        data = ssl_bytes(first)
        assert old in data
        data = ssl_text(data.replace(old, new))
        sends[what] = (data + mid if first is good else good + data), want
    sites = {443 + i: showing("good", what)
             for i, (what, _) in enumerate(sends.values())}
    with secure(image, sites) as v:
        ports, wants = list(sites), list(sends.items())
        for i in range(0, len(ports), 9):
            found = ask(v, *ports[i:i + 9])
            for n, (what, (_, want)) in enumerate(wants[i:i + 9], 1):
                assert found[n] == came(b"hello\n" if want == "end" else b"",
                                        want), (what, found[n])


def ssl_bytes(text):
    return ssl.PEM_cert_to_DER_cert(text.decode())


def ssl_text(data):
    return ssl.DER_cert_to_PEM_cert(data).encode()


def test_the_roots_on_the_disk(image):
    """Those that come with OctoOS are all read, and then nobody else counts."""
    real = (ROOT / "certificates/roots.pem").read_bytes()
    names = re.findall(rb"\n\n# (.+)\n-----BEGIN", real)
    assert len(names) == real.count(b"END CERTIFICATE") > 100
    assert b"MPL" in real and real.isascii() is False
    files = {
        "empty": b"", "nobody": b"# nobody\n", "cut": roots()[:-30],
        "letter": roots().replace(b"\nMII", b"\nM-I", 1),
        "size": roots().replace(b"\nMII", b"\nMIJ", 1),
        "large": pem("crowd") + roots(),
        "last": roots()[:-1],           # its last line doesn't end
        "both": real + roots(),
        "full": pem("stranger") * 247 + roots(),
        "more": pem("stranger") * 248 + roots()}

    def setup(v):
        for name, text in files.items():
            v.put("/" + name, text)

    cant = "broken: OctoOS can't check its certificate"
    with secure(image, {443: Site(context=context()),
                        444: Site(context=context("ec"))}, trusted=real,
                setup=setup) as v:
        assert ask(v, 443)[1] == came(b"", NOBODY)
        v.cmd("rm /bin/roots.pem")
        assert ask(v, 443)[1] == came(
            b"", cant + " without the file /bin/roots.pem")
        for name in files:
            v.cmd(f"cp /{name} /bin/roots.pem", 30)
            assert ask(v, 443)[1] == (
                came(b"hello\n") if name in ("last", "both", "full") else came(
                    b"", cant + ", as the file /bin/roots.pem is broken")), \
                name
        # Some want one of them while others want another one.
        v.cmd("cp /both /bin/roots.pem", 30)
        assert set(ask(v, *[443, 444] * 4).values()) == {came(b"hello\n")}


def test_a_clock_that_is_wrong(image):
    with secure(image, {443: Site(context=context())},
                args=("-rtc", "base=1980-01-01T00:01:00,clock=vm")) as v:
        assert ask(v, 443)[1] == came(
            b"", "unproven: its certificate begins only on 2026-03-01 (today "
                 "is 1980-01-01 by this computer's clock)")


def test_versions_and_ciphers(image):
    """Each of them, with the three curves; for some, we have to be asked for
    another share first."""
    data = pattern(40000)
    old, new = ("TLSv1_2",) * 2, ("TLSv1_3",) * 2
    ways = {(name, versions, curve, cipher): None
            for versions, curve, choice in [
                (old, None, "ECDHE+CHACHA20"),
                (old, None, "ECDHE+AES128+AESGCM"),
                (old, None, "ECDHE+AES256+AESGCM"),
                (old, "secp384r1", "ECDHE+AESGCM"),
                (old, "prime256v1", "ECDHE+AESGCM"), (new, None, None),
                (new, "prime256v1", None), (new, "secp384r1", None)]
            for name in ("good", "rsa", "ec") for cipher in [choice]}
    sites = {443 + i: Site(data, context(name, None, versions, cipher, curve))
             for i, (name, versions, curve, cipher) in enumerate(ways)}
    with secure(image, sites) as v:
        for i in range(443, 443 + len(sites), 8):
            found = ask(v, *range(i, i + 8), options="-n 1000")
            assert set(found.values()) == {came(data)}, found
        for site, (name, versions, _, cipher) in zip(sites.values(), ways):
            [(version, suite, protocol)] = site.said
            assert version == versions[0].replace("_", ".")
            assert protocol == "http/1.1"
            if cipher:
                kind = "RSA" if name == "rsa" else "ECDSA"
                assert suite.startswith(f"ECDHE-{kind}-"), suite
                assert "CHACHA20" in cipher and "CHACHA20" in suite or \
                    "GCM" in cipher and "GCM" in suite


@contextmanager
def openssl_server(*options):
    """openssl s_server can choose the ciphers of 1.3. Yields its port."""
    folder = certificates()
    with open(folder / "sent.pem", "wb") as f:
        f.write(chain("good"))
    p = subprocess.Popen(
        ["openssl", "s_server", "-accept", "127.0.0.1:0", "-cert", "good.pem",
         "-cert_chain", "sent.pem", "-key", "good.key", "-www", *options],
        cwd=folder, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    try:
        for line in p.stdout:
            if port := re.match(rb"ACCEPT .*:(\d+)", line):
                break
        yield int(port[1])
    finally:
        p.kill()
        p.wait()
        p.stdout.close()


def test_a_server_of_openssl(image):
    """The other two ciphers of 1.3, both also with a question for our
    certificate, which we don't have, and in small records."""
    with secure(image, {}) as v:
        for cipher, *options in [
                ("TLS_AES_128_GCM_SHA256", "-verify", "1"),
                ("TLS_AES_256_GCM_SHA384", "-verify", "1", "-groups", "P-256"),
                ("TLS_CHACHA20_POLY1305_SHA256", "-split_send_frag", "512",
                 "-max_send_frag", "512")]:
            with openssl_server("-ciphersuites", cipher, *options) as port:
                v.peer.servers[443] = Bridge.to(port)
                said = v.cmd("test/tls.elf -e good.test:443", 60)
                assert f"Cipher is {cipher}" in said
                assert results(said)[1].endswith(", end")


def test_servers_without_our_ciphers(image):
    old = "TLSv1", "TLSv1_1"
    sites = {
        443: Site(context=context(versions=old)),
        444: Site(context=context(versions=("TLSv1_2",) * 2,
                                  ciphers="ECDHE+AES+SHA256")),
        445: Site(context=context("rsa", versions=("TLSv1_2",) * 2,
                                  ciphers="AES128-GCM-SHA256")),
        446: Site(context=context(versions=("TLSv1_3",) * 2,
                                  curve="secp521r1")),
    }
    nothing = "foreign: it knows no encryption that OctoOS knows"
    with secure(image, sites) as v:
        found = ask(v, *sites)
        assert found == {
            1: came(b"", "foreign: it only has old encryption that isn't "
                         "safe"),
            2: came(b"", nothing), 3: came(b"", nothing),
            4: came(b"", nothing)}, found


def test_data(image):
    """Of any size, in any pieces, and long after the other side has said it."""
    big = pattern(600_000)

    def crumbs(s):
        """A record for each byte, many of them in a packet."""
        for c in pattern(3000):
            s.sendall(bytes([c]))
        s.unwrap()

    def nothing(s):
        s.unwrap()

    sites = {443: Site(big, context()), 444: Site(crumbs, context()),
             445: Site(nothing, context()),
             446: Site(big, context(versions=("TLSv1_2",) * 2)),
             447: Site(crumbs, context(versions=("TLSv1_2",) * 2))}
    with secure(image, sites) as v:
        v.cmd("net", 30)
        before = used(v)
        want = {1: came(big), 2: came(pattern(3000)), 3: came(b""),
                4: came(big), 5: came(pattern(3000))}
        assert ask(v, *sites) == want
        assert ask(v, 444, 447, options="-n 1") == {1: want[2], 2: want[2]}
        assert ask(v, 443, options="-n 65536")[1] == want[1]
        # The question went byte by byte as well.
        assert sites[444].asked == \
            ["GET / HTTP/1.1\r\nHost: good.test\r\n\r\n"] * 2
        nothing_leaked(v, before)


# ---- somebody in between -----------------------------------------------------


class Between:
    """Passes on what two say to each other, record by record; those of the
    server go through change(number, record), which gives the bytes to send, or
    None to hang up."""

    def __init__(self, port, change):
        self.port, self.change = port, change
        self.site = Site(self.serve)

    def serve(self, guest):
        with socket.create_connection(("127.0.0.1", self.port)) as server:
            threading.Thread(target=self.copy, args=(guest, server),
                             daemon=True).start()
            f, n = server.makefile("rb"), 0
            while len(head := f.read(5)) == 5:
                record = head + f.read(struct.unpack(">H", head[3:])[0])
                data = self.change(n, record)
                if data is None:
                    break
                guest.sendall(data)
                n += 1
            guest.shutdown(socket.SHUT_WR)
            guest.recv(1)

    @staticmethod
    def copy(guest, server):
        try:
            while data := guest.recv(65536):
                server.sendall(data)
            server.shutdown(socket.SHUT_WR)
        except OSError:
            pass


def flip(record, at=-20):
    record = bytearray(record)
    record[at] ^= 0x10
    return bytes(record)


def test_somebody_changes_records(image):
    """Whatever he does, the data is right as far as it came, and it isn't
    called complete."""
    data = b"one line of the page\n"

    def answer(s):
        for _ in range(3):
            s.sendall(data)
        s.unwrap()

    changed = RULES + "(somebody has changed what it said)"
    early = "cut: the connection ended too early"
    first = 6                   # the records before that are the greeting
    for version in "TLSv1_3", "TLSv1_2":
        site = Site(answer, context(versions=(version,) * 2, num_tickets=0))
        r = random.Random(version)
        ways = {
            "nothing": (lambda n, b: b, 3, "end"),
            "a byte of the second line": (
                lambda n, b: flip(b, -r.randrange(1, len(b) - 4))
                if n == first + 1 else b, 1, changed),
            "one is missing": (
                lambda n, b: b"" if n == first else b, 0, changed),
            "one comes twice": (
                lambda n, b: b + b if n == first else b, 1, changed),
            "the last one is missing": (
                lambda n, b: None if n == first + 3 else b, 3, early),
            "cut in the middle of one": (
                lambda n, b: b[:-1] if n == first + 1 else
                None if n == first + 2 else b, 1, early),
            "one more that isn't encrypted": (
                lambda n, b: b + b"\x15\3\3\0\2\1\0" if n == first else b, 1,
                "broken"),
            "one that is too long": (
                lambda n, b: b + b"\x17\3\3\x41\x01" if n == first else b, 1,
                RULES + "(a record that is too long)"),
            "one of another kind": (
                lambda n, b: b + b"\x18\3\3\0\1a" if n == first else b, 1,
                RULES + "(a record that makes no sense)"),
        }
        sites = {443 + i: Between(site.port, change).site
                 for i, (change, _, _) in enumerate(ways.values())}
        with secure(image, sites) as v:
            found = ask(v, *sites)
            for said, (what, (_, lines, end)) in zip(
                    (found[n] for n in sorted(found)), ways.items()):
                assert said.startswith(came(data * lines, end)), \
                    (version, what, said)
        site.close()


def test_somebody_changes_the_greeting(image):
    """Any byte of it, in any way: there is never a connection."""
    hello = Site(b"hello\n", context(num_tickets=0))
    older = Site(b"hello\n", context(versions=("TLSv1_2",) * 2))
    r = random.Random(5)

    def change(which):
        at = r.random()

        def do(n, record):
            if n != which:
                return record
            i = 5 + int(at * (len(record) - 5))
            return record[:i] + bytes([record[i] ^ 1 << r.randrange(8)]) + \
                record[i + 1:]
        return do

    # In 1.3, the second record is one that means nothing.
    sites = [Between(site.port, change(n)).site
             for site, records in ((hello, (0, 2, 3, 4, 5)),
                                   (older, (0, 1, 2, 3, 4, 5)))
             for n in records * 3]
    with secure(image, dict(enumerate(sites, 443))) as v:
        for i in range(0, len(sites), 9):
            ports = range(443 + i, 443 + min(i + 9, len(sites)))
            found = ask(v, *ports, options="-w 200")
            for said in found.values():
                assert said.startswith("0 bytes, sum 0, ") and \
                    not said.endswith("end"), found
        assert not hello.asked and not older.asked
    hello.close()
    older.close()


def certificates_of(name):
    """The message of 1.2 that shows them."""
    ders = [ssl_bytes(b"-----BEGIN" + one) for one in
            chain(name).split(b"-----BEGIN")[1:]]
    all_of_them = b"".join(struct.pack(">I", len(der))[1:] + der
                           for der in ders)
    return message(CERTIFICATE, struct.pack(">I", len(all_of_them))[1:] +
                   all_of_them)


def test_a_certificate_of_somebody_else(image):
    """Everybody can have a copy of it. He shows that one in the place of his
    own, but then he would have to sign with a key that he hasn't."""
    def shown(n, one):
        return one if n != 1 else record(22, certificates_of("good"))

    site = Site(context=context("alone", versions=("TLSv1_2",) * 2))
    with secure(image, {443: site, 444: Between(site.port, shown).site}) as v:
        assert ask(v, 443, 444) == {
            1: came(b"", NOBODY),
            2: came(b"", "unproven: it can't prove that the certificate is its "
                         "own")}
        assert not site.asked


def test_somebody_wants_older_encryption(image):
    """He takes 1.3 out of what we say. The server notices nothing, but leaves a
    mark for us."""
    def without(s):
        """The first message, as if we had only offered 1.2."""
        head = s.recv(5, socket.MSG_WAITALL)
        hello = s.recv(struct.unpack(">H", head[3:])[0], socket.MSG_WAITALL)
        return head + hello.replace(b"\0\x2b\0\5\4\3\4\3\3",
                                    b"\0\x2b\0\5\4\x0a\x0a\3\3")

    site = Site(context=context())

    def serve(guest):
        first = without(guest)
        with socket.create_connection(("127.0.0.1", site.port)) as server:
            server.sendall(first)
            while data := server.recv(65536):
                guest.sendall(data)

    with secure(image, {443: Site(serve)}) as v:
        assert ask(v, 443)[1] == came(
            b"", "unproven: somebody in between wants us to use older "
                 "encryption than both of us know")
    site.close()


# ---- somebody in between who knows the keys ----------------------------------


def said_about(v, ways):
    """Each is an Insider, and how what we hear about him begins."""
    for i in range(0, len(ways), 9):
        some = list(ways.items())[i:i + 9]
        for port, (_, (one, _)) in enumerate(some, 443):
            v.peer.servers[port] = Bridge.to(one.site.port)
        found = ask(v, *range(443, 443 + len(some)))
        for n, (what, (one, want)) in enumerate(some, 1):
            assert found[n].startswith(want), (what, found[n])


TURN, SENSE, LONG, ASKED, TWICE, ZEROS, OFFER, NOT_OURS, CHANGED, OUT = (
    RULES + f"({how})" for how in (
        "a message out of turn", "a message that makes no sense",
        "a message that is too long", "something we haven't asked for",
        "it says something twice", "a record that makes no sense",
        "a signature that we haven't offered",
        "it chooses what we haven't offered",
        "somebody has changed what we said",
        "somebody has changed what it said"))


def test_a_greeting_that_is_encrypted(image):
    """Each is wrong in one way, and all else is as it should be: also the
    signature and the last message, which would show any other change."""
    def plain(one, m):
        return [m[0], m[1], (PROOF, one.proof("good")),
                (FINISHED, one.finished)]

    def instead(i, *new):
        """Of message number i. Two dots stand for what was there."""
        def change(one, m):
            m = plain(one, m)
            m[i:i + 1] = [m[i] if x is ... else x for x in new]
            return m
        return change

    def extra(number, data=b""):
        text = struct.pack(">HH", number, len(data)) + data
        return instead(0, (EXTENSIONS, struct.pack(">H", len(text)) + text))

    def record_of(kind, text):
        """In the place of the second message, and then a warning."""
        return lambda one, m: [
            m[0], lambda before: one.mine.write(kind, text) +
            one.mine.write(21, b"\1\x5a")]

    def more(one, m):
        """An extension behind the first certificate."""
        body = m[1][1]
        entry = body[4:7 + int.from_bytes(body[4:7], "big")] + \
            b"\0\4\0\5\0\0"
        return [m[0], (CERTIFICATE, struct.pack(">I", len(entry)) + entry)]

    def and_more(one, m):
        *first, (kind, end) = plain(one, m)
        return [*first, lambda before: one.mine.write(
            HANDSHAKE, message(kind, end(before)) + message(4, bytes(13)))]

    question = REQUEST, b"\0\0\x08\0\x0d\0\4\0\2\4\3"
    ways = {
        # The guest believes it, but the server doesn't know of the signature.
        "nothing": (plain, OUT),
        "a wrong end": (instead(3, (FINISHED, bytes(32))), CHANGED),
        "a short end": (instead(3, (FINISHED, b"")), SENSE),
        "a long end": (instead(3, (FINISHED, bytes(65))), LONG),
        "something behind the end": (and_more, TURN),
        "signed by somebody else": (
            instead(2, (PROOF, Insider.proof("lost"))),
            "unproven: it can't prove that the certificate is its own"),
        "a signature that belongs to another curve": (
            instead(2, (PROOF, Insider.proof("good", 0x0503, "sha384"))),
            OFFER),
        "no signature": (instead(2), TURN),
        # What a true server signs in 1.2 says nothing about the keys of 1.3.
        "the proof of 1.2": (instead(2, (KEY, b"x")), TURN),
        "no certificate": (instead(1), TURN),
        "neither": (lambda one, m: [m[0], (FINISHED, one.finished)], TURN),
        "no extensions": (instead(0), TURN),
        "two questions": (instead(1, question, question, ...), TURN),
        "a question out of place": (
            instead(1, (REQUEST, b"\1x" + question[1][1:]), ...),
            RULES + "(a question out of place)"),
        "a question that leaves something out": (
            instead(1, (REQUEST, b"\0\0\0"), ...),
            RULES + "(it leaves something out)"),
        "an answer out of place": (
            lambda one, m: [m[0], (CERTIFICATE, b"\1x" + m[1][1][1:])],
            RULES + "(an answer out of place)"),
        "a certificate that says more": (more, ASKED),
        "nothing in it": (instead(1, (CERTIFICATE, bytes(4))),
                          "unproven: it has no certificate"),
        "another protocol": (extra(16, b"\0\3\2h2"), ASKED),
        "our name with something in it": (extra(0, b"x"), SENSE),
        "a share out of place": (extra(51, b"\0\x1d\0\1x"), ASKED),
        "something unknown": (extra(0x1234), ASKED),
        "something twice": (
            instead(0, (EXTENSIONS, b"\0\x08" + bytes(8))), TWICE),
        "something behind": (
            instead(0, (EXTENSIONS, b"\0\0x")), SENSE),
        "less than it says": (
            instead(0, (EXTENSIONS, b"\0\x09" + bytes(8))), SENSE),
        "one that isn't encrypted": (
            lambda one, m: [m[0], lambda before: record(22, b"\x0b")],
            RULES + "(a record that isn't encrypted)"),
        "data before the end": (record_of(DATA, b"early"), TURN),
        "an empty record": (record_of(HANDSHAKE, b""),
                            RULES + "(a record with nothing in it)"),
        "no kind": (record_of(b"", b""),
                    RULES + "(a record that is too short)"),
        "only zeros": (record_of(b"\0" * 5, b""), ZEROS),
        "an odd kind": (record_of(24, b"x"), ZEROS),
        "a change inside": (record_of(20, b"\1"), ZEROS),
        "too much": (record_of(HANDSHAKE, bytes(16385)),
                     RULES + "(a record that is too long)"),
        "a change in the middle of a message": (
            lambda one, m: [m[0], lambda before: one.mine.write(
                HANDSHAKE, b"\x0b\0") + record(20, b"\1")], TURN),
        "a warning in the middle of a message": (
            record_of(HANDSHAKE, b"\x0b\0"), TURN),
    }
    tried = {what: (Insider(change), came(b"", want))
             for what, (change, want) in ways.items()}
    tried["an old signature"] = Insider(lambda one, m: [
        *m[:2], (PROOF, one.proof("rsa", 0x0401))], name="rsa"), \
        came(b"", OFFER)
    tried["what the server says"] = Insider(), came(b"hello\n")
    with secure(image, {}) as v:
        said_about(v, tried)
    assert [what for what, (one, _) in tried.items() if one.real.asked] == \
        ["what the server says"]


def test_after_the_greeting(image):
    """New keys, and what else may come between the data, or may not."""
    def saying(*what):
        """After the first line. Between two things the key can change."""
        def later(flow, rest):
            yield flow.write(DATA, b"one\n")
            for one in what:
                if one == "new key":
                    flow = flow.next()
                else:
                    yield flow.write(*one)
        return later

    def update(*body):
        return HANDSHAKE, message(UPDATE, bytes(body))

    two, bye = (DATA, b"two\n"), (21, b"\1\0")
    ticket = HANDSHAKE, message(4, bytes(8) + b"\0\0\5hello\0\0")
    both, first = came(b"one\ntwo\n"), came(b"one\n", "")
    ways = {
        "new keys": (saying(update(0), "new key", two, bye), both),
        "a wish for new keys, twice": (saying(
            update(1), "new key", update(1), "new key", two, bye), both),
        "a ticket": (saying(ticket, two, bye), both),
        "nothing, but often": (saying(*[(DATA, b"")] * 40, two, bye), both),
        "a warning that means nothing": (saying((21, b"\1\x5a"), two, bye),
                                         both),
        "data after the end": (saying(bye, two), came(b"one\n")),
        "the old key once more": (saying(update(0), two), first + OUT),
        "no such wish": (saying(update(2), "new key", two), first + SENSE),
        "a wish and more": (saying(
            (HANDSHAKE, update(0)[1] + b"\4"), two), first + TURN),
        "a ticket for nothing": (saying(
            (HANDSHAKE, message(4, bytes(13))), two), first + SENSE),
        "a greeting": (saying((HANDSHAKE, message(1, bytes(50))), two),
                       first + TURN),
        "data in the middle of a message": (saying(
            (HANDSHAKE, ticket[1][:9]), two), first + TURN),
        "too many warnings": (saying(*[(21, b"\1\x5a")] * 5, two),
                              first + RULES + "(a warning too many)"),
        "half a warning": (saying((21, b"\1"), two), first + TURN),
    }

    def change(flow, rest):
        yield flow.write(DATA, b"one\n")
        yield record(20, b"\1")

    tried = {what: (Insider(later=later), want)
             for what, (later, want) in ways.items()}
    tried["a change of 1.2"] = Insider(later=change), first + TURN
    with secure(image, {}) as v:
        said_about(v, tried)


def test_a_change_that_means_nothing(image):
    """In 1.3 it can come at any time, also before the server has said that it
    is 1.3."""
    site = Site(context=context())
    early = Between(site.port, lambda n, one: record(20, b"\1") + one if n == 0
                    else one).site
    with secure(image, {443: early}) as v:
        assert ask(v, 443)[1] == came(b"hello\n")
    site.close()


def test_a_server_that_wants_to_begin_anew(image):
    """In 1.2 it may ask for that at any time, and we may say no."""
    def asking(times, end):
        def later(flow, rest):
            yield flow.write(DATA, b"one\n")
            for _ in range(times):
                yield flow.write(HANDSHAKE, message(AGAIN, b""))
            yield flow.write(DATA, b"two\n")
            yield flow.write(21, end)
        return later

    both, first = came(b"one\ntwo\n", ""), came(b"one\n", "")
    ways = {}
    for times, end, want in (
            (1, b"\1\0", both + "end"), (4, b"\1\0", both + "end"),
            (5, b"\1\0", first + RULES + "(a question too many)"),
            (1, b"\2\x28", both + "broken: it insists on beginning the "
             "encryption anew, and OctoOS doesn't do that")):
        ways[times, end] = Insider(later=asking(times, end), old=True), want
    with secure(image, {}) as v:
        said_about(v, ways)


def test_a_greeting_of_older_encryption(image):
    """In 1.2 most of it can be read by anybody, and so changed."""
    site = Site(context=context(versions=("TLSv1_2",) * 2,
                                ciphers="ECDHE+CHACHA20"))

    def only(i, change, kind=HANDSHAKE):
        return Between(site.port, lambda n, one: one if n != i else
                       record(kind, change(one[5:])))

    def key(at, *new):
        """In the message about the key: 4 bytes, the kind, the group, a size
        and the number."""
        return only(2, lambda m: m[:at] + bytes(new) + m[at + len(new):])

    def end(*new):
        return Insider(lambda one, m: [*new], old=True)

    ways = {
        "a kind of curve": (key(4, 1), NOT_OURS),
        "a curve that we don't have": (key(5, 0, 25), NOT_OURS),
        "another number": (key(20, 0, 0), "unproven: it can't prove that the "
                                          "certificate is its own"),
        "no number": (only(2, lambda m: message(KEY, b"\3\0\x1d\0" +
                                                m[8 + m[7]:])), NOT_OURS),
        "a number that is too long": (only(2, lambda m: message(
            KEY, b"\3\0\x1d\xff" + bytes(255) + m[8 + m[7]:])), NOT_OURS),
        "the proof of 1.3": (only(2, lambda m: message(PROOF, m[4:])), TURN),
        "the certificate of an RSA key": (
            only(1, lambda m: certificates_of("rsa")), NOT_OURS),
        "no certificate": (only(1, lambda m: message(11, bytes(3))),
                           "unproven: it has no certificate"),
        "no message about the key": (only(2, lambda m: message(14, b"")),
                                     TURN),
        "a last word with something in it": (
            only(3, lambda m: message(14, b"x")), LONG),
        "a change to something else": (only(4, lambda m: b"\2", 20), TURN),
        "no change": (only(4, lambda m: message(14, b"")), TURN),
        # All after it is encrypted, and the key is zero until there is one.
        "a change before the certificate": (Between(
            site.port, lambda n, one: record(20, b"\1") + one if n == 1
            else one), TURN),
        "a wrong end": (end((FINISHED, bytes(12))), CHANGED),
        "a short end": (end((FINISHED, bytes(11))), SENSE),
        "another end": (end((UPDATE, b"\0")), TURN),
    }
    with secure(image, {}) as v:
        said_about(v, {what: (one, came(b"", want))
                       for what, (one, want) in ways.items()})
        one = Insider(lambda one, m: m, old=True)
        v.peer.servers[443] = Bridge.to(one.site.port)
        assert ask(v, 443)[1] == came(b"hello\n")
        assert not site.asked
    site.close()


# ---- servers that are no good ------------------------------------------------


def hello_of(s):
    """Their first message: the number of the session in it."""
    head = s.recv(5, socket.MSG_WAITALL)
    body = s.recv(struct.unpack(">H", head[3:])[0], socket.MSG_WAITALL)
    return body[39:39 + body[38]]


def record(kind, data, version=b"\3\3"):
    return bytes([kind]) + version + struct.pack(">H", len(data)) + data


def server_hello(session, suite=0x1301, more=b"", version=b"\3\3",
                 random=b"r" * 32, packed=b"\0"):
    body = version + random + bytes([len(session)]) + session + \
        struct.pack(">H", suite) + packed + struct.pack(">H", len(more)) + more
    return b"\2" + struct.pack(">I", len(body))[1:] + body


RETRY = bytes.fromhex("cf21ad74e59a6111be1d8c021e65b891"
                      "c2a211167abb8c5e079e09e2c8a8339c")
NEW = b"\0\x2b\0\2\3\4"                                 # it is 1.3,
SHARE = b"\0\x33\0\x24\0\x1d\0\x20" + b"s" * 32         # and its share
SAFE = b"\xff\1\0\1\0"                                  # 1.2


def test_nonsense(image):
    """Servers that say one thing and then nothing more. (tls.c has been
    tried against many more of them than there is time for here.)"""
    turn = RULES + "(a message out of turn)"
    sense = RULES + "(a message that makes no sense)"
    offer = RULES + "(it chooses what we haven't offered)"
    asked = RULES + "(something we haven't asked for)"
    key = RULES + "(a wrong number for the key)"
    old = "foreign: it only has old encryption that isn't safe"
    none = "foreign: it knows no encryption that OctoOS knows"
    https = "foreign: what it says isn't encryption"
    early = "it hung up before the encryption was there"
    silent = "foreign: " + early

    def hello(**more):
        return lambda session: record(22, server_hello(
            more.pop("session", session), **more))

    ways = [
        (b"HTTP/1.1 400 Bad Request\r\n\r\n", https),
        (b"SSH-2.0-OpenSSH_9.6\r\n", https),
        (b"", silent),
        (b"\x16\3\3\0", silent),
        (record(21, b"\2\x28"), none),
        (record(21, b"\2\x46"), old),
        (record(21, b"\2\x70"), "broken: it doesn't know this name"),
        (record(21, b"\2\x50"),
         "broken: it has broken off the encryption (alert 80)"),
        (record(21, b"\1\0"), silent),
        (record(21, b"\1\x70") * 6, RULES + "(a warning too many)"),
        (record(21, b"\2"), turn),
        (record(20, b"\1") * 9, silent),                # it means nothing
        (record(20, b"\2"), turn),
        (record(23, b"data"), turn),
        (record(22, b""), RULES + "(a record with nothing in it)"),
        (record(22, b"\x0b\0\0\0"), turn),              # a certificate
        (record(22, b"\2\1\0\0"), RULES + "(a message that is too long)"),
        (b"\x16\3\3\x40\1", RULES + "(a record that is too long)"),
        (record(22, server_hello(b"", 0x2F, version=b"\3\1"), b"\3\1"), old),
        (hello(session=b"", suite=0xC02B, more=b""), old),
        (hello(session=b"", suite=0xC02B, more=SAFE, random=b"r" * 24 +
               b"DOWNGRD\0"), "unproven: somebody in between"),
        (hello(suite=0xC02B, more=SAFE), offer),        # our session
        (hello(session=b"", suite=0xC013, more=SAFE), offer),
        (hello(session=b"", suite=0xC02B, more=SAFE, random=RETRY), offer),
        (hello(session=b"", suite=0x1301, more=SAFE), offer),
        (hello(session=b"", suite=0xC02B, more=SAFE + SAFE),
         RULES + "(it says something twice)"),
        (hello(session=b"", suite=0xC02B, more=SAFE + b"\0\5\0\0"), asked),
        (hello(session=b"", suite=0xC02B,
               more=SAFE + b"\0\x10\0\5\0\3\2h2"), asked),
        (hello(session=b"", suite=0xC02B, more=b"\xff\1\0\2\1x"),
         RULES + "(it goes on with something old)"),
        (hello(more=NEW + SHARE + b"\0\x10\0\0"), asked),
        (hello(more=NEW), RULES + "(it leaves something out)"),
        (hello(more=NEW + SHARE[:-32] + bytes(32)), key),
        (hello(more=NEW + b"\0\x33\0\4\0\x17\0\0"), sense),
        (hello(more=NEW + b"\0\x33\0\5\0\x17\0\1x"), key),
        (hello(session=b"x" * 32, more=NEW + SHARE), offer),
        (hello(suite=0xC02B, more=NEW + SHARE), offer),
        (hello(more=NEW + SHARE, packed=b"\1"), offer),
        (hello(more=NEW + SHARE + b"\0"), sense),
        (lambda s: record(22, server_hello(s, more=NEW + SHARE) +
                          b"\x08\0\0\2\0\0"), turn),
        (hello(more=NEW + b"\0\x33\0\2\0\x1d", random=RETRY),
         RULES + "(it asks for what it has already)"),
        (hello(more=NEW, random=RETRY),
         RULES + "(it asks for what it has already)"),
        (hello(more=NEW + b"\0\x2c\x08\3\x08\1" + bytes(2049), random=RETRY),
         RULES + "(a cookie that is too large)"),
        (lambda s: record(22, server_hello(
            s, more=NEW + b"\0\x33\0\2\0\x17", random=RETRY)) +
         record(20, b"\1") + record(22, server_hello(
             s, more=NEW + b"\0\x33\0\2\0\x18", random=RETRY)), turn),
        (lambda s: record(22, server_hello(
            s, more=NEW + b"\0\x33\0\2\0\x17", random=RETRY)) +
         record(22, server_hello(s, suite=0x1303, more=NEW + SHARE)), offer),
        (lambda s: record(22, server_hello(
            s, more=NEW + b"\0\x33\0\2\0\x17", random=RETRY)),
         "broken: " + early),
    ]

    def server(what):
        def answer(s):
            session = hello_of(s)
            s.sendall(what(session) if callable(what) else what)
            s.shutdown(socket.SHUT_WR)
            while s.recv(4096):
                pass
        return Site(answer)

    sites = {443 + i: server(what) for i, (what, _) in enumerate(ways)}
    with secure(image, sites) as v:
        for i in range(0, len(ways), 9):
            some = ways[i:i + 9]
            found = ask(v, *range(443 + i, 443 + i + len(some)))
            for n, (what, want) in enumerate(some, 1):
                assert found[n].startswith(came(b"", want)), (i + n, found[n])


def test_a_silent_server_and_a_slow_one(image):
    """tls.h watches no clock, but says when something has come."""
    done = threading.Event()

    def silent(s):
        hello_of(s)
        done.wait(60)

    site = Site(context=context())

    class Slow(Between):
        """Everything comes in drops."""

        def serve(self, guest):
            real = guest.sendall

            class Drops:
                recv, shutdown = guest.recv, guest.shutdown

                @staticmethod
                def sendall(data):
                    for i in range(0, len(data), 7):
                        real(data[i:i + 7])
                        done.wait(0.002)
            super().serve(Drops)

    slow = Slow(site.port, lambda n, record: record).site
    with secure(image, {443: Site(silent), 444: slow}) as v:
        assert ask(v, 443, options="-w 100") == {
            1: "0 bytes, sum 0, no answer"}
        assert ask(v, 444, options="-w 3000") == {1: came(b"hello\n")}
    done.set()
    site.close()


def test_closed_at_any_moment(image):
    """Nothing is left of a connection, whatever it was doing."""
    big, go_on = pattern(200_000), threading.Event()

    def answer(s):
        s.sendall(big[:150_000])
        go_on.wait(60)          # so nobody is done before the last key
        s.sendall(big[150_000:])
        s.unwrap()

    with secure(image, {443 + i: Site(answer, context(
            ("good", "rsa", "ec")[i % 3],
            curve=("secp384r1", None)[i % 2])) for i in range(9)}) as v:
        v.cmd("net", 30)
        before = used(v)
        r = random.Random(3)
        for _ in range(6):
            go_on.clear()
            keys = r.sample("123456789", 7)
            start = v.mark = len(v.out)
            v.send("test/tls.elf -k " + " ".join(
                f"good.test:{443 + i}" for i in range(9)) + "\r")
            v.expect("ready", 30)
            for k in keys:
                v.run_for(r.random() / 10)
                v.send(k)
                v.expect(re.compile(rb"\n%d: [^\r]*, closed\r" % int(k)), 30)
            go_on.set()
            found = results(v.expect(PROMPT, 60).rsplit("octo:", 1)[0])
            assert len(found) == 2, v.out[start:]
            assert set(found.values()) == {came(big)}, found
        nothing_leaked(v, before)


def test_closed_after_every_few_steps(image):
    """Also while it reads the roots, of which there are as many as there will
    be on the disk: that isn't half done then for the next connection."""
    real = (ROOT / "certificates/roots.pem").read_bytes()
    for how in dict(), dict(versions=("TLSv1_2",) * 2, curve="secp384r1"):
        site = Site(b"hello\n", context(**how))
        with secure(image, {443: site}, trusted=real + pem("root")) as v:
            v.cmd("net", 30)
            before = used(v)
            assert ask(v, 443, options="-c 6")[1] == came(b"hello\n")
            assert len(site.asked) < 9 < len(site.errors)
            nothing_leaked(v, before)


def test_without_enough_memory(image):
    """However little there is: it works, or it says why not."""
    with secure(image, {443: Site(b"hello\n", context("rsa"))}) as v:
        seen = set()
        for room in (0, 10, 20, 24, 28, *range(30, 60, 3), 100):
            said = ask(v, 443, options=f"-m {room}")[1]
            why = said.split(", ", 2)[2]
            assert why in ("end", "no memory",
                           "poor: there isn't enough memory",
                           "poor: there isn't enough memory to check its "
                           "certificate"), (room, said)
            seen.add(why)
        assert why == "end" and len(seen) > 2, seen
