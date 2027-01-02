#!/usr/bin/env python3
"""What belongs to a release, see .github/workflows/release.yml:

    release/release.py check TAG   may this tag become a release?
    release/release.py notes       what CHANGELOG.md says about this version
    release/release.py pack DIR    octoos-1.0.zip from os.img, and SHA256SUMS

The version is the one in kernel/machine.h. Its day in CHANGELOG.md says "not
released yet" until somebody writes the day there, and then there is a tag.
"""

import re
import sys
import zipfile
from datetime import date
from hashlib import sha256
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def version():
    return re.search(r'#define VERSION "([\d.]+)"',
                     (ROOT / "kernel/machine.h").read_text())[1]


def section():
    """(day, text) of this version in CHANGELOG.md."""
    text = (ROOT / "CHANGELOG.md").read_text()
    for part in re.split(r"(?m)^## ", text)[1:]:
        title, body = part.split("\n", 1)
        number, _, day = title.partition(", ")
        if number == version():
            return day, body.strip() + "\n"
    sys.exit(f"CHANGELOG.md has nothing about {version()}.")


def check(tag):
    if tag != "v" + version():
        sys.exit(f"The tag is {tag!r}, but kernel/machine.h says {version()}.")
    day, text = section()
    try:        # (pack and the Makefile only know this way to write it.)
        fine = date.fromisoformat(day).isoformat() == day
    except ValueError:
        fine = False
    if not fine:
        sys.exit(f"CHANGELOG.md says {day!r} for {version()}: write the day "
                 "of the release there, such as 2027-01-31.")
    if not text.strip():
        sys.exit(f"CHANGELOG.md says nothing about {version()}.")


def pack(to):
    """The same files give the same zip: the day in it is the last one in
    CHANGELOG.md, as on the disk."""
    day = re.search(r"(?m)^## .* (\d{4})-(\d\d)-(\d\d)$",
                    (ROOT / "CHANGELOG.md").read_text()).groups()
    name = f"octoos-{version()}"
    files = {"octoos.img": "os.img", "update.sh": "update.sh",
             "START.txt": "release/START.txt", "LICENSE": "LICENSE",
             "MPL-2.0.txt": "certificates/MPL-2.0.txt"}
    with zipfile.ZipFile(to / f"{name}.zip", "w") as zip:
        for inside, path in files.items():
            data = (ROOT / path).read_bytes()
            if inside == "START.txt":
                data = data.replace(b"VERSION", version().encode(), 1)
            info = zipfile.ZipInfo(f"{name}/{inside}",
                                   (*map(int, day), 0, 0, 0))
            info.create_system = 3          # so that there are rights
            info.external_attr = (0o755 if inside == "update.sh" else 0o644) \
                << 16
            zip.writestr(info, data, zipfile.ZIP_DEFLATED, 9)
    sum = sha256((to / f"{name}.zip").read_bytes()).hexdigest()
    (to / "SHA256SUMS").write_text(f"{sum}  {name}.zip\n")


if __name__ == "__main__":
    match sys.argv[1:]:
        case ["check", tag]:
            check(tag)
        case ["notes"]:
            print(section()[1], end="")
        case ["pack", to]:
            pack(Path(to))
        case _:
            sys.exit(__doc__)
