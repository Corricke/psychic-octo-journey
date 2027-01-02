"""Read the files of Save as PDF: exactly what user/desktop/pdf.c writes, by the
letter of the standard, and nothing else. Whatever isn't as it has to be is an
error, and the pages are drawn from what is in the file."""

import re

WHITE = b"\0\t\n\f\r "
TOKEN = re.compile(rb"[\0\t\n\f\r ]*(<<|>>|[][()<]|/[^][()<>/%\0\t\n\f\r ]*|"
                   rb"[^][()<>/%\0\t\n\f\r ]+)")
SHEET = 595, 792                # points


class Name(str):
    pass


class Ref(int):
    pass


class Operator(str):
    pass


class Scanner:
    """Numbers, names, strings, lists and dictionaries, one after the other."""

    def __init__(self, data, at=0):
        self.data, self.at = data, at

    def text(self):
        """What is in ( ), or in < >."""
        out, depth = bytearray(), 1
        while True:
            c = self.data[self.at]
            self.at += 1
            if c == ord("\\"):
                c = self.data[self.at]
                self.at += 1
                out.append({ord("r"): 13}.get(c, c))
                assert c in b"r()\\", c
                continue
            depth += (c == ord("(")) - (c == ord(")"))
            if not depth:
                return bytes(out)
            assert c != 13
            out.append(c)

    def next(self):
        """The next thing, or None at the end."""
        found = TOKEN.match(self.data, self.at)
        if not found:
            assert not self.data[self.at:].strip(WHITE)
            return None
        self.at, token = found.end(), found[1]
        if token == b"(":
            return self.text()
        if token == b"<":
            end = self.data.index(b">", self.at)
            digits, self.at = self.data[self.at:end], end + 1
            assert len(digits) % 2 == 0
            return bytes.fromhex(digits.decode())
        if token in (b"[", b"<<"):
            things, end = [], Operator("]" if token == b"[" else ">>")
            while (thing := self.next()) != end or type(thing) is not Operator:
                assert thing is not None
                if thing == "R" and type(thing) is Operator:
                    assert things.pop() == 0
                    thing = Ref(things.pop())
                things.append(thing)
            if token == b"[":
                return things
            keys = things[::2]
            assert all(type(key) is Name for key in keys)
            assert len(set(keys)) == len(keys) == len(things) / 2, keys
            return dict(zip(keys, things[1::2]))
        if token[:1] == b"/":
            return Name(token[1:].decode())
        if re.fullmatch(rb"-?\d+", token):
            return int(token)
        if re.fullmatch(rb"\d*\.\d+", token):
            return float(token)
        return Operator(token.decode())


def unpack(data, size):
    """RunLengthDecode. Returns also how many bytes were used for that."""
    out, at = b"", 0
    while (n := data[at]) != 128:
        if n < 128:
            out += data[at + 1:at + n + 2]
            at += n + 2
        else:
            out += data[at + 1:at + 2] * (257 - n)
            at += 2
    assert len(out) == size, (len(out), size)
    return out, at + 1


class Area:
    """Dots that have been drawn, with 0, 0 at the left top."""

    def __init__(self):
        self.black, self.letters = set(), []

    def rows(self, w, h, x=0, y=0):
        """As in VM.picture."""
        return ["".join("#" if (i, j) in self.black else "."
                        for i in range(x, x + w)) for j in range(y, y + h)]

    def text(self):
        """Its lines, from the top to the bottom. What is further away from the
        letter before it than that is wide begins after a tab."""
        lines = {}
        for x, y, width, c in self.letters:
            lines.setdefault(y, []).append((x, width, c))
        out = []
        for _, line in sorted(lines.items()):
            text, end = "", None
            for x, width, c in sorted(line):
                text += ("\t" if end is not None and x > end else "") + c
                end = x + width
            out.append(text)
        return out


class Pdf:
    def __init__(self, data):
        self.data = data
        assert data.startswith(b"%PDF-1.5\n%") and data.endswith(b"%%EOF\n")
        assert min(data[10:14]) > 127
        start = int(re.search(rb"startxref\n(\d+)\n%%EOF\n\Z", data)[1])
        head = re.compile(rb"xref\n0 (\d+)\n0000000000 65535 f \n").match(
            data, start)
        count = int(head[1])
        table = data[head.end():head.end() + 20 * (count - 1)]
        places = {}
        for i in range(1, count):
            line = re.fullmatch(rb"(\d{10}) 00000 n \n",
                                table[20 * i - 20:20 * i])
            places[i] = int(line[1])
        trailer = Scanner(data, head.end() + 20 * (count - 1))
        assert trailer.next() == "trailer"
        self.trailer = trailer.next()
        assert trailer.next() == "startxref"
        assert self.trailer["Size"] == count

        # The objects fill the file, without a gap.
        self.objects, self.streams, end = {}, {}, 15
        order = sorted(places, key=places.get)
        for i, after in zip(order, [places[n] for n in order[1:]] + [start]):
            assert places[i] == end
            begin = b"%d 0 obj\n" % i
            assert data.startswith(begin, end), (i, data[end:end + 30])
            end, scanner = after, Scanner(data, end + len(begin))
            self.objects[i] = scanner.next()
            if data.startswith(b"stream\n", scanner.at):
                self.streams[i] = scanner.at + 7, end
            else:
                assert data[scanner.at:end] == b"\nendobj\n"

        # All of them are for something. That is found out from the root on.
        used, todo = set(), [self.trailer]
        while todo:
            thing = todo.pop()
            if type(thing) is Ref and thing not in used:
                used.add(thing)
                todo.append(self.objects[thing])
            elif isinstance(thing, dict):
                todo += thing.values()
            elif isinstance(thing, list):
                todo += thing
        assert used == set(self.objects), used ^ set(self.objects)

        self.title = self[self.trailer["Info"]]["Title"]
        assert self.title[:2] == b"\xFE\xFF"
        self.title = self.title[2:].decode("utf-16-be")
        root = self[self.trailer["Root"]]
        assert root["Type"] == "Catalog"
        tree = self[root["Pages"]]
        assert tree["Type"] == "Pages" and tree["MediaBox"] == [0, 0, *SHEET]
        self.pages = [self[kid] for kid in tree["Kids"]]
        assert tree["Count"] == len(self.pages) > 0
        assert all(page["Type"] == "Page" and page["Parent"] == root["Pages"]
                   for page in self.pages)
        self.fonts = {name: self.read_font(self[font]) for name, font in
                      self[self.pages[0]["Resources"]["Font"]].items()}

    def __getitem__(self, ref):
        assert type(ref) is Ref
        return self.objects[ref]

    def stream(self, ref):
        """Its dictionary, and its bytes."""
        begin, end = self.streams[ref]
        length = self[ref]["Length"]
        if type(length) is Ref:
            length = self[length]
        data = self.data[begin:begin + length]
        assert self.data[begin + length:end] == b"\nendstream\nendobj\n"
        return self[ref], data

    def read_font(self, font):
        """For each byte in a string: the dots of a letter, its width, and what
        it means."""
        assert font["Type"] == "Font" and font["Subtype"] == "Type3"
        assert font["FirstChar"] == 0
        size, _, _, same, *rest = font["FontMatrix"]
        assert size == same and not any(rest)
        meant = {}
        text = self.stream(font["ToUnicode"])[1].decode()
        for n, lines in re.findall(r"(\d+) beginbfchar\n(.*?)endbfchar", text,
                                   re.S):
            lines = re.findall(r"<(..)><([0-9A-F]+)>\n", lines)
            assert len(lines) == int(n) <= 100
            meant |= {int(a, 16): bytes.fromhex(b).decode("utf-16-be")
                      for a, b in lines}
        letters, code = {}, None
        for thing in font["Encoding"]["Differences"]:
            if type(thing) is int:
                code = thing
                continue
            dots = set()
            scanner = Scanner(self.stream(font["CharProcs"][thing])[1])
            width, *box = (scanner.next() for _ in range(6))
            assert scanner.next() == "d1" and box[0] == box[1] == 0
            _, _, low, right, high = box
            stack, filled = [], False
            while (op := scanner.next()) is not None:
                assert not filled
                if type(op) is not Operator:
                    stack.append(op)
                elif op == "re":
                    x, y, w, h = stack
                    assert w > 0 and h > 0 and 0 <= x <= right - w and \
                        low <= y <= high - h
                    new = {(x + i, -y - j - 1) for i in range(w)
                           for j in range(h)}
                    assert not dots & new
                    dots |= new
                    stack = []
                else:
                    assert op == "f" and not stack and dots
                    filled = True
            assert filled or not dots
            assert font["Widths"][code] == width == right
            letters[code] = dots, width, meant.pop(code)
            left, below, over, above = font["FontBBox"]
            assert left == 0 and below <= low and right <= over and \
                high <= above
            code += 1
        assert not meant and len(letters) == len(font["CharProcs"])
        assert len(font["Widths"]) == font["LastChar"] + 1 == max(letters) + 1
        return size, letters

    def draw(self, i):
        """A page, and its number: two areas."""
        page = self.pages[i]
        parts = [self.stream(part)[1] for part in page["Contents"]]
        scanner, pictures = Scanner(b"\n".join(parts)), page["Resources"]
        pictures = pictures["XObject"]
        areas, stack, path, used = [], [], [], set()
        open_, font, meaning, string = 0, None, None, None
        while (op := scanner.next()) is not None:
            if type(op) is not Operator:
                stack.append(op)
                continue
            args, stack = stack, []
            if op == "q":
                open_ += 1
                inner = None
            elif op == "Q":
                open_ -= 1
                assert not path and string is None
            elif op == "cm" and open_ == 1:
                scale, _, _, same, left, bottom = args
                assert scale == same
                high = round((792 - 48 - bottom) / scale) if not areas else 11
                areas.append(Area())
                areas[-1].at = left, bottom, scale, high
                font = None
            elif op == "cm":
                inner = args
                assert open_ == 2 and not args[1] and not args[2]
            elif op == "re":
                path.append(args)
            elif op == "f":
                assert path
                shapes = [(x + i, high - y - j - 1) for x, y, w, h in path
                          for i in range(w) for j in range(h)]
                assert all(w > 0 and h > 0 for _, _, w, h in path)
                assert len(shapes) == len(set(shapes))
                areas[-1].black |= set(shapes)
                path = []
            elif op == "d":
                assert open_ == 2 and not len(args[0]) % 2
                dashes = [k % 2 == 0 for k, n in enumerate(args[0] or [8, 0])
                          for _ in range(n)]
                assert len(dashes) == 8
                phase = args[1]
            elif op == "m":
                start_x, start_y = args
            elif op == "l":             # as wide as a dot, and in its middle
                x, y = args
                across = y == start_y
                assert (x == start_x) != across and \
                    (start_y if across else start_x) % 1 == .5
                n = x - start_x if across else start_y - y
                areas[-1].black |= {
                    (start_x + i, high - y - .5) if across else
                    (x - .5, high - start_y + i)
                    for i in range(n) if dashes[(i + phase) % 8]}
            elif op == "S":
                inner = None
            elif op in ("BI", "Do"):
                if op == "Do":
                    used.add(args[0])
                    info, data = self.stream(pictures[args[0]])
                    assert info["Type"] == "XObject" and \
                        info["Subtype"] == "Image" and info["ImageMask"] and \
                        info["Filter"] == "RunLengthDecode" and \
                        info["BitsPerComponent"] == 1
                    w, h = info["Width"], info["Height"]
                    data, n = unpack(data, (w + 7) // 8 * h)
                    assert n == info["Length"] > 4096
                else:
                    info = [scanner.next() for _ in range(10)]
                    assert info[::2] == ["W", "H", "BPC", "IM", "F"] and \
                        info[5:] == [1, "IM", "true", "F", "RL"]
                    assert scanner.next() == "ID"
                    w, h = info[1], info[3]
                    data = scanner.data[scanner.at + 1:]
                    data, n = unpack(data, (w + 7) // 8 * h)
                    assert n <= 4096
                    scanner.at += 1 + n
                    assert scanner.next() == "EI"
                x, y = inner[4:]
                assert inner[0] == w and inner[3] == h
                areas[-1].black |= {
                    (x + i, high - y - h + j) for j in range(h)
                    for i in range(w)
                    if not data[(w + 7) // 8 * j + i // 8] >> 7 - i % 8 & 1}
            elif op == "BT":
                assert string is None and not path
                string = []
            elif op == "ET":
                string = None
            elif op == "Tf":
                font = self.fonts[args[0]]
                assert abs(font[0] * args[1] - 1) < 1e-9
            elif op == "Td":
                x, y = args
            elif op == "BDC":
                assert args[0] == "Span" and meaning is None
                meaning = args[1]["ActualText"]
                assert meaning[:2] == b"\xFE\xFF"
                meaning = meaning[2:].decode("utf-16-be")
            elif op == "EMC":
                meaning = None
            elif op == "Tj":
                assert string is not None
                for code in args[0]:
                    dots, width, c = font[1][code]
                    areas[-1].black |= {(x + i, high - y + j)
                                        for i, j in dots}
                    areas[-1].letters.append((x, high - y, width,
                                              meaning or c))
                    x += width
            else:
                raise AssertionError(f"unknown operator {op}")
        assert not open_ and not stack and set(pictures) == used
        assert 1 <= len(areas) <= 2
        return areas[0], areas[1] if len(areas) == 2 else None

    def links(self, i, area):
        """Their addresses, and where they are in the area, in dots."""
        left, bottom, scale, high = area.at
        out = []
        for ref in self.pages[i]["Annots"]:
            link = self[ref]
            assert link["Type"] == "Annot" and link["Subtype"] == "Link"
            assert link["Border"] == [0, 0, 0] and link["A"]["S"] == "URI"
            x0, y0, x1, y1 = link["Rect"]
            assert 0 <= x0 < x1 <= SHEET[0] and 0 <= y0 < y1 <= SHEET[1]
            out.append((link["A"]["URI"].decode("ascii"), *(
                round(v) for v in ((x0 - left) / scale,
                                   high - (y1 - bottom) / scale,
                                   (x1 - x0) / scale, (y1 - y0) / scale))))
        return out
