"""Programs must not be able to crash the kernel or damage the disk."""

import fcntl
import socket
import struct
import termios
import time

from desktop import start
from octo import PROMPT, VM
from test_edit import QUIT, Editor
from test_games import RED, Game


def test_bad_pointers_are_rejected(image):
    with VM(image) as v:
        assert v.cmd("run test/badptr.elf") == "badptr: all rejected\n"
        assert v.cmd("echo alive") == "alive\n"


def test_hostile_registers(image):
    with VM(image) as v:
        assert v.cmd("run test/hostile.elf") == "hostile: kernel survived\n"


def test_faulting_programs_are_killed(image):
    with VM(image) as v:
        for how, why in (("n", "page fault"), ("k", "page fault"),
                         ("c", "general protection"), ("d", "divide error"),
                         ("u", "invalid opcode"), ("s", "page fault"),
                         ("p", "general protection")):
            out = v.cmd("run test/crash.elf " + how)
            assert why in out and "killed" in out, (how, out)
        assert v.cmd("echo alive") == "alive\n"


def test_what_is_said_about_a_full_screen_program(image):
    """It is on the screen that stays, not on that program's own."""
    with VM(image) as v:
        for line, key, why in (("test/crash.elf g", "", "page fault in"),
                               ("test/crash.elf gg", "\x1c", "^C")):
            v.cmd("clear")
            v.mark = len(v.out)
            v.send(line + "\r")
            v.expect("GAME")
            v.send(key)
            v.expect(PROMPT)
            s = v.screen()
            assert any(why in row for row in s), s
            assert "/unsaved not saved: program stopped" in s, s
            assert not any("GAME" in row for row in s), s


def test_a_file_that_spoils_the_screen(image):
    """It takes the second screen, hides the cursor, and writes black on
    black. The next prompt can be read, and so can what was there before."""
    def setup(v):
        v.put("/evil", b"\x1b[?1049h\x1b[?25l\x1b[30mnothing to see\n")
        v.put("/half", b"half of a sequence: \x1b[")
        v.put("/line", b"\x1b[4munder a line\n")
        v.put("/there", b"a\x1b[31mb\x1b7\x1b[0m\x1b[9;9Hc\x1b8d\n")

    with VM(image, setup=setup) as v:
        g = Game.__new__(Game)          # for its view of the screen
        g.v = v
        v.cmd("clear")
        v.cmd("echo important")
        for name in "evil", "half":
            v.cmd("cat " + name)
            assert v.screen()[:3] == ["octo:/> echo important", "important",
                                      "octo:/> cat evil"]
            v.cmd("echo and this")
            row = v.screen().index("and this")
            assert "".join(c for c, _ in g.vga()[row])[:8] == "and this"
            assert g.vga()[row][0][1] == (7, False, 0)
            assert g.vga_cursor()

        # What is said about a program is on the first one, too.
        for line, what in (("head evil &", "head exited (0)"),
                           ("test/crash.elf g &", "page fault in 'test/cr")):
            v.cmd("clear")
            v.send(line + "\r")
            v.expect("\x1b[?1049h")
            v.send("echo then\r")
            v.expect("\nthen\r\n")
            v.expect(PROMPT)
            v.prompt_until(lambda: any(what in row for row in v.screen()))

        # A terminal knows more than the screen, so "clear" is thorough.
        v.cmd("cat line")
        assert "\x1b[0m" in v.cmd("clear")

        v.cmd("cat there")
        cells = g.vga()
        assert [c for c, _ in cells[1][:4]] == ["a", "b", "d", " "]
        assert [color[0] for _, color in cells[1][:3]] == [7, RED, RED]
        assert cells[8][8] == ("c", (7, False, 0))


def test_a_crash_in_the_background_is_seen_at_once(image):
    """Even while the editor has the screen, and without doing any harm to
    what it shows."""
    with socket.create_server(("127.0.0.1", 0)) as server, \
            VM(image, args=["-nic", "user"]) as v:
        port = server.getsockname()[1]
        server.settimeout(30)
        v.send(f"test/tcp.elf 10.0.2.2 {port} r1 f &\r")
        other, _ = server.accept()
        v.expect("connected\r\n")
        with other:
            e = Editor(v, "hello.txt")
            e.type("ab")
            before = e.at(1, 3)
            other.sendall(b"x")
            v.wait_for(lambda: "page fault in 'test/tcp.elf'" in
                       v.screen()[24])
            assert v.screen()[:24] == before[:24]
            e.type("c")
            assert e.at(1, 4)[0] == "abcHello from the OctoOS filesystem!"
            assert v.screen()[1:22] == before[1:22]
            e.type(QUIT)
            e.says("Save the changes")
            v.send("n")
            # And once more, on the screen that stays.
            v.expect("read 1: x\r\n\r\npage fault in 'test/tcp.elf'")
            v.expect(PROMPT)


def test_the_kernel_can_always_say_why_it_stops(image):
    """Here it is a program in the background that was running last, while
    the editor has the screen."""
    with VM(image) as v:
        v.send("test/spin.elf s &\r")
        v.expect("spinning\r\n")
        Editor(v, "hello.txt")
        v.monitor("nmi")
        v.expect("PANIC: exception 2 (NMI)")
        v.expect("task='test/spin.elf'")
        assert any("PANIC" in row for row in v.screen())


def test_after_a_panic_enter_starts_again(image):
    """From the keyboard or the serial port, when nothing else works. Another
    key may be one that somebody was just typing."""
    for press, windows in ((lambda v: v.keys("ret"), True),
                           (lambda v: v.send("\r"), False),
                           (lambda v: v.send("\n"), False)):
        with VM(image) as v:
            v.args.remove("-no-reboot")
            v.proc.kill()
            v.proc.wait()
            v.start()
            v.cmd("write kept.txt text")
            if windows:                     # and a mouse, which is on then
                start(v)
            v.monitor("nmi")
            v.expect("This is a mistake in OctoOS, not yours. What was saved "
                     "is on the disk.\r\nPress Enter to start again.\r\n")
            v.keys("a", "spc", "up")
            for _ in range(3):              # 28 is also the number of Enter
                v.monitor("mouse_move 28 -28")
            v.send("text")
            # A start would clear the screen first.
            v.run_for(1)
            assert "Press Enter to start again." in v.screen()
            v.mark = len(v.out)
            press(v)
            v.expect("OctoOS")
            v.expect(PROMPT, 30)
            assert v.cmd("cat kept.txt") == "text\n"


def test_disk_survives_concurrent_writers(image):
    """A background program and the shell write at the same time. Before
    the kernel was non-preemptible this cross-linked files."""
    names = [f"f{i}.txt" for i in range(30)]
    with VM(image) as v:
        # All at once, so the shell writes back to back, and this computer
        # may be slow.
        v.send("run test/storm.elf &\r" * 2 + "".join(
            f"write {name} contents of {name}\r" for name in names))
        for _ in names:
            v.expect("ok\r\n")
        assert b"storm: " not in v.out[:v.mark], \
            "storm ended too early to test much"
        # It takes turns with the others, who wait for a real disk a lot.
        v.cmd("cat lorem.txt", 60)
        v.wait_for(lambda: v.out.count(b"storm: ") == 2, 60)
        assert b"FAILED" not in v.out
        v.poweroff()
        clean, report = v.fsck()
        assert clean, report
        for name in names:
            assert v.disk_file("/" + name) == f"contents of {name}\n".encode()
        assert v.disk_file("/HELLO.TXT") == \
            b"Hello from the OctoOS filesystem!\n"
        assert v.disk_file("/STORM.TXT") == b"S" * 8192


def test_user_heap(image):
    with VM(image) as v:
        before = v.cmd("ps").split("free frames")[1]
        assert v.cmd("test/memory.elf") == "memory: ok\n"
        assert v.cmd("ps").split("free frames")[1] == before


def test_input_is_taken_while_a_crash_is_reported(image):
    """The kernel has to read while the serial port is busy sending: a real
    one has room for 16 bytes, and what comes after them is lost."""
    here, there = socket.socketpair(socket.AF_UNIX)
    there.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 1)    # soon full
    fd = there.fileno()
    with here, there, VM(image, args=["-chardev", f"socket,id=s,fd={fd}"],
                         fds=(fd,), serial="chardev:s", wait=False) as v:
        there.close()
        here.settimeout(30)

        def read_to(end):
            out = b""
            while not out.endswith(end):
                out += here.recv(1)
            return out

        read_to(b"octo:/> ")
        here.sendall(b"test/crash.elf n\r")
        read_to(b"\npage fault ")            # and now nobody reads on
        time.sleep(0.5)
        for _ in range(40):
            here.sendall(b"x")
        time.sleep(1)
        waiting, = struct.unpack(
            "i", fcntl.ioctl(here, termios.TIOCOUTQ, b"\0" * 4))
        assert not waiting, "the kernel doesn't read its input"
        assert b"-- killed\r\n" in read_to(b"x" * 40)
        assert v.alive()
