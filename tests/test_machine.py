"""Unusual machines, and programs that aren't what they claim to be."""

import struct
import time

from octo import FAT_OFFSET, VM, PROMPT, utf8

HELLO = "Hello from ring 3!\n"


def test_memory_sizes(image):
    for size in ("6M", "8M", "16M", "3G"):
        with VM(image, args=["-m", size]) as v:
            assert v.cmd("run bin/hello.elf") == HELLO, size
            assert v.cmd("cat lorem.txt").count("\n") == 700, size


def test_far_too_little_memory(image):
    with VM(image, args=["-m", "6M"]) as v:
        assert "memory" in v.cmd("test/memory.elf")
        assert v.cmd("run bin/hello.elf") == HELLO


def test_no_serial_port(image):
    with VM(image, serial="none", wait=False) as v:
        v.wait_for(lambda: "octo:/>" in v.screen())
        v.keys(*"ls", "ret")
        v.wait_for(lambda: any("hello.txt" in line for line in v.screen()))


def no_filesystem(v):
    """Make the only partition one of another kind."""
    v.poke(446 + 4 - FAT_OFFSET, b"\x83")


def test_no_filesystem(image):
    with VM(image, setup=no_filesystem) as v:
        assert b"no FAT16 partition found" in v.out
        assert v.cmd("echo up") == "up\n"
        for line in ("ls", "cat x", "write x y", "rm x", "mkdir x", "cd x",
                     "echo a > x"):
            assert v.cmd(line) == "no filesystem mounted\n", line
        assert "unknown command" in v.cmd("hello")


def test_peek_stays_in_mapped_memory(image):
    with VM(image) as v:
        for where in ("10000000", "fffffff0", "0ffffff0 64"):
            assert v.cmd("peek " + where) == "not mapped\n"
        assert "usage" in v.cmd("peek 123456789")
        assert "55 aa" in v.cmd("peek 7c00 512")


def elf(phoff=52, phnum=1, offset=84, filesz=2, memsz=2, vaddr=0x40000000,
        entry=0x40000000, code=b"\xeb\xfe"):
    header = struct.pack("<16sHHIIIIIHHHHHH", b"\x7fELF\x01\x01\x01", 2, 3, 1,
                         entry, phoff, 0, 0, 52, 32, phnum, 40, 0, 0)
    return header + struct.pack("<8I", 1, offset, vaddr, vaddr, filesz,
                                memsz, 7, 4096) + code


def test_malformed_executables(image):
    exit7 = b"\xb8\x01\x00\x00\x00\xbb\x07\x00\x00\x00\xcd\x80"
    n = len(exit7)
    good = elf(filesz=n, memsz=n, code=exit7)
    bad = [
        good[:40], good[:60],
        elf(phoff=0xFFFFFFE0), elf(phoff=0xFFFFFFFF), elf(phnum=0xFFFF),
        elf(phnum=0), elf(offset=0xFFFFFF00, filesz=0x200, memsz=0x200),
        elf(offset=80, filesz=0xFFFFFFFF, memsz=0xFFFFFFFF),
        elf(vaddr=0x10000), elf(vaddr=0xFFFFF000, memsz=0x2000),
        elf(memsz=0x400000), elf(filesz=2, memsz=1), elf(entry=0x10000),
    ]

    def setup(v):
        v.put("/GOOD.ELF", good)
        for i, data in enumerate(bad):
            v.put(f"/BAD{i}.ELF", data)

    with VM(image, setup=setup) as v:
        assert v.cmd("good.elf") == "exit code 7\n"
        before = v.cmd("ps"), v.cmd("heap")
        for i in range(len(bad)):
            assert v.cmd(f"bad{i}.elf") == "not a valid executable\n", i
        assert (v.cmd("ps"), v.cmd("heap")) == before


def test_a_machine_that_cannot_switch_itself_off(image):
    """It isn't said too early: others need a moment to do it."""
    with VM(image, args=["-machine", "acpi=off"]) as v:
        start = time.time()
        v.send("shutdown\r")
        v.expect("shutting down...\r\nThis computer can't switch itself off")
        assert time.time() - start > 0.5 and v.alive()


def test_big_paste(image):
    with VM(image) as v:
        lines = [f"echo line {i} of a long paste" for i in range(100)]
        v.mark = len(v.out)
        v.send("".join(line + "\r\n" for line in lines))
        for i in range(100):
            v.expect(f"\nline {i} of a long paste\r\n")
        v.expect(PROMPT)
        assert "line too long" in v.cmd("echo " + "x" * 300)


def test_other_input_is_not_taken_for_keys(image):
    with VM(image) as v:
        v.cmd("echo first")
        # A curly quote contains the byte 0x80.
        assert v.cmd(utf8("echo it\u2019s")) == utf8("it\u2019s\n")
        v.send("\x1b")                          # a lone Esc
        assert v.cmd("echo two") == "two\n"
        v.keys("esc", "e", "c", "h", "o", "spc", "kp_7", "alt-x", "kp_enter")
        assert "7" in v.expect(PROMPT)
