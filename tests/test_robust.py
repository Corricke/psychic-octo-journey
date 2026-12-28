"""Programs must not be able to crash the kernel or damage the disk."""

import fcntl
import socket
import struct
import termios
import time

from octo import PROMPT, VM
from test_edit import QUIT, Editor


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


def test_disk_survives_concurrent_writers(image):
    """A background program and the shell write at the same time. Before
    the kernel was non-preemptible this cross-linked files."""
    names = [f"f{i}.txt" for i in range(30)]
    with VM(image) as v:
        v.cmd("run test/storm.elf &")
        v.cmd("run test/storm.elf &")
        # Several lines at a time, so the shell writes back to back.
        for i in range(0, len(names), 5):
            v.mark = len(v.out)
            for name in names[i:i + 5]:
                v.send(f"write {name} contents of {name}\r")
            for _ in range(5):
                v.expect("ok\r\n")
        assert b"storm: " not in v.out, "storm ended too early to test much"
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
