"""The texts for people: README.md, GUIDE.md, TECHNICAL.md, CONTRIBUTING.md and
CHANGELOG.md. What they name is there, and what they have to tell is in them.
The programs in BASIC and the lines for the shell in the guide are tried out by
test_basic.py, test_basics.py, test_program.py and test_sheet.py, if not here.
"""

import re
import textwrap
from html import unescape

from desktop import (AWAY, SMALL, SYSTEM, TERMINAL, choose, drag, place, see,
                     type_text)
from octo import PROMPT, ROOT, VERSION, VM, the_users_disk
from test_files import click, on_icon
from test_program import is_front

TEXTS = "README.md", "GUIDE.md", "TECHNICAL.md", "CONTRIBUTING.md", \
    "CHANGELOG.md"
DESKTOP = ROOT / "user/desktop"


def read(name):
    return (ROOT / name).read_text(encoding="utf-8")


def without_programs(text):
    """Only what people read as text, not the blocks with programs."""
    return re.sub(r"^ *```.*?^ *```$", "", text, flags=re.M | re.S)


def chapter(name, title):
    """From this heading to the next one that is as high."""
    text = "\n" + read(name)
    found = re.search(r"\n(#+) " + re.escape(title) + "\n", text)
    assert found, title
    rest = text[found.end():]
    end = re.search(r"\n#{1,%d} " % len(found[1]), rest)
    return rest[:end.start()] if end else rest


def anchors(name):
    """The places in a text that a # can name, as GitHub makes them."""
    text = read(name)
    if name.endswith(".html"):
        return set(re.findall(r'\bid="?([^\s">]+)', text))
    made = set()
    for title in re.findall(r"^#+ (.*)", without_programs(text), re.M):
        title = re.sub(r"\[(.*?)\]\(.*?\)", r"\1", title).lower()
        place = re.sub(r"[^\w -]", "", title).replace(" ", "-")
        assert place not in made, (name, title)
        made.add(place)
    return made


def links(name):
    text = read(name)
    if name.endswith(".html"):
        return [unescape(to) for to in re.findall(
            r'<[^<>]*\b(?:href|src)="([^"]*)"',
            re.sub(r"(?s)<!--.*?-->", "", text))]
    text = re.sub(r"`[^`]+`", "", without_programs(text))
    return re.findall(r"\]\(([^)\s]+)\)", text) + \
        re.findall(r'\bsrc="([^"]+)"', text)


def test_how_long_they_are(image):
    """A README is read if it is short."""
    assert read("README.md").count("\n") <= 120
    assert read("CONTRIBUTING.md").count("\n") <= 40


def test_how_to_start_it(image):
    """With the version that it is now, and with the line of START.txt, which
    test_release.py tries."""
    line = re.search(r"(?m)^qemu-system-i386 .*$", read("release/START.txt"))[0]
    for name in "README.md", "GUIDE.md":
        text = read(name)
        assert f"\n{line}\n" in text, name
        assert f"`octoos-{VERSION}.zip`" in text, name
    assert f"\n  OctoOS {VERSION} -- " in read("GUIDE.md")


def test_no_formulas(image):
    """GitHub makes one of what is between two $ that aren't in a program."""
    for name in TEXTS:
        assert "$" not in re.sub(r"`[^`]+`", "", without_programs(read(name)))


def test_every_link_leads_somewhere(image):
    """To a file, or to a place in one. What is elsewhere can't be tried, but
    what is said to be ours has our address."""
    pages = [f"web/{path.name}" for path in sorted(
        (ROOT / "web").glob("*.html"))]
    count = 0
    for name in (*TEXTS, *pages):
        for to in links(name):
            count += 1
            if to.startswith("pictures/"):
                continue                # see test_the_pictures
            if re.match(r"\w+:", to):
                assert re.match(r"https?://[\w.-]+(:\d+)?(/\S*)?$", to), to
                if "github.com" in to and "octo" in to.lower():
                    assert to.startswith("https://github.com/Corricke/"
                                         "psychic-octo-journey/"), to
                continue
            file, _, place = to.partition("#")
            # A page is made from the guide, for the disk.
            where = ROOT / name if not file else \
                ROOT / "GUIDE.md" if file.endswith("guide.html") else \
                ROOT / file[1:] if file.startswith("/") else \
                (ROOT / name).parent / file
            assert where.exists(), f"{name}: there is no {file}"
            if place:
                where = where.resolve().relative_to(ROOT)
                assert place in anchors(str(where)), f"{name}: {to}"
    assert count > 60


def test_the_contents_name_all_chapters(image):
    """In their order, and with what they are called."""
    for name in "GUIDE.md", "TECHNICAL.md":
        text = read(name)
        titles = re.findall(r"^## (.*)", without_programs(text), re.M)
        contents = re.findall(r"^- \[(.*?)\]\(#", text[:text.index("\n## ")],
                              re.M)
        assert contents == titles, name


def test_all_commands_and_programs(image):
    """Each command as the shell itself explains it, and each program in /bin
    of the user's disk."""
    source = read("kernel/shell.c")
    source = source[source.index("} commands[] = {"):]
    source = source[:source.index("\n};")]
    commands = re.findall(r'\{ "(\w+)", +cmd_\w+, +\d, "(.*?)"', source)
    assert len(commands) > 20
    told = re.findall(r"`(.+?)`", chapter("GUIDE.md", "Commands"))
    for name, usage in commands + [("run", "<file> [args]")]:
        assert f"{name} {usage}".rstrip() in told, \
            f"GUIDE.md has no row for {name} in its table of commands"

    programs = re.search(r"^USER_PROGS := ((?:.*\\\n)*.*)\n", read("Makefile"),
                         re.M)[1].replace("\\", "").split()
    assert len(programs) > 10
    told = [words.split()[0] for words in
            re.findall(r"`(.+?)`", chapter("GUIDE.md", "Programs"))]
    for name in programs:
        assert name in told, \
            f"GUIDE.md has no row for {name} in its table of programs"


def test_all_keys_of_the_menus(image):
    source = (DESKTOP / "menu.c").read_text()
    keys = re.findall(r"\{ \"[^\"]+\", '([A-Z])', DO_", source)
    assert len(keys) > 15
    told = chapter("GUIDE.md", "Windows, menus and keys")
    for key in keys:
        assert f"Ctrl-{key}" in told, key
    source = (DESKTOP / "sheet.c").read_text()
    for key in re.findall(r"\{ \"[^\"]+\", '([A-Z])' \}", source):
        assert f"Ctrl-{key}" in chapter("GUIDE.md", "The menu Cells"), key


def test_names_and_functions(image):
    """What somebody would look for in a list."""
    formulas = re.findall(r'\{ "([A-Z0-9]+)", \d',
                          (DESKTOP / "formula.c").read_text())
    assert len(formulas) > 20
    told = chapter("GUIDE.md", "Formulas")
    for name in formulas:
        assert re.search(r"\b%s\b" % name, told), name
    layouts = re.findall(r'^    \{ "([a-z-]+)", "', read("kernel/keyboard.c"),
                         re.M)
    assert len(layouts) >= 8
    told = chapter("GUIDE.md", "Settings")
    for name in layouts:
        assert f"`{name}`" in told, name
    tools = re.findall(r"^\| (.+?) \|", chapter("GUIDE.md", "Paint"), re.M)
    assert len(tools) > 10
    for path in sorted((ROOT / "examples").glob("*.bas")):
        assert f"`{path.name}`" in chapter("GUIDE.md", "The examples")


# What is slanted only to stress it, or is new to the reader.
NOT_ON_THE_SCREEN = {"variables", "handler"}


def test_names_on_the_screen(image):
    """What is slanted in the guide and the README is in a menu or a window of
    the desktop, or on one of the pages for a browser."""
    shown = "".join(path.read_text(encoding="utf-8") for path in (
        *sorted(DESKTOP.glob("*.[ch]")), ROOT / "user/server.html",
        ROOT / "container/web/index.html", *sorted((ROOT / "web").glob("*"))))
    shown = re.sub(r'"\s*"', "", shown).replace("&apos;", "'")
    # Each with quotes, marks or other buttons around it.
    shown = {words.strip(" …") for words in re.split(r'[">|<\n]', shown)}
    count = 0
    for name in "GUIDE.md", "README.md", "CHANGELOG.md":
        text = re.sub(r"`[^`]+`", "", without_programs(read(name)))
        text = re.sub(r"\*\*.*?\*\*", "", text, flags=re.S)
        for words in re.findall(r"(?<!\w)\*(\w.*?)\*(?!\w)", text, re.S):
            for part in " ".join(words.split()).split(" → "):
                count += 1
                part = part.rstrip("…")
                assert part in shown | NOT_ON_THE_SCREEN, (name, words)
    assert count > 100


def test_the_guide_fits_into_web(image):
    """It is a page in OctoOS as well. There its letters have to be in the
    fonts, the first columns of tables are narrow, and it has nothing that the
    script which makes that page doesn't know."""
    text = read("GUIDE.md")
    prose = without_programs(text)
    codes = "".join(re.findall(r"`[^`]+`", prose))
    for letter in set(re.sub(r"`[^`]+`", "", prose)) - {"\n", "é"}:
        assert letter in SYSTEM.by_name and letter in SMALL.by_name, letter
    blocks = "".join(re.findall(r"^```\w*\n(.*?)^```$", text, re.M | re.S))
    for letter in set(codes + blocks) - {"\n"}:
        assert letter in TERMINAL.by_name, letter

    rows = re.findall(r"^\|.*\|$", text, re.M)
    assert len(rows) > 150
    for row in rows:
        _, first, _, *more = re.split(r"(?<!\\)\|", row)
        assert more == [""], row
        # More would leave too little room for what is behind it.
        assert len(re.sub(r"[`*\\]", "", first).strip()) <= 28, first
        assert "![" not in first and "](" not in first, first

    assert not re.search(r"<\w+[ >/]", re.sub(r"`[^`]+`", "", prose))
    assert not re.search(r"^ +([-*+]|\d+\.) ", prose, re.M)
    # Marks that only GitHub knows. In OctoOS they would be there as letters.
    other = re.search(r"^ *([*+>] |\d+\) |[-=]{3,}$|~~~|\[.*\]:)|"
                      r"(?<!\w)_\w|~~|\*\*\*|!\[.*\]\[",
                      re.sub(r"`[^`]+`", "code", prose), re.M)
    assert not other, f"{other[0]!r} isn't known to guide.awk"
    for line in text.split("\n"):
        assert line.startswith("|") or len(line) <= 80 or "](" in line or \
            line.startswith("qemu-system-i386 "), line
        # A picture stands alone.
        assert "![" not in line or re.fullmatch(r"!\[[^]]+\]\([^)]+\)", line)


def test_the_pictures(image):
    """All that the texts show are there, and no others. They stay small."""
    shown = {to for name in TEXTS for to in links(name) if "pictures/" in to}
    there = {f"pictures/{path.name}" for path in
             (ROOT / "pictures").glob("*")}
    assert shown == there
    for name in there:
        assert (ROOT / name).read_bytes().startswith(b"\x89PNG"), name
    assert sum((ROOT / name).stat().st_size for name in there) < 100_000


def test_the_files_of_the_source(image):
    """The list in TECHNICAL.md has all of them, and no others."""
    told = re.search(r"```\n(.*?)```", chapter(
        "TECHNICAL.md", "The files of the source"), re.S)[1]
    names = re.findall(r"[\w*./-]+\.(?:c|asm|h|py|sh|md5|ld|html|yaml|awk)\b",
                       told)
    there = [path.relative_to(ROOT) for path in ROOT.rglob("*.*")
             if "build" not in path.parts]
    for name in names:
        assert any(path.match(name) for path in there), name
    for path in there:
        if path.suffix in (".c", ".asm") and path.parts[0] in (
                "boot", "kernel", "user"):
            assert any(path.match(name) for name in names), path


def test_the_example_for_a_test(image):
    """The one in CONTRIBUTING.md runs."""
    code = re.search(r"```python\n(.*?)```", read("CONTRIBUTING.md"), re.S)[1]
    known = {"VM": VM}
    exec(textwrap.dedent("  " + code.lstrip()), known)
    made = [thing for name, thing in known.items() if name.startswith("test_")]
    assert len(made) == 1
    made[0](image)


def test_an_if_in_several_lines(image):
    """The program for it in the guide."""
    program = re.search(r"```\n(' How large\?\n.*?)```", read("GUIDE.md"),
                        re.S)[1]
    with VM(image, setup=lambda v: v.put("/a.bas", program.encode())) as v:
        for number, says in ((101, "a lot"), (100, "some"), (10, "little")):
            v.send("basic a.bas\r")
            v.expect("A number? ")
            v.send(f"{number}\r")
            v.expect(f"That is {says}.")
            v.expect(PROMPT)


def test_the_first_five_minutes(image):
    """What the guide says to somebody who sees OctoOS for the first time."""
    steps = re.findall(r"(?m)^\d\. \*\*(.*?)\.\*\*", chapter(
        "GUIDE.md", "The first five minutes"))
    assert steps == ["Write something", "Save it", "Find it again",
                     "Throw it away, and get it back", "Play", "Draw",
                     "Switch off"]
    disk, trash = (478, 45), (478, 305)
    with VM(image, args=("-nic", "none"), setup=the_users_disk) as v:
        v.wait_for(lambda: not v.is_text() and see(v, "System") and
                   not see(v, "Welcome to OctoOS."), 60)
        choose(v, "OctoOS", "Notes")
        type_text(v, "a few words")
        v.press("ctrl-s")
        v.settle()
        type_text(v, "hello\n")
        v.settle()
        assert is_front(v, "hello.txt")

        v.click(*disk, 2)
        v.move_to(*AWAY)
        drag(v, *on_icon(v, "hello.txt"), *trash)
        assert "hello.txt" not in v.cmd("ls")
        v.press("ctrl-z")
        v.settle()
        assert "hello.txt  11 bytes" in v.cmd("ls")

        click(v, "examples", 2)
        click(v, "bricks.bas", 2)
        v.press("ctrl-g")
        v.wait_for(lambda: see(v, "Click to throw the ball."))

        def throw():
            """A click in the first moment isn't one for the ball yet."""
            v.click(200, 250)
            return not see(v, "Click to throw the ball.")
        v.wait_for(throw)
        for name in "bricks", "bricks.bas":
            assert is_front(v, name)
            v.press("ctrl-w")
            v.settle()

        click(v, "harbour.bmp", 2)
        drag(v, 150, 150, 200, 160)
        choose(v, "System", "Shut Down")
        assert see(v, "Save changes to “harbour.bmp”?")
        v.move_to(*place(v, "Don't Save"))
        v.button(1)
        v.mon.sendall(b"mouse_button 0\n")      # QEMU ends before it answers
        v.proc.wait(20)
        assert v.disk_file("/hello.txt") == b"a few words"
