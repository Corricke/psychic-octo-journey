"""Pipes, redirection, job control and line editing."""

import random
import re
import time

from octo import VM

CTRL_C = "\x03"


def test_redirection(image):
    with VM(image) as v:
        v.cmd("echo one > a.txt")
        v.cmd("echo two >> a.txt")
        assert v.cmd("cat a.txt") == "one\ntwo\n"
        v.cmd("echo three>a.txt")
        assert v.cmd("cat a.txt") == "three\n"
        v.cmd("ls > list.txt")
        assert "hello.txt  34 bytes" in v.cmd("cat list.txt")
        assert v.cmd("run bin/cp.elf lorem.txt copy.txt > log.txt") == ""
        assert v.cmd("cat log.txt") == "38392 bytes copied\n"
        v.cmd("cat lorem.txt >> copy.txt")
        v.poweroff()
        assert v.disk_file("/COPY.TXT") == v.disk_file("/LOREM.TXT") * 2
        assert v.fsck()[0]


def test_quotes_and_syntax_errors(image):
    with VM(image) as v:
        assert v.cmd("echo 'a | b > c' & d") == "a | b > c & d\n"
        assert v.cmd('echo "it\'s"  fine') == "it's  fine\n"
        assert v.cmd("echo don't") == "don't\n"
        assert v.cmd("echo 'end  '  ") == "end  \n"
        assert v.cmd("write w.txt a > b | 'c'") == "ok\n"
        assert v.cmd("cat w.txt") == "a > b | 'c'\n"
        for line in ("| echo", "echo a |", "echo a >", "echo 'a", "echo > a > b",
                     "&", "echo a | | b"):
            assert "syntax error" in v.cmd(line), line
        assert "does not read any input" in v.cmd("echo a | ls")
        assert "does not read any input" in v.cmd("ls < hello.txt")
        assert "unknown command: nosuch" in v.cmd("nosuch thing")
        assert "unknown command: nosuch" in v.cmd("echo a | nosuch")
        assert "no such file or directory: /gone.txt" in v.cmd("greet < gone.txt")


def test_a_file_name_that_is_quoted_in_part(image):
    """It is one word after < and >, as it is anywhere else."""
    with VM(image) as v:
        v.cmd("mkdir docs")
        assert v.cmd("echo one > 'docs'/a.txt") == ""
        assert v.cmd("wc < \"docs\"/a.txt") == "1 lines, 1 words, 4 bytes\n"
        assert v.cmd("echo two >'b'.txt&") == ""
        assert v.cmd("cat b.txt") == "two\n"
        assert "syntax error" in v.cmd("echo x > 'docs/b.txt")


def test_programs_run_by_name(image):
    with VM(image) as v:
        assert v.cmd("hello") == "Hello from ring 3!\n"
        assert v.cmd("bin/hello.elf") == "Hello from ring 3!\n"
        assert v.cmd("run hello") == "Hello from ring 3!\n"
        v.cmd("cd bin")
        assert v.cmd("wc /lorem.txt") == "700 lines, 7700 words, 38392 bytes\n"
        assert v.cmd("hello.elf") == "Hello from ring 3!\n"


def test_files_named_like_programs(image):
    with VM(image) as v:
        assert v.cmd("ls | wc > wc") == ""
        assert v.cmd("wc hello.txt") == "1 lines, 5 words, 34 bytes\n"
        assert v.cmd("run wc hello.txt") == "1 lines, 5 words, 34 bytes\n"
        assert v.cmd("./wc hello.txt") == "not a valid executable\n"
        assert v.cmd("cp bin/hello.elf mine") == \
            v.cmd("cp bin/hello.elf mine")
        assert v.cmd("mine") == "Hello from ring 3!\n"


def test_ctrl_c_stops_the_foreground_program(image):
    with VM(image) as v:
        for program in ("test/spin.elf", "greet"):  # busy, and asleep
            v.send(program + "\r")
            v.expect("spinning" if "spin" in program else "name? ")
            v.send(CTRL_C)
            v.expect("^C")
            v.expect("octo:/> ")
        v.send("test/spin.elf\r")
        v.expect("spinning")
        v.keys("ctrl-c")                            # from the PS/2 keyboard
        v.expect("octo:/> ")
        assert v.cmd("ps").count("\n") == 3         # header, shell, frames
        # At the prompt it abandons the line.
        v.send("echo no" + CTRL_C)
        v.expect("^C")
        v.expect("octo:/> ")
        assert v.cmd("echo yes") == "yes\n"


def test_kill_and_fg(image):
    with VM(image) as v:
        pid = v.cmd("test/spin.elf &").split("]")[0].strip("[")
        assert "ready" in v.cmd("ps")
        assert v.cmd("kill " + pid) == f"[{pid}] test/spin.elf killed\n"
        assert "no such process" in v.cmd("kill " + pid)
        assert "that is the shell" in v.cmd("kill 1")
        assert "no such process" in v.cmd("kill zero")

        # A background program can't take the shell's input...
        v.cmd("greet &")
        assert v.cmd("echo mine").endswith("mine\n")
        assert "blocked" in v.cmd("ps")
        # ...until it is brought to the front.
        v.send("fg\r")
        v.expect("\n")
        v.send("Ann\r")
        v.expect("Hello, Ann!")
        v.expect("octo:/> ")
        assert "no background program" in v.cmd("fg")


def test_line_editing(image):
    left, right, home, end = "\x1b[D", "\x1b[C", "\x1b[H", "\x1b[F"
    up, down, delete = "\x1b[A", "\x1b[B", "\x1b[3~"
    with VM(image) as v:
        assert v.cmd("echo hllo" + left * 3 + "e").endswith("hello\n")
        assert v.cmd("cho xy" + home + "e" + end + "z").endswith("xyz\n")
        assert v.cmd("echo abc" + left * 2 + delete + right + "\x7fd")\
            == "ad\n"
        assert v.cmd(up + up).endswith("xyz\n")
        assert v.cmd("echo " + up + down + "ok").endswith("ok\n")
        assert v.cmd("\x1b[15~\x1b[1;5C" + "echo keys").endswith("keys\n")
        assert v.cmd("echo cut\x1b[1;").endswith("cut\n")


def test_line_editing_across_the_screen_edge(image):
    with VM(image) as v:
        long = "echo " + "x" * 80
        v.send(long + "\x7f" * 80 + "short\r")
        v.expect("short\r\n")
        v.expect("octo:/> ")
        screen = [line for line in v.screen() if line]
        assert screen[-3:] == ["octo:/> echo short", "short", "octo:/>"], screen


def test_a_line_exactly_as_wide_as_the_screen(image):
    with VM(image) as v:
        for n in (71, 72, 73):              # with the prompt: 79, 80, 81
            text = "x" * (n - len("echo "))
            assert v.cmd("echo " + text) == text + "\n"


def test_pipes(image):
    with VM(image) as v:
        assert v.cmd("cat lorem.txt | wc") == \
            "700 lines, 7700 words, 38392 bytes\n"      # more than fits in one
        sevens = sum("7" in str(i) for i in range(1, 701))
        assert v.cmd("cat lorem.txt" + " | grep 7" * 4 + " | wc").startswith(
            f"{sevens} lines")
        assert "too many commands" in v.cmd("ls" + " | wc" * 6)
        # A reader that has had enough, or never wanted anything.
        assert v.cmd("cat lorem.txt | head -n 1").startswith("line 1 of")
        assert v.cmd("cat lorem.txt | hello") == "Hello from ring 3!\n"
        assert v.cmd("ps").count("\n") == 3


def test_ctrl_c_at_awkward_moments(image):
    with VM(image) as v:
        def stops(line, *, after=None, key=CTRL_C):
            v.mark = len(v.out)
            v.send(line + "\r")
            if after:
                v.expect(after)
            v.send(key)
            v.expect("^C")
            v.expect("octo:/> ", 3)

        stops("test/spin.elf")                      # while it is loaded
        stops("cat lorem.txt | test/spin.elf", after="spinning")
        stops("cat lorem.txt", after="line 20 of")  # a built-in
        stops("edit new.txt", after="^S", key="\x1c")
        # The editor's leftovers don't affect what comes next.
        assert v.cmd("echo fine") == "fine\n"


def test_raw_program_in_the_background(image):
    """It keeps its own idea of the keyboard to itself."""
    with VM(image) as v:
        assert "raw: 0" in v.cmd("cat lorem.txt | test/raw.elf &")
        v.send("test/spin.elf\r")
        v.expect("spinning")
        v.send(CTRL_C)
        v.expect("^C")
        v.expect("octo:/> ")
        v.send("fg\r" + CTRL_C)             # and now it is a key again
        v.expect("key 3")


def test_two_programs_reading_the_console(image):
    with VM(image) as v:
        v.send("test/lines.elf a | test/lines.elf b\r")
        v.expect("\n")
        for text in ("one", "two", "x" * 255, "", "three"):
            v.send(text + "\r")
            got = v.expect(f"[{text}]")             # whole, by either of them
            assert got.count("[") == 1, got
        v.send(CTRL_C)
        v.expect("^C")
        v.expect("octo:/> ")
        assert v.cmd("echo fine") == "fine\n"


def test_redirection_mistakes(image):
    with VM(image) as v:
        v.cmd("write keep.txt precious")
        assert "syntax error" in v.cmd("echo x > keep.txt | wc")
        out = v.cmd("hello.txt > keep.txt")
        assert out == "not a valid executable\n"
        out = v.cmd("hello | hello.txt > keep.txt")
        assert out == "not a valid executable\n"
        assert v.cmd("cat keep.txt") == "precious\n"
        assert "part of a pipeline" in v.cmd("fg | wc")
        assert "]" in v.cmd("hello>out&")           # in the background
        v.cmd("echo x")
        assert v.cmd("cat out") == "Hello from ring 3!\n"
        assert v.cmd("echo '  two  ' x '  '") == "  two   x   \n"


def test_lines_that_must_not_run(image):
    up, down = "\x1b[A", "\x1b[B"
    with VM(image) as v:
        long = "echo " + "x" * 300
        for line in (long, long + up + down):
            assert "line too long: not run" in v.cmd(line)
        assert v.cmd(long + "\x7f" * 248).endswith("\nxx\n")

        # Typed ahead of a slow program, more than there is room for. What
        # is left of the line with the hole must not be run.
        v.mark = len(v.out)
        v.send("ticker\r" + "".join(f"echo number {i} end\r"
                                    for i in range(400)))
        v.wait_for(lambda: b"number 200 end\r\n" in v.out, 20)
        time.sleep(0.2)
        v.send("echo number 0 end\r")       # joins on where the hole is
        v.expect("some input was lost: not run")
        v.expect("octo:/> ")
        ran = [line for line in v.tail(100000).splitlines()
               if line.startswith("number")]
        assert len(ran) > 100
        assert all(re.fullmatch(r"number \d+ end", line) for line in ran)


def test_several_holes_in_the_input(image):
    """Every line that lost a part must be refused, not only the first."""
    lines = [f"echo number {i} end\r" for i in range(800)]
    with VM(image) as v:
        v.mark = len(v.out)
        v.send("ticker\r" + "".join(lines[:100]) + "ticker\r" +
               "".join(lines[100:400]))
        v.expect("ticker done", 20)
        v.expect("[tick]")
        v.send("".join(lines[400:]))
        size = 0
        while size != len(v.out):           # until all of it has been dealt with
            size = len(v.out)
            time.sleep(1)
        v.send("\r")                        # ends the line of the last one
        v.wait_for(lambda: v.out.endswith(b"octo:/> \x1b[?2004h"))
        assert v.cmd("echo fine") == "fine\n"
        assert v.out.count(b"some input was lost: not run") >= 2
        ran = [line for line in v.tail(100000).splitlines()
               if line.startswith("number")]
        assert len(ran) > 300
        assert all(re.fullmatch(r"number \d+ end", line) for line in ran)


def test_typing_on_after_stopping_a_program(image):
    """What follows a Ctrl-C belongs to the shell, even if the program was
    in the middle of reading when it came."""
    with VM(image) as v:
        for i in range(60):
            line, key = (("greet", CTRL_C), ("wc", CTRL_C),
                         ("test/raw.elf", "\x1c"))[i % 3]
            v.send(line + "\r")
            v.expect({"greet": "name? ", "wc": "\r\n"}.get(line, "raw: 0"))
            v.send("B" * (60 + i % 29))
            time.sleep(i % 5 / 2000)
            v.send(f"{key}echo T{i}T\r")
            v.expect(f"\nT{i}T\r\n")
            v.expect("octo:/> ")


def test_long_paste_into_a_program(image):
    """Nothing is lost, even if the program is slow to start reading. And
    Ctrl-C still stops one that never reads."""
    text = "".join(f"line {i} of the paste\n" for i in range(1000))
    with VM(image) as v:
        v.send("sort > a.txt\r" + text + "\x04")
        v.expect("octo:/> ", 20)

        for _ in range(10):
            v.cmd("test/spin.elf &")
        v.send("sort > b.txt\r")
        time.sleep(2)                       # it has been waiting for a while
        v.send(text[:7000] + "\n\x04")
        v.expect("octo:/> ", 40)

        v.send("test/spin.elf\r")
        v.expect("spinning")
        v.send(text)
        time.sleep(0.5)
        v.send(CTRL_C)
        v.expect("^C")
        v.expect("octo:/> ")
        assert v.cmd("echo fine") == "fine\n"
        v.poweroff()
        for name, sent in (("/A.TXT", text), ("/B.TXT", text[:7000] + "\n")):
            assert v.disk_file(name) == \
                "".join(sorted(sent.splitlines(True))).encode(), name


def test_paste_of_any_length(image):
    with VM(image) as v:
        v.mark = len(v.out)
        v.send("".join(f"echo number {i} end\r" for i in range(700)))
        for i in range(700):
            v.expect(f"\nnumber {i} end\r\n")


class Terminal:
    """A serial terminal, as far as the line editor needs one."""

    def __init__(self, width):
        self.width, self.rows = width, [""]
        self.row = self.col = 0

    def feed(self, text):
        for m in re.finditer(r"\x1b\[(\??\d*)([A-Za-z])|(.)", text, re.S):
            count, final, char = m.groups()
            if count == "?2004":
                assert final in "hl"        # nothing to see
            elif final:
                n = int(count or 1)
                assert final in "AC", final
                self.row -= n if final == "A" else 0
                self.col += n if final == "C" else 0
            elif char == "\r":
                self.col = 0
            elif char == "\n":
                self.row += 1
                if self.row == len(self.rows):
                    self.rows.append("")
            elif char == "\b":
                self.col = max(self.col - 1, 0)
            else:
                assert self.col < self.width, "wrapped by itself"
                line = self.rows[self.row].ljust(self.col)
                self.rows[self.row] = \
                    line[:self.col] + char + line[self.col + 1:]
                self.col += 1


def test_editing_long_lines_on_any_screen(image):
    """Random edits of lines that wrap, starting at any column: the VGA
    screen and serial terminals of 80 and more columns show the same."""
    def setup(v):
        v.put("/NONL.TXT", b"0123456789")
        for name in ("Z-UNIQUE.TXT", "Y1.TXT", "Y2.TXT"):
            v.put("/" + name, b"")

    rng = random.Random(3)
    with VM(image, setup=setup) as v:
        # What is shown, with dots for what comes before the line.
        def rows(width):
            t = Terminal(width)
            t.feed("." * indent + v.out[begin:].decode("latin1"))
            return [r.rstrip() for r in t.rows if r.strip()]

        def wanted(text):
            text = "." * indent + text
            return [text[i:i + 80].rstrip() for i in range(0, len(text), 80)
                    if text[i:i + 80].strip()]

        for round_ in range(12):
            if round_ % 3 == 1:         # the prompt starts further right
                v.send("cat nonl.txt\r")
                v.expect("0123456789")
                v.expect("octo:/> ")
            begin = v.mark              # right after the prompt
            indent = 10 + 8 if round_ % 3 == 1 else 8
            text = "echo " + "x" * (round_ % 4 * 60)    # up to four rows
            cur = len(text)
            v.send(text)
            for _ in range(60):
                kind = rng.randrange(8)
                if kind < 2 and len(text) < 243:
                    new = "".join(rng.choices("abcdefgh ", k=rng.randint(1, 12)))
                    text = text[:cur] + new + text[cur:]
                    cur += len(new)
                    v.send(new)
                elif kind == 2 and cur > 5:
                    text, cur = text[:cur - 1] + text[cur:], cur - 1
                    v.send("\x7f")
                elif kind == 3:
                    n = rng.randint(0, cur - 5)
                    cur -= n
                    v.send("\x1b[D" * n)
                elif kind == 4:
                    n = rng.randint(0, len(text) - cur)
                    cur += n
                    v.send("\x1b[C" * n)
                elif kind == 5 and rng.random() < 0.3:
                    cur = len(text)
                    v.send("\x1b[F")
                elif kind == 6 and len(text) < 228:
                    # Tab, which takes a space that is there already.
                    v.send(" z\t")
                    new = " Z-UNIQUE.TXT "
                    text = text[:cur] + new + text[cur:].removeprefix(" ")
                    cur += len(new)
                    v.wait_for(lambda: rows(80) == wanted(text))
                elif kind == 7 and len(text) < 100 and rng.random() < 0.5:
                    # Twice, which puts the line below a list.
                    v.send(" y\t")
                    text = text[:cur] + " y" + text[cur:]
                    cur += 2
                    time.sleep(0.2)
                    v.send("\t")
                    v.expect("\r\nY1.TXT  Y2.TXT\r\nocto:/> ")
                    begin, indent = v.mark, 8
                    v.wait_for(lambda: rows(80) == wanted(text))
            mark = "~"                  # shows where the cursor really is
            text = text[:cur] + mark + text[cur:]
            v.send(mark)
            want = wanted(text)

            def shown():
                screen = [r for r in v.screen() if r][-len(want):]
                screen[0] = "." * indent + screen[0][indent:]
                return screen == rows(80) == rows(132) == want
            v.wait_for(shown, 5)
            v.send(CTRL_C)
            v.expect("^C")
            v.expect("octo:/> ")


def test_escape_sequences_on_the_screen(image):
    lines = [b"\x1b[2J\x1b[H",
             b"\x1b[31;1mred\x1b[0m plain\n",
             b"a\x1b[3\x1b[0mb\n",                  # cut short
             b"\x1b[0;1;37;44;7;0;0;0;0;0;7mmany\x1b[m\n",
             b"\x1b[32m" + b"8" * 80 + b"\x1b[0m\n",
             b"next\n",
             b"\x1b[10;5Hthere\x1b[99;99Hcorner\x1b[1;1H\x1b[K\x1b[20;1H"]

    with VM(image, setup=lambda v: v.put("/ESC.TXT", b"".join(lines))) as v:
        v.cmd("cat esc.txt")
        s = v.screen()
        # "corner" wrapped, which scrolled by one; the K wiped "ab".
        assert s[:4] == ["", "many", "8" * 80, "next"], s
        assert s[8] == "    there", s
        assert s[23].endswith(" c") and s[24].startswith("orner"), s
