"""Sleeping, waiting for input with a time limit, and the PC speaker."""

import os
import re
import struct
import time
from datetime import datetime, timedelta

from octo import PROMPT, VM

CTRL_C, CTRL_D = "\x03", "\x04"


def others_took(v, enough):
    """How many percent of the time a program that wants all of it lost to
    others. A busy computer can take some from the whole machine, so more
    than enough is measured again."""
    for _ in range(5):
        took = int(re.search(r"others took (\d+)%", v.cmd(
            "test/timing.elf o 200", 30))[1])
        if took <= enough:
            break
    return took


def test_sleep(image):
    with VM(image) as v:
        for n in (0, 1, 50):
            slept = int(v.cmd(f"test/timing.elf s {n}").split()[1])
            assert n <= slept <= n + 50, (n, slept)
        for line, least in (("sleep 0", 0), ("sleep 1", 1), ("sleep .25", .25),
                            ("sleep 0.50000", .5), ("sleep 1. ", 1)):
            t = time.time()
            assert v.cmd(line) == "", line
            assert time.time() - t >= least * 0.9, line
        for line in ("sleep", "sleep x", "sleep -1", "sleep .", "sleep 1 2",
                     "sleep 1.5s", "sleep 10000001", "sleep 99999999999999999"):
            assert "usage: sleep" in v.cmd(line), line


def test_sleeping_programs_take_no_time(image):
    with VM(image) as v:
        for _ in range(5):
            v.cmd("sleep 1000 &")
        assert "blocked" in v.cmd("ps")
        assert others_took(v, 10) <= 10
        v.spin()                            # this one does
        assert others_took(v, 10) >= 40


def test_ending_a_sleep(image):
    with VM(image) as v:
        v.send("sleep 1000\r")
        v.expect("\n")
        v.send(CTRL_C)
        v.expect("^C\r\n")
        v.expect(PROMPT)
        pid = re.search(r"\[(\d+)\]", v.cmd("sleep 1000 &"))[1]
        assert f"[{pid}] sleep killed" in v.cmd("kill " + pid)
        assert v.cmd("ps").count("\n") == 3


def waitkey(v, line, *keys):
    """Run the test program; returns what waitkey gave, after how many ticks,
    and what it read then."""
    v.mark = len(v.out)
    v.send(f"test/timing.elf {line}\r")
    v.expect("waiting\r\n")
    for key in keys:
        v.send(key)
        time.sleep(0.1)
    text = v.expect(PROMPT)
    got, ticks = re.search(r"waitkey (-?\d+) after (\d+)", text).groups()
    read = re.search(r"read (\d+):([ 0-9a-f]*) after", text)
    data = bytes.fromhex("".join(b.zfill(2) for b in read[2].split())) \
        if read else None
    assert not read or int(read[1]) == len(data)
    return int(got), int(ticks), data


def test_waiting_for_the_console(image):
    with VM(image) as v:
        def nothing(line, ticks, *keys):
            got, after, data = waitkey(v, line, *keys)
            assert got == 0 and data is None, (line, got, data)
            assert ticks <= after <= ticks + 50, (line, after)

        # Whole lines, as read() gives them,
        nothing("k 0", 0)
        nothing("k 40", 40)
        nothing("k 100", 100, "a", "b")
        assert waitkey(v, "k 1000", "ab", "c\x7f", "\r")[::2] == (1, b"ab\n")
        assert waitkey(v, "k -", "ab", "\r")[::2] == (1, b"ab\n")
        assert waitkey(v, "k 1000", CTRL_D)[::2] == (1, b"")
        # or single keys.
        nothing("r 0", 0)
        nothing("r 40", 40)
        for key in ("a", "\r", CTRL_C, CTRL_D):
            assert waitkey(v, "r 1000", key)[::2] == (1, key.encode()), key
        assert waitkey(v, "r -", "x")[::2] == (1, b"x")

        v.send("test/timing.elf k -\r")
        v.expect("waiting\r\n")
        v.send(CTRL_C)
        v.expect("^C\r\n")
        v.expect(PROMPT)


def test_waiting_in_the_background(image):
    """What is typed there is for the shell."""
    with VM(image) as v:
        v.cmd("test/timing.elf k 100 &")
        v.send("echo mine\r")
        v.expect("\nmine\r\n")
        v.expect("waitkey 0 after 1")

        # Until it comes to the front
        v.cmd("test/timing.elf k - &")
        v.send("echo mine\r")
        v.expect("\nmine\r\n")
        v.send("fg\r")
        v.expect("\n")
        v.send("yours\r")
        v.expect("waitkey 1 after")
        v.expect("read 6: 79 6f")
        v.expect(PROMPT)


def test_waiting_for_files_and_pipes(image):
    with VM(image) as v:
        hello = b"Hello from the OctoOS filesystem!\n"
        for line in ("k 0 < hello.txt", "k - < hello.txt"):
            assert waitkey(v, line)[::2] == (1, hello), line
        assert waitkey(v, "c 100")[::2] == (-1, None)

        assert "waitkey 1 after" in v.cmd("cat hello.txt | test/timing.elf k -")
        out = v.cmd("sleep 1 | test/timing.elf k 20")
        assert re.search(r"waitkey 0 after [2-6]\d\n", out), out
        # The end of the input is something, too.
        out = v.cmd("sleep .5 | test/timing.elf k 1000")
        assert re.search(r"waitkey 1 after \d{2,3}\nread 0:", out), out
        out = v.cmd("test/timing.elf s 50 | test/timing.elf k 1000")
        assert re.search(r"waitkey 1 after \d{2,3}\nread 9:", out), out


def speaker(v):
    """Is it on?"""
    return int(v.monitor("i /b 0x61").split("= ")[1].split()[0], 16) & 3 == 3


def test_a_tone_ends_with_the_program(image):
    with VM(image) as v:
        assert not speaker(v)

        def sounds(line):
            v.mark = len(v.out)
            v.send(line + "\r")
            v.expect("tone 0\r\n")
            assert speaker(v), line

        sounds("test/timing.elf t 440 100")         # by itself,
        v.expect(PROMPT)
        assert not speaker(v)
        for key in CTRL_C, "\x1c":                  # stopped,
            sounds("test/timing.elf t 440 10000")
            v.send(key)
            v.expect("^C\r\n")
            v.expect(PROMPT)
            assert not speaker(v)
        sounds("test/timing.elf f 440")             # or crashed
        v.expect("page fault")
        v.expect(PROMPT)
        assert not speaker(v)

        # Another one of the pipeline is still there.
        v.send("test/timing.elf t 440 100 | test/raw.elf\r")
        v.wait_for(lambda: speaker(v))
        v.wait_for(lambda: not speaker(v))
        v.send("x")
        v.expect("key 78")
        v.expect(PROMPT)

        # The program goes on, but not in front.
        out = v.cmd("cat lorem.txt | test/timing.elf b 440 10000 &")
        assert "tone 0\n" in out
        assert not speaker(v)
        v.wait_for(lambda: b"read all" in v.out)
        v.send("ps\r")
        assert "timing.elf" in v.expect("free frames")
        v.send("test/timing.elf t 440 0 &\r")
        v.expect("tone -1\r\n")
        v.expect("tone -1\r\n")            # the prompt can be anywhere here
        v.send("echo go on\r")
        v.expect("\ngo on\r\n")
        v.expect(PROMPT)

        # What the chip can't do
        for hz in 1, 19, 20001, 4294967295:
            assert "tone -1\ntone -1\n" in v.cmd(f"test/timing.elf t {hz} 0")


def test_the_pitch_of_a_tone(image):
    wav = ("-drive format=raw,file={} -audiodev wav,id=snd,path={dir}/wav "
           "-machine pcspk-audiodev=snd")
    with VM(image, drive=wav) as v:
        for hz in 440, 1000:
            assert v.cmd(f"test/timing.elf t {hz} 100") == "tone 0\ntone 0\n"
        v.poweroff()
        with open(os.path.join(v.dir, "wav"), "rb") as f:
            header, data = f.read(44), f.read()
        channels, rate = struct.unpack("<HI", header[22:28])
        sound = struct.unpack(f"<{len(data) // 2}h", data[:len(data) & ~1])
        sound = sound[::channels]
        # The file goes on only while there is a tone.
        up = [i for i in range(1, len(sound)) if sound[i - 1] <= 0 < sound[i]]
        periods = [b - a for a, b in zip(up, up[1:])]
        heard = {hz: sum(abs(p - rate / hz) < 1.5 for p in periods)
                 for hz in (440, 1000)}
        assert heard[440] > 200 and heard[1000] > 450, (heard, periods)
        assert len(periods) - sum(heard.values()) < 10, (heard, periods)


def boot_at(image, time, *settings):
    """The time of the computer, and how it is put right."""
    return VM(image, ["-rtc", f"base={time}"], setup=lambda v: v.put(
        "/settings", "".join(f"clock {line}\n" for line in settings).encode()))


def is_about(text, want):
    """The time in the text is this one, or some minutes later: nobody knows how
    long this computer has needed since then."""
    day, hour, rest = re.search(
        r"(\d{4}-\d\d-\d\d) +(\d+)(:\d\d(?::\d\d)?)", text).groups()
    late = datetime.fromisoformat(f"{day} {int(hour):02}{rest}") - \
        datetime.fromisoformat(want)
    return timedelta(minutes=-1) < late < timedelta(minutes=10)


def test_the_clock_is_put_right(image):
    """With a difference, over the end of a day, a month and a year."""
    for time, line, want in (
            ("2026-12-31T22:10:00", "+2:00", "2027-01-01 00:10:00"),
            ("2027-01-01T01:10:00", "-1:15", "2026-12-31 23:55:00"),
            ("2028-03-01T05:00:00", "-23:30", "2028-02-29 05:30:00"),
            ("2027-02-28T05:00:00", "+23:30", "2027-03-01 04:30:00"),
            ("2028-02-28T12:00:00", "+12", "2028-02-29 00:00:00"),
            ("2027-05-31T23:59:30", "0:01", "2027-06-01 00:00:30"),
            ("2027-05-31T12:00:00", "+0:00", "2027-05-31 12:00:00")):
        with boot_at(image, time, line) as v:
            assert is_about(v.cmd("date"), want), (time, line)
            # Files and programs have the same.
            v.cmd("echo x > new.txt")
            assert is_about(v.cmd("test/calls.elf t"), want), (time, line)
            v.poweroff()
            file = v.mtools("mdir", "::/NEW.TXT").decode()
            assert is_about(file, want), file


def test_a_clock_that_makes_no_sense(image):
    """The file says so at the start, and the last good line counts."""
    wrong = ("+23:31", "-24", "+1:60", "+2:0", "+2:", ":30", "+", "two",
             "+100", "+2:00:00", "2:00 x", "--2", "+1:5x")
    with boot_at(image, "2027-01-02T10:00:00", "+1:30", *wrong) as v:
        for n in range(len(wrong)):
            assert f"/settings: line {n + 2} makes no sense" in v.tail(4000), \
                wrong[n]
        assert "line 1 " not in v.tail(4000)
        assert is_about(v.cmd("date"), "2027-01-02 11:30:00")


def test_date_sets_nothing(image):
    """But says what does."""
    with VM(image) as v:
        for line in "date 2027-01-02", "date +2", "date x":
            assert "System > Settings" in v.cmd(line), line
            assert "clock +2:00" in v.cmd(line), line
