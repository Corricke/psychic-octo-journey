"""The screen as a picture, the mouse, and what else the kernel does for the
desktop. The program is tests/user/screen.c."""

import re
import time

from octo import LINE_END, PROMPT, VM, utf8
from test_machine import elf
from test_make import ROOT
from test_storage import FAULTY, check, layout
from test_usb import XHCI

W, H = 512, 342

# The shapes of its pointers are only there.
SHAPES = [([int(n, 16) for n in re.findall(r"\b0x\w+|\b0\b", rows)][i:i + 16])
          for rows in re.findall(r"struct pointer arrow = \{(.*?)\n\};",
                                 (ROOT / "tests/user/screen.c").read_text(),
                                 re.S)
          for i in (0, 16, 34, 50)]
ARROW, CROSS = (*SHAPES[:2], 0), (*SHAPES[2:], 8)


def drawing(at=None, shape=ARROW, boxes=()):
    """What the program draws, with inverted boxes and a pointer on it."""
    def black(x, y):
        return (x in (0, W - 1) or y in (0, H - 1) or x == y or
                (x // 32 + y // 32) % 2 and (x + y) % 2)

    rows = [[bool(black(x, y)) for x in range(W)] for y in range(H)]
    for x, y, w, h in boxes:
        for j in range(y, y + h):
            for i in range(x, x + w):
                rows[j][i] ^= True
    if at:
        bits, mask, hot = shape
        for j in range(16):
            for i in range(16):
                x, y = at[0] - hot + i, at[1] - hot + j
                if mask[j] & 0x8000 >> i and 0 <= x < W and 0 <= y < H:
                    rows[y][x] = bool(bits[j] & 0x8000 >> i)
    return ["".join(".#"[dot] for dot in row) for row in rows]


def look_the_same(picture, want):
    for y, (row, wanted) in enumerate(zip(picture, want, strict=True)):
        assert row == wanted, f"row {y}:\n{row}\nis not\n{wanted}"


def begin(v):
    v.send("test/screen.elf\r")
    v.expect("screen: here\r\n")
    v.expect("console 256 171 b0 m0\r\n")


def tell(v, line, timeout=20):
    """Give the program a command. Returns what it says, without the number at
    the end that it returns."""
    v.send(line + "\r")
    v.expect(line + "\r\n")
    text = v.expect(re.compile(b"%s: (-?\\d+)\r\n" %
                               re.escape(line.encode("latin1"))), timeout)
    said, _, number = text.rpartition(line + ": ")
    return said, int(number)


def ok(v, line, timeout=20):
    said, number = tell(v, line, timeout)
    assert number == 0, (line, number, said)
    return said


def finish(v):
    v.send("end 0\r")
    v.expect(PROMPT)


# ---- the picture ------------------------------------------------------------

def picture_and_pointer(image, *args, drive=None):
    more = {"drive": drive} if drive else {}
    with VM(image, args=args, **more) as v:
        assert v.is_text()
        begin(v)
        v.settle()
        look_the_same(v.picture(), drawing((256, 171)))
        # Over the edges as well, and on both sides of a word's end.
        for at in (0, 0), (511, 341), (500, 0), (31, 100), (17, 330), (497, 7):
            v.move_to(*at)
            v.settle()
            look_the_same(v.picture(), drawing(at))
        ok(v, "pointer 2")
        for at in (0, 341), (3, 5), (508, 8), (120, 120):
            v.move_to(*at)
            v.settle()
            look_the_same(v.picture(), drawing(at, CROSS))
        # The program draws below the pointer.
        ok(v, "box 100 110 60 20")
        ok(v, "box 511 0 1 342")
        boxes = (100, 110, 60, 20), (511, 0, 1, 342)
        v.settle()
        look_the_same(v.picture(), drawing(at, CROSS, boxes))
        ok(v, "pointer 0")
        v.settle()
        look_the_same(v.picture(), drawing(boxes=boxes))
        v.move_to(200, 200)
        v.settle()
        look_the_same(v.picture(), drawing(boxes=boxes))
        ok(v, "pointer 1")
        v.settle()
        look_the_same(v.picture(), drawing((200, 200), boxes=boxes))
        # It is gone, and comes back.
        ok(v, "give")
        assert v.is_text() and "give: 0" in v.screen()[-2]
        assert ok(v, "without") == ""
        ok(v, "take")
        assert set("".join(v.picture())) == {"#"}
        ok(v, "show")
        look_the_same(v.picture(), drawing())
        finish(v)


def test_picture_and_pointer(image):
    picture_and_pointer(image)


def test_picture_on_another_card(image):
    picture_and_pointer(image, "-vga", "cirrus", "-m", "4M")


def test_picture_on_another_computer(image):
    picture_and_pointer(image, "-machine", "q35", "-machine", "vmport=off",
                        drive=XHCI)


def test_nonsense(image):
    with VM(image) as v:
        begin(v)
        assert ok(v, "bad") == ""
        ok(v, "take")                   # it has it already
        # Nobody else gets it, and nothing of all this.
        v.settle()
        finish(v)
        v.cmd("test/screen.elf q &")
        v.settle()
        assert v.cmd("test/screen.elf") == "no screen\nexit code 3\n"
        look_the_same(v.picture(), drawing((256, 171)))


# ---- the text screen comes back ---------------------------------------------

EXIT = elf(code=b"\xb8\x01\0\0\0\xbb\0\0\0\0\xcd\x80", filesz=12, memsz=12)


def with_desktop(v):
    """Have the test program under the name of the desktop."""
    v.put("/bin/desktop.elf", v.mtools("mtype", "::/test/screen.elf"))


# What the shell says at the serial port, and only there.
ELSEWHERE = "The windows are on the computer's own screen, not here.\n"


def same_text(image, *args):
    """Compare the screen with that of a computer that was in text mode all
    the time: there, `desktop` ends at once."""
    with VM(image, args=args, setup=with_desktop) as v, \
            VM(image, args=args,
               setup=lambda w: w.put("/bin/desktop.elf", EXIT)) as w:
        for each in v, w:
            each.cmd("color 14 1")
            each.cmd("ls")
            each.cmd("cat lorem.txt")
            each.cmd("color 7 0")
            each.cmd(utf8("echo Größe: ½ m² ║"))
            assert each.cmd("desktop q") == ELSEWHERE
            if each is v:
                v.settle()
                assert not v.is_text()
            each.cmd("echo and this")
            each.cmd("color 10 4")
            each.cmd("echo more")
            each.send("wh")
        v.press("q")
        # The cursor blinks, so they aren't the same all the time.
        v.wait_for(lambda: v.dump() == w.dump(), 30)
        assert v.is_text()
        for each in v, w:
            each.send("ere\r")
        v.wait_for(lambda: v.dump() == w.dump(), 30)
        v.expect("unknown command: where")


def test_text_is_the_same_afterwards(image):
    same_text(image)
    same_text(image, "-vga", "cirrus")


def text_at(v, row, columns):
    """The dots of the first columns in a row of the text screen."""
    width, height, dots = v.dump()
    assert (width, height) == (720, 400)
    return [dots[y * 720 * 3:(y * 720 + columns * 9) * 3]
            for y in range(row * 16, row * 16 + 16)]


def test_a_panic_can_be_read(image):
    """Even if it comes while the screen changes from text to a picture or
    back, which the program does all the time here."""
    message = "PANIC: exception 2 (NMI)"
    for i in range(5):
        with VM(image) as v:
            v.cmd("clear")
            v.cmd("echo " + message)
            v.wait_for(lambda: v.cursor_register(15) == 2 * 80 + 8)
            looks = text_at(v, 1, len(message))
            while True:
                begin(v)
                v.send("again 100000\r")
                v.expect("again 100000\r\n")
                time.sleep(i * 0.037)       # any moment will do
                v.monitor("nmi")
                if "PANIC" in v.expect(re.compile(rb"PANIC|NMI in ")):
                    break               # else it hit the program, not the
                v.expect(PROMPT)        # kernel
            v.expect("eflags=")
            v.wait_for(v.is_text)
            row = [message in line and "echo" not in line
                   for line in v.screen()].index(True, 2)
            assert text_at(v, row, len(message)) == looks


def test_it_ends_in_other_ways(image):
    """However it does, the text is back, with what is to be said."""
    with VM(image) as v:
        def text_again():
            v.wait_for(v.is_text)
            v.mark = len(v.out)
            assert "works\n" in v.cmd("echo works")
            v.wait_for(lambda: "works" in v.screen())
            before = v.screen()
            v.keys("x")                 # goes to the shell again
            v.wait_for(lambda: v.screen() != before)
            v.keys("backspace")
            v.wait_for(lambda: v.screen() == before)

        begin(v)
        v.send("crash\r")
        v.expect("page fault in 'test/screen.elf'")
        v.expect(PROMPT)
        text_again()
        assert any("page fault in" in row for row in v.screen())

        begin(v)
        v.send("\x03")
        v.expect("^C")
        text_again()

        begin(v)
        ok(v, "give")                   # then it is an ordinary program
        assert v.is_text()
        v.keys("ctrl-c")
        v.expect("^C")
        text_again()

        number = re.search(r"\[(\d+)\]", v.cmd("test/screen.elf &"))[1]
        v.settle()
        assert not v.is_text()
        assert "killed" in v.cmd("kill " + number)
        text_again()

        # It ends in the background, by itself.
        v.cmd("test/screen.elf &")
        v.settle()
        v.press("q")
        text_again()
        v.prompt_until(lambda: b"exited (5)" in v.out)


def test_a_program_that_hangs(image):
    """The keyboard is its own, but there is a way out. A program that is
    just busy for a moment has nothing to fear."""
    with VM(image) as v:
        begin(v)
        v.press("ctrl-backslash")
        v.expect("key 256 171 b0 m2 1c\r\n")
        ok(v, "spin 100")
        v.send("spin 1000000\r")
        v.expect("spin 1000000\r\n")

        def out():
            v.keys("ctrl-backslash")
            return v.is_text()

        assert not out()
        v.wait_for(out, 60)
        v.expect("^C")
        v.expect(PROMPT)


# ---- the mouse --------------------------------------------------------------

def test_events(image):
    """From the PS/2 mouse, and also if QEMU sends the buttons in the way of
    test_no_grabbing."""
    events(image, "-machine", "vmport=off")
    events(image)


def events(image, *args):
    with VM(image, args=args) as v:
        begin(v)
        v.move_to(200, 150)
        v.expect("move 200 150 b0 m0\r\n")
        v.click(210, 150)
        v.expect("down 210 150 b1 m0\r\nup 210 150 b0 m0\r\n")
        v.click(210, 150, 2)
        v.expect("down 210 150 b1 m0\r\nup 210 150 b0 m0\r\n" * 2)
        # The program gets a movement only if nothing else waits.
        v.move_to(100, 100)
        v.button(1)
        v.expect("down 100 100 b1 m0\r\n")
        v.move_to(130, 90)
        v.expect("move 130 90 b1 m0\r\n")
        v.button(0)
        v.expect("up 130 90 b0 m0\r\n")
        v.button(2)                     # no event of its own
        v.expect("move 130 90 b2 m0\r\n")
        v.button(3)
        v.expect("down 130 90 b3 m0\r\n")
        v.button(1)
        v.button(0)
        v.expect("up 130 90 b0 m0\r\n")

        # Keys that are held at the same time.
        v.key("shift", 1)
        v.click(130, 91)
        v.expect("down 130 91 b1 m1\r\nup 130 91 b0 m1\r\n")
        v.key("shift", 0)
        v.key("ctrl_r", 1)
        v.key("alt", 1)
        v.press("delete")               # after that, they have come as well
        v.expect("key 130 91 b0 m6 1b5b337e\r\n")
        v.click(130, 91)
        v.expect("down 130 91 b1 m6\r\nup 130 91 b0 m6\r\n")
        v.key("ctrl_r", 0)
        v.key("alt", 0)

        # The pointer stays on the screen, and comes back at once.
        for step in "-100 0", "0 -100", "100 0", "0 100":
            for _ in range(7):
                v.monitor("mouse_move " + step)
                v.settle()
        v.wait_for(lambda: v.pointer() == (511, 341))
        v.monitor("mouse_move -1 -1")
        v.wait_for(lambda: v.pointer() == (510, 340))


def test_events_that_wait(image):
    """What comes while the program is busy with something else."""
    with VM(image) as v:
        def then(*want):
            text = ok(v, "take")
            assert text.split("\n")[1:-1] == list(want), text

        begin(v)
        v.send("hold\r")
        v.expect("hold\r\n")
        v.move_to(10, 10)
        v.move_to(20, 10)
        v.click(30, 10)
        v.press("a")
        v.move_to(40, 10)
        v.move_to(50, 10)
        then("down 30 10 b1 m0", "up 30 10 b0 m0", "key 30 10 b0 m0 61",
             "move 50 10 b0 m0")

        # A movement to and fro is none.
        v.send("hold\r")
        v.expect("hold\r\n")
        v.move_to(90, 10)
        v.move_to(50, 10)
        then()

        # There is room for 64, and always for the end of a click.
        v.send("hold\r")
        v.expect("hold\r\n")
        for _ in range(62):
            v.press("x")
        v.button(1)
        for key in "y", "ctrl", "spc":
            v.key(key, 1)
            v.key(key, 0)
        v.button(0)
        v.button(1)
        v.button(0)
        then(*["key 50 10 b0 m0 78"] * 62, "down 50 10 b1 m0",
             "up 50 10 b0 m0")
        v.click(50, 10)
        v.expect("down 50 10 b1 m0\r\nup 50 10 b0 m0\r\n")
        v.press("a")
        v.expect("key 50 10 b0 m0 61\r\n")


def moves_meanwhile(v, pictures):
    """The pointer is where the mouse has gone, whatever else goes on."""
    for at, picture in pictures.items():
        v.move_to(*at)
        v.wait_for(lambda: v.picture() == picture, 30)


def test_the_pointer_never_waits(image):
    """For a program that computes, or for a slow disk."""
    places = {at: drawing(at) for at in ((100, 100), (300, 200), (20, 300))}
    with VM(image, drive=XHCI.replace("{}", "{},throttling.bps-total=50000"),
            setup=lambda v: v.put("/BIG", bytes(1000_000))) as v:
        begin(v)
        for ticks in 300, 3000:
            v.mark = len(v.out)
            v.send(f"spin {ticks}\r")
            v.expect(f"spin {ticks}\r\n")
            moves_meanwhile(v, places)
            in_time = b": 0" not in v.out[v.mark:]
            v.expect(f"spin {ticks}: 0\r\n", 90)
            if in_time:
                break
        assert in_time
        finish(v)

        v.cmd("test/screen.elf q &", 60)
        v.send("cp big copy\r")
        v.expect("cp big copy")
        moves_meanwhile(v, places)
        # Keys that the BIOS keeps waiting aren't lost either.
        before = v.screen_state()["queued"]
        for _ in range(20):
            v.press("a")
        assert v.screen_state()["queued"] == before + 20
        assert b"copied" not in v.out[v.mark:]


def mouse_sends(v, *data):
    """The controller can be told to act as if that came from the mouse."""
    for byte in data:
        v.monitor(f"o /b 0x64 0xd3\no /b 0x60 {byte}")
        # There is room for one. The lowest bit is set until it is read.
        v.wait_for(lambda: v.monitor("i /b 0x64").split()[-2][-1] in "02468ace")


def test_what_mice_may_send(image):
    with VM(image, args=["-machine", "vmport=off"]) as v:
        begin(v)
        mouse_sends(v, 0x08, 10, 0)
        v.expect("move 266 171 b0 m0\r\n")
        mouse_sends(v, 0x38, 0xF6, 0xFF)            # both are negative
        v.expect("move 256 172 b0 m0\r\n")
        mouse_sends(v, 0x58, 0, 0)                  # more than 9 bits have
        v.expect("move 1 172 b0 m0\r\n")
        mouse_sends(v, 0x88, 3, 0)
        v.expect("move 4 0 b0 m0\r\n")
        # The end of a packet that has lost its beginning.
        mouse_sends(v, 0x07, 0x00, 0x08, 10, 0)
        v.expect("move 14 0 b0 m0\r\n")
        # The beginning of one that has lost its end: 250 ms later that is
        # clear. Without the second one there, it would be a click.
        for part in (0x08,), (0x09, 0x08), (0x29, 0x09):
            v.settle(40)
            mouse_sends(v, *part)
            v.settle(40)
            mouse_sends(v, 0x08, 9, 0)
            v.settle()
        v.expect("move 41 0 b0 m0\r\n")
        # A slow movement, and the third byte is lost. The others all have the
        # bit of a first one, and those of a button.
        mouse_sends(v, 0x38, 0xFE, *[0x38, 0xFE, 0xFF] * 8)
        v.settle(40)
        v.click(50, 10)
        assert not re.search("b[123]", v.expect("down 50 10 b1 m0\r\n")[:-20])


def test_the_mouse_is_quiet_afterwards(image):
    """In text mode nobody takes what it says, and no key gets past that. So
    it has to be off then, even if the BIOS had it on."""
    with VM(image) as v:
        v.monitor("o /b 0x64 0x60\no /b 0x60 0x47")
        begin(v)
        v.move_to(100, 100)
        finish(v)
        said = v.monitor("stop\no /b 0x64 0x20\ni /b 0x60\ncont")
        assert int(said.split("= ")[1].split()[0], 16) == 0x67
        v.keys("w", "h", "y", "ret")
        v.expect("unknown command: why")


def test_no_grabbing(image):
    """A virtual machine can tell where the pointer is in its window. The
    PS/2 mouse works as well."""
    with VM(image) as v:
        begin(v)
        for x in range(7, 512, 7):
            y = x * 341 // 511
            v.host_pointer(x, y)
            v.wait_for(lambda: v.pointer() == (x, y))
        v.host_pointer(511, 341)
        v.wait_for(lambda: v.pointer() == (511, 341))
        v.host_pointer(100, 50, button=1)
        v.expect("down 100 50 b1 m0\r\n")
        v.host_pointer(120, 60)
        v.expect("move 120 60 b1 m0\r\n")
        v.host_pointer(120, 60, button=0)
        v.expect("up 120 60 b0 m0\r\n")
        v.move_to(200, 200)
        v.expect("move 200 200 b0 m0\r\n")
        v.click(200, 200)
        v.expect("down 200 200 b1 m0\r\nup 200 200 b0 m0\r\n")
        v.host_pointer(121, 60)
        v.wait_for(lambda: v.pointer() == (121, 60))
        # Many at once, with buttons: none of them leaves a trace.
        for i in range(40):
            v.host_pointer(300 + i, 100, button=i % 2)
        v.host_pointer(339, 100, button=0)
        v.settle()
        assert v.pointer() == (339, 100)
        assert v.screen_state()["buttons"] == 0
        # When the picture is gone, QEMU has its own mouse back.
        ok(v, "give")
        assert "vmmouse" not in v.monitor("info mice")
        ok(v, "take")
        assert "* Mouse" in v.monitor("info mice") and \
            "vmmouse" in v.monitor("info mice")


def test_without_a_mouse(image):
    """Ctrl and the arrows do it, and the space bar."""
    with VM(image, args=["-machine", "vmport=off"]) as v:
        begin(v)
        v.keys("ctrl-right", "ctrl-down", "ctrl-down", "ctrl-shift-left")
        v.wait_for(lambda: v.pointer() == (263, 187))
        v.settle()
        look_the_same(v.picture(), drawing((263, 187)))
        v.keys("ctrl-spc")
        v.expect("down 263 187 b1 m0\r\nup 263 187 b0 m2\r\n")
        v.press("a")                    # so that Ctrl is up again, too
        # Held, moved and let go.
        v.key("ctrl", 1)
        v.key("spc", 1)
        v.expect("down 263 187 b1 m0\r\n")
        v.key("up", 1)
        v.expect("move 263 179 b1 m2\r\n")
        for want in 167, 151:           # it gets faster
            v.key("up", 1)
            v.expect(f"move 263 {want} b1 m2\r\n")
        v.key("up", 0)
        v.key("up", 1)
        v.key("up", 0)
        v.expect("move 263 143 b1 m2\r\n")
        v.key("ctrl", 0)
        v.key("spc", 0)
        v.expect("up 263 143 b0 m0\r\n")
        v.press("up", "spc")
        v.expect("key 263 143 b0 m0 1b5b41\r\nkey 263 143 b0 m0 20\r\n")


def test_no_controller_and_no_vga(image):
    """A computer without what this needs is as fast as ever."""
    with VM(image, args=["-machine", "i8042=off"]) as v:
        begin(v)
        v.settle()
        look_the_same(v.picture(), drawing((256, 171)))
        ok(v, "give")
        assert v.is_text()
        finish(v)
        v.send("reboot\r")              # that needs the controller, too
        v.proc.wait(20)
    with VM(image, args=["-vga", "none"], setup=with_desktop) as v:
        assert v.cmd("test/screen.elf") == "no screen\nexit code 3\n"
        assert v.cmd("desktop") == \
            "the desktop can't start: this computer has no VGA\n"
        assert v.cmd("echo fine") == "fine\n"


# ---- the keyboard -----------------------------------------------------------

def test_keys(image):
    with VM(image) as v:
        v.cmd("keys de")
        begin(v)
        for key, want in {
                "a": "m0 61", "shift-a": "m1 41", "ctrl-a": "m2 1",
                "semicolon": "m0 c3b6", "shift-semicolon": "m1 c396",
                "alt_r-q": "m0 40", "ctrl-alt-q": "m0 40",
                "alt_r-e": "m0 e282ac", "ret": "m0 a", "shift-tab": "m1 9",
                "esc": "m0 1b", "backspace": "m0 8", "ctrl-c": "m2 3",
                "up": "m0 1b5b41", "shift-left": "m1 1b5b44",
                "alt-right": "m4 1b5b43", "delete": "m0 1b5b337e",
                "pgdn": "m0 1b5b367e"}.items():
            v.press(key)
            v.expect(f"key 256 171 b0 {want}\r\n")
        # A dead key: an accent on a letter, and one that doesn't get any.
        v.keys("equal", "e", "equal", "x")
        v.expect("key 256 171 b0 m0 c3a9\r\nkey 256 171 b0 m0 c2b4\r\n"
                 "key 256 171 b0 m0 78\r\n")
        # None of that was typed for the shell.
        finish(v)
        assert v.cmd("echo fine") == "fine\n"


# ---- the console ------------------------------------------------------------

def test_console(image):
    """The program sees the text."""
    with VM(image) as v:
        v.cmd("clear")
        v.cmd("color 14 1")
        v.cmd(utf8("echo Größe"))
        v.cmd("color 7 0")
        begin(v)
        assert ok(v, "look 3") == "{1e47}{1e72}{1e94}{1ee1}{1e65}" \
            "| 10 0 c1 i0 'screen.elf'\n"
        # It has said something since then, and will hear of it once.
        v.expect("console 256 171 b0 m0\r\n")
        ok(v, "sleep 5")
        assert ok(v, "look 0").startswith("octo:/> color 14 1| ")
        v.expect("console 256 171 b0 m0\r\n")
        # Does the program in front want marks around a paste?
        ok(v, "marks 1")
        assert ok(v, "look").endswith("'screen.elf' marks\n")
        ok(v, "marks 0")
        assert ok(v, "look").endswith("'screen.elf'\n")


def test_lines_in_several_rows(image):
    """The program can tell which rows are one line, and which are only full."""
    def setup(v):
        v.put("/long", b"%s\n%s\n%s z\n" % (b"x" * 80, b"y" * 81, b"z" * 79))
        v.put("/over", b"\x1b[H%s\x1b[H%s\x1b[3;1H" % (b"w" * 81, b"v" * 80))

    with VM(image, setup=setup) as v:
        v.cmd("cat long")
        v.cmd("cat long")
        v.cmd("clear")
        v.cmd("cat over")
        begin(v)
        assert ok(v, "rows").rstrip(" \n") == "vwoscr"
        finish(v)
        for _ in range(12):             # so that the screen scrolls
            v.cmd("echo")
        v.cmd("cat long")
        # Commands, and lines for a program. One can also become shorter.
        for n in 67, 68:
            v.cmd("echo " + "a" * n)
        v.cmd("echo " + "b" * 80 + "\b" * 20)
        v.send("wc\r")
        v.expect(LINE_END)
        v.send("c" * 80 + "\r" + "c" * 81 + "\r" +
               "d" * 90 + "\b" * 20 + "\r\x04")
        v.expect(PROMPT)
        begin(v)
        assert ok(v, "rows").endswith(
            "xy>yz>z" "oa" "o>aa" "ob" "oc" "c>cd3" "oscr \n")


def message(v, n=""):
    """What the kernel has said to the program."""
    v.send(f"message {n}".strip() + "\r")
    text = v.expect(re.compile(rb"<([^>]*)>message[^\r]*: \d+\r\n"))
    return text[text.index("<") + 1:text.rindex(">")]


def test_messages(image):
    """What the kernel says about the program's calls is for the program, and
    not on the console."""
    with VM(image) as v:
        begin(v)
        for line, want in {
                "remove nosuch": "no such file or directory: /nosuch\n",
                "mkdir test": "already exists: /test\n",
                "rename hello.txt lorem.txt": "cannot move /hello.txt: "
                "there is a file of that name\n",
                "remove test": "cannot remove /test: directory not empty\n",
                }.items():
            assert tell(v, line) == ("", -1)
            assert message(v) == want
            assert message(v) == ""
        # If it is a lot, that is the last of it.
        for _ in range(60):
            tell(v, "remove " + "x" * 40)
        assert message(v).endswith("no such file or directory: /" +
                                   "x" * 40 + "\n")
        tell(v, utf8("remove ää"))
        assert message(v, 5) == utf8("ä\n")
        for x in "", "x":               # also where the rest was cut off
            for _ in range(9):
                tell(v, utf8("remove " + x + "ä" * 60))
            assert message(v).encode("latin1").decode().endswith("ä\n")
        # And what was said when it gave up the screen is on the console.
        assert tell(v, "open unfinished")[1] >= 0
        ok(v, "give")
        assert tell(v, "remove nosuch") == \
            ("no such file or directory: /nosuch\n", -1)
        ok(v, "take")
        v.send("\x03")
        v.expect("/unfinished not saved: program stopped\r\n")
        v.expect(PROMPT)


def test_typing(image):
    """The program types for the user."""
    with VM(image) as v:
        v.cmd("test/screen.elf q &")
        v.settle()
        v.press("t")
        v.expect("echo typed")
        v.expect("\r\ntyped\r\n")
        v.expect(PROMPT)
        v.press("q")
        v.wait_for(v.is_text)

        # While nobody reads there is room for 4 KiB, and for Ctrl-C. That
        # stays so, although the serial port drops things after a second.
        begin(v)
        assert tell(v, "half") == ("", 0)
        assert tell(v, "fill 200") == ("", 4096)
        v.send("\x03")
        v.expect("^C")
        v.expect(PROMPT)
        begin(v)
        v.send("type \\x03\r")
        v.expect("^C")
        v.expect(PROMPT)


def test_who_is_in_front(image):
    """Whether the shell waits for a command, or a program is running."""
    with VM(image) as v:
        v.cmd("test/screen.elf i &")
        v.wait_for(lambda: b"idle 1 ''\r\n" in v.out)
        v.mark = v.out.index(b"idle 1 ''\r\n") + 11
        v.send("greet")
        v.expect("idle 0 ''\r\n")
        v.send("\x15")
        v.expect("idle 1 ''\r\n")
        v.send("greet\r")
        v.expect("idle 0 'greet'\r\n")
        v.send("me\r")
        v.expect("idle 1 ''\r\n")
        # The last one of several, as long as it runs.
        v.send("sort | grep a\r")
        v.expect("idle 0 'grep'\r\n")
        v.send("a\r\x04")
        v.expect("idle 1 ''\r\n")
        # It is called like its file, as far as there is room for the name.
        for file, name in (("two words.elf", "two words.elf"),
                           ("n" * 62 + "é.elf", "n" * 62)):
            v.cmd(utf8(f"cp /bin/greet.elf '/test/{file}'"))
            v.send(utf8(f"'/test/{file}'\r"))
            v.expect(f"idle 0 '{name}'\r\n")
            v.send("me\r")
            v.expect("idle 1 ''\r\n")


def test_a_waiting_program_uses_no_time(image):
    with VM(image) as v:
        def used():
            """Of this computer's processor, during a second of the machine's
            time, in clock ticks of 10 ms."""
            def so_far():
                with open(f"/proc/{v.proc.pid}/stat") as f:
                    return sum(map(int, f.read().split(") ")[1].split()[11:13]))
            start = so_far()
            v.settle(100)
            return so_far() - start

        v.cmd("test/screen.elf q &")
        idle = used()
        v.spin()
        busy = used()
        assert idle < 30 and idle < busy / 2, (idle, busy)


# ---- files and the machine --------------------------------------------------

def info(v):
    text = ok(v, "info")
    m = re.search(r"(\d+)-(\d+)-(\d+) (\d+):(\d+):(\d+) disk (\d+) (\d+) "
                  r"memory (\d+) (\d+) changes (\d+) v(\S+) $", text)
    *time, total, free, memory, memory_free, changes = map(int, m.groups()[:-1])
    return {"time": time, "total": total, "free": free, "memory": memory,
            "memory_free": memory_free, "changes": changes, "version": m[12]}


def test_files(image):
    def setup(v):
        v.put("/EMPTY", b"")
        said = v.mtools("mdir", "::").decode()      # 14 323 712 bytes free
        v.free = int(re.search(r"([\d ]+) bytes free", said)[1]
                     .replace(" ", ""))

    with VM(image, args=["-rtc", "base=2030-05-06T07:08:09"],
            setup=setup) as v:
        begin(v)
        first = now = info(v)
        assert now["time"][:5] == [2030, 5, 6, 7, 8]
        assert now["version"] == "0.7"
        assert now["free"] == v.free // 1024
        assert now["free"] < now["total"] < 15 * 1024
        assert 120_000 < now["memory"] < 131072 and \
            60_000 < now["memory_free"] < now["memory"]

        def does(line):
            """It works, and whoever watches the disk notices."""
            before = info(v)["changes"]
            ok(v, line)
            return info(v)["changes"] != before

        def fails(line):
            before = info(v)["changes"]
            return tell(v, line) == ("", -1) and info(v)["changes"] == before

        assert does("mkdir adir")
        assert fails("mkdir adir")
        assert does("rename hello.txt adir")       # into it
        assert does("rename adir/hello.txt adir/Hi")
        assert does("rename adir/Hi adir/HI")
        assert does("rename adir /docs")
        assert does("mkdir /docs/x")
        assert not does("rename docs docs")
        # Never over something else, not even if that is empty.
        assert fails("rename lorem.txt docs/hi")
        assert fails("rename lorem.txt empty")
        assert fails("rename empty lorem.txt")
        assert fails("rename docs docs/x")
        assert fails("rename lorem.txt /docs/y/z")
        assert fails("remove docs")
        assert does("remove docs/x")
        before = info(v)["free"]
        assert does("remove lorem.txt")
        now = info(v)
        assert before + 25 < now["free"] < first["free"] + 40
        finish(v)

        assert v.cmd("cp README.md docs/copy").endswith("copied\n")
        assert v.cmd("write docs/hi over it") == "ok\n"
        assert v.cmd("mv docs/copy docs/hi") == ""      # the shell's does
        begin(v)
        after = info(v)
        assert after["changes"] >= now["changes"] + 3
        finish(v)
        check(v)
        assert v.disk_file("/docs/HI").startswith(b"# OctoOS")
        said = v.mtools("mdir", "::").decode().splitlines()[-2]
        assert int(said.replace("bytes free", "").replace(" ", "")) == \
            after["free"] * 1024


def test_the_room_of_a_file_that_is_still_read(image):
    """It comes back when the last reader of a deleted file is done. That is a
    change as well, or a window would go on showing the room from before."""
    with VM(image, setup=lambda v: v.put("/big", bytes(200_000))) as v:
        v.send("test/pieces.elf read big /go &\r")
        v.expect("big is open\r\n")
        v.cmd("rm big")
        begin(v)
        first = info(v)
        ok(v, "rename hello.txt hello")
        before = info(v)
        assert before["free"] == first["free"]
        ok(v, "rename hello go")
        v.wait_for(lambda: info(v)["free"] >= before["free"] + 195)
        assert info(v)["changes"] - before["changes"] > \
            before["changes"] - first["changes"]
        finish(v)
        check(v)


def test_the_room_after_a_read_error(image):
    """If the FAT can't be read, nobody knows how much is free. But that isn't
    tried only once."""
    def setup(v):
        # In the part of it that has nothing. The kernel looks at it when it
        # starts, too.
        with open(v.dir + "/rules", "w") as f:
            f.write(f'[inject-error]\nevent = "read_aio"\nonce = "on"\n'
                    f'errno = "5"\nsector = "{2048 + layout(v)[0] // 512 + 25}"'
                    '\n' * 2)

    with VM(image, setup=setup, drive=FAULTY) as v:
        begin(v)
        assert info(v)["free"] == 0xFFFFFFFF
        assert info(v)["free"] == 0xFFFFFFFF    # not again for no reason
        ok(v, "mkdir adir")
        assert 0 < info(v)["free"] < info(v)["total"]
        finish(v)
        check(v)


def test_power(image):
    """All programs end in good order, also the one in front."""
    for key, args in ("p", ()), ("r", ()):
        with VM(image, args=args) as v:
            v.cmd("test/screen.elf q &")
            v.settle()
            v.send("grep a > found.txt\r")
            v.expect("found.txt")
            v.send("a line\rno\r")
            v.expect("no\r\n")
            v.monitor(f"sendkey {key} 20")      # soon there is nobody to ask
            v.proc.wait(20)
            assert {"p": b"shutting down", "r": b"rebooting"}[key] in v.out
            clean, report = v.fsck()
            assert clean, report
            assert v.disk_file("/found.txt") == b"a line\n"

    # What the shell writes itself is there as well, and all of it.
    big = b"".join(b"line %d of a big file\n" % i for i in range(12000))
    with VM(image, drive="-drive format=raw,file={},"
            "throttling.bps-total=300000",
            setup=lambda v: v.put("/BIG", big)) as v:
        v.cmd("test/screen.elf q &", 30)
        v.settle()
        v.send("cat big > copy\r")
        v.expect("cat big > copy" + LINE_END)
        v.monitor("sendkey p 20")
        v.proc.wait(60)
        clean, report = v.fsck()
        assert clean, report
        assert v.disk_file("/copy") == big

    # If it can't be switched off, that is there to be read.
    with VM(image, args=["-machine", "acpi=off"]) as v:
        v.cmd("test/screen.elf q &")
        v.settle()
        v.send("edit hello.txt\r")
        v.expect("\x1b[?1049h")
        v.settle()
        v.press("p")
        v.expect("shutting down...\r\n")
        v.expect("This computer can't switch itself off")
        assert v.is_text()
        assert any(row.startswith("This computer can't switch itself off")
                   for row in v.screen())


# ---- the shell's command ----------------------------------------------------

def test_the_command(image):
    def setup(v):
        with_desktop(v)
        v.put("/startup", b"desktop q\necho started\n")

    with VM(image, setup=setup) as v:
        assert b"skips it" in v.out and b"started\r\n" in v.out
        v.settle()
        look_the_same(v.picture(), drawing((256, 171)))
        assert v.cmd("desktop") == \
            "the desktop can't start: it is running already\n"
        assert v.cmd("fg") == "no background program\n"
        number = re.search(r"(\d+) .* desktop\n", v.cmd("ps"))[1]
        assert v.cmd("fg " + number) == "that one has the screen already\n"
        assert " desktop" in v.cmd("help")
        v.press("q")
        v.wait_for(v.is_text)
        assert v.cmd("echo again") == "again\n"         # not a word about it
        assert v.cmd("") == ""

        # It doesn't stay in the way of anything.
        assert v.cmd("mkdir d") == v.cmd("cd d") == ""
        assert v.cmd("desktop q") == ELSEWHERE
        assert v.cmd("cd") == v.cmd("mv d e") == ""
        v.settle()
        v.press("q")
        v.wait_for(lambda: "\nocto:/d> desktop q\nocto:/d> cd\n" in
                   "\n".join(v.screen()))

        v.send("desktop x\r")
        v.expect("page fault in 'desktop'")
        v.wait_for(v.is_text)
        v.wait_for(lambda: any("page fault in 'desktop'" in row
                               for row in v.screen()))
        v.prompt_until(lambda: b"desktop killed\r\n" in v.out)

        v.cmd("test/screen.elf q &")
        v.settle()
        assert v.cmd("desktop") == \
            "the desktop can't start: another program has the screen\n"
        v.press("q")
        v.wait_for(v.is_text)
        v.cmd("rm bin/desktop.elf")
        assert v.cmd("desktop").endswith("no such file: /bin/desktop.elf\n")
        v.send("deskt\t")
        v.expect("desktop ")
