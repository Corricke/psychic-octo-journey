"""The filesystem must never lose or damage data, whatever goes wrong."""

import random
import re
import shutil
import struct
import time

from octo import FAT_OFFSET, VM, utf8


def layout(v):
    """(offset of the first FAT, of the root directory, of cluster 2,
    bytes per cluster) in the partition, from its boot sector."""
    with open(v.img, "rb") as f:
        f.seek(2048 * 512)
        b = f.read(512)
    spc, reserved, fats, entries = struct.unpack_from("<BHBH", b, 13)
    fat_size, = struct.unpack_from("<H", b, 22)
    root = (reserved + fats * fat_size) * 512
    return reserved * 512, root, root + entries * 32, spc * 512


def dirent_offset(v, name83):
    """Offset of a root directory entry in the partition."""
    _, root, data, _ = layout(v)
    with open(v.img, "rb") as f:
        f.seek(2048 * 512 + root)
        return root + f.read(data - root).index(name83)


def is_in_root(v, name83):
    """The same as a question, for while the machine runs."""
    try:
        return dirent_offset(v, name83) > 0
    except ValueError:
        return False


def check(v):
    v.poweroff()
    clean, report = v.fsck()
    assert clean, report


def free_bytes(v):
    """How much room there is on the disk, as mtools count it."""
    out = v.mtools("mdir", "::").decode()
    return int(out.splitlines()[-2].replace("bytes free", "")
               .replace(" ", ""))


def fill(v, leave):
    """Fill the disk until only about `leave` bytes are free."""
    v.put("/FILLER.BIN", bytes(free_bytes(v) - leave))


def test_failed_overwrite_keeps_the_old_file(image):
    def setup(v):
        v.put("/KEEP.TXT", b"precious\n")
        fill(v, 20000)

    with VM(image, setup=setup) as v:
        assert "disk full" in v.cmd("cat lorem.txt > keep.txt")
        assert v.cmd("cat keep.txt") == "precious\n"
        assert "disk full" in v.cmd("run bin/cp.elf lorem.txt new.txt")
        assert "new.txt" not in v.cmd("ls")
        assert v.cmd("write keep.txt fits") == "ok\n"
        check(v)
        assert v.disk_file("/KEEP.TXT") == b"fits\n"


def test_too_big_a_write_keeps_the_old_file(image):
    """Too big is only what the disk has no room for."""
    big = bytes(range(256)) * 4096 + b"!"

    def setup(v):
        v.put("/BIG.BIN", big)
        v.put("/HUGE.BIN", bytes(8 << 20))
        v.put("/KEEP.TXT", b"precious\n")

    with VM(image, setup=setup) as v:
        assert v.cmd("run bin/cp.elf big.bin b2.bin", 60) == \
            "1048577 bytes copied\n"
        assert "disk full" in v.cmd("run bin/cp.elf huge.bin keep.txt", 60)
        assert v.cmd("cat keep.txt") == "precious\n"
        check(v)
        assert v.disk_file("/B2.BIN") == big


def test_directories_grow(image):
    with VM(image) as v:
        v.cmd("mkdir many")
        v.cmd("cd many")
        for i in range(0, 100, 10):
            v.mark = len(v.out)
            for k in range(i, i + 10):
                v.send(f"write f{k} number {k}\r")
            for _ in range(10):
                v.expect("ok\r\n")
        assert v.cmd("ls").count("\n") == 102
        assert v.cmd("cat f99") == "number 99\n"
        for i in range(100):
            v.cmd(f"rm f{i}")
        v.cmd("cd ..")
        assert v.cmd("rm many") == ""
        check(v)


BAD_NAME = "a name can't contain \"*:<>?\\| or what can't be typed, " \
           "or end in a dot or a space"


def test_names_and_paths(image):
    def setup(v):
        v.put("/bin/script", "write 日本.txt x\n".encode())

    with VM(image, setup=setup) as v:
        for bad in ("...", "dot.", "a*b", "a:b", "a?b", "a\\b", "a|b", "a<b",
                    "a>b", 'a"b', "bin/a:b"):
            assert v.cmd(f"write {bad} text") == f"{BAD_NAME}: {bad}\n"
        for bad in ("' '", "'space '", "'a. '", "'a|b'", "'a<b'"):
            assert BAD_NAME in v.cmd(f"echo text > {bad}"), bad
            assert BAD_NAME in v.cmd(f"mkdir {bad}"), bad
        assert v.cmd("do bin/script").startswith(BAD_NAME)
        for bad, why in (("//", "bad path"), ("..", "bad path"),
                         ("bin/.", "bad path"),
                         ("x/y", "no such directory in the path"),
                         ("x/../y", "no such directory in the path"),
                         ("hello.txt/y", "no such directory in the path")):
            assert v.cmd(f"mkdir {bad}") == f"{why}: {bad}\n"
        assert v.cmd("ls").count("\n") == 6         # and none were made
        v.cmd("mkdir sub")
        assert v.cmd("write //sub//a.txt one") == "ok\n"
        assert v.cmd("cat /sub/../sub/./a.txt") == "one\n"
        assert v.cmd("cat //sub/a.txt") == "one\n"
        assert "no such file or directory" in v.cmd("ls nowhere")
        assert "not a directory" in v.cmd("cd hello.txt")
        assert "is a directory" in v.cmd("cat sub")
        assert "not empty" in v.cmd("rm sub")
        v.cmd("cd sub")
        v.cmd("rm a.txt")
        assert "current directory" in v.cmd("rm /sub")
        for path in (".", "..", "/", "../.", "/sub/.."):
            assert "cannot remove" in v.cmd("rm " + path), path
        assert v.cmd("cd ../sub/.././sub") == ""
        assert v.cmd("write here.txt x") == "ok\n"
        assert v.cmd("cat /sub/here.txt") == "x\n"
        check(v)


def test_names_only_other_systems_make(image):
    def setup(v):
        v.put("/ODD.TXT", b"odd\n")
        v.poke(dirent_offset(v, b"ODD     TXT"), b"O D+D   T X")

    with VM(image, setup=setup) as v:
        assert "O D+D.T X  4 bytes" in v.cmd("ls")
        assert v.cmd("cat 'o d+d.t x'") == "odd\n"
        assert v.cmd("rm 'o d+d.t x'") == ""
        check(v)


def test_stopped_programs_leave_old_files_alone(image):
    with VM(image) as v:
        for how in ("k", "f"):              # killed by Ctrl-C, or crashed
            v.cmd("write keep.txt precious")
            v.send(f"test/half.elf {how} > out.txt\r")
            if how == "k":
                v.expect("half written")
                v.send("\x03")
            v.expect("/KEEP.TXT not saved".lower())
            v.expect("octo:/> ")
            assert v.cmd("cat keep.txt") == "precious\n"
            assert v.cmd("cat out.txt") == "output so far\n"
        # The file can also have the number that input or output had.
        for fd in "012":
            assert "/keep.txt not saved" in v.cmd("test/half.elf f" + fd), fd
            assert v.cmd("cat keep.txt") == "precious\n", fd
        check(v)


def test_very_deep_directories(image):
    with VM(image) as v:
        for _ in range(28):                 # 28 * 9 = 252 characters
            v.cmd("mkdir deepdir8")
            assert v.cmd("cd deepdir8") == ""
        assert v.cmd("write leaf.txt far down") == "ok\n"
        assert v.cmd("wc leaf.txt") == "1 lines, 2 words, 9 bytes\n"
        v.cmd("mkdir deepdir8")
        assert "path too long" in v.cmd("cd deepdir8")
        assert v.cmd("cat leaf.txt") == "far down\n"
        # A path as long as fits on the command line.
        assert v.cmd("cat " + "./" * 121 + "leaf.txt") == "far down\n"
        check(v)


def test_files_from_other_systems(image):
    """Long names, read-only files and volume labels."""
    def setup(v):
        v.put("/A long file name.text", b"long\n")
        v.put("/LOCKED.TXT", b"locked\n")
        v.mtools("mattrib", "+r", "::/LOCKED.TXT")

    with VM(image, setup=setup) as v:
        assert "A long file name.text  5 bytes" in v.cmd("ls")
        assert v.cmd("rm alongf~1.tex") == ""
        assert "read-only" in v.cmd("rm locked.txt")
        assert "read-only" in v.cmd("write locked.txt no")
        assert "read-only" in v.cmd("echo no > locked.txt")
        assert v.cmd("cat locked.txt") == "locked\n"
        check(v)            # orphaned long-name entries would show here


def test_damaged_files_do_no_harm(image):
    """Directory entries and chains with impossible values."""
    def setup(v):
        v.put("/BADSTART.TXT", b"x" * 5000)
        v.put("/BADSIZE.TXT", b"x" * 5000)
        v.put("/LOOP.TXT", b"x" * 5000)
        v.poke(dirent_offset(v, b"BADSTARTTXT") + 26, b"\xf0\xff")
        v.poke(dirent_offset(v, b"BADSIZE TXT") + 28, b"\xff\xff\xff\xff")
        at = dirent_offset(v, b"LOOP    TXT")
        with open(v.img, "rb") as f:
            f.seek(2048 * 512 + at + 26)
            first = f.read(2)
        v.poke(layout(v)[0] + 2 * struct.unpack("<H", first)[0], first)
        v.poke(at + 28, struct.pack("<I", 100000))

    def read_only(v):
        """Then the check at the start leaves them alone."""
        setup(v)
        with open(v.dir + "/rules", "w") as f:
            f.write(rules_from("write_aio", 1, 'iotype = "write"\n'
                               'errno = "5"\n'))

    with VM(image, setup=read_only, drive=FAULTY) as v:
        before = v.cmd("heap")
        assert "read error" in v.cmd("cat badstart.txt")
        # Of this one there is more to read than there is.
        assert "read error" in v.cmd("cat badsize.txt")
        assert "read error" in v.cmd("cat hello.txt >> badsize.txt")
        v.cmd("cat loop.txt", 20)
        assert v.cmd("heap") == before

    def too_many(v):
        """Then it does so as well, but they can be removed."""
        setup(v)
        for i in range(8):
            v.put(f"/F{i}", b"")
            v.poke(dirent_offset(v, b"F%d         " % i) + 28, b"\x01")

    with VM(image, setup=too_many) as v:
        assert b"more\r\n" in v.out        # than it would put right
        before = v.cmd("heap")
        for name in ("badstart.txt", "badsize.txt", "loop.txt"):
            assert v.cmd("rm " + name) == ""
        assert v.cmd("heap") == before
        assert v.cmd("cat hello.txt") == "Hello from the OctoOS filesystem!\n"
        v.poweroff()
        assert v.disk_file("/LOREM.TXT").count(b"\n") == 700


def test_shutdown_saves_open_files(image):
    with VM(image) as v:
        v.cmd("run bin/ticker.elf > log.txt &")
        v.cmd("echo x")
        check(v)
        assert v.disk_file("/LOG.TXT") is not None


def test_two_writers_append_to_one_file(image):
    with VM(image) as v:
        v.cmd("echo start > log.txt")
        v.cmd("ticker >> log.txt &")
        v.cmd("sleep .7")                   # it has said something by now
        for i in range(3):
            v.cmd(f"echo shell {i} >> log.txt")
        v.cmd("kill 2")
        assert v.cmd("cat log.txt").startswith(
            "start\nshell 0\nshell 1\nshell 2\n[tick]")
        v.cmd("hello >> empty.txt")
        assert v.cmd("cat empty.txt") == "Hello from ring 3!\n"
        check(v)


def test_long_name_across_sectors(image):
    """The entries of one long name spread over two directory sectors."""
    name = "a very long file name indeed, with many entries for one file.txt"

    def setup(v):
        v.mtools("mmd", "::/D")
        for i in range(11):         # with "." and "..": three slots left
            v.put(f"/D/F{i}", b"x")
        v.put("/D/" + name, b"long\n")

    with VM(image, setup=setup) as v:
        assert v.cmd("rm d/averyl~1.txt") == ""
        assert v.cmd("ls d").count("\n") == 13
        check(v)


def test_big_directory(image):
    def setup(v):
        v.mtools("mmd", "::/D")
        names = [f"F{i}" for i in range(400)]
        for name in names:
            open(f"{v.dir}/{name}", "w").close()
        v.mtools("mcopy", *(f"{v.dir}/{name}" for name in names), "::/D")

    with VM(image, setup=setup) as v:
        listing = v.cmd("ls d").splitlines()
        assert [line.split()[0] for line in listing] == \
            [".", ".."] + [f"F{i}" for i in range(400)]


# ---- a disk with errors -----------------------------------------------------

FAULTY = ("-drive if=ide,format=raw,werror=report,"
          "file.driver=blkdebug,file.config={dir}/rules,"
          "file.image.filename={}")


def test_a_read_error_is_called_one(image):
    """One sector of a directory can't be read, once."""
    def faulty(find):
        def setup(v):
            v.mtools("mmd", "::DOCS")
            v.put("/DOCS/NOTE.TXT", b"old\n")
            # At the start the kernel looks for room that is lost, and the
            # shell for /settings and /startup. So there are errors before
            # that one.
            with open(v.dir + "/rules", "w") as f:
                f.write(f'[inject-error]\nevent = "read_aio"\nonce = "on"\n'
                        f'sector = "{2048 + find(v) // 512}"\nerrno = "5"\n'
                        * (4 if find == root else 2))
        return VM(image, setup=setup, drive=FAULTY)

    def inside(name83):
        def find(v):
            _, _, data, cluster_size = layout(v)
            with open(v.img, "rb") as f:
                f.seek(2048 * 512 + dirent_offset(v, name83) + 26)
                cluster, = struct.unpack("<H", f.read(2))
            return data + (cluster - 2) * cluster_size
        return find

    root = lambda v: layout(v)[1]
    for find, line, name in (
            (root, "cat docs/note.txt", "/docs/note.txt"),
            (root, "write docs/note.txt new", "docs/note.txt"),
            (root, "mkdir docs/sub", "docs/sub"),
            (root, "echo new >> docs/note.txt", "/docs/note.txt"),
            (root, "mv docs/note.txt x", "docs/note.txt"),
            (inside(b"DOCS       "), "mv hello.txt docs/note.txt",
             "docs/note.txt"),
            (inside(b"BIN        "), "wc hello.txt", "wc"),
            (inside(b"BIN        "), "run bin/wc.elf hello.txt",
             "bin/wc.elf")):
        with faulty(find) as v:
            for path in b"/settings", b"/startup":
                assert (b"read error: " + path in v.out) == (find == root)
            assert v.cmd(line).startswith(f"read error: {name}\n"), line
            assert "error" not in v.cmd(line), line
            check(v)


def rules_from(event, n, error):
    """Rules for blkdebug: errors from the nth event of a kind on. The
    boot sector's own write, which marks the disk, doesn't count."""
    n += event == "write_aio"
    return "".join(f'[set-state]\nevent = "{event}"\n'
                   f'state = "{i}"\nnew_state = "{i + 1}"\n'
                   for i in range(1, n)) + \
        f'[inject-error]\nevent = "{event}"\nstate = "{n}"\n' + error


def test_failing_to_free_space_is_reported(image):
    def setup(v):
        v.put("/BIG.BIN", bytes(300_000))
        with open(v.dir + "/rules", "w") as f:
            f.write(rules_from("write_aio", 2, 'once = "on"\nerrno = "5"\n'))

    with VM(image, setup=setup, drive=FAULTY) as v:
        assert v.cmd("rm big.bin") == \
            "disk error: some space was not freed\n"
        assert "no such file" in v.cmd("cat big.bin")
        assert v.cmd("write new.txt fine") == "ok\n"
        v.poweroff()
        assert v.disk_file("/NEW.TXT") == b"fine\n"


def test_a_disk_that_refuses_to_write(image):
    """Everything on it can still be read, wherever it is."""
    late = b"%d\n" * 1000 % tuple(range(1000))

    def setup(v):
        v.put("/BIG.BIN", bytes(600_000))   # so this needs another part
        v.put("/LATE.TXT", late)            # of the FAT
        shutil.copyfile(v.img, v.dir + "/before")
        with open(v.dir + "/rules", "w") as f:
            f.write(rules_from("write_aio", 1,
                               'iotype = "write"\nerrno = "5"\n'))

    with VM(image, setup=setup, drive=FAULTY) as v:
        for line in ("write new.txt x", "rm big.bin", "mkdir d",
                     "mv big.bin 'a long name'", "cp late.txt hello.txt",
                     "echo x >> late.txt"):
            assert "error" in v.cmd(line), line
            assert v.cmd("cat late.txt") == late.decode(), line
            assert v.cmd("wc big.bin").endswith("600000 bytes\n"), line
        v.poweroff()
        with open(v.dir + "/before", "rb") as f, open(v.img, "rb") as g:
            f.seek(FAT_OFFSET)
            g.seek(FAT_OFFSET)
            assert f.read() == g.read()


def only_harmless(v, also, n):
    """fsck may find nothing worse than what fat.c promises, and lines that
    match `also`. Returns whether it found nothing at all."""
    clean, report = v.fsck()
    for line in report.splitlines():
        assert re.fullmatch(
            r"fsck\.fat .*|Reclaimed \d+ unused clusters? .*|"
            r"FATs differ but appear to be intact\.|  Using first FAT\.|"
            r"Orphaned long file name part .*|  Auto-deleting\.|"
            r"Leaving filesystem unchanged\.|"
            r".* files, .* clusters|\s*|" + also, line), (n, report)
    return clean


def break_off(image, setup, command, verify, also=r"", once=False,
              what="write", stride=1):
    """Run a command again and again, with the disk refusing the 1st write
    and all later ones, then the 2nd, and so on until it goes through.
    Whatever is on the disk then must pass verify(vm, succeeded, n) and
    only_harmless(). With `once`, only the nth write fails; `what` can also
    be "flush". With a stride it is only about every so many-th write."""
    if not once and what == "write":
        power_cuts(image, setup, command, verify, also)
    once = 'once = "on"\n' if once else ""
    event = {"write": "write_aio", "flush": "flush_to_disk"}[what]
    rng = random.Random(2)
    tries = [n + rng.randrange(stride) for n in range(1, 60 * stride, stride)]
    for n in tries:
        def write_rules(v):
            setup(v)
            with open(v.dir + "/rules", "w") as f:
                f.write(rules_from(event, n, f'iotype = "{what}"\n'
                                             f'errno = "5"\n' + once))

        with VM(image, setup=write_rules, drive=FAULTY) as v:
            succeeded = v.cmd(command) == ""
            v.poweroff()
            clean = only_harmless(v, also, n)
            verify(v, succeeded, n)
        if succeeded and clean:
            assert n > 1, "nothing was tested"
            return n
    raise AssertionError("never finished")


LOGGED = ("-drive if=ide,format=raw,file.driver=blklogwrites,"
          "file.file.driver=file,file.file.filename={},"
          "file.log.driver=file,file.log.filename={dir}/log")


def writes_between_flushes(log):
    """Read QEMU's log of what was written: [[(offset, sector), ...], ...]"""
    with open(log, "rb") as f:
        data = f.read()
    magic, _, entries, size = struct.unpack_from("<QQQI", data)
    assert magic == 0x6A736677736872
    steps, at = [[]], size
    for _ in range(entries):
        sector, count, flags, _ = struct.unpack_from("<QQQQ", data, at)
        at += size
        for i in range(count):
            steps[-1].append(((sector + i) * size, data[at:at + size]))
            at += size
        if flags & 1:
            steps.append([])
    return steps


def junk_in_free_space(v):
    """Fill the first free clusters with what looks like files."""
    fat, _, data, size = layout(v)
    junk = b"JUNK    BIN\x20" + bytes(14) + b"\x02\x00\x10\x00\x00\x00"
    with open(v.img, "r+b") as f:
        f.seek(FAT_OFFSET + fat)
        table = struct.unpack("<7000H", f.read(14000))
        for c in [c for c, used in enumerate(table) if not used][:50]:
            f.seek(FAT_OFFSET + data + (c - 2) * size)
            f.write(junk * (size // len(junk)))


def power_cuts(image, setup, command, verify, also):
    """A drive may do in any order what it was told to write since the last
    flush. Run a command, and look at what a power cut could leave: after
    each flush, some of the next writes done and others not."""
    def start_log(v):
        setup(v)
        junk_in_free_space(v)
        shutil.copyfile(v.img, v.dir + "/before")
        with open(v.dir + "/log", "w") as f:
            f.truncate(1 << 24)

    def some_of(n):
        """Sets of writes that got through, but not all of them."""
        if n < 4:
            return [[i for i in range(n) if bits >> i & 1]
                    for bits in range(2 ** n - 1)]
        every = range(n)
        if n > 60:                  # a large piece of data
            return [[], every[:-1], every[1:], every[:n // 2],
                    [i for i in every if rng.random() < 0.9]]
        return [list(every[:i]) for i in every] + \
            [list(every[i:]) for i in every[1:]] + \
            [[i for i in every if i != j] for j in every] + \
            [[i for i in every if rng.random() < 0.5] for _ in range(5)]

    rng = random.Random(1)
    with VM(image, setup=start_log, drive=LOGGED) as v:
        assert v.cmd(command) == ""
        v.poweroff()
        steps = writes_between_flushes(v.dir + "/log")
        assert not steps.pop(), "not flushed at the end"
        assert steps and all(steps), "nothing was tested"
        with open(v.dir + "/before", "rb") as f:
            disk = bytearray(f.read())
        with open(v.img, "rb") as f:
            after = f.read()
        for n, step in enumerate(steps):
            for chosen in some_of(len(step)):
                state = disk[:]
                for i in chosen:
                    offset, sector = step[i]
                    state[offset:offset + len(sector)] = sector
                with open(v.img, "wb") as f:
                    f.write(state)
                only_harmless(v, also, (n, chosen))
                verify(v, None, (n, chosen))
            for offset, sector in step:
                disk[offset:offset + len(sector)] = sector
        assert disk == after


# In these tests verify(v, done, n) gets None for done after a power cut:
# either state is all right then.

def test_broken_off_overwrite(image):
    old, new = b"old" * 1000, b"new" * 1000

    def setup(v):
        v.put("/KEEP.TXT", old)
        v.put("/NEW", new)

    def verify(v, done, n):
        assert v.disk_file("/KEEP.TXT") in ([new] if done else [old, new]), n

    def undone(v, done, n):
        done |= b"some space was not freed" in v.out
        assert v.disk_file("/KEEP.TXT") == (new if done else old), n
        assert done or "Reclaimed" not in v.fsck()[1], n

    command = "cat new > keep.txt"
    assert break_off(image, setup, command, verify) > 4
    assert break_off(image, setup, command, undone, once=True) > 4
    assert break_off(image, setup, command, undone, what="flush",
                     once=True) == 4            # data, name, free space


def test_broken_off_rm(image):
    def verify(v, done, n):
        assert v.disk_file("/ALONGF~1.TXT") in \
            ([None] if done else [None, b"x" * 5000]), n

    assert break_off(
        image, lambda v: v.put("/A long file name.txt", b"x" * 5000),
        "rm alongf~1.txt", verify) > 3


def directory(v, name, count):
    """Make a directory with files F0, F1... that contain their names. A
    sector has 16 entries, a cluster 64, and "." and ".." take two."""
    v.mtools("mmd", "::/" + name)
    names = [f"F{i}" for i in range(count)]
    for file in names:
        with open(f"{v.dir}/{file}", "w") as f:
            f.write(file)
    v.mtools("mcopy", *(f"{v.dir}/{file}" for file in names), "::/" + name)


def test_broken_off_rm_over_a_sector_border(image):
    """The first parts of the name go last. If that fails, it says so."""
    def verify(v, done, n):
        assert not done or "Orphaned" not in v.fsck()[1], n
        assert v.disk_file("/D/F11") == b"F11", n

    for once in (False, True):
        break_off(image, lambda v: (directory(v, "D", 12),
                                    v.put("/D/A long file name.txt", b"x")),
                  "rm 'd/a long file name.txt'", verify, once=once)


def test_broken_off_mkdir(image):
    """In a directory that is full, so that it has to grow as well."""
    def verify(v, done, n):
        assert v.disk_file("/D/F61") == b"F61", n
        listing = v.mtools("mdir", "-b", "::/D").decode()
        assert not done or "/D/sub/" in listing, n

    assert break_off(image, lambda v: directory(v, "D", 62), "mkdir d/sub",
                     verify) > 4


def test_broken_off_long_name(image):
    """A new file whose name spreads over a sector border, or a cluster
    border, for which the directory has to grow."""
    name = "a name that is long enough to need several entries.text"
    for files in (11, 59):              # so three free slots are left
        for once in (False, True):
            def verify(v, done, n):
                listing = v.mtools("mdir", "-b", "::/D").decode()
                if done is None:
                    done = f"/D/{name}\n" in listing
                assert listing.count("\n") == files + done, (n, listing)
                assert (f"/D/{name}\n" in listing) == done, (n, listing)
                assert v.disk_file(f"/D/F{files - 1}") is not None, n
                assert v.disk_file("/D/" + name) == \
                    (b"text\n" if done else None), n

            assert break_off(image, lambda v: directory(v, "D", files),
                             f"echo text > 'd/{name}'", verify, once=once) > 4


# What fsck says about a file with two names, about a directory with the
# wrong "..", and about a file whose long name is half the old, half the new.
TWO_NAMES = (r"/.*  and|/.*|  share clusters\.|  Truncating .* to 0 bytes\.|"
             r"  File size is \d+ bytes, cluster chain length is 0 bytes\.")
WRONG_PARENT = r"/.*|  Invalid '\.\.' entry in the second slot\. Fixing\."
MIXED_NAME = (r"A new long file name starts within an old one\.|"
              r".*[Cc]hecksum .*|  \(Short name .*|"
              r"  Not auto-correcting this\.")


def put_right(v, n):
    """Start once more, with a disk without errors. Of what was broken off only
    parts of names may be left after that."""
    with open(v.dir + "/rules", "w"):
        pass
    v.start()
    v.poweroff()
    only_harmless(v, MIXED_NAME, n)
    report = v.fsck()[1]
    assert "Reclaimed" not in report and "differ" not in report, (n, report)


def broken_off_mv(image, setup, old, new, data, *, file="", replaced=None,
                  also=r"", target=None, short=None):
    """mv old new, which is a file or, with `file`, a directory with that
    file in it. target is what to type if new isn't. The file may also end
    up with only the short name `short`."""
    command = utf8(f"mv '{old}' '{target or new}'")
    old, new = f"/{old}{file}", f"/{new}{file}"

    def places(v):
        """Where the file is. It may have only its short name."""
        at_old = v.disk_file(old)
        if short and at_old is None:
            at_old = v.disk_file("/" + short)
        return at_old, v.disk_file(new)

    def cut(v, done, n):
        """The file is there, and after the next start it is in one place. Then
        doing it again brings it to the new one, if it isn't there."""
        at_old, at_new = places(v)
        if done:
            assert (at_old, at_new) == (None, data), n
            return
        assert data in (at_old, at_new), (n, at_old, at_new)
        assert at_new in (None, replaced, data), (n, at_new)
        put_right(v, n)
        at_old, at_new = places(v)
        assert (at_old, at_new) in ((data, None), (data, replaced),
                                    (None, data)), (n, at_old, at_new)
        if at_old is not None:
            name = old if v.disk_file(old) else "/" + short
            v.start()
            assert v.cmd(utf8(f"mv '{name.removesuffix(file)}' "
                              f"'/{target or new.removesuffix(file)}'")) == \
                "", n
            v.poweroff()
            assert places(v) == (None, data), n

    def undone(v, done, n):
        """An error that goes away leaves nothing half done."""
        done |= b"some space was not freed" in v.out
        want = (None, data) if done else (data, replaced)
        assert (v.disk_file(old), v.disk_file(new)) == want, n

    break_off(image, setup, command, cut, also)
    break_off(image, setup, command, undone, MIXED_NAME, once=True)


def test_broken_off_mv_in_place(image):
    """Within a directory where the new name fits in the old one's place,
    here with the border of two sectors in it."""
    old = "the old name of this file, quite long.text"
    new = "the new name of this file, long.text"
    for name in (new, "short.txt"):
        broken_off_mv(image, lambda v: (directory(v, "D", 12),
                                        v.put("/D/" + old, b"data" * 999)),
                      "D/" + old, "D/" + name, b"data" * 999,
                      also=MIXED_NAME, short="D/THEOLD~1.TEX")


def test_broken_off_mv_with_other_letters(image):
    """The same, with names that have more bytes than characters."""
    old = "der alte Name f\u00fcr diese Datei, sch\u00f6n lang.text"
    new = "\u043d\u043e\u0432\u043e\u0435 \u0438\u043c\u044f \u2013 5 \u20ac.text"
    broken_off_mv(image, lambda v: (directory(v, "D", 12),
                                    v.put("/D/" + old, b"data" * 999)),
                  "D/" + old, "D/" + new, b"data" * 999,
                  also=MIXED_NAME, short="D/DERALT~1.TEX")


def test_broken_off_mv_to_a_longer_name(image):
    """The new name needs room elsewhere: in the same sector, which takes
    one write, in another one, in both, or in a new cluster."""
    new = "a name that is much longer than the old one.text"
    for files, also in ((3, r""), (20, TWO_NAMES), (11, TWO_NAMES),
                        (62, TWO_NAMES)):
        broken_off_mv(image, lambda v: directory(v, "D", files),
                      "D/F2", "D/" + new, b"F2", also=also)


def test_broken_off_mv_to_another_case(image):
    """Then the new name can come first in the directory, and is what the
    same command finds under the old one. That of other letters is a harder
    case, as there can also be two files with such names."""
    for old, new, data in (("READ.ME", "Read.Me", b"data" * 999),
                           ("R\u00c9AD.ME", "r\u00c9ad.me", b"data" * 999),
                           ("r\u00e9ad.me", "r\u00c9ad.me", b"data" * 999),
                           ("r\u00e9ad.me", "r\u00c9ad.me", b"")):
        command = utf8(f"mv d/{old.lower()} d/{new}")

        def setup(v):
            directory(v, "D", 20)
            v.put("/D/" + old, data)
            v.mtools("mdel", *(f"::/D/F{i}" for i in range(3, 7)))

        def again(v, done, n):
            with open(v.dir + "/rules", "w"):
                pass
            v.start()
            assert v.cmd(command) == "", n
            listing = v.cmd("ls d")
            assert utf8(f"\n{new}  {len(data)} bytes\n") in listing, \
                (n, listing)
            assert listing.lower().count("ad.me") == 1, (n, listing)
            v.poweroff()
            assert v.disk_file("/D/" + new) == data, n
            assert "share" not in v.fsck()[1], n

        assert break_off(image, setup, command, again, TWO_NAMES +
                         r"|  Duplicate directory entry\.|"
                         r"\s+(First|Second) .*|  Auto-renaming second\.|"
                         r"  Renamed to .*") > 2


def test_broken_off_mv_to_another_directory(image):
    name = "a file with a long name.text"
    broken_off_mv(image, lambda v: (directory(v, "D", 12),
                                    v.put("/" + name, b"data" * 999)),
                  name, "D/" + name, b"data" * 999, target="D",
                  also=TWO_NAMES)


def test_broken_off_mv_over_a_file(image):
    broken_off_mv(image, lambda v: (directory(v, "D", 20),
                                    v.put("/Another file.text", b"new" * 999)),
                  "Another file.text", "D/F7", b"new" * 999, replaced=b"F7",
                  also=TWO_NAMES)
    broken_off_mv(image, lambda v: directory(v, "D", 20), "D/F7", "D/F3",
                  b"F7", replaced=b"F3")            # in one sector


def test_broken_off_mv_of_a_directory(image):
    def setup(v):
        directory(v, "D", 20)
        directory(v, "The other directory", 3)

    broken_off_mv(image, setup, "The other directory",
                  "D/The other directory", b"F2", file="/F2", target="D",
                  also=TWO_NAMES + "|" + WRONG_PARENT)


def test_errors_and_then_a_power_cut(image):
    """No flush works from the nth on, while the drive still takes data,
    and then the power goes. It may have written any of what it was told
    since the last good flush; the file must be in one of its places."""
    drive = LOGGED.replace("file.file.driver=file,file.file.filename={}",
                           "file.file.driver=blkdebug,file.file.config="
                           "{dir}/rules,file.file.image.filename={}")
    old, new = b"old\n", b"new\n"

    for command, places in (("write keep.txt new", ["/KEEP.TXT"]),
                            ("mv keep.txt d", ["/KEEP.TXT", "/D/KEEP.TXT"])):
        for n in (1, 2, 3):
            def setup(v):
                v.mtools("mmd", "::/D")
                v.put("/KEEP.TXT", old)
                shutil.copyfile(v.img, v.dir + "/before")
                with open(v.dir + "/log", "w") as f:
                    f.truncate(1 << 24)
                with open(v.dir + "/rules", "w") as f:
                    f.write(rules_from("flush_to_disk", n,
                                       'iotype = "flush"\nerrno = "5"\n'))

            with VM(image, setup=setup, drive=drive) as v:
                v.cmd(command)
                v.poweroff()
                steps = writes_between_flushes(v.dir + "/log")
                with open(v.dir + "/before", "rb") as f:
                    disk = bytearray(f.read())
                for offset, sector in sum(steps[:n - 1], []):
                    disk[offset:offset + 512] = sector
                loose = sum(steps[n - 1:], [])
                for bits in range(2 ** len(loose)):
                    state = disk[:]
                    for i, (offset, sector) in enumerate(loose):
                        if bits >> i & 1:
                            state[offset:offset + 512] = sector
                    with open(v.img, "wb") as f:
                        f.write(state)
                    found = [v.disk_file(p) for p in places]
                    assert old in found or new in found, (command, n, bits)
                    only_harmless(v, TWO_NAMES, (command, n, bits))


def test_a_directory_that_could_not_grow(image):
    """The drive fails to write the link to its new cluster, says so once,
    and forgets it, as drives do."""
    def setup(v):
        directory(v, "D", 62)
        v.put("/NEW.TXT", b"text\n")
        with open(v.dir + "/rules", "w") as f:
            f.write(rules_from("flush_to_disk", 2, 'iotype = "flush"\n'
                               'once = "on"\nerrno = "5"\n'))

    with VM(image, setup=setup, drive=FAULTY) as v:
        fat = FAT_OFFSET + layout(v)[0]

        def sector():
            with open(v.img, "rb") as f:
                f.seek(fat)
                return f.read(512)

        before = sector()
        assert v.cmd("mv new.txt d") == "write error\n"
        linked = sector()
        with open(v.dir + "/sector", "wb") as f:
            for i in range(0, 512, 2):      # all but the link
                end = before[i:i + 2] == b"\xff\xff"
                f.write(b"\xff\xff" if end else linked[i:i + 2])
        v.monitor(f'qemu-io ide0-hd0 "write -s {v.dir}/sector {fat} 512"')
        v.expect("ops/sec)\n")          # its report goes to our console
        assert v.cmd("mv new.txt d") == ""
        v.poweroff()
        assert v.disk_file("/D/NEW.TXT") == b"text\n"


def test_a_drive_stuck_in_a_command(image):
    """It offers data that nobody takes. That may cost one command, but the
    next one has to work."""
    with VM(image) as v:
        for port, value in ((0x1F6, 0xE0), (0x1F2, 1), (0x1F3, 0),
                            (0x1F4, 0), (0x1F5, 0), (0x1F7, 0x20)):
            v.monitor(f"o /b {port:#x} {value:#x}")
        v.cmd("cat hello.txt", 120)     # 10 s, more on a busy computer
        assert v.cmd("cat hello.txt", 30).startswith("Hello")


def test_mv_to_another_case_that_failed_says_so(image):
    """The old long name is in the sector before, and goes last."""
    def setup(v):
        directory(v, "D", 13)
        v.put("/D/File.Txt", b"x")
        with open(v.dir + "/rules", "w") as f:
            f.write(rules_from("write_aio", 2, 'once = "on"\nerrno = "5"\n'))

    with VM(image, setup=setup, drive=FAULTY) as v:
        said = v.cmd("mv d/File.Txt d/file.txt")
        assert "moved" in said or "file.txt" in v.cmd("ls d"), said


# ---- free space in pieces ---------------------------------------------------

def test_files_in_pieces(image):
    """New files go into the holes that removed ones have left."""
    with VM(image) as v:
        for i in range(60):
            assert v.cmd(f"write f{i}.txt small file {i}") == "ok\n"
        for i in range(0, 60, 2):
            assert v.cmd(f"rm f{i}.txt") == ""
        v.poweroff()
        v.start()               # looks for free clusters from the start again
        text = v.cmd("cat lorem.txt")
        assert v.cmd("cp lorem.txt pieces.txt") == "38392 bytes copied\n"
        assert v.cmd("cat pieces.txt") == text
        v.cmd("cat hello.txt >> pieces.txt")
        check(v)
        assert v.mtools("mshowfat", "::pieces.txt").count(b"<") > 10
        assert v.disk_file("/pieces.txt") == \
            v.disk_file("/lorem.txt") + v.disk_file("/hello.txt")
        for i in range(1, 60, 2):
            assert v.disk_file(f"/f{i}.txt") == b"small file %d\n" % i


def test_a_directory_that_is_not_there(image):
    """A name that ends in / is no name for a file."""
    with VM(image) as v:
        for line in ("write docs/ x", "echo x > docs/", "echo x >> docs/",
                     "cp hello.txt docs/"):
            assert "there is no such directory" in v.cmd(line), line
        # The editor doesn't start with what it could never save.
        assert "no such file or directory" in v.cmd("edit docs/")
        assert "docs" not in v.cmd("ls")
        assert "is a directory" in v.cmd("write bin/ x")
        assert v.cmd("cat hello.txt/").startswith("Hello")
        assert v.cmd("write hello.txt/ Bye") == "ok\n"
        assert v.cmd("cat hello.txt") == "Bye\n"


# ---- files in pieces of 64 KiB ----------------------------------------------

PIECE = 65536
# What fsck says about a file that was being added to.
MORE_CLUSTERS = (r"/.*|  File size is \d+ bytes, cluster chain length is "
                 r"> \d+ bytes\.|  Truncating file to \d+ bytes\.")


def random_bytes(n, seed=1):
    return random.Random(seed).randbytes(n)


def checksum(data):
    """What test/pieces.elf says."""
    total = 0
    for byte in data:
        total = (total * 31 + byte) & 0xFFFFFFFF
    return f"{len(data)} bytes, sum {total:x}\n"


def have_read(v, start):
    """What it says when it has read a file. All of the line has to be there,
    not only its beginning."""
    return re.findall(rb" is read: .*\n", v.out[start:])


def test_files_larger_than_the_memory(image):
    big = random_bytes(4_300_000)

    def setup(v):
        v.put("/big", big)
        fill(v, len(big) + 500_000)

    with VM(image, ["-m", "4M"], setup=setup) as v:
        before = v.cmd("heap")
        assert v.cmd("cp big copy", 120) == f"{len(big)} bytes copied\n"
        v.cmd("echo x > short")
        v.cmd("cat short >> copy")
        # No room for it once more: then there is nothing of it.
        assert "disk full" in v.cmd("cp copy another", 120)
        v.cmd("rm big")
        assert v.cmd("cat copy > again", 120) == ""
        assert v.cmd("heap") == before
        check(v)
        assert v.disk_file("/copy") == v.disk_file("/again") == big + b"x\n"
        assert v.disk_file("/another") is None


def test_adding_to_a_file(image):
    """At every place in a cluster, less than a piece and more. What was
    there stays where it is."""
    sizes = [0, 1, 511, 512, 2047, 2048, 2049, 6000, PIECE - 1, PIECE,
             PIECE + 1, 100_000]
    added = {"few": b"some\n", "much": random_bytes(70_000), "none": b"",
             "exact": random_bytes(PIECE, 2)}

    def setup(v):
        for name, data in added.items():
            v.put("/" + name, data)
        for n in sizes:
            for name in added:
                v.put(f"/{name}{n}", random_bytes(n, n))

    with VM(image, setup=setup) as v:
        clusters = v.mtools("mshowfat", "::few100000").split(b"<")[1][:4]
        for n in sizes:
            for name in added:
                assert v.cmd(f"cat {name} >> {name}{n}") == ""
        # To itself: only what it had at the start.
        v.cmd("cat exact >> exact")
        check(v)
        for n in sizes:
            for name, data in added.items():
                assert v.disk_file(f"/{name}{n}") == \
                    random_bytes(n, n) + data, (name, n)
        assert v.disk_file("/exact") == 2 * added["exact"]
        assert v.mtools("mshowfat", "::few100000").split(b"<")[1][:4] == \
            clusters


def test_adding_while_somebody_keeps_a_log(image):
    """Who adds much needs longer than who adds a line, again and again. He
    gets his turn nevertheless, and kill gets rid of him."""
    big = b"".join(b"%d\n" % i for i in range(60_000))
    line = b"one more line\n"
    with VM(image, setup=lambda v: v.put("/big", big)) as v:
        v.send("test/pieces.elf log log /go &\r")
        v.expect("log has a line\r\n")
        v.cmd("")
        assert v.cmd("cat big >> log", 60) == ""
        for _ in range(3):
            said = v.cmd("head -n 99999 big >> log &")
        v.cmd("kill " + re.search(r"\[(\d+)\]", said)[1], 60)
        v.prompt_until(lambda: "head" not in v.cmd("ps"))
        start = len(v.out)
        v.cmd("echo > go")
        v.wait_for(lambda: b" lines\r\n" in v.out[start:])
        lines = int(re.search(rb"log has (\d+) lines", v.out[start:])[1])
        v.prompt_until(lambda: "pieces" not in v.cmd("ps"))
        check(v)
        log = v.disk_file("/log")
        assert log.count(big) in (3, 4)
        assert log.count(line) == lines
        # What the last one had written when it was stopped.
        assert big.startswith(log.replace(big, b"").replace(line, b""))


def test_adding_while_somebody_moves_files(image):
    """Moving doesn't wait for who adds, so the end of the file is another one
    whenever he looks. He comes to an end nevertheless, and before there is
    nothing more to be moved."""
    big = random_bytes(700_000)

    def setup(v):
        v.put("/big", big)
        v.mtools("mmd", "::/dir")

    with VM(image, setup=setup) as v:
        v.send("test/pieces.elf turns log dir &\r")
        v.expect("log changes\r\n")
        v.cmd("")
        v.monitor("block_set_io_throttle ide0-hd0 3000000 0 0 0 0 0")
        assert "not saved" not in v.cmd("cat big >> log", 40)
        v.prompt_until(lambda: "pieces" not in v.cmd("ps"))
        assert int(re.search(rb"log had (\d+) turns", v.out)[1]) < 300
        check(v)
        there = v.disk_file("/log"), v.disk_file("/dir/last")
        assert sum(data.endswith(big) for data in there if data) == 1


def test_broken_off_in_pieces(image):
    """The first piece is on the disk before anything else is known."""
    old, new = random_bytes(5000), random_bytes(PIECE + 5000, 2)

    def setup(v):
        v.put("/KEEP.TXT", old)
        v.put("/NEW", new)

    for command, result, also in (
            ("cat new > keep.txt", new, r""),
            ("cat new >> keep.txt", old + new, MORE_CLUSTERS)):
        def verify(v, done, n):
            assert v.disk_file("/KEEP.TXT") in \
                ([result] if done else [old, result]), (command, n)

        def undone(v, done, n):
            done |= b"some space was not freed" in v.out
            assert v.disk_file("/KEEP.TXT") == (result if done else old), \
                (command, n)
            assert done or v.fsck()[0], (command, n)

        assert break_off(image, setup, command, verify, also,
                         stride=20) > 135
        assert break_off(image, setup, command, undone, once=True,
                         stride=20) > 135
        assert break_off(image, setup, command, undone, what="flush",
                         once=True) >= 5


def test_broken_off_adding(image):
    """With few writes, so each of them is tried."""
    # One without a full cluster, one with a part of another, and one that has
    # nothing but full ones.
    for size, flushes in (300, 3), (5000, 4), (6144, 3):
        old, new = random_bytes(size), random_bytes(3000, 2)

        def setup(v):
            v.put("/KEEP.TXT", old)
            v.put("/NEW", new)

        def verify(v, done, n):
            assert v.disk_file("/KEEP.TXT") in \
                ([old + new] if done else [old, old + new]), (size, n)

        def again(v, done, n):
            """The same once more, if it was left with more clusters."""
            verify(v, done, n)
            if "chain length" not in v.fsck()[1]:
                return
            there = v.disk_file("/KEEP.TXT")
            with open(v.dir + "/rules", "w"):
                pass                    # a disk without errors again
            v.start()
            assert v.cmd("cat new >> keep.txt") == "", (size, n)
            assert v.cmd("rm new") == "", (size, n)
            v.poweroff()
            assert v.disk_file("/KEEP.TXT") == there + new, (size, n)
            assert "KEEP" not in v.fsck()[1], (size, n)

        def undone(v, done, n):
            done |= b"some space was not freed" in v.out
            assert v.disk_file("/KEEP.TXT") == \
                (old + new if done else old), (size, n)
            assert done or v.fsck()[0], (size, n)

        command = "cat new >> keep.txt"
        assert break_off(image, setup, command, again, MORE_CLUSTERS) > 8
        assert break_off(image, setup, command, undone, once=True) > 8
        assert break_off(image, setup, command, undone, what="flush",
                         once=True) == flushes + 1


def fail_to_read(v, name83, at):
    """Make the disk refuse to read the cluster with this byte of a file."""
    fat, _, data, size = layout(v)
    with open(v.img, "rb") as f:
        f.seek(FAT_OFFSET + dirent_offset(v, name83) + 26)
        cluster, = struct.unpack("<H", f.read(2))
        for _ in range(at // size):
            f.seek(FAT_OFFSET + fat + 2 * cluster)
            cluster, = struct.unpack("<H", f.read(2))
    with open(v.dir + "/rules", "w") as f:
        f.write('[inject-error]\nevent = "read_aio"\nerrno = "5"\nsector = '
                f'"{2048 + (data + (cluster - 2) * size) // 512}"\n')


def clusters(v):
    """The first FAT as it is on the disk, also while the machine runs."""
    fat, root, _, _ = layout(v)
    with open(v.img, "rb") as f:
        f.seek(FAT_OFFSET + fat)
        return list(struct.unpack(f"<{(root - fat) // 4}H",
                                  f.read((root - fat) // 2)))


def lose(v, count):
    """Mark so many clusters as used that no file has. Returns the first."""
    fat, root, _, _ = layout(v)
    table = clusters(v)
    free = [c for c in range(2, len(table)) if table[c] == 0][:count]
    for a, b in zip(free, free[1:] + [0xFFFF]):
        table[a] = b
    v.poke(fat, struct.pack(f"<{len(table)}H", *table) * 2)
    return free[0]


FOUND = re.compile(rb"(\d+) KiB of the disk belonged to no file and are free "
                   rb"again\r\n")


def test_a_power_cut_takes_no_room(image):
    """Not even in the middle of a large copy: the next start gives it back.
    What was there before is all right."""
    big = random_bytes(3 << 20)
    with VM(image, setup=lambda v: v.put("/big", big)) as v:
        before = clusters(v)
        for line in "cp big copy", "cat big >> hello.txt":
            # Slow enough to be still at it when it is noticed.
            v.monitor("block_set_io_throttle ide0-hd0 1000000 0 0 0 0 0")
            v.send(line + "\r")
            v.wait_for(lambda: before.count(0) - clusters(v).count(0) > 400)
            v.proc.kill()
            v.proc.wait()
            lost = before.count(0) - clusters(v).count(0)
            v.start()
            assert int(FOUND.search(v.out)[1]) == lost * 2, line
            assert clusters(v) == before, line
        check(v)
        assert v.disk_file("/big") == big
        assert v.disk_file("/hello.txt").startswith(b"Hello from")
        assert v.disk_file("/copy") is None
        v.start()                       # now there is nothing to be found
        assert not FOUND.search(v.out)


def test_room_is_only_given_back_if_all_is_clear(image):
    """If a directory can't be read or a file is damaged, what seems to be
    lost may be what somebody wants to rescue."""
    def deep(v):
        """Directories in each other, one of them longer than a cluster. As
        after a move that was cut short, the ".." of another leads to a place
        that nobody has any more."""
        lost = lose(v, 50)
        v.mtools("mmd", "::/a", "::/a/b", "::/a/b/c", "::/other")
        for i in range(90):
            v.put(f"/a/b/file number {i}", b"%d" % i * 900)
        v.put("/a/b/c/last", random_bytes(9000))
        lose(v, 70)
        _, _, data, size = layout(v)
        c = int(re.search(rb"<(\d+)", v.mtools("mshowfat", "::/a/b/c"))[1])
        v.poke(data + (c - 2) * size + 32 + 26, struct.pack("<H", lost))

    def unreadable(v):
        deep(v)
        fail_to_read(v, b"A          ", 0)

    def damaged(v):
        """In the middle of a file its chain leads to nowhere."""
        deep(v)
        v.put("/WRONG", bytes(9000))
        with open(v.img, "rb") as f:
            f.seek(FAT_OFFSET + dirent_offset(v, b"WRONG      ") + 26)
            start, = struct.unpack("<H", f.read(2))
        fat, root, _, _ = layout(v)
        for at in fat, (fat + root) // 2:
            v.poke(at + 2 * (start + 1), b"\xf0\xff")

    for setup, found in (deep, True), (unreadable, False), (damaged, False):
        with VM(image, setup=setup, drive=FAULTY if setup == unreadable else
                "-drive format=raw,file={}") as v:
            assert bool(FOUND.search(v.out)) == found, setup.__name__
            if found:
                assert int(FOUND.search(v.out)[1]) == 2 * 120
            v.poweroff()
            # What is lost has a name now if something is damaged, and if
            # something can't be read all is as it was.
            assert ("Reclaimed" in v.fsck()[1]) == (setup == unreadable)
            names = [v.disk_file(f"/Found/{i}") for i in range(1, 5)]
            sizes = [(len(data) + 2047) // 2048 for data in names
                     if data is not None]
            assert sizes == ([50, 70, 3] if setup == damaged else []), sizes
            for i in range(90):
                assert v.disk_file(f"/a/b/file number {i}") == b"%d" % i * 900
            assert v.disk_file("/a/b/c/last") == random_bytes(9000)


def test_an_error_while_a_file_is_read(image):
    """In the first piece or in the second. Nobody takes that for the end,
    and what isn't complete is never saved."""
    lines = [b"line %d" % i for i in range(9000)]
    # Not too many that calc complains about: printing that takes long.
    lines[100:6600] = [b" " * len(line) for line in lines[100:6600]]
    data = b"%s\n" * 9000 % tuple(lines)
    assert len(data) > PIECE + 9000

    failed, code = "read error\n", "exit code 1\n"
    kept = failed + "/keep not saved: it would not be complete\n"
    for at in 0, 5000, PIECE + 5000:
        def setup(v):
            v.put("/DATA", data)
            v.put("/KEEP", b"precious\n")
            v.put("/COUNT.BAS", b"DO: INPUT a$: n = n + 1: PRINT n: LOOP")
            fail_to_read(v, b"DATA       ", at)

        with VM(image, setup=setup, drive=FAULTY) as v:
            before = v.cmd("heap")
            for line, said in (
                    ("cp data keep", failed + "cp: cannot read " +
                     "all of " * (at > PIECE) + "data\n" + code),
                    ("cat data > keep", kept),
                    ("cat data >> keep", kept),
                    ("wc data", failed + code),
                    ("sort data", failed + code),
                    ("grep -c line data", failed + code),
                    ("grep xyz data", failed + code),
                    ("wc data > keep", kept + code),
                    ("sort data > keep", kept + code),
                    ("grep line data > keep", kept + code),
                    ("head -n 9000 data >> keep", kept + code),
                    ("more data > keep", kept + code),
                    # An error comes to the end of a pipe, too.
                    ("cat data | wc", failed + code),
                    ("cat data | sort > keep", kept + code),
                    ("grep line data | sort | head -n 9000 > keep",
                     kept + code),
                    ("basic data > keep", kept + code),
                    ("cat data | basic count.bas > keep", failed +
                     "Line 1: there is no more to read for this INPUT.\n" +
                     kept.removeprefix(failed) + code),
                    ("edit data", failed + "edit: data: read error\n" *
                     (at > PIECE) + code)):
                assert v.cmd(line) == said, (line, at)
                assert v.cmd("cat keep") == "precious\n", (line, at)
            if at > PIECE:
                assert v.cmd("more < data > keep") == kept + code
                # What is left of a line isn't taken for one.
                said = v.cmd("calc < data", 60)
                *_, last, _, _ = said.removesuffix(
                    "read error\nexit code 1\n").split("\n")
                assert last.encode() + b"\n" in data, said[-200:]
                assert v.cmd("head -n 2 data") == "line 0\nline 1\n"
                assert v.cmd("cat data | head -n 1") == "line 0\n"
            assert v.cmd("heap") == before
            check(v)


def test_a_mistake_changes_nothing(image):
    """It costs nobody the file that he wanted to fill, be it in a name or in
    what a program is told to do."""
    with VM(image, setup=lambda v: v.put("/data", b"a b\n")) as v:
        for line in ("cat", "wc a b", "sort -x data", "grep", "head -n x",
                     "cp data", "calc 1 +", "basic", "basic data", "fetch",
                     "sort -x data | wc", "test/crash.elf null"):
            v.cmd("echo precious > keep")
            said = v.cmd(line + " > keep")
            assert said and v.cmd("cat keep") == "precious\n", (line, said)
        # What was printed before a crash is worth having, but nobody who
        # reads from a pipe takes that for all of it.
        assert "killed" in v.cmd("test/crash.elf words > keep")
        assert v.cmd("cat keep") == "some words\n"
        v.cmd("echo precious > keep")
        assert "/keep not saved: " in v.cmd("test/crash.elf words | sort "
                                            "> keep")
        assert v.cmd("cat keep") == "precious\n"

        for line in ("cat nothing", "ls nothing", "sort nothing",
                     "grep x nothing", "cat nothing | sort"):
            v.cmd("echo precious > keep")
            assert "/keep not saved: " in v.cmd(line + " > keep"), line
            assert v.cmd("cat keep") == "precious\n", line
            assert "/new not saved: " in v.cmd(line + " >> new"), line
        assert "new" not in v.cmd("ls")
        check(v)


def test_the_end_of_the_old_file_cannot_be_read(image):
    """What is added needs it. The disk isn't full then."""
    old = random_bytes(10_000)

    def setup(v):
        v.put("/KEEP", old)
        v.put("/BIG", bytes(PIECE + 1))
        fail_to_read(v, b"KEEP       ", 9000)

    with VM(image, setup=setup, drive=FAULTY) as v:
        for line in "echo x >> keep", "cat big >> keep":
            assert v.cmd(line) == "read error: /keep not saved\n", line
        check(v)
        assert v.disk_file("/KEEP") == old


def test_a_disk_that_gets_full_at_any_piece(image):
    data = random_bytes(3 * PIECE + 100)

    def setup(v):
        v.put("/data", data)
        v.put("/keep", b"precious")

    for room in range(0, len(data) + 4096, PIECE // 2):
        with VM(image, setup=lambda v: (setup(v), fill(v, room))) as v:
            for line in ("cp data new", "cat data > keep", "cat data >> keep",
                         "test/pieces.elf write new 200000 /hello.txt"):
                fits = room > len(data) + 2048
                assert ("disk full" in v.cmd(line)) != fits, (line, room)
                v.cmd("rm new")
                if fits:
                    v.cmd("write keep precious")
            if not fits:
                assert v.cmd("cat keep") == "precious"
            check(v)


def test_reading_what_others_change(image):
    """A reader gets what was there when it opened the file. Its clusters
    belong to nobody else before it is done."""
    old = {name: random_bytes(200_000 + i, i) for i, name in
           enumerate(("removed", "replaced", "added", "moved", "over",
                      "twice", "killed"))}
    new = random_bytes(150_000, 9)

    def setup(v):
        for name, data in old.items():
            v.put("/" + name, data)
        v.put("/new", new)
        fill(v, 1_500_000)

    with VM(image, setup=setup) as v:
        before = v.cmd("heap")
        numbers = {}
        for name in *old, "twice":
            v.mark = len(v.out)
            v.send(f"test/pieces.elf read {name} /go &\r")
            numbers[name] = re.search(r"\[(\d+)\]", v.expect(
                f"{name} is open\r\n"))[1]
            v.cmd("")
        for line in ("rm removed", "cat new > replaced", "cat new >> added",
                     "mv moved elsewhere", "mv new over", "rm twice",
                     "kill " + numbers["killed"], "rm killed"):
            v.cmd(line)
        # These would take their clusters if they could.
        for i in range(99):
            if "disk full" in v.cmd(f"cp over fill{i}"):
                break
        v.cmd("rm fill0")
        start = len(v.out)
        v.cmd("echo > go")
        wanted = [f"{name} is read: {checksum(data)}" for name, data in
                  [*old.items(), ("twice", old["twice"])] if name != "killed"]
        v.wait_for(lambda: len(have_read(v, start)) == len(wanted))
        text = v.out[start:].decode().replace("\r", "")
        assert all(text.count(line) == wanted.count(line)
                   for line in wanted), text
        v.prompt_until(lambda: "pieces" not in v.cmd("ps"))
        assert v.cmd("heap") == before
        check(v)
        assert v.disk_file("/replaced") == new
        assert v.disk_file("/added") == old["added"] + new
        assert v.disk_file("/elsewhere") == old["moved"]
        assert v.disk_file("/over") == new


def test_two_names_for_what_is_read(image):
    """As a move leaves them that the disk didn't allow to be finished or
    undone. The same move again only takes one of the names away, and adding to
    a file doesn't change the other."""
    data, more = random_bytes(200_000), random_bytes(70_000, 2)

    def setup(v):
        v.put("/ONE", data)
        v.put("/MORE", more)
        v.mtools("mmd", "::/D")
        with open(v.dir + "/rules", "w") as f:
            f.write(rules_from("write_aio", 4, 'once = "on"\nerrno = "5"\n') +
                    "".join(f'[inject-error]\nevent = "write_aio"\n'
                            f'state = "{n}"\nonce = "on"\nerrno = "5"\n'
                            for n in (3, 4)))

    for first in "", "cat more >> one", "cat more >> d/two":
        with VM(image, setup=setup, drive=FAULTY) as v:
            assert "half moved" in v.cmd("mv one d/two")
            for name in "one", "d/two":
                v.send(f"test/pieces.elf read {name} /go &\r")
                v.expect(f"{name} is open\r\n")
            if first:
                assert v.cmd(first) == ""
                other = "d/two" if first[-3:] == "one" else "one"
                assert v.cmd(f"wc {other}").endswith(", 200000 bytes\n")
            assert v.cmd("mv one d/two") == ""
            start = len(v.out)
            v.cmd("echo > go")
            v.wait_for(lambda: len(have_read(v, start)) == 2)
            said = v.out[start:].decode().replace("\r", "")
            for name in "one", "d/two":
                assert f"{name} is read: {checksum(data)}" in said, said
            v.prompt_until(lambda: "pieces" not in v.cmd("ps"))
            v.poweroff()
            # What was added to "two" is no part of it any more, but still
            # belongs to it: both names led to the same clusters.
            only_harmless(v, MORE_CLUSTERS if first[-3:] == "two" else "",
                          first)
            assert v.disk_file("/one") is None
            assert v.disk_file("/d/two") == \
                data + more * (first[-3:] == "one"), first


def test_writing_that_is_given_up(image):
    """By discard, or because the program is stopped: nothing is left of it.
    Until then it may take the room of others, but not after that."""
    def setup(v):
        v.put("/keep", b"precious")
        v.put("/others", bytes(280_000))
        fill(v, 300_000)

    with VM(image, setup=setup) as v:
        for n, (what, size) in enumerate((what, size) for what in
                                         ("drop", "write") for size in
                                         (100, PIECE, PIECE + 1, 250_000)):
            v.mark = len(v.out)
            v.send(f"test/pieces.elf {what} keep {size} /go{n} &\r")
            text = v.expect(f"keep has {size} bytes\r\n")
            v.cmd("")
            if size == 250_000:
                assert "disk full" in v.cmd("cp others x")
            start = len(v.out)
            if what == "drop":
                v.cmd(f"echo > go{n}")
                v.wait_for(lambda: b"keep is closed: 0\r\n" in v.out[start:])
                assert b"saved" not in v.out[start:]
            else:
                v.cmd("kill " + re.search(r"\[(\d+)\]", text)[1])
                v.wait_for(lambda: b"/keep not saved: program stopped\r\n" in
                           v.out[start:])
            v.prompt_until(lambda: "pieces" not in v.cmd("ps"))
            assert v.cmd("cat keep") == "precious", (what, size)
            assert v.cmd("cp others x") == "280000 bytes copied\n"
            v.cmd("rm x")
        check(v)


def test_much_at_once(image):
    """One call that reads or writes 3 MB doesn't keep the others from their
    turns, and kill needn't wait for its end."""
    size = 3_000_000

    def moved(v):
        said = re.search(r"ide0-hd0: rd_bytes=(\d+) wr_bytes=(\d+)",
                         v.monitor("info blockstats"))
        return int(said[1]) + int(said[2])

    with VM(image, setup=lambda v: v.put("/big", bytes(size))) as v:
        for what in "gulp big", "pour new":
            v.monitor("block_set_io_throttle ide0-hd0 0 0 0 0 0 0")
            assert v.cmd(f"test/pieces.elf {what} {size}", 60).endswith(
                f"\n{size} bytes at once\n")
            v.monitor("block_set_io_throttle ide0-hd0 150000 0 0 0 0 0")
            start, before = len(v.out), moved(v)
            v.send(f"test/pieces.elf {what} {size} &\r")
            v.wait_for(lambda: b" is open\r\n" in v.out[start:], 60)
            number = re.search(rb"\n\[(\d+)\]", v.out[start:])[1].decode()
            v.cmd("kill " + number, 60)
            v.wait_for(lambda: b" killed\r\n" in v.out[start:])
            assert moved(v) - before < size / 2, what
        v.monitor("block_set_io_throttle ide0-hd0 0 0 0 0 0 0")
        check(v)


def test_shutdown_in_the_middle(image):
    """Programs are stopped then, and give back what no file has."""
    data = random_bytes(200_000)
    with VM(image, setup=lambda v: v.put("/data", data)) as v:
        for line in ("read data /never", "write new 200000 /never"):
            v.cmd(f"test/pieces.elf {line} &")
        v.wait_for(lambda: b"data is open" in v.out and
                   b"new has 200000 bytes" in v.out)
        v.cmd("rm data")
        check(v)
        assert v.disk_file("/new") is None


def records(data):
    """Is this a file of test/mess.elf, complete?"""
    at = 0
    while at < len(data):
        if data[at:at + 4] != b"MESS" or len(data) < at + 12:
            return False
        size, seed = struct.unpack_from("<II", data, at + 4)
        at += 12
        made = bytearray()
        for _ in range(size):
            seed = (seed * 69069 + 1) & 0xFFFFFFFF
            made.append(seed >> 24)
        if data[at:at + size] != made:
            return False
        at += size
    return True


def mess(v, seed, times):
    """Four programs that do everything at once with the same few files."""
    for i in range(4):
        v.send(f"test/mess.elf {seed * 4 + i} {times} &\r")


def mess_ends(v, errors=False):
    v.wait_for(lambda: v.out.count(b" bad\r\n") == 4, 100)
    assert v.out.count(b"mess ends, 0 bad") == 4
    # If somebody else got the clusters of a file, that can look like this.
    assert errors or b"read error" not in v.out
    v.prompt_until(lambda: "mess" not in v.cmd("ps"))


def look_at_mess(v, also=r""):
    only_harmless(v, also, "mess")
    left = v.mtools("mdir", "-b", "::/mess").decode().split()
    for path in left:
        assert records(v.disk_file(path[3:])), path
    return left


def test_everything_at_once(image):
    for args in ["-m", "4M"], []:
        with VM(image, args, setup=lambda v: v.mtools("mmd", "::/mess")) as v:
            before = v.cmd("heap")
            mess(v, 1, 60)
            mess_ends(v)
            assert v.cmd("heap") == before
            v.poweroff()
            assert look_at_mess(v)
            assert v.fsck()[0]


def test_everything_at_once_on_a_bad_disk(image):
    """Now and then a write fails, or a flush."""
    rng = random.Random(4)
    for event, last, errors in (("write_aio", 400, 30),
                                ("flush_to_disk", 200, 30)):
        def setup(v):
            v.mtools("mmd", "::/mess")
            with open(v.dir + "/rules", "w") as f:
                f.write(rules_from(event, last, 'once = "on"\nerrno = "5"\n'))
                for n in rng.sample(range(5, last), errors):
                    f.write(f'[inject-error]\nevent = "{event}"\n'
                            f'state = "{n}"\nonce = "on"\nerrno = "5"\n' +
                            'iotype = "flush"\n' * (event[0] == "f"))

        with VM(image, setup=setup, drive=FAULTY) as v:
            mess(v, 11, 60)
            mess_ends(v, errors=True)
            assert v.out.count(b"error") > 5
            v.poweroff()
            assert look_at_mess(v, TWO_NAMES + "|" + MORE_CLUSTERS)


def test_everything_at_once_in_any_order(image):
    """What a drive was told since the last flush, it may have done or not when
    the power fails. Each of the programs' files is whole nevertheless."""
    def setup(v):
        v.mtools("mmd", "::/mess")
        shutil.copyfile(v.img, v.dir + "/before")
        with open(v.dir + "/log", "w") as f:
            f.truncate(1 << 24)

    rng = random.Random(6)
    with VM(image, setup=setup, drive=LOGGED) as v:
        mess(v, 21, 25)
        mess_ends(v)
        v.poweroff()
        steps = writes_between_flushes(v.dir + "/log")
        with open(v.dir + "/before", "rb") as f:
            disk = bytearray(f.read())
        cuts = rng.sample(range(len(steps)), 40)
        for n, step in enumerate(steps):
            if n in cuts:
                state, done = disk[:], rng.random()
                for offset, sector in step:
                    if rng.random() < done:
                        state[offset:offset + len(sector)] = sector
                with open(v.img, "wb") as f:
                    f.write(state)
                look_at_mess(v, TWO_NAMES + "|" + MORE_CLUSTERS)
            for offset, sector in step:
                disk[offset:offset + len(sector)] = sector


def test_everything_at_once_and_a_power_cut(image):
    """Again and again on the same disk. The next start puts right what fsck
    would repair, but for what may be behind the end of a file."""
    rng = random.Random(3)
    with VM(image, setup=lambda v: v.mtools("mmd", "::/mess")) as v:
        for seed in range(2, 10):
            mess(v, seed, 9999)
            v.wait_for(lambda: v.out.count(b"mess is busy") == 4, 60)
            time.sleep(rng.random() * 3)
            v.proc.kill()
            v.proc.wait()
            assert b"is wrong" not in v.out and b"read error" not in v.out
            look_at_mess(v, TWO_NAMES + "|" + MORE_CLUSTERS)
            v.start()
            assert b"damaged" not in v.out and b"lost its name" not in v.out
            v.poweroff()
            look_at_mess(v, MORE_CLUSTERS)
            # (fsck doesn't know who has what is behind the end of a file.)
            report = v.fsck()[1]
            assert "chain length" in report or "Reclaimed" not in report
            assert "differ" not in report, report
            v.start()
