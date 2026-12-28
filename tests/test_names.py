"""Long file names, mv, and the dates of files. What OctoOS writes must be
right for mtools and fsck.fat too, and the other way round."""

import re
import struct
import subprocess
import time

from octo import FAT_OFFSET, VM
from test_shell import Terminal
from test_storage import check, directory, dirent_offset, layout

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
            assert v.cmd(f"write {quote}{name}{quote} in {name[:20]}") == \
                "ok\n", name
        shown = listing(v)
        for name, short in NAMES:
            assert shown[name].endswith(" bytes"), name
            want = f"in {name[:20]}\n"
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

    with VM(image, setup=setup) as v:
        shown = listing(v)
        for name in names:
            assert shown[name] == f"{len(name[:30]) + 1} bytes", name
            quoted = f'"{name}"' if len(name) < 255 else "zzzzzz~1"
            assert v.cmd(f"cat {quoted}") == name[:30] + "\n", name
            assert v.cmd(f"echo new > {quoted}") == "", name
        assert list(listing(v)) == list(shown)      # the names have stayed
        for name in names:
            quoted = f'"{name}"' if len(name) < 255 else "zzzzzz~1"
            assert v.cmd(f"mv {quoted} bin") == "", name
        shown = listing(v, "bin")
        for i, name in enumerate(names):
            assert shown[name] == "4 bytes", name
            quoted = f'"bin/{name}"' if len(name) < 250 else "bin/zzzzzz~1"
            if i % 2:
                assert v.cmd(f"rm {quoted}") == "", name
        check(v)
        for i, name in enumerate(names):
            assert v.disk_file("/bin/" + name) == \
                (None if i % 2 else b"new\n"), name


def test_names_that_cannot_be_typed(image):
    """Letters outside ASCII, in long and in short names."""
    foreign = ["\u65e5\u672c.txt", "na\u00efve.txt", "Caf\u00e9 au lait.text"]

    def setup(v):
        for name in foreign:
            v.put("/" + name, name.encode())
        v.put("/ODD.TXT", b"odd")
        v.poke(dirent_offset(v, b"ODD     TXT"), b"\x05\x1f/")

    with VM(image, setup=setup) as v:
        shown = listing(v)
        # The second one has only a short name, with a byte D8 in it.
        for name, i in (("__.TXT", 0), ("na:d8ve.txt", 1)):
            assert name in shown, shown
            assert v.cmd("cat " + name).encode("latin1") == \
                foreign[i].encode()
        assert v.cmd("cat :e5:1f:2f.txt") == "odd"
        assert v.cmd("mv :e5:1f:2f.txt fine.txt") == ""

        # Moving them to another directory doesn't change them.
        cafe = next(name for name in shown if name.startswith("CAF"))
        v.cmd("mkdir sub")
        for name in ("__.txt", "na:d8ve.txt", cafe):
            assert v.cmd(f"mv {name} sub") == "", name
        assert v.cmd("mv sub/na:d8ve.txt sub/naive.txt") == ""
        # There, one that is the same but for its short name is replaced.
        v.poweroff()
        v.put("/" + foreign[0], b"newer")
        v.start()
        assert v.cmd("mv __.txt sub") == ""
        check(v)
        assert v.disk_file("/sub/" + foreign[0]) == b"newer"
        assert v.disk_file("/sub/" + foreign[2]) == foreign[2].encode()
        assert v.disk_file("/sub/naive.txt") == foreign[1].encode()
        assert v.disk_file("/fine.txt") == b"odd"
        assert v.mtools("mdir", "-b", "::/sub").count(b"\n") == 3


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
                ("mv hello.txt gone/x", "bad path: gone/x"),
                ("mv hello.txt gone/", "there is no such directory"),
                ("mv hello.txt lorem.txt/x", "bad path"),
                ("mv hello.txt a:b", "bad path: a:b"),
                ("mv hello.txt 'dot.'", "bad path: dot."),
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
    """The way up from a directory leads elsewhere, nowhere, or in a circle.
    Trusting it could make a directory part of itself."""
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
        assert v.cmd("mv a a/b") == damaged.format("a")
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
        assert v.cmd("\x1b[A").endswith("\n" + text + "\n")     # history
        assert v.cmd("hello " + "x" * 249) == "Hello from ring 3!\n"
        name = "n" * 247
        assert v.cmd(f"echo {'x' * 5}{'y' * 5} > {'m' * 237}") == ""
        assert v.cmd("cat " + "m" * 237) == "xxxxxyyyyy\n"
        assert v.cmd(f"write {name} x") == "ok\n"
        assert v.cmd("wc " + name) == "1 lines, 1 words, 2 bytes\n"
        said = v.cmd("test/names.elf")
        assert said.startswith("file name too long\n"), said
        assert said.endswith("names: ok\n"), said
        check(v)
        assert v.disk_file("/" + "n" * 255) == b"long"
        assert v.disk_file("/" + name) == b"x\n"


def test_long_current_directory(image):
    """The prompt may take several rows. The line editor has to know where
    it ends, and the terminal must not wrap it by itself."""
    part = "a directory with a long name, 40 chars.x"
    assert len(part) == 40
    with VM(image) as v:
        for _ in range(6):                      # 6 * 41 = 246
            v.cmd(f"mkdir '{part}'")
            assert v.cmd(f"cd '{part}'") == ""
        v.cmd("mkdir 'a bit too long'")
        assert v.cmd("cd 'a bit too long'") == \
            "path too long: a bit too long\n"
        assert v.cmd("cd abitto~1") != ""       # what counts is the prompt
        assert v.cmd("write leaf.txt far down") == "ok\n"
        v.cmd("echo x > leaf2.txt")
        assert v.cmd("wc leaf.txt") == "1 lines, 2 words, 9 bytes\n"
        v.cmd("clear")
        whole = "octo:" + f"/{part}" * 6 + "> "
        typed = "echo " + "abcdefghij" * 24
        v.send(typed + "\x01" + "\x1b[C" * 7 + "\x7f" * 2 + "XY\x05Z")
        typed = "echo XY" + typed[7:] + "Z"
        want = [(whole + typed)[i:i + 80].rstrip()
                for i in range(0, len(whole + typed), 80)]

        def shown():
            wide = Terminal(132)
            wide.feed(v.out[v.out.rindex(b"octo:"):].decode())
            return v.screen()[:len(want)] == want == \
                [row.rstrip() for row in wide.rows]
        v.wait_for(shown)
        assert v.cmd("").endswith("XY" + typed[7:] + "\n")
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
