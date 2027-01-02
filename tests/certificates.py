"""Sites with https for the tests. The program openssl makes their certificates
when somebody needs the first one, in a directory of this run: nothing of them
is in the repository, and they fit to the day that CLOCK says."""

import atexit
import re
import shutil
import socket
import ssl
import subprocess
import tempfile
import threading
from contextlib import contextmanager
from pathlib import Path

from netpeer import Bridge, Peer
from octo import VM

CLOCK = "-rtc", "base=2026-12-29T14:05:00,clock=vm"
BEGIN, END = "20260301000000Z", "20270228235959Z"

CA = "basicConstraints=critical,CA:TRUE{}\nkeyUsage=critical,keyCertSign"
SITE = "keyUsage=critical,digitalSignature\nextendedKeyUsage=serverAuth\n" \
    "subjectAltName="


def ca(more="", path=""):
    return CA.format(path) + "\n" + more


def site(names, more=""):
    return SITE + names + "\n" + more


LONG = ("en.wikipedia.org.wiki.octopus.somebody.test",
        "en.wikipedia.org.wiki.the-octopus-and-what-it-eats.somebody.test")

# Each has a kind of key, somebody who has signed it (nobody: itself), what is
# in it, and perhaps other days, another hash, and the name of somebody else.
KINDS = {
    "root": ("rsa:4096", None, ca(path=",pathlen:1")),
    "root-ec": ("P-384", None, ca(), {"hash": "sha384"}),
    "root-old": ("P-256", None, ca(), {"end": "20260401000000Z"}),
    "stranger": ("P-256", None, ca()),
    "mid": ("P-256", "root", ca(path=",pathlen:0")),
    "mid-ec": ("P-384", "root-ec", ca(), {"hash": "sha384"}),
    "mid-rsa": ("rsa:2048", "root", ca()),
    "mid-old": ("P-256", "root", ca(), {"end": "20260401000000Z"}),
    "mid-below": ("P-256", "mid", ca()),
    "mid-deep": ("P-256", "mid-rsa", ca()),     # one too many for the root
    "mid-mail": ("P-256", "root", ca("extendedKeyUsage=emailProtection")),
    "mid-odd": ("P-256", "root", ca("1.2.3.4=critical,ASN1:NULL")),
    # It may sign, but not certificates; and one that says only by the way that
    # it is a CA.
    "mid-idle": ("P-256", "root", ca().replace("keyCertSign", "cRLSign")),
    "mid-soft": ("P-256", "root", ca().replace("critical,CA", "CA")),
    "mid-few": ("P-256", "root", ca(
        "nameConstraints=critical,permitted;DNS:few.test,"
        "excluded;DNS:not.few.test")),
    # good.test ends like that, but doesn't belong to it. Nothing is denied.
    "mid-end": ("P-256", "root", ca(
        "nameConstraints=critical,permitted;DNS:od.test")),
    # Only those whose name begins as its own.
    "mid-dir": ("P-256", "root", ca(
        "nameConstraints=critical,permitted;dirName:name")),
    # Some addresses only, and names as many as that; and one where nobody can
    # say what is meant.
    "mid-net": ("P-256", "root", ca(
        "nameConstraints=critical,permitted;IP:10.8.0.0/255.254.0.0,"
        "excluded;IP:10.9.128.0/255.255.128.0" +
        "".join(f",permitted;DNS:n{i}.test" for i in range(80)) +
        ",permitted;DNS:good.test")),
    "mid-mask": ("P-256", "root", ca(
        "nameConstraints=critical,excluded;IP:172.0.0.0/255.0.255.0")),
    "mid-crowd": ("P-256", "root", ca("nameConstraints=critical," + ",".join(
        f"excluded;DNS:n{i}.no.test" for i in range(900)))),

    "good": ("P-256", "mid", site("DNS:good.test,DNS:*.many.test,"
                                  "IP:10.9.0.1")),
    # Two sites of somebody.test.
    "long": ("P-256", "mid", site(",".join("DNS:" + name for name in LONG))),
    "ec": ("P-384", "mid-ec", site("DNS:good.test"), {"hash": "sha384"}),
    "rsa": ("rsa:2048", "mid-rsa", site("DNS:good.test")),
    "ended": ("P-256", "mid", site("DNS:good.test"),
              {"end": "20261201120000Z"}),
    "future": ("P-256", "mid", site("DNS:good.test"),
               {"begin": "20270110000000Z"}),
    "tomorrow": ("P-256", "mid", site("DNS:good.test"),
                 {"begin": "20261230010000Z"}),
    "later": ("P-256", "mid", site("DNS:good.test"),
              {"begin": "20261230030000Z"}),
    "today": ("P-256", "mid", site("DNS:good.test"),
              {"end": "20261229040000Z"}),
    "yesterday": ("P-256", "mid", site("DNS:good.test"),
                  {"end": "20261228230000Z"}),
    "lost": ("P-256", "stranger", site("DNS:good.test")),
    "alone": ("P-256", None, site("DNS:good.test")),
    "old-mid": ("P-256", "mid-old", site("DNS:good.test")),
    "old-root": ("P-256", "root-old", site("DNS:good.test")),
    "too-deep": ("P-256", "mid-below", site("DNS:good.test")),
    "by-deep": ("P-256", "mid-deep", site("DNS:good.test")),
    "by-site": ("P-256", "ec", site("DNS:good.test")),
    "by-odd": ("P-256", "mid-odd", site("DNS:good.test")),
    "by-idle": ("P-256", "mid-idle", site("DNS:good.test")),
    "by-soft": ("P-256", "mid-soft", site("DNS:good.test")),
    "by-mail": ("P-256", "mid-mail", site("DNS:good.test")),
    "few": ("P-256", "mid-few", site("DNS:www.few.test")),
    "more": ("P-256", "mid-few", site("DNS:good.test,DNS:www.few.test")),
    "not-few": ("P-256", "mid-few", site("DNS:www.not.few.test")),
    # That is not.few.test, too.
    "any-few": ("P-256", "mid-few", site("DNS:*.few.test")),
    # It has the same name as the one who vouches for it.
    "same": ("P-256", "mid-few", site("DNS:good.test"),
             {"called": "mid-few"}),
    "end": ("P-256", "mid-end", site("DNS:good.test")),
    "dir": ("P-256", "mid-dir", site("DNS:good.test"), {"called": "mid-dir"}),
    "not-dir": ("P-256", "mid-dir", site("DNS:good.test")),
    "net": ("P-256", "mid-net", site("DNS:good.test,IP:10.9.0.1" + "".join(
        f",DNS:www.n{i}.test" for i in range(80)))),
    "not-net": ("P-256", "mid-net", site("DNS:good.test,IP:10.10.0.1")),
    "no-net": ("P-256", "mid-net", site("DNS:good.test,IP:10.9.129.1")),
    # The first limit of mid-net, and what is behind it: n0.test. Only the size
    # says that it isn't an address like that.
    "long-net": ("P-256", "mid-net", site(
        "DNS:good.test,IP:a08:0:fffe:0:3009:8207:6e30:2e74")),
    # Two names that nobody can compare with a limit: with a letter that isn't
    # one, and with a size that says more than there is.
    "odd-name": ("P-256", "mid-net", site("DNS:good.test,DNS:a_b.good.test")),
    "cut-name": ("P-256", "mid-net", site(
        f"DER:30:0d:82:09:{b'good.test'.hex(':')}:82:05")),
    "by-mask": ("P-256", "mid-mask", site("DNS:good.test")),
    "crowd": ("P-256", "mid-crowd", site("DNS:good.test" + "".join(
        f",DNS:n{i}.test" for i in range(900)))),
    "all": ("P-256", "mid", site("DNS:*.test")),
    "nameless": ("P-256", "mid", "keyUsage=digitalSignature"),
    # None of these is the name of a site, or its address: 48.49.50.51 is
    # written like 0123, and the other one has more bytes.
    "other": ("P-256", "mid", site("URI:good.test,email:good.test,URI:0123,"
                                   "IP:3031:3233::")),
    # The size of the name leads out of the list, to the name in the next
    # extension; and that of the other one even the size of the size.
    "beyond": ("P-256", "mid", site(
        "DER:30:02:82:09", f"1.2.3.4=DER:82:09:{b'good.test'.hex(':')}")),
    "far-beyond": ("P-256", "mid", site("DER:30:02:82:83")),
    "client": ("P-256", "mid", "extendedKeyUsage=clientAuth\n"
                               "subjectAltName=DNS:good.test"),
    "any": ("P-256", "mid", "extendedKeyUsage=anyExtendedKeyUsage\n"
                            "subjectAltName=DNS:good.test"),
    "authority": ("P-256", "mid-ec", ca("subjectAltName=DNS:good.test")),
    "both": ("P-256", "mid-ec", ca("subjectAltName=DNS:good.test").replace(
        "keyCertSign", "keyCertSign,digitalSignature")),
    "encrypts": ("P-256", "mid", "keyUsage=keyEncipherment\n"
                                 "subjectAltName=DNS:good.test"),
    "signs": ("P-256", "mid", site("DNS:good.test").replace(
        "digitalSignature", "digitalSignature,keyCertSign")),
    "odd": ("P-256", "mid", site("DNS:good.test",
                                 "1.2.3.4=critical,ASN1:NULL")),
    "p521": ("P-521", "mid", site("DNS:good.test")),
    "short": ("rsa:1024", "mid", site("DNS:good.test")),
    "sha1": ("P-256", "mid-rsa", site("DNS:good.test"), {"hash": "sha1"}),
}

CONFIG = """[ca]
default_ca=it
[it]
new_certs_dir=.
database=index
rand_serial=yes
policy=any
unique_subject=no
default_md=sha256
email_in_dn=no
[any]
commonName=supplied
[req]
prompt=no
distinguished_name=name
[name]
commonName={name}
[in_it]
{text}
"""

making = threading.Lock()
made = []


def openssl(*args, cwd=None):
    r = subprocess.run(["openssl", *args], cwd=cwd, capture_output=True)
    assert r.returncode == 0, (args, r.stderr.decode())


def make(folder, name, kind, by, text, called=None, **options):
    (folder / f"{name}.config").write_text(
        CONFIG.format(name=called or name, text=text))
    key = ["-newkey", kind] if kind.startswith("rsa") else \
        ["-newkey", "ec", "-pkeyopt", f"ec_paramgen_curve:{kind}"]
    openssl("req", "-new", *key, "-nodes", "-config", f"{name}.config",
            "-sha256", "-keyout", f"{name}.key", "-out", f"{name}.csr",
            cwd=folder)
    sign(folder, name, by, f"{name}.pem", **options)


def sign(folder, name, by, out, hash="sha256", begin=BEGIN, end=END, more=()):
    """`by` vouches for the key of `name`; it can also be a second one."""
    # Of all commands of openssl, only this one can choose the days.
    openssl("ca", "-batch", "-notext", "-config", f"{name}.config",
            "-extensions", "in_it", "-md", hash, "-startdate", begin,
            "-enddate", end, "-in", f"{name}.csr",
            "-keyfile", f"{by or name}.key",
            *(["-cert", f"{by}.pem"] if by else ["-selfsign"]),
            *more, "-out", out, cwd=folder)


def certificates():
    """The directory with NAME.pem and NAME.key of all of KINDS."""
    with making:
        if not made:
            folder = Path(tempfile.mkdtemp(prefix="octo-ca-"))
            atexit.register(shutil.rmtree, folder, True)
            (folder / "index").touch()
            for name, (kind, by, text, *options) in KINDS.items():
                make(folder, name, kind, by, text, **dict(*options))
            made.append(folder)
    return made[0]


def pem(*names):
    return b"".join((certificates() / f"{name}.pem").read_bytes()
                    for name in names)


def roots():
    """What the machine needs as /bin/roots.pem."""
    return b"# Only for a test\n" + pem("root") + b"\n# Another\r\n" + \
        pem("root-ec").replace(b"\n", b"\r\n") + pem("root-old")


def chain(name):
    """The certificates that a site sends, without the root."""
    names = [name]
    while (by := KINDS[names[-1]][1]) and KINDS[by][1]:
        names.append(by)
    return pem(*names)


def context(name="good", sends=None, versions=("TLSv1_2", "TLSv1_3"),
            ciphers=None, curve=None, **more):
    """What Python's ssl needs to be the site with this certificate. It sends
    those in `sends`, if that isn't the chain."""
    c = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    with tempfile.NamedTemporaryFile(dir=certificates()) as f:
        f.write(chain(name) if sends is None else sends)
        f.flush()
        # OpenSSL is as strict as we are, but the tests want to be wrong.
        c.set_ciphers("DEFAULT:@SECLEVEL=0")
        c.load_cert_chain(f.name, certificates() / f"{name}.key")
    c.minimum_version, c.maximum_version = (ssl.TLSVersion[v]
                                            for v in versions)
    if ciphers:
        c.set_ciphers(ciphers + ":@SECLEVEL=0")
    if curve:
        c.set_ecdh_curve(curve)
    c.set_alpn_protocols(["h2", "http/1.1"])
    for key, value in more.items():
        setattr(c, key, value)
    return c


class Site:
    """A server on this computer. It answers each request, up to an empty line,
    with `answer`: bytes, or what a function makes of the connection, or a dict
    has one of these for "host/path". Without a context there is no encryption,
    and `answer` gets the bare socket."""

    NOTHING = b"HTTP/1.1 404 No\r\nContent-Length: 0\r\n\r\n"

    def __init__(self, answer=b"hello\n", context=None):
        self.answer, self.context = answer, context
        self.asked, self.errors = [], []
        self.said = []          # the version, the cipher, and the protocol
        self.socket = socket.create_server(("127.0.0.1", 0))
        self.port = self.socket.getsockname()[1]
        self.thread = threading.Thread(target=self.run, daemon=True)
        self.thread.start()

    def close(self):
        """Not while the thread waits for a connection: when the process is
        stopped for a moment, Linux begins that call again, and then the number
        of this socket can be that of another test's server."""
        self.socket.shutdown(socket.SHUT_RDWR)
        self.thread.join()
        self.socket.close()

    def run(self):
        while True:
            try:
                s, _ = self.socket.accept()
            except OSError:
                return
            threading.Thread(target=self.serve, args=(s,), daemon=True).start()

    def serve(self, s):
        with s:
            try:
                s.settimeout(60)
                s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
                if not self.context:
                    self.answer(s)
                    return
                s = self.context.wrap_socket(s, server_side=True)
                self.said.append((s.version(), s.cipher()[0],
                                  s.selected_alpn_protocol()))
                head = b""
                while not head.endswith(b"\r\n\r\n"):
                    got = s.recv(4096)
                    if not got:
                        return
                    head += got
                self.asked.append(head.decode("latin1"))
                answer = self.answer
                if isinstance(answer, dict):
                    path, host = re.match(r"GET (\S+) .*\r\nHost: (\S+)",
                                          self.asked[-1]).groups()
                    answer = answer.get(host + path, self.NOTHING)
                if callable(answer):
                    answer(s)
                else:
                    s.sendall(answer)
                    s.unwrap()
            except OSError as error:        # what the guest does to it
                self.errors.append(error)


@contextmanager
def secure(image, sites, names=(), trusted=None, args=(), setup=None):
    """A machine whose /bin/roots.pem knows our roots, on a wire that ends in
    this program: port N of any host is sites[N], a Site or the port of some
    other server on this computer. There are good.test and what is in names."""
    def prepare(v):
        v.put("/bin/roots.pem", roots() if trusted is None else trusted)
        if setup:
            setup(v)

    with Peer(names=dict.fromkeys(["good.test", *names], Peer.IP)) as p:
        for port, to in sites.items():
            p.servers[port] = Bridge.to(getattr(to, "port", to))
        try:
            with VM(image, args=[*p.args, *CLOCK, *args], fds=p.fds,
                    setup=prepare) as v:
                v.peer = p
                yield v
        finally:
            for to in sites.values():
                if isinstance(to, Site):
                    to.close()
