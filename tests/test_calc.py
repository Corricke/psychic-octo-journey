"""calc, compared with Python wherever possible."""

import ast
import math
import random
import re
import warnings
from fractions import Fraction

from octo import PROMPT, VM
from test_tools import CTRL_D, vm_with


def test_expressions(image):
    with VM(image) as v:
        for text, want in (
                ("2*(3+4.5)^2", "112.5"), ("0.1+0.2", "0.3"), ("1/3",
                "0.333333333333333"), ("-2^2", "-4"), ("2^-1", "0.5"),
                ("2^3^2", "512"), ("-2^-2", "-0.25"), ("2--3", "5"),
                ("7-2-1", "4"), ("16/4/2", "2"), ("7 % 4 * 2", "6"),
                ("-7 % 3", "-1"), ("5.5%2", "1.5"), ("1+2*3", "7"),
                ("2^53", "9007199254740992"), ("-2^53+1",
                "-9007199254740991"), ("2^60", "1.15292150460685e+18"),
                ("10^15", "1000000000000000"), ("3^33", "5559060566555523"),
                ("0x1f + 0XfF", "286"), ("0x20000000000003-2^53",
                "4"), ("0xffffffffffffffff",
                "1.84467440737096e+19"),
                # A bit more than the middle between two doubles.
                ("0x20000000000001000001 - 2^77", "33554432"),
                ("0x20000000000001000000 - 2^77", "0"),
                ("0x1e+2", "32"), ("1e-3", "0.001"),
                ("1.5E3", "1500"), (".5 + 5.", "5.5"), ("1e-400", "0"),
                ("0*-1", "0"), ("pi", "3.14159265358979"),
                ("e", "2.71828182845905"), ("ans", "0"),
                ("sqrt(2)", "1.4142135623731"), ("abs(-3)", "3"),
                ("floor(-1.5)", "-2"), ("ceil(-1.5)", "-1"), ("exp(1)-e", "0"),
                ("ln(e^2)", "2"), ("log(1000)", "3"), ("log2(8)", "3"),
                ("sin(pi/6)", "0.5"), ("cos(0)", "1"), ("tan(pi/4)", "1"),
                ("asin(1)*2-pi", "0"), ("acos(-1)-pi", "0"),
                ("atan(1)*4-pi", "0"), ("atan2(1, -1)*4/pi", "3"),
                ("sin(1e22)", "-0.852200849767189"),
                ("'1 + 2' * \"(3 - 1)\"", "5"), ("'2 * 3'", "6")):
            assert v.cmd("calc " + text) == want + "\n", text


def test_errors(image):
    """What is wrong, and where. The output can go somewhere else."""
    long = "1+" * 60
    with VM(image) as v:
        for text, column, why in (
                ("2*(3+4", 6, "missing )"), ("2*3)", 3, "missing ("),
                ("1+foo*2", 2, "unknown name foo"),
                ("sin(1/0)", 5, "division by zero"),
                ("5 % (1-1)", 2, "division by zero"),
                ("0^-1", 1, "division by zero"),
                ("2*", 2, "something is missing here"),
                ("(1+)", 3, "expected a number"),
                ("1..2", 2, "expected an operator"),
                ("2 3", 2, "expected an operator"),
                ("2pi", 1, "expected an operator"),
                ("0x", 1, "expected an operator"),
                ("1 $ 2", 2, "expected an operator"),
                (".", 0, "expected a number"),
                ("1+1e999", 2, "this number is too big"),
                ("0x" + "f" * 40 + "^9", 42, "the result is too big"),
                ("2*10^400", 4, "the result is too big"),
                ("1e308*10", 5, "the result is too big"),
                ("1+exp(1000)", 2, "the result is too big"),
                ("1-sqrt(1-3)", 2, "sqrt is not defined for -2"),
                ("ln(0)", 0, "ln is not defined for 0"),
                ("asin(1.5)", 0, "asin is not defined for 1.5"),
                ("(-8)^(1/3)", 4, "not a real number"),
                ("sqrt 2", 5, "missing ("), ("atan2(1)", 7, "missing ,"),
                ("sin(1, 2)", 5, "missing )"),
                ("abcdefghijklmnop", 0, "this name is too long"),
                ("abcdefghijklmno", 0, "unknown name abcdefghijklmno"),
                ("pi = 3", 0, "pi can't be changed"),
                ("sqrt = 3", 0, "sqrt can't be changed"),
                ("atan2 = 3", 0, "atan2 can't be changed"),
                ("x =", 3, "something is missing here"),
                ("x = x", 4, "unknown name x")):
            want = f"{text}\n{' ' * column}^ {why}\nexit code 1\n"
            assert v.cmd("calc " + text) == want, text
            assert v.cmd(f"calc {text} > out.txt") == want, text
            assert "out.txt" not in v.cmd("ls"), text   # nothing to save
        # The part of a long line where it is.
        assert v.cmd("calc " + long) == \
            f"{long[70:]}\n{' ' * 50}^ something is missing here\n" \
            "exit code 1\n"


def test_at_the_console(image):
    with VM(image) as v:
        v.send("calc\r")
        v.expect("an empty line ends it.\r\n> ")
        for line, want in (
                ("1+1", "2"), ("ans*2", "4"), ("ans*2", "8"), ("x = 3", "3"),
                ("y_1=x^2+1", "10"), ("x = x*2", "6"), ("x+y_1", "16"),
                ("1/0", "   ^ division by zero"), ("ans", "16"),
                ("z = 1/0", "       ^ division by zero"),
                ("z", "  ^ unknown name z"), ("X", "  ^ unknown name X")):
            v.send(line + "\r")
            assert v.expect("\n> ") == f"{line}\n{want}\n> ", line
        for line in ("help\r", " help \r"):
            v.send(line)
            assert "ln is base e, log base 10" in v.expect("\n> ")
        # A result never ends up right behind what was typed.
        v.send("1+1" + CTRL_D)
        v.expect("1+1")
        v.send(CTRL_D)
        assert v.expect("> ") == "\n2\n> "
        v.send("   \r")
        v.expect(PROMPT)
        # Ctrl-D ends it too. The prompt doesn't go into the file.
        v.send("calc > out.txt\r")
        v.expect("> ")
        v.expect("\n> ")
        v.send("6*7\r")
        v.expect("\n> ")
        v.send(CTRL_D)
        v.expect(PROMPT)
        assert v.cmd("cat out.txt") == "42\n"


def test_input_from_files_and_pipes(image):
    long = b"1+" * 499 + b"1"           # 999 characters
    data = b"x = 2\r\n\r\n   \n1/0\r\nx^10\nhelp\r\n" + long + b"\n1" + long + \
        b"\n\0 1\0+1\n1\t+ 2\nans*2"
    with vm_with(image, sums_txt=data) as v:
        help = v.cmd("calc help")
        assert "log base 10" in help
        assert v.cmd("calc < sums.txt") == \
            f"2\n1/0\n ^ division by zero\n1024\n{help}500\n" \
            "calc: line too long\n2\n3\n6\nexit code 1\n"
        assert v.cmd("echo 6*7 | calc") == "42\n"
        assert v.cmd("write one.txt 2+2") == "ok\n"
        assert v.cmd("calc < one.txt | wc") == "1 lines, 1 words, 2 bytes\n"


def test_deep_nesting_and_many_names(image):
    """The stack is small. The third line prints an error at the bottom."""
    lines = ["1+1*(" * 49 + "1" + ")" * 49, "1+1*sin(" * 49 + "0" + ")" * 49,
             "1+1*sin(" * 48 + "ln(0)" + ")" * 48, "2^-" * 24 + "1",
             "-" * 49 + "1"]
    too_deep = ["1+1*(" * 50 + "1" + ")" * 50, "(" * 900, "-" * 999,
                "2^" * 499 + "2", "sin(" * 249]
    names = [f"n{i} = {i}" for i in range(98)]
    data = "\n".join(lines + too_deep + names + ["n0 + n96", "n97"])
    with vm_with(image, deep_txt=data.encode()) as v:
        out = v.cmd("calc < deep.txt")
        assert "killed" not in out, out
        assert out.startswith("50\n"), out
        assert out.count("nested too deep") == len(too_deep), out
        assert out.count("ln is not defined for 0") == 1, out
        assert "\n-1\n" in out, out
        assert "too many names" in out and "\n96\n" in out
        assert "unknown name n97" in out


# ---- random input ----------------------------------------------------------

FUNCTIONS = {
    "sqrt": math.sqrt, "abs": abs, "floor": math.floor, "ceil": math.ceil,
    "exp": math.exp, "ln": math.log, "log": math.log10, "log2": math.log2,
    "sin": math.sin, "cos": math.cos, "tan": math.tan, "asin": math.asin,
    "acos": math.acos, "atan": math.atan, "atan2": math.atan2,
}
EXACT = ("sqrt", "abs", "floor", "ceil")
ASSIGNMENT = re.compile(r"\s*([A-Za-z_]\w*)\s*=(.*)")


class Wrong(Exception):
    pass


def as_x87(exact):
    """The FPU rounds a result to 64 bits, and storing it to 53."""
    power = abs(exact.numerator).bit_length() - exact.denominator.bit_length()
    if abs(exact) < Fraction(2)**power:
        power -= 1
    unit = Fraction(2)**(power - 63)
    return float(round(exact / unit) * unit)


class Python:
    """Python's own parser says what a line means. Only the operators have
    other names. nudge changes the results of the functions a little, to see
    how much the last digit of them matters."""

    def __init__(self, nudge):
        self.nudge = nudge
        self.names = {"pi": math.pi, "e": math.e}
        self.rough = set()              # names whose last digit may differ
        self.exact, self.jumps = True, False

    def line(self, text):
        """The result, or None if calc should report an error."""
        self.exact, self.jumps = True, False
        name = ASSIGNMENT.fullmatch(text)
        if name:
            text = name[2]
        try:
            # Things that mean something in Python only.
            if re.search(r"\*\*|,\s*\)", text) or re.search(
                    rf"\b({'|'.join(FUNCTIONS)})\b(?!\s*\()", text):
                raise Wrong
            tree = ast.parse(text.replace("^", "**").strip(), mode="eval")
            value = self.value(tree.body)
            if name and name[1] in ["ans", "pi", "e", *FUNCTIONS]:
                raise Wrong
        except (Wrong, SyntaxError, ValueError, ArithmeticError):
            return None
        return value

    def set(self, name, value, exact=True):
        self.names[name] = value
        self.rough.discard(name)
        if not exact:
            self.rough.add(name)

    def value(self, node):
        match node:
            case ast.Constant(value=int() | float() as x):
                result = float(x)
            case ast.Name(id=name) if name in self.names:
                result = self.names[name]
                self.exact &= name not in self.rough
            case ast.UnaryOp(op=ast.USub(), operand=x):
                result = -self.value(x)
            case ast.UnaryOp(op=ast.UAdd(), operand=x):
                result = self.value(x)
            case ast.BinOp(left=x, op=op, right=y):
                result = self.operator(op, self.value(x), self.value(y))
            case ast.Call(func=ast.Name(id=name), args=args, keywords=[]) \
                    if name in FUNCTIONS and len(args) == 1 + (name == "atan2"):
                result = FUNCTIONS[name](*map(self.value, args))
                if name in ("floor", "ceil"):
                    self.jump()
                if name not in EXACT:
                    result = self.about(result)
            case _:
                raise Wrong
        if not math.isfinite(result):
            raise Wrong
        return float(result)

    def jump(self):
        """Here the last digit can make all the difference."""
        self.jumps |= not self.exact

    def about(self, x):
        self.exact = False
        return math.nextafter(x, self.nudge * math.inf) if self.nudge else x

    def operator(self, op, x, y):
        a, b = Fraction(x), Fraction(y)
        match op:
            case ast.Add():
                return as_x87(a + b) if a + b else x + y
            case ast.Sub():
                return as_x87(a - b) if a - b else x - y
            case ast.Mult():
                return as_x87(a * b) if a * b else x * y
            case ast.Div():
                return as_x87(a / b) if a else x / y
            case ast.Mod():
                self.jump()
                return math.fmod(x, y)
            case ast.Pow():
                return self.about(math.pow(x, y))
        raise Wrong


def random_number(rnd):
    return rnd.choice([
        lambda: str(rnd.randrange(10)), lambda: str(rnd.randrange(1, 10**9)),
        lambda: f"{rnd.randrange(100)}.{rnd.randrange(1000)}",
        lambda: "." + str(rnd.randrange(100)), lambda: f"{rnd.random()}",
        lambda: f"{rnd.randrange(1, 100)}e{rnd.randrange(-30, 30)}",
        lambda: hex(rnd.randrange(2**rnd.randrange(1, 53))),
        lambda: f"{rnd.randrange(1, 10)}.E+{rnd.randrange(9)}"])()


def random_expression(rnd, depth):
    def inner():
        return random_expression(rnd, depth - 1)

    kind = rnd.randrange(12) if depth else rnd.randrange(3)
    if kind < 2:
        return random_number(rnd)
    if kind == 2:
        return rnd.choice(["pi", "e", "ans", "x", "y2"])
    if kind == 3:
        return rnd.choice("--+") + inner()
    if kind == 4:
        return f"({inner()})"
    if kind == 5:
        name = rnd.choice(list(FUNCTIONS))
        more = f", {inner()}" if name == "atan2" else ""
        return f"{name}({inner()}{more})"
    if kind == 6:
        return f"{inner()}^{rnd.choice(['2', '3', '-1', '0.5', inner()])}"
    space = rnd.choice(["", "", " "])
    return f"{inner()}{space}{rnd.choice('+-*/%')}{space}{inner()}"


def random_line(rnd):
    text = random_expression(rnd, rnd.randrange(5))
    if rnd.random() < 0.2:
        text = rnd.choice(["x", "y2", "new", "pi", "sin"]) + " = " + text
    if rnd.random() < 0.3:              # damage it
        at = rnd.randrange(len(text) + 1)
        part = rnd.choice(["", "(", ")", "+", "*", "/", "^", " ", ",", "=",
                           ".", "$", "e", "sin", "1", "x "])
        text = text[:at] + part + text[at + rnd.randrange(3):]
    # Python doesn't like numbers such as 007.
    return re.sub(r"(?<![\w.])0+(?=\d)", "", text) or "0"


def check_random_lines(image, seed, count):
    rnd = random.Random(seed)
    lines = [random_line(rnd) for _ in range(count)]
    lines = [line for line in lines if len(line) < 900 and line.strip()]
    # A number after each line shows whether that had a result or an error.
    marks = [f"{i * 977}.25" for i in range(len(lines))]
    data = "x = 0.75\ny2 = -3\n" + "".join(
        f"{line}\n{mark}\n" for line, mark in zip(lines, marks))
    with vm_with(image, lines_txt=data.encode()) as v:
        errors = v.cmd("calc < lines.txt > out.txt", 60)
        assert "killed" not in errors, errors
        v.poweroff()
        out = v.disk_file("/OUT.TXT").decode().split("\n")[2:-1]

    models = [Python(0), Python(1), Python(-1)]
    for model in models:
        model.names |= {"x": 0.75, "y2": -3.0, "ans": -3.0}
    good, bad = 0, 0
    for line, mark in zip(lines, marks):
        got = out.pop(0)
        if got == mark:
            got = None
        else:
            assert out.pop(0) == mark, line
        values = [model.line(line) for model in models]
        want = values[0]
        exact = models[0].exact
        if values == [None] * 3:
            bad += 1
            assert got is None, (line, got)
        elif None in values or models[0].jumps:
            # Go on with what calc has, as far as it is printed.
            exact = False
            values = [float(got or 0) * (1 + slack)
                      for slack in (0, 1e-14, -1e-14)]
        elif exact:
            good += 1
            if want == 0:
                want = 0.0              # not -0
            whole = want == math.floor(want) and abs(want) <= 2**53
            text = f"{want:.0f}" if whole else f"{want:.15g}"
            assert got == text, (line, got, text)
        else:
            good += 1
            low, high = min(values), max(values)
            slack = 4 * (high - low) + 1e-14 * abs(want)
            assert got is not None and \
                low - slack <= float(got) <= high + slack, (line, got, want)
        name = ASSIGNMENT.fullmatch(line)
        for model, value in zip(models, values):
            if name and got is not None:
                model.set(name[1], value, exact)
            model.set("ans", float(mark))
    return good, bad


def test_random_lines(image):
    with warnings.catch_warnings():
        warnings.simplefilter("ignore")         # from Python's parser
        good, bad = check_random_lines(image, 1, 1500)
    assert good > 500 and bad > 300, (good, bad)
