"""The Tab key: completing the names of commands and files."""

import os
import random
import re
import struct
import time

from octo import FAT_OFFSET, PROMPT, VM, utf8
from test_machine import no_filesystem
from test_shell import Terminal
from test_storage import FAULTY, dirent_offset, layout

CTRL_C, LEFT, HOME = "\x03", "\x1b[D", "\x1b[H"
PASTE, PASTED = "\x1b[200~", "\x1b[201~"
QUIET = 0.3     # longer than it takes to see that a Tab isn't from a paste


def line(v):
    """What is on the command line before and after the cursor, going by
    what a serial terminal shows."""
    prompt = PROMPT.search(v.out, v.out.rindex(b"octo:"))
    t = Terminal(80)
    t.feed(v.out[prompt.start():].decode("utf-8", "replace"))
    text = "".join(row.ljust(80) for row in t.rows)
    cur = t.row * 80 + t.col
    return text[len(prompt[0].decode()):cur], text[cur:].rstrip()


def pasted(old):
    """The line if a Tab is taken for one in a paste, which becomes a space.
    That's so if the machine stood still right after it until the next key
    came, and no fault, so the tests try again. But not for ever."""
    return old[0] + " ", old[1]


def take_back(v, old):
    time.sleep(QUIET)           # or this makes a paste of the next Tab, too
    v.send("\x7f" * (len(line(v)[0]) - len(old[0])))
    v.wait_for(lambda: line(v) == old, 40)


def types(v, keys, before, after=""):
    """Type something, and wait until the line is as it should be. A Tab
    that changes nothing must not show anything either."""
    want, tab = (before, after), keys == "\t"
    try:
        for more in 2, 1, 0:
            old, shown = line(v), len(v.out)
            space = pasted(old) if tab and more else want
            v.send(keys.encode())
            v.wait_for(lambda: line(v) in (want, space), 40)
            if tab and want == old:
                time.sleep(QUIET)
            if line(v) == want:
                assert not tab or want != old or len(v.out) == shown
                return
            assert line(v) == space
            take_back(v, old)
    except AssertionError:
        raise AssertionError(f"{keys!r} gave {line(v)}, not {want}\n"
                             + v.tail()) from None


def abandon(v):
    v.send(CTRL_C)
    v.expect("^C")
    v.expect(PROMPT)


def tabs(v, start, *want):
    """Type a line and a Tab, look at the result, and abandon it."""
    types(v, start, start)
    types(v, "\t", *want)
    abandon(v)


def choices(v):
    """Press a Tab that shows a list; returns its rows."""
    before = line(v)
    for more in 2, 1, 0:
        mark = len(v.out)
        v.send("\t")
        v.wait_for(lambda: PROMPT.search(v.out, mark) and line(v) == before or
                   more and line(v) == pasted(before), 40)
        if line(v) == before:
            break
        take_back(v, before)
        v.send("\t")                # the first one never lists them
        time.sleep(QUIET)
    text = v.out[mark:PROMPT.search(v.out, mark).start()].decode()
    _, *rows = text.replace("\r", "").split("\n")
    assert rows.pop() == "" and len(rows) <= 17
    return rows


def rename(v, names):
    """Give files and directories names that mtools wouldn't: {old: new},
    both as the 11 characters in a directory entry."""
    with open(v.img, "r+b") as f:
        data = f.read()
        for old, new in names.items():
            assert data.count(old) == 1 and len(old) == len(new) == 11, old
            f.seek(data.index(old))
            f.write(new)


# ---- what is completed ------------------------------------------------------

def test_commands(image):
    with VM(image) as v:
        tabs(v, "he", "he")                 # head, heap, hello, help
        tabs(v, "hel", "hel")
        tabs(v, "hell", "hello ")
        tabs(v, "HeL", "HeL")
        tabs(v, "HELP", "help ")
        tabs(v, "  upt", "  uptime ")
        tabs(v, "ru", "run ")
        tabs(v, "nosuch", "nosuch")
        tabs(v, "write", "write ")
        # Only what works there: built-ins read no input, and run is for
        # programs.
        tabs(v, "cat hello.txt | h", "cat hello.txt | he")
        tabs(v, "cat hello.txt|up", "cat hello.txt|up")
        tabs(v, "cat hello.txt | ru", "cat hello.txt | run ")
        tabs(v, "cat hello.txt | run so", "cat hello.txt | run sort ")
        tabs(v, "run hea", "run head ")
        tabs(v, "run ru", "run ru")
        # Files need a slash or a dot.
        tabs(v, "lor", "lor")
        tabs(v, "bin/gree", "bin/greet.elf ")
        tabs(v, "./lo", "./lorem.txt ")
        tabs(v, "run /bin/gree", "run /bin/greet.elf ")
        tabs(v, "..", "../")
        # Nobody has to know about .elf.
        assert v.cmd("echo x > bin/readme.txt") == ""
        assert v.cmd("mkdir bin/dir.elf") == ""
        tabs(v, "readm", "readm")
        tabs(v, "di", "disk ")
        types(v, "hell", "hell")
        types(v, "\t", "hello ")
        assert "Hello from ring 3!" in v.cmd("")
        # They can have long names, too.
        for name in ("Say hello.elf", "Sayings.elf", "say.more.elf"):
            assert "copied" in v.cmd(f"cp bin/hello.elf 'bin/{name}'")
        tabs(v, "sayi", "sayings ")
        types(v, "sa", "sa")
        types(v, "\t", "say")
        assert choices(v) == ["say hello  sayings"]
        types(v, " \t", "say ")                      # another word begins
        abandon(v)
        types(v, "'say \t", "'say hello' ")
        assert "Hello from ring 3!" in v.cmd("")
        types(v, "run 'say \t", "run 'say hello' ")
        assert "Hello from ring 3!" in v.cmd("")
        tabs(v, "run bin/sa", "run bin/Say")
        types(v, "run bin/say.\t", "run bin/say.more.elf ")
        assert "Hello from ring 3!" in v.cmd("")


def test_programs_with_the_name_of_a_built_in(image):
    def setup(v):
        for name in ("PEEK", "PEEKER", "RUN"):
            v.put(f"/BIN/{name}.ELF", b"x")

    with VM(image, setup=setup) as v:
        types(v, "pe", "pe")
        types(v, "\t", "peek")
        assert choices(v) == ["peeker  peek"]       # only one peek
        abandon(v)
        tabs(v, "ru", "run ")
        tabs(v, "echo x | pe", "echo x | peeker ")  # peek reads no input
        tabs(v, "run pe", "run peek")
        tabs(v, "run ru", "run run ")


def test_files_and_directories(image):
    with VM(image) as v:
        for name in ("DOCS", "DOCS/OLD", "DOCS/OLDER"):
            v.cmd("mkdir " + name)
        v.cmd("write DOCS/OLD.TXT x")
        v.cmd("write DOGS.TXT x")
        tabs(v, "cat h", "cat hello.txt ")
        tabs(v, "cat d", "cat DO")                  # DOCS/ and DOGS.TXT
        tabs(v, "cat doc", "cat DOCS/")
        tabs(v, "cat nosuch", "cat nosuch")
        tabs(v, "cat nosuch/h", "cat nosuch/h")
        tabs(v, "cat hello.txt/h", "cat hello.txt/h")
        tabs(v, "cat docs/o", "cat docs/OLD")
        tabs(v, "cat docs/old.", "cat docs/OLD.TXT ")
        tabs(v, "cat //docs/../h", "cat //docs/../hello.txt ")
        tabs(v, "cat docs/..", "cat docs/../")
        tabs(v, "cat a h", "cat a hello.txt ")
        tabs(v, "cat <h", "cat <hello.txt ")
        tabs(v, "echo a > h", "echo a > hello.txt ")
        tabs(v, "echo a >>h", "echo a >>hello.txt ")
        tabs(v, "echo a | wc h", "echo a | wc hello.txt ")
        tabs(v, "run wc h", "run wc hello.txt ")
        tabs(v, "> h", "> hello.txt ")
        tabs(v, "> h hell", "> h hello ")           # that's the command
        # Only directories make sense for these.
        for command in ("cd", "ls", "mkdir"):
            tabs(v, command + " d", command + " DOCS/")
            tabs(v, command + " docs/older", command + " docs/OLDER/")
            tabs(v, command + " h", command + " h")
        tabs(v, "ls > h", "ls > hello.txt ")
        # From another directory, one step after another.
        types(v, "cd d", "cd d")
        types(v, "\t", "cd DOCS/")
        types(v, "\t", "cd DOCS/OLD")
        types(v, "E\t", "cd DOCS/OLDER/")
        types(v, "\t", "cd DOCS/OLDER/")            # nothing in it
        assert v.cmd("") == ""
        tabs(v, "cat h", "cat h")
        tabs(v, "cat ../old.", "cat ../OLD.TXT ")
        tabs(v, "cat /h", "cat /hello.txt ")


def test_text_after_the_cursor_is_kept(image):
    with VM(image) as v:
        def between(before, after, *want):
            types(v, before + after, before + after)
            types(v, LEFT * len(after), before, after)
            types(v, "\t", *want)
            abandon(v)

        between("cat he", "x", "cat hello.txt ", "x")
        between("cat he", " lorem.txt", "cat hello.txt ", "lorem.txt")
        between("cat he", "|wc", "cat hello.txt ", "|wc")
        between("cat bi", "/wc.elf", "cat bin/", "wc.elf")
        between("cat 'he", "' x", "cat 'hello.txt' ", "x")
        between("hell", " | wc", "hello ", "| wc")
        between("cat no", " | wc", "cat no", " | wc")
        types(v, "cat e | wc" + LEFT * 6 + "h", "cat h", "e | wc")
        types(v, "\t", "cat hello.txt ", "e | wc")
        types(v, "\x1b[3~", "cat hello.txt ", " | wc")
        assert "1 lines" in v.cmd("")


def test_names_with_other_letters(image):
    names = ["\u00c4rger \u00fcber \u00d6l.txt", "\u00e4rgere.txt", "\u0416\u0443\u043a",
             "\u0436\u0443\u043a\u0438", "123456789\u20ac", "123456789\u20a4",
             "\u65e5\u672c.txt"]

    def setup(v):
        for name in names:
            v.put("/" + name, name.encode())
        v.mtools("mmd", "::/\u00c9t\u00e9")
        v.mtools("mcopy", "::/bin/hello.elf", v.dir + "/hello")
        v.mtools("mcopy", v.dir + "/hello", "::/bin/\u00c4HM.elf")

    with VM(image, setup=setup) as v:
        tabs(v, "cat \u00e4", "cat \u00c4rger")
        types(v, "cat \u00c4RGER\u0020", "cat \u00c4RGER ")
        abandon(v)
        types(v, "cat '\u00e4RGER ", "cat '\u00e4RGER ")
        types(v, "\t", "cat '\u00c4rger \u00fcber \u00d6l.txt' ")
        assert v.cmd("") == utf8(names[0])
        types(v, "cat \u0416", "cat \u0416")
        types(v, "\t", "cat \u0416\u0443\u043a")
        assert choices(v) == ["\u0416\u0443\u043a   \u0436\u0443\u043a\u0438"]
        types(v, "\u0418\t", "cat \u0436\u0443\u043a\u0438 ")
        assert v.cmd("") == utf8(names[3])
        # These two have even their first two bytes in common.
        types(v, "echo 1", "echo 1")
        types(v, "\t", "echo 123456789")
        rows = choices(v)
        assert rows == ["123456789\u20ac  123456789\u20a4"], rows
        types(v, "\u20a4\t", "echo 123456789\u20a4 ")
        assert v.cmd("") == utf8("123456789\u20a4\n")
        tabs(v, "cd \u00e9T", "cd \u00c9t\u00e9/")
        tabs(v, "cat _", "cat __.TXT ")
        # A program's name, and in the middle of a line.
        types(v, "\u00e4h \u00f6\u00f6" + LEFT * 3, "\u00e4h", " \u00f6\u00f6")
        types(v, "\t", "\u00e4hm ", "\u00f6\u00f6")
        assert v.cmd("") == "Hello from ring 3!\n"
        # A name goes on the line in one piece, or not at all.
        name = "123456789\u20a4"
        v.cmd(utf8("rm 123456789\u20ac"))
        for more, added in ((0, name + " "), (1, name), (2, name[:-1])):
            start = "echo " + "x" * (236 + more) + " "
            assert len((start + name + " ").encode()) == 255 + more
            types(v, start + name[:-1], start + name[:-1])
            types(v, "\t", start + added)
            v.send(name[-1].encode())               # nor by typing it
            time.sleep(QUIET)
            assert line(v) == (start + added, "")
            assert "line too long" in v.cmd("")


def test_the_choices(image):
    with VM(image) as v:
        for name in ("DOCS", "DOCS/SUB"):
            v.cmd("mkdir " + name)
        for name in ("DOGS.TXT", "DOCS/A", "DOCS/ABC"):
            v.cmd(f"write {name} x")
        types(v, "cat do x" + LEFT * 2, "cat do", " x")
        types(v, "\t", "cat do", " x")              # it doesn't say yet
        assert choices(v) == ["DOCS/     DOGS.TXT"]
        assert choices(v) == ["DOCS/     DOGS.TXT"]
        types(v, "g\t", "cat DOGS.TXT ", "x")
        abandon(v)

        types(v, "cat d", "cat d")
        types(v, "\t", "cat DO")                    # as far as it goes
        assert choices(v) == ["DOCS/     DOGS.TXT"]
        abandon(v)

        # Only a Tab right after another one shows them.
        types(v, "cat docs/", "cat docs/")
        types(v, "\t", "cat docs/")
        assert choices(v) == ["SUB/  A     ABC"]
        types(v, "a", "cat docs/a")
        types(v, "\t", "cat docs/a")
        assert choices(v) == ["A    ABC"]
        types(v, "\x7f", "cat docs/")
        types(v, "\t", "cat docs/")
        types(v, "x" + LEFT, "cat docs/", "x")
        types(v, "\t", "cat docs/", "x")
        assert choices(v) == ["SUB/  A     ABC"]
        # They are looked up each time.
        abandon(v)
        v.cmd("test/lines.elf > DOCS/AB &")
        types(v, "cat docs/", "cat docs/")
        types(v, "\t", "cat docs/")
        assert choices(v) == ["SUB/  A     ABC"]
        abandon(v)
        v.cmd("kill 2")
        types(v, "cat docs/", "cat docs/")
        types(v, "\t", "cat docs/")
        assert choices(v) == ["SUB/  A     ABC   AB"]


def many_files(v):
    v.mtools("mmd", "::/D")
    names = [f"F{i:07}.TXT" for i in range(400)]
    for name in names:
        open(f"{v.dir}/{name}", "w").close()
    v.mtools("mcopy", *(f"{v.dir}/{name}" for name in names), "::/D")


def test_very_many_choices(image):
    with VM(image, setup=many_files) as v:
        types(v, "cat d/", "cat d/")
        types(v, "\t", "cat d/F0000")
        rows = choices(v)
        assert rows.pop() == "and 320 more"
        assert " ".join(rows).split() == [f"F{i:07}.TXT" for i in range(80)]
        assert len(rows) == 16 and max(map(len, rows)) <= 79
        # Two quick ones, the second while the first is still searching.
        types(v, "2", "cat d/F00002")
        types(v, "\x7f", "cat d/F0000")
        v.send("\t")
        time.sleep(0.15)
        assert len(choices(v)) == 17
        v.mark = len(v.out)
        # More of them don't look like a paste.
        v.send("\t")
        time.sleep(0.1)
        v.send("\t\t")
        for _ in range(3):
            v.expect(" more", 40)
        time.sleep(QUIET)
        assert line(v) == ("cat d/F0000", "")
        types(v, "299\t", "cat d/F0000299.TXT ")
        assert [r for r in v.screen() if r][-1] == "octo:/> cat d/F0000299.TXT"


def test_very_many_choices_with_letters(image):
    """As many as in ASCII, though they are twice as long."""
    names = [f"\u0444\u0430\u0439\u043b \u0441 \u0434\u043b\u0438\u043d\u043d\u044b\u043c \u0438\u043c\u0435\u043d\u0435\u043c {i:02}" for i in range(60)]

    def setup(v):
        v.mtools("mmd", "::/D")
        for name in names:
            open(f"{v.dir}/{name}", "w").close()
        v.mtools("mcopy", *(f"{v.dir}/{name}" for name in names), "::/D")

    with VM(image, setup=setup) as v:
        types(v, "cat d/", "cat d/")
        types(v, "\t", "cat 'd/" + names[0][:-2])
        rows = choices(v)
        assert rows == ["  ".join(names[i:i + 3]) for i in range(0, 48, 3)] + \
            ["and 12 more"], rows


def test_typing_on_during_a_search(image):
    """The line is completed first, and never run as it was before."""
    with VM(image, setup=many_files) as v:
        for i in range(5):
            types(v, "echo d/f0000399", "echo d/f0000399")
            v.send("\t")
            time.sleep(0.15 + i / 50)
            assert v.cmd("x y") == "d/F0000399.TXT x y\n"


# ---- names that need quotes -------------------------------------------------

ODD = {b"Q1      ": b"MY DIR  ", b"Q2      ": b"IT'S A  ",
       b"Q3      ": b"'TIS    ", b"Q4      ": b"Y&Z     ",
       b"Q5      ": b"P|Q     ", b"Q6      ": b"S'\"T V  ",
       b"Q7      ": b"U/V     ", b"Q8      ": b"W\x8e      ",
       b"Q9      ": b"AT&     ", b"QA      ": b"MY DOG  "}


def odd_names(v):
    v.mtools("mmd", "::/Q1")
    for name in ODD:
        name = name.decode().strip()
        if name != "Q1":
            v.put("/" + name, name.encode())
    v.put("/Q1/QB", b"QB")
    v.put("/Q1/PLAIN.TXT", b"plain")
    rename(v, {old + b"   ": new + b"   " for old, new in ODD.items()} |
           {b"QB         ": b"A B     T X"})


def test_names_that_need_quotes(image):
    with VM(image, setup=odd_names) as v:
        def runs(command, typed, name, contents):
            """The completed line must mean exactly that name."""
            types(v, f"{command} {typed}", f"{command} {typed}")
            types(v, "\t", f"{command} {name} ")
            assert v.cmd("") == utf8(contents) + "\n", name

        runs("echo", "it", '"IT\'S A"', "IT'S A")
        runs("echo", "y", "'Y&Z'", "Y&Z")
        runs("echo", "at", "'AT&'", "AT&")          # or it would mean &
        runs("echo", "p", "'P|Q'", "P|Q")
        runs("echo", '"y', '"Y&Z"', "Y&Z")
        runs("echo", '"it', '"IT\'S A"', "IT'S A")
        runs("echo", "'it", '"IT\'S A"', "IT'S A")
        runs("echo", "'h", "'hello.txt'", "hello.txt")
        runs("echo", "'he'l", "'hello.txt'", "hello.txt")
        runs("echo", "'hello.txt'", "'hello.txt'", "hello.txt")
        runs("echo", "\"'t", '"\'TIS"', "'TIS")
        # A quote that was typed is not part of a name.
        tabs(v, "echo 't", "echo 'test'/")
        types(v, "echo p x" + LEFT * 2, "echo p", " x")
        types(v, "\t", "echo 'P|Q' ", "x")          # still only one space
        abandon(v)
        # The other kind of quotes takes the place of both.
        types(v, "echo 'it' x" + LEFT * 3, "echo 'it", "' x")
        types(v, "\t", 'echo "IT\'S A" ', "x")
        abandon(v)
        # What can't be typed has another name here.
        runs("echo", "u", "U:2fV", "U:2fV")
        assert v.cmd("cat u:2fv") == "Q7"
        runs("echo", "w", "W\u00c4", "W\u00c4")
        assert v.cmd(utf8("cat w\u00e4")) == "Q8"
        # A name that can't be put in quotes is not offered.
        tabs(v, "echo s", "echo s")

        # A directory leaves the line ready to run, and to go on.
        types(v, "cat m", "cat m")
        types(v, "\t", "cat 'MY D")
        assert choices(v) == ["MY DIR/  MY DOG"]
        types(v, "i\t", "cat 'MY DIR'/")
        types(v, "p\t", "cat 'MY DIR/PLAIN.TXT' ")
        assert v.cmd("") == "plain"
        types(v, "cat 'my dir'/a", "cat 'my dir'/a")
        types(v, "\t", "cat 'my dir/A B.T X' ")
        assert v.cmd("") == "QB"
        types(v, "cd 'my di", "cd 'my di")
        types(v, "\t", "cd 'MY DIR'/")
        assert v.cmd("") == ""
        types(v, "echo new > '/my d", "echo new > '/my d")
        types(v, "i\t", "echo new > '/MY DIR'/")
        types(v, "p\t", "echo new > '/MY DIR/PLAIN.TXT' ")
        assert v.cmd("") == ""
        assert v.cmd("cat plain.txt") == "new\n"

        # The same for run and write.
        v.cmd("cd /")
        tabs(v, "run ./m", "run './MY D")
        tabs(v, "run ./y", "run './Y&Z' ")
        tabs(v, "write /it", 'write "/IT\'S A" ')
        tabs(v, "write '/my dir'/p", "write '/my dir/PLAIN.TXT' ")
        for typed, name in (("/y", "/Y&Z"), ("'/my do", "/MY DOG")):
            types(v, "write " + typed, "write " + typed)
            types(v, "\t", f"write '{name}' ")
            assert v.cmd(f"| 'text' {name}") == "ok\n"
            assert v.cmd(f"cat '{name}'") == f"| 'text' {name}\n"
        types(v, "write \"my di", "write \"my di")
        types(v, "\t", 'write "MY DIR"/')
        assert v.cmd("New file hello") == "ok\n"     # "MY DIR"/New
        assert v.cmd("cat 'my dir/new'") == "file hello\n"
        tabs(v, "write a b /h", "write a b /h")     # that is only text
        tabs(v, "write 'a b' /h", "write 'a b' /h")
        tabs(v, "echo > a write /h", "echo > a write /hello.txt ")


def test_the_quote_after_the_cursor(image):
    """It changes with the one before the name, however many Tabs it takes."""
    with VM(image) as v:
        for name in ("It's A.txt", "It's B.txt"):
            assert v.cmd(f'write "{name}" text') == "ok\n"
        for typed, after, first, more, name in (
                ("'it", "'", '"It\'s ', "a", '"It\'s A.txt"'),
                ("'it", "' x", '"It\'s ', "b", '"It\'s B.txt"'),
                ('"it', '"', '"It\'s ', "a", '"It\'s A.txt"'),
                ("'it", "", '"It\'s ', "a", '"It\'s A.txt"')):
            types(v, "cat " + typed + after, "cat " + typed + after)
            types(v, LEFT * len(after), "cat " + typed, after)
            types(v, "\t", "cat " + first, after and first[0] + after[1:])
            types(v, more, "cat " + first + more, after and first[0] + after[1:])
            types(v, "\t", f"cat {name} ", after[2:])
            if after[2:]:
                abandon(v)
            else:
                assert v.cmd("") == "text\n"


# ---- limits and trouble -----------------------------------------------------

def test_lines_that_get_too_long(image):
    with VM(image) as v:
        v.send("echo " + "x" * 300 + "~")
        v.wait_for(lambda: len(line(v)[0]) > 100)
        time.sleep(QUIET)
        most = len(line(v)[0])                      # LINE_MAX - 1
        abandon(v)

        spare = most - len("echo  hello.txt ")
        for more, added in ((0, "hello.txt "), (1, "hello.txt"), (2, "he")):
            start = "echo " + "x" * (spare + more) + " "
            types(v, start + "he", start + "he")
            types(v, "\t", start + added)
            assert v.cmd("") == start[5:] + added.strip() + "\n"

        # A line that lost its end is still not run.
        v.send("echo Hello.Txt" + "x" * 300 + HOME + "\x1b[C" * 14)
        v.wait_for(lambda: line(v)[0] == "echo Hello.Txt")
        types(v, "\t", "echo hello.txt", "x" * (most - 14))
        assert "line too long: not run" in v.cmd("")

        # Nor does it make a path that is too long to be used.
        for n in (100, 118, 119, 120):
            start = "echo x > " + "./" * n + "he"
            types(v, start, start)
            v.send("\t")
            time.sleep(QUIET)
            if line(v)[0] != start:
                assert v.cmd("") == ""
                assert v.cmd("cat hello.txt") == "x\n"
            abandon(v)


def silent(v, start):
    """Two Tabs that do nothing at all."""
    types(v, start, start)
    types(v, "\t", start)
    types(v, "\t", start)
    abandon(v)


def test_without_a_filesystem(image):
    with VM(image, setup=no_filesystem) as v:
        for start in ("cat ", "cat h", "cat bin/", "cat ..", "cd /", "run h"):
            silent(v, start)
        tabs(v, "upt", "uptime ")


def test_damaged_directories(image):
    """One that starts nowhere, one that can't be read to its end, and one
    that goes round in circles."""
    def cluster_of(v, name83):
        with open(v.img, "rb") as f:
            f.seek(FAT_OFFSET + dirent_offset(v, name83) + 26)
            return struct.unpack("<H", f.read(2))[0]

    def setup(v):
        names = [f"F{i}" for i in range(100)]
        for name in names:
            open(f"{v.dir}/{name}", "w").close()
        for d in ("NOWHERE", "HALF", "CIRCLE"):
            v.mtools("mmd", "::/" + d)
            v.mtools("mcopy", *(f"{v.dir}/{name}" for name in names),
                     "::/" + d)
        v.poke(dirent_offset(v, b"NOWHERE    ") + 26, b"\xf0\xff")
        fat, _, data, size = layout(v)
        half = cluster_of(v, b"HALF       ")
        circle = cluster_of(v, b"CIRCLE     ")
        with open(v.img, "rb") as f:
            f.seek(FAT_OFFSET + fat + 2 * half)
            second, = struct.unpack("<H", f.read(2))
        v.poke(fat + 2 * circle, struct.pack("<H", circle))
        bad = FAT_OFFSET + data + (second - 2) * size
        with open(v.dir + "/rules", "w") as f:
            f.write(f'[inject-error]\nevent = "read_aio"\nerrno = "5"\n'
                    f'sector = "{bad // 512}"\n')

    with VM(image, setup=setup, drive=FAULTY) as v:
        silent(v, "cat nowhere/")
        silent(v, "cat half/f5")            # F5 to F59 are in the first half
        assert "read error" in v.cmd("ls half")

        # Other programs run on during a long search, and Ctrl-C ends it.
        v.cmd("ticker &")
        types(v, "cat circle/f5", "cat circle/f5")
        before = len(v.out)
        v.send("\t")
        v.wait_for(lambda: b"tick" in v.out[before:], 5)
        time.sleep(0.5)
        assert b"\r\n" not in v.out[before:], v.tail()
        v.send(CTRL_C)
        v.expect("^C", 2)
        v.expect(PROMPT)
        v.send("echo fine\r")
        v.expect("\nfine\r\n")


# ---- pasted text ------------------------------------------------------------

def test_a_paste_is_not_completed(image):
    with VM(image) as v:
        # In a terminal that marks what is pasted,
        types(v, PASTE + "cat he\t", "cat he ")
        time.sleep(QUIET)                           # it can come in pieces
        types(v, "x\t", "cat he x ")
        types(v, "\t" + PASTED, "cat he x  ")
        types(v, "he", "cat he x  he")
        types(v, "\t", "cat he x  hello.txt ")      # and this is a key again
        abandon(v)
        # over more than one line,
        v.mark = len(v.out)
        v.send(PASTE + "echo a\thell\recho b\thell\r\t" + PASTED)
        v.expect("\na hell\r\n")
        v.expect("\nb hell\r\n")
        v.wait_for(lambda: line(v) == (" ", ""))
        abandon(v)
        # and in one that doesn't.
        types(v, "cat he\tx", "cat he x")
        abandon(v)


def test_a_tab_that_is_typed_ahead(image):
    """It has waited, but it isn't from a paste."""
    with VM(image) as v:
        def ahead(send):
            v.mark = len(v.out)
            v.send("ticker\r")
            v.expect("[tick]")
            send()
            v.expect("ticker done")
            v.expect("octo:/> ")

        def serial():
            for key in "cat he\t\r":
                v.send(key)
                time.sleep(0.1)

        for send in (serial, lambda: v.keys(*"cat", "spc", *"he", "tab", "ret")):
            ahead(send)
            v.expect("Hello from the OctoOS filesystem!\r\n")
            v.expect("octo:/> ")
        ahead(lambda: v.send("echo a\thel\t\r"))     # but this one is
        v.expect("\na hel\r\n")


def test_a_program_that_takes_the_end_of_a_paste(image):
    with VM(image) as v:
        v.mark = len(v.out)
        v.send(PASTE + "greet\r" + PASTE + "Ann" + PASTED + "\r")
        v.expect("Hello, Ann!")             # these marks are not in the name
        v.expect(PROMPT)
        time.sleep(QUIET)
        types(v, "cat he", "cat he")
        types(v, "\t", "cat hello.txt ")
        abandon(v)

        v.send(PASTE + "edit NEW.TXT\r")
        v.wait_for(lambda: "^S" in v.screen()[23])
        v.send("a\tb" + PASTED)
        time.sleep(QUIET)
        v.send("c\x13")
        v.wait_for(lambda: "Saved" in v.screen()[22])
        v.mark = len(v.out)
        v.send("\x11")
        v.expect(PROMPT)
        time.sleep(QUIET)
        types(v, "cat ne", "cat ne")
        types(v, "\t", "cat NEW.TXT ")
        assert v.cmd("") == "a\tbc"

        v.send(PASTE + "more lorem.txt\r")
        v.expect("quit)")
        v.send(PASTED)
        time.sleep(QUIET)
        assert v.out.endswith(b"quit)")     # still waiting for a key
        v.send("q")
        v.expect(PROMPT)

        # Something typed ahead looks as if the paste goes on, but not for
        # long.
        v.send(PASTE + "head -n 1\rone" + PASTED + "\rcat h")
        v.wait_for(lambda: line(v) == ("cat h", ""))
        time.sleep(3)       # a second, even if the machine stands still a bit
        types(v, "e", "cat he")
        types(v, "\t", "cat hello.txt ")


def test_marks_for_a_paste_stay_out_of_sight(image):
    """The terminal is asked for them at the prompt and at no other time,
    and output has nothing extra in it, wherever the line ended."""
    on, off = "\x1b[?2004h", "\x1b[?2004l"
    with VM(image) as v:
        for n in (3, 66, 67, 68):       # with 67 it is as wide as the screen
            text = "x" * n
            start = len(v.out)
            assert v.cmd("echo " + text) == text + "\n"
            _, end = v.out[start:].decode().split(off)
            assert end.startswith(f"{'x' * (n == 67)}\r\n{text}\r\nocto"), end
        v.send("echo x")
        abandon(v)
        v.wait_for(lambda: v.out.endswith(on.encode()))
        marks = re.findall(r"\x1b\[\?2004[hl]", v.out.decode())
        assert marks == [on, off] * 5 + [on]
        assert not any("2004" in row for row in v.screen())


# ---- the keyboard and the screen --------------------------------------------

def test_the_tab_key_of_the_keyboard(image):
    with VM(image) as v:
        def shows(*rows):
            v.wait_for(lambda: [r for r in v.screen() if r][-len(rows):] ==
                       list(rows), 5)

        v.keys(*"cat", "spc", "h", "tab")
        shows("octo:/> cat hello.txt")
        v.keys("ret")
        shows("Hello from the OctoOS filesystem!", "octo:/>")
        v.keys(*"cd", "spc", "tab")
        time.sleep(QUIET)
        v.keys("tab")
        shows("octo:/> cd", "bin/   test/", "octo:/> cd")
        v.keys("t", "tab")
        shows("octo:/> cd test/")
        v.keys("ret")
        shows("octo:/> cd test/", "octo:/test>")


# ---- everything at random ---------------------------------------------------

class Model:
    """What Tab should do, worked out in another way than in the shell.
    dirs: {path: [(name, is_dir)]}, as ls shows them."""

    WORD = re.compile(r"""(?:'[^']*(?:'|$)|"[^"]*(?:"|$))?[^ |<>]*""")
    WRITTEN = re.compile(r"""(?:'[^']*(?:'|$)|"[^"]*(?:"|$))?[^ ]*""")

    def __init__(self, dirs, builtins):
        self.dirs, self.builtins = dirs, builtins

    def files(self, path, cwd):
        """The directory a path leads to, or None."""
        at = [] if path.startswith("/") else cwd.split("/")[1:]
        at = [part for part in at if part]
        for part in path.split("/"):
            if part == "..":
                at = at[:-1]
            elif part not in ("", "."):
                at.append(part.upper())
            if "/" + "/".join(at) not in self.dirs:
                return None
        return self.dirs["/" + "/".join(at)]

    @staticmethod
    def value(word):
        """A word without its quotes."""
        return word[1:].replace(word[0], "", 1) if word[:1] in ("'", '"') \
            else word

    def split(self, text):
        """The word at the end of the text: (kind, start, its text)."""
        writes = re.match(r" *write ", text)    # | and so on are text there
        kind, i, stage = None, 0, []
        while True:
            while text[i:i + 1] == " ":
                i += 1
            end = (self.WRITTEN if writes else self.WORD).match(text, i).end()
            if end == len(text):
                break
            value = self.value(text[i:end])
            if kind != "redirect" and value:
                stage.append(value)
            kind = None
            i = end
            if text[i] == "|" and not writes:
                stage = ["|"]
                i += 1
            while text[i:i + 1] in ("<", ">") and not writes:
                kind = "redirect"
                i += 1
        piped = stage[:1] == ["|"]
        first = stage[piped:]
        if kind == "redirect":
            pass
        elif not first:
            kind = "piped" if piped else "command"
        elif first == ["run"]:
            kind = "run"
        elif writes and len(first) > 1:
            kind = "text"
        elif first[0] in ("cd", "ls", "mkdir") and not piped:
            kind = "dir"
        else:
            kind = "file"
        return kind, i, text[i:]

    @staticmethod
    def quoted(path, quote):
        """How to type a path, or None: the quotes come in two parts, as
        the last one is only for a complete name."""
        if not quote and not re.search(r"^['\"]|[ |<>&]", path):
            return "", path, ""
        for q in (quote, "'", '"'):
            if q and q not in path:
                return q, path, q
        return None

    def tab(self, before, after, cwd):
        """(before, after, None or the names to choose from)"""
        kind, start, word = self.split(before)
        same = before, after, None
        if kind == "text":
            return same
        quote = word[0] if word[:1] in ("'", '"') else ""
        if quote:
            word = self.value(word)
        slash = word.rfind("/") + 1
        where, typed = word[:slash], word[slash:]
        if kind in ("command", "piped", "run") and not slash and \
                typed[:1] != ".":
            names = [n[:-4].lower() for n, is_dir in self.dirs["/BIN"]
                     if not is_dir and n.upper().endswith(".ELF") and
                     "." not in n[:-4]]
            names = [n for n in names if kind == "run" or
                     n not in self.builtins + ["run"]]
            if kind == "command":
                names += self.builtins
            if kind != "run":
                names.append("run")
            names = [(n, False) for n in names]
        else:
            names = self.files(where, cwd)
            if names is None:
                return same
            names = [(n, d) for n, d in names if n not in (".", "..") and
                     (d or kind != "dir")]
            if typed == "..":
                names.append(("..", True))
        names = [(n, d) for n, d in names
                 if n.lower().startswith(typed.lower()) and "/" not in n and
                 self.quoted(where + n, quote)]
        if not names:
            return same
        if len(names) == 1:
            name, is_dir = names[0]
            q, path, end = self.quoted(where + name, quote)
            for c in end + ("/" if is_dir else " "):
                path += c
                if c == end and after[:1] == quote:
                    c = quote           # the other kind
                after = after.removeprefix(c)       # it was there already
            return before[:start] + q + path, after, None
        common = os.path.commonprefix([n.lower() for n, _ in names])
        if common == typed.lower():
            return before, after, [n + "/" * d for n, d in names]
        q, path, _ = self.quoted(where + names[0][0][:len(common)], quote)
        if quote and after[:1] == quote:
            after = q + after[1:]       # the other kind here, too
        return before[:start] + q + path, after, None

    @staticmethod
    def columns(names):
        """How a list is laid out on the screen."""
        width = max(map(len, names)) + 2
        n = max(1, 80 // width)
        rows, height = [], 0
        for i in range(0, len(names), n):
            height += (len(names[i]) + 79) // 80
            if height > 16:
                return rows + [f"and {len(names) - i} more"]
            rows.append("".join(name.ljust(width)
                                for name in names[i:i + n]).rstrip())
        return rows


def random_lines(image, seed):
    """Random directories and lines, compared with the model above."""
    rng = random.Random(seed)

    def name83():
        def part(most):
            return "".join(rng.choices("AAABBC1&-' ", k=rng.randint(1, most)))
        base, ext = part(rng.choice((2, 8))), rng.choice(("", part(3)))
        if base != base.strip() or ext != ext.strip():
            return name83()
        return (base.ljust(8) + ext.ljust(3)).encode()

    def setup(v):
        patches, dirs = {}, ["", "/bin"]
        for d in dirs:
            here = {name83() for _ in range(rng.randint(6, 10))}
            here |= {name[:7] + b"XY"[i:i + 1] + name[8:]   # some are alike
                     for name in sorted(here)[:3] if name[6:7] != b" "
                     for i in range(2)}
            for new in sorted(here):
                old = f"Z{len(patches):07}"
                patches[f"{old}   ".encode()] = new
                if rng.random() < 0.35 and len(dirs) < 9 and d != "/bin":
                    v.mtools("mmd", f"::{d}/{old}")
                    dirs.append(f"{d}/{old}")
                else:
                    v.put(f"{d}/{old}", b"x")
        dirs.append("/A long dir's name")
        v.mtools("mmd", "::" + dirs[-1])
        for name in ("Aaa long name.text", "Aaa long Name2.text",
                     "abc & def's.b.c", "x" * 90, "x" * 89 + "y"):
            v.put(f"{dirs[-1]}/{name}", b"x")
            v.put(f"/{name}", b"x")
        # mtools leaves out the long name of some, with an E for a euro.
        for name in ("\u00c4b\u00df\u20ac", "\u00e4B\u00df 2", "a\u0416\u0436", "A\u0436\u0416b",
                     "b\u20ac\u20ac" * 25, "b \u20acB"):
            v.put("/" + name, b"x")
            v.put(f"{dirs[-1]}/{name}", b"x")
        v.mtools("mmd", "::/a\u00e9 dir", "::/a\u00e9 dir/\u00c9\u20ac")
        v.put("/a\u00e9 dir/a\u00c9", b"x")
        for name in ("AB", "ABBA", "CAT", "ab abba & Company", "abbaabbaabba",
                     "a.b", "C 'n b", "a\u00c4b", "a\u00e4C"):
            v.put(f"/bin/{name}.elf", b"x")
        rename(v, patches)

    with VM(image, setup=setup) as v:
        tree, todo = {}, ["/"]
        while todo:
            path = todo.pop()
            out = v.cmd(utf8(f'ls "{path}"' if "'" in path else
                             f"ls '{path}'")).encode("latin1").decode()
            tree[path.upper()] = [
                (m[1], m[2] == "<DIR>") for m in
                re.finditer(r"^(.*?)  (<DIR>|\d+ bytes)$", out, re.M)]
            assert tree[path.upper()], (path, out)
            for name, is_dir in tree[path.upper()]:
                if is_dir and name not in (".", ".."):
                    todo.append(path.rstrip("/") + "/" + name)
        assert len(tree) > 8
        with open(os.path.join(os.path.dirname(__file__), "..", "kernel",
                               "shell.c")) as f:
            builtins = re.findall(r'^    { "(\w+)", ', f.read(), re.M)
        some, others = v.cmd("help").split("Anything else")[0].split(
            "These need no arguments:")
        assert sorted(re.findall(r"^  (\w+) ", some, re.M) +
                      others.split()) == sorted(builtins + ["run"])
        model = Model(tree, builtins)

        def a_path(cwd):
            """The beginning of a path that may exist, in any case."""
            path = rng.choice(("", "", "", "./", "/", "../"))
            for _ in range(rng.randint(0, 2)):
                names = model.files(path, cwd) or []
                names = [n for n, d in names if d]
                if names:
                    path += rng.choice(names) + "/"
            names = [n for n, _ in model.files(path, cwd) or []] + ["zz"]
            name = rng.choice(names)
            path += name[:rng.choice((0, 1, 2, 3, len(name) - 1, len(name)))]
            return "".join(rng.choice((c, c.lower())) for c in path)

        cwd, seen = "/", {"same": 0, "one": 0, "more": 0, "list": 0, "ran": 0}
        for i in range(200):
            if i >= 60 and all(seen.values()):
                break
            if rng.random() < 0.1:
                cwd = rng.choice(sorted(tree))
                assert v.cmd(utf8(f'cd "{cwd}"' if "'" in cwd
                                  else f"cd '{cwd}'")) == ""
            before = rng.choice((
                *["echo "] * 5, "echo  a ", "echo 'a b' ", "echo 'a|b' ",
                "echo x > ", "echo 'a b'>>", "wc <", "cat a | wc ", "> x ",
                "cat ", "cd ", "ls ", "run ", "run wc ", "write ",
                " write a ", "echo a | ", "echo & b|", "", ""))
            echo = re.fullmatch("echo +(a|'.*')? ?", before)
            word = a_path(cwd)
            if rng.random() < 0.3:
                quote = rng.choice("'\"")
                i = rng.randint(0, len(word))
                word = quote + (word if rng.random() < 0.6 else
                                word[:i] + quote + word[i:])
            if before.endswith(("| ", "|", "run ")) or not before:
                word = rng.choice((word, rng.choice(
                    ("", "a", "AB", "h", "he", "c", "ca", "run", "r", "E",
                     "a\u00e4", "A\u00c4"))))
            before += word
            after = rng.choice((*[""] * 7, " x", "/", "' ", "| wc", "b"))
            if len(before + after) > 130:
                continue
            v.send((before + after).encode())
            types(v, LEFT * len(after), before, after.rstrip())

            complete = several = False
            for _ in range(rng.randint(1, 3)):
                old, again = before, several
                before, after, names = model.tab(before, after, cwd)
                try:
                    if names:
                        seen["list"] += 1
                        if not again:           # the last Tab got this far
                            types(v, "\t", before, after.rstrip())
                        rows = choices(v)
                        assert rows == model.columns(names), rows
                        break
                    types(v, "\t", before, after.rstrip())
                except AssertionError as e:
                    raise AssertionError(f"in {cwd}: {old!r} {after!r} "
                                         f"{names}: {e}") from None
                complete = before != old and before[-1] in " /"
                several = before != old and not complete
                seen["same" if before == old else
                     "one" if complete else "more"] += 1
                if before == old or complete and rng.random() < 0.6:
                    break

            if complete and echo and not after:
                # It means what the model says that it completed.
                seen["ran"] += 1
                words = [m[0] for m in Model.WORD.finditer(before) if m[0]]
                want = " ".join(map(Model.value, words[1:]))
                got = v.cmd("").encode("latin1").decode()
                assert got == want + "\n", (before, got, want)
            else:
                abandon(v)
        assert all(seen.values()), seen


def test_random_lines(image):
    random_lines(image, 1)


def test_more_random_lines(image):
    random_lines(image, 4)
