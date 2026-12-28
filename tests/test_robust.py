"""Programs must not be able to crash the kernel or damage the disk."""

from octo import VM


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
