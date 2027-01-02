"""The programs that work on text: grep, head, sort, more, wc, cp, greet."""

import os
import random
import re
import shutil
import subprocess
import tempfile
from contextlib import contextmanager

from octo import FAT_OFFSET, LITTLE, VM, utf8
from test_make import ROOT

CTRL_C, CTRL_D = "\x03", "\x04"
MORE = "-- more -- (space: page, Enter: line, q: quit)"


@contextmanager
def vm_with(image, room=None, **files):
    """A VM with extra files in the root directory: name_ext=contents.
    With room, the disk has only about that many bytes free."""
    with tempfile.TemporaryDirectory(prefix="octo-files-") as tmp:
        disk = os.path.join(tmp, "disk")
        shutil.copyfile(image, disk)
        for name, data in files.items():
            path = os.path.join(tmp, "data")
            with open(path, "wb") as f:
                f.write(data)
            subprocess.run(["mcopy", "-i", f"{disk}@@{FAT_OFFSET}", path,
                            "::" + name.replace("_", ".").upper()],
                           check=True)
        if room is not None:
            fill(disk, room)
        with VM(disk) as v:
            yield v


def fill(disk, room):
    """Leave about `room` bytes free, with one big file."""
    part = f"{disk}@@{FAT_OFFSET}"
    out = subprocess.run(["mdir", "-i", part, "::"], check=True,
                         capture_output=True, text=True).stdout
    free = int(out.splitlines()[-2].replace("bytes free", "").replace(" ", ""))
    subprocess.run(["mcopy", "-i", part, "-", "::FILLER.BIN"], check=True,
                   input=bytes(free - room))


def lorem(numbers):
    return "".join(f"line {i} of a file big enough to span several clusters\n"
                   for i in numbers)


def test_usage(image):
    """Unknown options and extra words: a usage line on the console, even
    with redirected output, and exit code 1."""
    with VM(image) as v:
        for line in ("wc a b", "wc -l", "cp", "cp a", "cp a b c", "cp -r a b",
                     "head -n", "head -n x", "head -n -1", "head -5",
                     "head a b", "head -n 1 a b",
                     "sort -x", "sort -", "sort -rx", "sort a b",
                     "more a b", "more -5",
                     "grep", "grep -x a", "grep -i", "grep a b c",
                     "grep -ix a"):
            out = v.cmd(line + " > out.txt")
            assert out.startswith("usage: " + line.split()[0]), (line, out)
            assert out.endswith("exit code 1\n"), (line, out)
            assert "out.txt" not in v.cmd("ls"), line
        # The guide says the same, in a table or in lines of their own.
        text = (ROOT / "GUIDE.md").read_text(encoding="utf-8")
        text = text[text.index("\n### Programs\n"):text.index("\n### Scripts")]
        known = set(re.findall(r"`(.+?)`", text) + text.split("\n"))
        programs = re.search(r"^USER_PROGS := ((?:.*\\\n)*.*)\n",
                             (ROOT / "Makefile").read_text(), re.M)[1]
        programs = programs.replace("\\", "").split()
        assert len(programs) > 10
        for name in programs:
            if name != "calc":
                usage = re.match("usage: (.+?)(   .*)?\n", v.cmd(name + " -h"))
                assert usage and usage[1] in known, (name, usage)
        assert v.cmd("calc -h") == v.cmd("calc help") != ""
        for line in ("wc gone", "head gone", "sort gone", "more gone",
                     "grep x gone"):
            assert v.cmd(line) == "no such file or directory: /gone\nexit code 1\n", line


def test_empty_input(image):
    with vm_with(image, empty=b"") as v:
        for source in ("{} empty", "{} < empty", "cat empty | {}"):
            for tool in ("head", "sort", "sort -rn", "more", "grep x",
                         "grep -v x"):
                assert v.cmd(source.format(tool)) == "", (source, tool)
            assert v.cmd(source.format("wc")) == "0 lines, 0 words, 0 bytes\n"
            assert v.cmd(source.format("grep -c x")) == "0\n"
        assert v.cmd("cp empty empty2") == "0 bytes copied\n"
        assert v.cmd("wc empty2") == "0 lines, 0 words, 0 bytes\n"


def test_wc(image):
    with VM(image) as v:
        count = "700 lines, 7700 words, 38392 bytes\n"
        for line in ("wc lorem.txt", "wc < lorem.txt", "cat lorem.txt | wc"):
            assert v.cmd(line) == count
        v.send("wc\rtwo words\rx\r" + CTRL_D)
        v.expect("2 lines, 3 words, 12 bytes")


def test_grep(image):
    text = (b"The quick\r\nbrown fox\r\n\r\njumps over\nthe lazy dog\n"
            b"a\\b \"q\" -x\nno newline")
    with vm_with(image, t_txt=text) as v:
        for args, want in (
                ("the", "the lazy dog\n"),
                ("-i THE", "The quick\nthe lazy dog\n"),
                ("-in the", "1:The quick\n5:the lazy dog\n"),
                ("-c o", "4\n"), ("-c -v o", "3\n"),
                ("-n newline", "7:no newline\n"),
                ("zebra", ""),              # and no "exit code 1"
                (r"brown\ fox", "brown fox\n"),
                (r"fo\ ", ""),
                (r"brown\ ", "brown fox\n"),   # the shell cuts this space
                (r"'s\ o'", "jumps over\n"),
                ("'s o'", "jumps over\n"), ("'brown '", "brown fox\n"),
                ("-c '  '", "0\n"),
                (r"a\\b", 'a\\b "q" -x\n'),
                (r"a\b", 'a\\b "q" -x\n'),
                ("-- -x", 'a\\b "q" -x\n'),
                ("-", 'a\\b "q" -x\n'),
                ("'\"q'", 'a\\b "q" -x\n')):
            assert v.cmd(f"grep {args} t.txt") == want, args
            assert v.cmd(f"cat t.txt | grep {args}") == want, args
        assert v.cmd("grep the t.txt -c") == "1\n"

        # The bytes of a line are left alone.
        v.cmd("grep fox t.txt > fox.txt")
        assert v.cmd("wc fox.txt") == "1 lines, 2 words, 11 bytes\n"

        # Without quotes the second word would be the file.
        assert v.cmd('cat t.txt | grep brown fox') == \
            'no such file or directory: /fox\n' \
            'grep: if fox belongs to the pattern, put that in quotes\n' \
            'exit code 1\n'


def test_grep_in_a_folder(image):
    """In all texts that are in there or further down."""
    deep = "/docs" + "/folder in a folder" * 20
    texts = {
        "/docs/a.txt": "an apple\nand a pear\n",
        "/docs/sub/b.txt": "Apple pie\r\n\nno end: apple",
        "/docs/sub/none.txt": "nothing\n", "/docs/sub/empty": "",
        "/docs/Übung/c d.txt": "apples\n", deep + "/last.md": "apple\n",
        "/apple.txt": "apple\n"}

    def setup(v):
        v.mtools("mmd", "::/docs", "::/docs/sub", "::/docs/Übung",
                 "::/docs/nothing",
                 *["::" + deep[:5 + 19 * (n + 1)] for n in range(20)])
        for path, text in texts.items():
            v.put(path, text.encode())
        # No texts, which one of them only shows further on.
        v.put("/docs/picture.bmp", b"BM\0 apple\n")
        v.put("/docs/paper.pdf", b"%PDF-1.4\n" + b"words\n" * 1000 +
              b"an apple \0\x1b[2J\n apple\n")

    def lines(begin, numbers=False, contain=lambda s: "apple" in s):
        return {begin + path[len("/docs/"):] + ":" +
                f"{i + 1}:" * numbers + line
                for path, text in texts.items() if path.startswith("/docs/")
                for i, line in enumerate(text.splitlines()) if contain(line)}

    with VM(image, setup=setup) as v:
        for path, begin in (("docs", "docs/"), ("docs/", "docs/"),
                            ("/docs", "/docs/"), ("DOCS", "DOCS/")):
            out = v.cmd("grep apple " + path, 60)
            assert sorted(out.splitlines()) == \
                sorted(map(utf8, lines(begin))), path
        assert set(v.cmd("grep -in APPLE docs").splitlines()) == \
            set(map(utf8, lines("docs/", True,
                                lambda s: "apple" in s.lower())))
        # Only those that have any.
        assert sorted(v.cmd("grep -ic apple docs").splitlines()) == sorted(
            map(utf8, ("docs/a.txt:1", "docs/sub/b.txt:2",
                       "docs/Übung/c d.txt:1",
                       deep[1:] + "/last.md:1")))
        assert v.cmd("grep -v apple docs/sub").splitlines() == \
            ["docs/sub/b.txt:Apple pie", "docs/sub/b.txt:",
             "docs/sub/none.txt:nothing"]
        assert v.cmd(utf8("grep apple docs/übung")) == \
            utf8("docs/übung/c d.txt:apples\n")
        assert v.cmd("grep apple docs/nothing") == ""
        # Where one is, and the whole disk.
        v.cmd("cd docs/sub")
        assert v.cmd("grep apple .") == "./b.txt:no end: apple\n"
        assert "../a.txt:an apple\n" in v.cmd("grep apple ..")
        v.cmd("cd /")
        assert {"/apple.txt:apple", "/docs/a.txt:an apple"} <= \
            set(v.cmd("grep apple /", 60).splitlines())
        # One file is what it was: no name.
        assert v.cmd("grep apple docs/a.txt") == "an apple\n"
        for path in "gone", "gone/":
            assert v.cmd(f"grep x {path}") == \
                f"no such file or directory: /{path}\nexit code 1\n"
        assert v.cmd("grep x gone/a") == v.cmd("grep x gone/")


def test_grep_goes_on_in_a_folder(image):
    """After something that it can't read, and it says so at the end."""
    def setup(v):
        v.mtools("mmd", "::/docs")
        v.put("/docs/a", b"a" * 3_000_000 + b"\napple\n")
        v.put("/docs/b", b"apple\n")

    with VM(image, args=LITTLE, setup=setup) as v:
        assert v.cmd("grep apple docs", 60) == \
            "grep: out of memory, a line is too long: docs/a\n" \
            "docs/b:apple\nexit code 1\n"


def test_grep_with_other_letters(image):
    lines = ["\u00c4rger \u00fcber \u00d6l", "\u00c3rger", "\u039f\u03b4\u03cc\u03c2", "\u041c\u041e\u0421\u041a\u0412\u0410",
             "stra\u00dfe", "\u20ac 5", "\u20a4 5"]
    raw = b"caf\xe9 \xc3\x84\xc3 \xc3\n"
    with vm_with(image, t_txt="\n".join(lines + [""]).encode() + raw) as v:
        for args, want in (("\u00c4r", [0]), ("\u00e4r", []), ("-i \u00c4RGER", [0]),
                           ("-i '\u00e4rger \u00dcBER \u00f6L'", [0]),
                           ("-i \u00e3", [1]), ("-i \u03bf\u0394\u038c\u03a3", [2]),
                           ("-i \u043c\u043e\u0441\u043a\u0432\u0430", [3]),
                           ("-i STRASSE", []), ("-i STRA\u00df", [4]),
                           ("-i \u20ac", [5]), ("-i \u00c3\u00c4", []),
                           ("-iv r", [2, 3, 5, 6])):
            out = v.cmd(utf8(f"grep {args} t.txt")).splitlines()
            if args == "-iv r":
                assert out.pop() == raw.decode("latin1").strip()
            assert out == [utf8(lines[i]) for i in want], args
        assert v.cmd("grep -i CAF t.txt") == raw.decode("latin1")
        assert v.cmd(utf8("grep -ci \u00e4 t.txt")) == "2\n"


def test_head(image):
    with vm_with(image, short=b"one\r\ntwo") as v:
        assert v.cmd("head lorem.txt") == lorem(range(1, 11))
        assert v.cmd("head -n 2 lorem.txt") == lorem([1, 2])
        assert v.cmd("head lorem.txt -n 1") == lorem([1])
        assert v.cmd("head -n 0 lorem.txt") == ""
        assert v.cmd("head -n 0") == ""         # doesn't even ask for input
        v.cmd("head -n 99999999999 lorem.txt > all.txt")
        assert v.cmd("wc all.txt") == "700 lines, 7700 words, 38392 bytes\n"
        v.cmd("head short > copy")
        assert v.cmd("wc copy") == "1 lines, 2 words, 8 bytes\n"

        # It ends as soon as it has enough, and so does what feeds it.
        v.send("head -n 2\rone\rtwo\r")
        v.expect("two\r\ntwo\r\nocto:/> ")
        assert v.cmd("cat lorem.txt | head -n 1") == lorem([1])
        assert v.cmd("sort -r lorem.txt | grep line | head -n 1") == \
            lorem([99])
        assert v.cmd("ps").count("\n") == 3     # header, shell, frames


def test_sort(image):
    rng = random.Random(1)
    words = ["".join(rng.choices("abAB~ \xe9", k=rng.randrange(6)))
             for _ in range(1500)]
    numbers = [str(rng.randrange(-99, 99)) + rng.choice([" x", " y", "", "z"])
               for _ in range(500)] + ["x", "", "-0", "007", "7"]
    big = [str(rng.randrange(10 ** 30)) for _ in range(20)]

    def join(lines, end="\n"):
        return "".join(line + end for line in lines).encode("latin1")

    def number(line):
        m = re.match(r"-?\d+", line)
        return int(m[0]) if m else 0

    with vm_with(image, words=join(words), numbers=join(numbers),
                 big=join(big), crlf=join(["b", "a\tx", "a", "ab"], "\r\n"),
                 last=b"b\na") as v:
        v.cmd("sort words > w1")
        v.cmd("cat words | sort -r > w2")
        v.cmd("sort -n numbers > n1")
        v.cmd("sort -rn < numbers > n2")
        v.cmd("sort big -n > b1")
        v.cmd("sort crlf > c1")
        assert v.cmd("sort last") == "a\nb\n"
        v.cmd("sort last > last")               # its input is read before
        assert v.cmd("cat last") == "a\nb\n"
        v.send("sort\rb\ra\r" + CTRL_D)
        v.expect("a\r\nb\r\nocto:/> ")
        v.poweroff()
        assert v.disk_file("/W1") == join(sorted(words))
        assert v.disk_file("/W2") == join(sorted(words, reverse=True))
        assert v.disk_file("/N1") == join(sorted(numbers, key=number))
        assert v.disk_file("/N2") == join(sorted(numbers, key=number,
                                                 reverse=True))
        assert v.disk_file("/B1") == join(sorted(big, key=int))
        assert v.disk_file("/C1") == b"a\r\na\tx\r\nab\r\nb\r\n"


def test_long_lines(image):
    line = b"x" * 9000 + b"needle" + b"y" * 9000 + b"\n"
    with vm_with(image, long=b"z\n" + line + b"a") as v:
        v.cmd("grep needle long > g")
        v.cmd("sort long > s")
        v.cmd("head -n 2 long > h")
        v.poweroff()
        assert v.disk_file("/G") == line
        assert v.disk_file("/S") == b"a\n" + line + b"z\n"
        assert v.disk_file("/H") == b"z\n" + line


def test_large_input(image):
    with vm_with(image, line=b"x" * 300_000 + b"needle\r\nz",
                 same=b"same\n" * 60_000) as v:
        for tool in ("grep needle", "head -n 1", "sort -r | grep x"):
            assert v.cmd(f"cat line | {tool} | wc") == \
                "1 lines, 1 words, 300008 bytes\n"
        assert v.cmd("sort same | wc") == \
            "60000 lines, 60000 words, 300000 bytes\n"


def test_out_of_memory(image):
    huge = b"x" * 4_200_000
    with vm_with(image, many=b"\n" * 500_000, huge=huge) as v:
        for line, message in (
                ("sort many", "sort: out of memory, too many lines"),
                ("sort huge", "sort: out of memory, the input is too large"),
                ("grep -c x huge", "grep: out of memory, a line is too long")):
            assert v.cmd(line, 30) == message + "\nexit code 1\n"
        # These don't need to have all of it at once.
        assert v.cmd("cp huge x", 120) == "4200000 bytes copied\n"
        assert v.cmd("cat x | wc", 30) == "0 lines, 1 words, 4200000 bytes\n"
        v.poweroff()
        assert v.disk_file("/X") == huge


def test_more(image):
    with VM(image) as v:
        def shown(keys, last):
            """Press keys; wait for the prompt after line `last`."""
            v.send(keys)
            text = v.expect(MORE)
            assert f"line {last} of" in text, (keys, text)
            assert f"line {last + 1} of" not in text, (keys, text)

        for source in ("more lorem.txt", "more < lorem.txt",
                       "cat lorem.txt | more", "grep line lorem.txt | more"):
            shown(source + "\r", 23)
            shown(" ", 46)
            shown("\r", 47)
            shown("?\x1b[A\x1b[B", 48)          # only the last one counts
            shown("\x1b[6~", 71)
            shown("\x1b ", 94)
            v.send("q")
            v.expect("octo:/> ")
            assert v.cmd("ps").count("\n") == 3, source

        # Keys typed ahead of the prompt count too, one by one.
        v.send("more lorem.txt\r \x1b[6~\rq")
        assert "line 70 of" in (text := v.expect("octo:/> "))
        assert "line 71 of" not in text

        # The console is back to normal, and Ctrl-C works as well.
        shown("more lorem.txt\r", 23)
        v.send(CTRL_C)
        v.expect("octo:/> ")
        v.send("greet\rBob\x7f\x7fen\r")
        v.expect("Hello, Ben! Greetings from user space.\r\nocto:/> ")

        # It ends by itself, without asking when there is nothing left.
        assert v.cmd("head -n 23 lorem.txt | more") == lorem(range(1, 24))
        shown("head -n 24 lorem.txt | more\r", 23)
        v.send(" ")
        assert "line 24 of" in v.expect("octo:/> ")

        # Nothing to page through when it doesn't go to the screen.
        assert v.cmd("more lorem.txt | wc") == \
            "700 lines, 7700 words, 38392 bytes\n"
        assert v.cmd("more lorem.txt > copy.txt") == ""
        assert v.cmd("wc copy.txt") == "700 lines, 7700 words, 38392 bytes\n"


def test_more_on_the_screen(image):
    """With the prompt it takes 24 rows: many terminals have no more, and
    what comes first must still be there when it stops."""
    text = (b"top\n" + b"w" * 170 + b"\r\n" +       # 3 rows
            b"\ttab\x1b[2J\n" + b"\n" * 17 + b"last\nnext\n")
    with vm_with(image, t=text) as v:
        v.send("more t\r")
        v.expect(MORE)
        screen = v.screen()[1:]
        assert screen[0] == "top"
        assert screen[1:4] == ["w" * 80, "w" * 80, "w" * 10]
        assert screen[4] == "        tab^[[2J"
        assert screen[22] == "last"
        assert screen[23] == MORE
        v.keys("down")
        v.expect("octo:/> ")
        assert v.screen()[22:] == ["last", "next", "octo:/>"]


def test_more_with_lines_as_wide_as_the_screen(image):
    """A line of 80 characters takes one row, not two."""
    text, rows = "", []
    for i, width in enumerate([80] * 30 + [79, 80, 81, 159, 160, 161, 3] * 8):
        line = f"{i:03}".ljust(width, "x")
        text += line + "\n"
        rows += [line[k:k + 80] for k in range(0, width, 80)]
    with vm_with(image, t=text.encode()) as v:
        v.send("more t\r")
        for end in range(23, len(rows), 23):
            v.expect(MORE)
            assert v.screen()[1:] == rows[end - 23:end] + [MORE], end
            v.send(" ")
        v.expect("octo:/> ")
        assert v.screen()[-3:-1] == rows[-2:]


def test_more_with_letters_of_several_bytes(image):
    """They take one column each, and it never stops inside one."""
    text, rows = "", []
    for i, width in enumerate([79, 80, 81, 159, 160, 161, 3] * 10):
        line = f"{i:03}".ljust(width, "\u00e4\u00f6\u00fc"[i % 3])
        text += line + "\n"
        rows += [line[k:k + 80] for k in range(0, width, 80)]
    text += "K\u00e4se\t7\nK\u00f6ttbullar\t1\n"
    rows += ["K\u00e4se    7", "K\u00f6ttbullar      1"]
    with vm_with(image, t=text.encode()) as v:
        v.send("more t\r")
        for end in range(23, len(rows), 23):
            v.expect(MORE)
            assert v.screen()[1:] == rows[end - 23:end] + [MORE], end
            v.send(" ")
        v.expect("octo:/> ")
        assert v.screen()[-3:-1] == rows[-2:]


def test_more_in_the_background(image):
    with VM(image) as v:
        v.send("more lorem.txt &\r")
        v.expect(MORE)
        v.send("echo mine\r")               # it doesn't take the keys
        v.expect("\nmine\r\n")
        v.expect("octo:/> ")
        v.send("fg\r")
        v.expect("\n")
        v.send(" \r")                       # only the first one needs Enter
        assert "line 46 of" in v.expect(MORE)
        v.send("q")
        v.expect("octo:/> ")
        assert v.cmd("ps").count("\n") == 3


def test_cp(image):
    megabyte = bytes(range(256)) * 4096
    data = random.Random(1).randbytes(20_000)
    with vm_with(image, data=data, larger=megabyte + b"!") as v:
        assert v.cmd("cp data copy") == "20000 bytes copied\n"
        v.cmd("cp hello.txt keep.txt")
        assert v.cmd("cp larger more.txt", 60) == "1048577 bytes copied\n"
        assert v.cmd("cp larger larger", 60) == "1048577 bytes copied\n"
        assert v.cmd("cp gone x") == \
            "no such file or directory: /gone\ncp: cannot read gone\nexit code 1\n"
        assert v.cmd("cp data bin") == \
            "/bin is a directory\ncp: cannot write bin\nexit code 1\n"
        assert v.cmd("cp data data") == "20000 bytes copied\n"

        # Paths that used to be cut at 63 characters.
        v.cmd("mkdir directry")
        deep = "directry/../" * 5 + "directry/file.txt"
        assert len(deep) > 63
        assert v.cmd(f"cp hello.txt {deep}") == "34 bytes copied\n"
        assert v.cmd(f"cp {deep} back.txt") == "34 bytes copied\n"
        v.poweroff()
        assert v.disk_file("/COPY") == v.disk_file("/DATA") == data
        assert v.disk_file("/KEEP.TXT") == v.disk_file("/HELLO.TXT")
        assert v.disk_file("/MORE.TXT") == v.disk_file("/LARGER") == \
            megabyte + b"!"
        assert v.disk_file("/BACK.TXT") == v.disk_file("/HELLO.TXT")
        assert v.fsck()[0]


def test_out_of_memory_in_the_kernel(image):
    """It needs up to 64 KiB for each file. What a copy would have replaced
    stays."""
    with vm_with(image, hold64=bytes(70_000), hold8=bytes(8000),
                 data=b"x\n" * 20_000, half=b"x\n" * 20_000) as v:
        v.hold_memory(80)
        v.cmd("write keep.txt precious")
        why = "/{} not saved: out of memory\n"
        assert v.cmd("cp data keep.txt") == \
            why.format("keep.txt") + "cp: cannot save keep.txt\nexit code 1\n"
        assert why.format("half") in v.cmd("cat half >> half")
        assert why.format("new") in v.cmd("cat data > new")
        assert v.cmd("cat keep.txt") == "precious\n"
        assert v.cmd("wc half") == "20000 lines, 20000 words, 40000 bytes\n"
        v.poweroff()
        assert v.disk_file("/NEW") is None
        assert v.fsck()[0]


def test_disk_full(image):
    megabyte = b"0123456789abcde\n" * 65536
    with vm_with(image, room=5000, mb=megabyte) as v:
        assert v.cmd("cp hello.txt copy") == "34 bytes copied\n"
        full = "disk full or write error: /{} not saved\n"
        assert v.cmd("cp mb copy2") == (full.format("copy2") +
                                        "cp: cannot save copy2\n"
                                        "exit code 1\n")
        v.cmd("cp hello.txt copy3")     # takes the last cluster
        # If it is more than 64 KiB, the program notices as well.
        for line, said in (("sort mb > x", "sort: write error\n"),
                           ("grep -n 0 mb > x", "grep: write error\n"),
                           ("head -n 5000 mb > x", "head: write error\n"),
                           ("head -n 999 mb > x", ""), ("wc copy > x", "")):
            assert v.cmd(line) == \
                said + full.format("x") + "exit code 1\n", line
        v.poweroff()
        assert v.disk_file("/COPY") == v.disk_file("/HELLO.TXT")
        assert v.disk_file("/COPY2") is None
        assert v.disk_file("/X") is None
        assert v.fsck()[0]


def test_greet(image):
    with vm_with(image, names=b"Ann\r\nBob\r\n") as v:
        v.send("greet\rBob\x7f\x7f\x7fAda\r")
        v.expect("Hello, Ada! Greetings from user space.")
        v.send("greet\r\r")
        v.expect("Hello, mystery guest!")
        v.send("greet\r" + CTRL_D)
        v.expect("name? \r\nNo name? Goodbye, then.\r\nocto:/> ")
        assert "Hello, Ann!" in v.cmd("greet < names")
        assert "Hello, hi!" in v.cmd("echo hi | greet")
