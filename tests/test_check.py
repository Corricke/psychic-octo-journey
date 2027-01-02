"""Before anything else the kernel looks at all that is on the disk. What a
power cut has left is put right, and what else is damaged is told. Nothing that
could be read before may be gone or different after that."""

import re
import shutil
import struct

from desktop import open_menu, place as place_of, see, start
from octo import FAT_OFFSET, LITTLE, PROMPT, VM
from test_storage import (FAULTY, FOUND, LOGGED, clusters, dirent_offset,
                          fail_to_read, layout, lose, random_bytes,
                          rules_from, writes_between_flushes)

HOPELESS = ("Something is wrong with the disk: "
            "copy what you need to another one.")


def said(v):
    """What the start has printed about the disk, line by line."""
    text = v.tail(4000)
    return text[text.index("list of commands.") + 17:
                text.rindex("octo:")].split("\n")[2:-1]


def read(v, at, n):
    with open(v.img, "rb") as f:
        f.seek(FAT_OFFSET + at)
        return f.read(n)


def chain(v, path):
    """The clusters of a file or directory, from mtools."""
    text = v.mtools("mshowfat", "::" + path).decode()
    return [c for a, b in re.findall(r"<(\d+)(?:-(\d+))?>", text)
            for c in range(int(a), int(b or a) + 1)]


def cluster_at(v, c):
    _, _, data, size = layout(v)
    return data + (c - 2) * size


def entry_at(v, path, name83):
    """Where the entry is, in a directory of one cluster."""
    if path == "/":
        return dirent_offset(v, name83)
    at = cluster_at(v, chain(v, path)[0])
    return at + read(v, at, layout(v)[3]).index(name83)


def link(v, c, to, fats=(0, 1)):
    """What the FATs say behind this cluster."""
    fat, root, _, _ = layout(v)
    for i in fats:
        v.poke(fat + i * (root - fat) // 2 + 2 * c, struct.pack("<H", to))


SHARES = " is damaged: a part of it is in another file, too"
BEGINS = " is damaged, and only its beginning is left"
EMPTY = " is damaged, and nothing of it is left"
NAMED = "what has lost its name is in the folder /Found now"


def same_start(v, path, name83, other, other83):
    """Make the second one another name of the first, as a move does it."""
    old = struct.unpack("<H", read(v, entry_at(v, other, other83) + 26, 2))[0]
    if old:                     # a folder that was only there for its name
        link(v, old, 0)
    v.poke(entry_at(v, other, other83) + 11,
           read(v, entry_at(v, path, name83) + 11, 21))


def whole(v, where=""):
    """Power off, and all has to be in order."""
    v.poweroff()
    clean, report = v.fsck()
    assert clean, (where, report)


def again(v):
    """The next start has nothing to say."""
    v.start()
    assert said(v) == []


def test_a_healthy_disk_is_left_alone(image):
    """A start writes nothing on it, whatever is there."""
    def setup(v):
        v.mtools("mmd", "::/a", "::/a/b", "::/a/b/c", "::/Trash")
        for i in range(70):
            v.put(f"/a/b/a name that is long {i}", random_bytes(i * 90, i))
        v.put("/EMPTY", b"")
        v.mtools("mattrib", "+r", "+h", "::/EMPTY")
        shutil.copyfile(v.img, v.dir + "/before")

    for args in [], LITTLE:
        with VM(image, args, setup=setup) as v:
            assert said(v) == []
            v.poweroff()
            with open(v.dir + "/before", "rb") as f, open(v.img, "rb") as g:
                f.seek(FAT_OFFSET)
                g.seek(FAT_OFFSET)
                assert f.read() == g.read()


def test_two_names_become_one(image):
    """Of a file, and of a folder with all that is in it. In the trash is the
    one that goes, and else that to which the ".." doesn't lead."""
    data = random_bytes(9000)

    def setup(v):
        v.mtools("mmd", "::/Trash", "::/A", "::/B", "::/A/SUB", "::/B/SUB",
                 "::/OLD", "::/Trash/OLD")
        v.put("/Trash/KEEP.TXT", b"")
        v.put("/KEEP.TXT", data)
        v.put("/A/SUB/DEEP.TXT", data[:5000])
        v.put("/OLD/DEEP.TXT", data[:3000])
        same_start(v, "/", b"KEEP    TXT", "/Trash", b"KEEP    TXT")
        # On its way from A to B: its ".." leads to B already.
        same_start(v, "/A", b"SUB        ", "/B", b"SUB        ")
        v.poke(cluster_at(v, chain(v, "/A/SUB")[0]) + 32 + 26,
               struct.pack("<H", chain(v, "/B")[0]))
        # And from the root to the trash.
        same_start(v, "/", b"OLD        ", "/Trash", b"OLD        ")
        v.poke(cluster_at(v, chain(v, "/OLD")[0]) + 32 + 26,
               struct.pack("<H", chain(v, "/Trash")[0]))

    with VM(image, setup=setup) as v:
        assert sorted(said(v)) == [
            f"{name} was {old} as well, and isn't any more"
            for name, old in (("/B/SUB", "/A/SUB"),
                              ("/KEEP.TXT", "/Trash/KEEP.TXT"),
                              ("/OLD", "/Trash/OLD"))], said(v)
        whole(v)
        assert v.disk_file("/KEEP.TXT") == data
        assert v.disk_file("/B/SUB/DEEP.TXT") == data[:5000]
        assert v.disk_file("/OLD/DEEP.TXT") == data[:3000]
        for path in ("/Trash/KEEP.TXT", "/A/SUB/DEEP.TXT",
                     "/Trash/OLD/DEEP.TXT"):
            assert v.disk_file(path) is None, path
        again(v)
        # The folders can be moved: their ".." is right.
        assert v.cmd("mv b/sub old") == ""
        assert v.cmd("rm keep.txt") == ""
        whole(v)


def test_a_name_that_leads_to_another_file(image):
    """Two names again, but on a disk where another file has one of them, too,
    and comes first. Without the other name nobody could find this one."""
    data = random_bytes(5000)

    def setup(v):
        v.mtools("mmd", "::/D")
        v.put("/D/REAL.TXT", data)
        v.put("/SAME.TXT", b"first")
        v.put("/SAM2.TXT", b"")
        same_start(v, "/D", b"REAL    TXT", "/", b"SAM2    TXT")
        v.poke(dirent_offset(v, b"SAM2    TXT"), b"SAME")

    with VM(image, setup=setup) as v:
        assert said(v) == [
            "/D/REAL.TXT was /SAME.TXT as well, and isn't any more"]
        whole(v)
        assert v.disk_file("/D/REAL.TXT") == data
        assert v.disk_file("/SAME.TXT") == b"first"


def test_a_folder_that_was_removed_under_its_other_name(image):
    """By OctoOS 0.9, after a move that was cut short. It was empty, and its
    cluster must not go to somebody else while this name leads there. Nor does
    its ".." lead to the right place."""
    def setup(v):
        v.mtools("mmd", "::/GONE")
        gone, = chain(v, "/GONE")
        link(v, gone, 0)
        v.poke(cluster_at(v, gone) + 32 + 26, b"\x50")

    with VM(image, setup=setup) as v:
        assert said(v) == ["the folder /GONE is damaged"]
        assert v.cmd("cp lorem.txt gone/lorem.txt").endswith("bytes copied\n")
        whole(v)
        assert v.disk_file("/GONE/LOREM.TXT").count(b"\n") == 700
        gone, = chain(v, "/GONE")
        assert read(v, cluster_at(v, gone) + 32 + 26, 2) == b"\0\0"
        again(v)


def test_a_folder_inside_itself(image):
    """Its second name is in a folder in it. If the one outside went, nobody
    could get there any more, whatever the "..", which is wrong as well, says.
    """
    def setup(v):
        v.mtools("mmd", "::/A", "::/A/B", "::/A/B/C", "::/A/B/A2")
        v.put("/A/LETTER", b"text")
        same_start(v, "/", b"A          ", "/A/B", b"A2         ")
        v.poke(cluster_at(v, chain(v, "/A")[0]) + 32 + 26,
               struct.pack("<H", chain(v, "/A/B")[0]))

    with VM(image, setup=setup) as v:
        said(v)
        assert v.cmd("cat a/letter") == "text"
        v.poweroff()
        v.start()
        assert v.cmd("cat a/letter") == "text"


def test_two_files_in_the_same_place(image):
    """They begin with the same cluster, but aren't the same: one was changed
    since. So none goes, and each gets its own."""
    data = random_bytes(5000)

    def setup(v):
        v.put("/ONE.TXT", data)
        v.put("/TWO.TXT", b"")
        same_start(v, "/", b"ONE     TXT", "/", b"TWO     TXT")
        v.poke(dirent_offset(v, b"TWO     TXT") + 28, struct.pack("<I", 4100))

    with VM(image, setup=setup) as v:
        assert said(v) == ["/ONE.TXT" + SHARES, "/TWO.TXT" + SHARES]
        assert v.cmd("rm one.txt") == ""
        assert v.cmd("cp lorem.txt new.txt").endswith("bytes copied\n")
        whole(v)
        assert v.disk_file("/TWO.TXT") == data[:4100]
        again(v)


def test_two_files_that_share_their_end(image):
    """What was read before is read after that, and one can be removed without
    harm to the other. What nothing leads to any more gets a name."""
    one, two = random_bytes(200_000), random_bytes(200_000, 2)
    place = []

    def setup(v):
        v.mtools("mmd", "::/D")
        v.put("/D/ONE.TXT", one)
        v.put("/D/TWO.TXT", two)
        a, b = chain(v, "/D/ONE.TXT"), chain(v, "/D/TWO.TXT")
        link(v, a[9], b[10])
        place.extend(b)

    with VM(image, setup=setup) as v:
        assert said(v) == ["/D/ONE.TXT" + SHARES, "/D/TWO.TXT" + SHARES, NAMED]
        whole(v)
        size = layout(v)[3]
        assert v.disk_file("/D/ONE.TXT") == one[:10 * size] + two[10 * size:]
        assert v.disk_file("/Found/1")[:200_000 - 10 * size] == one[10 * size:]
        assert chain(v, "/D/TWO.TXT") == place      # one copy is enough
        again(v)
        assert v.cmd("rm d/one.txt") == ""
        assert v.cmd("cp lorem.txt new.txt").endswith("bytes copied\n")
        whole(v)
        assert v.disk_file("/D/TWO.TXT") == two


def free_clusters(v):
    _, _, data, size = layout(v)
    return [c for c, to in enumerate(clusters(v))
            if to == 0 and data + (c - 1) * size <= 30720 * 512]


def test_two_that_are_too_short_and_share_their_end(image):
    """Nobody knows whose that was. Only one of them can have it."""
    def setup(v):
        for i, name in enumerate(("/ONE", "/TWO")):
            v.put(name, DATA[i])
            v.poke(dirent_offset(v, name[1:].encode().ljust(11)) + 28,
                   struct.pack("<I", 40_000))
        link(v, chain(v, "/ONE")[1], chain(v, "/TWO")[2])

    with VM(image, setup=setup) as v:
        assert said(v) == ["/ONE" + BEGINS, "/TWO" + BEGINS, NAMED]
        whole(v)
        size = layout(v)[3]
        assert v.disk_file("/ONE")[:3 * size] == \
            DATA[0][:2 * size] + DATA[1][2 * size:3 * size]
        assert v.disk_file("/TWO") == DATA[1][:2 * size]
        again(v)


def test_no_room_to_put_it_right(image):
    """Then all stays as it is, and is told at each start."""
    def setup(v):
        v.put("/ONE", b"1" * 400_000)
        v.put("/TWO", b"2" * 400_000)
        link(v, chain(v, "/ONE")[2], chain(v, "/TWO")[3])
        v.put("/FILLER", bytes(2048 * (len(free_clusters(v)) - left)))
        shutil.copyfile(v.img, v.dir + "/before")

    left = 0
    with VM(image, setup=setup) as v:
        assert said(v) == [HOPELESS, "/ONE" + SHARES, "/TWO" + SHARES]
        v.poweroff()
        unchanged(v)
    left = 9
    with VM(image, setup=setup) as v:
        # The folder for what "one" has lost takes one of the nine.
        assert said(v) == [HOPELESS, "/ONE" + SHARES, "/TWO" + SHARES, NAMED]
        v.poweroff()
        v.start()
        assert said(v) == [HOPELESS, "/ONE" + SHARES, "/TWO" + SHARES]
        v.poweroff()
        assert v.disk_file("/TWO") == b"2" * 400_000
        v.mtools("mdel", "::/FILLER")
        v.start()
        assert len(said(v)) == 2
        whole(v)
        assert v.disk_file("/TWO") == b"2" * 400_000


def test_only_the_beginning_is_left(image):
    data = random_bytes(20_000)
    names = "FREE", "NOTHING", "BAD", "LOOP", "LONG", "NOWHERE", "TAIL", "WHOLE"

    def setup(v):
        for name in names:
            v.put("/" + name, data)
        size = layout(v)[3]
        at = {name: chain(v, "/" + name) for name in names}
        link(v, at["FREE"][2], 0)
        link(v, at["BAD"][1], 0xFFF1)
        link(v, at["LOOP"][4], at["LOOP"][1])
        link(v, at["TAIL"][9], 0)       # the last one: perhaps all is there
        for name, offset, value in (("LONG", 28, 10 * size + 1),
                                    ("NOWHERE", 26, 20_000 << 16 | 0xFFF0),
                                    ("NOTHING", 26, 20_000 << 16)):
            v.poke(dirent_offset(v, name.encode().ljust(11)) + offset,
                   struct.pack("<I", value) + (b"\0\0" if offset == 26 else
                                               b""))

    with VM(image, setup=setup) as v:
        assert said(v) == [
            "/FREE" + BEGINS, "/NOTHING" + EMPTY, "/BAD" + BEGINS,
            "/LOOP" + BEGINS, "/LONG" + BEGINS, "/NOWHERE" + EMPTY,
            "/TAIL is damaged: its end may be from another file", NAMED]
        whole(v)
        size = layout(v)[3]
        for name, left in (("FREE", 3), ("BAD", 2), ("LOOP", 5), ("LONG", 10),
                           ("NOWHERE", 0), ("NOTHING", 0)):
            there = v.disk_file("/" + name)
            assert there[:20_000] == data[:left * size], name
            assert len(there) == left * size, name
        for name in "TAIL", "WHOLE":
            assert v.disk_file("/" + name) == data, name
        rest = {v.disk_file(f"/Found/{i}")[:2048] for i in range(1, 6)}
        assert rest == {data[left * size:][:2048] for left in (0, 2, 3, 5)}
        again(v)


def large_folder(v, path="/LARGE"):
    """It needs more than one cluster."""
    v.mtools("mmd", "::" + path)
    for i in range(70):
        v.put(f"{path}/F{i}", b"%d" % i)


def test_the_second_fat_counts_if_the_first_is_damaged(image):
    """A wrong one may lead new files over old ones."""
    def zeros(v):
        fat, _, _, _ = layout(v)
        v.poke(fat + 512, bytes(1024))

    def nonsense(v):
        fat, _, _, _ = layout(v)
        v.poke(fat + 512, random_bytes(512))

    def short(v):
        """A folder that ends too early looks as if all was well with it."""
        large_folder(v)
        large_folder(v, "/WHOLE")
        link(v, chain(v, "/LARGE")[0], 0xFFFF, [0])

    def second(v):
        """And what if it is the other one? Nobody needs to know."""
        fat, root, _, _ = layout(v)
        v.poke((fat + root) // 2 + 512, random_bytes(512))

    def differently(v):
        """Even if something else looks as if it was whole with the first."""
        for i, name in enumerate(("/ONE", "/TWO", "/OLD")):
            v.put(name, DATA[i])
        one, two, old = [chain(v, p) for p in ("/ONE", "/TWO", "/OLD")]
        v.mtools("mdel", "::/OLD")
        link(v, one[1], 0, [0])
        goes_on(v, two[1], old[2:])

    def wrong_end(v):
        """One bit: the last part of a letter is one of something old."""
        v.put("/ONE", DATA[0])
        one = chain(v, "/ONE")
        old = free_clusters(v)[0]
        v.poke(cluster_at(v, old), b"old text")
        link(v, one[-2], old, [0])

    def full(v):
        """A sector of ones, where no file has more than one cluster. Nothing
        looks damaged with them."""
        fat, _, _, _ = layout(v)
        n = free_clusters(v)[-1] // 256 - 1
        v.put("/NOTE", b"text")
        place = entry_at(v, "/", b"NOTE       ") + 26
        link(v, struct.unpack("<H", read(v, place, 2))[0], 0)
        v.poke(place, struct.pack("<H", 256 * n + 99))
        v.poke(cluster_at(v, 256 * n + 99), b"text")
        link(v, 256 * n + 99, 0xFFFF)
        v.poke(fat + 512 * n, b"\xff" * 512)

    def at_last(v):
        """And there is what a power cut has left, in both of them."""
        v.put("/ONE", DATA[0])
        v.put("/TWIN", b"")
        same_start(v, "/", b"ONE        ", "/", b"TWIN       ")
        link(v, chain(v, "/ONE")[1], 0x1234, [0])

    def loosely(v):
        """Or nearly whole. And there is what a power cut has left."""
        v.put("/ONE", DATA[0])
        v.put("/TWO", DATA[1][:3000])
        v.put("/OLD", b"text")
        one, two, old = [chain(v, p) for p in ("/ONE", "/TWO", "/OLD")]
        lose(v, 1)
        v.mtools("mdel", "::/OLD")
        link(v, one[1], 0, [0])
        link(v, two[0], old[0], [0])

    for damage in (zeros, nonsense, short, differently, loosely, wrong_end,
                   at_last, full, second):
        good = []

        def setup(v):
            damage(v)
            fat, root, _, _ = layout(v)
            good.append(read(v, (fat + root) // 2, (root - fat) // 2))

        with VM(image, setup=setup) as v:
            assert [line for line in said(v) if "KiB" not in line] == (
                [] if damage in (second, full) else
                ["the disk was damaged, and is right again"] +
                ["/ONE was /TWIN as well, and isn't any more"]
                * (damage == at_last)), damage.__name__
            if damage not in (second, loosely):
                fat, root, _, _ = layout(v)
                assert read(v, fat, (root - fat) // 2) == good[0]
            assert v.cmd("cp lorem.txt new.txt").endswith("bytes copied\n")
            whole(v, damage.__name__)
            if damage == short:
                assert v.disk_file("/LARGE/F69") == b"69"
            if damage == full:
                assert v.disk_file("/NOTE") == b"text"
            if damage in (differently, loosely, wrong_end, at_last):
                assert v.disk_file("/ONE") == DATA[0], damage.__name__
            if damage in (differently, loosely):
                assert v.disk_file("/TWO") == \
                    DATA[1][:3000 if damage == loosely else None]
            again(v)


def test_a_fat_that_cannot_be_read(image):
    """Then nobody knows which of the two is right."""
    def setup(v):
        link(v, chain(v, "/lorem.txt")[3], 0, [1])
        fat, root, _, _ = layout(v)
        at = [fat, (fat + root) // 2][which] // 512 + 3
        with open(v.dir + "/rules", "w") as f:
            f.write('[inject-error]\nevent = "read_aio"\nonce = "on"\n'
                    f'errno = "5"\nsector = "{2048 + at}"\n')
        shutil.copyfile(v.img, v.dir + "/before")

    for which in 0, 1:
        with VM(image, setup=setup, drive=FAULTY) as v:
            assert said(v) == [HOPELESS, "a part of it can't be read"]
            v.poweroff()
            unchanged(v)
            with open(v.dir + "/rules", "w"):
                pass                    # now it can be read
            v.start()
            assert said(v) == []
            whole(v)


def goes_on(v, c, free):
    """With the first FAT a file goes on where another one was."""
    for at, to in zip((c, *free), (*free, 0xFFFF)):
        link(v, at, to, [0])


def test_damage_in_both_fats(image):
    """Each has something that the other hasn't, or has differently. So nobody
    knows what is right, and nothing is changed."""
    def setup(v):
        large_folder(v)
        for i, name in enumerate(("/ONE", "/TWO", "/OLD")):
            v.put(name, random_bytes(9000, i))
        one, two, old = [chain(v, p) for p in ("/ONE", "/TWO", "/OLD")]
        v.mtools("mdel", "::/OLD")
        if what == "differently":
            lose(v, 1)          # else the second one could be right everywhere
        link(v, one[2], 0, [0])
        if what == "a file":
            link(v, two[2], 0, [1])
        elif what == "a folder":
            link(v, chain(v, "/LARGE")[0], 0xFFFF, [1])
        elif what == "a part":          # only one of them has all of this
            v.put("/TWIN", b"")
            same_start(v, "/", b"TWO        ", "/", b"TWIN       ")
            link(v, two[2], 0, [1])
        elif what == "with another":
            link(v, two[-1], chain(v, "/LARGE/F69")[0], [1])
        elif what == "a name":          # of something that is damaged itself
            v.mtools("mdel", *(f"::/LARGE/F{i}" for i in range(62, 70)))
            v.put("/LARGE/LAST", random_bytes(9000))
            link(v, chain(v, "/LARGE/LAST")[2], 0)
            link(v, one[2], one[3], [1])
            link(v, chain(v, "/LARGE")[0], 0xFFFF, [1])
        else:
            goes_on(v, two[1], old[2:])
        shutil.copyfile(v.img, v.dir + "/before")

    for what in ("a file", "with another", "a folder", "a part", "a name",
                 "differently"):
        with VM(image, setup=setup) as v:
            assert said(v) == [HOPELESS, "/ONE" + BEGINS,
                               *["/LARGE/LAST" + BEGINS] * (what == "a name"),
                               *["/TWO" + SHARES, "/TWIN" + SHARES]
                               * (what == "a part")], what
            v.poweroff()
            unchanged(v)


def unchanged(v):
    with open(v.dir + "/before", "rb") as f, open(v.img, "rb") as g:
        f.seek(FAT_OFFSET)
        g.seek(FAT_OFFSET)
        assert f.read() == g.read()


def test_names_behind_the_end_that_have_others(image):
    """A part of a folder is full of zeros. What is behind them counts again,
    but not what has another name by now, or whose place has."""
    def setup(v):
        v.mtools("mmd", "::/DOCS", "::/FIRST")
        for i in range(20):
            v.put(f"/DOCS/F{i}", b"%d" % i if i >= 14 else b"")
        v.mtools("mmd", "::/DOCS/SUB")
        v.poke(entry_at(v, "/", b"FIRST      ") + 26, struct.pack(
            "<H", chain(v, "/DOCS/SUB")[0]))
        # A file that wasn't written to its end has the place of this one.
        link(v, chain(v, "/DOCS/F19")[0], lose(v, 2))
        v.poke(cluster_at(v, chain(v, "/DOCS")[0]) + 64, bytes(512 - 64))

    with VM(image, setup=setup) as v:
        assert said(v) == [
            "the folder /DOCS was damaged, and is right again", NAMED]
        assert v.cmd("ls docs") == ".  <DIR>\n..  <DIR>\n" + "".join(
            f"F{i}  2 bytes\n" for i in range(14, 19))
        assert v.cmd("ls first") == ".  <DIR>\n..  <DIR>\n"
        # The folder that had the name "first", and that file, without the
        # zeros at its end.
        assert v.cmd("ls found") == (".  <DIR>\n..  <DIR>\n1  <DIR>\n"
                                     "2  4097 bytes\n")
        whole(v)
        again(v)


def test_what_goes_in_a_circle(image):
    """It has no beginning that could get a name. But it was somebody's."""
    def setup(v):
        for i, name in enumerate(("/ONE", "/OLD")):
            v.put(name, DATA[i])
        one, old = chain(v, "/ONE"), chain(v, "/OLD")
        v.mtools("mdel", "::/OLD")
        link(v, one[1], 0)
        link(v, old[0], old[1])
        link(v, old[1], old[0])

    with VM(image, setup=setup) as v:
        size = layout(v)[3]
        assert said(v) == ["/ONE" + BEGINS, NAMED]
        whole(v)
        assert v.disk_file("/Found/2") == DATA[1][:2 * size]
        again(v)


def test_a_folder_that_makes_no_sense(image):
    """It is told at each start, by its name, and nothing in it can be changed.
    What can't be seen in it any more has another name now: its room isn't given
    back. But if only a part of it is nonsense, the rest stays."""
    data = random_bytes(3000)

    def text(v, at):
        """And two of its letters are the number of the cluster of a letter."""
        letter = read(v, at + 64 + 26, 2)
        v.poke(at, b"This is no directory any more but a text. " * 12)
        v.poke(at + 26, letter)

    def noise(v, at):
        v.poke(at + 512, random_bytes(512))

    def other(v, at):
        """Its first entry doesn't lead to itself."""
        v.poke(at + 26, b"\x02\x00")

    for damage in text, noise, other:
        def setup(v):
            v.mtools("mmd", "::/DOCS", "::/DOCS/SUB")
            v.put("/DOCS/SUB/LETTER", data)
            for i in range(20):         # more than one sector has room for
                v.put(f"/DOCS/SUB/F{i}", b"")
            damage(v, cluster_at(v, chain(v, "/DOCS/SUB")[0]))

        with VM(image, setup=setup) as v:
            lines = ["the folder /DOCS/SUB is damaged"]
            if damage != noise:
                lines = [HOPELESS, *lines]
            assert said(v) == lines + [NAMED] * (damage == text), damage
            if damage == other:
                for line in "rm docs/sub/letter", "cp lorem.txt docs/sub/f1":
                    assert "damaged or unreadable directory" in v.cmd(line)
            v.poweroff()
            there = v.disk_file("/Found/1" if damage == text
                                else "/DOCS/SUB/LETTER")
            assert there[:3000] == data, damage.__name__
            v.start()
            assert said(v) == (lines if damage != noise else [])
            assert v.cmd("wc 'docs/sub/letter'").endswith(" 3000 bytes\n") \
                or damage == text


def test_a_folder_at_the_end_of_the_disk(image):
    """In the very last cluster, and there is no other one. What is in there has
    a name all the same, and also if the folder is damaged."""
    def setup(v):
        v.mtools("mdeltree", "::/bin", "::/examples", "::/web", "::/test")
        v.mtools("mmd", "::/DOCS")
        v.put("/DOCS/LETTER", b"text")
        old, = chain(v, "/DOCS")
        last = free_clusters(v)[-1]
        first = read(v, cluster_at(v, old), 2048)
        itself = b"\2\0" if damaged else struct.pack("<H", last)
        v.poke(cluster_at(v, last), first[:26] + itself + first[28:])
        link(v, last, 0xFFFF)
        link(v, old, 0)
        v.poke(dirent_offset(v, b"DOCS       ") + 26, struct.pack("<H", last))
        shutil.copyfile(v.img, v.dir + "/before")

    for damaged in False, True:
        with VM(image, setup=setup) as v:
            assert said(v) == (
                [HOPELESS, "the folder /DOCS is damaged"] if damaged else [])
            assert v.cmd("cat docs/letter") == "text"
            v.poweroff()
            unchanged(v)


def test_a_folder_that_goes_on_in_a_file(image):
    """What is in the file can look like an entry of something damaged, or of
    something that is in another place as well, or of that file itself. But it
    is the file's."""
    def setup(v):
        v.put("/NOTE", b"text")
        entry = struct.pack("<11sB14sHI", b"LOOKS   OK ", 0, bytes(14), 0, 9999)
        if what == "twice":
            entry = read(v, entry_at(v, "/", b"NOTE       "), 32)
        data.append(random_bytes(layout(v)[3]) + entry + bytes(999))
        large_folder(v)
        v.mtools("mmd", "::/LATER")
        v.put("/LATER/LETTER", data[-1])
        letter = chain(v, "/LATER/LETTER")
        if what == "that file":
            entry = struct.pack("<11sB14sHI", b"LOOKS\1  OK ", 0, bytes(14),
                                letter[0], 1 << 30)
            data[-1] = data[-1][:layout(v)[3]] + entry + bytes(999)
            v.poke(cluster_at(v, letter[1]), entry)
        link(v, chain(v, "/LARGE")[0], letter[1])

    data = []
    for what in "damaged", "twice", "that file":
        with VM(image, setup=setup) as v:
            assert "the folder /LARGE is damaged" in said(v)
            for _ in range(2):
                v.poweroff()
                assert v.disk_file("/LATER/LETTER") == data[-1], what
                assert v.disk_file("/NOTE") == b"text", what
                v.start()


def test_a_folder_that_goes_on_behind_its_end(image):
    """In a file, or in what nobody has. Nothing in there is a lost name, even
    if it leads to something lost. It has to fit to that as well."""
    def setup(v):
        v.mtools("mmd", "::/DOCS", "::/LATER")
        v.put("/DOCS/NOTE", b"text")
        v.put("/LOST", b"text")
        lost, = chain(v, "/LOST")
        entry = struct.pack("<11sB14sHI", b"LOOKS   OK ", 0, bytes(14), lost,
                            4 if what == "a file" else 9999)
        data.append(random_bytes(layout(v)[3]) + entry +
                    (bytes(999) if what == "a file" else random_bytes(999)))
        v.put("/LATER/LETTER", data[-1])
        letter = chain(v, "/LATER/LETTER")
        v.mtools("mdel", "::/LOST")
        if what == "nothing":
            v.mtools("mdel", "::/LATER/LETTER")
            link(v, letter[1], 0xFFFF)
        link(v, lost, 0xFFFF)
        link(v, chain(v, "/DOCS")[0], letter[1])

    data = []
    for what in "a file", "nothing":
        with VM(image, setup=setup) as v:
            said(v)
            for _ in range(2):
                assert v.cmd("ls docs") == \
                    ".  <DIR>\n..  <DIR>\nNOTE  4 bytes\n", what
                v.poweroff()
                if what == "a file":
                    assert v.disk_file("/LATER/LETTER") == data[-1]
                v.start()


def test_a_file_that_goes_on_in_its_folder(image):
    """In the part of it that has its name."""
    def setup(v):
        large_folder(v)
        v.put("/LARGE/LAST", random_bytes(5000))
        link(v, chain(v, "/LARGE/LAST")[0], chain(v, "/LARGE")[1])

    with VM(image, setup=setup) as v:
        assert said(v) == ["/LARGE/LAST" + BEGINS, NAMED]
        whole(v)
        assert v.disk_file("/LARGE/F69") == b"69"
        assert v.disk_file("/LARGE/LAST")[:2048] == random_bytes(5000)[:2048]
        again(v)


def test_a_folder_that_became_a_copy(image):
    """A sector was written to the wrong place. So all that is in the trash has
    two names, but those in the copy don't count."""
    def setup(v):
        v.mtools("mmd", "::/Trash", "::/Trash/SUB")
        v.put("/Trash/LETTER", b"text")
        v.put("/Trash/SUB/NOTE", b"note")
        trash, sub = (cluster_at(v, chain(v, path)[0])
                      for path in ("/Trash", "/Trash/SUB"))
        v.poke(sub, read(v, trash, 512))

    with VM(image, setup=setup) as v:
        for i in range(2):
            assert said(v)[:2] == [HOPELESS, "the folder /Trash/SUB is damaged"]
            assert v.cmd("cat trash/letter") == "text"
            # That is another name for it.
            assert "damaged" in v.cmd("rm trash/sub/letter")
            v.poweroff()
            assert v.disk_file("/Found/1")[:4] == b"note"
            v.start()


def test_a_folder_that_begins_twice(image):
    """Its second sector was overwritten with the first one of another folder.
    The dots in there are names for that one, and must not take it along when
    they are deleted."""
    def setup(v):
        v.mtools("mmd", "::/B", "::/A")
        for i in range(20):
            v.put(f"/A/F{i}", b"%d" % i)
        for i in range(2):
            v.put(f"/B/L{i}", b"letter %d" % i)
        a, b = [cluster_at(v, chain(v, d)[0]) for d in ("/A", "/B")]
        v.poke(a + 512, read(v, b, 512))

    with VM(image, setup=setup) as v:
        assert said(v) == [*(f"/B/L{i} was /A/L{i} as well, and isn't any more"
                             for i in range(2)),
                           "the folder /A is damaged", NAMED]
        assert v.cmd("ls a") == ".  <DIR>\n..  <DIR>\n" + "".join(
            f"F{i}  {len(str(i))} bytes\n" for i in range(14))
        whole(v)
        assert [v.disk_file(f"/Found/{i}") for i in range(1, 7)] == \
            [b"%d" % i for i in range(14, 20)]
        assert v.disk_file("/B/L1") == b"letter 1"
        again(v)


def test_a_folder_that_lost_its_dots(image):
    """Where "." and ".." were is an entry for a file that has another name as
    well, and shares its end with a third one. That gets its own, but what is
    here isn't changed, and its room isn't given to others."""
    data = random_bytes(20_000)

    def setup(v):
        v.mtools("mmd", "::/SUB")
        v.put("/FILE", data)
        v.put("/ONE", bytes(9000))
        link(v, chain(v, "/ONE")[1], chain(v, "/FILE")[5])
        v.poke(cluster_at(v, chain(v, "/SUB")[0]),
               read(v, dirent_offset(v, b"FILE       "), 32) + bytes(480))

    with VM(image, setup=setup) as v:
        assert said(v) == [HOPELESS, "the folder /SUB is damaged",
                           "/FILE" + SHARES, "/ONE" + SHARES, NAMED]
        assert v.cmd("cp lorem.txt new.txt").endswith("bytes copied\n")
        v.poweroff()
        for path in "/FILE", "/SUB/FILE":
            assert v.disk_file(path) == data, path


def test_a_folder_without_a_cluster(image):
    """Cluster 0 stands for the root. But it is not in there, and nothing leads
    to the root that way."""
    def setup(v):
        v.mtools("mmd", "::/DOCS", "::/DOCS/OLD")
        v.put("/DOCS/OLD/LETTER", b"text")
        v.poke(entry_at(v, "/DOCS", b"OLD        ") + 26, b"\0\0")

    with VM(image, setup=setup) as v:
        assert said(v) == [HOPELESS, "the folder /DOCS/OLD is damaged", NAMED]
        assert "OLD  <DIR>\n" in v.cmd("ls docs")
        assert v.cmd("test/calls.elf /docs").endswith("\nOLD 0\n")
        for line in ("ls docs/old", "cat docs/old/hello.txt",
                     "write docs/old/new.txt x", "mkdir docs/old/new",
                     "mv hello.txt docs/old", "rm docs/old/hello.txt",
                     "cp hello.txt docs/old/x"):
            answer = v.cmd(line)
            assert "read error" in answer or "no such" in answer, (line, answer)
        assert "new" not in v.cmd("ls /")
        # What was in there has its own name now.
        assert v.cmd("cat found/1/letter") == "text"
        assert v.cmd("rm docs/old") == ""
        whole(v)
        again(v)


def test_a_folder_that_has_lost_its_name(image):
    """A sector of a directory is full of zeros, as after a crash of the
    computer that QEMU runs on. A power cut in here never leaves that."""
    data = random_bytes(3000)

    def setup(v):
        v.mtools("mmd", "::/DOCS", "::/DOCS/SUB", "::/DOCS/SUB/SUB")
        v.put("/DOCS/SUB/LETTER", data)
        v.put("/DOCS/SUB/SUB/LETTER", data)
        for i in range(40):
            v.put(f"/DOCS/F{i}", b"%d" % i if i in (5, 20) else b"")
        v.poke(cluster_at(v, chain(v, "/DOCS")[0]) + 64, bytes(512 - 64))

    with VM(image, setup=setup) as v:
        assert said(v) == [
            "the folder /DOCS was damaged, and is right again", NAMED]
        whole(v)
        for path, text in (("/Found/1/LETTER", data), ("/DOCS/F20", b"20"),
                           ("/Found/1/SUB/LETTER", data),
                           ("/Found/2", b"5")):
            assert v.disk_file(path) == text, path
        again(v)


def test_a_folder_that_says_it_is_a_file(image):
    """One bit of its entry. But its contents tell what it is, and nothing in it
    may be taken for lost."""
    def setup(v):
        v.mtools("mmd", "::/DOCS", "::/DOCS/SUB")
        v.put("/DOCS/LETTER", b"text")
        at = dirent_offset(v, b"DOCS       ")
        v.poke(at + 11, bytes([read(v, at + 11, 1)[0] & ~0x10]))

    with VM(image, setup=setup) as v:
        assert said(v) == ["/DOCS was damaged, and is right again"]
        assert v.cmd("mv docs/sub sub") == ""
        whole(v)
        assert v.disk_file("/DOCS/LETTER") == b"text"


def test_a_file_that_says_it_is_a_folder(image):
    """The same bit the other way round. Letters in its text aren't numbers of
    clusters that other files have."""
    text = b"Dear Ada, the numbers 20 and 15 of 1984 (and 7) are here. " * 600

    def setup(v):
        v.put("/LIST.TXT", text)
        v.poke(dirent_offset(v, b"LIST    TXT") + 11, b"\x30")

    with VM(image, setup=setup) as v:
        assert said(v) == ["/LIST.TXT was damaged, and is right again"]
        whole(v)
        assert v.disk_file("/LIST.TXT") == text
        again(v)


def test_a_strange_name_is_no_damage(image):
    """One wrong bit in a name or in what is said about it, but the rest fits.
    So it is left alone, and nothing in it gets a second name."""
    def setup(v):
        v.mtools("mmd", "::/LETTERS", "::/OTHER")
        v.put("/LETTERS/ADA", b"Dear Ada")
        v.put("/OTHER/BEN", b"Dear Ben")
        v.put("/NOTE", b"text")
        # Something was being added to it when the power failed.
        link(v, chain(v, "/NOTE")[0], lose(v, 1))
        for name, at, value in ((b"LETTERS    ", 11, b"\x50"),
                                (b"OTHER      ", 2, b"\x08"),
                                (b"NOTE       ", 11, b"\xa0")):
            v.poke(dirent_offset(v, name) + at, value)
        shutil.copyfile(v.img, v.dir + "/before")

    with VM(image, setup=setup) as v:
        assert said(v) == []
        assert v.cmd("cat letters/ada") == "Dear Ada"
        assert v.cmd("cat note") == "text"
        v.poweroff()
        unchanged(v)


def test_folders_in_each_other_without_a_name(image):
    """They are found in any order, and each gets one name, or none if it has
    that in another one."""
    def setup(v):
        v.mtools("mmd", "::/IN", "::/MID", "::/OUT")
        v.put("/IN/NOTE", b"note")
        v.mtools("mmove", "::/IN", "::/MID")
        v.mtools("mmove", "::/MID", "::/OUT")
        v.poke(cluster_at(v, chain(v, "/OUT")[0]) + 64, bytes(32))
        v.poke(dirent_offset(v, b"OUT        "), b"\xe5")

    with VM(image, setup=setup) as v:
        assert said(v) == [NAMED]
        assert v.cmd("cat found/2/in/note") == "note"
        assert v.cmd("ls found") == (".  <DIR>\n..  <DIR>\n1  <DIR>\n"
                                     "2  <DIR>\n")
        whole(v)
        again(v)


def test_an_empty_folder_without_a_name(image):
    """As after a power cut in the middle of a mkdir or rm: its room is free
    again, as its dots aren't names for anything."""
    def setup(v):
        v.mtools("mmd", "::/NEW")
        v.poke(dirent_offset(v, b"NEW        "), b"\xe5")

    with VM(image, setup=setup) as v:
        assert FOUND.search(v.out)[1] == b"2"
        whole(v)
        assert v.disk_file("/Found/1") is None
        again(v)


def test_a_folder_that_ends_too_early(image):
    """In both FATs. The rest of it looks like a file that wasn't written to its
    end, but there are names in it for more."""
    def setup(v):
        large_folder(v)
        v.mtools("mdel", *(f"::/LARGE/F{i}" for i in range(63, 70)))
        assert len(chain(v, "/LARGE")) == 2
        link(v, chain(v, "/LARGE")[0], 0xFFFF)

    with VM(image, setup=setup) as v:
        assert said(v) == [NAMED]
        v.poweroff()
        rest = {v.disk_file(f"/Found/{i}")[:4] for i in (1, 2)}
        assert rest == {b"62", b"F62 "}, rest
        again(v)


def test_what_another_system_did_not_finish(image):
    """A stick was pulled out while many files were being copied. Nothing with a
    name is damaged, so that is no reason to worry."""
    def setup(v):
        for _ in range(20):
            lose(v, 3)

    with VM(image, setup=setup) as v:
        assert said(v) == [NAMED]
        assert v.cmd("ls found") == ".  <DIR>\n..  <DIR>\n" + "".join(
            f"{i}  4097 bytes\n" for i in range(1, 21))
        whole(v)
        again(v)
        # It can be deleted, and the next one gets another name.
        assert v.cmd("rm found/20") == ""
        v.poweroff()
        for _ in range(5):
            lose(v, 1)
        v.start()
        assert said(v) == [
            "what has lost its name is in the folder /Found 2 now"]


def test_an_empty_file_that_leads_to_an_old_folder(image):
    """That one was removed, so this is still a file. And its number can also be
    far behind the last cluster, or that of a part of another file."""
    was = []

    def setup(v):
        for name in "EMPTY", "NOTHING", "INSIDE":
            v.put("/" + name, b"")
        v.put("/LETTER", DATA[0])
        v.mtools("mmd", "::/OLD")
        old, = chain(v, "/OLD")
        was.append(old)
        v.mtools("mrd", "::/OLD")
        for name, c in ((b"EMPTY      ", old), (b"NOTHING    ", 0xFFEF),
                        (b"INSIDE     ", chain(v, "/LETTER")[1])):
            v.poke(entry_at(v, "/", name) + 26, struct.pack("<H", c))
        # What makes no sense at all doesn't get one either.
        for c in old, chain(v, "/LETTER")[1]:
            v.put("/LAST", b"")
            v.poke(dirent_offset(v, b"LAST       "), struct.pack(
                "<11sB14sHI", b"\x01\x02 nonsense", 0, bytes(14), c, 999))

    with VM(image, setup=setup) as v:
        assert said(v) == ["the folder / is damaged"]
        assert v.cmd("ls").endswith("\nEMPTY  0 bytes\nNOTHING  0 bytes\n"
                                    "INSIDE  0 bytes\nLETTER  7000 bytes\n")
        assert clusters(v)[was[0]] == 0
        assert v.cmd("rm inside") == ""
        whole(v)
        assert v.disk_file("/LETTER") == DATA[0]


def test_a_folder_that_says_it_is_a_label(image):
    """Another bit of its entry, and nobody sees that any more."""
    def setup(v):
        v.mtools("mmd", "::/DOCS", "::/DOCS/SUB")
        v.put("/DOCS/SUB/LETTER", b"text")
        v.poke(entry_at(v, "/DOCS", b"SUB        ") + 11, b"\x18")

    with VM(image, setup=setup) as v:
        assert said(v) == [NAMED]
        assert v.cmd("cat found/1/letter") == "text"
        v.poweroff()
        again(v)


def test_more_than_a_power_cut_leaves(image):
    """A few chains that nothing leads to are what programs were writing. With
    more, it is the directory that is damaged."""
    def setup(v):
        v.mtools("mmd", "::/DOCS")
        for i in range(6):
            v.put(f"/DOCS/F{i}", random_bytes(5000, i))
        v.poke(cluster_at(v, chain(v, "/DOCS")[0]) + 64, bytes(512 - 64))

    with VM(image, setup=setup) as v:
        assert said(v) == [NAMED]
        whole(v)
        for i in range(6):
            assert v.disk_file(f"/Found/{i + 1}")[:5000] == \
                random_bytes(5000, i)
        again(v)


def test_a_part_of_a_folder_is_a_copy_of_another(image):
    """So many names twice don't come from a power cut, and what had its name
    there was no half-written file. If there are more than four, all of them
    stay, as nobody knows which folder is the right one. They get their own
    clusters, or with more than eight nothing is changed."""
    def setup(v):
        v.mtools("mmd", "::/A", "::/B")
        for i in range(2 * n):
            v.put(f"/{'AB'[i // n]}/F{i}", random_bytes(5000, i))
        a, b = [cluster_at(v, chain(v, d)[0]) + 64 for d in ("/A", "/B")]
        v.poke(b, read(v, a, 32 * n))
        shutil.copyfile(v.img, v.dir + "/before")

    for n in 4, 5, 9:
        with VM(image, setup=setup) as v:
            if n == 4:
                lines = [f"/A/F{i} was /B/F{i} as well, and isn't any more"
                         for i in range(n)]
            elif n == 5:            # both names of each, and no more than 8
                lines = [f"/{d}/F{i}" + SHARES for d in "AB" for i in range(n)]
                lines = [HOPELESS, *lines[:8], "and 2 more"]
            else:
                lines = [f"/{d}/F{i}" + SHARES for d in "AB" for i in range(n)]
                lines = [HOPELESS, *lines[:8], "and 10 more"]
            assert said(v) == lines + [NAMED] * (n == 4), said(v)
            v.poweroff()
            if n > 4:
                unchanged(v)
                continue
            for i in range(4):
                assert v.disk_file(f"/A/F{i}") == random_bytes(5000, i)
                assert v.disk_file(f"/Found/{i + 1}")[:5000] == \
                    random_bytes(5000, i + 4)
            again(v)


def test_too_much_is_damaged(image):
    """That was no small accident, so what is there may be worth more as it is.
    Somebody has to look at it who can do more."""
    def setup(v):
        for i in range(12):
            v.put(f"/F{i}", random_bytes(9000, i))
        for i in range(12):
            link(v, chain(v, f"/F{i}")[1], 0)
        shutil.copyfile(v.img, v.dir + "/before")

    with VM(image, setup=setup) as v:
        assert said(v) == [HOPELESS, *(f"/F{i}" + BEGINS for i in range(8)),
                           "and 4 more"]
        v.poweroff()
        unchanged(v)


def test_a_disk_that_can_only_be_read(image):
    """What is damaged is told all the same."""
    def setup(v):
        v.put("/ONE", random_bytes(9000))
        lose(v, 5)
        link(v, chain(v, "/ONE")[2], 0)
        shutil.copyfile(v.img, v.dir + "/before")

    drive = ("-drive if=none,id=d,format=raw,file={},readonly=on "
             "-device virtio-blk,drive=d,bootindex=1")
    with VM(image, setup=setup, drive=drive) as v:
        assert said(v) == ["disk: can't write to it, only read", HOPELESS,
                           "/ONE" + BEGINS]
        v.poweroff()
        unchanged(v)


def test_what_cannot_be_read(image):
    """Perhaps it can be at the next time."""
    def setup(v):
        v.mtools("mmd", "::/DOCS")
        v.put("/DOCS/LETTER", b"text")
        v.put("/ONE", random_bytes(9000))
        link(v, chain(v, "/ONE")[2], 0)
        lose(v, 5)
        fail_to_read(v, b"DOCS       ", 0)
        shutil.copyfile(v.img, v.dir + "/before")

    with VM(image, setup=setup, drive=FAULTY) as v:
        assert said(v) == [HOPELESS, "the folder /DOCS can't be read",
                           "/ONE is damaged, and only its beginning is left"] \
            or said(v) == [HOPELESS, "the folder /DOCS can't be read"]
        v.poweroff()
        unchanged(v)


DATA = [random_bytes(7000, i) for i in range(6)]


def hurt(v):
    """Something of everything."""
    v.mtools("mmd", "::/A", "::/B", "::/A/SUB", "::/B/SUB")
    for i, data in enumerate(DATA):
        v.put(f"/F{i}", data)
    v.put("/A/SUB/DEEP", DATA[0])
    v.put("/A/A LONG NAME", b"")
    same_start(v, "/A", b"SUB        ", "/B", b"SUB        ")
    v.mtools("mmd", "::/C", "::/C/IN")      # and this loses its name
    v.put("/C/IN/NOTE", b"note")
    v.poke(dirent_offset(v, b"C          "), b"\xe5")
    lose(v, 3)
    link(v, chain(v, "/F0")[1], chain(v, "/F1")[2])
    link(v, chain(v, "/F2")[1], 0)
    link(v, chain(v, "/F3")[3], 0x1234, [1])


def all_there(v, where, healed=True):
    """What could be read of it is the same as before."""
    size = layout(v)[3]
    want = [DATA[0][:2 * size] + DATA[1][2 * size:], DATA[1],
            DATA[2][:2 * size], *DATA[3:]]
    for i, data in enumerate(want):
        if healed or i != 2:            # of that one a part is missing
            assert v.disk_file(f"/F{i}") == data, (where, i)
    deep = [v.disk_file(f"/{d}/SUB/DEEP") for d in "AB"]
    assert deep == [DATA[0], None] or \
        (not healed and deep == [DATA[0]] * 2), where


def test_the_power_fails_in_the_middle_of_it(image):
    """After any of its writes. The next start goes on with the rest."""
    def setup(v):
        hurt(v)
        shutil.copyfile(v.img, v.dir + "/before")
        with open(v.dir + "/log", "w") as f:
            f.truncate(1 << 24)

    with VM(image, setup=setup, drive=LOGGED) as v:
        v.poweroff()
        writes = [w for step in writes_between_flushes(v.dir + "/log")
                  for w in step]
        with open(v.dir + "/before", "rb") as f:
            disk = bytearray(f.read())
        assert len(writes) > 20
        for n, (offset, sector) in enumerate(writes):
            # Starting takes longer than all the rest.
            if offset >= FAT_OFFSET and (n < 4 or n % 5 == 0 or
                                         n > len(writes) - 4):
                with open(v.img, "wb") as f:
                    f.write(disk)
                v.args[:2] = "-drive", f"format=raw,file={v.img}"
                v.start()
                whole(v, n)
                all_there(v, n)
                again(v)
                v.poweroff()
            disk[offset:offset + 512] = sector


def test_the_disk_refuses_to_write_meanwhile(image):
    """From one of its writes on. What was there can still be read, and the next
    start that can write goes on."""
    for n in 1, 4, 9, 15, 22:
        def setup(v):
            hurt(v)
            with open(v.dir + "/rules", "w") as f:
                f.write(rules_from("write_aio", n, 'iotype = "write"\n'
                                   'errno = "5"\n'))

        with VM(image, setup=setup, drive=FAULTY) as v:
            v.poweroff()
            all_there(v, n, healed=False)
            with open(v.dir + "/rules", "w"):
                pass
            v.start()
            whole(v, n)
            all_there(v, n)
            again(v)


def test_the_desktop_tells_it_once(image):
    """The text is covered by the windows at once. If it is too long for a
    dialog, that says where there is more."""
    def setup(v):
        v.mtools("mmd", "::/Letters")
        names = ["/ONE"] + [f"/Letters/A letter to somebody far away {i}.txt"
                            for i in range(6)]
        for name in names:
            v.put(name, random_bytes(9000))
        for name in names:
            link(v, chain(v, name)[2], 0)

    with VM(image, setup=setup) as v:
        v.send("desktop\r")
        v.expect(PROMPT, 30)
        v.wait_for(lambda: see(v, "Found on the disk at the start:"), 30)
        assert place_of(v, "/ONE is damaged, and only its")
        assert see(v, "and more, on the Text Screen")
        v.press("ret")
        v.settle()
        open_menu(v, "System")
        v.click(*place_of(v, "Text Screen"))
        v.wait_for(v.is_text)
        # All of it is there again when this comes.
        v.expect("Type 'desktop' to go back to the windows.")
        rows = "".join(row.ljust(80) for row in v.screen())
        for i in range(6):
            assert f"far away {i}.txt is damaged" in rows, v.screen()
        start(v)
        assert not see(v, "Found on the disk at the start:")
