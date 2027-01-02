"""Sheet: cells, formulas and their files, with mouse and keys on the real
screen."""

import re

from desktop import (AWAY, OCTOPUS, SMALL, SYSTEM, answer, asks_where, choose,
                     inverted, open_menu, reads, see, start, trim, type_text)
from octo import LITTLE, VM
from test_desktop import RTC
from test_files import click as click_icon, on_icon, open_disk, says
from test_make import ROOT
from test_storage import check

LINE, SIDE, USUAL, HEADER = 14, 30, 64, 37      # as in user/desktop/sheet.c
WIDTH, HEIGHT = SIDE + 6 * USUAL, 16 * LINE
BAR = 16
BUDGET = (ROOT / "examples/budget.sheet").read_bytes()


def place_of(name):
    """Row and column of a cell, from 0."""
    letters, digits = re.fullmatch(r"([A-Z]+)(\d+)", name).groups()
    column = 0
    for letter in letters:
        column = column * 26 + ord(letter) - 64
    return int(digits) - 1, column - 1


def bold(number):
    """The dots of digits in bold: each is there twice, side by side."""
    def twice(row):
        return "".join("#" if "#" in pair else "." for pair in
                       zip(row + "..", "." + row + "."))
    return trim(["".join(twice(SMALL.by_name[c][y]) for c in number)
                 for y in range(SMALL.rows)])


class Table:
    """The window in front, by its title. first is the cell at the left top
    when it is scrolled, and widths has the columns that aren't as usual."""

    def __init__(self, v, title, widths=None, first="A1"):
        self.v, self.widths = v, widths or {}
        v.wait_for(lambda: self.find(title))
        v.settle()
        x, y = self.find(title)
        box = v.picture()[y + 1].rindex(".#" + "." * 9 + "#.", 0, x) + 1
        self.x, self.y = box - 8, y + 14 + HEADER
        self.first, self.clicked = place_of(first), None

    def find(self, title):
        """With the stripes of the active one at both sides."""
        picture = self.v.picture()
        return next((at for at in SYSTEM.find(picture, title) if "#" * 18 in
                     picture[at[1] + 3][:at[0]]), None)

    def width(self, column):
        return self.widths.get(column, USUAL)

    def cell(self, name):
        """Its left top, its width and its height, with the grey lines."""
        row, column = place_of(name)
        x = self.x + SIDE + sum(map(self.width,
                                    range(self.first[1], column)))
        return (x, self.y + (row - self.first[0]) * LINE,
                self.width(column), LINE)

    def at(self, name):
        x, y, w, h = self.cell(name)
        return x + w // 2, y + h // 2

    def click(self, name, times=1):
        """Once more at the same place would be two clicks."""
        if name == self.clicked:
            self.click("F16")
        self.clicked = name
        self.v.click(*self.at(name), times)
        self.v.move_to(*AWAY)
        self.v.settle()

    def drag(self, name, to):
        """With a move in between, as a hand does."""
        x, y = self.at(name)
        self.v.move_to(x, y)
        self.v.button(1)
        self.v.move_to(x + 3, y + 1)
        self.v.move_to(*self.at(to))
        self.v.button(0)
        self.v.move_to(*AWAY)
        self.v.settle()

    def shows(self, selected=False, **cells):
        """These cells show this, and nothing else."""
        def right():
            picture = self.v.picture()
            if selected:
                picture = inverted(picture)
            return all(reads(picture, x + 1, y + 1, w - 3, h - 3, text, SMALL)
                       for text, (x, y, w, h) in
                       ((text, self.cell(name))
                        for name, text in cells.items()))
        self.v.wait_for(right)

    def line(self, text, says=""):
        """The line above, and what it says at its right end."""
        both = self.x + 44, self.y - HEADER + 3, WIDTH + BAR - 48, 16

        def right():
            picture = self.v.picture()
            x, y, w, h = both
            if not says:
                return reads(picture, x, y, w, h, text, SMALL)
            wide = len(SMALL.draw(says)[0])
            return reads(picture, x, y, w - wide - 6, h, text, SMALL) and \
                reads(picture, x + w - wide - 3, y, wide + 3, h, says, SMALL)
        self.v.wait_for(right)

    def caret(self):
        """How many dots from the left end of the line it is."""
        rows = self.v.picture()[self.y - HEADER + 3:self.y - HEADER + 19]
        return next(i for i in range(WIDTH) if
                    all(row[self.x + 45 + i] == "#" for row in rows))

    def name(self, name):
        """The current cell: its name, and the frame around it."""
        def right():
            picture = self.v.picture()
            x, y, w, h = self.cell(name)
            return reads(picture, self.x, self.y - HEADER, 39, 22, name,
                         SMALL) and \
                all(picture[y + 12 + i][x:x + w - 1] == "#" * (w - 1) and
                    picture[y][x:x + w - 1] == "#" * (w - 1) and
                    all(row[x + w - 2 + i] == "#" for row in
                        picture[y:y + h]) for i in (0, 1))
        self.v.wait_for(right)

    def pointed(self, name, to, there=True):
        """There are dashes around these cells, or there are none."""
        x, y, _, _ = self.cell(name)
        right, bottom, w, h = self.cell(to)

        def is_there():
            picture = self.v.picture()
            edges = [picture[bottom + h - 2][x:right + w - 1],
                     "".join(row[right + w - 2] for row in
                             picture[y:bottom + h - 1])]
            return all("##" in edge and ".." in edge for edge in edges)
        self.v.wait_for(lambda: is_there() == there)

    def letter(self, column):
        """The middle of a column's letter, and its right border."""
        x, _, w, _ = self.cell(column + str(self.first[0] + 1))
        return (x + w // 2, self.y - 8), (x + w - 1, self.y - 8)


def new_sheet(v, title="New Sheet"):
    choose(v, "OctoOS", "Sheet")
    return Table(v, title)


def save_as(v, name):
    choose(v, "File", "Save As…")
    v.press("ctrl-a")
    type_text(v, name + "\n")
    v.settle()


def lines(data):
    """The lines of a .sheet with the contents of a cell."""
    return dict(line.split(": ", 1) for line in data.decode().split("\n")
                if ": " in line)


# ---- typing -----------------------------------------------------------------

def test_typing_a_table(image):
    """Numbers below each other and a sum, rows with Tab, and what is changed
    afterwards: all of it with the keys."""
    with VM(image, args=RTC) as v:
        start(v)
        t = new_sheet(v)
        t.name("A1")
        assert not see(v, "• New Sheet")
        v.press("x")
        v.settle()
        assert see(v, "• New Sheet")     # it would be lost
        v.press("esc")
        v.settle()
        assert not see(v, "• New Sheet")
        type_text(v, "Rent\nFood\n")
        t.name("A3")
        type_text(v, "Pow")
        t.line("Pow")                   # the same in both places
        t.shows(A1="Rent", A2="Food", A3="Pow")
        assert see(v, "• New Sheet")
        type_text(v, "er")
        v.press("right")                # takes it, and goes there
        t.name("B3")
        type_text(v, "64,9\n")
        v.press("up", "up", "up")
        t.name("B1")
        t.line("")
        # The arrows point at cells where a formula wants one.
        type_text(v, "850\n312.5\n")
        v.press("down")
        type_text(v, "=sum(")
        v.press("up")
        t.line("=sum(B3")
        v.press("shift-up", "shift-up")
        t.line("=sum(B1:B3")
        t.pointed("B1", "B3")
        v.press("ret")                  # the bracket closes itself
        t.shows(B1="850", B2="312.5", B3="64.9", B4="1227.4")
        t.name("B5")
        v.press("up")
        t.line("=SUM(B1:B3)")
        # Another number, and the sum is another one at once.
        v.press("up", "up")
        t.line("312.5")
        type_text(v, "300")
        v.press("up")
        t.name("B1")
        t.shows(B2="300", B4="1214.9")
        # Enter and two clicks change what is there, and Esc leaves it.
        v.press("ret", "backspace", "left", "1")
        t.line("815")
        v.press("esc")
        t.line("850")
        v.press("ret", "home", "delete", "9", "ret")
        t.shows(B1="950", B4="1314.9")
        t.click("A2", 2)
        type_text(v, " and drink\t")
        t.name("B2")
        v.press("left")
        t.line("Food and drink")
        # A row with Tab, and after Enter the next one begins below it.
        t.click("D1")
        type_text(v, "bc")
        v.press("home", "right")        # now the arrows stay in the line
        v.press("a")
        t.line("bac")
        v.press("esc")
        type_text(v, "x\ty\tz\n")
        t.name("D2")
        v.press("shift-tab")
        t.name("C2")
        t.shows(D1="x", E1="y", F1="z")
        v.press("ret", "ret")           # there is nothing to change
        t.name("C4")
        # What is typed needs the cells beside it, and then ends where the
        # caret is.
        t.click("E6")
        type_text(v, "More than there is room for, and this is its end")
        v.settle()
        assert len(SMALL.find(v.picture(), "its end")) == 2
        v.press("esc")
        # Nothing is left of what was selected.
        v.press("ctrl-home", "shift-right")
        t.shows(selected=True, B1="950")
        t.line("Rent")                  # one number is its own sum
        v.press("shift-down", "shift-down")
        t.line("Rent", "Sum 1314.9, average 438.3")
        for row, is_on in (3, True), (4, False):
            _, y, _, h = t.cell(f"A{row}")
            number = trim(line[t.x:t.x + SIDE - 2]
                          for line in v.picture()[y + 1:y + h - 1])
            assert number == (bold(str(row)) if is_on else
                              trim(SMALL.draw(str(row))))
        v.press("backspace")
        t.shows(A1="", B4="0", D1="x")
        t.shows(selected=True, A2="", A3="", B1="", B2="", B3="")
        v.press("ctrl-z")
        t.shows(A1="Rent", B4="1314.9")
        t.shows(selected=True, B1="950", A3="Power")
        # And not of this, either, though one of them is bold.
        t.click("E9")
        type_text(v, "x\ty\n")
        v.press("up", "delete", "right", "ctrl-b", "delete", "ctrl-end")
        t.name("F4")
        v.press("home")
        t.name("A4")
        v.press("end")
        t.name("B4")
        v.press("pgdn")
        t.first = 15, 0
        t.name("B19")
        v.press("ctrl-home")
        t.first = 0, 0
        t.name("A1")
        v.press("ctrl-s")
        assert asks_where(v, "Save this sheet in", "OctoOS")
        type_text(v, "costs\n")
        Table(v, "costs.sheet")
        check(v)
        assert v.disk_file("/costs.sheet") == \
            b"OctoOS sheet 1\nA1: Rent\nB1: 950\nD1: x\nE1: y\nF1: z\n" \
            b"A2: Food and drink\nB2: 300\nA3: Power\nB3: 64.9\n" \
            b"B4: =SUM(B1:B3)\nF9 bold:\n"


def test_what_is_typed(image):
    """Numbers, texts and formulas, and how they are written in the file."""
    typed = {
        "3,5": "3.5", "1,250": "1250", "1,250,000": "1250000", "-3.5": "-3.5",
        "1e3": "1000", "1,250e3": "1250", "12%": "12%", "0,250": "0.25",
        "1,2500": "1.25", "1,250.5": "1250.5", "1.250,5": "1250.5",
        "1,25,3": "1,25,3", "007": "007", "'12": "'12", "''x": "''x",
        "'=a": "'=a", "-": "-",
        "+5": "+5", "1/2": "1/2", "true": "TRUE", " 7 ": "7", "0.1": "0.1",
        "1234567890123456789": "1234567890123456789", "1e400": "1e400",
        "7%": "7%", "0.1%": "0.1%", "-7,7%": "-7.7%", "0.3%": "0.3%",
        "0.30000000000000004": "0.30000000000000004",
        "1.2345678901234567e-7": "1.2345678901234566e-7",
        # so that it is a number again, and not one of an account
        "1,234,567,890,123,456": "1234567890123456.0",
        "=b1": "=B1", "= 1 + 1": "=1+1", "=1,5*2": "=1.5*2",
        "=round(1,5;0)": "=ROUND(1.5;0)", "=sum(1,5)": "=SUM(1,5)",
        "=$a$1:b2": "=$A$1:B2", "=B9:A3": "=A3:B9", '="a""b"&1': '="a""b"&1',
        "=if(1>2,3": "=IF(1>2,3)", "=-2^2%": "=-2^2%", "=.5": "=0.5",
        "=pi()": "=PI()", "=#ref!+1": "=#REF!+1",
    }
    with VM(image, args=RTC) as v:
        start(v)
        t = new_sheet(v)
        for text in typed:
            type_text(v, text + "\n")
        save_as(v, "typed")
        check(v)
        found = lines(v.disk_file("/typed.sheet"))
    wrong = {text: found.get(f"A{i + 1}") for i, (text, want) in
             enumerate(typed.items()) if found.get(f"A{i + 1}") != want}
    assert not wrong and len(found) == len(typed), wrong


def test_what_is_wrong(image):
    """A formula with a mistake isn't taken. A dialog says what it is, and the
    caret shows where, also while the dialog is there."""
    wrong = {
        "=2+": (3, "Something is missing here."),
        "=2 3": (3, "Something such as + is missing"),
        "=sm(1)": (1, "There is no function sm."),
        "=ab*2": (1, "“ab” means nothing here."),
        "=(1))": (4, "There is no ( for this."),
        "=1;2": (2, "This can only stand between"),
        '="a': (1, "This text has no \" at its end."),
        "=mod(1)": (6, "MOD needs 2 values."),
        "=sum()": (5, "Something is missing here."),
        "=pi": (3, "pi needs a bracket."),
        "={1": (1, "This sign means nothing here."),
        "=1.2.3": (1, "This isn't a number."),
        "=a10000": (1, "“a10000” means nothing here."),
        "=" + "(" * 17 + "1": (17, "There are too many brackets in"),
    }
    with VM(image, args=RTC) as v:
        start(v)
        t = new_sheet(v)
        for text, (at, why) in wrong.items():
            type_text(v, text + "\n")
            says(v, why, key=None)
            assert t.caret() == len(SMALL.draw(text[:at])[0]), (text, t.caret())
            v.press("ret", "z")
            t.line(text[:at] + "z" + text[at:])
            v.press("esc")
            t.name("A1")
        check(v)


# ---- formulas ---------------------------------------------------------------

# In A to D: 10, 20, 30, and then texts, nothing, TRUE and mistakes.
DATA = ("A1: 10", "A2: 20", "A3: 30", "A4: text", "A6: TRUE", "A7: =1/0",
        "B1: 0.1", "B2: 0.2", "B3: 0.3", "B4: '5", "B5: -7", "C1: apple",
        "C2: Banana", "C3: ä", "D1: 25%")
# What they give as in the other spreadsheets, also where that is odd.
FORMULAS = {
    # which operator is first
    "1+2*3": "7", "(1+2)*3": "9", "-2^2": "4", "0-2^2": "-4", "2^3^2": "64",
    "2^-1": "0.5", "-2^-2": "0.25", "100*5%": "5", "-5%": "-0.05",
    "50%%": "0.005", "2*3%^1": "0.06", "1+1=2": "TRUE", "1=1=1": "FALSE",
    "2<3=TRUE": "TRUE", "1&2+3": "15", "1&2=12": "FALSE", '"1"&2="12"': "TRUE",
    "10/4*2": "5", "10-3-2": "5", "--3": "3", "-+-3": "3", "+A4": "text",
    # what a double can't say
    "B1+B2": "0.3", "B1+B2-B3": "0", "B1+B2=B3": "TRUE", "SUM(B1:B2,-B3)": "0",
    "1/3": "0.333333333333333", "3*(4/3-1)-1": "0", "ROUND(2.675;2)": "2.68",
    "ROUND(-2.5,0)": "-3", "ROUND(1234.5,-2)": "1200", "1e15+1-1e15": "1",
    "100000000000001-100000000000000": "1", "MOD(1,0.1)": "0",
    # empty cells, texts and TRUE
    "A5+1": "1", "A5": "0", 'A5=""': "TRUE", "A5=0": "TRUE", "A5=FALSE":
    "TRUE", "A5&A5": "", "A6+1": "2", "-A6": "-1", "A4+1": "#VALUE!",
    "B4+1": "6", "B4=5": "FALSE", 'B4="5"': "TRUE", "--B4": "5",
    'C1="APPLE"': "TRUE", "C1<C2": "TRUE", "C2<C3": "TRUE", "A1<C1": "TRUE",
    "C1<A6": "TRUE", '"a"&A1&A6&B1': "a10TRUE0.1", "1/3&C1":
    "0.333333333333apple", '"x"*2': "#VALUE!", '"12%"*100': "12",
    # functions
    "SUM(A1:A3)": "60", "SUM(A1:A6)": "60", "SUM(A4)": "0", "SUM(1,2;3)":
    "4.2", "SUM(A1,A2;3)": "33", "SUM(A6)": "0", "SUM(TRUE,2)": "3",
    'SUM("3",1)': "4", 'SUM("a")': "#VALUE!", "SUM(B4)": "0",
    "SUM(A1:B3,A1)": "70.6", "AVERAGE(A1:A6)": "20", "AVERAGE(A4:A5)":
    "#DIV/0!", "MIN(A1:B5)": "-7", "MAX(A1:B5)": "30", "MIN(A4:A5)": "0",
    "MAX(-3,-2)": "-2", "COUNT(A1:C7)": "7", 'COUNT(1,"2","x",A7)': "2",
    "PRODUCT(A1:A4)": "6000", "PRODUCT(A4)": "0", "PRODUCT(2,3%)": "0.06",
    "INT(-2.5)": "-3", "INT(2.9)": "2", "ABS(-3)": "3", "SQRT(16)": "4",
    "MOD(7,3)": "1", "MOD(-7,3)": "2", "MOD(7,-3)": "-2", "MOD(5.5,2)": "1.5",
    "PI()": "3.14159265358979", "EXP(0)": "1", "LN(EXP(2))": "2",
    "LOG10(1000)": "3", "SIN(0)": "0", "COS(0)": "1", "ROUND(TAN(1);6)":
    "1.557408", "IF(A1>5,\"yes\",\"no\")": "yes", "IF(A1>50,1)": "FALSE",
    "IF(A5,1,2)": "2", "IF(A1,A4,A7)": "text", "IF(0,A7,7)": "7",
    "AND(A1:A3,A6)": "TRUE", "AND(1,0)": "FALSE", "OR(A4:A5,0,1)": "TRUE",
    "AND(A4)": "#VALUE!", "NOT(A5)": "TRUE", "NOT(3)": "FALSE", "D1*4": "1",
    # mistakes
    "1/0": "#DIV/0!", "0/0": "#DIV/0!", "A7+1": "#DIV/0!", "SUM(A1:A7)":
    "#DIV/0!", "IF(A7,1,2)": "#DIV/0!", 'A7&"x"': "#DIV/0!", "A7=1":
    "#DIV/0!", "MOD(3,0)": "#DIV/0!", "0^-1": "#DIV/0!", "0^0": "#NUM!",
    "SQRT(-1)": "#NUM!", "(-8)^(1/3)": "#NUM!", "LN(0)": "#NUM!",
    "1e308*10": "#NUM!", "EXP(1000)": "#NUM!", "#REF!+1": "#REF!",
    "A4+#REF!": "#VALUE!", "#REF!+A4": "#REF!", "A1:A3+1": "#VALUE!",
    "A1:A3": "#VALUE!", "FOO(1,2)": "#NAME?", "rent*2": "#NAME?",
    "SUM(A1,FOO())": "#NAME?",
}


def test_formulas(image):
    """All of them in one file, and what they give in another one."""
    def setup(v):
        v.put("/all.sheet", "\n".join([
            "OctoOS sheet 1", *DATA, *[f"H{i + 1}: ={f}" for i, f in
                                       enumerate(FORMULAS)], ""]).encode())

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        click_icon(v, "all.sheet", 2)
        t = Table(v, "all.sheet")
        t.shows(A7="#DIV/0!", B4="5", D1="25%", A6="TRUE")
        # Numbers stand at the right, texts at the left, and others between.
        rows = v.picture()
        free = {}
        for name in "A3", "A4", "A6":
            x, y, w, _ = t.cell(name)
            black = [i for row in rows[y + 3:y + 10]
                     for i in range(w - 1) if row[x + i] == "#"]
            free[name] = min(black), w - 2 - max(black)
        assert free["A3"][1] == free["A4"][0] == 4, free
        assert abs(free["A6"][0] - free["A6"][1]) < 2, free
        save_as(v, "all.csv")
        says(v, "“all.csv” would lose its formulas", key=None)
        answer(v, "As .csv")
        Table(v, "all.csv")
        check(v)
        found = [line.split(",")[7] for line in
                 v.disk_file("/all.csv").decode().split("\n")[:-1]]
    wrong = {f: (got, want) for (f, want), got in
             zip(FORMULAS.items(), found, strict=True) if got != want}
    assert not wrong, wrong


def test_cells_that_need_each_other(image):
    """In which order they are there doesn't matter, and a circle is found, but
    only by those that need it. What is wrong is said in the line above."""
    def setup(v):
        v.put("/order.sheet", "\n".join([
            "OctoOS sheet 1", "A1: =A2+1", "A2: =A3+1", "A3: =A4+1", "A4: 1",
            "B1: =B2", "B2: =B3", "B3: =B1", "B4: =B3+1", "B5: =C5", "C5: 7",
            "C1: =C1", "C2: =SUM(C1:C3)", "C3: 5", "D1: =IF(TRUE,1,C1)",
            "D2: =A9/0", "D3: =D2*2", "D4: =A1&\"?\"+1", "D5: =FOO(1)",
            "D6: =LN(0)", "D7: =#REF!", ""]).encode())

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        click_icon(v, "order.sheet", 2)
        t = Table(v, "order.sheet")
        t.shows(A1="4", B1="#LOOP!", B2="#LOOP!", B4="#LOOP!", B5="7",
                C1="#LOOP!", C2="#LOOP!", D1="#LOOP!", D2="#DIV/0!",
                D3="#DIV/0!", D4="#VALUE!", D5="#NAME?", D6="#NUM!",
                D7="#REF!")
        for name, formula, why in (
                ("B2", "=B3", "Here a cell needs itself."),
                ("D2", "=A9/0", "This divides by 0."),
                ("D3", "=D2*2", "There is a mistake in D2."),
                ("D4", '=A1&"?"+1', "This needs a number."),
                ("D5", "=FOO(1)", "This has a name that nobody knows."),
                ("D6", "=LN(0)", "This has no result."),
                ("D7", "=#REF!", "A cell that this needs is gone.")):
            t.click(name)
            t.line(formula, why)
        # The circle is broken, and made again.
        t.click("B3")
        type_text(v, "3\n")
        t.shows(B1="3", B2="3", B3="3", B4="4")
        v.press("ctrl-z")
        t.shows(B1="#LOOP!", B4="#LOOP!")


# ---- the mouse --------------------------------------------------------------

def test_mouse(image):
    """Ranges, whole rows and columns, names of cells in a formula, and moving
    out of the window for more."""
    def setup(v):
        v.put("/n.csv", "".join(f"{i},{i * i % 101},x{i}\n"
                                for i in range(1, 61)).encode())

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        click_icon(v, "n.csv", 2)
        v.press("ctrl-home")
        # It is as wide as it has to be.
        wide = {i: 8 + 1 + len(SMALL.draw(s)[0]) for i, s in
                enumerate(("60", "100", "x60"))}
        wide[1] = max(8 + 1 + len(SMALL.draw(str(i * i % 101))[0])
                      for i in range(1, 61))
        t = Table(v, "n.csv", wide)
        t.shows(A1="1", A16="16", B5="25", C16="x16")
        t.drag("A2", "B4")
        t.name("A2")
        t.line("2", "Sum 38, average 6.3333333")
        t.shows(selected=True, B2="4", A3="3", B3="9", A4="4", B4="16")
        t.shows(A2="2", A1="1", C2="x2", A5="5")
        # With Shift it goes from the current cell to another place.
        v.key("shift", 1)
        t.click("A1")
        v.key("shift", 0)
        t.line("2", "Sum 3, average 1.5")
        # All of a column, of two rows, and of all that is there.
        v.click(*t.letter("A")[0])
        t.line("1", "Sum 1830, average 30.5")
        t.shows(selected=True, A2="2", A16="16")
        total = sum(i + i * i % 101 for i in range(1, 61))
        v.press("shift-right")
        t.line("1", f"Sum {total}, average {total / 120:.8g}")
        t.shows(selected=True, A2="2", B16=str(16 * 16 % 101))
        v.press("esc")                  # when it comes, Shift is up again
        y = t.at("A3")[1]
        v.drag(t.x + 10, y, t.x + 10, y + LINE)
        t.line("3", "Sum 32, average 8")
        t.shows(selected=True, B3="9", C3="x3", A4="4", C4="x4")
        v.click(t.x + 10, t.y - 8)
        v.move_to(*AWAY)
        t.name("A1")
        t.line("1", f"Sum {total}, average {total / 120:.8g}")

        # A formula gets the name of what is clicked, and another one instead.
        t.click("E2")
        type_text(v, "= ")
        t.click("A3")
        t.line("= A3")
        t.click("B3")
        t.line("= B3")
        type_text(v, "*2+sum(")
        t.drag("A4", "B5")
        t.line("= B3*2+sum(A4:B5")
        v.click(*t.letter("B")[0])
        t.line("= B3*2+sum(B1:B9999")
        type_text(v, ")")
        v.press("end")                  # Shift is up again
        # It wants no name now: so it is ready, and the other one selected.
        t.click("F4")
        t.name("F4")
        column = sum(i * i % 101 for i in range(1, 61))
        t.shows(E2=str(18 + column))
        # Nor in the middle of a text.
        type_text(v, '="b(')
        t.click("E3")
        says(v, "This text has no")
        t.line('="b(')
        v.press("esc")
        t.click("E2", 2)
        t.line("=B3*2+SUM(B1:B9999)")
        type_text(v, "+")
        v.click(t.x + 10, t.y - 8)      # everything has no name
        says(v, "Something is missing here.")
        t.line("=B3*2+SUM(B1:B9999)+")
        v.press("esc")
        t.name("E2")

        # Held below the window, the mouse brings more rows, and above it those
        # before.
        x, y = t.at("B2")
        v.move_to(x, y)
        v.button(1)
        v.move_to(x, t.y + HEIGHT + 8)
        v.wait_for(lambda: SMALL.find(v.picture(), "x30"))
        v.move_to(x, t.y - 20)
        t.shows(A1="1")
        v.move_to(x, t.y + HEIGHT + 8)
        v.wait_for(lambda: SMALL.find(v.picture(), "x50"))
        v.button(0)
        v.settle()
        rows = [n for n in range(10, 61) if SMALL.find(v.picture(), f"x{n}")]
        assert rows == list(range(rows[0], rows[0] + 16)), rows
        some = [i * i % 101 for i in range(2, rows[-1] + 1)]
        t.line("4", f"Sum {sum(some)}, average {sum(some) / len(some):.8g}")
        v.press("ctrl-home")
        t.name("A1")
        t.shows(A1="1", C16="x16")
        # The same at its sides.
        v.move_to(*t.at("B2"))
        v.button(1)
        v.move_to(t.x + WIDTH + 8, y)
        v.wait_for(lambda: not SMALL.find(v.picture(), "x16"))
        v.move_to(t.x + 10, y)
        t.shows(A1="1", C16="x16")
        v.button(0)


def test_scroll_bars(image):
    """The one below goes from column to column, and both show a little more
    than there is."""
    def setup(v):
        v.put("/w.sheet", ("OctoOS sheet 1\nB width 100\nC width 30\n" +
                           "".join(f"{chr(65 + i)}1: {i}\n"
                                   for i in range(12)) +
                           "A3: This text is longer than all others here, and "
                           "goes on over the next columns, up to this one\n"
                           ).encode())
        v.put("/end.sheet", b"OctoOS sheet 1\nIU width 50\nIV1: 5\n")

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        click_icon(v, "w.sheet", 2)
        wide = {1: 100, 2: 30}
        t = Table(v, "w.sheet", wide)
        below, right = t.y + HEIGHT + 8, t.x + WIDTH + 8

        def click(x, y):
            v.click(x, y)
            v.move_to(*AWAY)
            v.settle()

        def thumb():
            """Where the thumb begins, in the grey of the bar below."""
            row = v.picture()[t.y + HEIGHT + 3][t.x + 15:t.x + WIDTH - 15]
            return row.index("#" + "." * 15 + "#")

        t.shows(A1="0", B1="1", C1="2")
        start_at = thumb()
        for first in "B1", "C1", "D1":  # one column for each click
            click(t.x + WIDTH - 7, below)
            t.first = place_of(first)
            t.shows(**{first: str(t.first[1]), "E1": "4", "F1": "5"})
        assert thumb() > start_at
        picture = v.picture()           # where it began can't be seen
        assert SMALL.find(picture, "goes on over the next") and \
            not SMALL.find(picture, "than all others")
        click(t.x + 7, below)
        t.first = 0, 2
        t.shows(C1="2", D1="3")
        click(t.x + WIDTH - 30, below)  # a page
        t.first = 0, 7
        t.shows(H1="7", L1="11")
        click(t.x + 20, below)
        t.first = 0, 1
        t.shows(B1="1", C1="2")
        # The thumb to the end: there are some empty columns more.
        x = t.x + 15 + thumb() + 8
        v.drag(x, below, t.x + WIDTH, below)
        v.move_to(*AWAY)
        v.settle()
        last = next(c for c in "STUVWXYZ" if SMALL.find(
            [row[t.x + SIDE:t.x + WIDTH] + "." * 200 for row in v.picture()],
            c))
        assert not see(v, "AA", SMALL) and last
        v.drag(t.x + WIDTH - 24, below, t.x, below)
        # Down, where the rows end that there are.
        click(right, t.y + HEIGHT - 8)
        v.press("down")
        t.first = 1, 0
        t.name("A2")
        v.press("ctrl-end")
        t.first = 1, 6
        t.name("L3")
        # A key shows the cell where it goes.
        v.press(*["left"] * 5)
        t.name("G3")
        v.press("left")
        t.first = 1, 5
        t.name("F3")
        v.press("home")
        t.first = 1, 0
        t.name("A3")
        # The line has room for the sum beside a long text.
        v.press("shift-up", "shift-up", "shift-right")
        v.settle()
        sum_of = "Sum 1, average 0.5"
        wide = len(SMALL.draw(sum_of)[0]) + 9
        assert reads(v.picture(), t.x + WIDTH + BAR - 4 - wide,
                     t.y - HEADER + 3, wide, 16, sum_of, SMALL)
        v.press("ctrl-home")
        t.first = 0, 0
        v.settle()
        # Another size of the window, and its bars go along.
        v.drag(t.x + WIDTH + 8, below, t.x + WIDTH - 92, below - 47)
        v.move_to(*AWAY)
        v.settle()
        t.shows(A1="0", B1="1", C1="2", D1="3")
        numbers = [row[:t.x + SIDE - 1].ljust(512, ".") for row in
                   v.picture()]
        assert SMALL.find(numbers, "12") and not SMALL.find(numbers, "13")
        v.press("ctrl-w")
        v.settle()
        # At the very end, all of the last column can be seen.
        click_icon(v, "end.sheet", 2)
        v.press("ctrl-end")
        t = Table(v, "end.sheet", {254: 50}, first="IQ1")
        t.name("IV1")


# ---- looks and widths -------------------------------------------------------

def test_looks_and_widths(image):
    """How numbers look, bold, and what fits into a column."""
    def is_bold(t, name, number):
        x, y, w, h = t.cell(name)
        rows = [row[x + 1:x + w - 2] for row in
                t.v.picture()[y + 1:y + h - 2]]
        return trim(rows) == bold(number)

    def setup(v):
        v.put("/l.sheet", b"OctoOS sheet 1\nA1: 1234.567\nA2: 0.125\nA3: 2.5\n"
              b"A4: -0.001\nA5: 123456789\nA6: 1234567.891\nA7: 1e20\n"
              b"A8: 0.000012345\nA9: TRUE\nB1: 12.5%\nB2: =1/3\n"
              b"C1: A long text goes on\nC2: and ends here:\nD2: 1\n"
              b"C3: 1234567890123.6\nA12: 1\n")

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        click_icon(v, "l.sheet", 2)
        t = Table(v, "l.sheet")
        # A number gives up digits behind the point, but none in front of it.
        t.shows(A1="1234.567", A5="123456789", A6="1234567.891", A7="1e20",
                A8="1.2345e-5", B1="12.5%", B2="0.333333333", D2="1")
        picture = v.picture()
        x, y, _, _ = t.cell("C1")
        assert reads(picture, x + 1, y + 1, 2 * USUAL - 3, 11,
                     "A long text goes on", SMALL)
        x, y, _, _ = t.cell("C2")       # cut off at the next one
        assert SMALL.find(picture, "and ends her")
        assert not SMALL.find(picture, "ends here:")

        # The first column gets a look, also for what is typed there later.
        v.click(*t.letter("A")[0])
        use_cells(v, "1234.50")
        t.shows(selected=True, A2="0.13", A3="2.50", A4="0.00",
                A5="#" * 9, A6="1234567.89", A7="#" * 9, A8="0.00", A9="TRUE")
        t.shows(A1="1234.57", B1="12.5%")
        assert has_tick(v, "1234.50") and not has_tick(v, "As Typed")
        t.click("A10")
        type_text(v, "7\n")
        t.shows(A10="7.00")
        # And so does a row, which counts for more.
        v.click(t.x + 12, t.at("A11")[1])
        use_cells(v, "1234")
        t.click("A11")
        type_text(v, "2.4\n")
        t.shows(A11="2")
        t.click("A1")
        t.line("1234.567")              # all of it is still there
        use_cells(v, "1234")
        t.shows(A1="1235", A3="2.50")
        t.drag("A2", "A3")
        use_cells(v, "12%")
        t.shows(A2="13%")
        t.shows(selected=True, A3="250%")
        t.line("12.5%", "Sum 262.5%, average 131.25%")
        t.click("A3")
        type_text(v, "36\n")            # so many percent, as it looks
        v.press("up")
        t.line("36%")
        t.shows(A3="36%")
        v.press("ctrl-z")
        t.drag("A2", "A3")
        use_cells(v, "As Typed")
        t.shows(A2="0.125")
        # Bold, and with the same again not.
        t.click("A1")
        v.press("ctrl-b")
        v.settle()
        assert is_bold(t, "A1", "1235")
        t.click("A12")
        assert not is_bold(t, "A12", "1.00")
        t.click("A1")
        v.press("ctrl-b")
        t.shows(A1="1235")
        v.press("ctrl-b")

        # The width, by its line: with the mouse, and two clicks as it has to
        # be.
        x, y = t.letter("A")[1]
        v.drag(x, y, x + 40, y)
        v.move_to(*AWAY)
        t.widths = {0: USUAL + 40}
        t.shows(A5="123456789.00", B1="12.5%")
        v.press("ctrl-z")
        t.widths = {}
        t.shows(A5="#" * 9, B1="12.5%")
        t.name("A1")                    # still
        x, y = t.letter("C")[1]
        v.click(x, y, 2)
        v.move_to(*AWAY)
        t.widths = {2: len(SMALL.draw("A long text goes on")[0]) + 9}
        t.shows(C1="A long text goes on", C2="and ends here:", D2="1",
                C3="1234567890124")     # all that is before the point
        x, y = t.letter("B")[1]
        v.drag(x + 2, y, x - 60, y)     # from both sides, and not to nothing
        v.move_to(*AWAY)
        t.widths[1] = 16
        t.shows(B1="#", B2="#", C2="and ends here:")
        # All columns that are selected get the same one.
        v.drag(*t.letter("E")[0], *t.letter("F")[0])
        x, y = t.letter("E")[1]
        v.drag(x, y, x + 9, y)
        t.widths[4] = t.widths[5] = USUAL + 9
        t.click("E13")
        type_text(v, "last")            # which is saved with all the rest
        v.press("ctrl-s")
        v.settle()
        check(v)
        text = v.disk_file("/l.sheet").decode()
        assert text.startswith(
            "OctoOS sheet 1\nA 1234.50\nB width 16\n"
            f"C width {t.widths[2]}\nE width 73\nF width 73\n"
            "11 1234\nA1 1234 bold: 1234.567\n"), text
        assert "\nA2 plain: 0.125\nB2: " in text and \
            "\nA10: 7\n" in text and "\nE13: last\n" in text, text


MENU = ("Insert Rows", "Insert Columns", "Delete Rows", "Delete Columns", "",
        "Fill Down", "Fill Right", "", "Sort Upwards", "Sort Downwards", "",
        "As Typed", "1234", "1234.50", "12%", "Bold")


def use_cells(v, item, click=True):
    """Choose it in the menu Cells, or only see whether it has a tick."""
    v.settle()
    left = see(v, "Cells")[0] + 8       # of the names in the menu
    open_menu(v, "Cells")
    picture = v.picture()
    y = 21 + 16 * MENU.index(item)
    assert reads(picture, left - 1, y, 110, 15, item), item
    ticks = [at[1] for at in SYSTEM.find(picture, "✓") if y <= at[1] < y + 16]
    if click:
        v.click(left + 20, y + 8)
    else:
        v.press("esc")
    v.move_to(*AWAY)
    v.settle()
    return len(ticks) == 1


def has_tick(v, item):
    return use_cells(v, item, click=False)


# ---- rows and columns -------------------------------------------------------

def test_moving_cells(image):
    """New rows and columns, and some that go; filling; cut, copy and paste:
    formulas follow. All of it can be undone, and done again."""
    def setup(v):
        v.put("/m.sheet", b"OctoOS sheet 1\nA1: 1\nB1: =A1*2\nC1: =$A1+A$1\n"
              b"A2: 2\nA3: 3\nA4: =SUM(A1:A3)\nB4: =A4/$A$1\n")

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        click_icon(v, "m.sheet", 2)
        t = Table(v, "m.sheet")
        states = [dict(A4="6", B4="6", B1="2")]

        def now(**cells):
            t.shows(**cells)
            states.append(cells)

        def content(**cells):
            for name, text in cells.items():
                t.click(name)
                t.line(text)

        t.drag("B1", "B3")
        v.press("ctrl-d")
        v.settle()
        t.click("F1")
        now(B2="4", B3="6")
        content(B3="=A3*2")
        t.drag("C1", "C3")
        v.press("ctrl-d")
        v.settle()
        content(C3="=$A3+A$1")
        now(C2="3", C3="4")
        t.click("C4")                   # from the left, as it is only one
        v.press("ctrl-r")
        content(C4="=B4/$A$1")
        now(C4="6")
        t.drag("E2", "E3")
        use_cells(v, "Insert Rows")
        t.click("F1")
        now(A2="", A3="", A4="2", A6="6", C6="6", B5="6")
        content(A6="=SUM(A1:A5)", B6="=A6/$A$1")
        t.click("A2")
        type_text(v, "10\n")
        now(A6="16")
        v.click(*t.letter("A")[0])
        use_cells(v, "Insert Columns")
        t.click("F1")
        now(B1="1", C1="2", B6="16", D5="4")
        content(C6="=B6/$B$1")
        v.click(*t.letter("B")[0])
        use_cells(v, "Delete Columns")
        t.click("F1")
        now(B1="#REF!", C6="#REF!", A1="")
        t.click("B1")
        t.line("=#REF!*2", "A cell that this needs is gone.")
        t.click("F1")
        v.press("ctrl-z")
        v.settle()
        t.click("F1")
        t.shows(B1="1", C6="16")

        # A table for Notes, and back again as values.
        t.drag("B1", "C2")
        v.press("ctrl-c")
        choose(v, "OctoOS", "Notes")
        v.press("ctrl-v")
        v.settle()
        v.press("ctrl-a", "ctrl-c", "ctrl-w")
        answer(v, "Don't Save")
        t.click("B9")
        use_cells(v, "1234.50")         # and as numbers look there
        v.press("ctrl-v")
        t.click("F1")
        t.shows(B9="1.00", C9="2", B10="10", C10="")
        content(C9="2")
        # A copy inside keeps its formulas, and fills what is selected.
        t.click("C1")
        v.press("ctrl-c")
        t.drag("E1", "F2")
        v.press("ctrl-v")
        t.click("A12")
        t.shows(E1="4", F1="8", E2="0", F2="0")
        content(F2="=E2*2")
        # What is cut stays what it is, and those who need it follow.
        t.drag("B1", "B2")
        v.press("ctrl-x")
        t.click("A12")
        t.shows(B1="1", B2="10", C1="2", B6="16")
        t.click("B12")
        v.press("ctrl-v")
        t.click("A12")
        t.shows(B1="", B2="", B12="1", B13="10", C1="2", B6="5")
        content(C1="=B12*2", C6="=B6/$B$12")
        # Once more it is only a copy: nobody follows.
        t.click("D12")
        type_text(v, "=b1+b12\n")
        t.click("E12")
        v.press("ctrl-v")
        t.click("A12")
        t.shows(D12="1", E12="1", E13="10", C1="2")
        content(D12="=B1+B12", C1="=B12*2")
        # Delete empties, and nothing else.
        t.click("B12")
        v.press("delete")
        t.click("A12")
        t.shows(C1="0", C6="#DIV/0!")
        check_all = lines_now(v, t)
        for _ in range(20):
            v.press("ctrl-z")
        v.settle()
        t.click("F1")
        t.shows(**states[0])
        assert see(v, "• m.sheet")      # that isn't what was saved
        for _ in range(20):
            v.press("ctrl-y")
        v.settle()
        t.click("F1")
        t.shows(C1="0", C6="#DIV/0!", F1="0", C9="2")
        assert lines_now(v, t) == check_all
        check(v)


def test_cut(image):
    """What is cut stays there until it is pasted, with dashes around it. If
    anything else changes before, it was only copied."""
    def setup(v):
        v.put("/c.sheet", b"OctoOS sheet 1\nA1: 10\nC1: =A1\nE1: =SUM(A1:A3)\n"
              b"A2: 20\nC2: =SUM(A1:A9999)\nE2: =SUM(A2:A5000)\n"
              b"A3 1234.50: 30\n")

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        click_icon(v, "c.sheet", 2)
        t = Table(v, "c.sheet")
        t.drag("A1", "A3")
        v.press("ctrl-x")
        t.click("B1")
        t.pointed("A1", "A3")
        t.shows(A1="10", A3="30.00", C1="10", C2="60")
        assert not see(v, "• c.sheet")          # nothing has changed yet
        use_cells(v, "Insert Rows")
        t.click("F5")
        t.pointed("A1", "A3", False)
        t.pointed("A2", "A4", False)
        v.press("ctrl-v")
        t.click("F12")
        t.shows(A2="10", A4="30.00", C2="10", C3="60", E2="60", F5="10",
                F7="30.00")
        v.press("ctrl-z", "ctrl-z")
        t.name("B1")                            # where it was done

        # To a wrong place, back, and to the right one.
        t.drag("A1", "A3")
        v.press("ctrl-x")
        t.click("F5")
        v.press("ctrl-v")
        t.click("F12")
        t.shows(A1="", F5="10", F7="30.00", C1="10", C2="0", E1="60")
        v.press("ctrl-z")
        t.name("F5")
        t.click("F12")
        t.shows(A1="10", F5="", C1="10", C2="60", E1="60")
        t.click("B4")
        v.press("ctrl-v")
        t.click("C1")
        t.line("=B4")
        t.shows(A1="", B4="10", B6="30.00", E1="60")
        v.press("ctrl-z")

        # After Esc it was only copied, too.
        t.drag("A1", "A3")
        v.press("ctrl-x")
        t.click("F5")
        t.pointed("A1", "A3")
        v.press("esc")
        t.pointed("A1", "A3", False)
        v.press("ctrl-v")
        t.click("C1")
        t.line("=A1")
        t.shows(A1="10", F5="10", F7="30.00")
        v.press("ctrl-z")

        # All that uses a whole column follows it.
        v.click(*t.letter("A")[0])
        v.press("ctrl-x")
        t.click("D5")
        v.press("ctrl-v")
        t.click("C2")
        t.line("=SUM(D5:D9999)")
        v.press("ctrl-z")
        v.click(*t.letter("D")[0])
        v.press("ctrl-v")
        t.click("C2")
        t.line("=SUM(D1:D9999)")
        t.click("E2")
        t.line("=SUM(D2:D5000)")
        t.shows(A1="", D1="10", C1="10", C2="60", E1="60", E2="50")
        t.click("A3")                           # nothing is left of it
        type_text(v, "7\n")
        t.shows(A3="7")
        v.press("ctrl-z")

        # In another window it goes there, and leaves this one.
        t.drag("C1", "C2")
        v.press("ctrl-x")
        other = new_sheet(v)
        other.click("B2")
        v.press("ctrl-v")
        other.click("B3")
        other.line("=SUM(C1:C9999)")    # as if it was copied
        other.shows(B2="0", B3="0")
        v.press("ctrl-w")
        answer(v, "Don't Save")
        t.click("F12")
        t.shows(C1="", C2="", D1="10", E1="60")
        v.press("ctrl-z")
        t.click("F12")
        t.shows(C1="10", C2="60")

        # Somebody else has copied something.
        t.drag("C1", "C2")
        v.press("ctrl-x")
        choose(v, "OctoOS", "Notes")
        type_text(v, "word")
        v.press("ctrl-a", "ctrl-c", "ctrl-w")
        answer(v, "Don't Save")
        t.pointed("C1", "C2", False)
        t.click("F5")
        v.press("ctrl-v")
        t.click("F12")
        t.shows(F5="word", C1="10", C2="60")
        assert "isn't saved" in v.cmd("shutdown")       # this sheet
        check(v)


def test_how_much_can_be_undone(image):
    """Always the last step, however large it is, but not any number of such
    ones."""
    def setup(v):
        v.put("/n.csv", "".join(f"{i},{i}\n" for i in range(5, 10000)).encode())

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        click_icon(v, "n.csv", 2)
        wide = 8 + 1 + len(SMALL.draw("9999")[0])
        t = Table(v, "n.csv", {0: wide, 1: wide})
        for column in "A", "B":
            v.click(*t.letter(column)[0])
            v.press("ctrl-d")
            v.settle()
        t.click("F1")
        t.shows(A2="5", A16="5", B2="5", B16="5")
        for _ in range(3):
            v.press("ctrl-z")
        v.settle()
        t.click("F2")
        t.shows(A2="5", A16="5", B2="6", B16="20")
        for _ in range(3):
            v.press("ctrl-y")
        v.settle()
        t.click("F1")
        t.shows(A2="5", A16="5", B2="5", B16="5")


def lines_now(v, t):
    """What is in the sheet, by its file."""
    v.press("ctrl-s")
    v.settle()
    assert not see(v, "• m.sheet")
    return v.cmd("cat m.sheet")


# ---- sorting ----------------------------------------------------------------

LEAGUE = """Team,Played,Won,Points,Town
Otters,10,7,22,Ulm
Ravens,10,4,15,Bath
Foxes,9,7,22,Oslo
Herons,10,1,n/a,Riga
Badgers,10,6,20,Bonn
Newts,8,0,,Turin
Lynxes,10,-1,3.5,Lyon
"""


def test_sorting(image):
    """A table with a heading, a total below it, and only a part of it."""
    def setup(v):
        v.put("/league.csv", LEAGUE.encode())
        v.put("/r.sheet", b"OctoOS sheet 1\nA1: Bank\nB1: Rate\nA2: Axis\n"
              b"B2: 3%\nA3: Zeta\nB3: 1%\nA4: Beta\nB4: 2%\nA5 bold: Mean\n"
              b"B5 12%: =AVERAGE(B2:B4)\nA8: z\nA9: a\n")
        v.put("/t.sheet", b"OctoOS sheet 1\n6 bold\nA1: 3\nB1: c\nC1: =A1*10\n"
              b"A2: 1\nB2: a\nC2: =A2*10\nA3: 2\nB3: B\nC3: =A3*10+A$1\n"
              b"A4: 2\nB4: first\nC4: 0\nA6: 8\nA8: 9\nA9: 8\n"
              b"E1: 1\n")

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        click_icon(v, "league.csv", 2)
        v.press("ctrl-home", "right", "right", "right", "down")
        v.settle()

        def column(data, i):
            return [row.split(",")[i] for row in data.split("\n")[1:-1]]

        def order():
            """The teams as they are in the file now."""
            v.press("ctrl-s")
            v.settle()
            return column(v.cmd("cat league.csv"), 0)

        # Numbers before texts, empty ones last, and equal ones as they were.
        use_cells(v, "Sort Downwards")
        assert order() == ["Otters", "Foxes", "Badgers", "Ravens", "Lynxes",
                           "Herons", "Newts"]
        use_cells(v, "Sort Upwards")
        assert order() == ["Lynxes", "Ravens", "Badgers", "Otters", "Foxes",
                           "Herons", "Newts"]
        v.press("ctrl-home")
        use_cells(v, "Sort Upwards")
        assert order() == sorted(column(LEAGUE, 0))
        # Whole rows have moved.
        rows = set(v.cmd("cat league.csv").split("\n"))
        assert rows == set(LEAGUE.split("\n"))
        v.press("ctrl-z", "ctrl-z", "ctrl-z")
        assert order() == column(LEAGUE, 0)
        # A row without numbers is no heading if there are others above it.
        wide = {i: 9 + max(len(SMALL.draw(row.split(",")[i])[0] or "") for row
                           in LEAGUE.split("\n")[:-1]) for i in range(5)}
        Table(v, "league.csv", wide).drag("D5", "E8")
        use_cells(v, "Sort Upwards")
        order()
        assert column(v.cmd("cat league.csv"), 3) == \
            ["22", "15", "22", "3.5", "20", "n/a", ""]
        v.press("ctrl-z")
        assert order() == column(LEAGUE, 0)
        v.press("ctrl-w")
        v.settle()

        click_icon(v, "t.sheet", 2)
        t = Table(v, "t.sheet")
        t.click("A2")
        use_cells(v, "Sort Upwards")
        # Formulas move as if they were copied; the last row is another block.
        t.shows(A1="1", A2="2", B2="B", A3="2", B3="first", A4="3", B4="c",
                C1="10", C2="21", C3="0", C4="30", E4="1", E1="")
        t.click("C2")
        t.line("=A2*10+A$1")
        v.press("ctrl-z")
        t.click("E6")
        t.shows(A1="3", B1="c", C3="23", E1="1")
        # Only these cells.
        t.drag("B4", "A1")
        use_cells(v, "Sort Upwards")
        t.click("E6")
        t.shows(A1="1", B1="a", A2="2", B2="B", A3="3", B3="c", A4="2",
                B4="first", C1="10", C2="20", C3="31", C4="0", E1="1")
        # What is above the empty rows isn't touched, either.
        t.click("A9")
        use_cells(v, "Sort Upwards")
        t.click("E6")
        t.shows(A3="3", A4="2", A8="8", A9="9")
        # A last row in bold is a sum, which stays there.
        v.click(t.x + 12, t.at("A4")[1])
        v.press("ctrl-b")
        t.click("A1")
        use_cells(v, "Sort Downwards")
        t.click("E6")
        t.shows(A1="3", A2="2", A3="1", B3="a")
        v.press("ctrl-s", "ctrl-w")
        v.settle()

        # The wrong direction, back, and the other one: always by this column.
        click_icon(v, "r.sheet", 2)
        t = Table(v, "r.sheet")
        t.click("B3")
        use_cells(v, "Sort Upwards")
        t.shows(A1="Bank", A2="Zeta", A3="Beta", A4="Axis", B5="2%")
        v.press("ctrl-z")
        t.name("B3")
        t.shows(A1="Bank", A2="Axis", A3="Zeta", A4="Beta", B5="2%")
        use_cells(v, "Sort Downwards")
        t.shows(A1="Bank", A2="Axis", A3="Beta", A4="Zeta", B5="2%")
        # The heading stays there if it is selected with the rest, too.
        t.drag("A5", "A1")
        use_cells(v, "Sort Upwards")
        t.click("E6")
        t.shows(A1="Bank", A2="Axis", A3="Beta", A4="Zeta", B5="2%")
        t.drag("B1", "A5")
        use_cells(v, "Sort Downwards")
        t.click("A6")                   # the empty row below belongs to it
        t.shows(A1="Bank", A2="Axis", A3="Beta", A4="Zeta", B5="2%")
        use_cells(v, "Sort Downwards")
        t.shows(A1="Bank", A2="Zeta", A3="Beta", A4="Axis", B5="2%",
                B2="1%", A8="z", A9="a")
        assert "isn't saved" in v.cmd("shutdown")       # this sheet
        check(v)


# ---- files ------------------------------------------------------------------

def test_csv_files(image):
    """Each with its own separators, and it is written as it was. The new names
    come after all others, so that no icon is somewhere else soon after."""
    german = ("Name;Straße;PLZ;Betrag\r\n"
              "Müller;\"Am Bach; 3\";01069;1250,5\r\n"
              "\"Öz \"\"Ö\"\"\";;10115;-3\r\n").encode("cp1252")
    files = {
        "german.csv": (german, german.decode("cp1252").encode()),
        "excel.csv": (b"\xef\xbb\xbfa;1,5\r\nb;2,25\r\n",) * 2,
        "tabs.csv": (b"a\t1.5\tx,y\n\tb;c\t\" z\"\n",) * 2,
        "numbers.csv": (b'"1","1,250","x""y"\n2,TRUE,-\n',
                        b'1,1250,"x""y"\n2,TRUE,-\n'),
        "lines.csv": (b'a,"two\nlines",c\n\nd,,\n',
                      b"a,two lines,c\n,,\nd,,\n"),
        "one.csv": (b"only", b"only\n"),
        "formulas.csv": (b"2,=A1*3,=FOO(1),=x+,'5\n",
                         b"2,6,#NAME?,=x+,'5\n"),
    }

    def setup(v):
        v.mtools("mmd", "::/tables")
        for name, (data, _) in files.items():
            v.put("/tables/" + name, data)

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        click_icon(v, "tables", 2)
        for name in files:
            click_icon(v, name, 2)
            t = Table(v, name)
            if name == "german.csv":
                assert see(v, "1250.5", SMALL) and see(v, "01069", SMALL)
            if name == "formulas.csv":
                v.press("right")
                t.line("=A1*3")
                v.press("right", "right")
                t.line("'=x+")          # not one that can be understood
                v.press("right")
                t.line("''5")
                save_as(v, "lost.csv")
                says(v, "“lost.csv” would lose its", key="esc")
                v.press("esc")          # no other name, either
                v.settle()
                assert see(v, "formulas.csv") and not see(v, "Cancel")
                save_as(v, "lost.csv")
                v.press("ret")          # it offers a .sheet instead
                assert asks_where(v, "Save this sheet in", "tables")
                v.press("ret")
                Table(v, "lost.sheet")
                save_as(v, "z-" + name)
                answer(v, "As .csv")
            elif name == "lines.csv":
                save_as(v, "z-" + name)
                says(v, "“z-lines.csv” would lose the line ends", key=None)
                answer(v, "As .csv")
            else:
                save_as(v, "z-" + name)
            Table(v, "z-" + name)
            v.press("ctrl-w")
            v.settle()
        check(v)
        for name, (data, want) in files.items():
            assert v.disk_file("/tables/" + name) == data, name
            assert v.disk_file("/tables/z-" + name) == want, name
        assert v.disk_file("/tables/lost.csv") is None
        assert lines(v.disk_file("/tables/lost.sheet")) == {
            "A1": "2", "B1": "=A1*3", "C1": "=FOO(1)", "D1": "'=x+",
            "E1": "''5"}


def test_numbers_in_tables(image):
    """All digits of a number are written, its point is the same in all of a
    file, and what could be another number in another country stays as it is.
    What is opened again has the same cells."""
    cut_off = b"1;2,5\r\n" + b"1,5;b\r\n" * 700
    cut_off = b"x" * ((4096 - len("1;2,5\r\n") - 2) % 7) + cut_off
    assert cut_off[:4096].endswith(b"\n1,")     # as it is read
    files = {
        "a.csv": (b"7%,0.1%,14%,2.50,-7.7%,0.3%,8.1%\n0.30000000000000004,"
                  b"1.5e-07,1234567890123456.5,1234567890123456,,,\n",
                  b"7%,0.1%,14%,2.5,-7.7%,0.3%,8.1%\n0.30000000000000004,"
                  b"1.5e-7,1234567890123456.5,1234567890123456,,,\n"),
        "b.csv": ("Äpfel;24.12;3,50\r\nWein;1.10;1.250,00\r\n"
                  "Büro;2.5;1.250\r\n".encode("cp1252"),
                  "Äpfel;24.12;3,5\r\nWein;1.10;1250\r\n"
                  "Büro;2.5;1.250\r\n".encode()),
        "c.csv": (b"1.250;0,125\n-1.250.000;1,125\n",
                  b"1250;0,125\n-1250000;1,125\n"),
        "d.csv": (b"3,50\t1,250\t1.250\t24.12\n",
                  b"3,5\t1,25\t1.250\t24.12\n"),
        "e.csv": (b'"3,50","1,250",1.250\n"1,2",,\n',
                  b'"3,5","1,25",1.250\n"1,2",,\n'),
        "f.csv": (b'"1,2",3.50,"1,250"\n,0.5,\n',
                  b'"1,2",3.5,"1,250"\n,0.5,\n'),
        "g.csv": (b"2.5;1.125;1,250;1.125%\n1.125e20;;;\n",
                  b"2.5;1.1250;1,250;1.1250%\n1.125e20;;;\n"),
        "h.csv": (b'"Smith; John",5\n"Miller; Ann",7\n',) * 2,
        "i.csv": (b'"a;b"\n"c,d"\n',) * 2,
        "k.csv": (cut_off,) * 2,
        "m.csv": (b"1,125;\n2,5;\n", b'"1,1250"\n"2,5"\n'),
    }

    def setup(v):
        v.mtools("mmd", "::/tables")
        for name, (data, _) in files.items():
            v.put("/tables/" + name, data)

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        click_icon(v, "tables", 2)
        for name in files:
            click_icon(v, name, 2)
            Table(v, name)
            save_as(v, name)
            answer(v, "Replace")
            v.press("ctrl-w")
            v.settle()
        # What has been typed, and is opened again.
        t = new_sheet(v)
        type_text(v, "1,234,567,890,123,456\n7%\na;b\n=a1+0\n")
        save_as(v, "new.csv")
        answer(v, "As .csv")
        v.press("ctrl-w")
        v.wait_for(lambda: SMALL.find(v.picture(), "new.csv"))
        click_icon(v, "new.csv", 2)
        t = Table(v, "new.csv")
        t.line("1234567890123456.0")
        for text in "7%", "a;b", "1.23456789012346e15":
            v.press("down")
            t.line(text)
        check(v)
        for name, (_, want) in files.items():
            assert v.disk_file("/tables/" + name) == want, name
        assert v.disk_file("/tables/new.csv") == \
            b'1234567890123456.0\n7%\n"a;b"\n1.23456789012346e15\n'


def test_tables_in_basic(image):
    """The example of the guide: a program writes a table, and another one
    reads what Sheet has made of it."""
    example = (ROOT / "GUIDE.md").read_text().split(
        "can write tables for Sheet")[1].split("```")[1]

    def setup(v):
        v.put("/write.bas", example.strip().encode() + b"\n")
        v.put("/read.bas", b"""OPEN "prices.csv" FOR INPUT AS #1
WHILE NOT EOF(1): INPUT #1, a$, x: PRINT a$; "="; x: WEND: CLOSE #1
""")

    with VM(image, args=RTC, setup=setup) as v:
        assert v.cmd("basic write.bas") == ""
        open_disk(v)
        click_icon(v, "prices.csv", 2)
        t = Table(v, "prices.csv", {0: 8 + 1 + len(
            SMALL.draw("thing 10")[0]), 1: 8 + 1 + len(
                SMALL.draw("13.5")[0])})
        t.shows(A1="thing 1", B1="1.5", A10="thing 10", B10="15")
        t.click("B2")
        type_text(v, "=b1*10\n")
        v.press("ctrl-d")               # the same as above, as it is only one
        t.shows(B2="15", B3="150")
        v.press("ctrl-s")
        answer(v, "As .csv")
        said = v.cmd("basic read.bas").split("\n")
        assert said[1:3] == ["thing 2=15", "thing 3=150"], said
        check(v)


def test_files_from_elsewhere(image):
    """What can't be a sheet, or not all of one: the file stays as it is."""
    files = {
        "new.sheet": b"OctoOS sheet 2\nA1: 5\n",
        "none.sheet": b"hello\n",
        "zero.csv": b"a,b\0\n",
        "odd.sheet": b"OctoOS sheet 1\nA1: 5\nA0: 1\nB1 big: 2\nAAA1: 3\n"
                     b"what?\nB2: 7\nC3 bold\n",
        "long.csv": b"".join(b"%d\n" % i for i in range(1, 10051)),
        "wide.csv": b",".join(b"%d" % i for i in range(300)) + b"\n1,2\n",
        "deep.csv": b"=" + b"(" * 5000 + b",=" + b"-" * 900 + b"1,\"" +
                    b"x" * 9000,
    }

    def setup(v):
        v.mtools("mmd", "::/tables")
        for name, data in files.items():
            v.put("/tables/" + name, data)

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        click_icon(v, "tables", 2)
        for name, why in ("new.sheet", "was made with a"), \
                ("none.sheet", "isn't a sheet."), ("zero.csv", "isn't a sheet"):
            click_icon(v, name, 2)
            says(v, f"“{name}” {why}")
            assert see(v, "OctoOS")
        for name, why, keys, last in (
                ("odd.sheet", "has lines that make no", ["ctrl-end"], "7"),
                ("long.csv", "is too large for Sheet.", ["ctrl-end"], "9999"),
                ("wide.csv", "is too large for Sheet.", ["end"], "255"),
                ("deep.csv", "is too large for Sheet.", ["right"],
                 "'=" + "-" * 900 + "1")):
            click_icon(v, name, 2)
            says(v, f"“{name}” {why}")
            # It has no name, so that nobody saves it over the whole one.
            t = Table(v, "New Sheet")
            v.press(*keys)
            if name != "deep.csv":
                t.line(last)
            if name == "long.csv":      # nothing falls out at its end
                use_cells(v, "Insert Rows")
                says(v, "There is no room for more")
                v.press("shift-up", "ctrl-c", "down", "ctrl-v")
                says(v, "There is no room for this here.")
                t.line(last)
            v.press("ctrl-w")
            v.settle()
            assert not see(v, "New Sheet")
        check(v)
        for name, data in files.items():
            assert v.disk_file("/tables/" + name) == data


def test_the_budget(image):
    """The example shows all of a year, and a sheet that is read and written
    is the same file."""
    with VM(image, args=RTC) as v:
        open_disk(v)
        click_icon(v, "examples", 2)
        click_icon(v, "budget.sheet", 2)
        wide = {0: 60, **dict.fromkeys(range(1, 7), 54)}
        t = Table(v, "budget.sheet", wide)
        data = lines(BUDGET)
        total = sum(float(data[f"B{i}"]) - sum(float(data[f"{c}{i}"])
                                               for c in "CDEF")
                    for i in range(2, 14))
        t.shows(A2="January", A13="December", B2="2150.00", C16="36%",
                G2="831.10", A16="Share")
        t.click("G15")
        t.line("=SUM(G2:G13)")
        x, y, w, h = t.cell("G15")
        rows = [row[x + 1:x + w - 2] for row in v.picture()[y + 1:y + h - 2]]
        assert trim(rows) == bold(f"{total:.2f}")
        save_as(v, "/mine.sheet")
        Table(v, "mine.sheet")
        check(v)
        assert v.disk_file("/mine.sheet") == BUDGET


# ---- and everything else ----------------------------------------------------

def test_finding_and_closing(image):
    """Find looks at formulas and at results. What is still in the line counts
    when the window is closed."""
    def setup(v):
        v.put("/f.sheet", b"OctoOS sheet 1\nA1: Apple\nB1: 12\nC2: =B1*2\n"
              b"A4: a PEAR\nB20: 0.5\nC20 12%: =B20/2\n")

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        click_icon(v, "f.sheet", 2)
        t = Table(v, "f.sheet")

        def search(word, name):
            v.press("ctrl-f")
            type_text(v, word + "\n")
            t.name(name)

        search("pear", "A4")
        v.press("ctrl-k")
        says(v, "“pear” is only here.")
        search("b1*", "C2")
        t.first = 4, 0
        search("25%", "C20")            # as it is shown
        t.first = 0, 0
        search("12", "B1")
        v.press("ctrl-k")
        says(v, "“12” is only here.")
        v.press("ctrl-f")
        type_text(v, "nothing\n")
        says(v, "“nothing” isn't here.")
        t.name("B1")
        search("4", "C2")
        v.press("ctrl-k")
        says(v, "“4” is only here.")

        type_text(v, "=2*")
        v.press("ctrl-w")
        says(v, "Something is missing here.")
        t.line("=2*")                   # so it stays open
        type_text(v, "3")
        v.press("ctrl-w")
        says(v, "Save changes to “f.sheet”?", key="esc")
        t.shows(C2="6")
        v.press("ctrl-w", "ret")
        v.settle()
        assert not see(v, "f.sheet")
        # An empty one that has been tried out asks nothing.
        new_sheet(v)
        type_text(v, "1\n")
        v.press("up", "delete", "ctrl-w")
        v.settle()
        assert not see(v, "New Sheet") and not see(v, "Cancel")
        check(v)
        assert b"\nC2: =2*3\n" in v.disk_file("/f.sheet")


def middle(v, text, font=SYSTEM):
    """Of a text on a screen that may still change."""
    x, y = font.find(v.picture(), text)[0]
    return x + len(font.draw(text)[0]) // 2, y + 5


def test_a_sheet_that_takes_long(image):
    """Its formulas would need minutes. All the time it can be used, and what
    needs the results can be stopped."""
    row = ",".join(["A1:B9999"] * 20)

    def setup(v):
        v.put("/slow.sheet", ("OctoOS sheet 1\n" + "".join(
            f"A{i}: {i}\nB{i}: 1\nC{i}: =SUM({row})+{i}\n"
            for i in range(1, 10000))).encode())

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        v.click(*on_icon(v, "slow.sheet"), 2)
        v.move_to(*AWAY)
        v.wait_for(lambda: see(v, "slow.sheet"), 30)
        v.press("right", "down")

        def shown(text, font=SYSTEM):
            v.wait_for(lambda: font.find(v.picture(), text))

        shown("B2", SMALL)
        type_text(v, "77\n")
        shown("77", SMALL)
        shown("• slow.sheet")
        # Another window goes on as well.
        shown("Calculating", SMALL)     # what the cells show is older
        v.click(*OCTOPUS)
        shown("Calculator")
        v.press("esc", "ctrl-s")
        v.wait_for(lambda: not see(v, "• slow.sheet"), 30)
        v.click(middle(v, "File")[0], 4)
        shown("Save As…")
        v.click(*middle(v, "Save As…"))
        shown("Save this sheet in")
        v.press("ctrl-a")
        type_text(v, "slow.csv\n")
        shown("As .csv")
        v.click(*middle(v, "As .csv"))
        shown("Calculating")
        shown("Stop")
        v.press("esc")
        shown("Save this sheet in")
        v.press("esc")
        v.wait_for(lambda: not see(v, "Cancel"))
        # Nobody can sort by numbers that aren't there yet.
        v.click(middle(v, "Cells")[0], 4)
        shown("Sort Downwards")
        v.click(*middle(v, "Sort Downwards"))
        shown("Calculating")
        v.press("esc")
        v.wait_for(lambda: not see(v, "Calculating"))
        # Without the formulas it is ready at once.
        x, y = middle(v, "D", SMALL)
        v.click(x - USUAL, y)
        v.press("delete")
        v.settle(timeout=60)
        v.press("ctrl-home", *["right"] * 4)
        # This takes longer than one look at the keys, and is there then.
        type_text(v, "=sum(" + ",".join(["a1:b9999"] * 4) + ")\n")
        shown(str(4 * (sum(range(1, 10000)) + 9999 + 76)), SMALL)
        v.settle()
        assert "isn't saved" in v.cmd("shutdown")
        check(v)
        assert v.disk_file("/slow.csv") is None


def test_little_memory(image):
    """As much of a table as there is room for, and what doesn't fit changes
    nothing. All of the memory comes back."""
    rows = b"".join(b"%d,%d,abc%d,,%d,1.5,2.5,3.5,4.5\n" % (i, i * 7, i, -i)
                    for i in range(1, 9000))

    def setup(v):
        v.put("/many.csv", rows)
        v.put("/some.csv", rows[:20000])

    with VM(image, args=(*RTC, *LITTLE), setup=setup) as v:
        open_disk(v)
        for _ in range(2):
            click_icon(v, "many.csv", 2)
            v.settle(timeout=60)
            says(v, "“many.csv” is too large")
            t = Table(v, "New Sheet")
            v.press("ctrl-end")
            v.settle()
            assert SMALL.find(v.picture(), "4.5")
            v.press("ctrl-a", "ctrl-c")
            says(v, "There isn't enough memory for")
            v.press("ctrl-d")           # thousands of cells
            says(v, "There isn't enough memory for")
            v.press("ctrl-home")
            type_text(v, "x\n")
            v.press("down", "ctrl-z")
            t = Table(v, "New Sheet", {0: 30})
            t.click("A1")
            t.line("1")
            v.press("ctrl-w")
            v.settle()
            assert not see(v, "New Sheet")
        click_icon(v, "some.csv", 2)
        v.press("ctrl-a", "ctrl-c")
        v.settle()
        assert not see(v, "OK")
        check(v)
