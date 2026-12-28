"""The games: played by a program that knows the rules, on the VGA screen and
on a model of a serial terminal."""

import os
import re
import struct
import time

from octo import PROMPT, VM
from test_storage import FAULTY

CTRL_C, KILL, CTRL_L = "\x03", "\x1c", "\x0c"
UP, DOWN, RIGHT, LEFT = "\x1b[A", "\x1b[B", "\x1b[C", "\x1b[D"
KEY = {(0, -1): UP, (0, 1): DOWN, (1, 0): RIGHT, (-1, 0): LEFT}
BLACK, RED, GREEN, YELLOW, BLUE, MAGENTA, CYAN, WHITE = range(8)
PLAIN = (WHITE, False, BLACK)
VGA_COLOR = [0, 4, 2, 6, 1, 5, 3, 7]    # both ways


class Terminal:
    """An 80x24 terminal with colours and a second screen. It knows only what
    the games may use, and fails when something is written in the last column.
    A cell is (character, (foreground, bright, background))."""

    def __init__(self):
        self.cells, self.aside = self.empty(), None
        self.row = self.col = 0
        self.color, self.cursor = PLAIN, True
        self.heads = []         # everywhere a snake's head has been drawn
        self.rest = ""

    @staticmethod
    def empty(color=PLAIN):
        return [[(" ", color)] * 80 for _ in range(24)]

    def feed(self, data):
        text = self.rest + data.decode("latin1")
        self.rest = re.search(r"(\x1b(\[[\d;?]*)?)?\Z", text)[0]
        text = text[:len(text) - len(self.rest)]
        for m in re.finditer(r"\x1b\[([\d;?]*)([@-~])|(.)", text, re.S):
            params, final, char = m.groups()
            if char == "\r":
                self.col = 0
            elif char == "\n":
                self.row += 1
                if self.row == 24:
                    self.cells, self.row = self.cells[1:], 23
                    self.cells.append([(" ", self.color)] * 80)
            elif char:
                assert " " <= char <= "~", repr(char)
                assert self.aside is None or self.col < 79, "too far right"
                if char == "o" and self.color == (BLACK, False, YELLOW) and \
                        self.col % 2:
                    self.heads.append((self.col // 2, self.row - 2))
                self.cells[self.row][self.col] = char, self.color
                self.col += 1
            elif final == "H":
                row, col = params.split(";") if params else (1, 1)
                self.row, self.col = int(row) - 1, int(col) - 1
                assert self.row < 24 and self.col < 79
            elif final == "J":
                assert params == "2"
                self.cells = self.empty(self.color)
            elif final == "m":
                self.set_color(params)
            elif params == "?25":
                self.cursor = final == "h"
            elif params == "?1049":
                if final == "h":
                    self.aside = self.cells, self.row, self.col
                    self.cells = self.empty()
                else:
                    self.cells, self.row, self.col = self.aside
                    self.aside = None
            else:
                assert params == "?2004", (params, final)

    def set_color(self, params):
        fore, bright, back = self.color
        for p in map(int, params.split(";")):
            if p == 0:
                fore, bright, back = PLAIN
            elif p == 1:
                bright = True
            elif 30 <= p < 38:
                fore = p - 30
            else:
                assert 40 <= p < 48, p
                back = p - 40
        self.color = fore, bright, back

    def text(self):
        return ["".join(c for c, _ in row).rstrip() for row in self.cells]


def look(cells):
    """What can be seen: the colour of a space is only the one behind it."""
    return [[(c, color[2] if c == " " else color) for c, color in row]
            for row in cells]


class Game:
    """A game running in a VM."""

    def __init__(self, vm, line, wait=True):
        self.v, self.t, self.fed = vm, Terminal(), len(vm.out)
        self.before = vm.screen()
        vm.mark = len(vm.out)
        vm.send(line + "\r")
        if wait:
            self.wait(lambda s: "Q: quit" in s[23] and "Score" in s[0])

    def screen(self):
        """What a serial terminal shows by now."""
        fed, self.fed = self.fed, len(self.v.out)
        self.t.feed(bytes(self.v.out[fed:self.fed]))
        return self.t.text()

    def wait(self, condition, timeout=20):
        try:
            self.v.wait_for(lambda: condition(self.screen()), timeout)
        except AssertionError:
            raise AssertionError("the screen is:\n" + "\n".join(self.screen()))
        return self.screen()

    def says(self, text, timeout=20):
        return self.wait(lambda s: any(text in row for row in s), timeout)

    def vga(self):
        """The same for the VGA screen, without the bottom row."""
        path = os.path.join(self.v.dir, "vga")
        self.v.monitor(f'pmemsave 0xb8000 4000 "{path}"')
        with open(path, "rb") as f:
            data = f.read()
        cells = [(chr(c), (VGA_COLOR[a & 7], bool(a & 8), VGA_COLOR[a >> 4]))
                 for c, a in zip(data[::2], data[1::2])]
        assert all(c == " " for c, _ in cells[24 * 80:])
        return [cells[i:i + 80] for i in range(0, 24 * 80, 80)]

    def vga_cursor(self):
        """Can it be seen?"""
        self.v.monitor("o /b 0x3d4 0xa")
        value = self.v.monitor("i /b 0x3d5").split("= ")[1].split()[0]
        return not int(value, 16) & 0x20

    def same_on_vga(self):
        """Not while something moves."""
        def same():
            self.screen()
            return look(self.vga()) == look(self.t.cells)
        self.v.wait_for(same, 5)

    def field(self, left, width, height=20):
        """The game's cells, two columns each, on both screens."""
        return [["".join(c for c, _ in row[left + 2 * x:left + 2 * x + 2])
                 for x in range(width)] for row in self.t.cells[2:2 + height]]

    def number(self, name):
        return int(re.search(name + r" +(\d+)", "\n".join(self.screen()))[1])

    def quit(self, *keys):
        """Quit from a menu, or with other keys: Ctrl-C if time matters, as the
        game may be over by now. The screen must be as it was, with a line
        more. Returns that."""
        for key in keys or ("q",):
            self.v.send(key)
        said = self.v.expect(PROMPT)
        self.screen()
        assert self.t.aside is None and self.t.cursor
        rows = [r for r in self.before if r]
        s = [r for r in self.v.screen() if r]
        # The row with the command; those above may have moved up since.
        at = max(i for i, r in enumerate(s) if r.startswith("octo:/> "))
        assert s[:at] == rows[:-1][-at:], (rows, s)
        assert s[-1] == "octo:/>"
        time.sleep(0.05)        # the kernel uses the same ports at every tick
        self.v.wait_for(self.vga_cursor)
        return "\n".join(s[at + 1:-1])


class Chance:
    """The random numbers of the games."""

    def __init__(self, seed):
        self.state = seed

    def __call__(self, n):
        self.state = x = (self.state + 0x9E3779B9) & 0xFFFFFFFF
        x = (x ^ x >> 16) * 0x21F0AAAD & 0xFFFFFFFF
        x = (x ^ x >> 15) * 0x735A2D97 & 0xFFFFFFFF
        return (x ^ x >> 15) % n


# ---- snake ----------------------------------------------------------------

class Snake:
    """The rules of snake."""
    W, H = 38, 20

    def __init__(self, seed, level=1):
        self.chance, self.first = Chance(seed), level
        self.body = [(x, 10) for x in range(3, 7)]
        self.way = 1, 0
        self.grow = self.eaten = self.score = 0
        self.alive = True
        self.place_food()

    @property
    def level(self):
        return min(self.first + self.eaten // 5, 10)

    def place_food(self):
        free = [(x, y) for y in range(self.H) for x in range(self.W)
                if (x, y) not in self.body]
        self.food = free[self.chance(len(free))] if free else None

    def step(self, way=None):
        if way and way != (-self.way[0], -self.way[1]):
            self.way = way
        x, y = self.body[-1]
        to = x + self.way[0], y + self.way[1]
        if not (0 <= to[0] < self.W and 0 <= to[1] < self.H):
            self.alive = False
            return
        if self.grow:
            self.grow -= 1
        else:
            self.body.pop(0)
        if to in self.body:
            self.alive = False
            return
        self.body.append(to)
        if to == self.food:
            self.score += 10 * self.level
            self.eaten += 1
            self.grow += 3
            self.place_food()

    def field(self):
        f = [["  "] * self.W for _ in range(self.H)]
        for x, y in self.body:
            f[y][x] = "()"
        f[self.food[1]][self.food[0]] = "<>"
        f[self.body[-1][1]][self.body[-1][0]] = "oo"
        return f

    def path(self):
        """The shortest way to the food, or a step that isn't the end."""
        start = self.body[-1]
        came, todo = {start: None}, [start]
        for at in todo:
            if at == self.food:
                way = []
                while came[at]:
                    before = came[at]
                    way.insert(0, (at[0] - before[0], at[1] - before[1]))
                    at = before
                return way
            for way in KEY:
                to = at[0] + way[0], at[1] + way[1]
                if to not in came and to not in self.body and \
                        0 <= to[0] < self.W and 0 <= to[1] < self.H:
                    came[to] = at
                    todo.append(to)
        return [came and next(iter(
            (x - start[0], y - start[1]) for x, y in todo[1:2]), (1, 0))]


def shows(g, model):
    """Wait until both screens show what the model says."""
    g.wait(lambda s: g.field(1, Snake.W) == model.field() and
           g.number("Score") == model.score)
    assert g.number("Level") == model.level
    g.same_on_vga()


def food_ahead(level=1):
    """A seed with the first food where the snake goes anyway, with room
    behind it."""
    for seed in range(10000):
        x, y = Snake(seed, level).food
        if y == 10 and 12 < x < 20:
            return seed
    raise AssertionError("no such seed")


def test_a_long_game_of_snake(image):
    """Turn by turn, to the end."""
    with VM(image) as v:
        g = Game(v, "snake -s 7 -t")
        model = Snake(7)
        shows(g, model)
        assert not g.vga_cursor()
        while model.eaten < 16:
            keys = ""
            for way in model.path():
                keys += " " if way == model.way and len(keys) % 2 else KEY[way]
                model.step(way)
                assert model.alive
            v.send(keys)
            shows(g, model)
        assert model.level == 4 and model.score == 10 * 5 * 6 + 40

        # Backwards is no direction, and no step either.
        back = KEY[-model.way[0], -model.way[1]]
        v.send(back * 3 + "m")
        g.says("Sound off")
        shows(g, model)
        # Round in circles, until it bites itself.
        while model.alive:
            x, y = model.way
            model.step((-y, x))
            v.send(KEY[-y, x])
        s = game_over(g)
        assert g.number("Score") == model.score
        assert not any("<--" in row for row in s), "it must not count"
        assert g.quit() == f"snake: {model.score} points"
        assert "no such file" in v.cmd("cat snake.hi")


def test_winning_snake(image):
    """It grows until there is no room left."""
    def onward(x, y):
        """A way that comes through every cell: up and down, and back along
        the top."""
        if y == 0 and x < Snake.W - 1:
            return 1, 0
        if x % 2:                           # downwards
            return (0, 1) if y < Snake.H - 1 else (-1, 0)
        return (0, -1) if y > 1 or x == 0 else (-1, 0)

    model, letter = Snake(3), dict(zip(KEY, "wsda"))
    with VM(image) as v:
        g = Game(v, "snake -s 3 -t")
        while model.food:
            keys = ""                       # no more than can wait there
            while model.food and len(keys) < 2000:
                way = onward(*model.body[-1])
                model.step(way)
                assert model.alive
                keys += letter[way]
            v.send(keys)
            g.wait(lambda s: g.number("Score") == model.score, 60)
        g.says("THE FIELD IS FULL: YOU HAVE WON")
        g.same_on_vga()
        assert g.quit() == f"snake: {model.score} points"


def test_the_same_number_gives_the_same_game(image):
    with VM(image) as v:
        g = Game(v, "snake -s 123456789 -t")
        shows(g, Snake(123456789))
        v.send("   p")
        g.says("PAUSE")
        v.send("n")
        shows(g, Snake(123456789))
        g.quit("q", "q")
        seen = set()
        for _ in range(3):
            g = Game(v, "snake -t")
            seen.add(str(g.field(1, Snake.W)))
            g.quit("qq")
        assert len(seen) > 1


def path_of(g):
    """The steps that the snake has made since the last call."""
    g.screen()
    heads, g.t.heads = g.t.heads, g.t.heads[-1:]
    # It is drawn again where it is when something in its row changes.
    heads = [h for i, h in enumerate(heads) if i == 0 or h != heads[i - 1]]
    return [(b[0] - a[0], b[1] - a[1]) for a, b in zip(heads, heads[1:])]


def test_every_turn_of_the_snake_counts(image):
    """In real time: one turn for each step, however quickly they are typed,
    and none twice."""
    with VM(image) as v:
        def turns(keys, want, pause=0):
            g = Game(v, "snake -s 7")
            v.send(keys[0])
            for key in keys[1:]:
                time.sleep(pause)
                v.send(key)
            path = []

            def done():
                path.extend(path_of(g))
                while path and path[0] == (1, 0):
                    del path[0]             # before the first turn
                return len(path) > len(want) + 1
            v.wait_for(done)
            assert path[:len(want)] == want, (keys, path)
            assert set(path[len(want):]) == {want[-1]}, (keys, path)
            g.quit(CTRL_C)

        up, down, right, left = (0, -1), (0, 1), (1, 0), (-1, 0)
        turns(["wa"], [up, left])           # a U-turn takes two steps
        turns([UP + LEFT], [up, left])
        turns(["wdwdsdsdwawa"], [up, right, up, right, down, right, down, right,
                                 up, left, up, left])
        turns(["wwwwwww" + "s" + "aaaa" + "d"], [up, left])
        turns(["WaS"], [up, left, down])
        # The end of an escape sequence is no letter, whenever it comes.
        turns(["\x1b", "[", "A"], [up], 0.3)
        turns(["\x1b", "O", "B"], [down], 0.3)
        turns(["\x1b[1;5A\x1b[D"], [up, left])


def test_pausing(image):
    with VM(image) as v:
        g = Game(v, "snake -s 7")
        for key in "p", "q":
            v.send(key)
            g.says("P: go on")
            time.sleep(0.2)
            g.same_on_vga()
            shown = len(v.out)
            time.sleep(0.7)
            assert len(v.out) == shown, "it goes on"
            v.send("x\x1b")                 # not a key for this
            path_of(g)
            v.send("p" if key == "p" else UP)
            v.wait_for(lambda: path_of(g))
            assert not any("PAUSE" in row for row in g.screen())
        v.send(CTRL_L)
        v.wait_for(lambda: v.out.count(b"\x1b[2J") == 2)
        assert g.quit(CTRL_C) == "snake: 0 points"


def game_over(g):
    """Wait for the end, and all that is shown then."""
    return g.wait(lambda s: any("GAME OVER" in r for r in s) and
                  any("N: new game   Q: quit" in r for r in s))


def test_high_scores(image):
    seed = food_ahead(10)

    def play(v, times=1):
        """Get 100 points. Returns the list, where these are, and whether it
        was saved."""
        g = Game(v, f"snake -l 10 -s {seed}")
        for i in range(times):
            if i:
                v.send("n")
                g.wait(lambda s: not any("GAME" in row for row in s))
            s = game_over(g)
        g.same_on_vga()
        text = g.quit()
        assert text.startswith("snake: 100 points"), text
        rows = [r.split() for r in s[8:16]]
        return ([int(r[1]) for r in rows if len(r) > 1 and r[0].isdigit()],
                [int(r[0]) for r in rows if "<--" in r],
                "saved" not in text)

    damaged = (             # what is no score counts for nothing
        (b"", [100], [1]),
        (b"500\n100\n7\n300\n", [500, 300, 100, 100, 7], [4]),
        (b"5\r\n600", [600, 100, 5], [2]),
        (b"999\n998\n997\n996\n995\n994\n", [999, 998, 997, 996, 995], []),
        (b"\xff\x00garbage\n-5\n0\n1e3\n123456789\n102\n" * 20, [102] * 5,
         []),
        (b"1" * 700 + b"\n700\n", [100], [1]),
        (b"8\n" * 255 + b"\n1234\n", [100, 8, 8, 8, 8], [1]))

    def setup(v):
        for i, (data, _, _) in enumerate(damaged):
            v.put(f"/DAMAGED{i}", data)

    with VM(image, setup=setup) as v:
        assert play(v) == ([100], [1], True)
        assert v.cmd("cat /snake.hi") == "100\n"
        v.poweroff()
        v.start()
        assert play(v, 2) == ([100, 100, 100], [3], True)

        for i, (data, want, mine) in enumerate(damaged):
            v.cmd(f"cp damaged{i} snake.hi")
            assert play(v) == (want, mine, True), data[:80]
            if mine:
                assert v.cmd("cat snake.hi") == \
                    "".join(f"{n}\n" for n in want)
            else:
                assert v.cmd("wc snake.hi").endswith(f" {len(data)} bytes\n")
        v.poweroff()
        clean, report = v.fsck()
        assert clean, report


def test_high_scores_that_cannot_be_saved(image):
    """The game says so and goes on, and the old ones stay."""
    seed = food_ahead(10)

    def play(v):
        g = Game(v, f"snake -l 10 -s {seed}")
        s = game_over(g)
        assert any("The scores can't be saved!" in r for r in s), s
        assert any(r.split() == ["1", "100", "<--"] for r in s), s
        g.same_on_vga()                     # no trace of the kernel's message
        v.send("n")
        g.wait(lambda s: "GAME OVER" not in "".join(s))
        text = g.quit(CTRL_C)
        assert "the scores could not be saved in /snake.hi" in \
            text.replace("\n", ""), text

    def fill(v):
        part = v.mtools("mdir", "::").decode().splitlines()[-2]
        free = int(part.replace("bytes free", "").replace(" ", ""))
        v.put("/FILLER", bytes(free))

    with VM(image, setup=fill) as v:
        play(v)
        assert "no such file" in v.cmd("cat snake.hi")
        v.poweroff()
        assert v.fsck()[0]
    with VM(image, setup=lambda v: v.mtools("mmd", "::/SNAKE.HI")) as v:
        play(v)
        assert v.cmd("rm snake.hi") == ""       # still a directory
    # A file that is too long for one cluster, on a full disk
    with VM(image, setup=lambda v: (v.put("/SNAKE.HI", b"5\n" * 9000),
                                    fill(v))) as v:
        play(v)
        assert v.cmd("wc snake.hi") == "9000 lines, 9000 words, 18000 bytes\n"

    # One that can't be read this time. What is in it isn't lost.
    old = b"5000\n4000\n3000\n"

    def unreadable(v):
        v.put("/SNAKE.HI", old)
        with open(v.img, "rb") as f:
            sector = f.read().index(old) // 512
        with open(v.dir + "/rules", "w") as f:
            f.write('[inject-error]\nevent = "read_aio"\nonce = "on"\n'
                    f'sector = "{sector}"\nerrno = "5"\n')
    with VM(image, setup=unreadable, drive=FAULTY) as v:
        play(v)
        assert v.cmd("cat snake.hi") == old.decode()


# ---- blocks -----------------------------------------------------------------

SHAPES = [["....", "####", "....", "...."], ["...", "###", "..."],
          ["#..", "###", "..."], ["..#", "###", "..."], [".#.", "###", "..."],
          [".##", "##.", "..."], ["##.", ".##", "..."], ["##", "##"],
          ["#.", "##"]]


class Blocks:
    """The rules of blocks."""
    W, H = 12, 20

    def __init__(self, seed, level=1):
        self.chance, self.first = Chance(seed), level
        self.cells = [[0] * self.W for _ in range(self.H)]
        self.bag = []
        self.rows = self.score = 0
        self.alive = True
        self.next = self.take()
        self.new_piece()

    @property
    def level(self):
        return min(self.first + self.rows // 8, 10)

    def take(self):
        self.bag = self.bag or list(range(len(SHAPES)))
        i = self.chance(len(self.bag))
        shape = self.bag[i]
        last = self.bag.pop()
        if i < len(self.bag):
            self.bag[i] = last
        return [[c == "#" for c in row] for row in SHAPES[shape]]

    def new_piece(self):
        self.piece, self.next = self.next, self.take()
        self.x, self.y = (self.W - len(self.piece)) // 2, 0
        self.alive = self.fits(self.x, self.y, self.piece)

    def parts(self, x, y, piece):
        return [(x + c, y + r) for r, row in enumerate(piece)
                for c, there in enumerate(row) if there]

    def fits(self, x, y, piece):
        return all(0 <= px < self.W and 0 <= py < self.H and
                   not self.cells[py][px] for px, py in self.parts(x, y, piece))

    def key(self, key):
        if key in "ad":
            to = self.x + (1 if key == "d" else -1)
            if self.fits(to, self.y, self.piece):
                self.x = to
        elif key == "w":
            piece = [list(row) for row in zip(*self.piece[::-1])]
            for aside in 0, -1, 1, -2, 2:
                if self.fits(self.x + aside, self.y, piece):
                    self.x, self.piece = self.x + aside, piece
                    break
        elif key in "s ":
            while self.fits(self.x, self.y + 1, self.piece):
                self.y += 1
                if key == "s":
                    return
            self.land()

    def land(self):
        for x, y in self.parts(self.x, self.y, self.piece):
            self.cells[y][x] = 1
        left = [row for row in self.cells if not all(row)]
        full = self.H - len(left)
        self.score += 5 + [0, 50, 150, 300, 600][full] * self.level
        self.rows += full
        self.cells = [[0] * self.W for _ in range(full)] + left
        self.new_piece()

    def field(self):
        f = [["[]" if c else " ." for c in row] for row in self.cells]
        for x, y in self.parts(self.x, self.y, self.piece):
            f[y][x] = "[]"
        return f

    def copy(self):
        new = Blocks.__new__(Blocks)
        new.__dict__.update(self.__dict__, cells=[r[:] for r in self.cells],
                            bag=self.bag[:], chance=Chance(self.chance.state))
        return new

    def best_keys(self):
        """Keys that put the piece where it does the least harm."""
        def harm(keys):
            m = self.copy()
            for key in keys:
                m.key(key)
            if not m.alive:
                return 1e9
            holes = high = rough = 0
            tops = []
            for x in range(self.W):
                column = [m.cells[y][x] for y in range(self.H)]
                top = column.index(1) if 1 in column else self.H
                holes += column[top:].count(0)
                tops.append(self.H - top)
            high = sum(tops)
            rough = sum(abs(a - b) for a, b in zip(tops, tops[1:]))
            return holes * 8 + high + rough - 9 * (m.rows - self.rows)
        return min(("w" * turns + side * n + " " for turns in range(4)
                    for side in "ad" for n in range(8)), key=harm)


def blocks_show(g, model):
    # The new piece at the end of a game may cover others: that is fine.
    g.wait(lambda s: g.field(20, Blocks.W) == model.field() and
           g.number("Score") == model.score)
    assert g.number("Rows") == model.rows
    assert g.number("Level") == model.level
    g.same_on_vga()


def test_a_long_game_of_blocks(image):
    with VM(image) as v:
        g = Game(v, "blocks -s 5 -t")
        model = Blocks(5)
        blocks_show(g, model)
        for key in "aaaaaaaaddddddddddddwwwwwaaaaaaaaaaasssw":
            model.key(key)                  # against the walls
        v.send("aaaaaaaaddddddddddddwwwwwaaaaaaaaaaasssw")
        blocks_show(g, model)
        most = 0
        while model.rows < 18:
            before = model.rows
            keys = model.best_keys()
            for key in keys:
                model.key(key)
            assert model.alive
            v.send(keys)
            most = max(most, model.rows - before)
            if model.rows > before or model.score % 25 == 0:
                blocks_show(g, model)
        assert model.level == 3 and most > 1
        while model.alive:
            model.key(" ")
            v.send(" ")
        game_over(g)
        assert g.number("Score") == model.score
        assert g.quit() == f"blocks: {model.score} points"


def test_blocks_in_real_time(image):
    """The pieces fall by themselves, and typing ahead loses no key."""
    with VM(image) as v:
        g = Game(v, "blocks -s 5 -l 5")
        model = Blocks(5, 5)

        def lowest():
            rows = [i for i, r in enumerate(g.field(20, Blocks.W))
                    if "[]" in r]
            return max(rows) if rows else -1
        for row in 3, 5, 7:
            g.wait(lambda s: lowest() >= row)
        g.quit(CTRL_C)

        g = Game(v, "blocks -s 5 -l 5")
        keys = ""
        while model.rows < 3:               # all of it at once
            new = model.best_keys()
            keys += new
            for key in new:
                model.key(key)
        v.send(keys)
        g.wait(lambda s: g.number("Rows") == model.rows, 30)
        assert g.number("Score") == model.score
        # Down to the bottom, where only the last one ends it.
        while model.alive:
            model.key(" ")
            v.send(" ")
        s = game_over(g)
        assert g.number("Score") == model.score
        assert any(str(model.score) in r and "<--" in r for r in s), s
        g.quit()
        assert v.cmd("cat /blocks.hi") == f"{model.score}\n"


# ---- both -------------------------------------------------------------------

def test_how_the_games_can_be_started(image):
    with VM(image) as v:
        for name in "snake", "blocks":
            for args in ("x", "-x", "-s", "-s x", "-s 1234567890", "-l", "-l 0",
                         "-l 11", "-t -s", "-s 1 2", "-tq", "-long"):
                out = v.cmd(f"{name} {args}")
                assert out.startswith(f"usage: {name} [-l "), (args, out)
                assert out.endswith("exit code 1\n")
            for line in ("{} < hello.txt", "{} > out", "{} | wc",
                         "cat hello.txt | {}"):
                assert "needs the keyboard and the screen" in \
                    v.cmd(line.format(name)), line
            v.mark = len(v.out)
            v.send(f"{name} &\r")
            v.expect(f"{name}: can't run in the background\r\n")
            v.cmd("sleep .1")
        g = Game(v, "snake -q -t -l 10 -s 7")
        s = g.screen()
        assert "Level 10" in s[0] and s[0].endswith("Sound off")
        shows(g, Snake(7, 10))
        g.quit("qq")


def test_every_way_out(image):
    """The screen is back and the keyboard is the shell's, even if the game
    was killed."""
    with VM(image) as v:
        v.cmd("cat lorem.txt")              # a full screen
        for name in "snake", "blocks":
            for keys, said in (("qq", " points"), (CTRL_C, " points"),
                               ("p" + CTRL_C, " points"), ("ppp" + KILL, "^C")):
                v.cmd("clear")
                v.cmd("echo one")
                v.cmd("color 14 1")
                g = Game(v, name)
                assert said in g.quit(keys), keys
                assert v.cmd("echo fine") == "fine\n"
                attr = g.vga()[4][0][1]
                assert attr == (YELLOW, True, BLUE), attr
        # What is typed behind the end of a game isn't lost.
        g = Game(v, "snake -t")
        v.send("wqqecho mine\r")
        v.expect("points\r\n")
        assert "\nmine\n" in v.expect(re.compile(rb"mine\r\n[^\n]*> "))


def test_drawing_again(image):
    """All of it, for a terminal that shows something else by now."""
    with VM(image) as v:
        Game(v, "snake -t -s 7")
        start = len(v.out)
        v.send(CTRL_L)
        v.wait_for(lambda: b"\x1b[2J" in v.out[start:])
        g = Game.__new__(Game)
        g.v, g.t, g.fed = v, Terminal(), v.out.rindex(b"\x1b[2J")
        shows(g, Snake(7))
        v.send(CTRL_C)
        v.expect("points")


def test_what_others_print_during_a_game(image):
    """The game doesn't notice, and afterwards it is there. That is so, too,
    for a program that has had the keyboard and is in the background now: its
    end isn't that of the game."""
    with VM(image) as v:
        v.cmd("cat lorem.txt | test/raw.elf 100 &")
        v.cmd("ticker &")
        g = Game(v, "snake -t -s 7")
        ticks = v.out.count(b"[tick]")
        time.sleep(3)
        shows(g, Snake(7))
        assert v.out.count(b"[tick]") == ticks
        v.send(CTRL_C)
        v.expect("points")
        assert b"ticker done\r\n" in v.out


def test_playing_on_the_keyboard(image):
    with VM(image) as v:
        v.keys(*"snake", "spc", "minus", "s", "spc", "7", "spc", "minus", "t",
               "ret")
        g = Game.__new__(Game)
        g.v, g.t, g.fed = v, Terminal(), v.out.index(b"\x1b[?1049h")
        model = Snake(7)
        shows(g, model)
        for key, way in (("up", (0, -1)), ("right", (1, 0)), ("down", (0, 1)),
                         ("a", (-1, 0)), ("spc", None), ("shift-w", (0, -1)),
                         ("left", (-1, 0))):
            v.keys(key)
            model.step(way)
            shows(g, model)
        v.keys("q", "q")
        v.expect("points")


def idle_address(v):
    """Where the CPU is most of the time, and how much that is."""
    seen = {}
    for _ in range(100):
        eip = re.search(r"EIP=([0-9a-f]+)", v.monitor("info registers"))[1]
        seen[eip] = seen.get(eip, 0) + 1
        time.sleep(0.003)
    return max(seen.items(), key=lambda item: item[1])


def test_the_cpu_rests_while_a_game_waits(image):
    with VM(image) as v:
        rest, often = idle_address(v)       # the shell waits for a key
        assert often > 90

        def idle():
            where, often = idle_address(v)
            return where == rest and often > 60

        def play(line, keys):
            """How much a game takes from another program, in percent."""
            v.cmd("test/timing.elf o 200 &")
            v.mark = len(v.out)
            v.send(line + "\r")
            v.expect("Q: quit")
            v.send(keys)
            # When that one is done, there is nothing left to do.
            v.wait_for(idle, 30)
            v.send(CTRL_C)
            text = v.expect(re.compile(rb"others took \d+%"))
            v.expect("points\r\n")
            v.expect(PROMPT)
            return int(re.search(r"took (\d+)", text)[1])

        for game in (("snake -s 7 -l 3", "wawdwd"), ("blocks -s 7 -l 10", ""),
                     ("snake", "p")):
            # Again if a busy computer has taken some from both of them.
            assert any(play(*game) <= 15 for _ in range(4)), game


def test_little_is_sent(image):
    """It has to be smooth at 115200 baud, which is 115 bytes in a tick."""
    with VM(image) as v:
        g = Game(v, "snake -s 7 -l 10")
        v.wait_for(lambda: path_of(g))
        begin, steps = g.fed, 0
        while steps < 10:
            steps += len(path_of(g))
        assert (g.fed - begin) / steps < 100
        g.quit(CTRL_C)

        # One piece all the way down, with the picture around it.
        begin = len(v.out)
        g = Game(v, "blocks -s 7 -l 10")
        v.send("  p")
        g.says("P: go on")
        assert len(v.out) - begin < 6000
        g.quit()


def test_the_levels_get_faster(image):
    with VM(image) as v:
        def clock():
            return int(re.search(r"\((\d+) ticks", v.cmd("uptime"))[1])

        took = {}
        for level in 1, 5, 10:
            start = clock()
            g = Game(v, f"snake -s 7 -l {level}")
            game_over(g)                    # it has run into the wall
            g.quit()
            took[level] = clock() - start
        steps = Snake.W - 6
        assert took[1] >= 16 * steps > took[5] >= 10 * steps > took[10] >= \
            5 * steps, took


def heard(v):
    """The pitches in the file that QEMU recorded, without repetition."""
    with open(os.path.join(v.dir, "wav"), "rb") as f:
        header, data = f.read(44), f.read()
    channels, rate = struct.unpack("<HI", header[22:28])
    sound = struct.unpack(f"<{len(data) // 2}h", data[:len(data) & ~1])
    sound = sound[::channels]
    up = [i for i in range(1, len(sound)) if sound[i - 1] <= 0 < sound[i]]
    notes = []
    for a, b, c in zip(up, up[1:], up[2:]):
        note = 2 * rate / (c - a)
        if abs((b - a) - (c - b)) <= 1 and \
                (not notes or abs(note - notes[-1]) > note * 0.06):
            notes.append(note)
    return notes


def test_the_sound_of_a_game(image):
    wav = ("-drive format=raw,file={} -audiodev wav,id=snd,path={dir}/wav "
           "-machine pcspk-audiodev=snd")
    eat, end = (880, 1320), (440, 330, 262, 196)
    seed = food_ahead(10)
    for line, key, tunes in ((f"snake -s {seed}", "", eat + end),
                             (f"snake -s {seed} -q", "", ()),
                             ("snake -s 7", "m", ()),
                             ("snake -s 7 -q", "m", end)):
        with VM(image, drive=wav) as v:
            g = Game(v, line + " -l 10")
            v.send(key)
            game_over(g)
            time.sleep(1)
            g.quit()
            v.poweroff()
            notes = heard(v)
            assert bool(notes) == bool(tunes), (line, key, notes)
            for want in tunes:
                assert any(abs(n - want) < want * 0.04 for n in notes), \
                    (want, notes)
