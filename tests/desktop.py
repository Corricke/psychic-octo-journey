"""Use the desktop as somebody does who looks at the screen: find texts in its
picture, with the fonts that are drawn in user/desktop, and click there."""

import re

from octo import PROMPT
from test_make import ROOT

W, H = 512, 342
# In the menu bar: the pointer must not reach down into the menu.
BAR = 4
OCTOPUS = 14, BAR               # the first menu has a picture for its name
AWAY = W // 2, H - 3            # here the pointer covers nothing
# What QEMU calls these keys, on the US layout.
KEYS = {" ": "spc", ".": "dot", ",": "comma", "/": "slash", "-": "minus",
        "\n": "ret", "\t": "tab", ":": "shift-semicolon", "?": "shift-slash",
        "'": "apostrophe", '"': "shift-apostrophe", ";": "semicolon",
        "=": "equal", "+": "shift-equal", "(": "shift-9", ")": "shift-0",
        "*": "shift-8", "$": "shift-4", "&": "shift-7", "#": "shift-3",
        "@": "shift-2", "%": "shift-5", "\\": "backslash",
        "!": "shift-1", "<": "shift-comma", ">": "shift-dot", "^": "shift-6",
        "{": "shift-bracket_left", "}": "shift-bracket_right"}


class Font:
    """The drawings of a font: characters, and rows of # and . for each."""

    def __init__(self, name, rows):
        source = (ROOT / f"user/desktop/font_{name}.c").read_text()
        lines = [re.sub(r"\\(.)", r"\1", line) for line in
                 re.findall(r'^    "((?:[^"\\]|\\.)*)",$', source, re.M)]
        self.rows, self.glyphs = rows, []
        for i in range(0, len(lines), rows + 1):
            names, *dots = (line.split() for line in lines[i:i + rows + 1])
            self.glyphs += [(name, list(glyph)) for name, *glyph in
                            zip(names, *dots, strict=True)]
        self.by_name = dict(self.glyphs)
        self.by_name[" "] = self.by_name.pop("␣")
        # Between two characters. The cells of the terminal have it inside.
        self.gap = "" if name == "terminal" else "."

    def draw(self, text):
        """The rows of a line of text. Letters with accents aren't there."""
        return [self.gap.join(self.by_name[c][row] for c in text)
                for row in range(self.rows)]

    def find(self, picture, text):
        """Where the text begins, each as (x, y) of its upper left dot."""
        rows = [(y, row) for y, row in enumerate(self.draw(text))
                if "#" in row]
        first, places = rows[0][0], []
        for y in range(H - rows[-1][0]):
            x = picture[y + first].find(rows[0][1])
            while x >= 0:
                if all(picture[y + i].startswith(row, x) for i, row in rows):
                    places.append((x, y))
                x = picture[y + first].find(rows[0][1], x + 1)
        return places


class Faint:
    """A font with only every other dot of its letters, as for what can't be
    chosen: these, or with `odd` the others."""

    def __init__(self, font, odd):
        self.font, self.rows, self.odd = font, font.rows, odd

    def draw(self, text):
        return ["".join("." if (x + y) % 2 == self.odd else c
                        for x, c in enumerate(row))
                for y, row in enumerate(self.font.draw(text))]

    find = Font.find


SYSTEM, SMALL = Font("system", 12), Font("small", 9)
TERMINAL = Font("terminal", 10)


def trim(rows):
    """Without white rows and columns around the black dots."""
    rows = [row for row in rows if "#" in row]
    left = min((row.index("#") for row in rows), default=0)
    return [row[left:].rstrip(".") for row in rows]


def reads(picture, x, y, w, h, text, font=SYSTEM):
    """Is this text all there is in a white rectangle?"""
    return trim(row[x:x + w] for row in picture[y:y + h]) == \
        trim(font.draw(text))


def inverted(picture):
    return [row.translate({35: 46, 46: 35}) for row in picture]


def is_grey(picture, x, y, w, h):
    """Nothing but the checkerboard, or black and white dots of a letter that
    has lost every other dot."""
    return not any(picture[j][i] == "#" and (i + j) % 2
                   for j in range(y, y + h) for i in range(x, x + w))


def begin(v, command="desktop"):
    """From the shell to the desktop, which rests for the first time. The
    prompt is there again before the screen has changed."""
    before = v.screen_state()["quiet"]
    v.send(command + "\r")
    v.expect(PROMPT, 30)
    v.wait_for(lambda: v.screen_state()["quiet"] > before, 30)


def after_welcome(v):
    """Somebody has begun the desktop, or the disk does: wait until it has
    rested, and the welcome, which comes for a second, is gone."""
    v.wait_for(lambda: v.screen_state()["quiet"] > 0 and
               not see(v, "Welcome to OctoOS."), 60)
    v.settle()


def start(v, command="desktop"):
    begin(v, command)
    after_welcome(v)


def start_and_read(v):
    """The same after a start that has found something on the disk."""
    begin(v)
    v.wait_for(lambda: see(v, "Found on the disk at the start:"), 30)
    v.press("ret")
    v.settle()


def see(v, text, font=SYSTEM):
    """Is it on the screen, once? Then where."""
    places = font.find(v.picture(), text)
    assert len(places) < 2, (text, places)
    return places[0] if places else None


def place(v, text, font=SYSTEM):
    """The middle of a text that has to be there now."""
    v.settle()
    found = see(v, text, font)
    assert found, f"no {text!r} on the screen"
    return (found[0] + len(font.draw(text)[0]) // 2,
            found[1] + font.rows // 2)


def asks_where(v, text, folder):
    """Is this the question: "Save this text in" FOLDER "as:"? The folder is
    what a list shows that is closed."""
    v.settle()
    at, picture = see(v, text), v.picture()
    if not at:
        return False
    x, y = at[0] + 8, at[1] + 19
    width = len(SYSTEM.draw(folder)[0])
    left = max(width + 35, 78)          # of what goes on behind it
    return (x, y) in SYSTEM.find(picture, folder) and \
        picture[y + 1][x + width:x + width + 6] == "." * 6 and \
        any(line == y and abs(at - x - left) < 3
            for at, line in SYSTEM.find(picture, "as:"))


def answer(v, button):
    """Click on a button. The question above it may have the same word."""
    v.settle()
    x, y = max(SYSTEM.find(v.picture(), button), key=lambda at: at[1])
    v.click(x + 10, y + 5)
    v.move_to(*AWAY)
    v.settle()


def type_text(v, text):
    v.press(*(KEYS.get(c) or ("shift-" + c.lower() if c.isupper() else c)
              for c in text))


def drag(v, x, y, to_x, to_y):
    v.drag(x, y, to_x, to_y)
    v.move_to(*AWAY)
    v.settle()


def open_menu(v, menu):
    """By a click. The octopus is called OctoOS."""
    x, _ = OCTOPUS if menu == "OctoOS" else place(v, menu)
    v.click(x, BAR)
    v.move_to(*AWAY)
    v.settle()


def choose(v, menu, item):
    open_menu(v, menu)
    v.click(*place(v, item))
    v.move_to(*AWAY)
    v.settle()
