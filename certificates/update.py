#!/usr/bin/env python3
"""Make roots.pem from a newer list: certificates/update.py cacert.pem DATE

cacert.pem is the file of that name in the Python package certifi, or from
https://curl.se/docs/caextract.html: both are made from Mozilla's list. DATE
is the day of that list, for the head of the file. Look at what "git diff"
says before you commit it: whoever is in there can vouch for every site.
"""

import re
import sys
from pathlib import Path

HEAD = """\
# Whose signatures OctoOS believes when a site says who it is: the certificates
# that Mozilla has accepted for its browser, as of {date}. OctoOS reads this
# file as /bin/roots.pem. Whoever changes it changes whom OctoOS trusts.
#
# From certdata.txt in Mozilla's NSS, by way of {source}.
# That is under the Mozilla Public License 2.0, http://mozilla.org/MPL/2.0/,
# and so is this file.
#
# How to bring it up to date: certificates/update.py in OctoOS's source.
"""

BLOCK = re.compile(r"-----BEGIN CERTIFICATE-----\n[A-Za-z0-9+/=\n]+"
                   r"-----END CERTIFICATE-----\n")


def name(before):
    """The name in the lines before a certificate: certifi has it behind
    "Label:", and curl in the line above one of ===."""
    found = re.findall(r'^# Label: "(.*)"$', before, re.M) or \
        re.findall(r"^(.+)\n=+$", before, re.M)
    text = found[-1] if found else sys.exit("a certificate without a name")
    # certifi writes letters outside of ASCII as Python does.
    return re.sub(r"\\(?:x(..)|u(....))",
                  lambda m: chr(int(m[1] or m[2], 16)), text)


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    text, at, roots = Path(sys.argv[1]).read_text(), 0, []
    source = "the Python package certifi" if "# Label:" in text else "curl"
    for block in BLOCK.finditer(text):
        roots.append((name(text[at:block.start()]), block[0]))
        at = block.end()
    if len(roots) != text.count("BEGIN CERTIFICATE") or not roots:
        sys.exit("this isn't a list of certificates")
    roots.sort(key=lambda root: root[0].lower())
    out = Path(__file__).with_name("roots.pem")
    out.write_text(HEAD.format(date=sys.argv[2], source=source) +
                   "".join(f"\n# {n}\n{pem}" for n, pem in roots))
    print(f"{len(roots)} certificates in {out}")


if __name__ == "__main__":
    main()
