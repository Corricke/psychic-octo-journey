"""Long file names, mv, and the dates of files. What OctoOS writes must be
right for mtools and fsck.fat too, and the other way round."""

import random
import re
import struct
import subprocess
import time
import unicodedata

from octo import FAT_OFFSET, VM, utf8
from test_shell import FONT, Terminal
from test_storage import BAD_NAME, check, directory, dirent_offset, layout

# Name and short name. Those that fit in 8.3 with one case in each half are
# stored without a long name.
NAMES = [
    ("plain.c", "PLAIN.C"), ("CAPITALS.TXT", "CAPITALS.TXT"),
    ("README2.md", "README2.MD"), ("small.TXT", "SMALL.TXT"),
    ("Makefile", "MAKEFILE"), ("ReadMe.Txt", "README.TXT"),
    ("My long file name.text", "MYLONG~1.TEX"), (".hidden", "HIDDEN~1"),
    ("...three dots.c", "THREED~1.C"), ("a.b.c.d", "ABC~1.D"),
    ("one+two;three=[4],5", "ONE_TW~1"), ("12345678.1234", "123456~1.123"),
    ("exactly13char", "EXACTL~1"), ("exactly 26 characters long", "EXACTL~2"),
    ("  two spaces first", "TWOSPA~1"), ("don't & #%@!~{}^`$", "DON'T&~1"),
    ("no.ext ension", "NO~1.EXT"), ("x" * 200, "XXXXXX~1"),
    ("+++", "___~1"),
    ("na\u00efve.c", "NA_VE~1.C"), ("Gr\u00fc\u00dfe aus K\u00f6ln", "GR__EA~1"),
    ("\u00c9.\u00e9t\u00e9", "_~1._T_"),
    ("\u041f\u0440\u0438\u0432\u0435\u0442, \u043c\u0438\u0440.txt", "______~1.TXT"),
    ("\u0393\u03b5\u03b9\u03b1 \u03c3\u03b1\u03c2.\u03b4", "______~1._"),
    ("5 \u20ac \u2013 \u201cja\u201d \u2191\u221e\u2588", "5___JA~1"),
    # In UTF-16, one byte of these is a sign that no name can have.
    ("\u0100\u0122\u012a\u012f\u013a\u013c\u013e\u013f\u015c\u017c", "______~1"),
    ("\u017e" * 100, "______~2"),
]


def listing(v, path=""):
    """What ls shows: {name: the rest of its line}."""
    return dict(line.rsplit("  ", 1)
                for line in v.cmd(f"ls {path}").splitlines())


def raw_entries(v, cluster=0):
    """The 32-byte entries of a directory, with garbage and all."""
    _, root, data, size = layout(v)
    start, end = (root, data) if not cluster else \
        (data + (cluster - 2) * size, data + (cluster - 1) * size)
    with open(v.img, "rb") as f:
        f.seek(FAT_OFFSET + start)
        raw = f.read(end - start)
    return [raw[i:i + 32] for i in range(0, len(raw), 32)]


def short_names(v):
    """Those of the files in the root directory, in 8.3 form."""
    names = []
    for e in raw_entries(v):
        if e[0] == 0:
            break
        if e[0] != 0xE5 and not e[11] & 8:
            base, ext = e[:8].decode().rstrip(), e[8:11].decode().rstrip()
            names.append(base + ("." + ext if ext else ""))
    return names


def patch_name(v, old, new):
    """Change what a long name begins with, up to 5 characters of it, in a
    way that mtools wouldn't."""
    with open(v.img, "r+b") as f:
        data = f.read()
        f.seek(data.rindex(old.encode("utf-16-le")))
        f.write(new.encode("utf-16-le", "surrogatepass"))


def new_filesystem(v, sectors, *args):
    """Replace the partition by an empty one, made with these arguments for
    mkfs.fat, and copy the programs in /bin to it."""
    v.mtools("mcopy", "-s", "::/bin", v.dir + "/")
    part = v.dir + "/new.img"
    with open(part, "wb") as f:
        f.truncate(sectors * 512)
    subprocess.run(["mkfs.fat", "-F", "16", "-n", "OCTOOS", *args, part],
                   check=True, capture_output=True)
    with open(v.img, "r+b") as img, open(part, "rb") as new:
        img.seek(446 + 12)
        img.write(struct.pack("<I", sectors))
        img.seek(FAT_OFFSET)
        img.write(new.read())
    v.mtools("mcopy", "-s", v.dir + "/bin", "::/")


def test_names_made_here(image):
    """Every kind of name, as mtools reads it afterwards."""
    with VM(image) as v:
        v.cmd("mkdir 'Some Directory'")
        assert v.cmd("cd 'some directory'") == ""
        v.send("\r")
        v.expect("octo:/Some Directory> ")
        v.cmd("cd /")
        for name, _ in NAMES:
            quote = '"' if "'" in name else "'"
            assert v.cmd(utf8(f"write {quote}{name}{quote} in {name[:20]}")) \
                == "ok\n", name
        shown = listing(v)
        for name, short in NAMES:
            assert shown[utf8(name)].endswith(" bytes"), name
            want = utf8(f"in {name[:20]}\n")
            assert v.cmd("cat " + short.lower()) == want, name
        check(v)
        assert short_names(v)[-len(NAMES):] == [short for _, short in NAMES]
        listed = v.mtools("mdir", "-b", "::").decode().splitlines()
        for name, short in NAMES:
            assert "::/" + name in listed, (name, listed)
            path = "/" + (short if "[" in name else name)   # not a pattern
            assert v.disk_file(path) == f"in {name[:20]}\n".encode(), name
        # No long name is stored that isn't needed.
        for name in (b"PLAIN   C  ", b"CAPITALSTXT", b"README2 MD "):
            before = raw_entries(v)[raw_entries(v).index(next(
                e for e in raw_entries(v) if e.startswith(name))) - 1]
            assert before[11] != 0x0F, name


def test_names_from_other_systems(image):
    """Made by mtools; then read, written, renamed and removed here."""
    names = ["A long file name.text", "UPPER", "lower.txt", "Mixed.Txt",
             "it's {odd} & @#% #.c", "y" * 200, "z" * 255, "dots.in.it.txt"]

    def setup(v):
        for name in names:
            v.put("/" + name, name[:30].encode() + b"\n")

    def called(name):
        return "ZZZZZZ~1" if len(name) > 240 else name

    with VM(image, setup=setup) as v:
        shown = listing(v)
        for name in names:
            assert shown[called(name)] == f"{len(name[:30]) + 1} bytes", name
            assert v.cmd(f'cat "{called(name)}"') == name[:30] + "\n", name
            assert v.cmd(f'echo new > "{called(name)}"') == "", name
        assert list(listing(v)) == list(shown)      # the names have stayed
        for name in names:
            assert v.cmd(f'mv "{called(name)}" bin') == "", name
        shown = listing(v, "bin")
        for i, name in enumerate(names):
            assert shown[called(name)] == "4 bytes", name
            if i % 2:
                assert v.cmd(f'rm "bin/{called(name)}"') == "", name
        check(v)
        for i, name in enumerate(names):
            assert v.disk_file("/bin/" + name) == \
                (None if i % 2 else b"new\n"), name


def test_names_that_cannot_be_typed(image):
    """They are listed by the short name, and it does for everything."""
    foreign = ["\u65e5\u672c.txt", "XY squid.txt", "Cafe\u0301.text",
               "\u05e9\u05dc\u05d5\u05dd.txt", "half a pair.txt", "a bell.txt"]

    squid = "\U0001f419 sq"      # mtools can't write it: two times 16 bits

    def setup(v):
        for name in foreign:
            v.put("/" + name, name.encode())
        patch_name(v, "half ", "hal\ud83d ")     # half of a pair in UTF-16
        patch_name(v, "a bel", "a\7bel")
        patch_name(v, "XY sq", squid)

    with VM(image, setup=setup) as v:
        short = list(listing(v))[-len(foreign):]
        assert short[0] == "__.TXT" and short[1] == "XYSQUI~1.TXT" and \
            all(re.fullmatch(r"[A-Z_~0-9]{2,8}\.T[EX][TX]", name)
                for name in short), short
        for name, text in zip(short, foreign):
            assert v.cmd("cat " + name.lower()) == utf8(text), name
        # A program can use the right one, if it has other means to know it.
        assert v.cmd("test/names.elf squid") == foreign[1]
        # Moving them to another directory doesn't change them.
        v.cmd("mkdir sub")
        for name in short:
            assert v.cmd(f"mv {name} sub") == "", name
        assert v.cmd(f"mv sub/{short[2]} sub/fine.txt") == ""
        assert v.cmd(f"rm sub/{short[4]}") == ""
        # There, one that is the same but for its short name is replaced.
        v.poweroff()
        v.put("/" + foreign[0], b"newer")
        v.start()
        assert v.cmd(f"mv {short[0]} sub") == ""
        check(v)
        assert v.disk_file("/sub/" + foreign[0]) == b"newer"
        assert v.disk_file("/sub/" + short[1]) == foreign[1].encode()
        with open(v.img, "rb") as f:            # and once in what was deleted
            assert f.read().count(squid.encode("utf-16-le")) == 2
        assert v.disk_file("/sub/fine.txt") == foreign[2].encode()
        assert v.disk_file("/sub/" + foreign[3]) == foreign[3].encode()
        assert v.mtools("mdir", "-b", "::/sub").count(b"\n") == 5


def test_letters_in_short_names(image):
    """Some systems write them there, in code page 850 or 437."""
    names = ["na\u00efve.txt", "\u00c4RGER.TXT", "\u00fc.\u00e9", "\u00f1"]

    def setup(v):
        for name in names:
            v.put("/" + name, name.encode())
        v.put("/ODD.TXT", b"odd")
        v.put("/BOX", b"box")
        # A control character and a slash can't be shown, nor what may be
        # there or not (F0, a soft hyphen).
        v.poke(dirent_offset(v, b"ODD     TXT"), b"\x05\x1f/\xf0")
        v.poke(dirent_offset(v, b"BOX        "), b"\xb3\xb1 ")

    with VM(image, setup=setup) as v:
        entries = {e[:11] for e in raw_entries(v)}
        assert {b"NA\xd8VE   TXT", b"\x8eRGER   TXT", b"\x9a       \x90  ",
                b"\xa5          "} <= entries, entries   # no long names
        assert set(map(utf8, [*names, "\u00d5:1f:2f:f0.TXT",
                              "\u2502\u2592"])) <= set(listing(v))
        for name in names:
            for typed in (name, name.upper(), name.lower()):
                assert v.cmd(utf8("cat " + typed)) == utf8(name)
        assert v.cmd("cat :e5:1f:2f:f0.txt").startswith("no such file")
        assert v.cmd(utf8("cat \u00f5:1f:2f:f0.txt")) == "odd"
        assert v.cmd(utf8("mv \u00f5:1f:2f:f0.txt fine.txt")) == ""
        assert v.cmd(utf8("rm \u2502\u2592")) == ""
        # Written again it keeps its name, moved it does too.
        assert v.cmd(utf8("write NA\u00cfVE.TXT new")) == "ok\n"
        v.cmd("mkdir sub")
        assert v.cmd(utf8("mv na\u00efve.txt sub")) == ""
        # Another one is made as always.
        assert v.cmd(utf8("mv \u00fc.\u00e9 \u00dc.\u00e9")) == ""
        assert v.cmd(utf8("mv \u00f1 \u00f1a")) == ""
        check(v)
        assert v.disk_file("/fine.txt") == b"odd"
        assert v.disk_file("/sub/na\u00efve.txt") == b"new\n"
        assert v.disk_file("/\u00c4RGER.TXT") == names[1].encode()
        assert v.disk_file("/\u00dc.\u00e9") == names[2].encode()
        assert v.disk_file("/\u00f1a") == names[3].encode()
        assert {b"_~1     _  ", b"_A~1       "} <= \
            {e[:11] for e in raw_entries(v)}


def test_any_case_will_do(image):
    with VM(image) as v:
        assert v.cmd("write 'Shopping List.txt' milk") == "ok\n"
        assert v.cmd("write 'SHOPPING list.TXT' bread") == "ok\n"
        assert v.cmd("cat shopping\\ list.txt").startswith("no such file")
        assert v.cmd("cat 'shopping list.txt'") == "bread\n"
        assert v.cmd("echo eggs >> shoppi~1.TXT") == ""
        assert listing(v)["Shopping List.txt"] == "11 bytes"
        v.cmd("mkdir Docs")
        assert "already exists" in v.cmd("mkdir DOCS")
        v.cmd("cd DOCS")
        v.send("\r")
        v.expect("octo:/Docs> ")
        assert v.cmd("ls /DOCS/../docs/.").count("\n") == 2
        assert "is a directory" in v.cmd("write /docs text")
        assert v.cmd("hello") == v.cmd("/BIN/Hello.ELF")
        check(v)


def test_any_case_of_other_letters(image):
    """Of those from many countries, and what only looks like another case."""
    same = [("\u00c4rger \u00d1\u00d8\u00de.txt", "\u00e4RGER \u00f1\u00f8\u00fe.TXT"),
            ("\u0141\u00f3d\u017a \u0178\u0218", "\u0142\u00d3D\u0179 \u00ff\u0219"),
            ("\u039f\u03b4\u03cc\u03c2 \u0386\u03cd", "\u03bf\u0394\u038c\u03c3 \u03ac\u038e"),
            ("\u0401\u043b\u043a\u0430 \u0490\u0407", "\u0451\u041b\u041a\u0410 \u0491\u0457"),
            ("\u01a0\u1ea0\u0110", "\u01a1\u1ea1\u0111")]
    other = ["stra\u00dfe", "strasse", "stra\u1e9ee",     # sharp s, small, big
             "i", "\u0131", "\u0130",                    # with a dot or not
             "s", "\u017f", "\u00b5", "\u03bc",          # an old s, two mus
             "k", "\u212a", "\u00e5", "\u212b", "\u03c9", "\u2126", "e", "\u00e9"]
    with VM(image) as v:
        for i, (one, two) in enumerate(same):
            assert v.cmd(utf8(f"write '{one}' {i}")) == "ok\n", one
            assert v.cmd(utf8(f"cat '{two}'")) == f"{i}\n", two
            assert v.cmd(utf8(f"echo more >> '{two}'")) == "", two
            assert "already exists" in v.cmd(utf8(f"mkdir '{two}'")), two
        for i, name in enumerate(other):
            assert v.cmd(utf8(f"write {name} {i}")) == "ok\n", name
        for i, name in enumerate(other):
            assert v.cmd(utf8(f"cat {name}")) == f"{i}\n", name
        # A name can also just get another case.
        for one, two in same:
            assert v.cmd(utf8(f"mv '{one}' '{two}'")) == "", one
        assert v.cmd(utf8("mv '\u00e4rger \u00f1\u00f8\u00fe.txt' '\u00c4'")) == ""
        assert v.cmd(utf8("mv '\u00e4' 'bin'")) == ""
        shown = list(listing(v))[7:]
        assert sorted(shown) == \
            sorted(map(utf8, other + [two for _, two in same[1:]])), shown
        check(v)
        assert v.disk_file("/bin/\u00c4") == b"0\nmore\n"
        for i, (_, two) in enumerate(same[1:]):
            assert v.disk_file("/" + two) == f"{i + 1}\nmore\n".encode()
        listed = v.mtools("mdir", "-b", "::").decode().splitlines()
        assert {"::/" + name for name in other} <= set(listed)
        names = short_names(v)
        assert len(set(names)) == len(names), names


def test_the_tables_of_letters(image):
    """Against what Python knows about them."""
    def small(c):
        """The small letter, if the two belong to nothing else. The sigma at
        the end of a word is the one exception."""
        other = c.lower()
        return "\u03c3" if c == "\u03c2" else \
            other if len(other) == 1 and other.upper() == c else c

    with VM(image) as v:
        width, *lines = v.cmd("test/letters.elf", 30).splitlines()
        assert width == utf8("width [  \u00e4\u20ac]")
        lines = [line.split() for line in lines]
        got = {kind: {int(a, 16): int(b, 16) for k, a, b in lines
                      if k == kind} for kind in ("small", "capital", "range")}
        assert sum(map(len, got.values())) == len(lines), "it said bad"
        plain = {c for a, b in got["range"].items() for c in range(a, b + 1)}
        assert {*range(32, 127), *range(0xC0, 0x180), *range(0x391, 0x3A2),
                *range(0x3A3, 0x3CF), *range(0x400, 0x460),
                *range(0x1EA0, 0x1EFA), 0x2013, 0x20AC} <= plain
        for c in plain:
            char = chr(c)
            # It takes exactly one column, and doesn't run from right to left.
            assert unicodedata.category(char)[0] not in "MC" and \
                unicodedata.category(char) not in ("Zl", "Zp") and \
                unicodedata.east_asian_width(char) not in "WF" and \
                unicodedata.bidirectional(char) not in ("R", "AL"), hex(c)
            assert got["small"].get(c, c) == ord(small(char)), hex(c)
        big = {b: a for a, b in got["small"].items() if a != 0x3C2}
        assert got["capital"] == big
        assert {*got["small"], *big} <= plain


def test_random_names(image):
    random_names(image, 1)


def random_names(image, seed):
    """Files are written, moved and removed under names in any case. A simple
    model says what there should be, and mtools what there is."""
    rng = random.Random(seed)
    files = {}                  # {(directory, name in small): [name, text]}

    def small(name):
        return "".join(c.lower() for c in name).replace("\u03c2", "\u03c3")

    def any_case(name):
        name = "".join(rng.choice((c.upper() if len(c.upper()) == 1 else c,
                                   c.lower(), c)) for c in name)
        return name.replace("\u03c3", rng.choice("\u03c3\u03c2"))

    def a_file():
        """A file that exists, or a name for a new one."""
        if files and rng.random() < 0.6:
            where, name = rng.choice(sorted(files))
        else:
            where = rng.choice(["", "\u017dluv\u00e1/"])
            name = "".join(rng.choices("aabbxyz1\u00e4\u00f6\u00df\u00f8\u017e\u0159\u03c3\u03bb\u0436\u0434\u20ac. .",
                                       k=rng.choice((1, 2, 5, 9, 14, 30))))
            name = name.strip(" .") or "x"
        typed = any_case(name)
        return (where, small(name)), typed, f"'{any_case(where)}{typed}'"

    with VM(image) as v:
        v.cmd(utf8("mkdir \u017dluv\u00e1"))
        for i in range(200):
            key, name, path = a_file()
            action = rng.choice((*["write"] * 5, "mv", "mv", "rm", "cat"))
            old = files.get(key)
            missing = utf8("no such file or directory: ")
            if action == "write":
                assert v.cmd(utf8(f"write {path} {i}")) == "ok\n", path
                files[key] = [old[0] if old else name, f"{i}\n"]
            elif action == "rm":
                assert v.cmd(utf8(f"rm {path}")).startswith(
                    missing) == (not old), path
                files.pop(key, None)
            elif action == "cat":
                said = v.cmd(utf8(f"cat {path}"))
                assert said == old[1] if old else said.startswith(missing), path
            else:
                to, new, new_path = a_file()
                said = v.cmd(utf8(f"mv {path} {new_path}"))
                assert said.startswith(missing) if not old else not said, \
                    (path, new_path, said)
                if old:
                    there = files.get(to) if to != key else None
                    del files[key]          # what is there keeps its name
                    files[to] = [there[0] if there else new, old[1]]
        shown = {(where, name) for where in ("", "\u017dluv\u00e1/") for name in
                 listing(v, utf8(where)) if name not in
                 (".", "..", "README.md", "hello.txt", "lorem.txt", "bin", "test",
                  "examples", "web", utf8("\u017dluv\u00e1"))}
        assert shown == {(where, utf8(name))
                         for (where, _), (name, _) in files.items()}
        names = short_names(v)
        assert len(set(names)) == len(names), names
        check(v)
        listed = {name for where in ("", "\u017dluv\u00e1/") for name in
                  v.mtools("mdir", "-b", "::/" + where).decode().splitlines()}
        for (where, _), (name, text) in files.items():
            assert f"::/{where}{name}" in listed, name
            assert v.disk_file(f"/{where}{name}") == text.encode(), name
        assert len(files) > 9               # else it tests too little


def test_files_that_only_linux_tells_apart(image):
    """There, only the case of ASCII letters doesn't matter, if text is in
    UTF-8. So there can be two files that are one here and for Windows. Each
    is found by its own name, and none is taken for the other."""
    pair = ["\u00c4 long name.txt", "\u00e4 long name.txt"]

    def setup(v):
        for name in ("Q long name.txt", "R long name.txt"):
            v.put("/" + name, name[:1].encode())
        for old, new in zip("QR", pair):
            patch_name(v, old + " lon", new[0])

    with VM(image, setup=setup) as v:
        big, small = map(utf8, pair)
        assert v.cmd(f"cat '{big}'") == "Q"
        assert v.cmd(f"cat '{small}'") == "R"
        assert v.cmd(f"cat '{small.upper()}'") != ""    # one of them
        assert v.cmd(f"cat '{small.replace('long', 'LONG')}'") == "R"
        assert v.cmd(f"write '{small}' new") == "ok\n"
        assert v.cmd(f"cat '{big}'") == "Q"
        # They can change places, and one can take that of the other.
        assert v.cmd(f"mv '{small}' '{small}'") == ""
        assert v.cmd(f"mv '{small}' x") == ""
        assert v.cmd(f"mv '{big}' '{small}'") == ""
        assert v.cmd(f"mv x 'bin/{big}'") == ""
        assert v.cmd(f"mv '{small}' bin/other") == ""
        v.poweroff()
        setup(v)
        v.start()
        assert v.cmd(f"mv '{small}' '{big}'") == ""     # and replace it
        assert [n for n in listing(v) if "long name" in n] == [big]
        assert v.cmd(f"cat '{big}'") == "R"
        assert v.cmd(f"cat 'bin/{small}'") == "new\n"
        assert v.cmd("cat bin/other") == "Q"
        assert v.cmd(f"rm '{small}'") == ""
        check(v)


def test_disk_from_before(image):
    """Its names are all in capitals. They stay, and everything works."""
    def setup(v):
        v.mtools("mcopy", "::/bin/wc.elf", v.dir + "/wc")
        v.mtools("mdeltree", "::/bin", "::/hello.txt")
        v.mtools("mmd", "::/BIN")
        v.mtools("mcopy", v.dir + "/wc", "::/BIN/WC.ELF")
        v.put("/HELLO.TXT", b"Hello!\n")

    with VM(image, setup=setup) as v:
        assert {"HELLO.TXT", "BIN"} <= set(listing(v))
        assert v.cmd("wc hello.txt") == "1 lines, 1 words, 7 bytes\n"
        assert v.cmd("write hello.txt changed") == "ok\n"
        assert listing(v)["HELLO.TXT"] == "8 bytes"
        check(v)


def test_short_names_are_unique(image):
    """Among files from here and from mtools whose names begin alike."""
    def setup(v):
        for i in (1, 2, 5):
            v.put(f"/A long name {i}.txt", b"old")
        v.put("/ALONG~10.TXT", b"old")
        v.put("/ALONGN~4.TXT", b"old")

    with VM(image, setup=setup) as v:
        assert v.cmd("rm 'a long name 2.txt'") == ""
        for i in range(20, 32):
            assert v.cmd(f"write 'A long name {i}.txt' file {i}") == "ok\n"
        for i in range(20, 32):
            assert v.cmd(f"cat 'a long name {i}.txt'") == f"file {i}\n"
        # The same when a file comes from another directory.
        v.cmd("mkdir 'sub'")
        v.cmd("write 'sub/A long name.txt' x")
        assert v.cmd("mv 'a long name 1.txt' sub") == ""
        assert v.cmd("cat sub/alongn~1.txt") == "x\n"
        assert v.cmd("cat sub/alongn~2.txt") == "old"
        check(v)
        names = short_names(v)
        assert len(set(names)) == len(names), names
        assert "ALONGN~2.TXT" in names and "ALONG~14.TXT" in names, names
        assert v.disk_file("/ALONG~10.TXT") == b"old"


def test_the_listed_name_comes_first(image):
    """Another system has given one file the name that is the short name of
    another, which comes earlier in the directory."""
    def setup(v):
        v.put("/A long file name.txt", b"long")
        v.put("/X.TXT", b"short")

    with VM(image, setup=setup) as v:
        v.poweroff()
        at = dirent_offset(v, b"X       TXT")
        v.poke(at, b"ALONGF~1")
        v.start()
        assert v.cmd("cat alongf~1.txt") == "short"
        for same in ("alongf~1.txt", ".", "AlongF~1.txt"):
            assert v.cmd(f"mv alongf~1.txt {same}") == ""
            assert v.cmd("cat 'a long file name.txt'") == "long", same
        assert v.cmd("rm alongf~1.txt") == ""
        assert v.cmd("cat 'a long file name.txt'") == "long"
        assert v.cmd("cat alongf~1.txt") == "long"
        check(v)


def test_damaged_long_names(image):
    """A long name only counts if all of it is there and it belongs to the
    file that follows."""
    name = "A name that takes three entries.txt"
    damage = {              # which of the three, at which byte, what
        "checksum": (1, 13, b"\x00"),
        "order": (1, 0, b"\x03"),
        "first is missing": (0, 0, b"\xe5"),
        "last is missing": (2, 0, b"\xe5"),
        "number": (0, 0, b"\x7f"),
        "other file": (3, 0, b"B"),
        "nothing": (3, 12, b"\x00"),
        "empty": (2, 1, b"\x00\x00"),
    }

    def setup(v):
        for i, what in enumerate(damage):
            v.mtools("mmd", f"::/D{i}")
            v.put(f"/D{i}/{name}", what.encode())
            entry, byte, data = damage[what]
            d = dirent_offset(v, f"D{i}         "[:11].encode())
            with open(v.img, "rb") as f:
                f.seek(FAT_OFFSET + d + 26)
                cluster, = struct.unpack("<H", f.read(2))
            _, _, start, size = layout(v)
            v.poke(start + (cluster - 2) * size + (2 + entry) * 32 + byte,
                   data)

    with VM(image, setup=setup) as v:
        for i, what in enumerate(damage):
            short = "BNAMET~1.TXT" if what == "other file" else "ANAMET~1.TXT"
            shown = name if what == "nothing" else short
            assert list(listing(v, f"d{i}")) == [".", "..", shown], what
            assert v.cmd(f"cat d{i}/{short}") == what
            if what != "nothing":
                assert "no such file" in v.cmd(f"cat 'd{i}/{name}'"), what
            assert v.cmd(f"rm d{i}/{short}") == "", what
            assert v.cmd(f"write 'd{i}/{name}' whole") == "ok\n"
            assert list(listing(v, f"d{i}")) == [".", "..", name], what
            assert v.cmd(f"rm 'd{i}/{name}'") == "", what
            assert v.cmd(f"rm d{i}") == "", what
        assert v.cmd("heap").startswith("total")
        v.poweroff()
        _, report = v.fsck()                # may tell of the lost parts
        assert "share" not in report and "FATs differ" not in report


def test_garbage_after_the_end(image):
    """What follows the end of a directory must not come to life."""
    def setup(v):
        directory(v, "D", 13)               # 15 entries of 16 in a sector
        _, root, data, size = layout(v)
        at = dirent_offset(v, b"D          ")
        with open(v.img, "rb") as f:
            f.seek(FAT_OFFSET + at + 26)
            cluster, = struct.unpack("<H", f.read(2))
        junk = b"".join(struct.pack("<11s15xHI", b"JUNK%04dTXT" % i, 2, 9)
                        for i in range(512))
        end = raw_entries(v).index(bytes(32)) + 1
        v.poke(root + end * 32, junk[end * 32:])
        v.poke(data + (cluster - 2) * size + 16 * 32, junk[16 * 32:size])

    with VM(image, setup=setup) as v:
        for i in range(8):
            text = "long " * i + str(i)
            for place in ("", "d/"):
                assert v.cmd(f"echo x > '{place}{text}'") == ""
                assert v.cmd(f"mv '{place}{text}' '{place}Now {text}'") == ""
        v.cmd("mkdir 'd/a new directory'")
        root, d = v.cmd("ls"), v.cmd("ls d")
        assert "JUNK" not in root + d
        assert d.count("\n") == 2 + 13 + 8 + 1
        v.poweroff()                # fsck.fat takes the junk for files
        for path, listed in (("", root), ("D", d)):
            seen = v.mtools("mdir", "-b", "::/" + path).decode()
            assert "JUNK" not in seen
            assert seen.count("\n") == \
                listed.count("\n") - 2 * (path == "D"), (seen, listed)


def test_a_full_root_directory(image):
    """It can't grow. What needs no new entry still works."""
    def setup(v):
        new_filesystem(v, 30720, "-a", "-r", "32")

    with VM(image, setup=setup) as v:
        assert v.cmd("write one.txt 1") == "ok\n"
        assert v.cmd("write 'a file with a longer name.txt' 2") == "ok\n"
        for i in range(27):                 # and 1 label, 1 bin, 3 + 1
            answer = v.cmd(f"write f{i} x")
            assert answer == ("ok\n" if i < 25 else "directory full\n"), i
        assert "directory full" in v.cmd("mkdir sub")
        assert "directory full" in v.cmd("mv f1 Mixed")
        assert v.cmd("rm f3") == ""
        assert "directory full" in v.cmd("write Mixed x")   # takes two
        assert "directory full" in v.cmd("mv f1 Mixed")
        assert v.cmd("write f1 y") == "ok\n"
        assert v.cmd("mv f1 b.txt") == ""
        assert v.cmd("mv 'a file with a longer name.txt' "
                     "'another file with a name.txt'") == ""
        assert v.cmd("mv 'another file with a name.txt' Two") == ""
        assert v.cmd("write Three 3") == "ok\n"     # where the rest was
        assert v.cmd("mv f4 bin") == ""
        check(v)
        assert v.disk_file("/Two") == b"2\n"
        assert v.disk_file("/bin/f4") == b"x\n"
        assert v.disk_file("/b.txt") == b"y\n"


def test_room_left_by_a_lost_file(image):
    """The parts of a long name that has no file any more, as a power cut
    can leave them, don't take up a full root directory for ever."""
    def setup(v):
        new_filesystem(v, 30720, "-a", "-r", "32")
        v.put("/a file with a long name.txt", b"")
        v.put("/the next file.txt", b"next")
        v.poke(dirent_offset(v, b"AFILEW~1TXT"), b"\xe5")

    with VM(image, setup=setup) as v:
        assert v.cmd("write 'its three entries fit here' x") == "ok\n"
        for i in range(25):                 # and label, bin, 3 and 3
            assert v.cmd(f"write f{i} x") == \
                ("ok\n" if i < 24 else "directory full\n"), i
        assert v.cmd("cat 'the next file.txt'") == "next"
        check(v)


def test_other_cluster_and_directory_sizes(image):
    long = "a name that needs quite a number of entries, number {}.text"
    for sectors, args in ((30720, ("-s", "1", "-r", "112", "-f", "1")),
                          (70000, ("-s", "16", "-r", "1024"))):
        with VM(image, setup=lambda v: new_filesystem(v, sectors, *args)) as v:
            v.cmd("mkdir 'A directory'")
            v.cmd("cd 'A directory'")
            for i in range(24):             # 6 entries: often over a border
                assert v.cmd(f"write '{long.format(i)}' {i}") == "ok\n"
            for i in range(0, 24, 3):
                assert v.cmd(f"mv '{long.format(i)}' ..") == ""
            for i in range(1, 24, 3):
                assert v.cmd(f"rm '{long.format(i)}'") == ""
            for i in range(8):
                assert v.cmd(f"write '{'x' * 180}{i}' {i}") == "ok\n"
            assert v.cmd("ls").count("\n") == 2 + 8 + 8, args
            v.cmd("cd ..")
            assert v.cmd("mv 'a directory' bin/There") == ""
            check(v)
            for i in range(24):
                want = f"{i}\n".encode()
                assert v.disk_file("/" + long.format(i)) == \
                    (want if i % 3 == 0 else None), i
                assert v.disk_file("/bin/There/" + long.format(i)) == \
                    (want if i % 3 == 2 else None), i


# ---- mv ----------------------------------------------------------------------

def test_mv(image):
    with VM(image) as v:
        v.cmd("write a.txt one")
        v.cmd("mkdir docs")
        for line in ("mv a.txt b.txt", "mv b.txt B.TXT",    # another case
                     "mv b.txt 'A much longer name.text'",
                     "mv 'a much longer name.text' docs",
                     "mv docs/amuchl~1.tex .",              # its short name
                     "mv 'A much longer name.text' docs/",
                     "mv 'docs/a much longer name.text' docs/x",
                     "mv docs/x docs/../docs/./X.y",
                     "mv docs Docs", "mv docs 'My documents'",
                     "mv 'my documents/x.Y' /a.txt",
                     "mv a.txt a.txt", "mv a.txt ."):       # already there
            assert v.cmd(line) == "", line
        shown = listing(v)
        assert shown["a.txt"] == "4 bytes"
        assert shown["My documents"] == "<DIR>"
        assert v.cmd("ls 'my documents'").count("\n") == 2

        # A file in the way is replaced, but keeps its name.
        v.cmd("write 'My documents/A.Txt' two")
        assert v.cmd("mv a.txt 'my documents'") == ""
        assert list(listing(v, "my documents"))[2:] == ["A.Txt"]
        assert v.cmd("cat 'my documents/a.txt'") == "one\n"
        assert "no such file" in v.cmd("cat a.txt")
        check(v)


def test_mv_refuses(image):
    def setup(v):
        v.put("/LOCKED.TXT", b"locked")
        v.mtools("mattrib", "+r", "::/LOCKED.TXT")

    with VM(image, setup=setup) as v:
        v.cmd("mkdir one")
        v.cmd("mkdir one/two")
        v.cmd("mkdir other")
        v.cmd("mkdir other/one")
        v.cmd("write other/hello.txt x")
        v.cmd("mkdir other/lorem.txt")
        before = v.cmd("ls"), v.cmd("ls one"), v.cmd("ls other")
        for line, why in (
                ("mv", "usage: mv"), ("mv x", "usage: mv"),
                ("mv x y z", "a name with spaces needs quotes"),
                ("mv gone x", "no such file or directory: gone"),
                ("mv hello.txt gone/x",
                 "no such directory in the path: gone/x"),
                ("mv hello.txt gone/", "there is no such directory"),
                ("mv hello.txt lorem.txt/x",
                 "no such directory in the path: lorem.txt/x"),
                ("mv hello.txt a:b", BAD_NAME + ": a:b"),
                ("mv hello.txt 'dot.'", BAD_NAME + ": dot."),
                ("mv / x", "not a movable name"),
                ("mv one/.. x", "not a movable name"),
                ("mv . x", "not a movable name"),
                ("mv one one/two", "the new place is inside it"),
                ("mv one one/two/three", "the new place is inside it"),
                ("mv one one/.", "the new place is inside it"),
                ("mv one other", "there is a directory of that name"),
                ("mv one hello.txt", "there is a file of that name"),
                ("mv lorem.txt other", "there is a directory of that name"),
                ("mv locked.txt x", "cannot move locked.txt: read-only"),
                ("mv hello.txt locked.txt", "the file there is read-only")):
            assert why in v.cmd(line), line
        v.cmd("cd one/two")
        for line in ("mv /one /x", "mv ../../one ..", "mv /one/two /x"):
            assert "the current directory is in it" in v.cmd(line), line
        assert v.cmd("mv /other/hello.txt .") == ""
        v.cmd("mv hello.txt /other")
        v.cmd("cd /")
        assert before == (v.cmd("ls"), v.cmd("ls one"), v.cmd("ls other"))
        check(v)


def test_mv_a_directory(image):
    """Its ".." has to follow; fsck.fat checks that as well."""
    with VM(image) as v:
        v.cmd("mkdir a")
        v.cmd("mkdir a/b")
        v.cmd("mkdir c")
        v.cmd("write a/b/deep.txt deep")
        v.cmd("write c/here.txt here")
        assert v.cmd("mv a/b c") == ""
        assert v.cmd("cat c/b/../here.txt") == "here\n"
        assert v.cmd("cat c/b/deep.txt") == "deep\n"
        assert v.cmd("mv c/b /") == ""
        assert v.cmd("cat b/../hello.txt").startswith("Hello from")
        assert v.cmd("rm a") == ""
        check(v)
        assert v.disk_file("/b/deep.txt") == b"deep\n"


def test_mv_a_directory_with_damage(image):
    """The way up from a directory leads nowhere, or in a circle. Trusting it
    could make a directory part of itself. If it only leads elsewhere, the start
    puts that right."""
    damaged = "cannot move {}: damaged or unreadable directory\n"

    def setup(v):
        for path in ("A", "A/B", "E"):
            v.mtools("mmd", "::/" + path)

    with VM(image, setup=setup) as v:
        v.poweroff()
        _, _, data, size = layout(v)
        with open(v.img, "rb") as f:
            f.seek(FAT_OFFSET + dirent_offset(v, b"A          ") + 26)
            a, = struct.unpack("<H", f.read(2))
        up_from_a = data + (a - 2) * size + 32
        up_from_b = up_from_a + size
        v.poke(up_from_b + 26, struct.pack("<H", a + 2))    # it is in E
        v.start()
        assert v.cmd("mv a a/b") == \
            "cannot move a: the new place is inside it\n"
        v.poweroff()
        v.poke(up_from_b, b"X")
        v.start()
        assert v.cmd("mv e a/b") == damaged.format("e")
        v.poweroff()
        v.poke(up_from_b, b".")
        v.poke(up_from_b + 26, struct.pack("<H", a))
        v.poke(up_from_a + 26, struct.pack("<H", a + 1))
        v.poke(up_from_a + size - 32 + 64, b"A          \x10" + bytes(14) +
               struct.pack("<HI", a, 0))                    # A is in A/B too
        v.start()
        assert v.cmd("mv e a/b", 30) == damaged.format("e")
        assert v.cmd("mv hello.txt a/b") == ""


# ---- spaces, long lines, long paths -----------------------------------------

def test_names_with_spaces(image):
    """Quotes keep a name together, for the shell and for programs."""
    with VM(image) as v:
        assert v.cmd("cp hello.txt 'My copy.txt'") == "34 bytes copied\n"
        assert v.cmd("wc 'my copy.txt'") == "1 lines, 5 words, 34 bytes\n"
        assert v.cmd("write \"it's one.txt\" 'quoted' text") == "ok\n"
        assert v.cmd("cat \"it's one.txt\"") == "'quoted' text\n"
        assert v.cmd("grep 'the OctoOS' 'my copy.txt'").startswith("Hello")
        assert v.cmd("cat 'my copy.txt' | sort > 'and another'") == ""
        assert v.cmd("wc < 'and another'") == "1 lines, 5 words, 34 bytes\n"
        assert v.cmd("echo 'a  b' c") == "a  b c\n"
        v.cmd("mkdir 'My programs'")
        assert v.cmd("cp bin/hello.elf 'my programs/say hello'") != ""
        assert v.cmd("'my programs/say hello' x") == "Hello from ring 3!\n"
        assert v.cmd("run 'my programs/say hello'") == "Hello from ring 3!\n"
        assert v.cmd("cp bin/wc.elf 'bin/a longer name.elf'") != ""
        assert v.cmd("'a longer name' hello.txt") == \
            "1 lines, 5 words, 34 bytes\n"
        assert "usage: cp" in v.cmd("cp my copy.txt x")
        before = v.cmd("ls")
        assert "a name with spaces needs quotes" in v.cmd("mkdir two words")
        assert v.cmd("ls") == before
        v.send("edit 'my copy.txt'\r")
        v.expect("my copy.txt")
        v.send("Oh. \x13")
        v.expect("Saved 38 bytes")
        v.send("\x11")
        v.expect("octo:/> ")
        assert v.cmd("cat 'My copy.txt'").startswith("Oh. Hello")
        check(v)


def test_lines_as_long_as_they_get(image):
    with VM(image) as v:
        text = "0123456789" * 25                # with "echo": 255
        assert v.cmd("echo " + text) == text + "\n"
        assert "line too long" in v.cmd("echo " + text + "x")
        assert v.cmd("\x1b[A").endswith(text + "\n")            # history
        assert v.cmd("hello " + "x" * 249) == "Hello from ring 3!\n"
        name = "n" * 247
        assert v.cmd(f"echo {'x' * 5}{'y' * 5} > {'m' * 237}") == ""
        assert v.cmd("cat " + "m" * 237) == "xxxxxyyyyy\n"
        assert v.cmd(f"write {name} x") == "ok\n"
        assert v.cmd("wc " + name) == "1 lines, 1 words, 2 bytes\n"
        said = v.cmd("test/names.elf")
        assert said.startswith("name too long: /" + "n" * 256 + "\n"), said
        assert said.endswith("names: ok\n"), said
        # What no line has room for is listed by its short name.
        shown = listing(v)
        assert shown["______~1"] == shown["NNNNNN~2"] == "4 bytes", shown
        assert v.cmd("cat ______~1") == "wide"
        assert v.cmd("mv ______~1 Shorter") == ""
        assert v.cmd("mv Shorter " + utf8("\u20ac" * 80)) == ""
        assert listing(v)[utf8("\u20ac" * 80)] == "4 bytes"
        check(v)
        assert v.disk_file("/" + "n" * 255) == b"long"
        assert v.disk_file("/" + "\u20ac" * 80) == b"wide"
        assert v.disk_file("/" + name) == b"x\n"


def test_long_current_directory(image):
    """The prompt may take several rows. The line editor has to know where
    it ends, and the terminal must not wrap it by itself."""
    long_directory(image, "a directory with a long name, 40 chars.x",
                   "abcdefghij" * 24)


def test_long_current_directory_with_letters(image):
    """The same number of characters, though it has 700 bytes."""
    long_directory(image, "\u041f\u0430\u043f\u043a\u0430 \u2013 \u1ea1\u1ebf\u1ec7 " + "\u20ac\u03c0\u2588" * 9 + "x",
                   "\u00e4\u00f6\u00fc\u00dfe\u20ac" * 16)


def long_directory(image, part, text):
    assert len(part) == 40
    with VM(image) as v:
        for _ in range(6):                      # 6 * 41 = 246
            v.cmd(utf8(f"mkdir '{part}'"))
            assert v.cmd(utf8(f"cd '{part}'")) == ""
        v.cmd("mkdir 'a bit too long'")
        assert v.cmd("cd 'a bit too long'") == \
            "path too long: a bit too long\n"
        assert v.cmd("cd abitto~1") != ""       # what counts is the prompt
        assert v.cmd("write leaf.txt far down") == "ok\n"
        v.cmd("echo x > leaf2.txt")
        assert v.cmd("wc leaf.txt") == "1 lines, 2 words, 9 bytes\n"
        v.cmd("clear")
        whole = "octo:" + f"/{part}" * 6 + "> "
        typed = "echo " + text
        v.send((typed + "\x01" + "\x1b[C" * 7 + "\x7f" * 2 + "XY\x05Z")
               .encode())
        typed = "echo XY" + typed[7:] + "Z"
        want = [(whole + typed)[i:i + 80].rstrip()
                for i in range(0, len(whole + typed), 80)]

        def shown():
            wide = Terminal(132)
            wide.feed(v.out[v.out.rindex(b"octo:"):].decode("utf-8",
                                                            "replace"))
            return [row.rstrip() for row in wide.rows] == want and \
                v.screen()[:len(want)] == [
                    "".join(c if c in FONT or c == " " else
                            "-" if c == "\u2013" else "?" for c in row)
                    for row in want]
        v.wait_for(shown)
        assert v.cmd("").endswith("XY" + utf8(typed[7:]) + "\n")
        check(v)


# ---- dates -------------------------------------------------------------------

CLOCK = ["-rtc", "base=2031-02-03T14:50:00"]


def test_dates(image):
    with VM(image, args=CLOCK, setup=lambda v: v.put("/OLD.TXT", b"x")) as v:
        date = v.cmd("date")
        assert re.fullmatch(r"2031-02-03 14:5\d:\d\d\n", date), date
        v.cmd("write new.txt x")
        v.cmd("mkdir sub")
        v.cmd("echo more >> old.txt")
        shown = v.cmd("ls -l")
        for line in ("new.txt  2 bytes", "sub  <DIR>", "OLD.TXT  6 bytes"):
            assert re.search(r"^2031-02-03 14:5\d:\d[02468]  " +
                             re.escape(line) + "$", shown, re.M), shown
        assert re.search(r"^20\d\d-\d\d-\d\d \d\d:\d\d:\d\d  hello.txt  34 "
                         r"bytes$", shown, re.M) and \
            "2031" not in shown[:shown.index("  hello.txt")].split("\n")[-1]
        assert v.cmd("ls -l sub").count("2031-02-03 14:5") == 2
        assert v.cmd("ls").count("2031") == 0
        assert "no such file or directory: -x" in v.cmd("ls -x")

        # Moving a file doesn't change its date.
        v.cmd("mv hello.txt sub/Moved.txt")
        assert "2031" not in v.cmd("ls -l sub").split("\n")[2]
        check(v)
        mdir = v.mtools("mdir", "::").decode()
        for name in (r"new +txt +2", r"sub +<DIR> +", r"OLD +TXT +6"):
            assert re.search(rf"^{name} 2031-02-03  14:5", mdir, re.M), mdir
        old, new = (next(e for e in raw_entries(v) if e.startswith(name))
                    for name in (b"OLD     TXT", b"NEW     TXT"))
        born = [struct.unpack_from("<HH", e, 14) for e in (old, new)]
        assert born[1][1] == 51 << 9 | 2 << 5 | 3 and born[0] != born[1]


def test_clock_formats(image):
    """BCD or binary, 12 or 24 hours, and an evening and a morning."""
    for base, hour in (("2031-02-03T00:50:00", "00"),
                       ("2031-02-03T12:50:00", "12"),
                       ("1999-12-31T23:50:00", "23")):
        with VM(image, args=["-rtc", "base=" + base]) as v:
            for register_b in (0x02, 0x06, 0x00, 0x04):
                v.monitor("o /b 0x70 0x0b")
                v.monitor(f"o /b 0x71 {register_b:#x}")
                date = v.cmd("date")
                assert re.fullmatch(rf"{base[:10]} {hour}:5\d:\d\d\n", date), \
                    (register_b, date)


def test_a_clock_that_makes_no_sense(image):
    """Files get the first date there is, and nothing gets stuck."""
    unset = "this machine's clock is not set, or it has none\n"
    with VM(image) as v:
        v.monitor("o /b 0x70 0x0b")
        v.monitor("o /b 0x71 0x82")             # stop it, then change it
        for register, value in ((8, 0x13), (8, 0x00), (7, 0x32), (4, 0x24),
                                (2, 0x6A), (9, 0xFF)):
            v.monitor(f"o /b 0x70 {register}")
            before = v.monitor("i /b 0x71").split("=")[-1].split()[0]
            v.monitor(f"o /b 0x70 {register}")
            v.monitor(f"o /b 0x71 {value:#x}")
            assert v.cmd("date") == unset, (register, value)
            assert v.cmd("write new.txt x") == "ok\n"
            assert "1980-01-01 00:00:00  new.txt" in v.cmd("ls -l")
            v.monitor(f"o /b 0x70 {register}")
            v.monitor(f"o /b 0x71 {before}")
            assert v.cmd("date") != unset, (register, value)
        check(v)


def test_the_century_of_the_clock(image):
    """Some machines don't keep it, and old ones still say 19."""
    with VM(image, args=CLOCK) as v:
        v.monitor("o /b 0x70 0x0b")
        v.monitor("o /b 0x71 0x82")             # stop it, then change it
        for century, year, want in ((0x19, 0x31, 2031), (0x00, 0x31, 2031),
                                    (0xFF, 0x99, 1999), (0x21, 0x07, 2107)):
            for register, value in ((0x32, century), (0x09, year)):
                v.monitor(f"o /b 0x70 {register}")
                v.monitor(f"o /b 0x71 {value}")
            assert v.cmd("date").startswith(f"{want}-02-03 14:5"), century


def test_files_without_a_date(image):
    def setup(v):
        v.put("/NODATE.TXT", b"x")
        v.poke(dirent_offset(v, b"NODATE  TXT") + 22, bytes(4))

    with VM(image, setup=setup) as v:
        assert "\n----------           NODATE.TXT  1 bytes\n" in v.cmd("ls -l")
