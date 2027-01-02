"""The documented everyday behaviour, over serial and on the VGA screen."""

import re

from octo import PROMPT, ROOT, VM, the_users_disk


def test_files_persist_across_reboot(image):
    with VM(image) as v:
        v.cmd("mkdir docs")
        assert v.cmd("write docs/note.txt saved to disk for real") == "ok\n"
        assert v.cmd("cat docs/note.txt") == "saved to disk for real\n"
        assert v.cmd("run bin/cp.elf docs/note.txt note2.txt") == \
            "23 bytes copied\n"
        v.poweroff()
        v.start()
        assert v.cmd("cat note2.txt") == "saved to disk for real\n"
        for path in ("note2.txt", "docs/note.txt", "docs"):
            assert v.cmd("rm " + path) == ""
        assert "docs" not in v.cmd("ls")
        v.poweroff()
        clean, report = v.fsck()
        assert clean, report


def test_the_first_lines_of_the_readme(image):
    """They say what comes out on a new disk. How much memory is free depends
    on more than that."""
    text = (ROOT / "README.md").read_text()
    text = text[text.index("octo:/> mkdir docs"):]
    lines = re.findall(r"^octo:/> (.*)\n((?:(?!octo:).*\n)*)",
                       text[:text.index("```")], re.M)
    assert len(lines) == 9, lines

    def steady(says):
        return re.sub(r"free frames: \d+ \(\d+ KiB\)", "free", says)

    with VM(image, setup=the_users_disk) as v:
        for line, says in lines:
            assert steady(v.cmd(line)) == steady(says), line


def test_programs(image):
    with VM(image) as v:
        assert v.cmd("run bin/hello.elf") == "Hello from ring 3!\n"
        assert v.cmd("run bin/wc.elf lorem.txt") == \
            "700 lines, 7700 words, 38392 bytes\n"
        v.send("run bin/greet.elf\r")
        v.expect("What is your name? ")
        v.send("Octavia\r")
        v.expect("Hello, Octavia!")
        assert "hello.txt is not a program" in v.cmd("run hello.txt")


def test_help_fits_on_the_screen(image):
    """On 24 rows, with the prompt below it."""
    with VM(image) as v:
        v.cmd("clear")
        out = v.cmd("help")
        s = v.screen()
        assert s[0] == "octo:/> help" and s[1] + "\n" in out, s
        assert s[23:] == ["octo:/>", ""], s
        assert "'desktop' starts windows" in s[1]
        for word in ("run", "shutdown", "edit", "blocks", "fetch", "serve",
                     "basic", "cp"):
            assert f" {word} " in out.replace("\n", " "), word


def test_words_that_are_no_commands(image):
    """What is typed leads somewhere."""
    def setup(v):
        v.put("/letter.txt", b"Dear Ada\n")
        v.put("/two words.txt", b"print me\n")
        v.put("/picture.bmp", b"BM" + bytes(1000))
        v.put("/empty", b"")

    with VM(image, setup=setup) as v:
        whole = v.cmd("help")
        for line in "help ls", "help   ls ":
            assert v.cmd(line) == "  ls [-l] [path]         list a " \
                "directory, with -l also the times\n"
        assert v.cmd("help ls") in whole
        assert v.cmd("help uptime") == "  uptime                 time since " \
            "boot\n"
        assert v.cmd("help me") == whole
        # A text, and how it is read.
        for name in "letter.txt", "./letter.txt", "'two words.txt'", "empty":
            said = v.cmd(name)
            path = name.strip("'")
            assert said.startswith(f"{path} is not a program. "), said
            way, = re.findall('To read it: (more ".*")\n', said)
            assert "print me" in v.cmd(way) or "Dear Ada" in v.cmd(way) or \
                path == "empty"
        # Anything else isn't for reading.
        assert v.cmd("picture.bmp") == "picture.bmp is not a program\n"


def test_background_program_interleaves(image):
    with VM(image) as v:
        v.cmd("run bin/ticker.elf &")
        assert "ticker.elf" in v.cmd("ps")
        assert v.cmd("echo still here").endswith("still here\n")
        v.expect("ticker done")
        v.prompt_until(lambda: b"exited (0)" in v.out)


def test_background_program_stays_in_its_directory(image):
    """It opens the files that were meant when it was started, wherever the
    shell has gone since."""
    with VM(image) as v:
        v.cmd("mkdir docs")
        v.cmd("write docs/hello.txt other")
        v.cmd("write docs/copy.txt mine")
        v.mark = len(v.out)
        v.send("cp hello.txt copy.txt &\rcd docs\r")
        v.expect("34 bytes copied")
        # Before either one the shell may show its prompt again.
        v.send("cat /docs/copy.txt\r")
        v.expect("copy.txt\x1b[?2004l\r\nmine\r\n")
        v.send("cat /copy.txt\r")
        v.expect("copy.txt\x1b[?2004l\r\nHello from the OctoOS filesystem!\r\n")
        v.expect(PROMPT)
        assert v.cmd("cp hello.txt copy.txt") == "6 bytes copied\n"
        assert v.cmd("cat copy.txt") == "other\n"


def test_a_directory_in_use_stays(image):
    """A program couldn't find it under another name."""
    with VM(image) as v:
        for line in ("mkdir a", "mkdir a/b", "mkdir other", "cd a/b",
                     "/test/spin.elf &", "cd /"):
            v.cmd(line)
        for line in ("rm a/b", "mv a/b c", "mv a/b other", "mv a c",
                     "mv A/B x"):
            assert "a running program works in it" in v.cmd(line), line
        assert v.cmd("mv other c") == ""
        assert v.cmd("rm c") == ""
        v.cmd("kill 2")
        assert v.cmd("mv a/b c") == ""

        # Nor could what it writes be saved there.
        v.cmd("test/spin.elf > c/out.txt &")
        for line in ("rm c", "mv c a", "mv c d"):
            assert "still being written" in v.cmd(line), line
        assert v.cmd("mv a d") == ""
        v.cmd("kill 3")
        assert "still being written" in v.cmd("mv c d > c/out.txt")
        assert v.cmd("mv c d") == ""
        assert "out.txt" in v.cmd("ls d/c")
        assert v.cmd("rm d/c/out.txt") == v.cmd("rm d/c") == v.cmd("rm d") == ""
        v.poweroff()
        assert v.fsck()[0]


def test_nothing_leaks(image):
    def usage(v):
        return v.cmd("ps").split("free frames")[1], v.cmd("heap")

    with VM(image) as v:
        before = usage(v)
        for _ in range(12):
            v.cmd("run bin/wc.elf lorem.txt")
            v.cmd("run test/crash.elf n")
            v.cmd("run hello.txt")
        assert usage(v) == before


def test_keyboard_and_screen(image):
    with VM(image) as v:
        v.keys(*"echo", "spc", "shift-h", "i", "ret")
        v.expect("octo:/> ")
        assert "Hi" in v.screen()
        v.keys("up", "ret")
        v.expect("octo:/> ")
        assert v.screen().count("Hi") == 2

        def cursor():
            """The position the VGA has for it, as (row, column)."""
            return divmod(v.cursor_register(0x0E) << 8 |
                          v.cursor_register(0x0F), 80)

        def after_prompt():
            row = max(i for i, line in enumerate(v.screen()) if line)
            return row, len("octo:/> ")

        v.wait_for(lambda: cursor() == after_prompt())
        v.cmd("cat lorem.txt")              # scrolls
        v.wait_for(lambda: cursor() == after_prompt())
        assert v.screen()[23] == \
            "line 700 of a file big enough to span several clusters"
