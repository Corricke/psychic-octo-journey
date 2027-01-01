"""The ciphers, hashes, curves and signatures of user/tls, in OctoOS itself:
known answers from the standards, and all ways in which something is refused.
What the right answer is, Python's own numbers say, or `openssl`."""

import hashlib
import hmac
import random
import subprocess

from functools import cache

from octo import VM

KINDS = 256, 384, 512


def answers(image, questions):
    """What tests/user/ciphers.c says to each of them."""
    text = "".join(q + "\n" for q in questions).encode()
    with VM(image, setup=lambda v: v.put("/questions", text)) as v:
        v.cmd("test/ciphers.elf < questions > answers", 100)
        v.poweroff()
        return v.disk_file("/answers").decode().split("\n")[:-1]


def ask(image, pairs):
    """Pairs of a question and its right answer"""
    got = answers(image, [question for question, _ in pairs])
    assert len(got) == len(pairs), got[-3:]
    for (question, right), answer in zip(pairs, got):
        assert answer == right, (question, right, answer)


def mac(kind, key, text):
    return hmac.new(key, text, f"sha{kind}").digest()


def digest(kind, text):
    return hashlib.new(f"sha{kind}", text).digest()


# ---- hashes ----------------------------------------------------------------

def test_hashes(image):
    abc = b"abc".hex()
    long = (b"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq").hex()
    ask_for = [         # FIPS 180-4, the examples
        (f"hash 256 {abc}", "ba7816bf8f01cfea414140de5dae2223"
                            "b00361a396177a9cb410ff61f20015ad"),
        (f"hash 256 {long}", "248d6a61d20638b8e5c026930c3e6039"
                             "a33ce45964ff2167f6ecedd419db06c1"),
        (f"hash 384 {abc}", "cb00753f45a35e8bb5a03d699ac65007272c32ab0eded163"
                            "1a8b605a43ff5bed8086072ba1e7cc2358baeca134c825a7"),
        (f"hash 512 {abc}", "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea2"
                            "0a9eeee64b55d39a2192992a274fc1a836ba3c23a3feebbd"
                            "454d4423643ce80e2a9ac94fa54ca49f"),
    ]
    for kind in KINDS:
        ask_for.append((f"hash {kind} -", digest(kind, b"").hex()))
        # Every size up to 300, from a hash that is copied and goes on.
        text = random.Random(kind).randbytes(300)
        all_of_them = b"".join(digest(kind, text[:n]) for n in range(1, 301))
        ask_for.append((f"again {kind} {text.hex()}",
                        digest(kind, all_of_them).hex()))
        ask_for.append((f"hash {kind} {(text * 30).hex()}",
                        digest(kind, text * 30).hex()))
    ask(image, ask_for)


def test_keys_from_hashes(image):
    ask_for = [
        # RFC 4231, 4.2 and 4.7
        (f"hmac 256 {'0b' * 20} {b'Hi There'.hex()}",
         "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7"),
        (f"hmac 384 {'aa' * 131} " + b"Test Using Larger Than Block-Size Key "
         b"- Hash Key First".hex(),
         "4ece084485813e9088d2c63a041bc5b44f9ef1012a2b588f3cd11f05033ac4c6"
         "0c2ef6ab4030fe8296248df163f44952"),
        # RFC 5869, A.1
        (f"extract 256 000102030405060708090a0b0c {'0b' * 22}",
         "077709362c2e32df0ddc3f0dc47bba6390b6c73bb50f9c3122ec844ad7c2b3e5"),
        ("expand 256 077709362c2e32df0ddc3f0dc47bba6390b6c73bb50f9c3122ec844a"
         "d7c2b3e5 f0f1f2f3f4f5f6f7f8f9 42",
         "3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf"
         "34007208d5b887185865"),
        # RFC 8448, 3: the first secrets of a connection
        (f"extract 256 - {'00' * 32}",
         "33ad0a1c607ec03b09e6cd9893680ce210adf300aa1f2660e1b22e10f170f92a"),
        ("label 256 33ad0a1c607ec03b09e6cd9893680ce210adf300aa1f2660e1b22e10"
         f"f170f92a derived {digest(256, b'').hex()} 32",
         "6f2615a108c702c5678f54fc9dbab69716c076189c48250cebeac3576c3611ba"),
    ]
    rnd = random.Random(2)
    for kind in KINDS:
        size = kind // 8
        for key_size in 1, size, 127, 128, 129, 64, 65, 200:
            key, text = rnd.randbytes(key_size), rnd.randbytes(key_size + 3)
            ask_for.append((f"hmac {kind} {key.hex()} {text.hex()}",
                            mac(kind, key, text).hex()))
        secret, info = rnd.randbytes(size), rnd.randbytes(48)
        for n in 1, size - 1, size, size + 1, 500:
            # RFC 5869, 2.3; RFC 8446, 7.1; and RFC 5246, 5
            def expand(info):
                out = block = b""
                while len(out) < n:
                    count = bytes([len(out) // size + 1])
                    block = mac(kind, secret, block + info + count)
                    out += block
                return out[:n].hex()
            ask_for.append((f"expand {kind} {secret.hex()} {info.hex()} {n}",
                            expand(info)))
            label = n.to_bytes(2, "big") + b"\x12tls13 c hs traffic" + b"\x30"
            ask_for.append((f"label {kind} {secret.hex()} c_hs_traffic "
                            f"{info.hex()} {n}", expand(label + info)))
            ask_for.append((f"label {kind} {secret.hex()} key - {n}",
                            expand(n.to_bytes(2, "big") + b"\x09tls13 key\0")))
            out, a, seed = b"", b"master secret" + info, b"master secret" + info
            while len(out) < n:
                a = mac(kind, secret, a)
                out += mac(kind, secret, a + seed)
            ask_for.append((f"prf {kind} {secret.hex()} master_secret "
                            f"{info.hex()} {n}", out[:n].hex()))
    ask(image, ask_for)


# ---- ciphers ---------------------------------------------------------------

LADIES = (b"Ladies and Gentlemen of the class of '99: If I could offer you "
          b"only one tip for the future, sunscreen would be it.").hex()

# name, key, nonce, extra, text, encrypted, tag
SEALED = [
    # Test cases 1, 2, 4, 13 and 16 of GCM, which SP 800-38D refers to
    ("aes128", "00" * 16, "00" * 12, "-", "-", "",
     "58e2fccefa7e3061367f1d57a4e7455a"),
    ("aes128", "00" * 16, "00" * 12, "-", "00" * 16,
     "0388dace60b6a392f328c2b971b2fe78", "ab6e47d42cec13bdf53a67b21257bddf"),
    ("aes128", "feffe9928665731c6d6a8f9467308308", "cafebabefacedbaddecaf888",
     "feedfacedeadbeeffeedfacedeadbeefabaddad2",
     "d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a72"
     "1c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39",
     "42831ec2217774244b7221b784d0d49ce3aa212f2c02a4e035c17e2329aca12e"
     "21d514b25466931c7d8f6a5aac84aa051ba30b396a0aac973d58e091",
     "5bc94fbc3221a5db94fae95ae7121a47"),
    ("aes256", "00" * 32, "00" * 12, "-", "-", "",
     "530f8afbc74536b9a963b4f1c4cb738b"),
    ("aes256", "feffe9928665731c6d6a8f9467308308" * 2,
     "cafebabefacedbaddecaf888", "feedfacedeadbeeffeedfacedeadbeefabaddad2",
     "d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a72"
     "1c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39",
     "522dc1f099567d07f47f37a32a84427d643a8cdcbfe5c0c97598a2bd2555d1aa"
     "8cb08e48590dbb3da7b08b1056828838c5f61e6393ba7a0abcc9f662",
     "76fc6ece0f4e1768cddf8853bb2d551b"),
    # RFC 8439, 2.8.2
    ("chacha", bytes(range(0x80, 0xA0)).hex(), "070000004041424344454647",
     "50515253c0c1c2c3c4c5c6c7", LADIES,
     "d31a8d34648e60db7b86afbc53ef7ec2a4aded51296e08fea9e2b5a736ee62d6"
     "3dbea45e8ca9671282fafb69da92728b1a71de0a9e060b2905d6a5b67ecd3b36"
     "92ddbd7f2d778b8c9803aee328091b58fab324e4fad675945585808b4831d7bc"
     "3ff4def08e4b7a9de576d26586cec64b6116",
     "1ae10b594f09e26a7e902ecbd0600691"),
]


def test_ciphers(image):
    ask_for = []
    for name, key, nonce, extra, text, sealed, tag in SEALED:
        for piece in 0, 64, 128:
            ask_for.append((f"seal {name} {key} {nonce} {extra} {text} "
                            f"{piece}", f"{sealed} {tag}"))
            ask_for.append((f"unseal {name} {key} {nonce} {extra} "
                            f"{sealed or '-'} {tag} {piece}",
                            text.strip("-")))
        # Any bit that isn't as it was, of all that goes into it.
        for bit in range(0, 128, 9):
            def other(text):
                if text in ("", "-"):
                    return "-"
                n = int(text, 16) ^ 1 << bit % (4 * len(text))
                return f"{n:0{len(text)}x}"
            for changed in ((key, nonce, extra, sealed or "-", other(tag)),
                            (key, nonce, extra, other(sealed), tag),
                            (key, nonce, other(extra), sealed or "-", tag),
                            (key, other(nonce), extra, sealed or "-", tag),
                            (other(key), nonce, extra, sealed or "-", tag)):
                if changed != (key, nonce, extra, sealed or "-", tag):
                    ask_for.append((f"unseal {name} {' '.join(changed)} "
                                    f"{bit % 2 * 64}", "wrong"))
    # Of every size, whole and in pieces: the same, and there and back.
    rnd = random.Random(3)
    with_tags = {}
    for name, size in ("aes128", 16), ("aes256", 32), ("chacha", 32):
        key, nonce = rnd.randbytes(size).hex(), rnd.randbytes(12).hex()
        for n in (*range(1, 70, 3), 127, 128, 129, 255, 1000):
            text, extra = rnd.randbytes(n).hex(), rnd.randbytes(n % 40).hex()
            with_tags[f"{name} {key} {nonce} {extra or '-'} {text}"] = text
    sealed = answers(image, [f"seal {q} {piece}" for q in with_tags
                             for piece in (0, 64)])
    for i, (question, text) in enumerate(with_tags.items()):
        assert sealed[2 * i] == sealed[2 * i + 1], question
        assert len(sealed[2 * i]) == len(text) + 33, question
        begin = question.rsplit(" ", 1)[0]
        ask_for.append((f"unseal {begin} {sealed[2 * i]} {i % 2 * 64}", text))
    ask(image, ask_for)


# ---- keys for two ----------------------------------------------------------

class Curve:
    """y^2 = x^3 - 3x + b, as in school: slow, and with nothing to hide."""

    def __init__(self, name, bits, p, n, b, x, y):
        self.name, self.size = name, bits // 8
        self.p, self.n, self.b, self.g = p, n, b, (x, y)

    def add(self, a, b):
        if not a or not b:
            return a or b
        (x1, y1), (x2, y2), p = a, b, self.p
        if x1 == x2 and (y1 + y2) % p == 0:
            return None
        if a == b:
            slope = (3 * x1 * x1 - 3) * pow(2 * y1, -1, p)
        else:
            slope = (y2 - y1) * pow(x2 - x1, -1, p)
        x = (slope * slope - x1 - x2) % p
        return x, (slope * (x1 - x) - y1) % p

    @cache
    def times(self, k, point=None):
        total, point = None, point or self.g
        for bit in f"{k % self.n:b}":
            total = self.add(total, total)
            if bit == "1":
                total = self.add(total, point)
        return total

    def point(self, x):
        """The next point from x on."""
        while True:
            square = (x**3 - 3 * x + self.b) % self.p
            y = pow(square, (self.p + 1) // 4, self.p)
            if y * y % self.p == square:
                return x, y
            x += 1

    def sent(self, point, size=None):
        size = size or self.size
        return "04" + "".join(f"{v:0{2 * size}x}" for v in point)


P256 = Curve("p256", 256, 2**256 - 2**224 + 2**192 + 2**96 - 1,
             0xffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632551,
             0x5ac635d8aa3a93e7b3ebbd55769886bc651d06b0cc53b0f63bce3c3e27d2604b,
             0x6b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296,
             0x4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5)
P384 = Curve("p384", 384, 2**384 - 2**128 - 2**96 + 2**32 - 1,
             0xffffffffffffffffffffffffffffffffffffffffffffffffc7634d81f4372ddf
             << 128 | 0x581a0db248b0a77aecec196accc52973,
             0xb3312fa7e23ee7e4988e056be3f82d19181d9c6efe8141120314088f5013875a
             << 128 | 0xc656398d8a2ed19d2a85c8edd3ec2aef,
             0xaa87ca22be8b05378eb1c71ef320ad746e1d3b628ba79b9859f741e082542a38
             << 128 | 0x5502f25dbf55296c3a545e3872760ab7,
             0x3617de4a96262c6f5d9e98bf9292dc29f8f41dbd289a147ce9da3113b5f0b8c0
             << 128 | 0x0a60b1ce1d7e819d7a431d7c90ea0e5f)


def x25519(k, u):
    """RFC 7748, 5, with numbers of any size."""
    p = 2**255 - 19
    k = k & ~7 & ~(1 << 255) | 1 << 254
    u = (u & ~(1 << 255)) % p
    x2, z2, x3, z3 = 1, 0, u, 1
    for i in range(254, -1, -1):
        if k >> i & 1:
            x2, z2, x3, z3 = x3, z3, x2, z2
        a, b, c, d = x2 + z2, x2 - z2, x3 + z3, x3 - z3
        x3, z3 = pow(d * a + c * b, 2, p), u * pow(d * a - c * b, 2, p) % p
        e = a * a - b * b
        x2, z2 = a * a * b * b % p, e * (a * a + 121665 * e) % p
        if k >> i & 1:
            x2, z2, x3, z3 = x3, z3, x2, z2
    return (x2 * pow(z2, -1, p) if z2 else 0) % p


def test_x25519(image):
    # RFC 7748: 5.2, and 6.1
    ask_for = [
        ("exchange x25519 77076d0a7318a57d3c16c17251b26645"
         "df4c2f87ebc0992ab177fba51db92c2a "
         "de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f",
         "8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a "
         "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742"),
    ]
    given = [
        ("a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4",
         "e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c",
         "c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552"),
        ("4b66e9d4d1b4673c5ad22691957d6af5c11b6421e0ea01d42ca4169e7918ba0d",
         "e5210f12786811d3f4b7959d0538ae2c31dbe7106fc03c3efc4cd549c715a493",
         "95cbde9476e8907d7aade45cb4b873f88b595a68799fa152e6f8f7647aac7957"),
    ]
    for k, u, secret in given:
        assert x25519(*(int.from_bytes(bytes.fromhex(n), "little")
                        for n in (k, u))).to_bytes(32, "little").hex() == secret

    p, rnd = 2**255 - 19, random.Random(4)
    small = int.from_bytes(bytes.fromhex(
        "e0eb7a7c3b41b8ae1656e3faf19fc46ada098deb9c32b1fd866205165f49b800"),
        "little")
    others = [int.from_bytes(bytes.fromhex(u), "little") for _, u, _ in given]
    # Numbers of p and more are the same as without p, and the highest bit
    # doesn't count. Those of a small order lead to 0.
    others += [2, 5, p - 2, p + 2, p + 9, 2**255 + 9, 2**255 - 1, 2**256 - 1,
               2**32, 2**224 - 1, 0, 1, p - 1, p, p + 1, small,
               rnd.getrandbits(256), rnd.getrandbits(256)]
    for i, u in enumerate(others):
        k = (int.from_bytes(bytes.fromhex(given[i % 2][0]), "little")
             if i < 4 else [0, 2**256 - 1, rnd.getrandbits(256)][i % 3])
        secret = x25519(k, u)
        ask_for.append((
            "exchange x25519 " + " ".join(v.to_bytes(32, "little").hex()
                                          for v in (k, u)),
            x25519(k, 9).to_bytes(32, "little").hex() + " " +
            (secret.to_bytes(32, "little").hex() if secret else "refused")))
    assert sum("refused" in a for _, a in ask_for) == 6
    question = ask_for[0][0]
    for wrong in question[:-2], question + "00", question[:-64] + "-":
        ask_for.append((wrong, ask_for[0][1].split(" ")[0] + " refused"))
    ask(image, ask_for)


def test_ecdh(image):
    # RFC 5903, 8.1 and 8.2
    known = [
        (P256,
         0xc88f01f510d9ac3f70a292daa2316de544e9aab8afe84049c62a9c57862d1433,
         0xc6ef9c5d78ae012a011164acb397ce2088685d8f06bf9be0b283ab46476bee53,
         0xd6840f6b42f6edafd13116e0e12565202fef8e9ece7dce03812464d04b9442de),
        (P384,
         0x099f3c7034d4a2c699884d73a375a67f7624ef7c6b3c0f160647b67414dce655
         << 128 | 0xe35b538041e649ee3faef896783ab194,
         0x41cb0779b4bdb85d47846725fbec3c9430fab46cc8dc5060855cc9bda0aa2942
         << 128 | 0xe0308312916b8ed2960e4bd55a7448fc,
         0x11187331c279962d93d604243fd592cb9d0a926f422e47187521287e7156c5c4
         << 128 | 0xd603135569b9e9d09cf5d4a270f59746),
    ]
    ask_for = []
    for curve, one, two, secret in known:
        n, p, size = curve.n, curve.p, 2 * curve.size
        assert curve.times(two, curve.times(one))[0] == secret

        def exchange(k, theirs, what=None):
            if isinstance(theirs, tuple):
                what = what or f"{curve.times(k, theirs)[0]:0{size}x}"
                theirs = curve.sent(theirs)
            ask_for.append((f"exchange {curve.name} {k:0{size}x} {theirs}",
                            f"{curve.sent(curve.times(k))} {what}"))
        point = curve.times(two)
        exchange(one, point)
        exchange(two, curve.times(one))
        runs = int(("f" * 9 + "0" * 9) * 5 + "00000000ffffffff", 16) % n
        for k in 1, 2, n - 1, n - 2, n // 2, runs, 2**(4 * size - 40):
            exchange(k, point)
        # Points at the ends of the curve, and the first one of all.
        for theirs in curve.g, curve.point(0), curve.point(p - 60):
            exchange(one, theirs)
        x, y = point
        for wrong in ((x, y ^ 1), (x ^ 1, y), (x, 0), (0, 0), (p, y), (x, p),
                      (x, p + 1)):
            exchange(one, wrong, "refused")
        # x + p is still a number of that size here, and must not do.
        small = curve.point(5)
        exchange(one, small)
        exchange(one, (small[0] + p, small[1]), "refused")
        good = curve.sent(point)
        for wrong in ("-", "00", good[:-2], good + "00", "05" + good[2:],
                      f"0{2 + y % 2}{x:0{size}x}",
                      f"0{6 + y % 2}" + good[2:]):
            exchange(one, wrong, "refused")
        for k in 0, n:                  # no key at all
            ask_for.append((f"exchange {curve.name} {k:0{size}x} {good}",
                            "no"))
    ask(image, ask_for)


def test_random_keys(image):
    """Two sides with keys of their own find the same secret. The keys are
    others every time, and after a start as well."""
    seen = []
    for _ in range(2):
        for line in answers(image, 3 * ["both x25519", "both p256",
                                        "both p384"]):
            right, public = line.split()
            assert right == "11111111", line
            seen.append(public[2:66])
    assert len(set(seen)) == len(seen) == 18, seen


# ---- signatures ------------------------------------------------------------

def der(n, more=b""):
    """n as an INTEGER; more in front of it makes it wrong."""
    text = more + n.to_bytes(n.bit_length() // 8 + 1, "big")
    return bytes([2, len(text)]) + text


def signature(r, s):
    text = der(r) + der(s)
    return (bytes([0x30, len(text)]) + text).hex()


def test_ecdsa(image):
    # RFC 6979, A.2.5 and A.2.6, with the message "sample"
    known = [
        (P256, 256,
         0xc9afa9d845ba75166b5c215767b1d6934e50c3db36e89b127b8a622b120f6721,
         0xefd48b2aacb6a8fd1140dd9cd45e81d69d2c877b56aaf991c34d0ea84eaf3716,
         0xf7cb1c942d657c41d436c7a1b6e29f65f3e900dbb9aff4064dc4ab2f843acda8),
        (P384, 384,
         0x6b9d3dad2e1b8c1c05b19875b6659f4de23c3b667bf297ba9aa47740787137d8
         << 128 | 0x96d5724e4c70a825f872c9ea60d2edf5,
         0x94edbb92a5ecb8aad4736e56c691916b3f88140666ce9fa73d64c4ea95ad133c
         << 128 | 0x81a648152e44acf96e36dd1e80fabe46,
         0x99ef4aeb15f178cea1fe40db2603138f130e740a19624526203b6351d0a3a94f
         << 128 | 0xa329c145786e679e7b82c71a38628ac8),
    ]
    ask_for = []
    for curve, kind, d, r, s in known:
        n, p, bits = curve.n, curve.p, 8 * curve.size
        public = curve.times(d)

        def check(right, digest, sent, point=None):
            if isinstance(point or public, tuple):
                point = curve.sent(point or public)
            ask_for.append((f"ecdsa {curve.name} {point} {digest.hex() or '-'}"
                            f" {sent or '-'}", "right" if right else "wrong"))
        sample = digest(kind, b"sample")
        good = signature(r, s)
        check(True, sample, good)
        check(True, sample, signature(r, n - s))
        check(False, digest(kind, b"test"), good)
        check(False, sample, good, curve.times(d + 1))
        check(False, sample, signature(s, r))

        # Digests that are longer and shorter than the order, and one that is
        # larger. Only its first bits count.
        def sign(digest, k):
            e = int.from_bytes(digest[:curve.size], "big")
            r = curve.times(k)[0] % n
            return signature(r, pow(k, -1, n) * (e + r * d) % n)
        for text in (*(digest(k, b"sample") for k in KINDS), b"\xff" * 64,
                     bytes(64), b"\1", b""):
            check(True, text, sign(text, 0x1234567))
        text = digest(512, b"sample")
        check(True, text[:-1] + b"\0", sign(text, 77))
        check(False, b"\0" + text[1:], sign(text, 77))

        # What comes together at the end: r = x of u G + v Q, for u and v of
        # our choice. The same point twice, none at all, no G.
        for u, v in ((5 * d, 5), (-5 * d, 5), (0, 9), (1, 1), (n - 1, n - 1)):
            x = curve.times(u + v * d)
            r2 = x[0] % n if x else 5
            s2 = r2 * pow(v, -1, n) % n
            e = u * s2 % n
            check(x, e.to_bytes(curve.size, "big"), signature(r2, s2))
        # An x that is larger than n: r is what is left of it.
        far = curve.point(n + 1)
        assert n < far[0] < p
        point = curve.times(pow(3, -1, n), curve.add(far, curve.times(-7)))
        r2 = far[0] - n
        s2 = r2 * pow(3, -1, n) % n
        text = (7 * s2 % n).to_bytes(curve.size, "big")
        check(True, text, signature(r2, s2), point)
        check(False, text, signature(r2 + 1, s2), point)

        # Numbers that aren't from 1 to n - 1
        for wrong in ((0, s), (r, 0), (0, 0), (n, s), (r, n), (r + n, s),
                      (r, s + n), (r, 2**(bits + 8) + s)):
            check(False, sample, signature(*wrong))
        # Anything but the one way to write them down
        text = bytes.fromhex(good)
        body = text[2:]
        minus = (r | 1 << bits - 1).to_bytes(curve.size, "big")
        for wrong in ("", "30", "3000", good[:-2], good + "00", "31" + good[2:],
                      "3081" + good[2:],
                      bytes([0x30, len(body) + 2]).hex() + body.hex() + "0500",
                      bytes([0x30, len(body) + 1]).hex() + body.hex(),
                      *((bytes([0x30, len(b)]) + b).hex() for b in (
                          der(r, b"\0") + der(s), der(r) + der(s, b"\0"),
                          bytes([2, len(minus)]) + minus + der(s),
                          b"\2\0" + der(s), der(r) + b"\2\0",
                          b"\3" + der(r)[1:] + der(s), der(r), b"\2",
                          b"\2\5\1", der(r) + b"\2\x7f" + bytes(9)))):
            check(False, sample, wrong)
        point = curve.sent(public)
        for wrong in ("-", point[:-2], "02" + point[2:],
                      curve.sent((public[0], public[1] ^ 1)),
                      curve.sent((p, public[1]))):
            check(False, sample, good, wrong)
    ask_for.append((f"ecdsa x25519 {'00' * 32} {'00' * 32} 3006020101020101",
                    "wrong"))
    ask(image, ask_for)


KIND = {256: "3031300d060960864801650304020105000420",       # RFC 8017, 9.2
        384: "3041300d060960864801650304020205000430",
        512: "3051300d060960864801650304020305000440"}


def pkcs1(size, kind, digest, how=""):
    text = bytes.fromhex(KIND[kind]) + digest
    if how == "no null":
        text = bytes.fromhex(KIND[kind].replace("0500", "")
                             .replace("300d", "300b")) + digest
    if how == "another kind":
        text = bytes.fromhex(KIND[{256: 384}.get(kind, 256)]) + digest
    after = b"\0" * 40 if how == "something after it" else b""
    filling = b"\xff" * (size - 3 - len(text) - len(after))
    if how == "not filled":
        filling = filling[:50] + b"\xfe" + filling[51:]
    middle = b"\1" if how == "no end" else b"\0"
    begin = {"begins with 1": b"\1\1", "begins with 2": b"\0\2"}.get(how,
                                                                    b"\0\1")
    return begin + filling + middle + text + after


def pss(size, kind, digest, how="", bits=0):
    """RFC 8017, 9.1.1, for a modulus of so many bits, or 8 * size."""
    bits = (bits or 8 * size) - 1
    n, size = kind // 8, (bits + 7) // 8

    def h(text):
        return hashlib.new(f"sha{kind}", text).digest()
    salt = b"S" * (n - 1 if how == "short salt" else
                   n + 1 if how == "long salt" else n)
    mine = h(bytes(8) + digest + salt)
    text = bytes(size - len(salt) - n - 2) + b"\1" + salt
    if how == "not filled":
        text = text[:9] + b"\1" + text[10:]
    if how == "no 1":
        text = text.replace(b"\1", b"\2")
    mask = b"".join(h(mine + i.to_bytes(4, "big"))
                    for i in range(size // n + 1))
    text = bytes(a ^ b for a, b in zip(text, mask))
    top = 0xFF >> (8 * size - bits)
    text = bytes([text[0] & top]) + text[1:]
    if how == "a bit on top":
        text = bytes([text[0] | top + 1]) + text[1:] if top < 0xFF \
            else b"\1" + text
    if how == "another hash":
        mine = bytes([mine[0] ^ 1]) + mine[1:]
    return text + mine + (b"\xbb" if how == "another end" else b"\xbc")


class Key:
    """A key for RSA, made of two prime numbers of openssl's. The exponent can
    be any."""

    def __init__(self, bits):
        self.p, self.q = (
            int(subprocess.run(["openssl", "prime", "-generate", "-bits",
                                str(size)], check=True,
                               capture_output=True).stdout)
            for size in (bits // 2, bits - bits // 2))
        self.n, self.size = self.p * self.q, (bits + 7) // 8
        assert self.n.bit_length() == bits

    def exponent(self, e):
        """The next one from e on that is possible, and its opposite."""
        while True:
            try:
                return e, pow(e, -1, (self.p - 1) * (self.q - 1))
            except ValueError:
                e += 2

    def sign(self, text, d):
        """Any text of the right size, whether it is a good one or not."""
        text = int.from_bytes(text, "big") % self.n
        p, q = self.p, self.q               # as one modulo n, but quicker
        one, two = pow(text, d % (p - 1), p), pow(text, d % (q - 1), q)
        return two + (one - two) * pow(q, -1, p) % p * q


def test_rsa(image):
    ask_for = []
    text = b"sample"

    def check(right, key, e, kind, digest, padding, sent, n=None):
        n = n or key.n
        if isinstance(sent, int):
            sent = f"{sent:0{2 * key.size}x}"
        ask_for.append((f"rsa {n:0{2 * key.size}x} {e} {kind} {digest.hex()} "
                        f"{padding} {sent or '-'}",
                        "right" if right else "wrong"))
    # The first byte of 2049 bits is 1, and PSS doesn't use it.
    for bits, first in (2048, 65537), (2049, 3), (4096, 4294967291 - 4000):
        key = Key(bits)
        e, d = key.exponent(first)
        for kind in KINDS:
            told = digest(kind, text)
            one = pkcs1(key.size, kind, told)
            two = pss(key.size, kind, told, bits=bits)
            check(True, key, e, kind, told, "pkcs1", key.sign(one, d))
            check(True, key, e, kind, told, "pss", key.sign(two, d))
            check(False, key, e, kind, told, "pss", key.sign(one, d))
            check(False, key, e, kind, told, "pkcs1", key.sign(two, d))
            check(False, key, e, kind, digest(kind, b"test"), "pkcs1",
                  key.sign(one, d))
            check(False, key, e, kind, digest(kind, b"test"), "pss",
                  key.sign(two, d))
        for how in ("no null", "another kind", "something after it",
                    "not filled", "no end", "begins with 1", "begins with 2"):
            check(False, key, e, kind, told, "pkcs1",
                  key.sign(pkcs1(key.size, kind, told, how), d))
        for how in ("short salt", "long salt", "not filled", "no 1",
                    "a bit on top", "another hash", "another end"):
            check(False, key, e, kind, told, "pss",
                  key.sign(pss(key.size, kind, told, how, bits), d))
        good = key.sign(one, d)
        for wrong in 0, 1, key.n - 1, key.n, key.n - good, good ^ 4:
            check(False, key, e, kind, told, "pkcs1", wrong)
        if good + key.n < 1 << 8 * key.size:
            check(False, key, e, kind, told, "pkcs1", good + key.n)
        for wrong in (f"{good:0{2 * key.size + 2}x}",
                      f"{good:0{2 * key.size}x}"[:-2], ""):
            check(False, key, e, kind, told, "pkcs1", wrong)
        # Zeros in front of the modulus don't count.
        ask_for.append((ask_for[0][0].replace("rsa ", "rsa 0000"), "right"))
        for wrong in e + 1, 1, 0:
            check(False, key, wrong, kind, told, "pkcs1", good)
        check(False, key, e, kind, told, "pkcs1", good, key.n - 1)
        # e = 1 would make a signature of every text.
        check(False, key, 1, kind, told, "pkcs1", int.from_bytes(one, "big"))
    # Too short, by one bit and by a byte, and too long
    for bits in 2047, 2040, 4104:
        key = Key(bits)
        e, d = key.exponent(65537)
        check(False, key, e, 256, digest(256, text), "pkcs1",
              key.sign(pkcs1(key.size, 256, digest(256, text)), d))
    ask(image, ask_for)
