"""Disks that OctoOS reaches only through the BIOS, such as USB sticks."""

import array
import fcntl
import os
import random
import re
import shutil
import termios
import time

from octo import FAT_OFFSET, PROMPT, VM, Timeout
from test_net import total
from test_storage import check, layout, look_at_mess, mess, only_harmless, \
    random_bytes, rules_from

STICK = "-drive if=none,id=stick,format=raw,file={} "
PLUG = "-device usb-storage,id=plug,drive=stick,bootindex=1"
# Not for much data: now and then QEMU's UHCI and its BIOS get out of step on a
# fast computer. After 5 seconds the BIOS reports an error, and in the middle
# of a write the stick is good for nothing until the next start. It can even
# happen before the BIOS has read the boot sector.
UHCI = STICK + "-device piix3-usb-uhci " + PLUG
EHCI = STICK + "-device usb-ehci " + PLUG
XHCI = STICK + "-device qemu-xhci " + PLUG
SLOW = XHCI.replace("{}", "{},throttling.bps-total=500000")
MANY_WAITS = XHCI.replace("{}", "{},throttling.iops-total=50")
AHCI = (STICK + "-device ich9-ahci,id=ahci "
        "-device ide-hd,drive=stick,bus=ahci.0,bootindex=1")
DISKS = {
    "USB 1.1": UHCI, "USB 2.0": EHCI, "USB 3.0": XHCI, "SATA": AHCI,
    "Q35": "-M q35 -drive format=raw,file={}",
    "virtio": "-drive if=virtio,format=raw,file={}",
    "second IDE disk": "-drive if=ide,index=1,format=raw,file={}",
}
FAULTY = XHCI.replace("file={}", "werror=report,file.driver=blkdebug,"
                      "file.config={dir}/rules,file.image.filename={}")
MARK = 2047 * 512               # MARK_LBA in the boot sector


def uptime(v):
    """Before it can be something from a program in the background."""
    return float(re.search(r"up (\d+\.\d+) s", v.cmd("uptime", 60))[1])


def read(path):
    with open(path, "rb") as f:
        return f.read()


def may_send(v):
    """Does the serial port ask for more input? (That is RTS, which QEMU
    doesn't care about.)"""
    return int(v.monitor("i /b 0x3fc").split("= ")[1].split()[0], 16) & 2


def test_every_kind_of_disk(image):
    for name, drive in DISKS.items():
        tries = 5 if drive == UHCI else 1       # see there
        while tries:
            tries -= 1
            try:
                use_a_disk(image, name, drive)
                break
            except (AssertionError, Timeout):
                if not tries:
                    raise


def use_a_disk(image, name, drive):
    big = random.Random(1).randbytes(50_000 if drive == UHCI else 300_000)
    with VM(image, drive=drive, setup=lambda v: v.put("/BIG", big)) as v:
        assert v.cmd("disk") == \
            "model: BIOS drive 80h\nsectors: 32768 (16 MiB)\n", name
        assert may_send(v), name        # not while the BIOS works, but again
        assert v.cmd("hello") == "Hello from ring 3!\n", name
        assert v.cmd("cp big docs", 30) == f"{len(big)} bytes copied\n", name
        assert v.cmd("mkdir 'a directory'") == "", name
        assert v.cmd("mv docs 'a directory/the copy'") == "", name
        assert v.cmd("cat lorem.txt | wc > count") == "", name
        assert v.cmd("rm hello.txt") == "", name
        assert v.cmd("cat count").startswith("700 lines"), name
        check(v)
        assert v.disk_file("/a directory/the copy") == big, name
        assert v.disk_file("/hello.txt") is None, name
        v.start()               # and it finds all that again
        assert v.cmd("ls 'a directory'").endswith(
            f"the copy  {len(big)} bytes\n"), name


def test_files_larger_than_the_memory(image):
    big = random_bytes(5 << 20)
    with VM(image, ["-m", "4M"], drive=XHCI,
            setup=lambda v: v.put("/big", big)) as v:
        before = v.cmd("heap")
        assert v.cmd("cp big copy", 60) == f"{len(big)} bytes copied\n"
        assert v.cmd("cat hello.txt >> copy") == ""
        v.cmd("rm big")
        assert v.cmd("cat copy > again", 60) == ""
        assert v.cmd("heap") == before
        check(v)
        assert v.disk_file("/copy") == v.disk_file("/again") == \
            big + v.disk_file("/hello.txt")


def test_all_that_can_happen_to_files_at_once(image):
    with VM(image, drive=XHCI, setup=lambda v: v.mtools("mmd", "::/mess")) \
            as v:
        mess(v, 5, 60)
        v.wait_for(lambda: v.out.count(b"mess ends, 0 bad") == 4, 100)
        v.prompt_until(lambda: "mess" not in v.cmd("ps"))
        v.poweroff()
        assert look_at_mess(v)
        assert v.fsck()[0]


# ---- other disks ------------------------------------------------------------

def test_other_disks_are_left_alone(image):
    """The primary master may be somebody's hard disk. Even if it's an exact
    copy of the stick, or one that OctoOS was started from before."""
    def something_else(v, path):
        with open(path, "wb") as f:
            f.write(random.Random(2).randbytes(1 << 20))
            f.truncate(20 << 20)

    def the_same_code(v, path):
        """Another partition behind OctoOS's own boot sector."""
        shutil.copyfile(v.img, path)
        with open(path, "r+b") as f:
            f.seek(512)
            f.write(random.Random(3).randbytes(4 << 20))

    def a_copy(v, path):
        shutil.copyfile(v.img, path)

    def a_used_copy(v, path):
        with VM(image) as other:
            assert "QEMU HARDDISK" in other.cmd("disk")
            other.poweroff()
            shutil.copyfile(other.img, path)
        shutil.copyfile(path, v.img)        # so both have the same mark

    # The disk at the BIOS's mercy can also be on the same cable.
    second = "-drive if=ide,index=1,format=raw,file={}"
    for make in something_else, the_same_code, a_copy, a_used_copy:
        for drive in XHCI, second.replace("{}", "{},if=none,id=stick") + \
                " -device ide-hd,bus=ide.0,unit=1,drive=stick,bootindex=1":
            def setup(v):
                make(v, v.dir + "/other")
                shutil.copyfile(v.dir + "/other", v.dir + "/before")

            drive = drive.replace("if=ide,index=1,", "") + \
                " -drive if=ide,index=0,format=raw,file={dir}/other"
            with VM(image, drive=drive, setup=setup) as v:
                assert "BIOS drive" in v.cmd("disk"), make
                assert v.cmd("write new.txt on the stick") == "ok\n", make
                assert v.cmd("cp lorem.txt hello.txt").endswith("copied\n")
                assert v.cmd("mkdir d") == "", make
                assert v.cmd("rm lorem.txt") == "", make
                check(v)
                assert v.disk_file("/new.txt") == b"on the stick\n", make
                assert read(v.dir + "/other") == read(v.dir + "/before"), make


def test_started_from_the_ide_disk(image):
    """Then the BIOS isn't needed, whatever else is plugged in."""
    drive = ("-drive if=none,id=ide,format=raw,file={} "
             "-device ide-hd,bus=ide.0,unit=0,drive=ide,bootindex=1 "
             "-drive if=none,id=stick,format=raw,file={dir}/other "
             "-device qemu-xhci -device usb-storage,drive=stick,bootindex=2")

    def setup(v):
        shutil.copyfile(v.img, v.dir + "/other")

    with VM(image, drive=drive, setup=setup) as v:
        assert "QEMU HARDDISK" in v.cmd("disk")
        assert v.cmd("write new.txt here") == "ok\n"
        check(v)
        assert v.disk_file("/new.txt") == b"here\n"
        assert read(v.dir + "/other") == read(image)


# ---- when things go wrong ---------------------------------------------------

def test_a_stick_that_is_pulled_out(image):
    with VM(image, drive=XHCI) as v:
        assert v.cmd("write a.txt safe") == "ok\n"
        v.monitor("device_del plug")
        # The BIOS waits for it for some seconds, several times.
        assert "not saved" in v.cmd("write b.txt gone", 120)
        assert "read error" in v.cmd("cat lorem.txt", 120)
        assert v.cmd("echo still here") == "still here\n"
        check(v)
        assert v.disk_file("/a.txt") == b"safe\n"


def test_a_stick_that_is_pulled_out_in_the_middle_of_a_file(image):
    """There is nothing of the copy then, and what was to be replaced is as
    it was."""
    big = random_bytes(3 << 20)

    def setup(v):
        v.put("/big", big)
        v.put("/keep", b"precious")

    with VM(image, drive=XHCI, setup=setup) as v:
        v.monitor("block_set_io_throttle stick 1000000 0 0 0 0 0")
        v.mark = len(v.out)
        v.send("cp big keep\r")
        # More than one piece of it is on the stick.
        v.wait_for(lambda: read(v.img).count(big[200_000:201_024]) == 2, 30)
        v.monitor("device_del plug")
        text = v.expect(PROMPT, 120)
        assert "error" in text and "copied" not in text, text
        assert v.cmd("echo still here") == "still here\n"
        v.poweroff()
        only_harmless(v, r"", "pulled out")
        assert v.disk_file("/big") == big
        assert v.disk_file("/keep") == b"precious"


def test_a_stick_that_is_exchanged(image):
    """The BIOS gives the new one the number of the old one. Not even a copy
    of the disk is the same, and the right one is accepted again."""
    wrong = "this isn't the disk OctoOS was started from"
    drive = XHCI.replace(PLUG, PLUG + ",removable=on")
    with VM(image, drive=drive) as v:
        assert v.cmd("write a.txt first") == "ok\n"
        other = v.dir + "/other"
        shutil.copyfile(image, other)
        v.monitor(f"change stick {other} raw")
        for line in "write a.txt second", "cat lorem.txt", "mkdir d":
            assert wrong in v.cmd(line), line
        assert read(other) == read(image)
        v.monitor(f"change stick {v.img} raw")
        assert v.cmd("write b.txt third") == "ok\n"
        assert v.cmd("cat a.txt") == "first\n"
        check(v)
        assert v.disk_file("/b.txt") == b"third\n"

    # This time the BIOS says nothing: only the contents are others.
    with VM(image, drive=XHCI) as v:
        assert v.cmd("write a.txt first") == "ok\n"
        v.monitor(f'qemu-io stick "write -P 0 {MARK} 512"')
        v.expect("ops/sec)\n")
        begin = uptime(v)                   # nobody is faster than that
        v.wait_for(lambda: uptime(v) > begin + 0.6)
        for line in "cat lorem.txt", "write a.txt second":
            assert wrong in v.cmd(line), line
        v.poweroff()
        assert v.disk_file("/a.txt") == b"first\n"


def test_a_stick_with_errors(image):
    """Bad sectors, and one that only fails now and then."""
    def rules(find, once=""):
        def setup(v):
            v.put("/BIG.BIN", bytes(100_000))
            with open(v.dir + "/rules", "w") as f:
                f.write('[inject-error]\nevent = "read_aio"\n'
                        f'sector = "{find(v)}"\nerrno = "5"\n{once}')
        return setup

    def in_the_file(v):
        with open(v.img, "rb") as f:
            f.seek(FAT_OFFSET)
            return 2048 + f.read(1 << 24).index(b"line 300 of a") // 512

    with VM(image, drive=FAULTY, setup=rules(in_the_file)) as v:
        assert v.cmd("cat lorem.txt", 60) == "read error\n"
        assert v.cmd("cat hello.txt").startswith("Hello"), "one is enough"
        assert v.cmd("wc big.bin").endswith("100000 bytes\n")
        assert v.cmd("write new.txt fine") == "ok\n"
        check(v)
        assert v.disk_file("/new.txt") == b"fine\n"

    # Small reads take their neighbours with them. An error in one of those
    # is no error, here in the last sector of the root directory's line.
    def beside(v):
        return 2048 + layout(v)[1] // 512 // 8 * 8 + 7

    with VM(image, drive=FAULTY, setup=rules(beside)) as v:
        assert "hello.txt" in v.cmd("ls", 60)
        assert v.cmd("cat hello.txt", 60).startswith("Hello")
        check(v)

    with VM(image, drive=FAULTY, setup=rules(in_the_file,
                                             'once = "on"\n')) as v:
        assert v.cmd("cat lorem.txt").count("\n") == 700


def test_a_bad_sector_that_recovers(image):
    """Before that, its neighbours were read one by one. Afterwards nothing
    may be kept twice: only one of the two would be changed by a write."""
    for n in 14, 15, 16:            # OctoOS keeps 16 pieces of the disk
        def setup(v):
            v.mtools("mmd", "::/D")
            for i in range(2 * n):
                v.put(f"/D/{i}", b"x")
            for i in range(0, 2 * n, 2):
                v.mtools("mdel", f"::/D/{i}")
            for i in range(12):     # the directory has two sectors
                v.put(f"/{i}", b"")
            v.put("/PIECES", b"." * n * layout(v)[3])   # goes to the gaps
            bad = 2048 + layout(v)[1] // 512 // 8 * 8 + 7
            with open(v.dir + "/rules", "w") as f:
                f.write('[inject-error]\nevent = "read_aio"\nerrno = "5"\n'
                        f'sector = "{bad}"\nonce = "on"\n' * 3)

        with VM(image, drive=FAULTY, setup=setup) as v:
            assert "PIECES" in v.cmd("ls", 60)
            assert v.cmd("write hello.txt new") == "ok\n"
            v.cmd("ls")
            v.cmd("cat pieces")     # so these are kept, and little else
            assert v.cmd("cat hello.txt") == "new\n", n
            check(v)


READ_ONLY = "the disk can only be read (is it write-protected?)\n"


def test_a_stick_that_refuses_to_write(image):
    def setup(v):
        shutil.copyfile(v.img, v.dir + "/before")
        with open(v.dir + "/rules", "w") as f:
            f.write(rules_from("write_aio", 1,
                               'iotype = "write"\nerrno = "5"\n'))

    # One that is write-protected gets no mark, either. That's known then,
    # and the only thing that is said.
    for drive in FAULTY, XHCI.replace("file={}", "readonly=on,file={}"):
        with VM(image, drive=drive, setup=setup) as v:
            for line in ("write new.txt x", "rm lorem.txt", "mkdir d",
                         "mv lorem.txt 'a long name'", "echo x > hello.txt",
                         "echo x >> hello.txt", "cp hello.txt lorem.txt"):
                out = v.cmd(line, 60)
                if drive == FAULTY:
                    assert "error" in out, line
                else:
                    assert out.startswith(READ_ONLY), (line, out)
                    assert out[len(READ_ONLY):] in (
                        "", "cp: cannot write lorem.txt\nexit code 1\n"), out
                assert v.cmd("cat hello.txt").startswith("Hello"), line
                assert v.cmd("cat lorem.txt").count("\n") == 700, line
            v.poweroff()
            assert read(v.img)[FAT_OFFSET:] == \
                read(v.dir + "/before")[FAT_OFFSET:]


def test_a_script_on_a_stick_that_cannot_be_written(image):
    """It goes on after a line that can't write its file, as after a mkdir,
    or /startup would get nowhere."""
    def setup(v):
        v.put("/script", b"echo a\necho x > new\nls >> new\nmkdir d\n"
                         b"echo b\nwc < new\necho never\n")

    drive = XHCI.replace("file={}", "readonly=on,file={}")
    with VM(image, drive=drive, setup=setup) as v:
        assert v.cmd("do script", 60) == "a\n" + READ_ONLY * 3 + "b\n" \
            "no such file or directory: /new\nscript: stopped at line 6\n"


def test_a_stick_without_a_mark(image):
    """If the boot sector can't write it, nothing else is written, either:
    the next stick would look the same."""
    def setup(v):
        with open(v.dir + "/rules", "w") as f:
            f.write('[inject-error]\nevent = "write_aio"\n'
                    'iotype = "write"\nerrno = "5"\n')
        shutil.copyfile(image, v.dir + "/other")    # zeros where it is

    drive = FAULTY.replace(PLUG, PLUG + ",removable=on")
    with VM(image, drive=drive, setup=setup) as v:
        assert b"disk: can't write to it, only read" in v.out
        assert v.cmd("cat hello.txt").startswith("Hello")
        assert v.cmd("write new.txt x", 60) == READ_ONLY
        v.monitor(f"change stick {v.dir}/other raw")
        assert v.cmd("write new.txt x", 60) == READ_ONLY
        v.poweroff()
        assert read(v.dir + "/other") == read(image)


# ---- a long day -------------------------------------------------------------

def test_input_that_waits_for_the_bios(image):
    """The clock goes on meanwhile. That doesn't make a pause in what is
    pasted, or a Tab in it would be taken for the key."""
    drive = EHCI.replace("file={}", "file={},throttling.iops-total=20")
    text = " ab" * 60
    with VM(image, drive=drive) as v:
        for i in range(6):          # so the calls come at any point of it
            pasted = f"echo {'x' * i}." + text.replace(" ", "\t")
            v.send(f"cat hello.txt > copy\r{pasted}\r")
        v.send("echo end\r")
        said = v.expect("\nend\r\n", 60)
        for i in range(6):
            assert f"\n{'x' * i}.{text}\n" in said, (i, said)


def test_a_paste_while_a_slow_disk_is_busy(image):
    """What there is no room for waits for longer than a second. It isn't the
    program's fault that it can't read then. (With KVM the second disk takes
    its time not only between the sectors, but also for each of them.)"""
    text = "".join(f"line {i} of the paste\r" for i in range(250))
    ide = "-drive format=raw,file={},throttling.bps-total=250000"
    for drive, size in (MANY_WAITS, 1000), (ide, 500):
        with VM(image, drive=drive) as v:
            # If this computer stalls for a second, that does count.
            for _ in range(3):
                v.send(f"test/timing.elf w {size}\r")
                v.expect("waiting", 30)
                v.send(text)
                v.expect("written", 60)
                v.send("\x04")
                said = v.expect(PROMPT)
                if total(text.encode()) in said:
                    break
            assert total(text.encode()) in said, said


def test_who_sends_is_asked_to_wait(image):
    """When there is room for only a few bytes, also between two calls of the
    BIOS. And to go on when there is more, or if the program in front never
    makes any: it might be Ctrl-C that comes."""
    def unsent():
        n = array.array("i", [0])
        fcntl.ioctl(v.proc.stdin, termios.FIONREAD, n)
        return n[0]

    with VM(image, drive=MANY_WAITS,
            setup=lambda v: v.put("/BIG", bytes(600_000))) as v:
        def type_ahead(line, says):
            v.mark = len(v.out)
            v.send(line + "\r")
            v.expect(says)
            v.send("x" * 4070)          # of 4096
            v.wait_for(lambda: not unsent())

        type_ahead("cat big > copy", "> copy")
        for _ in range(1000):
            if may_send(v):
                time.sleep(0.2)         # maybe the shell has just read it
                assert PROMPT.search(v.out, v.mark)
                break
        v.expect(PROMPT, 30)
        v.wait_for(lambda: may_send(v))
        v.send("\x03")
        v.expect(PROMPT)

        type_ahead("test/spin.elf", "spinning")
        v.wait_for(lambda: may_send(v))
        v.send("\x03")
        v.expect(PROMPT)


def test_ctrl_c_after_a_lot_of_input(image):
    """There is no room for it, and the program in front keeps the disk busy
    all the time. That would take more than a minute, but it is stopped."""
    slow = "-drive format=raw,file={},throttling.iops-total=50"
    with VM(image, drive=slow) as v:
        v.send("test/storm.elf\r")
        v.expect("storm.elf")
        v.send("x" * 4500 + "\x03")
        said = v.expect(PROMPT, 120)
        assert "storm: " not in said, said


def test_everything_at_once(image):
    """Programs that write in the background, copying, typing on both
    keyboards, and the clock stays right."""
    big = random.Random(4).randbytes(500_000)
    with VM(image, drive=EHCI, setup=lambda v: v.put("/BIG", big)) as v:
        start, before = time.time(), uptime(v)
        v.cmd("run test/storm.elf &")
        for i in range(4):
            assert "500000 bytes copied\n" in v.cmd(f"cp big copy{i}", 120)
            v.cmd(f"write note{i} written meanwhile", 60)
            v.mark = len(v.out)
            v.keys(*"echo", "spc", *f"typed{i}", "ret")
            v.expect(f"\ntyped{i}\r\n", 30)
            v.expect(PROMPT, 30)
        v.wait_for(lambda: b"storm: finished\r\n" in v.out, 240)
        v.send("echo and now\r")            # below what storm has said
        v.expect("\nand now\r\n")
        v.expect(PROMPT)
        after, took = uptime(v), time.time() - start
        # Ticks can get lost on a busy computer, but not many.
        assert took * 0.8 - 1 < after - before < took * 1.02 + 0.5, \
            (after - before, took)
        check(v)
        for i in range(4):
            assert v.disk_file(f"/copy{i}") == big
            assert v.disk_file(f"/note{i}") == b"written meanwhile\n"
        assert v.disk_file("/storm.txt") == b"S" * 8192


# ---- BIOSes that aren't as nice as QEMU's -----------------------------------

TICKS, DEAF, FAIL, MESS, BIG, NO_INFO, GREEDY, RENUMBER = \
    1, 2, 4, 8, 16, 32, 64, 128


def odd_bios(image, odd):
    """Prepare a disk whose boot sector changes the BIOS: see oddbios.asm."""
    def setup(v):
        path = os.path.join(os.path.dirname(image), "test", "oddbios.bin")
        code = read(path)
        with open(v.img, "r+b") as f:
            own = f.read(512)
            f.seek(0)
            f.write(code[:3] + bytes([odd]) + code[4:440] + own[440:])
            f.seek(2045 * 512)
            f.write(code[512:] + own)
    return setup


def test_an_odd_bios(image):
    """It checks what the kernel gives it, counts its own ticks, has the
    interrupts off for long, fails now and then, and leaves everything in a
    mess. Nobody must notice, except that it takes longer."""
    for odd in FAIL | MESS, TICKS | DEAF | FAIL | MESS:
        with VM(image, drive=AHCI, setup=odd_bios(image, odd)) as v:
            for _ in range(3):
                start, before = time.time(), uptime(v)
                assert v.cmd("cat lorem.txt", 60).count("\n") == 700, odd
                assert v.cmd("cp lorem.txt copy.txt", 120) == \
                    "38392 bytes copied\n", odd
                v.send("test/fpu.elf hold 1\r")
                v.expect("hold 1")
                v.keys(*"echo", "spc", *"typed", "ret")
                v.expect("hold 1: ok", 60)
                v.expect("\ntyped\r\n", 60)
                v.cmd("")
                after, took = uptime(v), time.time() - start
                assert after - before < took * 1.02 + 0.5, \
                    (odd, after - before, took)
                # A busy computer can stop the whole machine for a while.
                if after - before > took * 0.9 - 1:
                    break
            else:
                raise AssertionError((odd, after - before, took))
            check(v)
            assert v.disk_file("/copy.txt") == v.disk_file("/lorem.txt"), odd


def test_a_bios_that_renumbers_its_drives(image):
    """It could do so when a stick is gone, even between two writes that
    follow each other at once. Then the number means somebody's hard disk."""
    def setup(v):
        odd_bios(image, RENUMBER)(v)
        shutil.copyfile(image, v.dir + "/other")

    drive = AHCI + (" -drive if=none,id=other,format=raw,file={dir}/other "
                    "-device ide-hd,drive=other,bus=ahci.1,bootindex=2")
    with VM(image, drive=drive, setup=setup) as v:
        assert "this isn't the disk" in v.cmd("cp lorem.txt copy.txt")
        assert "this isn't the disk" in v.cmd("write new.txt x")
        v.poweroff()
        assert read(v.dir + "/other") == read(image)


def test_what_the_bios_says_about_the_disk(image):
    with VM(image, drive=AHCI, setup=odd_bios(image, NO_INFO)) as v:
        assert "sectors: 32768" in v.cmd("disk")
        assert v.cmd("write new.txt fine") == "ok\n"
        check(v)
    for odd, why in ((BIG, b"can't use sectors of 4096 bytes"),
                     (GREEDY, b"the BIOS leaves too little memory")):
        with VM(image, drive=AHCI, setup=odd_bios(image, odd)) as v:
            assert b"disk: " + why in v.out, v.tail()
            assert v.cmd("ls") == "no filesystem mounted\n"
            assert v.cmd("disk") == "no drive detected\n"


def test_something_else_where_the_kernel_should_be(image):
    """As on a disk with other sectors, or if the BIOS gives a wrong number
    for the disk: then there is nothing to be run, nor to be written to."""
    def setup(v):
        v.poke(512 + 4 - FAT_OFFSET, b"Olga")
        shutil.copyfile(v.img, v.dir + "/before")

    with VM(image, drive=XHCI, setup=setup, wait=False) as v:
        v.wait_for(lambda: "OctoOS: disk read error" in v.screen(), 30)
        assert read(v.img) == read(v.dir + "/before")
