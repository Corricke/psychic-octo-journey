"""What goes to people who have never seen the source: the disk, the zip, and
what there is to say about a version."""

import os
import re
import shlex
import shutil
import socket
import subprocess
import sys
import zipfile
from datetime import date
from hashlib import sha256
from pathlib import Path
from urllib.request import urlopen

from desktop import SYSTEM
from octo import (LITTLE, PROMPT, QEMU, ROOT, VERSION, VM,
                  the_users_disk)

RELEASE = "release/release.py"


def copy_of_the_source(to, *names):
    """All of it that belongs to a build, or only these files."""
    if not names:
        shutil.copytree(ROOT, to, ignore=shutil.ignore_patterns(
            ".git", "build", "*.img", "*.img.*", "__pycache__"))
    for name in names:
        (to / name).parent.mkdir(parents=True, exist_ok=True)
        shutil.copy(ROOT / name, to / name)
    return to


def release(where, *words):
    r = subprocess.run([sys.executable, where / RELEASE, *words],
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       text=True)
    return r.returncode, r.stdout


def files(v):
    """All that is on the disk, folders with a / at the end."""
    lines = v.mtools("mdir", "-/", "-a", "-b", "::").decode().splitlines()
    return {line[2:] for line in lines if line}


def test_what_is_on_a_new_disk(image):
    """Only what is for the user: nothing of the tests is there."""
    programs = {p.stem for p in (ROOT / "user").glob("*.c")
                if re.search(r"(?m)^int main\(.*\)$", p.read_text())}
    with VM(image, args=("-nic", "none", *LITTLE),
            setup=the_users_disk) as v:
        # It starts with the windows, and the other terminal has the prompt.
        v.wait_for(lambda: not v.is_text() and
                   SYSTEM.find(v.picture(), "Help"), 60)
        v.settle()
        assert SYSTEM.find(v.picture(), "Windows")
        assert v.cmd("echo hello | wc") == "1 lines, 1 words, 6 bytes\n"
        v.poweroff()
        there = files(v)
        small = {"hello", "ticker", "greet"}
        assert small < programs
        meant = {
            "/settings", "/bin/", "/examples/", "/web/", "/web/guide.html",
            "/bin/desktop.elf", "/bin/server.html", "/bin/roots.pem",
            "/bin/versions.md5",
            *(f"/bin/{name}.elf" for name in programs - small),
            *(f"/{p.relative_to(ROOT)}" for folder in ("examples", "web")
              for p in (ROOT / folder).iterdir())}
        assert there == meant, there ^ meant
        # Another line there was for the first start: see test_guide.py.
        assert v.disk_file("/settings") == b"windows yes\n"
        assert v.fsck()[0], v.fsck()[1]


def test_the_same_source_gives_the_same_disk(image):
    """Byte for byte, wherever, whenever and by whom it is built."""
    with VM(image) as v:
        first = copy_of_the_source(Path(v.dir, "a"))
        other = copy_of_the_source(Path(v.dir, "one-that-is-further-away/b"))
        sums = []
        for where, zone, mask in (first, "Asia/Tokyo", 0o22), \
                (other, "America/Lima", 0o77):
            # What an interrupted build has left doesn't get onto the disk.
            (where / "build").mkdir()
            (where / "build/fat.img.tmp").write_bytes(
                os.urandom(4096) * 4000 if where is other else b"")
            r = subprocess.run(
                ["make", "-j2", "os.img", "build/test.img"], cwd=where,
                umask=mask, capture_output=True, text=True, env={
                    **{k: x for k, x in os.environ.items()
                       if not k.startswith(("MAKE", "SOURCE_DATE"))},
                    "TZ": zone})
            assert r.returncode == 0 and "warning" not in r.stderr, r.stderr
            sums.append([sha256((where / name).read_bytes()).hexdigest()
                         for name in ("os.img", "build/test.img")])
        assert sums[0] == sums[1]

        # The files have the last day in CHANGELOG.md.
        day = re.search(r"(?m)^## .* (\d{4}-\d\d-\d\d)$",
                        (ROOT / "CHANGELOG.md").read_text())[1]
        shutil.copy(first / "os.img", v.dir + "/new.img")
        said = subprocess.run(
            ["mdir", "-/", "-a", "-i", v.dir + "/new.img@@1M", "::"],
            capture_output=True, text=True, check=True,
            env={**os.environ, "MTOOLS_DATE_STRING": "yyyy-mm-dd"}).stdout
        days = set(re.findall(r" (\d{4}-\d\d-\d\d) ", said))
        assert days == {day}, days


def test_the_list_of_changes(image):
    """The newest version is this one, and no two sections are the same."""
    text = (ROOT / "CHANGELOG.md").read_text()
    assert max(map(len, text.splitlines())) <= 80
    sections = re.split(r"(?m)^## ", text)[1:]
    numbers, days = zip(*(s.split("\n")[0].split(", ") for s in sections))
    assert numbers[0] == VERSION and "0.3" == numbers[-1], numbers
    assert list(numbers) == sorted(
        set(numbers), reverse=True,
        key=lambda n: tuple(map(int, n.split(".")))), numbers
    if days[0] == "not released yet":
        days = days[1:]
    assert list(days) == sorted(days, key=date.fromisoformat, reverse=True)
    for number, section in zip(numbers, sections):
        assert section.count("\n- ") >= 4, number


def test_which_tag_may_be_a_release(image):
    """Only that of this version, when the day is written down."""
    with VM(image) as v:
        v.poweroff()
        here = copy_of_the_source(Path(v.dir, "p"), RELEASE, "CHANGELOG.md",
                                  "kernel/machine.h")
        tag, changes = "v" + VERSION, here / "CHANGELOG.md"
        text = changes.read_text()
        title = re.search(rf"(?m)^## {re.escape(VERSION)}, .*$", text)[0]

        def with_title(new):
            changes.write_text(text.replace(title, new))

        for day in "not released yet", "", "1 January 2027", "2027-02-30", \
                "20270203", "2027-W05-3", "2027-2-3":
            with_title(f"## {VERSION}, {day}")
            code, said = release(here, "check", tag)
            assert code == 1 and "write the day" in said, (day, said)
        with_title(f"## {VERSION}, 2027-02-03")
        assert release(here, "check", tag) == (0, "")
        for odd in VERSION, tag + ".1", tag + " ", "v0.9", "v", "", "v1", \
                "V" + VERSION, "v$(touch x)", tag + "\n", f"{tag}`id`", \
                "--help", "refs/tags/" + tag:
            code, said = release(here, "check", odd)
            assert code == 1 and "The tag is" in said, (odd, said)

        # The text of the release is that section, and nothing else.
        code, notes = release(here, "notes")
        assert code == 0 and notes.startswith("- ") and "## " not in notes
        assert f"\n\n{notes}\n## " in changes.read_text()
        # A version that nobody has written about has none.
        with_title("## 0.95, 2027-02-03")
        for words in ("check", tag), ("notes",):
            code, said = release(here, *words)
            assert code == 1 and "nothing about " + VERSION in said, said
        # Nor is a title without a text enough.
        changes.write_text(f"## {VERSION}, 2027-02-03\n\n## 0.9, 2027-01-01\n")
        assert "says nothing about" in release(here, "check", tag)[1]
        assert release(here)[0] == 1 and release(here, "check")[0] == 1


def test_what_github_runs(image):
    """Nothing that somebody else has named gets into a script as a part of
    it, only as the value of a variable. One job may write, and it has
    nothing from the repository. Only GitHub's own actions are used."""
    may_write = []
    for file in (ROOT / ".github/workflows").iterdir():
        text = file.read_text()
        jobs = re.split(r"(?m)^  (?=\w+:\n)", text[text.index("\njobs:\n"):])
        for job in jobs:
            for indent, script in re.findall(
                    r"(?m)^( +)(?:- )?run: (.*\n(?:\1 +.*\n|\n)*)", job):
                assert "${{" not in script, script
            for used in re.findall(r"uses: (.*)", job):
                assert re.fullmatch(r"actions/[\w-]+@v\d+|\./\.github/.*",
                                    used), used
            if "write" in re.sub("#.*", "", job):
                may_write.append(job)
        assert "pull_request_target" not in text
        assert "\npermissions:\n  contents: read\n\n" in text
    # Nothing but what the tag names at the end.
    text = (ROOT / ".github/workflows/release.yml").read_text()
    assert "\nconcurrency:\n  group: release ${{ github.ref }}\n" \
        "  cancel-in-progress: true\n" in text
    assert text.index("rev-parse HEAD > build/commit") < \
        text.index("| cmp - commit\n") < text.index("gh release create")
    job, = may_write
    assert job.startswith("publish:") and "needs: [test, pack]" in job and \
        "checkout" not in job


def test_the_zip(image):
    """What somebody finds who unpacks it: the line that START.txt tells
    starts OctoOS, a browser reaches it, and update.sh works there."""
    with VM(image) as v:
        v.poweroff()
        out = Path(v.dir, "out")
        out.mkdir()
        again = []
        for _ in range(2):
            assert release(ROOT, "pack", out) == (0, "")
            again.append([p.read_bytes() for p in sorted(out.iterdir())])
        assert again[0] == again[1]
        name = f"octoos-{VERSION}"
        assert sorted(p.name for p in out.iterdir()) == \
            ["SHA256SUMS", f"{name}.zip"]
        with zipfile.ZipFile(out / f"{name}.zip") as z:
            assert sorted(z.namelist()) == [f"{name}/{n}" for n in (
                "LICENSE", "MPL-2.0.txt", "START.txt", "octoos.img",
                "update.sh")]
            rights = {i.filename: i.external_attr >> 16 for i in z.infolist()}
            z.extractall(out)
        assert rights.pop(f"{name}/update.sh") == 0o755
        assert set(rights.values()) == {0o644}
        # All that is in there can be checked right after the download.
        assert (out / "SHA256SUMS").read_text() == "{}  {}.zip\n".format(
            sha256((out / f"{name}.zip").read_bytes()).hexdigest(), name)
        there = out / name
        new, mine = there / "octoos.img", there / "my-disk.img"
        assert new.read_bytes() == (ROOT / "os.img").read_bytes()

        text = (there / "START.txt").read_text()
        assert text.startswith(f"OctoOS {VERSION}, ")
        assert "VERSION" not in text and len(text.splitlines()) <= 25
        lines = re.findall(r"^ *(cp |sh update|qemu-)(.*)$", text, re.M)
        copy, start, update = (
            shlex.split((a + b).split("  (")[0], comments=True)
            for a, b in lines)
        # Whoever does that once more by mistake is asked.
        assert copy == ["cp", "-i", "octoos.img", "my-disk.img"]
        shutil.copy(new, mine)

        # As it is there, but with no way to the internet, with the disk of
        # this VM and a port that is free.
        assert start[:3] == ["qemu-system-i386", "-drive",
                             "format=raw,file=my-disk.img"]
        assert start[3:] == ["-rtc", "base=localtime", "-cpu",
                             "qemu32,+rdrand", "-nic",
                             "user,hostfwd=tcp:127.0.0.1:8080-:80"]
        with socket.create_server(("127.0.0.1", 0)) as s:
            port = s.getsockname()[1]
        shutil.copy(mine, v.img)
        v.args = ["-drive", f"format=raw,file={v.img}", *start[3:-1],
                  start[-1].replace("8080", str(port)) + ",restrict=on",
                  "-display", "none", "-serial", "stdio"]
        v.start()
        v.settle()
        assert SYSTEM.find(v.picture(), "Windows")
        v.send("serve\r")
        v.expect("Ctrl-C")
        with urlopen(f"http://127.0.0.1:{port}/files/settings", None,
                     20) as f:
            assert f.read() == b"windows yes\n"
        v.send("\3")
        v.expect(PROMPT)
        v.cmd("write mine.txt hello")
        v.poweroff()
        shutil.copy(v.img, mine)

        assert update == ["sh", "update.sh", "octoos.img", "my-disk.img"]
        env = {**os.environ, "QEMU": QEMU}
        for changed, says in (b"", "has this OctoOS already"), \
                (b"another kernel", "has the new OctoOS now"):
            with open(new, "r+b") as f:
                f.seek(512)
                f.write(changed)
            r = subprocess.run(update, cwd=there, env=env, text=True,
                               capture_output=True)
            assert r.returncode == 0 and says in r.stdout, r
        shutil.copy(mine, v.img)
        assert v.disk_file("/mine.txt") == b"hello\n"
