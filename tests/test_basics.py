"""The documented everyday behaviour, over serial and on the VGA screen."""

from octo import VM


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
        assert "DOCS" not in v.cmd("ls")
        v.poweroff()
        clean, report = v.fsck()
        assert clean, report


def test_programs(image):
    with VM(image) as v:
        assert v.cmd("run bin/hello.elf") == "Hello from ring 3!\n"
        assert v.cmd("run bin/wc.elf lorem.txt") == \
            "700 lines, 7700 words, 38392 bytes\n"
        v.send("run bin/greet.elf\r")
        v.expect("What is your name? ")
        v.send("Octavia\r")
        v.expect("Hello, Octavia!")
        assert "not a valid executable" in v.cmd("run hello.txt")


def test_background_program_interleaves(image):
    with VM(image) as v:
        v.cmd("run bin/ticker.elf &")
        assert "ticker.elf" in v.cmd("ps")
        assert v.cmd("echo still here").endswith("still here\n")
        v.expect("ticker done")
        assert "exited (0)" in v.cmd("echo x") + v.cmd("echo y")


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
