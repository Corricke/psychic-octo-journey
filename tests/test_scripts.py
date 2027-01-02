"""Files with commands: do, and /startup."""

import re
import time

from octo import PROMPT, Timeout, VM, utf8

CTRL_C, KILL = "\x03", "\x1c"
RUNNING = "Running /startup. Any key now skips it, Ctrl-C stops it.\n"


def with_files(image, **files):
    """A VM with files in the root directory: name=contents."""
    def setup(v):
        for name, data in files.items():
            v.put("/" + name, data.encode("utf-8", "surrogateescape"))
    return VM(image, setup=setup)


def usage(v):
    return v.cmd("ps").split("free frames")[1], v.cmd("heap")


def test_a_script(image):
    script = """\
# A comment, 'with a quote | and more, much longer than a command can be: \
""" + "x" * 300 + """

echo one
   echo  two   \r
\t
\techo\ttabs
  # another comment
echo not # a comment
write w.txt a | b > c  'd' # e
cat w.txt
cat hello.txt | wc > out.txt
cat < hello.txt
cat 'out.txt'
mkdir docs
cd docs
echo x > here
# In another encoding: \udcfc
echo "grün 日本 🎉"
write Übung.txt ä
cat übung.txt
echo the end"""
    with with_files(image, script=script.replace("cat < hello", "wc < hello"),
                    dos="\ufeffecho a\r\necho b\r\n\r\n", empty="",
                    returns="echo a\rb\n") as v:
        before = usage(v)
        assert v.cmd("do script") == utf8("""\
one
two
tabs
not # a comment
ok
a | b > c  'd' # e
1 lines, 5 words, 34 bytes
1 lines, 5 words, 34 bytes
grün 日本 🎉
ok
ä
the end
""")
        # It is the shell itself that has run it: that is where it is now.
        assert "octo:/docs> " in v.tail(20)
        assert "here  2 bytes" in v.cmd("ls")
        assert v.cmd("do /DOS") == "a\nb\n"
        assert v.cmd("do /empty") == ""
        # Only at the end of a line is a CR nothing.
        assert v.cmd("do /returns") == "this is not text: not run\n" \
            "/returns: stopped at line 1\n"
        # A comment is one at the prompt, too: scripts can be pasted.
        assert v.cmd(" # nothing") == ""
        assert usage(v) == before
        v.poweroff()
        assert v.fsck()[0]


def test_mistakes_in_a_script(image):
    """They end it, with the number of the line. What failed for another
    reason doesn't."""
    mistakes = {
        "nosuch thing": "unknown command: nosuch (try 'help')",
        "echo a | nosuch": "unknown command: nosuch (try 'help')",
        "run nosuch": "no such file: nosuch",
        "run": "usage: run <file> [args] [&]",
        "echo 'a": "syntax error: missing quote",
        "echo a |": "syntax error: missing command",
        "> x": "syntax error: missing command",
        "ls" + " | wc" * 6: "too many commands (at most 6)",
        "ls < hello.txt": "ls does not read any input",
        "wc < gone": "no such file or directory: /gone",
        "echo x > gone/x": "no such directory in the path: /gone/x",
        "hello.txt": "hello.txt is not a program. "
                     'To read it: more "hello.txt"\n'
                     'To run it as a script: do "hello.txt"',
        "hello | ./hello.txt": "./hello.txt is not a program. "
                               'To read it: more "./hello.txt"\n'
                               'To run it as a script: do "./hello.txt"',
        "rm": "usage: rm <path>",
        "write": "usage: write <file> <text>",
        "write x": "usage: write <file> <text>",
        "mkdir a b": "usage: mkdir <dir>   (a name with spaces needs quotes)",
        "mv a": "usage: mv <from> <to>   (a name with spaces needs quotes)",
        "peek x": "usage: peek <hex> [len]",
        "color 1": "usage: color <fg> <bg>   (0 to 15)",
        "fg | wc": "fg can't be part of a pipeline",
        "echo " + "x" * 251: "line too long: not run",
        "echo \0": "this is not text: not run",
        "echo a\x1fb": "this is not text: not run",
        "echo \x1b[2J": "this is not text: not run",
        "echo gr\udcfcn": "this is not in UTF-8: not run",
        "echo x > z\udcc3": "this is not in UTF-8: not run",
        "do gone": "no such file or directory: gone",
        "do bin": "bin is a directory",
        "do": "usage: do <file>",
        "do bad | wc": "do can't be used with | > or &, "
                       "but the lines of the script can",
    }
    files = {f"M{i}": f"echo before\n#\r\n{line}\necho after\n"
             for i, line in enumerate(mistakes)}
    failures = {
        "rm gone": "no such file or directory: gone",
        "mkdir bin": "already exists: bin",
        "cat gone": "no such file or directory: /gone",
        "cd gone": "no such file or directory: gone",
        "kill 99": "no such process: 99",
        "wc a b": "usage: wc [file]\nfails line 7: exit code 1",
        "wc gone": "no such file or directory: /gone\n"
                   "fails line 8: exit code 1",
        "test/crash.elf n": "\npage fault in 'test/crash.elf' (pid ",
    }
    with with_files(image, **files, fails="#\n" + "\n".join(failures) +
                    "\necho after\n", fits="echo " + "x" * 250 + "\n") as v:
        before, names = usage(v), v.cmd("ls")
        for i, (line, message) in enumerate(mistakes.items()):
            assert v.cmd(f"do m{i}") == \
                f"before\n{message}\nm{i}: stopped at line 3\n", line
        assert v.cmd("ls") == names, "a file was made"

        out = v.cmd("do fails")
        for message in failures.values():
            assert message in out, message
        assert out.endswith("\nafter\n")
        assert v.cmd("do fits") == "x" * 250 + "\n"

        for line in ("do m0 | wc", "do m0 > x", "do m0 >> x", "do m0 &",
                     "do m0 > x &"):
            assert "do can't be used with" in v.cmd(line), line
        assert "unexpected" in v.cmd("wc | do < m0")
        assert "does not read any input" in v.cmd("do < m0")
        assert "does not read any input" in v.cmd("echo m0 | do m0")
        assert "no such file" in v.cmd("cat x")
        assert "this is not text" in v.cmd("do bin/hello.elf")
        assert "no such file or directory: m0 m1" in v.cmd("do m0 m1")
        assert usage(v) == before


def test_others_run_during_a_script(image):
    """More programs than there can be at the same time. Each one is over
    before the script needs it, as if a person had typed the lines."""
    many = "".join(f"hello > o{i} &\n" for i in range(30))
    with with_files(image, many=many + "cat o0\necho over\n") as v:
        out = v.cmd("do many", 30)
        assert "Hello from ring 3!\n" in out and "\nover\n" in out, out


def test_scripts_in_scripts(image):
    files = {f"S{i}": f"echo in {i}\ndo s{i + 1}\necho out {i}\n"
             for i in range(1, 9)}
    with with_files(image, **files, S9="hello", self="echo me\ndo self\n",
                    outer="echo a\ndo inner\necho never\n",
                    inner="\nnosuch\n") as v:
        before = usage(v)
        deep = "s9: too many scripts in each other (at most 8)\n"
        assert v.cmd("do s1") == \
            "".join(f"in {i}\n" for i in range(1, 9)) + deep + \
            "".join(f"s{i}: stopped at line 2\n" for i in range(8, 0, -1))
        assert v.cmd("do s2") == \
            "".join(f"in {i}\n" for i in range(2, 9)) + \
            "Hello from ring 3!\n" + \
            "".join(f"out {i}\n" for i in range(8, 1, -1))
        assert v.cmd("do self").count("me\n") == 8
        assert v.cmd("do outer") == "a\nunknown command: nosuch (try 'help')" \
            "\ninner: stopped at line 2\nouter: stopped at line 2\n"
        assert usage(v) == before


def test_stopping_a_script(image):
    many = "".join(f"echo line {i}\n" for i in range(30000))
    with with_files(
            image, program="echo a\ntest/spin.elf\necho never\n",
            builtin="cat big\necho never\n", big=many, many=many,
            outer="do program\necho never\n", raw="test/raw.elf\necho never\n",
            nap="sleep 1000\necho never\n",
            pipe="cat big | test/spin.elf | wc\necho never\n",
            behind="cat big | test/spin.elf &\necho never\n") as v:
        before = usage(v)
        for name, wait, key, where in (
                ("program", "spinning", CTRL_C, "program: stopped at line 2"),
                ("outer", "spinning", CTRL_C, "program: stopped at line 2\r\n"
                 "outer: stopped at line 1"),
                ("nap", "\n", CTRL_C, "nap: stopped at line 1"),
                ("builtin", "line 9\r\n", CTRL_C, "builtin: stopped at line 1"),
                ("raw", "raw: 0", KILL, "raw: stopped at line 1"),
                ("pipe", "\n", CTRL_C, "pipe: stopped at line 1"),
                ("behind", "spinning", CTRL_C, "behind: stopped at line 1")):
            v.mark = len(v.out)
            v.send(f"do {name}\r")
            v.expect(wait)
            v.send(key)
            v.expect("^C\r\n" + where + "\r\n")
            assert "never" not in v.expect(PROMPT), name
        # Each of these commands is over before there is time for a key.
        v.mark = len(v.out)
        v.send("do many\r")
        v.expect("line 99\r\n")
        v.send("typed before" + CTRL_C + "echo and after\r")
        n = int(re.search(r"\^C\nmany: stopped at line (\d+)\n",
                          v.expect(re.compile(rb"stopped at line \d+\r\n")))[1])
        assert 100 <= n < 30000
        assert v.expect("\nand after\r\n").count("line ") == 0
        v.expect(PROMPT)
        assert usage(v) == before


def test_stopping_a_script_of_short_programs(image):
    """Ctrl-C can come when one has just ended, and the shell has to wait for
    its turn before it can start the next one."""
    with with_files(image, short="hello\n" * 5000) as v:
        pid = re.search(r"\[(\d+)\]", v.cmd("sleep 1000 &"))[1]
        for _ in range(3):
            v.spin()
        v.cmd("kill " + pid)            # so hello runs right before these
        for _ in range(5):
            v.mark = len(v.out)
            v.send("do short\r")
            v.expect("Hello from ring 3!\r\n")
            v.send(CTRL_C)
            v.expect(re.compile(rb"\^C\r\nshort: stopped at line \d+\r\n"))
            v.expect(PROMPT)


def test_input_for_after_a_script(image):
    """More than there is room for waits while a command of the script takes
    long, and also when a program comes next: that hasn't had its second to
    read. But Ctrl-C behind it gets through, however short each one is."""
    lines = [f"echo M{i} " + "abc " * 12 + "." for i in range(100)]
    with with_files(image, long="0123456789\n" * 3000,
                    short="hello\n" * 30000) as v:
        # It should take more than the second that a program has, and less
        # than the ten that end it. Printing is slow with KVM.
        start = time.time()
        v.cmd("cat long", 60)
        for _ in range(int(3 / (time.time() - start)) + 1):
            v.cmd("echo cat long >> one")
        v.cmd("echo hello >> one")
        v.send("do one\r")
        v.expect("0123456789\r\n")
        start = time.time()
        v.send("\r".join(lines) + "\recho the end\r")
        said = v.expect("Hello from ring 3!\r\n", 60)
        took = time.time() - start
        said += v.expect("\nthe end\r\n", 60)
        assert [x for x in lines if f"\n{x[5:]}\n" not in said] == [], took
        v.expect(PROMPT)

        v.send("do short\r")
        v.expect("Hello from ring 3!\r\n")
        v.send("x" * 5500 + CTRL_C)
        v.expect(re.compile(rb"\^C\r\nshort: stopped at line \d+\r\n"), 60)
        v.expect(PROMPT)


def test_programs_in_a_script_read_the_keyboard(image):
    with with_files(image, ask="greet\nsort > sorted\nsnake -t\necho end\n",
                    jobs="sleep 1000 &\nhello &\nsleep .1\nps\n") as v:
        v.send("do ask\r")
        v.expect("What is your name? ")
        v.send("Ann\r")
        v.expect("Hello, Ann!")
        v.send("b\ra\r\x04")
        v.expect("Q: quit")
        v.send("qq")
        v.expect("snake: 0 points\r\n")
        v.expect("end\r\n")
        v.expect(PROMPT)
        assert v.cmd("cat sorted") == "a\nb\n"
        out = v.cmd("do jobs")
        assert "blocked  sleep\n" in out
        assert "Hello from ring 3!\n" in out
        assert re.search(r"\n\[\d+\] hello exited \(0\)\n", out)
        assert v.cmd("history") == \
            "1  do ask\n2  cat sorted\n3  do jobs\n4  history\n"


def boot(v):
    """Start the machine again. Returns what comes before the first prompt."""
    v.start()
    text = v.tail(5000)
    text = text[text.index("list of commands.\n\n") + 19:]
    return text[:text.rindex("octo:")]


def test_startup(image):
    script = "echo hello\nmkdir made\ncd made\nwrite x y\nhello\n"
    with VM(image) as v:
        assert "/startup" not in v.tail()       # no such file on the image
        v.poweroff()
        v.put("/startup", script.encode())
        assert boot(v) == RUNNING + "hello\nok\nHello from ring 3!\n"
        assert "octo:/made> " in v.tail(20)
        assert v.cmd("cat x") == "y\n"
        v.poweroff()
        assert boot(v) == RUNNING + "hello\nalready exists: made\nok\n" \
            "Hello from ring 3!\n"
        v.cmd("rm /startup")
        v.poweroff()
        assert boot(v) == ""
        # A directory of that name is none of our business.
        v.cmd("mkdir startup")
        v.poweroff()
        assert boot(v) == ""


def test_getting_around_startup(image):
    """Even if it does the worst thing that a line can do."""
    with VM(image, setup=lambda v: v.put("/startup", b"reboot\n"),
            wait=False) as v:
        v.proc.wait(30)                     # QEMU ends when it reboots
        assert b"rebooting..." in v.out

        def skipped(press):
            """Start it and press a key. What does the shell get of that?"""
            for _ in range(5):
                v.start(wait=False)
                try:
                    press()
                    v.expect("Skipped.\r\n", 30)
                    break
                except (Timeout, OSError):  # this computer is too busy, so
                    v.proc.wait(10)         # it has rebooted
            v.expect(PROMPT)
            said = v.cmd("echo fine")
            v.poweroff()
            return said

        def now(key):
            v.expect(RUNNING.replace("\n", "\r\n"), 30)
            v.send(key)

        for key in "x", "\r", CTRL_C, "\x1b[A", "abc" * 50:
            assert skipped(lambda: now(key)) == "fine\n", key
        # Pressed before there was anything to see
        assert skipped(lambda: v.send("xxx")) == "fine\n"

        def keyboard():
            """A key of the PS/2 keyboard, held down while it starts."""
            while b"Skipped." not in v.out and v.alive():
                v.monitor("sendkey spc 1")
        assert skipped(keyboard) == "fine\n"

        # A key repeats only half a second after it has been pressed.
        took = 1

        def hold():
            nonlocal took
            now("x")
            took = time.time()
            time.sleep(0.45)
            v.send("x")
            took = time.time() - took
        for _ in range(10):
            said = skipped(hold)
            if took < 0.6:
                break                       # else it was more than that
        assert said == "fine\n"


def test_a_startup_file_that_goes_wrong(image):
    with VM(image) as v:
        def start(data):
            v.poweroff()
            v.put("/startup", data)
            out = boot(v)
            assert out.startswith(RUNNING)
            assert v.cmd("echo fine") == "fine\n"
            return out[len(RUNNING):]

        end = "/startup: stopped at line "
        assert start(b"") == ""
        assert start(bytes(range(256)) * 50) == \
            "this is not text: not run\n" + end + "1\n"
        assert start(b"\xff" * 5000) == "line too long: not run\n" + end + "1\n"
        assert start(b"echo a\nnosuch\necho b\n") == \
            "a\nunknown command: nosuch (try 'help')\n" + end + "2\n"
        assert start(b"do /startup").count(end + "1\n") == 8

        # What never ends can be stopped.
        for line, key in ((b"test/spin.elf", CTRL_C), (b"wc", CTRL_C),
                          (b"test/raw.elf < hello.txt", KILL)):
            v.poweroff()
            v.put("/startup", b"echo begin\n" + line + b"\necho never\n")
            v.start(wait=False)
            v.expect("\nbegin\r\n", 30)
            v.send(key)
            v.expect("^C\r\n" + end)
            assert "never" not in v.expect(PROMPT)
            assert v.cmd("echo fine") == "fine\n"
