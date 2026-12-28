"""Pipes, redirection, job control and line editing."""

import random
import re
import time

from octo import PROMPT, VM, utf8

CTRL_C = "\x03"
FONT = bytes(range(32, 255)).decode("cp437")    # what the VGA screen can show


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
        assert "not a program" in v.cmd("./wc hello.txt")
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
        pid = v.spin()
        assert "ready" in v.cmd("ps")
        assert v.cmd("kill " + pid) == f"[{pid}] test/spin.elf killed\n"
        assert "no such process" in v.cmd("kill " + pid)
        assert "that is the shell" in v.cmd("kill 1")
        assert "no such process" in v.cmd("kill zero")

        # A background program can't take the shell's input...
        v.cmd("greet &")
        v.send("echo mine\r")
        v.expect("\nmine\r\n")
        v.expect("octo:/> ")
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


def test_characters_stay_in_one_piece(image):
    """Even if others print something at the same time."""
    with VM(image, setup=lambda v: (
            v.put("/big", b"grep\n" * 40_000),
            v.put("/u", ("\u00fc" * 70 + "\n").encode() * 200))) as v:
        v.send("grep e big &\r")
        v.expect("grep\r\ngrep\r\n", 60)
        for _ in range(4):
            v.send("cat u\r")
        v.send("write done ok\r")
        v.expect("\nok\r\n", 60)
        bytes(v.out[:v.mark]).decode()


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
        v.expect(PROMPT)

        # Its end there changes nothing on the screen.
        out = v.cmd("cat lorem.txt | test/raw.elf &")
        pid = re.search(r"\[(\d+)\]", out)[1]
        assert "\x1b" not in v.cmd("kill " + pid)

        # It can also change its mind there.
        v.send("cat lorem.txt | test/raw.elf x &\r")
        v.expect("no longer: -1\r\n")
        v.send("fg\rab\r")
        v.expect("ab\r\nkey 61\r\n")


def test_two_programs_reading_the_console(image):
    with VM(image) as v:
        v.send("test/lines.elf a | test/lines.elf b\r")
        v.expect("\n")
        for text in ("one", "two", "x" * 255, "", "y" * 400, "three"):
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
        for line in "hello.txt > keep.txt", "hello | hello.txt > keep.txt":
            assert "not a program" in v.cmd(line), line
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
        assert v.cmd(long + "\x7f" * 248).splitlines()[-1] == "xx"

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
        v.expect("ticker done", 60)
        v.expect("octo:/> ", 60)            # from here on nothing gets lost
        v.send("\recho the end\r")          # the first ends a damaged line
        v.expect("\nthe end\r\n", 60)
        v.expect("octo:/> ")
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
            v.spin()
        v.send("sort > b.txt\r")
        time.sleep(2)                       # it has been waiting for a while
        v.send(text[:7000] + "\n\x04")
        v.expect("octo:/> ", 40)

        for line, says in (("test/spin.elf", "spinning"),
                           ("test/timing.elf p", "\n100\r\n")):
            v.send(line + "\r")
            v.expect(says)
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


def test_tabs_in_a_long_paste(image):
    """Without marks around it, and longer than what can wait to be read: a
    command that takes a while doesn't make a tab a key."""
    text = "\t".join("abcdefgh" * 12)
    slow = "-drive format=raw,file={},throttling.iops-total=100"
    with VM(image, drive=slow) as v:
        # At the end of the slow one the input is in another place each time.
        v.send("".join(f"echo {'x' * i} > x\r" + f"echo {text}\r" * 3
                       for i in range(20)) + "echo end\r")
        v.expect("\nend\r\n", 60)
        got = [line for line in v.tail(10**7).splitlines()
               if line.startswith("a b")]
        # The echo of a command is in more than one row. If the computer that
        # QEMU runs on stalls, that is a pause, and there are 60 chances.
        assert len(got) >= 58
        assert got.count(text.replace("\t", " ")) >= 58, got


class Terminal:
    """A serial terminal, as far as the line editor needs one."""

    def __init__(self, width):
        self.width, self.rows = width, [""]
        self.row = self.col = 0

    def feed(self, text):
        text = re.sub(r"\x1b(\[[?\d]*)?$", "", text)     # its end is to come
        for m in re.finditer(r"\x1b\[(\??\d*)([A-Za-z])|(.)", text, re.S):
            count, final, char = m.groups()
            if count == "?2004":
                assert final in "hl"        # nothing to see
            elif final:
                n = int(count or 1)
                assert final in "ACK", final
                self.row -= n if final == "A" else 0
                self.col += n if final == "C" else 0
                if final == "K":
                    self.rows[self.row] = self.rows[self.row][:self.col]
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
    random_edits(image, 3, "abcdefgh ")


def test_editing_long_lines_with_letters_of_several_bytes(image):
    random_edits(image, 5, "abc \u00e4\u00df\u00e9\u03c0\u0416\u0151\u221e"
                           "\u20ac\u1ebf\u2588")


def random_edits(image, seed, letters):
    """Random edits of lines that wrap, starting at any column: the VGA
    screen and serial terminals of 80 and more columns show the same, and
    that is what the command gets."""
    def setup(v):
        v.put("/NONL.TXT", b"0123456789")
        for name in ("Z-UNIQUE.TXT", "Y1.TXT", "Y2.TXT"):
            v.put("/" + name, b"")

    rng = random.Random(seed)
    with VM(image, setup=setup) as v:
        # What is shown, with dots for what comes before the line.
        def rows(width):
            t = Terminal(width)
            t.feed("." * indent + v.out[begin:].decode("utf-8", "replace"))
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
                room = 254 - len(text.encode())     # and one for the mark
                if kind < 2:
                    new = "".join(rng.choices(letters, k=rng.randint(1, 12)))
                    if len(new.encode()) > room:
                        continue
                    text = text[:cur] + new + text[cur:]
                    cur += len(new)
                    v.send(new.encode())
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
                elif kind == 5 and cur < len(text):
                    text = text[:cur] + text[cur + 1:]
                    v.send("\x1b[3~")
                elif kind == 6 and room > 26:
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
                return screen == ["".join(c if c in FONT else "?" for c in r)
                                  for r in want] and \
                    rows(80) == rows(132) == want
            v.wait_for(shown, 5)
            if round_ % 2:
                v.send(CTRL_C)
                v.expect("^C")
            else:
                v.send("\r")
                v.expect("\n" + utf8(text[5:].strip()) + "\r\n")
            v.expect("octo:/> ")


def test_a_prompt_after_a_long_line_without_an_end(image):
    """It begins a new row, or it would be in another column on a terminal
    that is wider than the screen."""
    with VM(image, setup=lambda v: (v.put("/N100.TXT", b"0123456789" * 10),
                                    v.put("/N80.TXT", b"0123456789" * 8),
                                    v.put("/N79.TXT", b"x" * 79))) as v:
        for name in ("n100.txt", "n80.txt"):
            v.mark = len(v.out)
            v.send(f"cat {name}\r")
            v.expect("789\r\nocto:/> ")
            begin = v.out.rindex(b"octo:")
            v.send("echo " + "b" * 70 + "\x7f" * 60 + "XY")
            want = "octo:/> echo " + "b" * 10 + "XY"
            for width in (80, 132):
                def rows():
                    t = Terminal(width)
                    t.feed(v.out[begin:].decode("latin1"))
                    return [r.rstrip() for r in t.rows if r.strip()]
                v.wait_for(lambda: rows() == [want], 5)
            v.wait_for(lambda: [r for r in v.screen() if r][-1] == want, 5)
            v.send(CTRL_C)
            v.expect("^C")
            v.expect("octo:/> ")
        v.send("cat n79.txt\r")
        v.expect("x" * 79 + "o\r\ncto:/> ")       # this one didn't wrap


def test_backspace_in_a_program(image):
    """It gets back over the edge of the screen, on any terminal, and takes
    away one character, even if that is a tab or more than one byte."""
    with VM(image) as v:
        def greet(typed, name, *shown):
            v.mark = len(v.out)
            v.send("greet\r")
            v.expect("\n")
            begin = v.mark
            v.expect("name? ")
            v.send(typed.encode())

            def rows(width):
                t = Terminal(width)
                t.feed(v.out[begin:].decode("utf-8", "replace"))
                return [r.rstrip() for r in t.rows if r.strip()]
            for width in (80, 132):
                v.wait_for(lambda: rows(width) == list(shown), 5)
            v.wait_for(lambda: [r for r in v.screen() if r][-len(shown):] ==
                       list(shown), 5)
            v.send("\r")
            answer = v.expect("! Greetings").encode("latin1").decode()
            assert f"\nHello, {name}! " in answer, answer
            v.expect("octo:/> ")

        ask = "What is your name? "
        x = "x" * 60
        for more in (1, 2, 30):         # one is just at the edge
            greet(x + "y" * more + "\x7f" * more + "END", x + "END",
                  ask + x + "E", "ND")
        greet(x + "y" + "\x7f" * 61 + "Ann", "Ann", ask + "Ann")
        greet("12\t34\x7f\x7f\x7f5", "125", ask + "125")
        greet("K\u00e4se\x7f\x7f\x7fuchen", "Kuchen", ask + "Kuchen")
        greet("\u00fc" * 61 + "\x7f\x7f" + "\u00e9", "\u00fc" * 59 + "\u00e9",
              ask + "\u00fc" * 59 + "\u00e9")
        # What isn't UTF-8 goes as it is shown, too.
        for typed, left in ((b"n\xc3\xa4\xa4\x7f", b"n\xc3\xa4"),
                            (b"n\xc3\xa4\xa4\x7f\x7f", b"n"),
                            (b"n\xe2\x82\xac\x80\x7f", b"n\xe2\x82\xac"),
                            (b"n\xe2\x82\x7f", b"n"),
                            (b"n\xff\xa4\x7f", b"n\xff")):
            v.send("greet\r")
            v.expect("name? ")
            v.send(typed + b"\r")
            answer = v.expect("! Greetings").encode("latin1")
            assert b"\nHello, " + left + b"! " in answer, (typed, answer)
            v.expect("octo:/> ")


def test_backspace_after_output_in_the_background(image):
    """It doesn't get into a row that something else was written in."""
    with VM(image) as v:
        v.send("ticker &\r")
        v.expect("octo:/> ")
        v.send("greet\r")
        v.expect("name? ")
        v.send("Anna")
        v.expect("ticker done\r\n")
        begin = v.mark
        v.send("\x7f\x7fe" + "x" * 80 + "\x7f" * 81 + "\x7fdy")
        for width in (80, 132):
            def rows():
                t = Terminal(width)
                t.feed("ticker done\r\n" + v.out[begin:].decode("latin1"))
                return [r.rstrip() for r in t.rows if r.strip()]
            v.wait_for(lambda: rows() == ["ticker done", "dy"], 5)
        v.wait_for(lambda: [r for r in v.screen() if r][-2:] ==
                   ["ticker done", "dy"], 5)
        v.send("\r")
        v.expect("Hello, Ady! ")


def test_long_lines_for_a_program(image):
    with VM(image) as v:
        for n in (255, 256, 257, 700):
            text = "".join(chr(97 + i % 26) for i in range(n))
            v.mark = len(v.out)
            v.send("sort > a.txt\r")
            v.expect("\n")
            v.send(text + "\rsecond\r\x04")
            v.expect("octo:/> ")
            assert v.cmd("cat a.txt") == text + "\nsecond\n", n
        # Backspace works on all of it, and a character stays in one piece.
        for n in (*range(252, 258), *range(1019, 1026)):
            v.mark = len(v.out)
            v.send("sort > a.txt\r")
            v.expect("\n")
            v.send(b"a" * n + "\u20ac".encode() + b"\x7fEND\r\x04")
            v.expect("octo:/> ")
            got = v.cmd("cat a.txt").encode("latin1").decode()
            # Once the limit has been reached, it was too late.
            assert got == "a" * n + "END\n" or \
                n >= 1018 and got == "a" * n + "\u20acEND\n", n
        # Something that never becomes a character.
        v.send("sort > a.txt\r")
        v.expect("\n")
        v.send(b"\xf0" * 3000 + b"\r\x04")
        v.expect("octo:/> ")
        assert v.cmd("wc a.txt") == "1 lines, 1 words, 3001 bytes\n"
        v.send("calc\r")
        v.expect("> ")
        v.send("+".join("1" * 150) + "\r")
        v.expect("\n150\r\n")


def test_text_in_utf_8_on_the_screen(image):
    lines = ["\u00c4rger, \u00fc\u00df, \u00a1ol\u00e9!",
             "\u20ac \u4e2d \U0001f419 |",             # nothing for these
             "\u00f1" * 81]
    raw = b"\xc4\xc4 \xb3 \x80 \xe2\x82| \xf0 \xff|\n"   # not UTF-8

    with VM(image, setup=lambda v: v.put(
            "/TEXT", "\n".join(lines + [""]).encode() + raw)) as v:
        v.cmd("cat text")
        rows = v.screen()
        first = next(i for i, r in enumerate(rows) if r.startswith("\u00c4"))
        assert rows[first:first + 4] == [lines[0], "? ? ? |", "\u00f1" * 80,
                                         "\u00f1"]
        assert rows[first + 4].startswith("\u2500\u2500 \u2502 \u00c7 ")
        assert rows[first + 4].count("|") == 2


def test_characters_that_cannot_be_typed(image):
    """A line isn't run without them, nor with something else instead."""
    broken = "what was typed is not in UTF-8: not run\n"
    other = "emoji and some other characters can't be typed here: not run\n"
    with VM(image) as v:
        assert v.cmd("write caf.txt precious") == "ok\n"
        for char, why in (
                ("\xe9", broken),                       # Latin-1
                ("\xb0", broken), ("\xff", broken),
                ("\xc3", broken), ("\xe2\x82", broken), # cut short
                ("\xf0\x9f\x98", broken),
                ("\xe0\x81\x81", broken),              # an A in 3 bytes
                ("\xed\xa0\x80", broken),              # half a pair
                ("\xf4\x90\x80\x80", broken),          # beyond the last one
                (utf8("\U0001f419"), other),           # emoji
                (utf8("\u65e5"), other), (utf8("\uff21"), other),  # wide
                (utf8("\u0301"), other),               # an accent alone
                (utf8("\u0085"), other), (utf8("\u00ad"), other),
                (utf8("\u200b"), other), (utf8("\u05d0"), other)):
            assert v.cmd(f"rm caf{char}.txt") == why, char
            assert b"rm caf?.txt\x1b[?2004l\r\n" in v.out[-200:], char
            assert v.cmd("rm caf" + char) == why, char      # at the end
            # Whoever takes it away has seen it.
            assert v.cmd(f"echo f{char}x\x7f\x7fine") == "fine\n", char
        assert v.cmd("cat caf.txt") == "precious\n"
        # Something else comes before the rest of the character.
        assert v.cmd("echo ab\xc3\x1b[D\xa4") == broken
        assert v.cmd("echo \xc3\xc3\xa4") == broken


def test_letters_on_the_command_line(image):
    """Each is one character, however many bytes it has."""
    left, delete, up = "\x1b[D", "\x1b[3~", "\x1b[A"
    with VM(image) as v:
        def runs(typed, want):
            assert v.cmd(utf8(typed)).endswith(utf8(want + "\n")), typed

        runs("echo Gr\u00fc\u00dfe, \u041c\u0438\u0440 \u2013 5 \u20ac",
             "Gr\u00fc\u00dfe, \u041c\u0438\u0440 \u2013 5 \u20ac")
        runs("echo \u00e4\u20ac\u0436" + "\x7f" * 2 + "x", "\u00e4x")
        runs("echo \u00e4\u20ac\u0436" + left * 2 + delete + "\u00f6",
             "\u00e4\u00f6\u0436")
        runs(up + "\u00df", "\u00e4\u00f6\u0436\u00df")
        runs("echo '\u00e4  \u00f6' \"\u00fc\"", "\u00e4  \u00f6 \u00fc")
        # The line is full at 255 bytes, and no character is cut.
        for char, n in (("\u00e4", 125), ("\u20ac", 83), ("x", 250)):
            runs("echo " + char * n, char * n)
            assert v.cmd(utf8("echo " + char * (n + 1))) == \
                "line too long: not run\n"
        runs("echo x" + "\u20ac" * 90 + "\x7f" * 82 + "!", "x\u20ac!")
        # The first parts of a name fit in the 15 bytes that ps has.
        text = "abc\u0436\u0436\u0436\u0436\u0436\u0436\u0436"
        v.cmd(utf8(f"cp test/spin.elf bin/{text}.elf"))
        v.send(utf8(f"{text} &\r"))
        v.expect("spinning\r\n")
        v.send("ps\r")
        assert utf8("  " + text[:9] + "\n") in v.expect("free frames")


def test_what_the_font_has(image):
    signs = FONT[95:]                       # from 0x7F on, which isn't one
    with VM(image, setup=lambda v: v.put(
            "/SIGNS", (signs[1:] + "\n\u201ea\u201c \u2013 \u201cb\u201d "
                       "\u2018c\u2019 \u2190\u2191\u2192\u2193\n")
            .encode())) as v:
        v.cmd("clear")
        v.cmd("cat signs")
        s = v.screen()
        assert (s[1] + s[2]).replace(" ", "") == \
            signs[1:].replace("\xa0", ""), s
        assert s[3] == "\"a\" - \"b\" 'c' \x1b\x18\x1a\x19", s


def test_quoted_names_that_begin_with_a_space(image):
    with VM(image) as v:
        v.cmd("mkdir ' a'")
        v.cmd("mkdir a")
        v.cmd("write ' a'/inside x")
        assert "inside  2 bytes" in v.cmd("ls ' a'")
        assert "inside  2 bytes" in v.cmd("ls -l ' a'")
        assert "no such file" in v.cmd("ls '-l bin'")
        assert v.cmd("> log write 'a b' 'c  d'") == "ok\n"
        assert v.cmd("cat 'a b'") == "c  d\n"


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
