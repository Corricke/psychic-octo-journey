"""The filesystem must never lose or damage data, whatever goes wrong."""

import re
import struct
import time

from octo import VM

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


def check(v):
    v.poweroff()
    clean, report = v.fsck()
    assert clean, report


def fill(v, leave):
    """Fill the disk until only about `leave` bytes are free."""
    out = v.mtools("mdir", "::").decode()
    free = int(out.splitlines()[-2].replace("bytes free", "").replace(" ", ""))
    v.put("/FILLER.BIN", bytes(free - leave))


def test_failed_overwrite_keeps_the_old_file(image):
    def setup(v):
        v.put("/KEEP.TXT", b"precious\n")
        fill(v, 20000)

    with VM(image, setup=setup) as v:
        assert "disk full" in v.cmd("cat lorem.txt > keep.txt")
        assert v.cmd("cat keep.txt") == "precious\n"
        assert "disk full" in v.cmd("run bin/cp.elf lorem.txt new.txt")
        assert "NEW.TXT" not in v.cmd("ls")
        assert v.cmd("write keep.txt fits") == "ok\n"
        check(v)
        assert v.disk_file("/KEEP.TXT") == b"fits\n"


def test_too_big_a_write_keeps_the_old_file(image):
    big = bytes(range(256)) * 4096          # exactly 1 MiB, the limit

    def setup(v):
        v.put("/BIG.BIN", big)
        v.put("/BIGGER.BIN", big + b"!")
        v.put("/KEEP.TXT", b"precious\n")

    with VM(image, setup=setup) as v:
        assert "1048576 bytes copied" in v.cmd("run bin/cp.elf big.bin b2.bin")
        v.cmd("run bin/cp.elf bigger.bin keep.txt")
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


def test_names_and_paths(image):
    with VM(image) as v:
        for bad in (".hidden", "a+b", "waytoolong.txt", "a.b.c", "a.long",
                    "//", "x/y"):
            assert "bad path" in v.cmd(f"write {bad} text"), bad
        for blank in ("' '", "' .txt'"):
            assert "bad path" in v.cmd(f"echo text > {blank}"), blank
            assert "bad path" in v.cmd(f"mkdir {blank}"), blank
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
        assert "bad path" in v.cmd("echo x > 'o d.txt'")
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
        check(v)


def test_very_deep_directories(image):
    with VM(image) as v:
        for _ in range(14):                 # 14 * 9 = 126 characters
            v.cmd("mkdir deepdir8")
            assert v.cmd("cd deepdir8") == ""
        assert v.cmd("write leaf.txt far down") == "ok\n"
        assert v.cmd("wc leaf.txt") == "1 lines, 2 words, 9 bytes\n"
        v.cmd("mkdir deepdir8")
        assert "path too long" in v.cmd("cd deepdir8")
        assert v.cmd("cat leaf.txt") == "far down\n"
        # A path as long as fits on the command line.
        assert v.cmd("cat " + "./" * 57 + "leaf.txt") == "far down\n"
        check(v)


def test_files_from_other_systems(image):
    """Long names, read-only files and volume labels."""
    def setup(v):
        v.put("/A long file name.text", b"long\n")
        v.put("/LOCKED.TXT", b"locked\n")
        v.mtools("mattrib", "+r", "::/LOCKED.TXT")

    with VM(image, setup=setup) as v:
        assert "ALONGF~1.TEX" in v.cmd("ls")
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

    with VM(image, setup=setup) as v:
        before = v.cmd("heap")
        assert "read error" in v.cmd("cat badstart.txt")
        assert "out of memory" in v.cmd("cat badsize.txt")
        v.cmd("cat loop.txt", 20)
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
        time.sleep(0.7)                     # it has said something by now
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
            with open(v.dir + "/rules", "w") as f:
                f.write(f'[inject-error]\nevent = "read_aio"\nonce = "on"\n'
                        f'sector = "{2048 + find(v) // 512}"\nerrno = "5"\n')
        return VM(image, setup=setup, drive=FAULTY)

    def bin_directory(v):
        _, _, data, cluster_size = layout(v)
        with open(v.img, "rb") as f:
            f.seek(2048 * 512 + dirent_offset(v, b"BIN        ") + 26)
            cluster, = struct.unpack("<H", f.read(2))
        return data + (cluster - 2) * cluster_size

    root = lambda v: layout(v)[1]
    for find, line, name in (
            (root, "cat docs/note.txt", "/docs/note.txt"),
            (root, "write docs/note.txt new", "docs/note.txt"),
            (root, "mkdir docs/sub", "docs/sub"),
            (root, "echo new >> docs/note.txt", "/docs/note.txt"),
            (bin_directory, "wc hello.txt", "wc"),
            (bin_directory, "run bin/wc.elf hello.txt", "bin/wc.elf")):
        with faulty(find) as v:
            assert v.cmd(line).startswith(f"read error: {name}\n"), line
            assert "error" not in v.cmd(line), line
            check(v)


def test_failing_to_free_space_is_reported(image):
    def setup(v):
        v.put("/BIG.BIN", bytes(300_000))
        with open(v.dir + "/rules", "w") as f:
            f.write('[set-state]\nevent = "write_aio"\n'
                    'state = "1"\nnew_state = "2"\n'
                    '[inject-error]\nevent = "write_aio"\nonce = "on"\n'
                    'state = "2"\nerrno = "5"\n')

    with VM(image, setup=setup, drive=FAULTY) as v:
        assert v.cmd("rm big.bin") == \
            "disk error: some space was not freed\n"
        assert "no such file" in v.cmd("cat big.bin")
        assert v.cmd("write new.txt fine") == "ok\n"
        v.poweroff()
        assert v.disk_file("/NEW.TXT") == b"fine\n"

def break_off(image, setup, command, verify):
    """Run a command again and again, with the disk refusing the 1st write
    and all later ones, then the 2nd, and so on until it goes through.
    Whatever is on the disk then must pass verify(vm, succeeded, n), and
    fsck may find nothing worse than what fat.c promises."""
    harmless = re.compile(
        r"fsck\.fat .*|Reclaimed \d+ unused clusters? .*|"
        r"FATs differ but appear to be intact\.|  Using first FAT\.|"
        r"Orphaned long file name part .*|Leaving filesystem unchanged\.|"
        r".* files, .* clusters|\s*")
    for n in range(1, 60):
        def write_rules(v):
            setup(v)
            with open(v.dir + "/rules", "w") as f:
                for i in range(1, n):
                    f.write(f'[set-state]\nevent = "write_aio"\n'
                            f'state = "{i}"\nnew_state = "{i + 1}"\n')
                f.write(f'[inject-error]\nevent = "write_aio"\n'
                        f'iotype = "write"\nstate = "{n}"\nerrno = "5"\n')

        with VM(image, setup=write_rules, drive=FAULTY) as v:
            succeeded = v.cmd(command) == ""
            v.poweroff()
            clean, report = v.fsck()
            for line in report.splitlines():
                assert harmless.fullmatch(line), (n, report)
            verify(v, succeeded, n)
        if succeeded and clean:
            assert n > 4, "nothing was tested"
            return
    raise AssertionError("never finished")


def test_broken_off_overwrite(image):
    old, new = b"old" * 1000, b"new" * 1000

    def verify(v, done, n):
        assert v.disk_file("/KEEP.TXT") == (new if done else old) or \
            v.disk_file("/KEEP.TXT") == new, n

    break_off(image, lambda v: (v.put("/KEEP.TXT", old), v.put("/NEW", new)),
              "cat new > keep.txt", verify)


def test_broken_off_rm(image):
    def verify(v, done, n):
        assert v.disk_file("/ALONGF~1.TXT") in \
            ([None] if done else [None, b"x" * 5000]), n

    break_off(image, lambda v: v.put("/A long file name.txt", b"x" * 5000),
              "rm alongf~1.txt", verify)


def test_broken_off_mkdir(image):
    """In a directory that is full, so that it has to grow as well."""
    def setup(v):
        v.mtools("mmd", "::/D")
        names = [f"F{i}" for i in range(62)]
        for name in names:
            with open(f"{v.dir}/{name}", "w") as f:
                f.write(name)
        v.mtools("mcopy", *(f"{v.dir}/{name}" for name in names), "::/D")

    def verify(v, done, n):
        assert v.disk_file("/D/F61") == b"F61", n
        listing = v.mtools("mdir", "-b", "::/D").decode()
        assert not done or "/D/SUB/" in listing, n

    break_off(image, setup, "mkdir d/sub", verify)
