"""The window for settings, the file that keeps them, and starting with the
desktop."""

import re

from desktop import (AWAY, SMALL, SYSTEM, answer, choose, open_menu, place,
                     reads, see, start)
from octo import PROMPT, VM
from test_complete import abandon, line
from test_desktop import RTC
from test_files import says
from test_make import ROOT
from test_screen import ELSEWHERE
from test_scripts import CTRL_C, boot
from test_storage import FAULTY, check, fill
from test_time import speaker
from test_usb import XHCI

STARTING = "Starting the windows. Any key now keeps the text screen.\n"
BOTH = ("Running /startup, then the windows. Any key now skips both, "
        "Ctrl-C stops it.\n")
LAYOUTS = {"us": "USA", "us-intl": "USA, international",
           "uk": "United Kingdom", "de": "Germany, Austria",
           "ch": "Switzerland (German)", "fr": "France", "es": "Spain",
           "it": "Italy"}
BOXES = "Sound", "Start with the windows"
# What the window offers, from the left, by the numbers in draw.c.
GROUNDS = [0, 5, 4, 3, 2, 1, 8, 13, 14, 15]
GREY = 3
LONGEST = 4096
MARK = b"\xef\xbb\xbf"            # what some editors begin a text with
LASTS = "What you choose lasts only until the", \
    "computer is switched off, because the", "file “settings” can't be written."


def patterns():
    """The rows of eight dots of each, as in draw.c."""
    source = (ROOT / "user/desktop/draw.c").read_text()
    table = source[source.index("patterns[PATTERNS][8] = {"):]
    rows = re.findall(r"\{((?: 0x..,?){8}) \}", table)
    return [[f"{int(byte, 16):08b}".replace("1", "#").replace("0", ".")
             for byte in row.replace(",", "").split()] for row in rows]


def ground(v):
    """The number of the pattern between the two icons."""
    v.settle()
    seen = [row[456:504] for row in v.picture()[104:248]]
    return next(n for n, rows in enumerate(patterns())
                if seen == [row * 6 for row in rows] * 18)


def open_settings(v):
    choose(v, "System", "Settings…")
    assert place(v, "Settings")


def mark(picture, what):
    """The middle of the round or square mark at the left of a name, or of
    the swatch for a background."""
    if isinstance(what, int):
        x, y = SYSTEM.find(picture, "Background")[0]
        return x + 12 + 31 * GROUNDS.index(what), y + 33
    x, y = SYSTEM.find(picture, what)[0]        # USA is there twice
    return x - 13, y + 3


def chosen(v):
    """All that has its mark, or for a swatch a frame around it."""
    v.move_to(*AWAY)
    v.settle()
    picture = v.picture()
    found = []
    for what in (*LAYOUTS.values(), *BOXES, *GROUNDS):
        x, y = mark(picture, what)
        if picture[y - 15 * isinstance(what, int)][x] == "#":
            found.append(what)
    return found


def click(v, what):
    v.click(*mark(v.picture(), what))
    v.move_to(*AWAY)
    v.settle()


def outline_is_seen(v, n):
    """Drag the window so that the right side of its outline is on the ground.
    There it turns round every dot, or on the grey one is black."""
    x, y = place(v, "Settings")
    before = v.picture()
    v.move_to(x, y)
    v.button(1)
    v.move_to(x + 60, y)
    v.settle()
    now = v.picture()
    v.move_to(x, y)
    v.button(0)
    v.move_to(*AWAY)
    rows = range(100, 260)
    return any(all(now[y][x] == "#" if n == GREY else now[y][x] != before[y][x]
                   for y in rows) for x in range(370, 450))


def text_screen(v):
    """From the desktop to the text, with an empty line."""
    open_menu(v, "System")
    v.click(*place(v, "Text Screen"))
    v.wait_for(v.is_text)
    v.expect("Type 'desktop' to go back to the windows.")
    v.expect(PROMPT)


def windows(v):
    """The computer has been switched on: wait for the desktop."""
    v.expect(ELSEWHERE.replace("\n", "\r\n"), 30)
    v.wait_for(lambda: v.screen_state()["quiet"] > 0 and
               not see(v, "Welcome to OctoOS."), 30)
    v.settle()


def switch_on(v, *files):
    """Start again, with other files. Returns what comes before the first
    prompt."""
    if v.alive():
        v.poweroff()
    for path, data in files:
        v.put(path, data)
    return boot(v)


# ---- the window -------------------------------------------------------------

def types_z(v):
    """The key between T and U on the American keyboard makes a Z."""
    choose(v, "OctoOS", "Notes")
    v.press("h", "e", "y")
    assert place(v, "hez", SMALL)
    v.press("ctrl-w")
    answer(v, "Don't Save")


def tone(v):
    """Start a program that makes one. Can it be heard? It never knows."""
    v.send("test/timing.elf t 440 10000\r")
    v.expect("tone 0\r\n")
    return speaker(v)


def end(v):
    v.send(CTRL_C)
    v.expect("^C\r\n")
    v.expect(PROMPT)


def test_everything_at_once(image):
    with VM(image, args=RTC) as v:
        start(v)
        assert ground(v) == GREY
        open_settings(v)
        assert chosen(v) == ["USA", "Sound", GREY]

        # Nothing happens before the button is let go on the same thing, or
        # with what is chosen already.
        picture = v.picture()
        v.drag(*mark(picture, "Italy"), *mark(picture, "Spain"))
        v.drag(*mark(picture, "Sound"), *AWAY)
        for what in "USA", GREY:
            click(v, what)
        assert chosen(v) == ["USA", "Sound", GREY]
        assert "no such file" in v.cmd("cat settings")

        click(v, "Germany, Austria")
        assert chosen(v) == ["Germany, Austria", "Sound", GREY]
        assert v.cmd("cat settings") == "keyboard de\n"
        types_z(v)
        # The shell can change it, too, but not for good.
        for name, country in LAYOUTS.items():
            assert v.cmd("keys " + name).split() == [name, *country.split()]
            v.wait_for(lambda: chosen(v)[0] == country)
        assert v.cmd("cat settings") == "keyboard de\n"
        click(v, "Italy")               # but with a click on what it is
        assert v.cmd("cat settings") == "keyboard it\n"
        click(v, "Germany, Austria")

        assert tone(v)
        click(v, "Sound")
        assert not speaker(v)
        end(v)
        assert not tone(v)
        click(v, "Sound")
        end(v)
        assert tone(v)
        end(v)
        click(v, "Sound")

        # The names of the icons can be read on all of them, and what is
        # dragged can be seen.
        for n in GROUNDS:
            click(v, n)
            assert ground(v) == n
            assert outline_is_seen(v, n), n
            assert see(v, "OctoOS", SMALL) and see(v, "Trash", SMALL)
            assert chosen(v) == ["Germany, Austria", n]
            assert v.cmd("cat settings") == \
                f"keyboard de\nsound off\nbackground {n}\n"
        v.press("esc")                  # as if it was a dialog
        v.settle()
        assert not see(v, "Settings")
        check(v)


def clock_arrows(v):
    """The two beside the time: later, and earlier."""
    x, y = SYSTEM.find(v.picture(), "Clock")[0]
    return (x + 101, y + 8), (x + 118, y + 8)


def it_is(v, hour, minute):
    """In the bar, in the window for settings, and in the shell. This computer
    may have needed some minutes since the start."""
    def shown():
        picture = v.picture()
        x, y = SYSTEM.find(picture, "Clock")[0]
        return [[m for m in range(24 * 60)
                 if reads(picture, *place_, f"{m // 60}:{m % 60:02}")]
                for place_ in ((460, 2, 44, 16), (x + 40, y - 2, 50, 16))]
    v.settle()
    v.wait_for(lambda: shown()[0] == shown()[1])    # (a new one begins)
    (now,), _ = shown()
    h, m = re.search(r" (\d\d):(\d\d):", v.cmd("date")).groups()
    assert int(h) * 60 + int(m) - now in (0, 1), (h, m, now)
    return 0 <= now - hour * 60 - minute < 10


def test_the_clock(image):
    """Each click moves it by half an hour, at once and for the next start."""
    with VM(image, args=RTC) as v:
        start(v)
        open_settings(v)
        later, earlier = clock_arrows(v)
        assert it_is(v, 14, 5)

        def press(where, hour, minute, line):
            v.click(*where)
            v.move_to(*AWAY)
            assert it_is(v, hour, minute), line
            assert v.cmd("cat settings") == f"clock {line}\n"

        press(later, 14, 35, "+0:30")
        press(later, 15, 5, "+1:00")
        press(earlier, 14, 35, "+0:30")
        press(earlier, 14, 5, "+0:00")
        press(earlier, 13, 35, "-0:30")
        press(earlier, 13, 5, "-1:00")
        # Let go elsewhere, it does nothing.
        v.drag(*later, *earlier)
        v.drag(*earlier, *AWAY)
        assert it_is(v, 13, 5)

        # Somebody lives where the hours are at a quarter, and has written that
        # into the file. It goes on from there, and no further than a day.
        v.poweroff()
        v.put("/settings", b"sound on\nclock +5:45\n")
        v.start()
        start(v)
        open_settings(v)
        assert it_is(v, 19, 50)
        v.click(*later)
        v.move_to(*AWAY)
        assert v.cmd("cat settings") == "sound on\nclock +6:15\n"
        v.click(*earlier)
        v.move_to(*AWAY)
        assert it_is(v, 19, 50)
        v.poweroff()
        v.put("/settings", b"clock +23:15\n")
        v.start()
        start(v)
        open_settings(v)
        for _ in range(2):
            v.click(*later)
            v.settle()
        assert v.cmd("cat settings") == "clock +23:15\n"
        v.click(*earlier)
        v.settle()
        assert v.cmd("cat settings") == "clock +22:45\n"
        check(v)


def test_everything_after_a_restart(image):
    """In the windows, and in the text."""
    def in_the_text(v):
        text_screen(v)
        v.keys("y")
        v.wait_for(lambda: line(v) == ("z", ""))
        abandon(v)
        assert "* de " in v.cmd("keys")
        assert not tone(v)
        end(v)

    with VM(image, args=RTC) as v:
        start(v)
        open_settings(v)
        for what in "Germany, Austria", *BOXES, 14:
            click(v, what)
        in_the_text(v)
        start(v)
        assert ground(v) == 14

        open_menu(v, "System")
        v.click(*place(v, "Shut Down"))
        v.proc.wait(20)
        assert v.disk_file("/settings") == \
            b"keyboard de\nsound off\nwindows yes\nbackground 14\n"
        v.start(wait=False)
        v.expect(STARTING.replace("\n", "\r\n"), 30)
        windows(v)
        assert ground(v) == 14
        types_z(v)
        open_settings(v)
        assert chosen(v) == ["Germany, Austria", BOXES[1], 14]
        in_the_text(v)

        start(v)
        open_settings(v)
        for what in "Start with the windows", "Sound", "USA":
            click(v, what)
        check(v)
        assert v.disk_file("/settings") == \
            b"keyboard us\nsound on\nwindows no\nbackground 14\n"
        assert boot(v) == ""
        assert v.is_text()
        assert "* us " in v.cmd("keys")
        assert tone(v)


def test_what_others_do_to_the_file(image):
    begin, end = b"\r\n# mine\r\n", b"\twindows  no \r\nbeep off\r\n"
    before = MARK + b"sound on" + begin + b"sound yes\n" + end + b"the end"

    with VM(image, args=RTC,
            setup=lambda v: v.put("/settings", before)) as v:
        start(v)
        open_settings(v)
        assert chosen(v) == ["USA", "Sound", GREY]
        # Only the line of what is changed is another one, and all others are
        # as they were.
        click(v, "Sound")
        v.cmd("cp settings first")
        click(v, 14)
        v.cmd("cp settings second")

        # The window shows how the computer is going to start, whoever says so.
        v.cmd("write settings windows yes")
        v.wait_for(lambda: BOXES[1] in chosen(v))
        # And all else as it is now. A click on that keeps it.
        assert chosen(v) == ["USA", BOXES[1], 14]
        click(v, 14)
        assert v.cmd("cat settings") == "windows yes\nbackground 14\n"
        assert v.cmd("rm settings") == ""
        v.wait_for(lambda: BOXES[1] not in chosen(v))
        click(v, "USA")                 # it is that without a file, too
        assert "no such file" in v.cmd("cat settings")
        click(v, 14)
        assert v.cmd("cat settings") == "background 14\n"
        v.cmd("write settings background 5")
        click(v, "Spain")
        assert v.cmd("cat settings") == "background 5\nkeyboard es\n"
        text_screen(v)
        start(v)
        assert ground(v) == 14
        open_settings(v)
        click(v, 14)
        assert v.cmd("cat settings") == "background 14\nkeyboard es\n"
        check(v)
        first = MARK + b"sound off\n" + begin[2:] + end + b"the end"
        assert v.disk_file("/first") == first
        assert v.disk_file("/second") == first + b"\nbackground 14\n"


def test_a_disk_that_cannot_be_written(image):
    full = "The disk is full, or something is wrong"
    stays = "This can't be changed, because the file"

    def setup(v):
        v.put("/settings", b"keyboard uk\nwindows no\n")
        v.put("/spare", b"x" * 3000)
        fill(v, 0)

    with VM(image, args=RTC, setup=setup) as v:
        start(v)
        open_settings(v)
        click(v, 14)
        says(v, *LASTS, full)
        for what in 13, "Sound", "France":
            click(v, what)              # it is said once
        assert ground(v) == 13
        assert chosen(v) == ["France", 13]
        # But this has no effect, so it is always said, and shown.
        for _ in range(2):
            click(v, BOXES[1])
            says(v, stays, "“settings” can't be written.", full)
            assert chosen(v) == ["France", 13]
        assert v.cmd("cat settings") == "keyboard uk\nwindows no\n"
        # Nothing of that is written later, over what somebody has written.
        assert v.cmd("rm spare") == ""
        v.cmd("write settings background 5")
        click(v, "Sound")
        assert v.cmd("cat settings") == "background 5\nsound on\n"
        assert chosen(v) == ["France", "Sound", 13]
        check(v)

    drive = XHCI.replace("file={}", "readonly=on,file={}")
    with VM(image, args=RTC, drive=drive) as v:
        start(v)
        open_settings(v)
        click(v, "France")
        says(v, *LASTS, "The disk can only be read. Perhaps it is")
        click(v, 1)
        text_screen(v)
        assert "* fr " in v.cmd("keys")
        start(v)
        assert ground(v) == 1
        assert "no such file" in v.cmd("cat settings")


# ---- the file ---------------------------------------------------------------

def test_the_file(image):
    with VM(image) as v:
        def with_settings(data):
            return switch_on(v, ("/settings", data))

        def layout():
            return re.search(r"\* (\S+)", v.cmd("keys"))[1]

        assert with_settings(b"") == ""
        assert layout() == "us"
        assert with_settings(MARK + b"keyboard es\n") == ""
        assert layout() == "es"
        assert with_settings(b"\r\n# keyboard es\r\n  keyboard\tde  \r\n"
                             b"color 1 2\nwindows no") == ""
        assert layout() == "de"
        # The last one counts that makes sense.
        nonsense = "/settings: line %d makes no sense\n"
        assert with_settings(
            b"keyboard fr\nkeyboard it\nkeyboard\nkeyboard xx\nsound\n"
            b"sound loud\nwindows yes no\nkeyboard uk us\n"
            b"keyboard ituuuuuuuuuuuuuuuuuuuuuuu\nbackground no\n"
            b"background 16\nbackground 000000000003\nbackground 15\n") == \
            "".join(nonsense % n for n in range(3, 13))
        assert layout() == "it"

        # Damaged, with something left in it
        noise = bytes(range(256)) * 7
        assert with_settings(noise + b"\nkeyboard es\n" + noise) == ""
        assert layout() == "es"
        # As much as there can be, and more than that
        line = b"keyboard ch\n"
        most = line.rjust(LONGEST, b"\n")
        assert with_settings(most) == ""
        assert layout() == "ch"
        too_long = "/settings: too long, not used\n"
        assert with_settings(b"\n" + most) == too_long
        assert layout() == "us"
        assert with_settings(line * 10_000) == too_long
        assert layout() == "us"
        v.cmd("rm settings")
        v.cmd("mkdir settings")
        v.poweroff()
        assert boot(v) == ""

    def one_bad_sector(v):
        v.put("/settings", b"keyboard de\n# can't be read\n")
        with open(v.img, "rb") as f:
            sector = f.read().index(b"keyboard de\n# can't") // 512
        with open(v.dir + "/rules", "w") as f:
            f.write(f'[inject-error]\nevent = "read_aio"\n'
                    f'sector = "{sector}"\nerrno = "5"\n')

    with VM(image, setup=one_bad_sector, drive=FAULTY) as v:
        assert b"read error\r\n/settings: not used\r\nocto:" in v.out
        assert "* us " in v.cmd("keys")


def test_something_else_with_that_name(image):
    """It stays what it is."""
    with VM(image, args=RTC) as v:
        for data in bytes(range(256)) * 17, b"x\n" * (LONGEST // 2), None:
            v.poweroff()
            if data is None:
                v.mtools("mdel", "::/settings")
                v.mtools("mmd", "::/settings")
            else:
                v.put("/settings", data)
            v.start()
            start(v)
            open_settings(v)
            click(v, 14)
            says(v, *LASTS, "It is too long." if data else
                 "There is a folder of that name.")
            click(v, "Sound")
            assert ground(v) == 14
            assert chosen(v) == ["USA", 14]
            v.poweroff()
            if data:
                assert v.disk_file("/settings") == data
            else:
                v.mtools("mdir", "::/settings/.")
            v.start()


# ---- starting with the windows ----------------------------------------------

YES = "/settings", b"windows yes\n"


def test_ways_around_the_windows(image):
    with VM(image, args=RTC, setup=lambda v: v.put(*YES), wait=False) as v:
        def came(text):
            return text.strip().encode() in v.out

        def skipped(said, press):
            """Start again and press a key: does that lead to the prompt?"""
            for _ in range(5):
                v.start(wait=False)
                press()
                v.wait_for(lambda: came("Skipped.") or came(ELSEWHERE), 30)
                if came("Skipped."):
                    break
                v.poweroff()            # this computer is too busy
            v.expect(PROMPT, 30)
            assert said + "Skipped.\n" in v.tail()
            assert not came(ELSEWHERE) and v.is_text()
            assert "desktop" not in v.cmd("ps")
            assert v.cmd("echo fine") == "fine\n"

        def now(said, key):
            v.expect(said.replace("\n", "\r\n"), 30)
            v.send(key)

        def held():
            """On the PS/2 keyboard, while the computer starts."""
            while not came("Skipped.") and not came(ELSEWHERE):
                v.monitor("sendkey spc 1")

        windows(v)
        v.poweroff()
        skipped(STARTING, lambda: now(STARTING, "x"))
        v.poweroff()
        skipped(STARTING, held)
        # But that is only for now.
        start(v)
        assert ground(v) == GREY
        v.poweroff()

        # It goes for /startup, too.
        v.put("/startup", b"echo from startup\n")
        skipped(BOTH, lambda: now(BOTH, "\r"))
        assert not came("from startup")
        v.poweroff()

        # What never ends keeps the text, and so does stopping it.
        v.put("/startup", b"echo begin\ntest/spin.elf\necho never\n")
        v.start(wait=False)
        v.expect("\nspinning\r\n", 30)
        assert v.is_text()
        v.send(CTRL_C)
        v.expect("^C\r\n/startup: stopped at line 2\r\n")
        v.expect(PROMPT)
        assert v.cmd("echo fine") == "fine\n"
        assert not came("never") and not came(ELSEWHERE) and v.is_text()
        v.poweroff()

        # That goes for Ctrl-C between two lines as well. It runs itself, so
        # that there are enough of them.
        v.put("/startup", b"echo begin\n" + b"echo go on, and on and on\n" *
              10_000 + b"do /startup\n")
        v.start(wait=False)
        v.expect("\nbegin\r\ngo on, ", 30)
        v.send(CTRL_C)
        v.expect(re.compile(rb"\^C\r\n/startup: stopped at line \d+\r\n"), 30)
        v.expect(PROMPT)
        assert v.cmd("echo fine") == "fine\n"
        assert not came(ELSEWHERE) and v.is_text()


def test_startup_and_the_windows(image):
    with VM(image, args=RTC, setup=lambda v: v.put(*YES), wait=False) as v:
        def begins(startup):
            v.poweroff()
            v.put("/startup", startup)
            v.start(wait=False)
            windows(v)
            v.expect(PROMPT)
            return v.tail()

        windows(v)
        v.expect(PROMPT)
        assert BOTH + "hello\n" + ELSEWHERE in \
            begins(b"keys de > keys\necho hello\n")
        assert "* de " in v.cmd("keys")
        # A mistake there doesn't keep them away.
        assert BOTH + "unknown command: nosuch (try 'help')\n" \
            "/startup: stopped at line 1\n" + ELSEWHERE in \
            begins(b"nosuch\necho never\n")
        # It starts them itself: once is enough.
        said = begins(b"desktop\necho after\n")
        assert BOTH + ELSEWHERE + "after\n" in said
        assert "running already" not in said and said.count(ELSEWHERE) == 1
        text_screen(v)
        assert v.cmd("") == ""
        assert v.is_text()


def test_windows_that_cannot_start(image):
    """Then there is the text screen, which says why, and what is meant."""
    missing = "no such file: /bin/desktop.elf\n"
    not_started = "/bin/desktop.elf: not started\n"

    def setup(v):
        v.mtools("mdel", "::/bin/desktop.elf")
        v.put(*YES)
        v.program = v.mtools("mtype", "::/bin/cp.elf")

    with VM(image, setup=setup) as v:
        assert switch_on(v) == STARTING + missing
        assert v.is_text()
        assert v.cmd("echo fine") == "fine\n"
        assert switch_on(v, ("/startup", b"desktop\necho after\n")) == \
            BOTH + missing + "/startup: stopped at line 1\n"
        v.cmd("rm startup")
        assert switch_on(v, ("/bin/desktop.elf", b"a text")) == STARTING + \
            "/bin/desktop.elf is not a program. To read it: more " \
            '"/bin/desktop.elf"\nTo run it as a script: do ' \
            '"/bin/desktop.elf"\n' + not_started

        assert switch_on(v, ("/bin/desktop.elf", v.program[:4000])) == \
            STARTING + "not a valid executable\n" + not_started

        # One that ends at once, by an error, isn't started again.
        switch_on(v, ("/bin/desktop.elf", v.program))
        v.prompt_until(lambda: b"desktop exited (1)" in v.out)
        assert v.cmd("") == ""
        assert v.out.count(b"usage: cp") == 1
        assert v.is_text()

    with VM(image, args=["-vga", "none"],
            setup=lambda v: v.put(*YES)) as v:
        assert switch_on(v) == STARTING + \
            "the desktop can't start: this computer has no VGA\n"
        assert v.cmd("echo fine") == "fine\n"
