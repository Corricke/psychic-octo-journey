"""update.sh, which brings an older disk up to date. test_make.py has what it
does with the files there."""

import os
import re
import resource
import shutil
import signal
import struct
import subprocess
from pathlib import Path

from octo import FAT_OFFSET, QEMU, ROOT, UTF8, VM, utf8
from test_make import Project, program

UPDATED = "has the new OctoOS now, and your files are as they were.\n"
OURS = b"Hello from the OctoOS filesystem!\n"       # hello.txt


def update(new, disk, shell="sh", env=(), script=ROOT / "update.sh",
           **options):
    """(how it ended, what it said)"""
    r = subprocess.run([shell, script, new, disk],
                       env={**os.environ, "QEMU": QEMU, **dict(env)},
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       text=True, **options)
    return r.returncode, r.stdout


def contents(path):
    with open(path, "rb") as f:
        return f.read()


def outdated(v):
    """A new os.img, with a little that the disk of this VM doesn't have yet.
    The disk also has files of its owner."""
    p = Project(v)
    with open(p.image, "r+b") as f:
        f.seek(512)
        f.write(b"another kernel")
    p.change_program("greet", 9000)
    p.append("/web/guide.html", b"new\n")
    p.put_new("/web/new.html", b"new\n")
    p.put_new("/settings", b"windows yes\n")       # only for new disks
    subprocess.run(["mdel", "-i", f"{p.image}@@{FAT_OFFSET}", "::hello.txt"],
                   check=True)
    v.put("/mine.txt", b"mine\n" * 1000)
    v.mtools("mmd", "::My Letters")
    v.put("/My Letters/a [1].txt", b"Dear A.\n")
    return p


def is_done(v, p):
    return (program(v, "greet"), v.disk_file("/web/guide.html"),
            v.disk_file("/web/new.html"), v.disk_file("/hello.txt"),
            v.disk_file("/settings"), v.disk_file("/mine.txt")) == \
        (p.new_file("/bin/greet.elf"), p.new_file("/web/guide.html"), b"new\n",
         None, None, b"mine\n" * 1000) and \
        contents(v.img)[512:526] == b"another kernel" and v.fsck()[0]


class Tools:
    """Other commands for update.sh than this computer has, in front of
    them."""

    def __init__(self, v):
        self.dir = v.dir + "/tools"
        os.mkdir(self.dir)
        self.env = {"PATH": f"{self.dir}:{os.environ['PATH']}"}

    def add(self, name, script):
        """$real is the one that this computer has."""
        path = Path(self.dir, name)
        real = shutil.which(QEMU if name == "qemu" else name)
        path.write_text(f"#!/bin/sh\nreal={real}\n{script}")
        path.chmod(0o755)


def test_shells_and_odd_names(image):
    """It works in any sh, and with any name of a disk, also if the name only
    leads to it. What else is in the directory stays as it is, and so do
    folders that cd would rather go to."""
    with VM(image) as v:
        v.poweroff()
        p = outdated(v)
        before = contents(v.img)
        others = [Path(p.dir, "others", name) for name in (
            "new/bin/greet.elf", "new/README.md", "beside/all/README.md")]
        for file in others:
            file.parent.mkdir(parents=True, exist_ok=True)
            file.write_bytes(b"not of this disk")
        env = {"CDPATH": f".:{p.dir}/others"}
        Path(p.dir, "qemu").symlink_to(shutil.which(QEMU))
        names = ["a disk, mine.img", "-a@@b.img", "$(x) 'y' \"z\" \\n*.img"]
        shells = [s for s in ("sh", "dash", "bash") if shutil.which(s)]
        for name, shell in zip(names, shells * 3):
            there = Path(p.dir, "a folder" + name)
            there.mkdir()
            disk = there / name
            disk.write_bytes(before)
            disk.chmod(0o666)
            (there / "link").symlink_to(name)
            # Seen from there, as somebody types it.
            code, said = update("../os.img", "link", shell,
                                {**env, "QEMU": "../qemu"}, cwd=there)
            assert (code, said) == (0, "link " + UPDATED), said
            assert sorted(os.listdir(there)) == sorted([name, "link"])
            assert (there / "link").is_symlink()
            assert disk.stat().st_mode & 0o777 == 0o666
            shutil.copy(disk, v.img)
            assert is_done(v, p), name
            # Once more, and nothing happens to it.
            now = disk.stat()
            assert update("../os.img", f"./{name}", shell, env,
                          cwd=there) == \
                (0, f"./{name} has this OctoOS already.\n")
            assert disk.stat() == now
        for file in others:
            assert file.read_bytes() == b"not of this disk"
        # A line end is easily lost, and then it is another disk.
        mine, other = Path(p.dir, "x\n"), Path(p.dir, "x")
        mine.write_bytes(before)
        other.write_bytes(before)
        assert update(p.image, mine) == (0, f"{mine} {UPDATED}")
        assert other.read_bytes() == before != mine.read_bytes()


def test_only_the_kernel_is_new(image):
    with VM(image) as v:
        v.poweroff()
        p = Project(v)
        with open(p.image, "r+b") as f:
            f.seek(512)
            f.write(b"another kernel")
        assert update(p.image, v.img) == (0, f"{v.img} {UPDATED}")
        assert contents(v.img)[512:526] == b"another kernel"


def test_names_in_other_letters(image):
    """FAT takes small and large letters for the same, and another computer
    may list the same files in another order."""
    with VM(image) as v:
        for name in "examples", "web", "hello.txt", "bin":
            v.cmd(f"mv {name} {name.swapcase()}")
        v.cmd("mv WEB/start.html WEB/Start.html")
        v.poweroff()
        names = set(v.mtools("mdir", "-b", "::").decode().split())
        assert names >= {"::/EXAMPLES/", "::/WEB/", "::/HELLO.TXT",
                         "::/BIN/"}, names
        p = outdated(v)
        p.was_ours("/web/start.html", p.new_file("/web/start.html"))
        p.append("/web/start.html", b"new\n")
        tools, flag = Tools(v), v.dir + "/flag"
        tools.add("find", f"""
            [ "$1" = . ] || exec $real "$@"
            if [ -e "{flag}" ]; then
                rm "{flag}"
                $real "$@" | sort
            else
                touch "{flag}"
                $real "$@" | sort -r
            fi
            """)
        assert update(p.image, v.img, env=tools.env) == \
            (0, f"{v.img} {UPDATED}")
        assert is_done(v, p)
        assert v.disk_file("/web/start.html") == p.new_file("/web/start.html")


def test_what_no_longer_belongs_to_octoos(image):
    """It goes, if it is as OctoOS has brought it."""
    with VM(image) as v:
        v.poweroff()
        p = Project(v)
        # Here these have no older version that versions.md5 would know.
        for name in "greet", "ticker", "hello":
            p.was_ours(f"/bin/{name}.elf", program(v, name))
        gone = "/bin/greet.elf", "/bin/ticker.elf", "/bin/hello.elf", \
            "/hello.txt", "/lorem.txt"
        subprocess.run(["mdel", "-i", f"{p.image}@@{FAT_OFFSET}",
                        *("::" + name for name in gone)], check=True)
        v.put("/hello.txt", OURS + b"and from me\n")
        v.put("/bin/ticker.elf", b"my own ticker")
        # There was a text before there was the guide.
        p.was_ours("/README.md", b"# OctoOS\n")
        v.put("/README.md", b"# OctoOS\n")
        v.put("/settings", b"sound no\n")
        p.put_new("/settings", b"windows yes\n")
        v.put("/My Letter", OURS)
        # There is room for what is new when that is gone, and not before.
        p.change_program("wc", 30_000)
        assert len(v.disk_file("/lorem.txt")) > 30_000
        p.leave_free(v, 0)
        assert update(p.image, v.img) == (0, f"{v.img} {UPDATED}")
        assert program(v, "wc") == p.new_file("/bin/wc.elf")
        for name in *gone, "/README.md":
            assert v.disk_file(name) == {
                "/hello.txt": OURS + b"and from me\n",
                "/bin/ticker.elf": b"my own ticker"}.get(name), name
        assert v.disk_file("/settings") == b"sound no\n"
        assert v.disk_file("/My Letter") == OURS
        v.put("/README.md", b"# OctoOS\nand from me\n")
        assert update(p.image, v.img)[0] == 0
        assert v.disk_file("/README.md") == b"# OctoOS\nand from me\n"
        assert v.fsck()[0], v.fsck()[1]


def test_a_larger_disk(image):
    """It has another partition table, perhaps a number from Windows, and
    larger clusters."""
    with VM(image) as v:
        v.poweroff()
        p = outdated(v)
        sectors, part = 200_000, v.dir + "/part"
        with open(part, "wb") as f:
            f.truncate(sectors * 512)
        subprocess.run(["mkfs.fat", "-F", "16", "-s", "8", part], check=True,
                       stdout=subprocess.DEVNULL)
        everything = v.dir + "/everything"
        os.mkdir(everything)
        v.mtools("mcopy", "-s", "::*", everything)
        start = bytearray(contents(v.img)[:FAT_OFFSET])
        struct.pack_into("<I", start, 446 + 12, sectors)
        start[440:446] = b"ours"b"\0\0"
        with open(v.img, "wb") as f:
            f.write(start + contents(part))
        names = sorted(f"{everything}/{name}"
                       for name in os.listdir(everything))
        v.mtools("mcopy", "-s", *names, "::")

        # The sizes are counted in the clusters of this disk: in smaller ones
        # it would be more.
        p.put_new("/bin/greet.elf", bytes(5 * 4096 + 3000))
        old, new = (-(-len(f("/bin/greet.elf")) // 4096)
                    for f in (v.disk_file, p.new_file))
        gone = -(-len(v.disk_file("/hello.txt")) // 4096)
        p.leave_free(v, (new - old - gone - 1) * 4096)
        before = contents(v.img)
        code, said = update(p.image, v.img)
        assert code == 2 and "has 4 KB too little room" in said, said
        assert contents(v.img) == before
        v.mtools("mdel", "::BIG")

        assert update(p.image, v.img) == (0, f"{v.img} {UPDATED}")
        assert is_done(v, p)
        assert contents(v.img)[440:512] == start[440:512]
        assert len(contents(v.img)) == FAT_OFFSET + sectors * 512
        # It starts, with a kernel that is one.
        assert update(image, v.img)[0] == 0
        v.start()
        assert v.cmd('cat "My Letters/a [1].txt"') == "Dear A.\n"


def test_how_to_make_a_larger_disk(image):
    """What TECHNICAL.md says for that, on a disk with somebody's files."""
    text = (ROOT / "TECHNICAL.md").read_text()
    lines = text.split("\n## A larger disk\n")[1].split("```")[1]
    assert lines.startswith("sh\n")
    with VM(image) as v:
        v.cmd("mkdir 'My Letters'")
        v.cmd(utf8("write 'My Letters/Grüße an Ada.txt' Dear A."))
        v.cmd("write .hidden x")
        v.poweroff()
        old = contents(v.img)
        os.link(v.img, v.dir + "/my-disk.img")
        subprocess.run(["sh", "-ec", lines[3:]], cwd=v.dir, check=True,
                       env=UTF8, stdout=subprocess.DEVNULL,
                       stderr=subprocess.DEVNULL)
        assert contents(v.img) == old and not os.path.exists(v.dir + "/t")
        everything = v.mtools("mdir", "-/", "-b", "::")
        os.rename(v.dir + "/large.img", v.img)
        assert len(contents(v.img)) == 64 << 20 and v.fsck()[0], v.fsck()[1]
        assert sorted(v.mtools("mdir", "-/", "-b", "::").split()) == \
            sorted(everything.split())
        assert update(image, v.img) == \
            (0, f"{v.img} has this OctoOS already.\n")
        v.start()
        assert v.cmd(utf8("cat 'My Letters/Grüße an Ada.txt'")) == "Dear A.\n"
        assert "(64 MiB)" in v.cmd("disk")


def test_it_is_never_half_done(image):
    """Killed before any of the commands that write to the copy of the disk,
    or that put it in the disk's place, it leaves the disk as it was. Ctrl-C
    leaves nothing else, either, and comes too late for the last two. That is
    so before those that only read as well: bash has gone on after that."""
    with VM(image) as v:
        v.poweroff()
        p = outdated(v)
        before, tools, count = contents(v.img), Tools(v), v.dir + "/count"
        rest = Path(v.dir, "rest")
        rest.mkdir()
        for name in "cp", "mcopy", "mmd", "mdel", "mv", "rm", "od", "dd", \
                "cksum":
            # (Never two that run at the same time, or they can't be counted.)
            tools.add(name, f"""
                case "{name} $*" in
                *beside/copy* | "rm -rf {rest}"* | od* | dd* | "cksum ."*)
                    echo {name} >> "{count}"
                    [ $(wc -l < "{count}") != "$AT" ] || kill -$SIG 0 ;;
                esac
                exec $real "$@"
                """)

        def run(at, name="KILL", shell="sh"):
            """(how it ended, the commands, whether the disk is new, what is
            left behind). The disk is either as it was or done."""
            Path(count).write_text("")
            Path(v.img).write_bytes(before)
            code, said = update(
                p.image, v.img, shell, start_new_session=True,
                env={**tools.env, "AT": str(at), "SIG": name,
                     "TMPDIR": str(rest)},
                # Even if these tests run where Ctrl-C is ignored.
                preexec_fn=lambda: signal.signal(signal.SIGINT,
                                                 signal.SIG_DFL))
            new = contents(v.img) != before
            assert not new or is_done(v, p), (at, name, shell, code, said)
            left = [*Path(v.dir).glob("disk.img.*"), *rest.iterdir()]
            for path in left:
                shutil.rmtree(path)
            return code, Path(count).read_text().split(), new, left

        code, commands, new, left = run(0)
        assert (code, new, left) == (0, True, [])
        last = commands.index("mv") + 1
        assert commands[last:] == ["rm"]
        assert {"cp", "dd", "mcopy", "mdel"} < set(commands), commands
        bash = "bash" if shutil.which("bash") else "sh"
        for at, command in enumerate(commands, 1):
            ways = [(bash, "INT")]
            if command not in ("od", "dd", "cksum"):
                ways = [("sh", "KILL"),
                        ((bash, "INT"), ("sh", "INT"), ("sh", "TERM"))[at % 3]]
            for shell, name in ways:
                code, done, new, left = run(at, name, shell)
                if name == "KILL":
                    assert (code, new) == (-signal.SIGKILL, at > last), at
                elif at < last:
                    assert (code, new, left) == (
                        130 if name == "INT" else 143, False, []), \
                        (at, command, shell, name, code, new, left)
                else:
                    assert (code, new, left) == (0, True, []), \
                        (at, command, shell, name, code, new, left)


def test_a_folder_that_has_to_grow(image):
    """A new name in /bin may need a cluster of its own."""
    with VM(image) as v:
        v.poweroff()
        p = Project(v)
        p.put_new("/bin/new.elf", bytes(3000))
        before, count = contents(v.img), 0
        while re.search(rb"<\d+>$", v.mtools("mshowfat", "::bin").strip()):
            count += 1
            v.put(f"/bin/F{count}", b"")
        # With one file less it is full, but hasn't grown yet.
        Path(v.img).write_bytes(before)
        for i in range(1, count):
            v.put(f"/bin/F{i}", b"")
        p.leave_free(v, 2 * 2048)
        before = contents(v.img)
        code, said = update(p.image, v.img)
        assert code == 2 and "has 2 KB too little room" in said, said
        assert contents(v.img) == before
        v.mtools("mdel", "::BIG")
        p.leave_free(v, 3 * 2048)
        assert update(p.image, v.img) == (0, f"{v.img} {UPDATED}")
        # (The last cluster has something now: see test_make.py.)
        r = subprocess.run(["mtype", "-i", f"{v.img}@@{FAT_OFFSET}",
                            "::bin/new.elf"], capture_output=True,
                           env={**os.environ, "MTOOLS_SKIP_CHECK": "1"})
        assert r.stdout == bytes(3000), r
        assert v.fsck()[0], v.fsck()[1]


def test_folders_with_names_of_ours(image):
    """Where the files of the owner are, they stay. In /bin they are in the
    way, which isn't damage."""
    with VM(image) as v:
        v.poweroff()
        p = outdated(v)
        fine = contents(v.img)
        for name in "web/page.html", "web/start.html", "hello.txt":
            v.mtools("mdel", "::" + name)
            v.mtools("mmd", "::" + name)
            v.put(f"/{name}/mine", b"mine\n")
        assert update(p.image, v.img) == (0, f"{v.img} {UPDATED}")
        for name in "web/page.html", "web/start.html", "hello.txt":
            assert v.disk_file(f"/{name}/mine") == b"mine\n"
        assert program(v, "greet") == p.new_file("/bin/greet.elf")
        assert v.fsck()[0], v.fsck()[1]

        for name, commands, why in (
                ("bin/greet.elf", ("mdel", "mmd"),
                 "/bin/greet.elf is a folder, but OctoOS needs a file"),
                ("bin", ("mdeltree",),
                 "/bin is a file, but OctoOS needs a folder")):
            Path(v.img).write_bytes(fine)
            for command in commands:
                v.mtools(command, "::" + name)
            if name == "bin":
                v.put("/bin", b"my bin\n")
            before = contents(v.img)
            code, said = update(p.image, v.img)
            assert code == 2 and f"On {v.img}, {why} of that name." in said, \
                said
            assert contents(v.img) == before


def test_damaged_disks(image):
    """mtools would do harm there. They only get the new kernel, which can
    repair some of that."""
    with VM(image) as v:
        v.poweroff()
        p = outdated(v)
        # Or nobody would notice that a file is in the same place.
        p.put_new("/bin/greet.elf", bytes(9000) + program(v, "greet"))
        p.change_program("wc", 9000)
        fine = contents(v.img)
        reserved, fats, entries, _, _, size = \
            struct.unpack_from("<HBHHBH", fine, FAT_OFFSET + 14)
        fat, root = reserved * 512, (reserved + fats * size) * 512

        def first_cluster(name):
            said = v.mtools("mshowfat", "::" + name).decode()
            return int(re.search(r"<(\d+)", said)[1])

        def second_table():
            v.poke(fat + size * 512 + 2 * first_cluster("mine.txt"), b"\0\0")

        def both_tables():
            for i in range(2):
                v.poke(fat + i * size * 512 + 2 * first_cluster("mine.txt"),
                       b"\0\0")

        def two_in_one_place():
            entry = fine.index(b"MINE    TXT", FAT_OFFSET + root) - FAT_OFFSET
            v.poke(entry + 26,
                   struct.pack("<H", first_cluster("bin/greet.elf")))

        def two_of_ours_in_one_place():
            """Whichever is written later frees what the other has got."""
            for i in range(2):
                v.poke(fat + i * size * 512 + 2 * first_cluster("bin/wc.elf"),
                       struct.pack("<H", first_cluster("bin/greet.elf")))

        def folder_in_itself():
            letters = first_cluster("My Letters")
            at = root + entries * 32 + (letters - 2) * fine[FAT_OFFSET + 13] \
                * 512 + 32 * 4      # behind the last one
            v.poke(at, b"LOOP       \x10" + bytes(14) +
                   struct.pack("<H", letters) + bytes(4))

        # What is in a folder within itself would fill up this computer, and
        # where the tables are wrong, mtools may come to no end when it writes.
        tools, log = Tools(v), Path(v.dir, "log")
        tools.add("mcopy", f"""
            case "$*" in
            "-s -n -i disk@@1M "*) echo reads >> "{log}" ;;
            "-D "*) echo writes >> "{log}" ;;
            esac
            exec $real "$@"
            """)
        for damage, does in ((second_table, set()),
                             (folder_in_itself, set()),
                             (both_tables, {"reads"}),
                             (two_in_one_place, {"reads", "writes"}),
                             (two_of_ours_in_one_place,
                              {"reads", "writes"})):
            Path(v.img).write_bytes(fine)
            damage()
            log.write_text("")
            before = contents(v.img)
            code, said = update(p.image, v.img, env=tools.env)
            assert set(log.read_text().split()) == does, damage.__name__
            assert code == 2 and "is damaged, so only its kernel" in said, \
                (damage.__name__, said)
            now = contents(v.img)
            assert now[512:526] == b"another kernel", damage.__name__
            assert now[FAT_OFFSET:] == before[FAT_OFFSET:], damage.__name__

        # Without these it is not.
        Path(v.img).write_bytes(fine)
        assert update(p.image, v.img)[0] == 0 and is_done(v, p)


def test_it_looks_at_both_disks_first(image):
    """What isn't what it should be is left alone, and so is the other one."""
    with VM(image) as v:
        v.poweroff()
        p = outdated(v)
        mine, new = contents(v.img), contents(p.image)
        no_list, started = p.dir + "/no-list", p.dir + "/started"
        shutil.copy(p.image, no_list)
        subprocess.run(["mdel", "-i", f"{no_list}@@{FAT_OFFSET}",
                        "::bin/versions.md5"], check=True)
        shutil.copy(v.img, started)
        others = bytearray(mine)
        others[3:446] = bytes(443)
        elsewhere = bytearray(mine)
        struct.pack_into("<I", elsewhere, 446 + 8, 63)
        empty = bytearray(mine)
        empty[FAT_OFFSET:FAT_OFFSET + 512] = bytes(512)
        for first, second, why in (
                (None, None, "There is no file"),
                (new, None, "There is no file"),
                (started, mine, "has been started already"),
                (no_list, mine, "isn't OctoOS 1.0 or anything newer"),
                (new[:FAT_OFFSET + 500_000], mine, "or it is damaged"),
                (b"", mine, "or it is damaged"),
                (new, others, "isn't a disk of OctoOS"),
                (new, elsewhere, "isn't a disk of OctoOS"),
                (new, empty, "isn't a disk of OctoOS"),
                (new, b"", "isn't a disk of OctoOS")):
            names = []
            for name, data in ("first", first), ("second", second):
                names.append(f"{p.dir}/{name}")
                Path(names[-1]).unlink(missing_ok=True)
                if data is not None:
                    Path(names[-1]).write_bytes(
                        contents(data) if isinstance(data, str) else data)
            before = [os.path.exists(n) and contents(n) for n in names]
            code, said = update(*names)
            assert code == 1 and why in said and said.count("\n") == 1, \
                (why, said)
            assert [os.path.exists(n) and contents(n) for n in names] == \
                before, why
            assert not [n for n in os.listdir(p.dir) if "second." in n]
        # (Whoever is root may do everything.)
        for file, may, why in (p.image, 0o200, "You may not read "), \
                (v.img, 0o200, "You may not read "), \
                (v.img, 0o400, "You may not write to "):
            if os.geteuid():
                os.chmod(file, may)
                assert update(p.image, v.img) == (1, f"{why}{file}.\n")
                os.chmod(file, 0o600)
        for words in [], [p.image], [p.image, v.img, v.img]:
            r = subprocess.run(["sh", ROOT / "update.sh", *words],
                               capture_output=True, text=True)
            assert r.returncode == 1 and "octoos.img my-disk.img" in r.stderr
        assert contents(v.img) == mine


def test_when_the_computer_is_in_the_way(image):
    """A full disk around OctoOS, files that aren't there although nobody has
    said so, and an OctoOS that is started from the disk meanwhile."""
    with VM(image) as v:
        v.poweroff()
        p = outdated(v)
        v.put("/web/start.html", v.disk_file("/web/start.html").replace(
            b"</ul>\n", b'<li><a href="/a">a</a>\n</ul>\n', 1))
        p.was_ours("/web/start.html", p.new_file("/web/start.html"))
        p.append("/web/start.html", b"new\n")
        before = contents(v.img)

        def stays(code, why, kernel=False, **options):
            """Or only the kernel is new."""
            result = update(p.image, v.img, **options)
            assert result[0] == code and why in result[1], result
            now = contents(v.img)
            if kernel:
                assert now[512:526] == b"another kernel", why
                assert now[FAT_OFFSET:] == before[FAT_OFFSET:], why
                Path(v.img).write_bytes(before)
            assert contents(v.img) == before, why
            assert not [n for n in os.listdir(v.dir) if "disk.img." in n], why

        stays(2, "stays as it is", preexec_fn=lambda: resource.setrlimit(
            resource.RLIMIT_FSIZE, (8_000_000, 8_000_000)))
        no_room = "echo 'x: No space left on device' >&2 ; exit "
        for name, what, code, why in (
                ("df", "*) echo; echo x 9999999 9 20000 1% / ; exit ;;", 2,
                 "isn't enough room on this computer"),
                # It doesn't always end with an error then.
                ("mcopy", f"*::bin/greet.elf) {no_room} 0 ;;", 2,
                 "isn't enough room on this computer"),
                ("mcopy", f"*all) {no_room} 1 ;;", 2,
                 "isn't enough room on this computer"),
                ("mcopy", f"*new) {no_room} 0 ;;", 2,
                 "isn't enough room on this computer"),
                ("mcopy", "*::bin/greet.elf) exit 0 ;;", 2, "is damaged"),
                # Neither the new one gets there nor the old one again.
                ("mcopy", "*copy*::web/start.html) exit 1 ;;", 2,
                 "is damaged"),
                ("mv", "*) exit 1 ;;", 2, "stays as it is"),
                ("mktemp", "*) exit 1 ;;", 2, "stays as it is"),
                ("qemu", f"*) [ ! -e '{v.img}'.*/copy ] || {{\n"
                 "echo 'Failed to get \"write\" lock'; exit 1; } ;;", 1,
                 "is in use: shut down that OctoOS first."),
                ("qemu", "*) echo 'no such option'; exit 1 ;;", 1,
                 "no such option")):
            tools = Tools(v)
            tools.add(name, f'case "$*" in\n{what}\nesac\nexec $real "$@"\n')
            env = {**tools.env, "QEMU": "qemu"} if name == "qemu" else \
                tools.env
            stays(code, why, why == "is damaged", env=env)
            shutil.rmtree(tools.dir)

        # Somebody starts OctoOS while the copy gets to a slow drive, and may
        # have shut it down again. What he has saved there stays.
        tools = Tools(v)
        env = {**tools.env, "QEMU": "qemu"}
        tools.add("sync", f"touch '{tools.dir}/started'\n")
        tools.add("qemu", f"[ ! -e '{tools.dir}/started' ] || {{\n"
                  "echo 'no \" lock'; exit 1; }\nexec $real \"$@\"\n")
        stays(1, "is in use", env=env)
        tools.add("sync", f"""
            echo saved | mcopy -i "{v.img}@@{FAT_OFFSET}" - ::saved.txt
            echo mark | dd of="{v.img}" bs=512 seek=2047 conv=notrunc
            """)
        code, said = update(p.image, v.img, env=tools.env)
        assert code == 1 and "has been started meanwhile" in said, said
        assert v.disk_file("/saved.txt") == b"saved\n"
        assert contents(v.img)[512:526] != b"another kernel"
        Path(v.img).write_bytes(before)
        shutil.rmtree(tools.dir)

        # A file that hasn't got there, although nobody has said so, and that
        # OctoOS can do without.
        tools = Tools(v)
        tools.add("mcopy", 'case "$*" in *new/web/new.html*) exit 0 ;; esac\n'
                  'exec $real "$@"\n')
        assert update(p.image, v.img, env=tools.env) == (
            0, f"There is no room for /web/new.html on {v.img}.\n"
            f"{v.img} {UPDATED}")
        assert v.disk_file("/web/new.html") is None
        assert program(v, "greet") == p.new_file("/bin/greet.elf")
        Path(v.img).write_bytes(before)
        shutil.rmtree(tools.dir)

        # mcopy has been seen to go round in circles, and only a limit ends it.
        text = (ROOT / "update.sh").read_text()
        assert "\nulimit -t 60 " in text
        script = Path(p.dir, "update.sh")
        script.write_text(text.replace("ulimit -t 60 ", "ulimit -t 1 "))
        tools = Tools(v)
        tools.add("mcopy", 'case "$1" in -D) while :; do :; done ;; esac\n'
                  'exec $real "$@"\n')
        stays(2, "is damaged", True, env=tools.env, script=script)

        assert update(p.image, v.img)[0] == 0 and is_done(v, p)
        assert b'<li><a href="/a">a</a>\n</ul>' in \
            v.disk_file("/web/start.html")


def test_drives_of_other_kinds(image):
    """A USB stick and a folder of another computer have no links, and their
    names can have blanks. Some don't know how much room they have."""
    with VM(image) as v:
        v.poweroff()
        p = outdated(v)
        before, tools = contents(v.img), Tools(v)
        tools.add("ln", """
            case "$PWD" in *disk.img.*) exit 1 ;; esac
            exec $real "$@"
            """)
        for line in "//server/My Files 900000000 20000 800000000 1% /mnt/a b", \
                "none 0 0 0 - /mnt/a b":
            Path(v.img).write_bytes(before)
            tools.add("df", f"echo; echo '{line}'\n")
            assert update(p.image, v.img, env=tools.env) == \
                (0, f"{v.img} {UPDATED}"), line
            assert is_done(v, p)


def test_as_on_a_mac(image):
    """There QEMU takes a disk that is in use, and the sums come from another
    program. (Only as far as that can be tried elsewhere.)"""
    with VM(image) as v:
        v.poweroff()
        p = outdated(v)
        before, tools = contents(v.img), Tools(v)
        tools.add("uname", "echo Darwin\n")
        tools.add("md5sum", "exit 127\n")
        tools.add("md5", f"[ $1 = -q ] && {shutil.which('md5sum')} | "
                         "cut -c 1-32\n")
        tools.add("lsof", f'[ "$1" = "{v.img}" ]\n')
        assert update(p.image, v.img, env=tools.env) == \
            (1, f"{v.img} is in use: shut down that OctoOS first.\n")
        assert contents(v.img) == before
        tools.add("lsof", "exit 1\n")
        assert update(p.image, v.img, env=tools.env) == \
            (0, f"{v.img} {UPDATED}")
        assert is_done(v, p)
