"""Help, the guide and the other pages that come with OctoOS: what they say,
where they lead, and the first start of a new disk."""

import os
import re
import shutil
import subprocess
import sys
import tempfile
import zlib
from html.parser import HTMLParser
from pathlib import Path

from desktop import (AWAY, SMALL, SYSTEM, choose, open_menu, see, start,
                     type_text)
from octo import FAT_OFFSET, LITTLE, PROMPT, ROOT, UTF8, VM, the_users_disk
from test_files import says
from test_pdf import save
from test_program import Program, ended, is_front
from test_storage import fill
from test_usb import XHCI
from test_web import BACK, HEADING, LINK, OFFLINE, comes, has_address, press

REPOSITORY = "https://github.com/Corricke/psychic-octo-journey"


def on_disk(image, path):
    """A file of an image, or b"" for a folder, or None if there is nothing."""
    where = f"{image}@@{FAT_OFFSET}", "::" + path
    for command in "mtype", "mdir":
        r = subprocess.run([command, "-i", *where], capture_output=True,
                           env=UTF8)
        if r.returncode == 0:
            return r.stdout if command == "mtype" else b""


class Page(HTMLParser):
    """What is in a page: its words, links and names of places. It has to be
    correct: what is opened is closed, unless HTML does that by itself."""
    ALONE = {"meta", "br", "hr", "img", "!doctype"}
    ENDS_BY_ITSELF = {"p", "li", "tr", "td", "th", "dt", "dd"}
    BLOCKS = ENDS_BY_ITSELF | {"title", "h1", "h2", "h3", "h4", "ul", "ol",
                               "dl", "table", "pre", "html", "head", "body"}
    KNOWN = ALONE | BLOCKS | {"a", "b", "code"}

    def __init__(self, text):
        super().__init__()
        self.text, self.links, self.places, self.open = "", [], [], []
        self.headings, self.programs = [], []
        self.feed(text)
        self.close()
        while self.open and self.open[-1] in self.ENDS_BY_ITSELF:
            self.open.pop()
        assert not self.open, self.open
        self.words = self.text.split()

    def handle_starttag(self, tag, attrs):
        assert tag in self.KNOWN, tag
        attrs = dict(attrs)
        self.text += " " * (tag in self.BLOCKS)
        if "id" in attrs:
            self.places.append(attrs["id"])
        if tag == "a":
            self.links.append(attrs["href"])
        if re.fullmatch(r"h\d", tag):
            self.headings.append((int(tag[1]), attrs.get("id")))
        if tag == "pre":
            self.programs.append("")
        if tag not in self.ALONE:
            self.open.append(tag)

    def handle_endtag(self, tag):
        self.text += " " * (tag in self.BLOCKS)
        while tag != self.open[-1]:
            assert self.open.pop() in self.ENDS_BY_ITSELF, (tag, self.getpos())
        self.open.pop()

    def handle_data(self, data):
        # HTML has nothing between a list and its items.
        assert not data.strip() or not self.open or \
            self.open[-1] not in {"ul", "ol", "dl", "table", "tr"}, data
        self.text += data
        if "pre" in self.open:
            self.programs[-1] += data


def make_page(text, command=("awk",), locale="C"):
    return subprocess.run(
        [*command, "-f", ROOT / "guide.awk"], input=text.encode(),
        stdout=subprocess.PIPE, check=True,
        env={**os.environ, "LC_ALL": locale}).stdout


# What guide.awk knows, in one text.
SAMPLE = r"""# A & B

One *slanted* and **bold
word**, `a < b`, `` ` ``, 2 * 3 * 4 in
1984. Then, \*, Ctrl-\\ and "[x]".
See [the `file`](README.md#a), [a page](web/page.html), [x](https://x.test/?a&b)
or [1984. One](#one). Yes!

![A (small) picture, which
isn't there](pictures/a.png)

## One

- a point that
  goes on
- [another](#two):

  ```sh
  cd a
    ls -l  # **no**
  ```

  And more.
  - deeper
1. first
2. second
Lazy.

Out of it.

## Two
| key | |
|---|---|
| `a \| b` | or \| |
|  | nothing |

| | |
|---|---|
| `PRINT a; b$, c; d, e; f, g; h` | long |
| x | y |

| | | |
|---|---|---|
| `PRINT a; b$, c; d, e; f, g; h` | 2 | 3 |

## One

```
# <no> heading
```
"""
PAGE = """<!DOCTYPE html>
<meta charset="utf-8">
<title>A &amp; B</title>
<h1 id="a--b">A &amp; B</h1>
<p>One <b>slanted</b> and <b>bold word</b>, <code>a &lt; b</code>, \
<code>`</code>, 2 * 3 * 4 in 1984. Then, *, Ctrl-\\ and "[x]". See \
<a href="{0}/blob/main/README.md#a">the <code>file</code></a>, \
<a href="page.html">a page</a>, \
<a href="https://x.test/?a&amp;b">x</a> or <a href="#one">1984. One</a>. Yes!
<h2 id="one">One</h2>
<ul>
<li>a point that goes on
<li><a href="#two">another</a>:
<pre>cd a
  ls -l  # **no**
</pre>
<p>And more.
<ul>
<li>deeper
</ul>
</ul>
<ol>
<li>first
<li>second Lazy.
</ol>
<p>Out of it.
<h2 id="two">Two</h2>
<table>
<tr><th>key<th>
<tr><td><code>a | b</code><td>or |
<tr><td><td>nothing
</table>
<dl>
<dt><code>PRINT a; b$, c; d, e; f, g; h</code><dd>long
<dt>x<dd>y
</dl>
<table>
<tr><td><code>PRINT a; b$, c; d, e; f, g; h</code><td>2<td>3
</table>
<h2 id="one-1">One</h2>
<pre># &lt;no&gt; heading
</pre>
"""


def test_the_script_for_the_guide(image):
    """It does the same with each awk that is here, in any language."""
    awks = [[name] for name in ("awk", "gawk", "mawk", "original-awk", "bwk")
            if shutil.which(name)]
    if shutil.which("busybox"):
        awks.append(["busybox", "awk"])
    want = PAGE.replace("{0}", REPOSITORY).encode()
    guide = (ROOT / "GUIDE.md").read_text(encoding="utf-8")
    for awk in awks:
        got = make_page(SAMPLE, awk)
        assert got == want, got.decode()
        assert make_page(SAMPLE.replace("\n", "\r\n"), awk) == want
        for locale in "C.UTF-8", "tr_TR.UTF-8", "de_DE.ISO-8859-1":
            assert make_page(SAMPLE, awk, locale) == want
            assert make_page(guide, awk, locale) == make_page(guide)
    Page(want.decode())


def name_on_github(heading, seen):
    """What its link has behind the #."""
    name = re.sub(r"[^\w -]", "", re.sub(r"\]\([^)]*\)", "", heading).lower())
    name = name.replace(" ", "-")
    seen.append(name)
    n = seen.count(name) - 1
    return f"{name}-{n}" if n else name


def words_of(text):
    """Those of a text in Markdown, its links and its headings. It is another
    way to them than that of guide.awk: marks are taken out, and that's it."""
    kept, seen = [], []

    def keep(s):
        kept.append(s)
        return f"\ue000{len(kept) - 1}\ue001"

    lines, in_program, in_list, before = [], False, False, ""
    for line in text.splitlines():
        if line.strip().startswith("```"):
            in_program = not in_program
        elif in_program:
            lines.append(keep(line))
        elif not re.fullmatch(r"[| :-]+", line) or not line.strip(" |"):
            # In a table, this isn't the end of a cell, even in a program.
            if line.lstrip().startswith("|"):
                line = re.sub(r"\\\||\|", lambda m: "|" if m[0] == r"\|"
                              else " \ue002 ", line)
            # A number at the beginning of a line can also belong to the text.
            item = re.match(r" *(-|\d+\.) ", line)
            if item and (in_list or not before or item[1] in ("-", "1.")):
                line, in_list = line[item.end():], True
            elif not before and not line.startswith(" "):
                in_list = False
            lines.append(line)
            before = line
    text = "\n".join(lines)
    text = re.sub(r"(`+)(.+?)\1(?!`)", lambda m: keep(
        m[2].strip() if "`" in m[2] else m[2]), text, flags=re.S)
    text = re.sub(r"\\([^\w\s])", lambda m: keep(m[1]), text)
    headings = [(len(marks), re.sub("\ue000(\\d+)\ue001",
                                    lambda m: kept[int(m[1])], title))
                for marks, title in re.findall(r"(?m)^(#+) (.*)$", text)]
    headings = [(depth, name_on_github(title, seen))
                for depth, title in headings]
    text = re.sub(r"!\[[^\]]*\]\([^)]*\)", "", text)       # pictures
    links = re.findall(r"\]\(([^)]*)\)", text)
    text = re.sub(r"(?m)^#+ ", "", text)
    text = re.sub(r"\[([^\]]*)\]\([^)]*\)", r"\1", text)
    text = re.sub(r"\*\*|\*(?! )|(?<! )\*|\ue002", "", text)
    text = re.sub("\ue000(\\d+)\ue001", lambda m: kept[int(m[1])], text)
    return text.split(), links, headings


def test_the_guide_has_one_text(image):
    """The page on the disk says the same as GUIDE.md, in the same places."""
    text = (ROOT / "GUIDE.md").read_text(encoding="utf-8")
    html = on_disk(image, "/web/guide.html")
    assert html == make_page(text) == on_disk(ROOT / "os.img",
                                              "/web/guide.html")
    page = Page(html.decode())
    words, links, headings = words_of(text)
    title = text.partition("\n")[0][2:].split()
    got = page.words[len(title):]           # the title is there once more
    i = next((i for i, (a, b) in enumerate(zip(got, words)) if a != b),
             min(len(got), len(words)))
    assert got == words, (got[i - 3:i + 3], words[i - 3:i + 3])
    assert page.headings == headings
    assert page.links == [
        link if re.match(r"#|[a-z]+:", link) else
        "../" + link if link.startswith("examples/") else
        link[4:] if link.startswith("web/") else
        f"{REPOSITORY}/blob/main/{link}" for link in links]
    assert not on_disk(image, "/README.md")


def test_where_links_lead(image):
    """Those in the pages of OctoOS: to what is there."""
    image = ROOT / "os.img"
    names = ["guide.html", *(p.name for p in (ROOT / "web").iterdir())]
    pages = {"/web/" + name: Page(on_disk(image, "/web/" + name).decode())
             for name in names}
    for path, page in pages.items():
        for link in page.links:
            if link.startswith(REPOSITORY + "/blob/main/"):
                file = link.removeprefix(REPOSITORY + "/blob/main/")
                assert (ROOT / file.partition("#")[0]).is_file(), link
                continue
            if re.match("https?://", link):
                continue
            to, _, name = link.partition("#")
            to = os.path.normpath(os.path.join("/web", to)) if to else path
            if name:
                assert name in pages[to].places, (path, link)
            else:
                assert on_disk(image, to) is not None, (path, link)
    # From the first page one gets to all the others.
    assert {"help.html", "guide.html", "page.html"} <= \
        set(pages["/web/start.html"].links)
    assert "guide.html" in pages["/web/help.html"].links


def dots(png):
    """Of a picture that tests/pictures.py has written."""
    return png.read_bytes()[:33], \
        zlib.decompress(png.read_bytes()[41:-16])


def test_the_pictures(image):
    """They are those of today's OctoOS: all but the game, which takes long."""
    ours = list((ROOT / "pictures").iterdir())
    assert sum(path.stat().st_size for path in ours) < 100_000
    names = "desktop", "paint", "sheet", "web"
    with tempfile.TemporaryDirectory(prefix="octo-") as d:
        subprocess.run([sys.executable, ROOT / "tests/pictures.py",
                        ROOT / "os.img", d, *names], check=True,
                       stdout=subprocess.DEVNULL)
        for name in names:
            assert dots(Path(d, name + ".png")) == \
                dots(ROOT / f"pictures/{name}.png"), \
                f"{name}.png is old: type 'make pictures'"


def choose_help(v):
    """A window can have the same name."""
    open_menu(v, "OctoOS")
    x, y = min(SYSTEM.find(v.picture(), "Help"))
    v.click(x + 5, y + 5)
    v.move_to(*AWAY)
    v.settle()


def follow_down(v, link):
    """A link further down, which can be there more than once."""
    v.press("home")
    v.settle()
    while not (found := LINK.find(v.picture(), link)):
        v.press("pgdn")
        v.settle()
    v.click(found[0][0] + 5, found[0][1] + 5)
    v.move_to(*AWAY)
    v.settle()


def test_help(image):
    def without_it(v):
        v.mtools("mdel", "::/web/help.html")

    with VM(image, args=OFFLINE) as v:
        # This disk isn't one that starts for the first time.
        start(v)
        assert not see(v, "Help")
        choose_help(v)
        assert see(v, "Help") and has_address(v, "/web/help.html")
        assert see(v, "First steps", HEADING)
        # It is there only once, and comes to the front.
        choose(v, "OctoOS", "Notes")
        choose_help(v)
        assert is_front(v, "Help")
        v.press("ctrl-w")
        v.settle()
        assert is_front(v, "New Note") and not see(v, "Help")
        choose_help(v)
        # The guide and the folder with the examples aren't far.
        follow_down(v, "The guide")
        assert see(v, "The OctoOS guide")
        press(v, BACK)
        follow_down(v, "all that BASIC knows")
        assert has_address(v, "/web/guide.html#basic")
        press(v, BACK)
        follow_down(v, "examples")
        assert is_front(v, "examples")

    with VM(image, args=OFFLINE, setup=without_it) as v:
        start(v)
        choose_help(v)
        says(v, "There is no help any more:",
             "“/web/help.html” isn't on the disk.")
        assert not see(v, "Help")


def begins(v):
    """A disk that starts with the windows by itself: wait until they are
    there, and the welcome is gone."""
    def is_there():
        return not v.is_text() and see(v, "System") and \
            not see(v, "Welcome to OctoOS.")
    v.wait_for(is_there, 60)
    v.settle()


def test_the_first_start(image):
    """A new disk shows the windows and Help, once. Whoever does what is written
    there sees what it says."""
    with VM(image, args=OFFLINE, setup=the_users_disk) as v:
        assert v.disk_file("/settings") == b"windows yes\nhelp yes\n"
        begins(v)
        comes(v, "Help")
        # Nothing that one needs is below it.
        for name in "OctoOS", "Trash":
            assert see(v, name, SMALL), name
        # And nothing has to be closed or answered before one can begin.
        choose(v, "OctoOS", "BASIC")
        program, = Page((ROOT / "web/help.html").read_text()).programs
        type_text(v, program.strip())
        choose(v, "File", "Run")
        ended(v, "New Program")
        dots = Program(v, "New Program").dots()
        assert sum(row.count("#") for row in dots) > 5000
        assert v.cmd("cat /settings") == "windows yes\n"

        # That was the only time, also if nobody has closed it.
        v.send("shutdown\r")
        v.expect("type 'shutdown' once more")
        v.expect(PROMPT)
        v.poweroff()
        v.start()
        begins(v)
        assert not see(v, "Help")
        v.poweroff()
        assert v.fsck()[0], v.fsck()[1]


def test_the_first_start_with_little_memory(image):
    with VM(image, args=(*OFFLINE, *LITTLE), setup=the_users_disk) as v:
        begins(v)
        comes(v, "Help")
        follow_down(v, "The guide")
        comes(v, "The OctoOS guide")
        # All of it can be read there, searched and put on paper.
        last = [line for line in (ROOT / "GUIDE.md").read_text().split("\n")
                if line.startswith("## ")][-1][3:]
        v.press("ctrl-f")
        v.settle()
        type_text(v, last.split("'")[-1] + "\n")
        v.settle(timeout=60)
        assert not see(v, "isn't here")
        pdf = save(v, "page", "The OctoOS guide.pdf", folder="web",
                   typed="/guide.pdf")
        text = "\n".join(line for i in range(len(pdf.pages))
                         for line in pdf.draw(i)[0].text())
        assert text.startswith("The OctoOS guide") and last in text
        choose(v, "OctoOS", "Notes")
        comes(v, "New Note")


def test_a_first_start_that_cannot_be_remembered(image):
    """Then it would be the first one for ever, so Help stays closed."""
    def full(v):
        the_users_disk(v)
        fill(v, 0)

    usb = XHCI.replace("file={}", "readonly=on,file={}")
    for options in {"setup": the_users_disk, "drive": usb}, {"setup": full}:
        with VM(image, args=OFFLINE, **options) as v:
            for _ in range(2):
                begins(v)
                assert see(v, "OctoOS", SMALL) and not see(v, "Help")
                assert "help yes" in v.cmd("cat /settings")
                v.poweroff()
                v.start()
