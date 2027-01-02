"""Save as PDF: what windows of the desktop show, in files that are read here
by pdf.py, and compared with the screen dot for dot."""

import random
import re
import threading

from desktop import (AWAY, SMALL, SYSTEM, TERMINAL, answer, asks_where, choose,
                     drag, open_menu, place, see, start, type_text)
from octo import LITTLE, VM
from pdf import Pdf
from test_desktop import RTC
from test_fetch import page, web
from test_files import (bar, click as click_icon, hold_stop, let_go, open_disk,
                        press_esc, says as complains, slow, wait_for_work)
from test_make import ROOT
from test_notes import LINE, Note, is_changed, says, wrap
from test_paint import Paint, make_bmp
from test_sheet import SIDE, Table
from test_storage import check, fill
from test_web import BOLD, HEIGHT, HTML, OFFLINE, X, Y, comes, go, pages
from test_web_pictures import all_there, places

W, H = 480, 680                 # the room on a page, in dots
ROWS = H // LINE                # of a text
FOOT = 9                        # the row below the letters of a line


def save(v, what, name, folder="OctoOS", typed=None):
    """Save what the active window shows, with the name that it offers or with
    another one. What is in the file?"""
    v.press("ctrl-p")
    assert asks_where(v, f"Save this {what} as PDF in", folder)
    assert SYSTEM.find([row.translate({35: 46, 46: 35})
                        for row in v.picture()], name)
    if typed:
        type_text(v, typed)
    v.press("ret")
    v.settle(timeout=60)
    assert not see(v, "Save")
    return Pdf(v.disk_file("/" + (typed or name)))


def lines(area):
    """The rows of a text, by their numbers."""
    return {(y - FOOT) // LINE: text for y, text in
            zip(sorted({letter[1] for letter in area.letters}), area.text(),
                strict=True)}


def same(v, x, y, w, h, area, left=0, top=0):
    """Does the screen show this part of a page? The caret has to be gone."""
    want = area.rows(w, h, left, top)
    assert any("#" in row for row in want)
    v.wait_for(lambda: [row[x:x + w] for row in v.picture()[y:y + h]] == want)


def all_letters():
    """What is in the small font, or put together from it."""
    source = (ROOT / "user/desktop/text.c").read_text()
    composed = re.search(r"composed\[\] =\n(.*?);", source, re.S)[1]
    composed = "".join(re.findall(r'"(.*)"', composed)).split()
    return sorted({c for c in SMALL.by_name if c not in "ıȷ "} |
                  {c[0] for c in composed})


# ---- texts ------------------------------------------------------------------

def test_a_note(image):
    letters = all_letters()
    assert len(letters) > 250
    rows = ["".join(letters[i:i + 28]) for i in range(0, len(letters), 28)]
    rows += ["", "  (a\\b)) \xa0 ((c)", "Sunday\t113", "\tx\tyy\tz"]
    with VM(image, args=RTC, setup=lambda v: v.put(
            "/Letter.txt", "\n".join(rows).encode())) as v:
        open_disk(v)
        click_icon(v, "Letter.txt", 2)
        note = Note(v, "Letter.txt")
        open_menu(v, "File")
        assert place(v, "Save as PDF…")
        v.press("esc", "ctrl-end", "ret")
        type_text(v, "The end.")
        rows += ["The end."]
        pdf = save(v, "note", "Letter.pdf")
        assert pdf.title == "Letter" and len(pdf.pages) == 1
        area, number = pdf.draw(0)
        assert number is None and area.at == (57, 64, 1, H)

        # A tab is as many spaces as there is room for, or one if there is none:
        # behind this word is only one dot.
        rows[-3] = "Sunday 113"
        rows[-2] = 8 * " " + "x" + 6 * " " + "\tyy" + 5 * " " + "\tz"
        assert lines(area) == dict((i, row) for i, row in enumerate(rows)
                                   if row)
        same(v, note.left, note.top, 360, 18 * LINE, area)

        # It isn't saved by that, and has its name. What is selected is only
        # selected on the screen.
        assert is_changed(v) and place(v, "• Letter.txt")
        v.press("ctrl-a")
        pdf = save(v, "note", "Letter.pdf", typed="web/second.pdf")
        again, _ = pdf.draw(0)
        assert again.black == area.black
        assert is_changed(v)
        assert "isn't saved" in v.cmd("shutdown")
        check(v)


def test_what_the_font_has_not(image):
    """It is a box on paper, too, but who copies it gets what it was."""
    text = "日本 😀 x\x02 é ｅ́"

    def setup(v):
        v.put("/a.txt", text.encode() + b" \xFF.")
        v.put("/b.html", "<title>Sea 😀</title>日本 &#128512; 😀.".encode())

    with VM(image, args=OFFLINE, setup=setup) as v:
        open_disk(v)
        click_icon(v, "a.txt", 2)
        note = Note(v, "a.txt")
        area, _ = save(v, "note", "a.pdf").draw(0)
        assert area.text() == [text.replace("\x02", "\uFFFD") + " \uFFFD."]
        same(v, note.left, note.top, 360, LINE, area)

        choose(v, "OctoOS", "Web")
        go(v, "/b.html")
        pdf = save(v, "page", "Sea _.pdf")
        assert pdf.title == "Sea 😀"
        assert pdf.draw(0)[0].text() == ["日本 😀 😀."]


def test_a_long_text(image):
    random.seed(7)
    words = "the lights of a little harbour came up (one) by one".split()
    text = "\n".join(" ".join(random.choices(words, k=random.randrange(70)))
                     for _ in range(99)) + "\n" + "x" * 400 + "\n\nEnd\n"
    full = "".join(f"{i}\n" for i in range(ROWS))

    def setup(v):
        v.put("/long.txt", text.encode())
        v.put("/full.txt", full.encode())

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        click_icon(v, "long.txt", 2)
        Note(v, "long.txt")
        pdf = save(v, "note", "long.pdf")
        rows = wrap(text, W)[:-1]
        assert len(pdf.pages) == -(-len(rows) // ROWS) > 3
        for i in range(len(pdf.pages)):
            area, number = pdf.draw(i)
            here = rows[i * ROWS:i * ROWS + ROWS]
            assert {n: row.rstrip() for n, row in lines(area).items()
                    if row.strip()} == \
                {n: row.rstrip() for n, row in enumerate(here)
                 if row.strip()}
            assert number.text() == [str(i + 1)]
            want = {(x, LINE * n + y) for n, row in enumerate(here)
                    for y, dots in enumerate(SMALL.draw(row.rstrip()), 2)
                    for x, c in enumerate(dots) if c == "#"}
            assert area.black == want
            # The number is below the page and in the middle.
            left, bottom, _, high = number.at
            black = {x for x, _ in number.black}
            assert abs(2 * left + min(black) + max(black) + 1 - 595) <= 2
            assert 20 < bottom < bottom + high < 64 - 10

        # There is no empty page after one that is full.
        v.press("ctrl-w")
        click_icon(v, "full.txt", 2)
        Note(v, "full.txt")
        pdf = save(v, "note", "full.pdf")
        assert len(pdf.pages) == 1
        assert pdf.draw(0)[0].text() == [str(i) for i in range(ROWS)]


def test_a_program(image):
    rows = ["PRINT \"<\"; 1 + 2; \"░▒▓│┤╣║╗└┴┬├─┼█▄▌▐▀αßΓπΣ≡±≥≤\"",
            "    IF a = 2 THEN PRINT (a)", "'" + "1234567890" * 6]
    with VM(image, args=RTC, setup=lambda v: v.put(
            "/p.bas", ("\n".join(rows) + "\n\tEND").encode())) as v:
        open_disk(v)
        choose(v, "OctoOS", "BASIC")
        Note(v, "New Program")
        v.press("ctrl-p")               # there is nothing to be saved
        assert not says(v, "Cancel")
        v.press("ctrl-w")
        v.settle()
        click_icon(v, "p.bas", 2)
        note = Note(v, "p.bas")
        wide = "'" + "0123456789" * 7 + "012345678"
        v.press("ctrl-home")
        type_text(v, wide + "9\n")
        pdf = save(v, "program", "p.pdf")
        area, _ = pdf.draw(0)
        assert lines(area) == dict(enumerate(
            [wide, "9", *rows, "    END"]))
        same(v, note.left, note.top + 2 * LINE, 384, 4 * LINE, area,
             top=2 * LINE)
        assert area.rows(W, TERMINAL.rows, 0, 1) == TERMINAL.draw(wide)


def test_sheets(image):
    """Their cells are as in the window, and go on beside each other on another
    page if the paper is too narrow. No line goes through a long text."""
    heading = "All the ships in the harbour, by their names and their flags, " \
        "and when they have come"
    cells = {f"{c}{i}": f"{c} is {i}" for i in range(2, 51) for c in "ABC"}
    del cells["B3"]
    wide = "OctoOS sheet 1\nA width 150\nB width 150\nC width 200\n1 bold\n" + \
        f"A1: {heading}\n" + "".join(f"{k}: {s}\n" for k, s in cells.items())
    with VM(image, args=RTC,
            setup=lambda v: v.put("/wide.sheet", wide.encode())) as v:
        open_disk(v)
        choose(v, "OctoOS", "Sheet")
        Table(v, "New Sheet")
        v.press("ctrl-p")               # there is nothing to be saved
        assert not says(v, "Cancel")
        v.press("ctrl-w")
        v.settle()

        click_icon(v, "wide.sheet", 2)
        t = Table(v, "wide.sheet", {0: 150, 1: 150, 2: 200})
        t.click("A16")
        pdf = save(v, "sheet", "wide.pdf")
        assert pdf.title == "wide" and len(pdf.pages) == 4
        areas = [pdf.draw(i)[0] for i in range(4)]
        # Only where the page ends, there is a line.
        for area, width, left in (areas[0], 299, 0), (areas[2], 84, 300):
            same(v, t.x + SIDE + left, t.y, width, 14 * LINE, area, 1, 1)
        rows = ROWS * LINE
        for i, (columns, last) in enumerate((("AB", 48), ("AB", 50),
                                             ("C", 48), ("C", 50))):
            want = [" ".join(cells[name] for c in columns
                             if (name := f"{c}{row}") in cells)
                    for row in range(max(last - 47, 2) if last == 48 else 49,
                                     last + 1)]
            assert [s.replace("\t", " ") for s in
                    areas[i].text()][-len(want):] == want
            assert max(y for _, y in areas[i].black) <= rows
        v.press("ctrl-w")
        v.settle()

        click_icon(v, "examples", 2)
        click_icon(v, "budget.sheet", 2)
        t = Table(v, "budget.sheet", {0: 60, **dict.fromkeys(range(1, 7), 54)})
        t.click("A16")
        pdf = save(v, "sheet", "budget.pdf", "examples", "/budget.pdf")
        assert len(pdf.pages) == 1
        same(v, t.x + SIDE, t.y, 384, 14 * LINE, pdf.draw(0)[0], 1, 1)
        check(v)


# ---- pictures ---------------------------------------------------------------

def test_pictures(image):
    """Dots without any order, lines and areas, in a picture that fits on the
    paper and a larger one: each dot has to be there."""
    random.seed(3)
    noise = {(x, y) for x in range(300) for y in range(200)
             if random.random() < x / 300}
    lines_ = {(x, y) for x in range(401) for y in range(900)
              if y % 50 == 0 or x % 70 == 0 or x == 400 or 100 < y < 140}

    def setup(v):
        for name, w, h, dots in (("a.bmp", 300, 200, noise),
                                 ("b.bmp", 401, 900, lines_)):
            v.put("/" + name, make_bmp(
                w, h, 1, lambda x, y, dots=dots: (x, y) in dots,
                (0xFFFFFF, 0)))

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        click_icon(v, "a.bmp", 2)
        paint = Paint(v, "a.bmp")
        v.press("ctrl-a")               # the dashes aren't on paper
        pdf = save(v, "picture", "a.pdf")
        assert len(pdf.pages) == 1 and pdf.title == "a"
        area, number = pdf.draw(0)
        left = (W - 300) // 2
        assert number is None and area.at == (57, 64, 1, H)
        assert area.black == {(x + left, y) for x, y in noise}
        # It isn't packed, as that would make it longer.
        assert 7500 < len(pdf.data) < 9000
        v.press("esc", "ctrl-w")

        # The new file moves the next one on, but not at once.
        v.wait_for(lambda: see(v, "a.pdf", SMALL))
        click_icon(v, "b.bmp", 2)
        paint = Paint(v, "b.bmp")
        paint.draw((1, 1), (3, 3))
        pdf = save(v, "picture", "b.pdf")
        area, _ = pdf.draw(0)
        left = (W - 401) // 2
        want = {(x + left, y) for x, y in lines_}
        assert area.black >= want and 0 < len(area.black - want) < 400
        # It is as high as the paper, and in the middle.
        x, y, scale, high = area.at
        assert high == 900 and abs(scale - H / 900) < 1e-5
        assert abs(x + W * scale / 2 - 57 - W / 2) < 1e-2
        assert abs(y - 64) < 1e-2
        assert len(pdf.data) < 40000
        assert place(v, "• b.bmp")


# ---- pages ------------------------------------------------------------------

STYLES = """<title>Boats: new/old? 5 €</title><h1>Two boats</h1>
<p>A <b>bold</b> word, <a href=x.html>gypy</a> and
<a href="http://h.test/(b)?c=d&amp;e=é\\#f">a link that is so long that it goes
on in the next line of the page</a>, H<sub>2</sub>O and 10<sup>6</sup>,
<code>x = 1</code>, <s>not</s>.
<table><tr><th>Boat<th>Length<tr><td>Anna<td>7.5 m<tr><td>Ćma<td>12 m</table>
<hr><ul><li>one<li>two</ul><form action=x><p><input value="mmmmmmmmmmmmmmmmm">
<input placeholder="What for?"> <input type=checkbox checked> Oars
<input type=radio checked> Sail <input type=radio> Steam
<p><select><option>May<option selected>June</select> <button>Order</button>
<select disabled><option>Never</select></form>"""


def test_a_page(image):
    with VM(image, args=OFFLINE, setup=pages({"a.html": STYLES})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, "/web/a.html")
        # What is grey is so on all of the screen and on all of the paper. Here
        # both are the same.
        drag(v, 120, 40, 125, 40)
        left = X + 5
        v.press("ctrl-a")               # that isn't to be seen on paper
        pdf = save(v, "page", "Boats_ new_old_ 5 €.pdf", folder="web",
                   typed="/a.pdf")
        assert pdf.title == "Boats: new/old? 5 €" and len(pdf.pages) == 1
        area, number = pdf.draw(0)
        x, bottom, scale, high = area.at
        assert number is None and abs(scale - W / 406) < 1e-5
        assert abs(x - 57) < .01 and abs(bottom + high * scale - 744) < .01

        # The page begins 8 dots below the edge of the window, and 2 below that
        # of the paper.
        v.click(left + 300, Y + 100)
        v.move_to(*AWAY)
        v.settle()
        picture = v.picture()
        screen = {(i, j - 6) for i in range(406) for j in range(HEIGHT)
                  if picture[Y + j][left + i] == "#"}
        assert area.black == screen and len(screen) > 2000
        # The arrow of the grey list is four dashed lines, and not a crowd of
        # single dots.
        assert pdf.data.count(b" d ") == 4

        text = area.text()
        assert text[0] == "Two boats"
        for want in ("A bold word, gypy and a link that is", "Boat\tLength",
                     "Anna\t7.5 m", "Ćma\t12 m", "•\tone", "What\tfor?", "June",
                     "Order", "Never"):
            assert any(want in line for line in text), (want, text)
        rows = [row + "." * 32 for row in area.rows(W, 342)]
        assert BOLD.find(rows, "bold")
        # The letter that the edge of the field cuts through is only dots.
        field = next(line for line in text if "Oars" in line).split("\t")[0]
        assert set(field) == {"m"} and len(field) < 17, field
        x, y = SMALL.find(rows, field)[0]
        x += len(SMALL.draw(field)[0]) + 1
        assert any("#" in row for row in area.rows(5, 5, x, y + 2))

        # One link, in two lines. That to the disk would lead nowhere.
        links = pdf.links(0, area)
        assert [link[0] for link in links] == \
            ["http://h.test/(b)?c=d&e=%C3%A9\\#f"] * 2, links
        for _, x, y, w, h in links:
            assert h == 13 and 9 <= x < x + w <= 400
            assert any("#" in row for row in area.rows(w, h, x, y))
        assert links[1][2] == links[0][2] + 13

        # What is being typed is there, and somebody can go on with it.
        v.press("tab")
        type_text(v, "Ada")
        pdf = save(v, "page", "Boats_ new_old_ 5 €.pdf", folder="web",
                   typed="/b.pdf")
        assert any(line.startswith("Ada\t") for line in pdf.draw(0)[0].text())
        type_text(v, "x")
        v.settle()
        assert see(v, "Adax", SMALL)
        check(v)


def drawing(w, h, seed):
    """Every row has black dots, and it isn't like any other picture."""
    rng = random.Random(seed)
    dots = {(x, y) for y in range(h) for x in rng.sample(range(w), w // 3)}
    return dots, make_bmp(w, h, 1, lambda x, y: (x, y) in dots, (0xFFFFFF, 0))


def test_the_pages_of_a_page(image):
    """They end between two lines, and in a picture only if it is higher than
    all of a page."""
    small, tall = drawing(120, 300, 1), drawing(90, 1000, 2)
    source = "<title>Exercise</title>" + "".join(
        f"<p>Line {i} of<br>many gyp<sup>{i}</sup>" for i in range(14)) + \
        "<p><img src=small.bmp><p>Between.<p><img src=tall.bmp><p>The end."
    with VM(image, args=OFFLINE, setup=pages({
            "long.html": source, "small.bmp": small[1],
            "tall.bmp": tall[1], "dot.bmp": drawing(1, 1, 3)[1],
            "none.html": "<title>None</title><img src=dot.bmp>"})) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        go(v, "/web/long.html")
        # The pictures are far below the window, and nobody has seen them.
        pdf = save(v, "page", "Exercise.pdf", folder="web", typed="/long.pdf")
        assert pdf.title == "Exercise"
        areas = [pdf.draw(i) for i in range(len(pdf.pages))]
        assert [number.text() for _, number in areas] == \
            [[str(i + 1)] for i in range(len(areas))]
        text = [line for area, _ in areas for line in area.text()
                if len(line) > 2]
        assert text == [line for i in range(14) for line in
                        (f"Line {i} of", "many gyp")] + \
            ["Between.", "The end."]

        # The first picture goes to the second page, and the other one from the
        # third on as far as it needs.
        high = H * 406 // W
        assert all(area.at[3] == high for area, _ in areas)
        first, second, *others = [area for area, _ in areas]
        assert max(y for _, y in first.black) < high - 60
        assert {(x, y) for x, y in second.black if y < 302} == \
            {(x + 10, y + 2) for x, y in small[0]}
        assert second.text() == ["Between."]
        assert len(others) == 2
        part = high - 4
        for i, area in enumerate(others):
            rows = range(i * part, min(i * part + part, 1000))
            # Nothing of it is there twice, and only the text is below it.
            assert {(x, y) for x, y in area.black
                    if i == 0 or y < 2 + len(rows)} == \
                {(x + 10, y - rows[0] + 2) for x, y in tall[0] if y in rows}
        assert others[1].text() == ["The end."]

        # A narrow window: its lines are in the middle, a quarter larger.
        drag(v, X + 406 + 7, Y + HEIGHT - 7, X + 250 + 7, Y + HEIGHT - 7)
        pdf = save(v, "page", "Exercise.pdf", folder="web", typed="/narrow.pdf")
        area, _ = pdf.draw(0)
        assert abs(area.at[2] - 1.25) < 1e-5 and area.at[3] == H * 4 // 5
        assert min(x for x, _, _, _ in area.letters) == (384 - 250) // 2 + 10

        # A picture that isn't shown, as it only makes some room, and nothing
        # else: that is an empty page, and not a file without any.
        go(v, "/web/none.html")
        pdf = save(v, "page", "None.pdf", folder="web", typed="/none.pdf")
        assert len(pdf.pages) == 1 and not pdf.draw(0)[0].black


def test_pictures_come_first(image):
    """Those that nobody has looked at are asked for when the page is saved,
    also while another page is coming, and one can stop waiting for them."""
    dots, picture = drawing(50, 40, 3)
    gate, asked = threading.Event(), threading.Event()

    def late(request):
        asked.set()
        gate.wait(60)
        request.wfile.write(page(picture, "Content-Type: image/bmp"))

    def never(request):
        gate.wait(100)

    source = "<title>Sea</title><p>Top." + "<p>more" * 42 + \
        "<p><a href=next>x</a><img src=sea.bmp><p><img src=no.bmp alt=Nothing>"
    with web(image, {"/": page(source.encode(), HTML), "/sea.bmp": late,
                     "/next": never}, RTC) as v:
        start(v)
        choose(v, "OctoOS", "Web")
        comes(v, "Start")
        go(v, v.url[7:] + "/")
        comes(v, "Sea")
        assert not asked.is_set()
        v.press("ctrl-p")
        assert asks_where(v, "Save this page as PDF in", "OctoOS")
        v.press("ret")
        wait_for_work(v, "Loading the rest of this page first")
        assert asked.is_set()
        press_esc(v)
        v.settle()
        assert not see(v, "Sea.pdf") and "Sea.pdf" not in v.cmd("ls")

        # The next page doesn't come, and keeps nobody from this one.
        go(v, v.url[7:] + "/next")
        asked.clear()
        v.press("ctrl-p", "ret")
        wait_for_work(v, "Loading the rest of this page first")
        gate.set()
        v.wait_for(lambda: not see(v, "Stop"), 60)
        v.settle(timeout=60)
        pdf = Pdf(v.disk_file("/Sea.pdf"))
        area, _ = pdf.draw(len(pdf.pages) - 1)
        assert area.text()[-1] == "Nothing"
        x, y = next((x, y) for x, y, _, c in area.letters if c == "x")
        x, y = x + 6 + 4, y - 40
        assert {(i, j) for i, j in area.black if x <= i < x + 50 and
                y <= j < y + 40} == {(x + i, y + j) for i, j in dots}


def test_more_pictures_than_memory(image):
    """If they can't all be there at once, they are asked for once more when it
    is the turn of their sheet. The window can have them again, too."""
    some = []
    for seed in range(3):
        rng = random.Random(seed)
        dots = {(x, y) for y in range(270) for x in rng.sample(range(380), 3)}
        some.append((dots, make_bmp(380, 270, 1, lambda x, y, dots=dots:
                                    (x, y) in dots, (0xFFFFFF, 0))))
    count = 110
    source = "<title>Album</title>" + "".join(
        f"<p><img src={i}.bmp alt=No>" for i in range(count))
    site = {"/": page(source.encode(), HTML), **{
        f"/{i}.bmp": page(some[i % 3][1], "Content-Type: image/bmp")
        for i in range(count)}}
    files = []
    for memory in (), LITTLE:
        with web(image, site, [*RTC, *memory]) as v:
            start(v)
            choose(v, "OctoOS", "Web")
            comes(v, "Start")
            go(v, v.url[7:] + "/")
            comes(v, "Album")
            files.append(save(v, "page", "Album.pdf"))
            assert (len(v.asked) > count + 1) == (memory == LITTLE)
            v.press("end")
            all_there(v)
            last = ["".join(".#"[(x, y) in some[(count - 1) % 3][0]]
                            for x in range(380)) for y in range(200, 270)]
            assert places(v, last) and not see(v, "No", SMALL)
            check(v)
    pdf, with_little = files
    assert with_little.data == pdf.data and len(pdf.pages) == count // 2
    for i in range(count // 2):
        area, _ = pdf.draw(i)
        assert not area.letters
        one, two = some[2 * i % 3][0], some[(2 * i + 1) % 3][0]
        first = {(x + 10, y + 2) for x, y in one}
        rest = area.black - first
        top = min(y for _, y in rest)   # each row has some dots
        assert area.black >= first and top >= 272
        assert rest == {(x + 10, y + top) for x, y in two}


# ---- the file ---------------------------------------------------------------

def test_the_name(image):
    """It is asked for as by Save As, but always ends in .pdf."""
    def setup(v):
        v.put("/a.txt", b"first")
        v.put("/a.pdf", b"old")
        v.put("/scan", b"%PDF-1.7\n\x01")

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        click_icon(v, "a.txt", 2)
        Note(v, "a.txt")
        for name, text in (("no/a", "There is no folder “no”."),
                           ("bin", None), ("a*", "A name can't contain"),
                           ("a.txt", None)):
            v.press("ctrl-p")
            v.settle()
            type_text(v, name)
            v.press("ret")
            if text:
                assert says(v, text)
                v.press("ret", "esc")
        v.settle()
        assert not see(v, "Save")
        # bin.pdf is no folder, and the text wasn't replaced.
        assert Pdf(v.disk_file("/bin.pdf")).title == "a"
        assert Pdf(v.disk_file("/a.txt.pdf")).title == "a"
        assert v.cmd("cat a.txt") == "first"

        v.press("ctrl-p", "ret")
        assert says(v, "There is a file “a.pdf” already. Replace")
        v.press("ret")                  # not that; but the question is there
        assert says(v, "Save this note as PDF")
        assert v.cmd("cat a.pdf") == "old"
        v.press("ret")
        answer(v, "Replace")
        v.settle()
        assert Pdf(v.disk_file("/a.pdf")).draw(0)[0].text() == ["first"]

        # OctoOS knows what it is, and that it can't show it.
        v.press("ctrl-w")
        for name in "scan", "a.pdf":
            v.settle()
            click_icon(v, name)
            v.press("ctrl-i")
            assert says(v, "Kind: PDF")
            v.press("esc")
        v.press("ctrl-o")
        assert says(v, "“a.pdf” can't be shown.")
        assert says(v, "OctoOS can make PDF files for other")
        v.press("ret")
        check(v)


def test_no_room_for_it(image):
    """No half of a file stays, and not less than there was."""
    def setup(v):
        v.put("/a.txt", b"some words\n" * 9000)
        v.put("/a.pdf", b"old")
        fill(v, 40_000)

    with VM(image, args=RTC, setup=setup) as v:
        open_disk(v)
        click_icon(v, "a.txt", 2)
        Note(v, "a.txt")
        v.press("ctrl-p", "ret")
        answer(v, "Replace")
        complains(v, "“a.pdf” couldn't be saved.",
                  "The disk is full, or something is wrong")
        v.press("esc")
        assert v.cmd("cat a.pdf") == "old"
        check(v)


def test_no_memory_for_it(image):
    """Nothing bad happens, and there is enough when something is closed."""
    with VM(image, args=[*RTC, *LITTLE]) as v:
        start(v)
        choose(v, "OctoOS", "Paint")
        v.press("ctrl-p")
        assert says(v, "Save this picture as PDF")
        v.press("esc")
        for _ in range(100):
            v.press("ctrl-n")
            if says(v, "There isn't enough memory for another"):
                break
        v.press("ret", "ctrl-p")
        v.settle()
        type_text(v, "a\n")
        complains(v, "“a.pdf” couldn't be saved.",
                  "There isn't enough memory for it.")
        v.press("esc")
        assert "a.pdf" not in v.cmd("ls")
        for _ in range(3):
            v.press("ctrl-w")
        v.settle()
        v.press("ctrl-p")
        v.settle()
        type_text(v, "a\n")
        v.settle()
        pdf = Pdf(v.disk_file("/a.pdf"))
        # It has no name yet, and "New Note" would be none.
        assert not pdf.draw(0)[0].black and pdf.title == "a"
        check(v)


def test_stopping_it(image):
    with VM(image, args=RTC, setup=lambda v: v.put(
            "/a.txt", b"some words that go on\n" * 47000)) as v:
        open_disk(v)
        click_icon(v, "a.txt", 2)
        Note(v, "a.txt")
        slow(v, 300)
        v.press("ctrl-p", "ret")
        wait_for_work(v, "Saving “a.pdf”", 20)
        hold_stop(v)
        assert 20 <= bar(v, "Saving “a.pdf”") < 200
        let_go(v, stop=True)
        slow(v, 0)
        v.settle(timeout=60)
        assert not see(v, "Stop") and "a.pdf" not in v.cmd("ls")
        pdf = save(v, "note", "a.pdf")
        assert len(pdf.pages) == -(-47000 // ROWS)
        assert pdf.draw(len(pdf.pages) - 1)[0].text() == \
            ["some words that go on"] * (47000 % ROWS)
        check(v)
