"""Pipes, redirection, job control and line editing."""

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
        assert "HELLO.TXT  34 bytes" in v.cmd("cat list.txt")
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
        assert v.cmd("write w.txt a > b | 'c'") == "ok\n"
        assert v.cmd("cat w.txt") == "a > b | 'c'\n"
        for line in ("| echo", "echo a |", "echo a >", "echo 'a", "echo > a > b",
                     "&", "echo a | | b"):
            assert "syntax error" in v.cmd(line), line
        assert "does not read any input" in v.cmd("echo a | ls")
        assert "does not read any input" in v.cmd("ls < hello.txt")
        assert "unknown command: nosuch" in v.cmd("nosuch thing")
        assert "unknown command: nosuch" in v.cmd("echo a | nosuch")
        assert "no such file: /gone.txt" in v.cmd("greet < gone.txt")


def test_programs_run_by_name(image):
    with VM(image) as v:
        assert v.cmd("hello") == "Hello from ring 3!\n"
        assert v.cmd("bin/hello.elf") == "Hello from ring 3!\n"
        assert v.cmd("run hello") == "Hello from ring 3!\n"
        v.cmd("cd bin")
        assert v.cmd("wc /lorem.txt") == "700 lines, 7700 words, 38392 bytes\n"
        assert v.cmd("hello.elf") == "Hello from ring 3!\n"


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
