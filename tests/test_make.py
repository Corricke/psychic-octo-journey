"""What "make run" does to disk.img before it starts QEMU. test_update.py has
more about update.sh, which does the work."""

import os
import re
import shutil
import struct
import subprocess
from hashlib import md5

from octo import FAT_OFFSET, QEMU, ROOT, UTF8, VM

IN_USE = "disk.img is in use: shut down that OctoOS first."


class Project:
    """A directory with what "make disk" needs, which is not much. os.img is
    as it was built, and disk.img is the disk of a VM."""

    def __init__(self, v):
        self.dir = v.dir + "/project"
        os.mkdir(self.dir)
        for file in "Makefile", "update.sh":
            shutil.copy(ROOT / file, self.dir)
        self.image = self.dir + "/os.img"
        shutil.copy(v.image, self.image)
        os.symlink(v.img, self.dir + "/disk.img")

    def make_disk(self, options=""):
        """(whether it worked, what it said)"""
        r = subprocess.run(["make", "-s", "-o", "os.img",
                            f"QEMU={QEMU} {options}", "disk"],
                           cwd=self.dir, capture_output=True, text=True,
                           env={k: x for k, x in os.environ.items()
                                if not k.startswith("MAKE")})
        return r.returncode == 0, r.stdout + r.stderr

    def new_file(self, path):
        """What the new os.img has under that name."""
        return subprocess.run(["mtype", "-i", f"{self.image}@@{FAT_OFFSET}",
                               "::" + path], capture_output=True).stdout

    def put_new(self, path, data):
        subprocess.run(["mcopy", "-o", "-i", f"{self.image}@@{FAT_OFFSET}",
                        "-", "::" + path], input=data, check=True, env=UTF8)

    def append(self, path, data):
        """A newer version has more in that file, or brings it."""
        self.put_new(path, self.new_file(path) + data)

    def was_ours(self, path, data):
        """An older version brought that file."""
        self.append("/bin/versions.md5",
                    f"{md5(data).hexdigest()}  {path[1:]}\n".encode())

    def change_program(self, name, size):
        self.append(f"/bin/{name}.elf", bytes(size))

    def leave_free(self, v, size):
        """A file takes the rest of the disk."""
        free = re.search(rb"([\d ]+) bytes free", v.mtools("mdir", "::"))
        v.put("/BIG", bytes(int(free[1].replace(b" ", b"")) - size))


def program(v, name):
    return v.disk_file(f"/bin/{name}.elf")


def test_the_disk_of_a_running_system_is_left_alone(image):
    with VM(image) as v:
        p = Project(v)
        p.change_program("greet", 9000)
        v.cmd("write note.txt mine")
        with open(v.img, "rb") as f:
            before = f.read()
        for options in "", "-nographic":
            ok, said = p.make_disk(options)
            assert not ok and IN_USE in said, said
        # A QEMU that doesn't get as far as the disk can't tell.
        ok, said = p.make_disk(f"-qmp unix:{v.dir}/none/qmp,server,nowait")
        assert not ok and "qmp" in said, said
        with open(v.img, "rb") as f:
            assert f.read() == before
        assert "Hello, mine!" in v.cmd("greet < note.txt")
        v.poweroff()

        size = len(program(v, "greet"))
        assert p.make_disk() == (True, "")
        assert len(program(v, "greet")) == size + 9000
        assert v.fsck()[0], v.fsck()[1]
        v.start()
        assert v.cmd("cat note.txt") == "mine\n"
        assert "Hello, mine!" in v.cmd("greet < note.txt")


def test_a_new_disk(image):
    with VM(image) as v:
        v.poweroff()
        p = Project(v)
        os.unlink(p.dir + "/disk.img")
        assert p.make_disk() == (True, "")
        with open(p.dir + "/disk.img", "rb") as f, open(p.image, "rb") as g:
            assert f.read() == g.read()
        assert sorted(os.listdir(p.dir)) == ["Makefile", "disk.img", "os.img",
                                             "update.sh"]
        # A disk that isn't there at the moment is no reason for a new one.
        os.unlink(p.dir + "/disk.img")
        os.symlink("/none/octo.img", p.dir + "/disk.img")
        ok, said = p.make_disk()
        assert not ok and "disk.img leads to /none/octo.img, which isn't " \
            "there.\n" in said, said
        assert os.readlink(p.dir + "/disk.img") == "/none/octo.img"


def test_what_a_disk_of_an_older_version_gets(image):
    """Its own programs and texts stay as they are, but this one is ours."""
    with VM(image) as v:
        v.poweroff()
        p = Project(v)
        guess, shopping = ((ROOT / "examples" / name).read_bytes()
                           for name in ("guess.bas", "shopping.bas"))
        v.put("/examples/guess.bas", b"PRINT 1\n")
        v.put("/examples/mine.bas", b"PRINT 2\n")
        v.mtools("mdel", "::/examples/shopping.bas", "::/web/page.html")
        v.put("/web/start.html", b"mine")
        v.put("/web/guide.html", b'<li><a href="#mine">mine</a>\n')
        p.was_ours("/README.md", b"OctoOS 0.7\n")
        v.put("/README.md", b"OctoOS 0.7\n")
        v.put("/bin/roots.pem", b"whom we believed before\n")
        v.mtools("mdel", "::/bin/server.html")
        assert p.make_disk() == (True, "")
        assert v.disk_file("/bin/roots.pem") == \
            (ROOT / "certificates/roots.pem").read_bytes()
        assert v.disk_file("/bin/server.html") == \
            (ROOT / "user/server.html").read_bytes()
        assert v.disk_file("/examples/guess.bas") == b"PRINT 1\n"
        assert v.disk_file("/examples/mine.bas") == b"PRINT 2\n"
        assert v.disk_file("/examples/shopping.bas") == shopping
        assert v.disk_file("/web/start.html") == b"mine"
        assert v.disk_file("/web/page.html") == \
            (ROOT / "web/page.html").read_bytes()
        # The guide is always the newest, and nobody's own.
        guide = p.new_file("/web/guide.html")
        assert len(guide) > 1000 and v.disk_file("/web/guide.html") == guide
        assert v.fsck()[0], v.fsck()[1]

        # There was a text before there was the guide. What he has written
        # there is his own.
        assert v.disk_file("/README.md") is None
        v.put("/README.md", b"to do\n")
        assert p.make_disk() == (True, "")
        assert v.disk_file("/README.md") == b"to do\n"

        # A folder that isn't there at all.
        v.mtools("mdeltree", "::/examples")
        assert p.make_disk() == (True, "")
        assert v.disk_file("/examples/guess.bas") == guess
        assert v.disk_file("/examples/shopping.bas") == shopping
        # A file of that name is none of ours.
        v.mtools("mdeltree", "::/examples")
        v.put("/examples", b"my list")
        assert p.make_disk() == (True, "")
        assert v.disk_file("/examples") == b"my list"

        v.mtools("mdeltree", "::/web")
        assert p.make_disk() == (True, "")
        for name in "start.html", "page.html", "help.html":
            assert v.disk_file("/web/" + name) == \
                (ROOT / "web" / name).read_bytes()
        assert v.disk_file("/web/guide.html") == guide

        # Without room for all of them it says which are missing, and next
        # time there may be some.
        v.mtools("mdel", "::/examples")
        p.leave_free(v, 9000)
        ok, said = p.make_disk()
        assert ok and "There is no room for /examples" in said, said
        for f in (ROOT / "examples").iterdir():
            there = v.disk_file("/examples/" + f.name)
            assert there == (None if f"/{f.name} on disk.img" in said
                             else f.read_bytes()), f.name
        v.mtools("mdel", "::/BIG")
        assert p.make_disk() == (True, "")
        assert v.disk_file("/examples/guess.bas") == guess
        assert v.fsck()[0], v.fsck()[1]


def test_an_older_disk_gets_what_nobody_has_changed(image):
    """Files as an earlier version has brought them are replaced, all others
    in these folders stay."""
    with VM(image) as v:
        v.poweroff()
        p = Project(v)
        old = b"' an older version\n"
        for name in "/examples/life.bas", "/examples/tune.bas", \
                "/web/start.html":
            p.was_ours(name, old)
        others = {"/examples/tune.bas": old + b"' changed\n",
                  "/examples/guess.bas": old,       # this never was one
                  "/examples/mine.bas": old, "/web/page.html": b""}
        for name in "/examples/life.bas", "/web/start.html":
            v.put(name, old)
        for name, text in others.items():
            v.put(name, text)
        for _ in range(2):
            assert p.make_disk() == (True, "")
            for name in "/examples/life.bas", "/web/start.html":
                assert v.disk_file(name) == (ROOT / name[1:]).read_bytes()
            for name, text in others.items():
                assert v.disk_file(name) == text, name

        # Without room for the newest one the old one stays, and as it was.
        old += b"\n\n"
        p.was_ours("/examples/life.bas", old)
        v.put("/examples/life.bas", old)
        p.append("/examples/life.bas", bytes(9000))
        p.leave_free(v, 0)
        no_room = "There is no room for /examples/life.bas on disk.img."
        for _ in range(2):
            ok, said = p.make_disk()
            assert ok and no_room in said, said
            assert v.disk_file("/examples/life.bas") == old
        v.mtools("mdel", "::BIG")
        assert p.make_disk() == (True, "")
        assert v.disk_file("/examples/life.bas") == \
            p.new_file("/examples/life.bas")
        assert v.fsck()[0], v.fsck()[1]


def test_all_versions_are_known(image):
    """Who changes an example or a page has to tell versions.md5."""
    lines = (ROOT / "versions.md5").read_text().splitlines()
    newest = {name: sum for sum, name in (line.split() for line in lines
                                          if not line.startswith("#"))}
    files = [*(ROOT / "examples").iterdir(), *(ROOT / "web").iterdir()]
    assert files
    for f in files:
        name = f"{f.parent.name}/{f.name}"
        assert re.fullmatch(r"[\w./-]+", name), "no blanks: see update.sh"
        line = f"{md5(f.read_bytes()).hexdigest()}  {name}"
        assert newest.get(name) == line.split()[0], \
            f"add this line behind the others of this file: {line}"
        # Or update.sh takes that for a link that somebody has kept.
        assert not re.search(rb'(?m)^<li><a href="[^"]*">.*</a>$',
                             f.read_bytes()), name


def test_kept_links_are_no_change(image):
    """What "Keep This Page" in Web has put into the start page comes along
    into the newest one. test_web.py knows how that writes them."""
    links = (b'<li><a href="http://a.test/?q=1&amp;b=%41">9% \\1 $(it)</a>\n'
             b'<li><a href="/web/mine.html">\xe2\x80\x9cMine\xe2\x80\x9d'
             b'</a>\n')
    page = b'<h1>Old</h1>\n<ul id="kept">\n<li><a href="/a">a</a>, old\n%s' \
        b'</ul>\n<p>%s\n'
    newest = (ROOT / "web/start.html").read_bytes()
    before, end, after = newest.partition(b"</ul>\n")
    with VM(image) as v:
        v.poweroff()
        p = Project(v)
        p.was_ours("/web/start.html", page % (b"", b""))
        for old, new in (
                (page % (links, b""), before + links + end + after),
                (before + links + end + after, before + links + end + after),
                (page % (links, b"mine"), page % (links, b"mine"))):
            v.put("/web/start.html", old)
            assert p.make_disk() == (True, "")
            assert v.disk_file("/web/start.html") == new

        # If there is no room for that, the old one comes back: it has one
        # cluster, and the new one needs two.
        room = 2048 - len(page % (b"", b""))
        old = page % (room // len(links) * links, b"")
        v.put("/web/start.html", old)
        p.leave_free(v, 0)
        ok, said = p.make_disk()
        assert ok and "no room for /web/start.html" in said, said
        assert v.disk_file("/web/start.html") == old
        assert v.fsck()[0], v.fsck()[1]


def test_a_disk_without_room_for_a_new_version(image):
    """It stays as it is, with a system that fits together. What gets smaller
    is no help, as it may be written last."""
    with VM(image) as v:
        v.poweroff()
        p = Project(v)
        sizes = [len(program(v, "greet"))]
        p.change_program("greet", 60000)
        sizes.append(sizes[0] + 60000)
        p.put_new("/bin/desktop.elf", p.new_file("/bin/desktop.elf")[:200000])
        with open(p.image, "r+b") as f:
            f.seek(512)
            f.write(b"another kernel")
        for name in ("/web/guide.html", "/examples/life.bas",
                     "/web/new.html"):
            p.append(name, b"new\n")
        old, new = (-(-size // 2048) for size in sizes)
        p.leave_free(v, (new - old - 1) * 2048)
        with open(v.img, "rb") as f:
            before = f.read()
        ok, said = p.make_disk()
        assert ok and "disk.img has 2 KB too little room" in said, said
        with open(v.img, "rb") as f:
            assert f.read() == before

        # Two more are enough.
        v.mtools("mdel", "::BIG")
        p.leave_free(v, (new - old) * 2048)
        assert p.make_disk() == (True, "")
        for name in "greet", "desktop", "serve":
            assert program(v, name) == p.new_file(f"/bin/{name}.elf")
        assert v.disk_file("/web/guide.html") == \
            p.new_file("/web/guide.html")
        with open(v.img, "rb") as f:
            assert f.read(526)[512:] == b"another kernel"
        assert v.disk_file("/web/new.html") == b"new\n"
        assert v.fsck()[0], v.fsck()[1]


def test_a_file_in_the_last_cluster(image):
    """mtools takes that for damage if it is told to check the disk."""
    with VM(image) as v:
        v.poweroff()
        p = Project(v)
        with open(v.img, "rb") as f:
            f.seek(FAT_OFFSET)
            boot = f.read(512)
        cluster, reserved, fats, entries, sectors, _, size = \
            struct.unpack_from("<BHBHHBH", boot, 13)
        first = reserved + fats * size + entries // 16
        last = (sectors - first) // cluster + 1
        # The start of a small file, and its end there.
        v.put("/ENDS.TXT", b"x" * (cluster * 512 + 1))
        entry = v.mtools("mshowfat", "::ENDS.TXT").decode()
        start = int(entry.split("<")[1].split("-")[0].rstrip(">\n"))
        with open(v.img, "rb") as f:
            f.seek(FAT_OFFSET + reserved * 512 + start * 2)
            second, = struct.unpack("<H", f.read(2))
        for i in range(fats):
            fat = (reserved + i * size) * 512
            v.poke(fat + start * 2, struct.pack("<H", last))
            v.poke(fat + second * 2, b"\0\0")
            v.poke(fat + last * 2, b"\xff\xff")
        assert v.fsck()[0], v.fsck()[1]

        p.change_program("greet", 9000)
        assert p.make_disk() == (True, "")
        assert v.fsck()[0], v.fsck()[1]
