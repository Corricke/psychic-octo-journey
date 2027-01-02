"""Sheet: cells, formulas and their files, with mouse and keys on the real
screen."""

import random
import re

from desktop import (AWAY, SMALL, SYSTEM, answer, choose, inverted, place,
                     reads, see, start, type_text)
from octo import LITTLE, VM
from test_desktop import RTC
from test_files import click as click_icon, find as find_name, open_disk, says
from test_make import ROOT
from test_storage import check, fill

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
        self.first = place_of(first)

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

    def letter(self, column):
        """The middle of a column's letter, and its right border."""
        x, _, w, _ = self.cell(column + str(self.first[0] + 1))
        return (x + w // 2, self.y - 8), (x + w - 1, self.y - 8)


def new_sheet(v, title="Untitled"):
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
        assert not see(v, "• Untitled")
        type_text(v, "Rent\nFood\n")
        t.name("A3")
        type_text(v, "Pow")
        t.line("Pow")                   # the same in both places
        t.shows(A1="Rent", A2="Food", A3="Pow")
        assert see(v, "• Untitled")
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
        type_text(v, "x\ty\tz\n")
        t.name("D2")
        v.press("shift-tab")
        t.name("C2")
        t.shows(D1="x", E1="y", F1="z")
        # Nothing is left of what was selected.
        v.press("ctrl-home", "shift-down", "shift-down", "shift-right")
        t.line("Rent", "Sum 1314.9, average 438.3")
        v.press("backspace")
        t.shows(A1="", B4="0", D1="x")
        t.shows(selected=True, A2="", A3="", B1="", B2="", B3="")
        v.press("ctrl-z")
        t.shows(A1="Rent", B4="1314.9")
        t.shows(selected=True, B1="950", A3="Power")
        v.press("ctrl-end")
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
        says(v, "Save this sheet in “OctoOS” as:", key=None)
        type_text(v, "costs\n")
        Table(v, "costs.sheet")
        check(v)
        assert v.disk_file("/costs.sheet") == \
            b"OctoOS sheet 1\nA1: Rent\nB1: 950\nD1: x\nE1: y\nF1: z\n" \
            b"A2: Food and drink\nB2: 300\nA3: Power\nB3: 64.9\n" \
            b"B4: =SUM(B1:B3)\n"


def test_what_is_typed(image):
    """Numbers, texts and formulas, and how they are written in the file."""
    typed = {
        "3,5": "3.5", "1,250": "1250", "1,250,000": "1250000", "-3.5": "-3.5",
        "1e3": "1000", "12%": "12%", "0,250": "0.25", "1,2500": "1.25",
        "1,250.5": "1250.5", "1.250,5": "1250.5", "1,25,3": "1,25,3",
        "007": "007", "'12": "'12", "''x": "''x", "'=a": "'=a", "-": "-",
        "+5": "+5", "1/2": "1/2", "true": "TRUE", " 7 ": "7", "0.1": "0.1",
        "1234567890123456": "1234567890123456", "1e400": "1e400",
        "=b1": "=B1", "= 1 + 1": "=1+1", "=1,5*2": "=1.5*2",
        "=round(1,5;0)": "=ROUND(1.5;0)", "=sum(1,5)": "=SUM(1,5)",
        "=$a$1:b2": "=$A$1:B2", "=B9:A3": "=A3:B9", '="a""b"&1': '="a""b"&1',
        "=if(1>2,3": "=IF(1>2,3)", "=-2^2%": "=-2^2%", "=.5": "=0.5",
        "=pi()": "=PI()", "=#ref!+1": "=#REF!+1",
    }
    wrong = {
        "=2+": (3, "Something is missing here."),
        "=2 3": (3, "is missing here, such"),
        "=summ(a1)": (1, "There is no function SUMM."),
        "=rent*2": (1, "“RENT” means nothing here."),
        "=(1))": (4, "There is no ( for this."),
        "=1;2": (2, "This can only stand between"),
        '="abc': (1, "This text has no \" at its end."),
        "=round(1)": (8, "ROUND needs 2 values."),
        "=sum()": (5, "Something is missing here."),
        "=pi": (3, "PI needs a bracket."),
        "=1{2}": (2, "is missing here, such"),
        "={1": (1, "This sign means nothing here."),
        "=1.2.3": (1, "This isn't a number."),
        "=a10000": (1, "“A10000” means nothing here."),
        "=" + "(" * 17 + "1": (17, "There are too many brackets in"),
    }
    with VM(image, args=RTC) as v:
        start(v)
        t = new_sheet(v)
        for text in typed:
            type_text(v, text + "\n")
        v.press("ctrl-home", "right", "right")
        for text, (at, why) in wrong.items():
            type_text(v, text + "\n")
            says(v, why, key=None)
            v.press("ret", "z")         # the caret is there
            t.line(text[:at] + "z" + text[at:])
            v.press("esc")
            t.name("C1")
        save_as(v, "typed")
        check(v)
        found = lines(v.disk_file("/typed.sheet"))
        assert found == {f"A{i + 1}": want
                         for i, want in enumerate(typed.values())}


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
        y = t.at("A3")[1]
        v.drag(t.x + 10, y, t.x + 10, y + LINE)
        t.line("3", "Sum 32, average 8")
        t.shows(selected=True, B3="9", C3="x3", A4="4", C4="x4")
        v.click(t.x + 10, t.y - 8)
        v.move_to(*AWAY)
        t.name("A1")
        total = sum(i + i * i % 101 for i in range(1, 61))
        t.line("1", f"Sum {total}, average {total / 120:.8g}")

        # A formula gets the name of what is clicked, and another one instead.
        t.click("E2")
        type_text(v, "=")
        t.click("A3")
        t.line("=A3")
        t.click("B3")
        t.line("=B3")
        type_text(v, "*2+sum(")
        t.drag("A4", "B5")
        t.line("=B3*2+sum(A4:B5")
        v.click(*t.letter("B")[0])
        t.line("=B3*2+sum(B1:B9999")
        type_text(v, ")")
        v.settle(4)                     # Shift is up again
        # It wants no name now: so it is ready, and the other one selected.
        t.click("F4")
        t.name("F4")
        column = sum(i * i % 101 for i in range(1, 61))
        t.shows(E2=str(18 + column))
        t.click("E2", 2)
        t.line("=B3*2+SUM(B1:B9999)")
        v.press("esc")

        # Held below the window, the mouse brings more rows; and there it is
        # again after the way back.
        x, y = t.at("B2")
        v.move_to(x, y)
        v.button(1)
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


def test_scroll_bars(image):
    """The one below goes from column to column, and both show a little more
    than there is."""
    def setup(v):
        v.put("/w.sheet", ("OctoOS sheet 1\nB width 100\nC width 30\n" +
                           "".join(f"{chr(65 + i)}1: {i}\n"
                                   for i in range(12))).encode())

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
        t.first = 0, 6
        t.name("L1")
        # A key shows the cell where it goes.
        v.press(*["left"] * 5)
        t.name("G1")
        v.press("left")
        t.first = 0, 5
        t.name("F1")
        v.press("home")
        t.first = 0, 0
        t.name("A1")
        # Another size of the window, and its bars go along.
        v.drag(t.x + WIDTH + 8, below, t.x + WIDTH - 92, below - 47)
        v.move_to(*AWAY)
        v.settle()
        t.shows(A1="0", B1="1", C1="2", D1="3")
        numbers = [row[:t.x + SIDE - 1].ljust(512, ".") for row in
                   v.picture()]
        assert SMALL.find(numbers, "12") and not SMALL.find(numbers, "13")
