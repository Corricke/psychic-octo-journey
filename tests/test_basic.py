"""BASIC on the console: `basic file.bas`, and with it the interpreter that the
desktop has as well. Most tests run many small programs in one machine."""

import math
import os
import random
import re
import struct
import tempfile
from contextlib import contextmanager

from octo import PROMPT, VM, utf8
from test_float import NO_FPU
from test_games import heard
from test_make import ROOT
from test_storage import FAULTY, check, dirent_offset, fill, layout
from test_time import speaker
from test_tools import CTRL_C, CTRL_D

BASIC = ROOT / "user" / "basic"


@contextmanager
def with_programs(image, programs, **options):
    """A machine with these programs on its disk: 0.bas, 1.bas and so on."""
    def setup(v):
        with tempfile.TemporaryDirectory(prefix="octo-basic-") as d:
            paths = []
            for i, text in enumerate(programs):
                paths.append(os.path.join(d, f"{i}.bas"))
                with open(paths[-1], "wb") as f:
                    f.write(text if isinstance(text, bytes) else text.encode())
            v.mtools("mcopy", *paths, "::")

    with VM(image, setup=setup, **options) as v:
        yield v


def prints(image, cases):
    """Pairs of a program and all that it prints. Whole lines, if the text
    ends with a newline."""
    with with_programs(image, [text for text, _ in cases]) as v:
        for i, (text, want) in enumerate(cases):
            out = v.cmd(f"basic {i}.bas", 60)
            assert out == utf8(want), (text, out, want)


def values(image, pairs):
    """Pairs of an expression and what PRINT writes for it, all in one
    program."""
    text = "\n".join("PRINT " + e for e, _ in pairs)
    with with_programs(image, [text]) as v:
        out = v.cmd("basic 0.bas", 60).split("\n")
    assert len(out) == len(pairs) + 1, out[-3:]
    wrong = [(e, got, want) for (e, want), got in zip(pairs, out)
             if got != utf8(want)]
    assert not wrong, wrong


def number(v):
    """A number as PRINT writes it."""
    if v == math.floor(v) and abs(v) < 1e15:
        return str(int(v))
    text = f"{v:.9g}"
    return re.sub(r"e([+-])0*", lambda m: "e" + m[1].strip("+"), text)


# ---- values ----------------------------------------------------------------

def test_numbers(image):
    values(image, [
        ("0.1 + 0.2", "0.3"), ("1/3", "0.333333333"), ("1e20", "1e20"),
        ("2/3", "0.666666667"), ("1e-5", "1e-5"), ("0.0001", "0.0001"),
        ("-1.5E-7", "-1.5e-7"), ("1e15", "1e15"), ("1e14", "1" + 14 * "0"),
        ("123456789012345", "123456789012345"), (".5", "0.5"), ("5.", "5"),
        ("-0.0", "0"), ("0 * -5", "0"), ("1234567.891", "1234567.89"),
        ("2147483647 + 1", "2147483648"), ("-2147483648 - 1", "-2147483649"),
        ("-2147483648", "-2147483648"), ("-(-2147483647 - 1)", "2147483648"),
        ("65536 * 65536", "4294967296"), ("1e300 * 1e8", "1e308"),
        ("2^31 - 1", "2147483647"), ("2^53", "9.00719925e15"),
        ("0.5 + 0.5", "1"), ("1.5 * 2 = 3", "-1"),
        # Precedence.
        ("1 + 2 * 3", "7"), ("(1 + 2) * 3", "9"), ("-2 ^ 2", "-4"),
        ("2 ^ -1", "0.5"), ("2 ^ 3 ^ 2", "64"), ("-2 ^ -2", "-0.25"),
        ("10 - 3 - 2", "5"), ("100 / 10 / 5", "2"), ("2 * -3 + 1", "-5"),
        ("7 \\ 2 * 2", "1"), ("17 MOD 5 * 2", "7"), ("20 \\ 3 MOD 4", "2"),
        ("1 + 7 MOD 4", "4"), ("--3", "3"), ("+3", "3"), ("5 * NOT 0", "-5"),
        ("NOT 1 = 2", "-1"), ("1 = 2 = 0", "-1"), ("1 < 2 AND 2 < 1", "0"),
        ("1 OR 2 AND 4", "1"), ("1 XOR 1 OR 1", "0"), ("NOT 0 AND 8", "8"),
        ("2 + 3 = 5", "-1"), ("- 5 MOD 3", "-2"),
        # Bits, on 32 of them.
        ("6 AND 3", "2"), ("6 OR 3", "7"), ("6 XOR 3", "5"), ("NOT 5", "-6"),
        ("-1 AND 2147483647", "2147483647"), ("7.9 AND 255", "7"),
        # Divisions.
        ("7 \\ 2", "3"), ("-7 \\ 2", "-3"), ("7 \\ -2", "-3"),
        ("7.5 \\ 2", "3"), ("1e12 \\ 7", "142857142857"),
        ("-7 MOD 3", "-1"), ("7 MOD -3", "1"), ("5.5 MOD 2", "1.5"),
        ("6 / 3", "2"), ("-6 / 4", "-1.5"),
        # Comparisons.
        ("1 <> 1", "0"), ("1 <= 1", "-1"), ("1 >= 2", "0"), ("2 > 1", "-1"),
        ("0.5 < 1", "-1"), ("0.5 >= 0.5", "-1"), ("1 => 1", "-1"),
        ("1 =< 0", "0"), ("1e300 > 1", "-1"), ("-1e300 > 1", "0"),
        ("0.1 + 0.2 = 0.3", "0"),
        # Powers of whole numbers are exact.
        ("10 ^ 2 = 100", "-1"), ("INT(10 ^ 3)", "1000"), ("3 ^ 13", "1594323"),
        ("0 ^ 0", "1"), ("2 ^ 0.5", "1.41421356"), ("(-2) ^ 3", "-8"),
        ("4 ^ -0.5", "0.5"), ("2 ^ 100", "1.2676506e30"),
    ])


def test_functions(image):
    values(image, [
        ("ABS(-3); ABS(2.5)", "32.5"), ("INT(2.7); INT(-2.1)", "2-3"),
        ("INT(1e10 + 0.5); INT(-1e10 - 0.5)", "10000000000-10000000001"),
        ("FIX(2.7); FIX(-2.7); FIX(-1e10 - 0.5)", "2-2-10000000000"),
        ("SGN(-5); SGN(0); SGN(0.1)", "-101"), ("SQR(9); SQR(2)",
                                                "31.41421356"),
        ("SIN(0); COS(0); TAN(0)", "010"), ("SIN(1)", number(math.sin(1))),
        ("COS(2)", number(math.cos(2))), ("TAN(1)", number(math.tan(1))),
        ("ATN(1) * 4", "3.14159265"), ("ATN2(1, -1)", "2.35619449"),
        ("EXP(1)", "2.71828183"), ("LOG(10)", "2.30258509"),
        ("PI; PI()", "3.141592653.14159265"),
        ("MIN(3, 2); MAX(3, 2); MIN(4, 2, 1, 3); MAX(1, 0.5, 7)", "2317"),
        ("ROUND(2.5); ROUND(-2.5); ROUND(2.4)", "3-32"),
        ("ROUND(2.675, 2); ROUND(3.14159, 3)", "2.683.142"),
        ("ROUND(1234.5, -2); ROUND(1e300, 2)", "12001e300"),
        ("LEN(\"\"); LEN(\"abc\"); LEN(\"öäü€\")", "034"),
        ("LEFT$(\"hello\", 2)", "he"), ("LEFT$(\"öäü\", 2)", "öä"),
        ("RIGHT$(\"hello\", 2)", "lo"), ("RIGHT$(\"öäü\", 1)", "ü"),
        ("LEFT$(\"ab\", 9); RIGHT$(\"ab\", 9); LEFT$(\"ab\", -1)", "abab"),
        ("LEFT$(\"ab\", 0) + RIGHT$(\"ab\", 0) + \"|\"", "|"),
        ("MID$(\"hello\", 2); MID$(\"hello\", 2, 3)", "elloell"),
        ("MID$(\"wörld\", 2, 1); MID$(\"wörld\", 3)", "örld"),
        ("MID$(\"abc\", 4) + MID$(\"abc\", 9, 2) + \"|\"", "|"),
        ("MID$(\"abc\", 2, 1e9); MID$(\"abc\", 2.9, 1.9)", "bcb"),
        ("CHR$(65); CHR$(233); CHR$(8364)", "Aé€"),
        ("ASC(\"A\"); ASC(\"é\"); ASC(\"€uro\"); ASC(\"\")", "6523383640"),
        ("STR$(1.5) + \"x\"; STR$(-3)", "1.5x-3"),
        ("VAL(\"12\") + 1; VAL(\" -1.5e2 \"); VAL(\"7x\"); VAL(\"x\")",
         "13-15070"),
        ("UPPER$(\"Straße é 1\"); LOWER$(\"ÄBC Ω\")", "STRAßE É 1äbc ω"),
        ("INSTR(\"hello\", \"l\"); INSTR(4, \"hello\", \"l\")", "34"),
        ("INSTR(5, \"hello\", \"l\"); INSTR(\"hello\", \"\")", "01"),
        ("INSTR(\"wörld\", \"l\"); INSTR(3, \"öäöä\", \"ä\")", "44"),
        ("INSTR(\"\", \"a\"); INSTR(9, \"abc\", \"a\")", "00"),
        ("STRING$(3, \"ab\"); STRING$(2, 42); STRING$(0, \"x\")",
         "ababab**"),
        ("\"[\" + SPACE$(3) + \"]\"", "[   ]"),
        ("\"He said \"\"hi\"\"\"", 'He said "hi"'),
        ("\"a\" + \"b\" + \"\" + \"c\"", "abc"),
        ("\"a\" < \"b\"; \"a\" < \"ab\"; \"B\" < \"a\"; \"z\" < \"é\"",
         "-1-1-1-1"),
        ("\"a\" = \"a\"; \"a\" <> \"a\"; \"b\" >= \"a\"; \"\" > \"\"",
         "-10-10"),
        ("(\"a\" = \"a\") + 5", "4"),
        ("LEN(STRING$(32767, \"x\"))", "32767"),
        ("RND >= 0 AND RND < 1; RND(1) < 1; RND(0) < 1", "-1-1-1"),
        ("RND(2) > 0 AND RND(2) < 3; RND(1e12) = INT(RND(1e12))", "-10"),
        ("TRUE; FALSE; TRUE = (1 = 1); NOT FALSE", "-10-1-1"),
    ])


def random_expression(rnd, depth):
    """Text for BASIC, and the value in Python; ValueError if it has none."""
    if depth == 0 or rnd.random() < 0.1:
        v = rnd.choice((rnd.randrange(20), rnd.randrange(20),
                        rnd.randrange(100000), rnd.randrange(-9, 100) / 8,
                        rnd.randrange(2**31 - 5, 2**31 + 5), 0.1))
        return (f"({v})" if v < 0 else str(v)), float(v)
    a, x = random_expression(rnd, depth - 1)
    b, y = random_expression(rnd, depth - 1)
    op = rnd.choice("+ - * / \\ MOD = <> < > <= >= AND OR XOR".split())
    if op in "/\\MOD" and y == 0:
        raise ValueError
    if op in ("AND", "OR", "XOR"):
        if abs(x) >= 2**31 or abs(y) >= 2**31:
            raise ValueError
        i, k = math.floor(x), math.floor(y)
        v = i & k if op == "AND" else i | k if op == "OR" else i ^ k
    elif op == "\\":
        v = math.trunc(x / y)
    else:
        v = {"+": lambda: x + y, "-": lambda: x - y, "*": lambda: x * y,
             "/": lambda: x / y, "MOD": lambda: math.fmod(x, y),
             "=": lambda: -(x == y), "<>": lambda: -(x != y),
             "<": lambda: -(x < y), ">": lambda: -(x > y),
             "<=": lambda: -(x <= y), ">=": lambda: -(x >= y)}[op]()
    if abs(v) > 1e60:
        raise ValueError
    return f"({a} {op} {b})", float(v)


def test_random_expressions(image):
    """The same as in Python, whether a number is whole or not."""
    rnd, pairs = random.Random(4), []
    while len(pairs) < 700:
        try:
            text, v = random_expression(rnd, rnd.randrange(1, 5))
        except ValueError:
            continue
        pairs.append((text, number(v)))
    values(image, pairs)


# ---- statements ------------------------------------------------------------

def test_statements(image):
    prints(image, [
        ("PRINT 1; 2, 3\nPRINT \"a\"; \"b\";\nPRINT \"c\"\n? \"q\"\nPRINT",
         "12" + 14 * " " + "3\nabc\nq\n\n"),
        ("PRINT TAB(5); \"x\"; TAB(3); \"y\"; TAB(9); 1\nPRINT ,1,",
         "    xy  1\n" + 16 * " " + "1" + 15 * " "),
        # An old way to write it, without the semicolons.
        ("a = 5: PRINT \"a is \"a\" and\"TAB(12)a", "a is 5 and 5\n"),
        ("LET a = 1\nb = a + 1: A$ = \"x\" : PRINT a; B; a$", "12x\n"),
        ("a = 1: b = 2: SWAP a, b: a$ = \"x\": SWAP a$, b$\n"
         "PRINT a; b; \"[\"; a$; \"]\"; b$\nDIM c(3), d$(3): c(1) = 5\n"
         "SWAP c(1), c(a): SWAP b, c(2): d$(3) = \"z\": SWAP d$(3), b$\n"
         "PRINT b; c(1); c(2); b$; d$(3)", "21[]x\n501zx\n"),
        # The index is the one from before, whichever of them comes first.
        ("DIM a(5): a(1) = 3: i = 1: SWAP i, a(i): PRINT i; a(1); a(3)\n"
         "a(3) = 2: SWAP a(i), i: PRINT i; a(3)\n"
         "DIM b$(3): i$ = \"2\": b$(2) = \"x\": SWAP i$, b$(VAL(i$))\n"
         "PRINT i$; b$(2)", "310\n23\nx2\n"),
        # RND(1) is a fraction, as ever, but RND(n) is one of n numbers.
        ("n = 1: PRINT RND(n); RND(2 - n); RND(1) < 1; RND(n - 1) < 1\n"
         "DIM c(9): FOR i = 1 TO 9: c(i) = i: NEXT\n"
         "FOR i = 9 TO 1 STEP -1: SWAP c(i), c(RND(i)): NEXT\n"
         "FOR i = 1 TO 9: n = n * c(i): NEXT: PRINT c(0); n",
         "11-1-1\n0362880\n"),
        # Arrays begin at 0 and are empty; another DIM makes a new one.
        ("DIM a(2), b$(1, 2), c(1, 2, 3)\na(0) = 7: a(2) = 9\n"
         "b$(1, 2) = \"x\": c(1, 2, 3) = 4: c(0, 0, 0) = 1\n"
         "PRINT a(0); a(1); a(2); b$(1, 2); b$(0, 0); c(1, 2, 3); c(0, 2, 3)\n"
         "a = 1.9: PRINT a(a); a(a + 0.1)\nDIM a(1): PRINT a(0)",
         "709x40\n09\n0\n"),
        # Variables and arrays can have the same name.
        ("DIM a(3), a$(3): a = 1: a(1) = 2: a$ = \"3\": a$(1) = \"4\"\n"
         "PRINT a; a(1); a$; a$(1)", "1234\n"),
        ("IF 1 THEN PRINT \"yes\" ELSE PRINT \"no\"\n"
         "IF 0 THEN PRINT \"yes\": PRINT \"too\" ELSE PRINT \"no\": PRINT 2\n"
         "IF 0 THEN PRINT 1 ELSE IF 1 THEN PRINT 2 ELSE PRINT 3\n"
         "IF 1 THEN IF 0 THEN PRINT 4 ELSE PRINT 5\n"
         "IF 0 THEN IF 0 THEN PRINT 6 ELSE PRINT 7 ELSE PRINT 8\n"
         "IF 0.1 THEN PRINT \"not 0\"", "yes\nno\n2\n2\n5\n8\nnot 0\n"),
        ("FOR i = 1 TO 4\nIF i = 1 THEN\nPRINT \"one\"\nELSEIF i = 2 THEN\n"
         "PRINT \"two\"\nELSE IF i = 3 THEN\nPRINT \"three\"\nELSE\n"
         "PRINT \"more\"\nEND IF\nNEXT\nIF i THEN ' a comment\nENDIF",
         "one\ntwo\nthree\nmore\n"),
        ("FOR i = 1 TO 3: PRINT i;: NEXT i: PRINT i\n"
         "FOR i = 3 TO 1 STEP -1: PRINT i;: NEXT: PRINT i\n"
         "FOR i = 1 TO 0: PRINT \"never\": NEXT: PRINT i\n"
         "FOR x = 0 TO 0.3 STEP 0.1: PRINT x; \" \";: NEXT: PRINT\n"
         "FOR x = 1 TO 0.7 STEP -0.1: PRINT x; \" \";: NEXT: PRINT\n"
         "FOR i = 1 TO 2: FOR j = 1 TO 2: PRINT i; j; \" \";: NEXT j, i\n"
         "n = 2: FOR i = 1 TO n: n = 9: PRINT i;: NEXT: PRINT\n"
         "i = 2: FOR i = i TO i + 1: PRINT i;: NEXT: PRINT",
         "1234\n3210\n1\n0 0.1 0.2 0.3 \n1 0.9 0.8 0.7 \n11 12 21 22 12\n"
         "23\n"),
        # Many small steps still come to the end, and large ones not beyond.
        ("FOR x = 0 TO 100 STEP 0.01: l = x: NEXT: PRINT l\n"
         "FOR x = 0 TO 1000 STEP 0.1: l = x: NEXT: PRINT l\n"
         "FOR x = 0 TO 0.999 STEP 0.1: l = x: NEXT: PRINT l\n"
         "FOR x = 0 TO 5999999998 STEP 3e9: PRINT x: NEXT",
         "100\n1000\n0.9\n0\n3000000000\n"),
        # An old way to leave a loop: what comes behind NEXT is for its end.
        ("DIM a(5): a(3) = 1\nFOR i = 1 TO 5: IF a(i) = 0 THEN NEXT: PRINT 9"
         "\nPRINT i", "3\n"),
        ("WHILE i < 3: i = i + 1: WEND: PRINT i\nDO: i = i + 1\nLOOP UNTIL "
         "i > 5: PRINT i\nDO WHILE i > 4: i = i - 1: LOOP: PRINT i\n"
         "DO UNTIL i = 7: i = i + 1: LOOP: PRINT i\nDO: i = i - 1: LOOP WHILE "
         "i > 5: PRINT i\nDO: PRINT \"once\": LOOP WHILE 0",
         "3\n6\n4\n7\n5\nonce\n"),
        ("FOR i = 1 TO 9: IF i = 4 THEN EXIT FOR\nNEXT: PRINT i\n"
         "WHILE 1: DO: i = i + 1: IF i > 6 THEN EXIT WHILE\nLOOP: WEND\n"
         "PRINT i\nDO: FOR j = 1 TO 3: EXIT DO: NEXT: LOOP: PRINT j",
         "4\n7\n1\n"),
        ("GOTO 20\n10 PRINT \"ten\": GOTO done\n20 GOSUB sr: GO SUB sr\n"
         "GO TO 10\nsr: PRINT \"sub\": RETURN\ndone: PRINT \"done\"",
         "sub\nsub\nten\ndone\n"),
        ("FOR i = 0 TO 4: ON i GOSUB a, b, 30: NEXT\nON 2.9 GOTO a, z\n"
         "a: PRINT \"a\";: RETURN\nb: PRINT \"b\";: RETURN\n30 PRINT 3;\n"
         "RETURN\nz: PRINT \"z\"", "ab3z\n"),
        ("READ a, b$, c$, d$, e, f$: PRINT a; b$; c$; d$; e; \"[\"; f$; \"]\""
         "\nDATA 1.5, two words, \"a, b: c\", don't ' this is not in it\n"
         "DATA -7,\nRESTORE more: READ a$: PRINT a$\nRESTORE: READ a$: "
         "PRINT a$\nmore: DATA 99", "1.5two wordsa, b: cdon't-7[]\n99\n1.5\n"),
        ("FOR i = 1 TO 4: READ a$: PRINT \"[\"; a$; \"]\";: NEXT\n"
         "DATA \"say \"\"hi\"\" now\", \"\"\"\", \"\", say \"hi\"\nDATA =, <",
         '[say "hi" now]["][][say "hi"]'),
        ("RANDOMIZE 5: a = RND: b = RND(100): RANDOMIZE 5\n"
         "PRINT a = RND; b = RND(100)\nRANDOMIZE 6: PRINT a = RND",
         "-1-1\n0\n"),
        ("PRINT 1: END\nPRINT 2", "1\n"), ("PRINT 1: STOP: PRINT 2", "1\n"),
        ("REM GOTO : IF \"\nx = 1 ' \"\n' 5\nPRINT x: REM", "1\n"),
        ("t = TIMER: PAUSE 0.05: PRINT TIMER - t >= 0.04; TIMER - t < 60: "
         "PAUSE 0: PAUSE -1", "-1-1\n"),
        # Old programs: words that are one now were names then, and they
        # leave out what they can.
        ("10 PI=3.14159:WIDTH=40:ROUND=1:PEN=2:DIM MAX(3):MAX(1)=7\n"
         "20 IF PI>3 THEN PRINT WIDTH+ROUND;PEN;MAX(1);ROUND(2.5)\n"
         "30 PLAY=1:PRINTPLAY=2:PRINT PLAY;PRINTPLAY", "41273\n12\n"),
        ("PRINT GET: READ GET, SCREEN: PRINT GET; SCREEN: TRUE = 1: "
         "PRINT TRUE\nDATA 7, 8", "0\n78\n1\n"),
        # But a word in an index is no name that gets a value.
        ("DIM a(4, 4): READ a(1, PI): PRINT INT(PI); a(1, 3): DATA 5",
         "35\n"),
        # The lines of other systems, and no newline at the end.
        (b"\xef\xbb\xbfPRINT 1\r\nIF 1 THEN\r\nPRINT 2\r\nEND IF\r\nPRINT 3",
         "1\n2\n3\n"), ("", ""), ("\n\n:\n: :", ""),
        ("loop:\ni = i + 1: IF i < 3 THEN GOTO loop\nPRINT i\ndata:\n"
         "DATA 5\nRESTORE data: READ x: PRINT x", "3\n5\n"),
        ("FOR i = 1 TO 6: PRINT i\nPAUSE 0.01: IF i = 2 THEN END ELSE NEXT",
         "1\n2\n"),
    ])


def test_routines(image):
    prints(image, [
        ("greet \"Ada\", 2: greet(\"Bob\", 1): CALL greet(\"Cy\", 1)\nnone\n"
         "none(): CALL none\nSUB greet(name$, times)\nLOCAL i\n"
         "FOR i = 1 TO times: PRINT \"Hello, \"; name$: NEXT\nEND SUB\n"
         "SUB none\nPRINT \"none\"\nEND SUB\nPRINT i",
         "Hello, Ada\nHello, Ada\nHello, Bob\nHello, Cy\nnone\nnone\nnone\n"
         "0\n"),
        # The bracket is only a part of the first value.
        ("SUB show(a, b): PRINT a; \" \"; b: END SUB\n"
         "show (1 + 2) * 2, 3: show ((1)), 2: show((1), 2)",
         "6 3\n1 2\n1 2\n"),
        ("FUNCTION fact(n)\nIF n < 2 THEN RETURN 1\nRETURN n * fact(n - 1)\n"
         "END FUNCTION\nPRINT fact(5); \" \"; fact(20)", "120 2.43290201e18\n"),
        ("FUNCTION back$(a$)\nIF LEN(a$) < 2 THEN RETURN a$\n"
         "RETURN back$(MID$(a$, 2)) + LEFT$(a$, 1)\nEND FUNCTION\n"
         "PRINT back$(\"héllo wörld\")", "dlröw olléh\n"),
        ("FUNCTION fib(n): IF n < 2 THEN RETURN n\nRETURN fib(n - 1) + "
         "fib(n - 2): END FUNCTION\nPRINT fib(15)", "610\n"),
        ("FUNCTION hanoi(n, a$, b$, c$)\nIF n = 0 THEN RETURN 0\nRETURN "
         "hanoi(n - 1, a$, c$, b$) + 1 + hanoi(n - 1, c$, b$, a$)\n"
         "END FUNCTION\nPRINT hanoi(8, \"A\", \"B\", \"C\")", "255\n"),
        # Parameters and what is LOCAL are its own, all else is everybody's.
        ("a = 1: b = 2: c = 3: t$ = \"t\"\nSUB s(a, t$)\nLOCAL b, u$\n"
         "PRINT a; b; c; t$; u$\na = 9: b = 9: c = 9: t$ = \"9\": u$ = \"9\"\n"
         "IF d = 0 THEN d = 1: s 5, \"x\"\nPRINT a; b; c; t$; u$\nEND SUB\n"
         "s a + 6, t$ + \"!\": PRINT a; b; c; t$; u$",
         "703t!\n509x\n99999\n99999\n129t\n"),
        # A loop in a routine that calls itself.
        ("SUB tree(n)\nLOCAL i\nFOR i = 1 TO n: PRINT n; i; \" \";: tree n - 1"
         ": NEXT\nEND SUB\ntree 3", "31 21 11 22 11 32 21 11 22 11 33 21 11 "
         "22 11 "),
        # Every order of arguments, more than fit into one step, in a tangle.
        ("FUNCTION f(a, b, c, d, e, g, h$, i)\nIF i = 0 THEN RETURN a * "
         "100000 + b * 10000 + c * 1000 + d * 100 + e * 10 + g + LEN(h$)\n"
         "RETURN f(b, a, d, c, g, e, h$ + \"x\", i - 1)\nEND FUNCTION\n"
         "PRINT f(1, 2, 3, 4, 5, 6, \"\", 0); \" \"; f(1, 2, 3, 4, 5, 6, \"\","
         " 1); \" \"; f(1, 2, 3, 4, 5, 6, \"\", 2)", "123456 214366 123458\n"),
        # What an expression has read already stays as it was.
        ("x = 5: PRINT x + bump() * 10 + x\nFUNCTION bump(): x = x + 1: "
         "RETURN x: END FUNCTION", "71\n"),
        ("FUNCTION none(): END FUNCTION\nFUNCTION none$(): END FUNCTION\n"
         "PRINT none(); \"[\"; none$(); \"]\"; none: none: none$",
         "0[]0\n"),
        ("SUB s(n): IF n = 1 THEN EXIT SUB\nPRINT n: IF n = 2 THEN RETURN\n"
         "PRINT \"more\": END SUB\ns 1: s 2: s 3\nFUNCTION f(n)\nIF n THEN "
         "EXIT FUNCTION\nRETURN 7\nEND FUNCTION\nPRINT f(0); f(1)",
         "2\n3\nmore\n70\n"),
        # GOSUB in a routine, also left in the middle.
        ("FUNCTION f(n)\nGOSUB inside: PRINT \"back\"\nn = 1: GOSUB inside\n"
         "inside: IF n THEN RETURN 5\nRETURN\nEND FUNCTION\nPRINT f(0): "
         "PRINT f(0)", "back\n5\nback\n5\n"),
        ("FUNCTION max(a, b)\nIF a > b THEN RETURN a ELSE RETURN b\n"
         "END FUNCTION\nSUB box(width, height): PRINT width * height: END SUB"
         "\nPRINT max(3, 4): box 5, 6", "4\n30\n"),
        ("FUNCTION deep(n): IF n THEN RETURN deep(n - 1) + 1\nEND FUNCTION\n"
         "PRINT deep(9000)", "9000\n"),
    ])


def test_whole_programs(image):
    prints(image, [
        ("' Bubble sort\nDATA 5, 3, 9, 1, 7, -2, 8.5, 0\nDIM a(8)\n"
         "FOR i = 1 TO 8: READ a(i): NEXT\nFOR i = 1 TO 7\n"
         "  FOR j = 1 TO 8 - i\n    IF a(j) > a(j + 1) THEN SWAP a(j), "
         "a(j + 1)\n  NEXT\nNEXT\nFOR i = 1 TO 8: PRINT a(i); \" \";: NEXT",
         "-2 0 1 3 5 7 8.5 9 "),
        ("' Quick sort, which calls itself\nn = 200: DIM a(200)\n"
         "RANDOMIZE 1: FOR i = 1 TO n: a(i) = RND(1000): s = s + a(i): NEXT\n"
         "sort 1, n\nFOR i = 2 TO n: IF a(i) < a(i - 1) THEN PRINT \"wrong\"\n"
         "s = s - a(i): NEXT\nPRINT s = a(1)\nSUB sort(low, high)\n"
         "LOCAL i, j, m\ni = low: j = high: m = a((low + high) \\ 2)\nDO\n"
         "WHILE a(i) < m: i = i + 1: WEND\nWHILE a(j) > m: j = j - 1: WEND\n"
         "IF i <= j THEN SWAP a(i), a(j): i = i + 1: j = j - 1\nLOOP UNTIL i "
         "> j\nIF low < j THEN sort low, j\nIF i < high THEN sort i, high\n"
         "END SUB", "-1\n"),
        ("10 REM SIEVE OF ERATOSTHENES\n20 N=10000:DIM P(10000)\n30 FOR I=2 "
         "TO N\n40 IF P(I)=1 THEN 80\n50 C=C+1\n60 IF I*I>N THEN 80\n"
         "70 FOR J=I*I TO N STEP I:P(J)=1:NEXT J\n80 NEXT I\n90 PRINT C;"
         "\" PRIMES\"", "1229 PRIMES\n"),
        ("10 FOR I=1 TO 4\n20 PRINT TAB(5-I);\n30 FOR J=1 TO 2*I-1:PRINT "
         "\"*\";:NEXT J\n40 PRINT\n50 NEXT I",
         "   *\n  ***\n *****\n*******\n"),
        ("10 REM SINE WAVE\n20 FOR T=0 TO 6 STEP 1\n30 A=INT(26+25*SIN(T))\n"
         "40 PRINT TAB(A);\"*\"\n50 NEXT T",
         "".join(" " * (int(26 + 25 * math.sin(t)) - 1) + "*\n"
                 for t in range(7))),
    ])


OLD = """10 PRINT TAB(33);"GUESS"
20 PRINT TAB(15);"A GAME AS IT WAS PRINTED IN MAGAZINES"
30 PRINT:PRINT
40 PRINT "I'LL THINK OF A NUMBER BETWEEN 1 AND ANY LIMIT YOU WANT."
80 PRINT "WHAT LIMIT DO YOU WANT";
90 INPUT L
110 L1=INT(LOG(L)/LOG(2))+1
120 PRINT "I'M THINKING OF A NUMBER BETWEEN 1 AND ";L
130 G=1: DIM W$(3): FOR I=1 TO 3: READ W$(I): NEXT I
150 M=INT(L*RND(1)+1): IF M<1 OR M>L THEN PRINT "WRONG"
155 M=37
160 INPUT "YOUR GUESS";N
170 IF N>0 THEN 200
180 GOSUB 70: GOTO 160
200 IF N=M THEN 300
210 G=G+1
220 IF N>M THEN 250
230 PRINT "TOO LOW. TRY A BIGGER ANSWER."
240 GOTO 160
250 PRINT "TOO HIGH. TRY A SMALLER ANSWER."
260 GOTO 160
300 PRINT "THAT'S IT! YOU GOT IT IN ";G;" TRIES."
310 ON SGN(G-L1)+2 GOTO 340,350
320 PRINT "YOU SHOULD HAVE BEEN ABLE TO GET IT IN ONLY ";L1: GOTO 360
340 PRINT W$(1);" ";
350 PRINT W$(2)
360 INPUT "AGAIN? ";A$: IF LEFT$(A$,1)="Y" THEN 400
370 END
400 G=1: GOTO 160
70 PRINT "MORE THAN 0, PLEASE.": RETURN
500 DATA "VERY",GOOD!,THE END
"""


def test_an_old_program(image):
    with with_programs(image, [OLD]) as v:
        v.send("basic 0.bas\r")
        v.expect("WHAT LIMIT DO YOU WANT? ")
        v.send("a hundred\r")
        v.expect("This isn't a number. Please try again.\r\n? ")
        v.send("100\r")
        for guess, says in (("50", "TOO HIGH"), ("0", "MORE THAN 0"),
                            ("25", "TOO LOW"), ("37", "IN 3 TRIES")):
            v.expect("YOUR GUESS? ")
            v.send(guess + "\r")
            v.expect(says)
        v.expect("VERY GOOD!\r\nAGAIN? ")
        v.send("YES\r")
        for guess in "36", "38", "37":
            v.expect("YOUR GUESS? ")
            v.send(guess + "\r")
        v.expect("AGAIN? ")
        v.send("NO\r")
        assert "exit code" not in v.expect(PROMPT)


# ---- INPUT and the console -------------------------------------------------

def test_input(image):
    ask = ("INPUT a: PRINT \"<\"; a; \">\"\nINPUT \"Name\"; n$\n"
           "PRINT \"<\"; n$; \">\"\nINPUT \"No question mark\", n$\n"
           "INPUT \"Two? \"; b, n$: PRINT b; \"<\"; n$; \">\"\n"
           "DIM q(5), q$(5)\nINPUT \"Name:\"; i, q(i), q$(i), c$\n"
           "PRINT i; q(i); q$(i); c$, \"next\"")
    # What it says without a console, where nobody presses Enter.
    lines = ["x", "", " 1e1 ", "Ada, Lady", "é", "1", "1,2,3", "2, 7, "
             "\"a, b\" , the rest, of it"]
    want = ("? \nThis isn't a number. Please try again.\n"
            "? \nThis isn't a number. Please try again.\n? \n<10>\n"
            "Name? \n<Ada, Lady>\nNo question mark\nTwo? \n"
            "Please type 2 values, with a comma between them.\nTwo? \n"
            "1<2,3>\nName: \n27a, bthe rest, of it" + 11 * " " + "next\n")
    with with_programs(image, [ask, "INPUT a$: PRINT a$: INPUT b$",
                               "INPUT a: PRINT a\n"],
                       args=()) as v:
        v.put("/in.txt", "\n".join(lines).encode())
        assert v.cmd("basic 0.bas < in.txt") == want
        assert v.cmd("echo 5 | basic 2.bas > out.txt") == ""
        assert v.cmd("cat out.txt") == "? \n5\n"
        # The Enter for this one is on the console, and not in the file.
        assert v.cmd("basic 2.bas > out.txt\r6") == "6\n"
        assert v.cmd("cat out.txt") == "? \n6\n"
        # The end of the input.
        assert v.cmd("echo one | basic 1.bas") == \
            "? \none\n? \nLine 1: there is no more to read for this INPUT.\n" \
            "exit code 1\n"
        v.send("basic 2.bas\r")
        v.expect("? ")
        v.send(CTRL_D)
        assert v.expect(PROMPT).startswith(
            "\nLine 1: there is no more to read for this INPUT.\nexit code 1")
        # A line can be corrected, and Ctrl-C ends the program.
        v.send("basic 2.bas\r")
        v.expect("? ")
        v.send("12x\x7f3\r")
        v.expect("\n123\r\n")
        v.expect(PROMPT)
        v.send("basic 2.bas\r")
        v.expect("? ")
        v.send(CTRL_C)
        v.expect("^C\r\n")
        v.expect(PROMPT)


# ---- files -----------------------------------------------------------------

def test_files(image):
    """What is written, and what can be read, each time in the file s."""
    show = "DO UNTIL EOF(1): INPUT #1, a$: PRINT \"<\"; a$; \">\";: LOOP"
    read = "OPEN \"s\" FOR INPUT AS #1\n"
    # A program, what was in the file before, what it prints and what is in
    # the file then.
    cases = [
        ("OPEN \"s\" FOR OUTPUT AS #1\nPRINT #1, \"Ada\"; 5, \"x\"\n"
         "?#1, TAB(5); 1/3; : PRINT #1, 7\nPRINT #1,\nPRINT #1\nCLOSE #1",
         b"old", "", b"Ada5            x\n    0.3333333337\n\n\n"),
        ("n = 4: OPEN \"s\" FOR OUTPUT AS n\nWRITE #n, 5, \"a, \"\"b\"\"\"; "
         "1/3, 0.1, -2.5e-300, \"\"\nWRITE #n: PRINT \"x\", 1", None,
         "x               1\n",
         b'5,"a, ""b""",0.3333333333333333,0.1,-2.5e-300,""\n\n'),
        # The columns of the file and those of the screen.
        ("OPEN \"s\" FOR OUTPUT AS #1: PRINT \"abc\";: PRINT #1, \"x\", 1;: "
         "PRINT \"d\", 2", None, "abcd            2\n",
         b"x               1"),
        # More at the end, and a file that isn't there yet.
        ("OPEN \"s\" FOR APPEND AS #1: PRINT #1, \"b\": CLOSE\n"
         "OPEN \"s\" FOR APPEND AS #2: PRINT #2, \"c\"", b"a\n", "",
         b"a\nb\nc\n"),
        ("OPEN \"s\" FOR APPEND AS #1: CLOSE: PRINT EXISTS(\"s\"): " + read +
         "PRINT EOF(1)", None, "-1\n-1\n", b""),
        # What is still open is saved by the end, and by STOP and END.
        ("OPEN \"s\" FOR OUTPUT AS #1\nPRINT #1, \"x\"\nSUB a: STOP: END SUB\n"
         "a\nPRINT #1, \"y\"", b"old", "", b"x\n"),
        ("FOR i = 1 TO 8: OPEN \"f\" + STR$(i) FOR OUTPUT AS #i: PRINT #i, i: "
         "NEXT\nOPEN \"f8\" FOR INPUT AS #1", None,
         "Line 2: f1 is open already: CLOSE #1 comes first.\nexit code 1\n",
         None),
        ("FOR i = 1 TO 8: OPEN \"f\" + STR$(i) FOR OUTPUT AS #i: PRINT #i, i: "
         "NEXT\nCLOSE 3, #4: CLOSE\nFOR i = 1 TO 8: OPEN \"f\" + STR$(i) FOR "
         "INPUT AS #i: INPUT #i, a: PRINT a;: KILL \"f\" + STR$(i): NEXT\n"
         "PRINT EXISTS(\"f1\"); EOF(#8)", None, "123456780-1\n", None),
        # A mistake leaves the file as it was.
        ("OPEN \"s\" FOR OUTPUT AS #1: PRINT #1, \"x\"\nPRINT 1/0", b"old",
         "Line 2: 1 / 0 has no result.\nexit code 1\n", b"old"),
        # The same program reads it and writes it again, also at once.
        (read + "OPEN \"s\" FOR OUTPUT AS #2\nDO UNTIL EOF(1): INPUT #1, a: "
         "PRINT #2, a * 2: LOOP", b"1\n2\n3", "", b"2\n4\n6\n"),
        # Values end at a comma or with their line, numbers also at a space.
        (read + "DO UNTIL EOF(1): INPUT #1, a: PRINT a; \"|\";: LOOP",
         b"1,2 -3.5e2\r\n\r\n4 , \t\"5\"\n\n  6 7,,8", "1|2|-350|4|5|6|7|0|8|",
         None),
        # An empty one can also be the last in its line.
        (read + "DO UNTIL EOF(1): INPUT #1, a$, a: PRINT a$; a; \"|\";: LOOP",
         b"Ada,\nBob,5\r\nEve, \r\n,\nIan\n\n7", "Ada0|Bob5|Eve0|0|Ian7|",
         None),
        # If EOF says that there is more, there is always one more value.
        (read + "DO UNTIL EOF(1): INPUT #1, a: PRINT a; \"|\";: LOOP",
         b"5\n \n\n", "5|0|", None),
        (read + show, b"5\n \n\n", "<5><><>", None),
        (read + show, b' a b , c\r\n\r\n"x, ""y""" , "two\nlines" z\n""\r\n"d"',
         '<a b ><c><><x, "y"><two\nlines><z><><d>', None),
        # A quotation mark that is missing ends with its line.
        (read + show, b'a, "no ""end"", b\r\nc\n', '<a><no "end", b><c>', None),
        # A mark that some systems write in front of a text.
        (read + show, "\ufefföl\n".encode(), "<öl>", None),
        (read + "INPUT #1, n, a$, b: PRINT n; a$; b", b"5 Ada, 7\n", "5Ada7\n",
         None),
        # Whole lines, with all that is in them.
        (read + "DO UNTIL EOF(1): LINE INPUT #1, a$: PRINT \"<\"; a$; \">\";: "
         "LOOP", b' "a", b \r\n\n\tc\rd\ne', '< "a", b ><><\tc\rd><e>', None),
        ("LINE INPUT \"Text? \"; a$: PRINT \"<\"; a$; \">\"\nLINE INPUT a$: "
         "PRINT \"<\"; a$; \">\"\nLINE INPUT \"No mark\", a$: PRINT a$", None,
         "Text? \n<  a, \"b\" >\n? \n<>\nNo mark\nx\n", None),
        # In a FUNCTION for one file another is written, and the number of the
        # first can change.
        ("n = 1: OPEN \"s\" FOR OUTPUT AS #1: OPEN \"t\" FOR OUTPUT AS #2\n"
         "PRINT #n, f(1); \"a\"; f(2)\nWRITE #n - 1, f(3)\nCLOSE\n"
         "OPEN \"t\" FOR INPUT AS #2: LINE INPUT #2, a$: PRINT a$: KILL \"t\"\n"
         "FUNCTION f(x): PRINT \"f\";: PRINT #2, x;: n = 2: RETURN x * 2\n"
         "END FUNCTION", None, "fff123\n", b"2a4\n6\n"),
        # Names with small and capital letters lead to the same file.
        ("PRINT EXISTS(\"S\"); EXISTS(\"./s\"); EXISTS(\"t\"); EXISTS(\"\")\n"
         "KILL \"S\": PRINT EXISTS(\"s\")", b"x", "-1-100\n0\n", None),
    ]

    def setup(v):               # a directory for each of them
        v.put("/in.txt", b'  a, "b" \n\nx\n')
        for i, (text, before, _, _) in enumerate(cases):
            v.mtools("mmd", f"::/{i}")
            v.put(f"/{i}/p.bas", text.encode())
            if before is not None:
                v.put(f"/{i}/s", before)

    with VM(image, setup=setup) as v:
        for i, (text, _, says, _) in enumerate(cases):
            v.cmd(f"cd /{i}")
            asks = " < /in.txt" if "LINE INPUT a$" in text else ""
            out = v.cmd("basic p.bas" + asks, 30)
            assert out == utf8(says).replace("\r", ""), (text, out, says)
        check(v)
        for i, (text, _, _, after) in enumerate(cases):
            if after is not None:
                assert v.disk_file(f"/{i}/s") == after, text


def test_what_is_written_can_be_read(image):
    """INPUT # gets exactly what WRITE # was given."""
    rnd = random.Random(3)
    numbers = [struct.unpack("<d", rnd.randbytes(8))[0] for _ in range(300)]
    numbers = [n for n in numbers if math.isfinite(n)] + [
        rnd.random() for _ in range(300)] + [
        rnd.randrange(-10**6, 10**6) / 100 for _ in range(100)] + [
        2**53 + 2.0, 1e15, 1.7976931348623157e308, 5e-324, -2147483649.0]
    parts = ['"', '""', ",", "\n", "\r", "\r\n", " ", "é", "€", "a", "x y",
             "\0", "\t", "'", "#", "0"]
    texts = ["".join(rnd.choice(parts) for _ in range(rnd.randrange(12)))
             for _ in range(300)] + [32767 * '"', 32767 * "x"]
    copy = "OPEN \"{1}.in\" FOR INPUT AS #1\n" \
        "OPEN \"{1}.out\" FOR OUTPUT AS #2\n" \
        "DO UNTIL EOF(1): INPUT #1, a{0}: WRITE #2, a{0}: LOOP\n"
    written = "".join('"' + t.replace('"', '""') + '"\n' for t in texts)

    def setup(v):
        for name, text, contents in (
                ("n", "", "\n".join(map(repr, numbers))), ("t", "$", written)):
            v.put(f"/{name}.in", contents.encode())
            v.put(f"/{name}.bas", copy.format(text, name).encode())

    with VM(image, setup=setup) as v:
        assert v.cmd("basic n.bas", 60) + v.cmd("basic t.bas", 60) == ""
        check(v)
        assert [float(n) for n in v.disk_file("/n.out").split()] == numbers
        assert v.disk_file("/t.out") == written.encode()


def test_words_for_files_as_names(image):
    """In older programs, all these words can be names."""
    prints(image, [
        ("open = 1: close = 2: write = 3: kill = 4: eof = 5: exists = 6\n"
         "output = 7: append = 8: as = 9\nPRINT open; close; write; kill; eof; "
         "exists; output; append; as\nIF eof THEN eof = 0\nIF exists = 6 AND "
         "NOT eof THEN PRINT close * write\nFOR kill = 1 TO 3: write = write + "
         "kill: NEXT kill: PRINT write\nSWAP open, close: READ eof, as\nPRINT "
         "open; close; eof; as\nDATA 8, 9", "123456789\n6\n9\n2189\n"),
        ("open = 1: PRINT \"x\"", "x\n"), ("LET close = 1: PRINT \"x\"", "x\n"),
        ("DIM open(5), close$(3), write(2, 2), eof(9), exists(2)\n"
         "open(1) = 5: close$(2) = \"x\": write(1, 1) = 3: eof(3) = open(1)\n"
         "PRINT open(1); close$(2); write(1, 1); eof(3); exists(1)", "5x350\n"),
        ("open \"x\": close: kill 5: write 1, \"z\"\n"
         "PRINT eof(3); exists(\"a\")\n"
         "CALL open(\"y\"): IF 1 THEN close ELSE kill 3\n"
         "SUB open(a$): PRINT \"open \"; a$: END SUB\n"
         "SUB close: PRINT \"close\": END SUB\nSUB kill(n): PRINT n: END SUB\n"
         "SUB write(a, b$): PRINT a; b$: END SUB\n"
         "FUNCTION eof(n): RETURN n + 1: END FUNCTION\n"
         "FUNCTION exists(a$): RETURN LEN(a$): END FUNCTION",
         "open x\nclose\n5\n1z\n41\nopen y\nclose\n"),
        ("n = 2: GOSUB open: GOSUB close: ON n GOTO kill, write\n"
         "open: PRINT 1: RETURN\nclose: PRINT 2: RETURN\nkill: PRINT 3\n"
         "write: PRINT 4", "1\n2\n4\n"),
        ("GO TO close\nPRINT \"no\"\nclose: PRINT \"yes\"", "yes\n"),
        ("s 1, 2: PRINT open\nSUB s(open, close): LOCAL eof: eof = open + close"
         ": PRINT eof: open = 9: END SUB", "3\n0\n"),
        # A SUB is called, also at the beginning of a line with a : behind it.
        ("write: PRINT 1\nopen: kill: PRINT 2\neof: exists: close: box: "
         "PRINT 3\n" + "".join(
             f"SUB {name}: PRINT \"{name}\";: END SUB\n" for name in (
                 "write", "open", "kill", "eof", "exists", "close", "box")),
         "write1\nopenkill2\neofexistsclosebox3\n"),
        # But this is no label, as nothing leads there.
        ("OPEN \"s\" FOR OUTPUT AS #1: PRINT #1, 5\n"
         "CLOSE: OPEN \"s\" FOR INPUT AS #1\nINPUT #1, a: PRINT a", "5\n"),
    ])


def test_where_files_are(image):
    """A name leads there from the current directory. /bin is safe, whatever way
    leads to it, and so is /startup, which could change /bin."""
    bin_only = "programs in BASIC can't change what is in /bin."
    ways = ["/bin/x", "/BIN/hello.elf", "bin/x", "//bin//x", "./bin/./x",
            "/examples/../bin/x", "examples/../bin/deep/er/x"]
    no_startup = "programs in BASIC can't change /startup."
    startups = ["/startup", "STARTUP", "//bin/../startup"]
    # The kernel says what is wrong, and then the program where.
    refused = [("no/x", "no such directory in the path: /no/x"),
               ("examples", "/examples is a directory"),
               ("old", "/old is read-only"),
               ("C:\\X.TXT", "a name can't contain \"*:<>?\\| or what can't be "
                "typed, or end in a dot or a space: /C:\\X.TXT")]
    save = "OPEN \"{}\" FOR {} AS #1: PRINT #1, \"bad\""
    programs = [
        *(save.format(way, how) for way in ways
          for how in ("OUTPUT", "APPEND")),
        *(save.format(name, how) for name in startups
          for how in ("OUTPUT", "APPEND")),
        *(save.format(name, "OUTPUT") for name, _ in refused),
        "KILL \"startup\"", "KILL \"bin/HELLO.ELF\"", "KILL \"old\"",
        "OPEN \"x\" FOR OUTPUT AS #1: PRINT #1, \"good\"",
        "OPEN \"/bin/hello.elf\" FOR INPUT AS #1: PRINT EOF(1)",
        save.format("startup", "OUTPUT"),
        save.format("/startup.txt", "OUTPUT")]

    def setup(v):
        v.put("/startup", b"# mine\n")
        v.mtools("mmd", "::/bin/deep", "::/bin/deep/er")
        v.put("/old", b"old")
        v.mtools("mattrib", "+r", "::/old")
        for i, text in enumerate(programs):
            v.put(f"/{i}.bas", text.encode())

    with VM(image, setup=setup) as v:
        said = [f"Line 1: {bin_only}\n"] * 2 * len(ways) + \
            [f"Line 1: {no_startup}\n"] * 2 * len(startups) + [
            f"{why}\nLine 1: {name} couldn't be saved.\n"
            for name, why in refused] + [
            f"Line 1: {no_startup}\n", f"Line 1: {bin_only}\n",
            "cannot remove /old: read-only\nLine 1: old couldn't be deleted.\n"]
        for i, want in enumerate(said):
            out = v.cmd(f"basic {i}.bas")
            assert out == utf8(want) + "exit code 1\n", (i, out)
        n = len(said)
        assert v.cmd(f"basic {n + 1}.bas") == "0\n"
        v.cmd("cd bin")
        assert v.cmd(f"basic /{n}.bas") == f"Line 1: {bin_only}\nexit code 1\n"
        v.cmd("cd /examples")
        assert v.cmd(f"basic /{n}.bas") == ""
        assert v.cmd("cat x") == "good\n"
        # In another folder, or with another name, it is a file as any other.
        for i in n + 2, n + 3:
            assert v.cmd(f"basic /{i}.bas") == ""
        assert v.cmd("cat startup") + v.cmd("cat /startup.txt") == "bad\nbad\n"
        assert v.cmd("cat /startup") == "# mine\n"
        assert v.cmd("cat /bin/x") + v.cmd("cat /x") == \
            "no such file or directory: /bin/x\n" \
            "no such file or directory: /x\n"
        assert v.cmd("cat /old") == "old"
        check(v)


def test_strange_ways_into_bin(image):
    """If it can't be found out where a file is, it stays as it is, too. The
    kernel takes paths of up to 765 bytes, so from the longest ones no way
    leads up any more. And a file with a slash behind it is no folder."""
    save = 'OPEN "{}" FOR OUTPUT AS #1'
    ways = ["/bin/deep" + 376 * "/." + end for end in ("/x", "//x", "/./x")]
    programs = [*map(save.format, [*ways, "/bin/hello.elf/"]),
                'KILL "/bin/hello.elf/"']

    def setup(v):
        v.mtools("mmd", "::/bin/deep")
        for i, text in enumerate(programs):
            v.put(f"/{i}.bas", text.encode())

    with VM(image, setup=setup) as v:
        before = v.disk_file("/bin/hello.elf")
        assert "can't change what is in /bin." in v.cmd("basic 0.bas")
        for i in range(1, len(programs)):
            assert re.search(r" couldn't be (saved|deleted)\.\nexit code 1\n$",
                             v.cmd(f"basic {i}.bas")), programs[i]
        assert v.cmd("ls bin/deep") == ".  <DIR>\n..  <DIR>\n"
        check(v)
        assert v.disk_file("/bin/hello.elf") == before


def test_what_is_no_file(image):
    """A folder, or a name that leads nowhere."""
    names = ["no/x", "no/no/x", "/no/../old", "examples", "examples/", ".",
             "examples/..", "old/x", "a?b", "a?b/old", "日本", "old ", "old.",
             "", 800 * "n", 500 * "./" + "old"]
    programs = [
        "\n".join(f'a = EXISTS("{name}"): PRINT "<"; a; ">"'
                  for name in [*names, "old", "OLD", "examples/../OLD"]),
        *(line.format(name) for name in names[:4]
          for line in ('OPEN "{}" FOR INPUT AS #1', 'KILL "{}"'))]
    with with_programs(image, programs) as v:
        v.cmd("write old text")
        assert re.findall("<(.*?)>", v.cmd("basic 0.bas")) == \
            len(names) * ["0"] + 3 * ["-1"]
        for i in range(1, len(programs)):
            assert re.search(r"Line 1: there is no file \S+\. EXISTS\(",
                             v.cmd(f"basic {i}.bas")), programs[i]
        assert v.cmd("cat old") == "text\n"


def test_a_file_that_cant_be_read(image):
    """It isn't one that is missing: a program that only looks whether it is
    there would write a new one in its place."""
    text = (ROOT / "README.md").read_text(encoding="utf-8")
    program = re.search(r"```\n(' How often\?\n.*?)```", text, re.S)[1]

    def faulty(name83, once):
        def setup(v):
            v.mtools("mmd", "::/SAVED")
            v.put("/count.txt", b"41\n")
            v.put("/SAVED/count.txt", b"41\n")
            v.put("/a.bas", program.encode())
            v.put("/b.bas", program.replace("count", "saved/count").encode())
            v.put("/c.bas", b"ON ERROR RESUME NEXT: a$ = \"saved/count.txt\"\n"
                  b"OPEN a$ FOR INPUT AS #1: PRINT ERR\n"
                  b"OPEN a$ FOR OUTPUT AS #1: PRINT ERR; ERROR$")
            _, _, data, cluster_size = layout(v)
            with open(v.img, "rb") as f:
                f.seek(2048 * 512 + dirent_offset(v, name83) + 26)
                cluster, = struct.unpack("<H", f.read(2))
            sector = 2048 + (data + (cluster - 2) * cluster_size) // 512
            with open(v.dir + "/rules", "w") as f:
                f.write(f'[inject-error]\nevent = "read_aio"\nsector = '
                        f'"{sector}"\nerrno = "5"\n' + once)
        return VM(image, setup=setup, drive=FAULTY)

    with faulty(b"COUNT   TXT", 'once = "on"\n') as v:
        for n in 42, 43:
            assert v.cmd("basic a.bas").endswith(
                f"This program has run {n} times.\n")
        check(v)
        assert v.disk_file("/count.txt") == b"43\n"
    for name83, line, name in (
            (b"COUNT   TXT", "basic a.bas", "count.txt"),
            (b"SAVED      ", "basic b.bas", "saved/count.txt")):
        with faulty(name83, "") as v:
            assert v.cmd(line).endswith(
                f"read error\nLine 3: {name} can't be read.\nexit code 1\n")
            if name83 == b"SAVED      ":
                said = re.sub("read error.*\n", "", v.cmd("basic c.bas"))
                assert said == f"71\n71{name} couldn't be saved.\n", said
            v.poweroff()
            assert v.disk_file("/" + name) == b"41\n"


def test_all_of_a_file_or_nothing(image):
    """What was there stays unless all of the new one is on the disk."""
    lines = "FOR i = 1 TO 4000: PRINT #1, \"a line for the disk \"; i: NEXT\n"
    keep = "OPEN \"keep.txt\" FOR {} AS #1\n"
    programs = [
        keep.format("OUTPUT") + lines + "PRINT \"now\": PAUSE 1000",
        keep.format("OUTPUT") + lines + "PRINT \"now\"\nCLOSE\nPRINT 5",
        keep.format("APPEND") + lines + "PRINT \"now\"",
        "OPEN \"big.txt\" FOR INPUT AS #1: PRINT \"read\"",
        "OPEN \"s\" FOR OUTPUT AS #1\nDO: PRINT #1, \"0123456789\": LOOP"]

    def setup(v):
        v.put("/keep.txt", b"old\n")
        v.put("/big.txt", 3000000 * b"x")
        for i, text in enumerate(programs):
            v.put(f"/{i}.bas", text.encode())
        fill(v, 50000)

    with VM(image, setup=setup, args=["-m", "4"]) as v:
        v.send("basic 0.bas\r")
        v.expect("\nnow\r\n", 60)
        v.send(CTRL_C)
        v.expect("^C\r\n")
        v.expect(PROMPT)
        assert v.cmd("cat keep.txt") == "old\n"
        full = "Line 1: {} is too large: there isn't enough memory for it.\n" \
            "exit code 1\n"
        assert v.cmd("basic 3.bas", 60) == full.format("big.txt")
        assert v.cmd("basic 4.bas", 90) == \
            full.format("s").replace("Line 1", "Line 2")
        for i, line in (1, 4), (2, 3):
            assert v.cmd(f"basic {i}.bas", 60) == \
                "now\ndisk full or write error: /keep.txt not saved\n" \
                f"Line {line}: keep.txt couldn't be saved. The disk is full.\n" \
                "exit code 1\n"
            assert v.cmd("cat keep.txt") == "old\n"
        assert v.cmd("cat s") == "no such file or directory: /s\n"
        check(v)


def test_hostile_files(image):
    """Whatever is in a file: a program reads it, or says why not."""
    rnd = random.Random(5)
    bits = [b'"', b'""', b",", b"\n", b"\r\n", b"\r", b" ", b"\0", b"\xff",
            b"5", b"\xc3", b"\xef\xbb\xbf", b"1e999", b"-", b".", b"\x1b[2J",
            b"x"]
    files = [rnd.randbytes(5000), 10000 * b"7", b'"' + 40000 * b"x",
             b'"' + 3000 * b"no end\n", 90000 * b",", 90000 * b"\n",
             90000 * b'"', 40000 * b"1 ", 40000 * b"\0", b"\xef\xbb",
             b"1." + 9990 * b"3" + b"\n" + 330 * b"9", 90000 * b" "]
    files += [b"".join(rnd.choice(bits) for _ in range(400)) for _ in range(8)]
    # With few steps at a time, and not much memory.
    kinds = ["LINE INPUT #1, a$: n = n + LEN(a$)", "INPUT #1, a$: n = n + 1",
             "INPUT #1, a: n = n + 1"]
    programs = [f"OPEN \"f{i}\" FOR INPUT AS #1\n"
                f"DO UNTIL EOF(1): {kind}: LOOP\nPRINT \"all\""
                for i in range(len(files)) for kind in kinds]

    def setup(v):
        for i, contents in enumerate(files):
            v.put(f"/f{i}", contents)
        for i, text in enumerate(programs):
            v.put(f"/{i}.bas", text.encode())

    with VM(image, setup=setup) as v:
        read = 0
        for i, text in enumerate(programs):
            out = v.cmd(f"basic {i}.bas" if i % 2 else
                        f"test/shapes.elf {i}.bas 500 200", 60)
            read += out.endswith("all\n")
            assert out.endswith("all\n") or re.search(
                r"Line [12]: (this INPUT needs a number|a text can't have "
                r"more|f\d+ is too large)", out), (text, out[-300:])
        assert 20 < read < len(programs) - 20, read
        assert "fault" not in v.tail(100000)


KEYS = """PRINT "ready"
DO
  k$ = INKEY$
  IF k$ <> "" THEN PRINT "<"; k$; ">";
LOOP UNTIL k$ = "q"
INPUT "Name? "; n$
PRINT "Hello, "; n$
WHILE INKEY$ <> "x": PAUSE 0.02: WEND
t = TIMER: PAUSE 1: t = TIMER - t
IF t >= 0.99 THEN PRINT "bye" ELSE PRINT "It took"; t
PRINT ASC(INKEY$)
"""


def test_keys(image):
    """INKEY$ doesn't wait, gets every key by its name and goes together with
    INPUT, which has lines with echo."""
    forever = "PRINT \"ready\": k$ = INKEY$\nx: i = i + 1: GOTO x"
    pause = "PRINT \"ready\": k$ = INKEY$: PAUSE 1000000"
    full = "k$ = INKEY$: SOUND 440: PRINT STRING$(32000, \"x\")"
    before = ("PRINT \"ready\": WHILE INKEY$ <> \"a\": WEND\n"
              "PRINT \"a pause\": PAUSE 2: INPUT n$: "
              "PRINT \"<\"; n$; \">\"; INKEY$; \".\"")
    with with_programs(image, [KEYS, forever, pause, full, before]) as v:
        v.send("basic 0.bas\r")
        v.expect("ready\r\n")
        for data, name in (("a", "a"), ("A", "A"), ("\x1b[A", "UP"),
                           ("\x1b[B", "DOWN"), ("\x1b[C", "RIGHT"),
                           ("\x1b[D", "LEFT"), ("\r", "ENTER"), ("\t", "TAB"),
                           ("\x7f", "BACKSPACE"), ("\x1b", "ESC"),
                           ("\x1b[3~", "DELETE"), ("\x1b[H", "HOME"),
                           ("\x1b[F", "END"), ("\x1b[5~", "PAGEUP"),
                           ("\x1b[6~", "PAGEDOWN"), (" ", " "),
                           (utf8("é"), utf8("é")), ("$", "$")):
            v.send(data)
            v.expect(f"<{name}>")
        v.send("q")
        v.expect("<q>Name? ")
        v.send("Ada\r")
        assert v.expect("Hello, Ada\r\n") == "Ada\nHello, Ada\n"
        v.send("x")
        assert v.expect(PROMPT).startswith("bye\n0\n")
        # What was typed before INPUT asks is no part of the answer, whether
        # the program could have seen it already or not.
        v.send("basic 4.bas\r")
        v.expect("ready\r\n")
        v.send("abc")
        v.expect("a pause\r\n")
        v.send("def")
        v.expect("? ")
        v.send("Ada\r")
        v.expect("Ada\r\n<Ada>.\r\n")
        v.expect(PROMPT)
        # Ctrl-C ends a program and the script that it is in, also while it
        # gets the keys one by one.
        for i in 1, 2:
            v.cmd(f"write script basic {i}.bas")
            v.send("do script\r")
            v.expect("ready\r\n")
            v.send(CTRL_C)
            v.expect("^C\r\nscript: stopped at line 1\r\n")
            v.expect(PROMPT)
        # Not if it writes into a pipe, which perhaps nobody reads.
        v.send("basic 3.bas | test/timing.elf s 1000000\r")
        v.wait_for(lambda: speaker(v))
        v.send(CTRL_C)
        v.expect("^C\r\n")
        v.expect(PROMPT)
        # From a file they come one after another.
        v.put("/keys.txt", b"ab\nq")
        out = v.cmd("basic 0.bas < keys.txt")
        assert out.startswith("ready\n<a><b><ENTER><q>Name? \n"
                              "Line 6: there is no more"), out


def test_screen(image):
    text = ("CLS\nLOCATE 3, 10: PRINT \"here\";\nLOCATE 5, 1: PRINT 1, 2\n"
            "LOCATE 7, 5: PRINT TAB(9); \"x\"\nLOCATE 24, 78: PRINT \"abc\";\n"
            "LOCATE 0, 0: PRINT \"top\";\nLOCATE 10, 1\n")
    columns = ("PRINT 1: PRINT 2, 3, 4, 5, STRING$(15, \"a\"), 6\n"
               "PRINT STRING$(84, \"=\"); TAB(10); \"x\": PRINT \"end\"")
    with with_programs(image, [text, "LOCATE 1e9, 1e300: PRINT \"x\";: "
                               "LOCATE -5, 1: CLS: PRINT 5",
                               columns]) as v:
        for _ in range(3):
            v.cmd("echo something that has to go")
        v.cmd("basic 0.bas")
        v.wait_for(lambda: v.screen()[9].startswith("octo:"))
        rows = v.screen()
        assert rows[0] == "top" and rows[1] == "", rows
        assert rows[2] == " " * 9 + "here", rows
        assert rows[4] == "1" + 15 * " " + "2", rows
        assert rows[6] == " " * 8 + "x", rows
        assert rows[23] == " " * 77 + "abc", rows
        v.cmd("basic 1.bas")
        v.wait_for(lambda: v.screen()[0] == "5")
        # A row has five columns, also behind one that is full, and TAB begins
        # to count in the row where the last letter is.
        v.cmd("clear")
        v.cmd("basic 2.bas")
        v.wait_for(lambda: "end" in v.screen())
        rows = v.screen()
        at = rows.index("end")
        assert rows[at - 5:at] == [
            "1", "2" + 15 * " " + "3" + 15 * " " + "4" + 15 * " " + "5" +
            15 * " " + "a" * 15, "6", "=" * 80,
            "====" + 5 * " " + "x"], rows
        # There is no such place in a file.
        assert v.cmd("basic 0.bas > out.txt") == ""
        assert v.cmd("cat out.txt") == ("here1" + 15 * " " + "2\n" + 4 * " " +
                                        "x\nabctop")


def test_time(image):
    clock = ["-rtc", "base=2026-12-30T14:05:09,clock=vm"]
    text = ("PRINT DATE$; \" \"; TIME$\nt = TIMER\nPAUSE 0.3\nPRINT TIMER - t "
            ">= 0.28\nt$ = TIME$: WHILE TIME$ = t$: WEND: PRINT \"goes on\"")
    with with_programs(image, [text], args=clock) as v:
        out = v.cmd("basic 0.bas")
        assert re.fullmatch(r"2026-12-30 14:0[56]:\d\d\n-1\ngoes on\n", out), \
            out


def test_sound(image):
    wav = ("-drive format=raw,file={} -audiodev wav,id=snd,path={dir}/wav "
           "-machine pcspk-audiodev=snd")
    text = ("SOUND 500, 0.3\nPLAY \"T120 O4 L4 C a > c\"\nBEEP\n"
            "SOUND 1500: PAUSE 0.3: SOUND 0\nSOUND 2500: PAUSE 0.3")
    with with_programs(image, [text, "PAUSE 0.3"], drive=wav) as v:
        assert v.cmd("basic 0.bas", 30) == ""
        v.cmd("basic 1.bas")
        # In the background it is silent, but takes the same time.
        v.cmd("basic 0.bas &")
        v.poweroff(30)
        notes = heard(v)
    for want in 500, 262, 440, 523, 800, 1500, 2500:
        assert any(abs(n - want) < want * 0.04 for n in notes), (want, notes)


# ---- with a picture --------------------------------------------------------

def test_pictures(image):
    """What the desktop is told to draw: a program for the tests writes it
    down. No number, however large, may reach it."""
    cases = [
        ("PLOT 1, 2: PLOT 2.5, 2.4: PLOT -1, 5: PLOT 384, 0: PLOT 383, 255",
         ["fillbox 1 2 1 1 color 1 pen 1", "fillbox 3 2 1 1 color 1 pen 1",
          "fillbox 383 255 1 1 color 1 pen 1"]),
        ("COLOR 5: PEN 3: LINE 1, 2, 3, 4: COLOR 0\nBOX 1, 2, 30, 40: PEN 1: "
         "FILLBOX 1, 2, 30, 40",
         ["line 1 2 3 4 color 5 pen 3", "box 1 2 30 40 color 0 pen 3",
          "fillbox 1 2 30 40 color 0 pen 1"]),
        # To the left and up, and nothing at all.
        ("FILLBOX 100, 100, -20, -10: BOX 5, 5, 0, 9: FILLBOX 1, 1, 0.2, 5",
         ["fillbox 80 90 20 10 color 1 pen 1"]),
        ("CIRCLE 100, 90, 20: FILLCIRCLE 100, 90, 0: CIRCLE 1, 1, -5\n"
         "OVAL 10, 20, 30, 40: FILLOVAL 30, 30, -10, -20: OVAL 1, 1, 0, 5",
         ["oval 80 70 41 41 color 1 pen 1",
          "filloval 100 90 1 1 color 1 pen 1",
          "oval 10 20 30 40 color 1 pen 1",
          "filloval 20 10 10 20 color 1 pen 1"]),
        ("PAINT 5, 6: PAINT -1, 5: PAINT 1e300, 5",
         ["paint 5 6 color 1 pen 1"]),
        ("TEXT 5, 6, \"é!\": TEXT 5, 6, \"é!\", 1: TEXT -7, 1000, \"x\", 0\n"
         "TEXT 1, 1, \"\": PICTURE \"tree.bmp\", 7, 8",
         ["text 5 6 [é!] 3 0 color 1 pen 1", "text 5 6 [é!] 3 1 color 1 pen 1",
          "text -7 1000 [x] 1 0 color 1 pen 1",
          "picture 7 8 [tree.bmp] 8 0 color 1 pen 1"]),
        ("PRINT WIDTH; \"x\"; HEIGHT: WINDOW 480, 300: PRINT WIDTH; HEIGHT\n"
         "PLOT 479, 299: PRINT POINT(1, 1); POINT(1, 2); POINT(-1, 0); "
         "POINT(1e300, -1e300); POINT(480, 1)",
         ["384x256", "window 480 300", "480300",
          "fillbox 479 299 1 1 color 1 pen 1", "01000"]),
        ("PRINT MOUSEX; MOUSEY; MOUSEB; MOUSEB", ["102010"]),
        ("FOR i = 1 TO 6: PRINT \"<\"; INKEY$; \">\";: NEXT: PRINT",
         ["<a><><UP><€><ENTER><>"]),
        ("CLS: LOCATE 2, 3: PRINT 1,: PRINT 2: PRINT DATE$, TIME$",
         ["cls", "locate 2 3", "1" + 13 * " " + "2",
          "2026-01-02      03:04:05"]),
        ("SOUND 440, 0.01: BEEP: PLAY \"T255 L64 A P O5 C-\": SOUND 99: "
         "SOUND 0: SOUND 0\nSOUND 50",
         ["tone 440", "tone 0", "tone 800", "tone 0", "tone 440", "tone 0",
          "tone 494", "tone 0", "tone 99", "tone 0", "tone 50", "tone 0"]),
        # A rest is silent, also if a tone was still on.
        ("SOUND 440: PLAY \"T255 L64 P C\"",
         ["tone 440", "tone 0", "tone 262", "tone 0"]),
        # Far out: what can be seen is right, and nothing is too large.
        ("LINE -1e300, 100, 1e300, 100: LINE 1e6, 1e6, -1e6, -1e6\n"
         "LINE 0, -5000, 0, 5000: LINE 2000, 0, 2000, 99",
         ["line -1000 100 1000 100 color 1 pen 1",
          "line 1000 1000 -1000 -1000 color 1 pen 1",
          "line 0 -1000 0 1000 color 1 pen 1"]),
        ("LINE 0, 0, 1e12, 5e11: LINE 5, 5, 5e14, 1e14",
         ["line 0 0 1000 500 color 1 pen 1", "line 5 5 1000 204 color 1 pen 1"
          ]),
        ("FILLBOX -1e300, 10, 2e300, 1e300: BOX -1e9, -1e9, 1e10, 1e10",
         ["fillbox -5000 10 10000 4990 color 1 pen 1",
          "box -5000 -5000 10000 10000 color 1 pen 1"]),
        # These words are names as well, if a program uses them so.
        ("PEN = 2: COLOR = 3: DIM a(COLOR): COLOR PEN: PLOT 1, 1: s 5\n"
         "SUB s(box): box = box + 1: PRINT box: END SUB",
         ["fillbox 1 1 1 1 color 2 pen 1", "6"]),
        ("TEXT \"hello\", 10, 10",
         ["1 Line 1: TEXT is written like this: TEXT x, y, a$, font"]),
        ("PICTURE tree.bmp, 1, 1",
         ["1 Line 1: tree is for a number. For a text, write \"tree\" or "
          "STR$(tree)."]),
        ("COLOR 16", ["1 Line 1: COLOR goes from 0 to 15."]),
        ("PRINT\nPEN 0", ["", "2 Line 2: PEN goes from 1 to 16."]),
        ("TEXT 1, 1, \"\", 2",
         ["1 Line 1: TEXT has only the fonts 0 and 1."]),
        ("WINDOW 63, 64", ["1 Line 1: WINDOW goes from 64, 64 to 480, 300."]),
        ("WINDOW 100, 200", ["window 100 200",
                             "1 Line 1: there is no window of 100 dots."]),
        ("PICTURE \"?\", 1, 1", ["picture 1 1 [?] 1 0 color 1 pen 1",
                                "1 Line 1: there is no such picture."]),
        ("n$ = \"\": PICTURE n$, 1, 1",
         ["1 Line 1: PICTURE needs the name of a file."]),
        ("SOUND 77: PRINT 1/0", ["tone 77", "tone 0",
                                 "1 Line 1: 1 / 0 has no result."]),
    ]
    with with_programs(image, [text for text, _ in cases]) as v:
        for i, (text, want) in enumerate(cases):
            for steps in "", " 1":
                out = v.cmd(f"test/shapes.elf {i}.bas{steps}")
                out = out.removesuffix("exit code 1\n")
                assert out == utf8("\n".join(want) + "\n"), (text, out, want)


def test_large_ovals(image):
    """The desktop gets them as parts of rows, and these must be where the
    dots of such an oval are."""
    text = ("FILLCIRCLE 100, 1000, 900\nPRINT \"next\"\nPEN 3\n"
            "CIRCLE 100, 1000, 900\nPRINT \"next\"\nOVAL -500, 40, 1000, 90\n"
            "PRINT \"next\"\nFILLCIRCLE 1e9, 100, 1e9 - 200\n"
            "CIRCLE 1e300, 1e300, 1e300: CIRCLE 0, 0, 1e300")
    with with_programs(image, [text]) as v:
        parts = v.cmd("test/shapes.elf 0.bas").split("next\n")

    def dots(part):
        found = set()
        for line in part.splitlines():
            x, y, w, h = map(int, re.match(
                r"fillbox (\S+) (\S+) (\S+) (\S+) color 1", line).groups())
            assert h == 1 and 0 <= y < 256 and 0 <= x < x + w <= 384, line
            found |= {(i, y) for i in range(x, x + w)}
        return found

    def oval(x, y, w, h):
        return {(i, k) for i in range(384) for k in range(256)
                if ((i + 0.5 - x - w / 2) * 2 / w) ** 2 +
                ((k + 0.5 - y - h / 2) * 2 / h) ** 2 < 1}

    assert dots(parts[0]) == oval(-800, 100, 1801, 1801)
    for part, (x, y, w, h) in zip(parts[1:3], ((-800, 100, 1801, 1801),
                                               (-500, 40, 1000, 90))):
        ring = oval(x, y, w, h) - oval(x + 3, y + 3, w - 6, h - 6)
        drawn = dots(part)
        # A few more, where it would have gaps, but none too few.
        assert ring <= drawn <= oval(x, y, w, h), len(ring - drawn)
        assert len(drawn - ring) < len(ring) / 4
    assert dots(parts[3]) == {(x, y) for x in range(200, 384)
                              for y in range(256)}


def test_little_memory(image):
    """A program that doesn't get enough says so, wherever that happens."""
    text = (ROOT / "README.md").read_text(encoding="utf-8")
    text = re.search(r"```\n(' Guess a number\n.*?)```", text, re.S)[1]
    text = text.replace('INPUT "Your guess? "; g', "g = g + 1: a$ = a$ + "
                        "STRING$(100, STR$(g)): DIM b(g * 10), b$(g)")
    with with_programs(image, [text]) as v:
        said = set()
        for kb in range(1, 60, 3):
            out = v.cmd(f"test/shapes.elf 0.bas 100 {kb}")
            said.add("there isn't enough memory for" in out)
            assert "That took" in out or "enough memory" in out, out
        assert said == {True, False}


# ---- mistakes --------------------------------------------------------------

MISSING = "something is missing at the end."
TEXT = "a text can't be used as a number: VAL makes a number of it."
NUMBER = "a number can't be used as a text: STR$ makes a text of it."
OVER = "that in line %d is over with its line. For several lines, write " \
       "nothing behind THEN."
SEMICOLON = "; doesn't belong here. Between two statements there is a :, " \
            "and nothing at the end of a line."
QUOTE = "something is missing in front of the '. It begins a comment, and a " \
        'text stands between two ".'
INPUT = 'INPUT is written like this: INPUT "Your name? "; n$'

OPEN = 'OPEN is written like this: OPEN "a.txt" FOR INPUT AS #1'
WAYS = 'OPEN needs FOR INPUT, OUTPUT or APPEND: OPEN "a.txt" FOR INPUT AS #1'
PRINT_FILE = "PRINT # is written like this: PRINT #1, a; b$"
WRITE_FILE = "WRITE is written like this: WRITE #1, a, b$"
INPUT_FILE = "INPUT # is written like this: INPUT #1, a, b$"
LINE_INPUT = 'LINE INPUT is written like this: LINE INPUT "Text? "; a$'
LINE_FILE = "LINE INPUT is written like this: LINE INPUT #1, a$"
NUMBERS = "a file has a number from 1 to 8, not "

ON_ERROR = "ON ERROR is written like this: ON ERROR GOTO 100 or ON ERROR " \
           "RESUME NEXT"
NO_MISTAKE = "there is no mistake for this RESUME. An END in front of the " \
             "handler keeps the program out of it."

MISTAKES = [
    ("PRNIT 5", "PRNIT isn't known."), ("x", "x isn't known."),
    ("PRNIT -5", "PRNIT isn't known."), ("PRNIT #1, 5", "PRNIT isn't known."),
    ("LINEINPUT #n, a$", "LINEINPUT isn't known."),
    ("größe = 3", "ö doesn't belong here."),
    # What other languages have, and what is there instead.
    *((line, f"this BASIC has no {sign}: {instead}.")
      for line, sign, instead in [
          ("x = 1: x += 1", "+=", "a = a + 1 does it"),
          ("x++", "++", "a = a + 1 does it"),
          ("x -= 1", "-=", "a = a - 1 does it"),
          ("x--", "--", "a = a - 1 does it"),
          ("x *= 2", "*=", "a = a * 2 does it"),
          ("x /= 2", "/=", "a = a / 2 does it"),
          ("x == 5", "==", "= does it"),
          ("IF a == 5 THEN PRINT 1", "==", "= does it"),
          ("IF a != 5 THEN PRINT 1", "!=", "<> does it"),
          ("IF a!=5 THEN PRINT 1", "!=", "<> does it"),
          ("IF a && b THEN PRINT 1", "&&", "AND does it"),
          ("IF a&&b THEN PRINT 1", "&&", "AND does it"),
          ("IF a || b THEN PRINT 1", "||", "OR does it"),
          ("IF !a THEN PRINT 1", "!", "NOT does it"),
          ("PRINT 5 % 2", "%", "MOD does it"),
          ("PRINT a%2", "%", "MOD does it"),
          ("PRINT 2 ** 3", "**", "^ does it"),
          ("PRINT 5 // 2", "//", "' begins a comment, and \\ divides"),
          ("// Balls", "//", "' begins a comment, and \\ divides"),
          ("# Balls", "#", "' begins a comment"),
          ("PRINT \"x\" & \"y\"", "&", "+ does it"),
          ("a[1] = 5", "[", "( does it"), ("a = [1, 2]", "[", "( does it"),
          ("COLOUR 3", "COLOUR", "COLOR does it"),
          ("CONTINUE", "CONTINUE", "GOTO does it"),
          # A forgotten $.
          ("a$ = LEFT(b$, 2)", "LEFT", "LEFT$ does it"),
          ("PRINT Chr(65)", "Chr", "CHR$ does it"),
          ("a$ = STR(5)", "STR", "STR$ does it"),
          ("key$ = INKEY", "INKEY", "INKEY$ does it"),
          ("PRINT TIME", "TIME", "TIME$ does it"),
      ]),
    ("PRINT &HFF", "this BASIC has no &H."),
    ("FUNCTION f$(x): END FUNCTION: PRINT f(1)",
     "f( isn't known, but f$( is."),
    ("DIM name$(3): name(1) = \"x\"", "name( isn't known, but name$( is."),
    ("a = 5;", SEMICOLON), ("a = 5; b = 6", SEMICOLON),
    ("a = 3,5", ", doesn't belong here. In a number there is a point: 3.5"),
    ("a = 3, 5", ", doesn't belong here."),
    ("COLOR = 3", "COLOR is written like this: COLOR n"),
    ("PRINT(\"a\", \"b\")", ", doesn't belong here."),
    ("10 CSL: PRINT 1", "Line 1 (10): CSL isn't known."),
    ("LOCATE (5, 5)", "LOCATE is written like this: LOCATE row, column"),
    ("PRINT 1\n\nPRINT 1 +", "Line 3: " + MISSING), ("GOTO", MISSING),
    ("x = : PRINT", "something is missing in front of the :"),
    ("PRINT 1 2", "2 doesn't belong here."),
    ("PRINT )", ") doesn't belong here."),
    ("x = 5 )", ") doesn't belong here."),
    ("x = = 5", "= doesn't belong here."),
    ("PRINT é", "é doesn't belong here."),
    ("x = THEN", "THEN doesn't belong here."),
    ("STOP 5", "5 doesn't belong here."),
    # A text between the wrong quotes is a comment.
    ("name$ = 'Ada'", QUOTE), ("IF INKEY$ = 'q' THEN PRINT\nEND", QUOTE),
    ("x = \nPRINT ' a comment", MISSING),
    ("INPUT \"x\" a", INPUT), ("n$ = INPUT(\"Name? \")", INPUT),
    ("INPUT(\"Name? \")", INPUT),
    ("PRINT (1 + 2", "a ) is missing here."),
    ("DIM a(3): a(1 = 5", "a ) is missing here."),
    ("PRINT \"abc", "the \" at the end of this text is missing."),
    ("PRINT 1e999", "this number is too big."),
    (41 * "a" + " = 1", "a name can't have more than 40 letters."),
    ("LET THEN = 5", "THEN is a word of BASIC and can't be a name."),
    ("SUB next: END SUB", "next is a word of BASIC and can't be a name."),
    ("a% = 5", "a name can't end with %: a%"),
    ("a%=5", "a name can't end with %: a%"),
    ("data = 5", "DATA is a word of BASIC and can't be a name."),
    # Types.
    ("Name = \"x\"", "Name is for a number. The name for a text ends with $: "
     "Name$"),
    ("a$ = 1", NUMBER), ("PRINT LEN(5)", NUMBER),
    ("PRINT 1 - \"a\"", TEXT), ("IF \"a\" THEN PRINT", TEXT),
    ("PRINT SIN(\"a\")", TEXT), ("DIM a(\"x\")", TEXT),
    ("PRINT \"a\" + 1", "a text and a number can't be added: STR$ makes a "
     "text of a number."),
    ("IF a$ > 18 THEN PRINT", "a text and a number can't be compared: VAL "
     "makes a number of a text."),
    # The quotes are missing, or a $.
    *((line, f"{n} is for a number. For a text, write \"{n}\" or STR$({n}).")
      for line, n in [
          ("name$ = Ada", "Ada"), ("IF a$ = y THEN PRINT 1", "y"),
          ("points = 5: a$ = \"You have \" + points", "points"),
          ("PLAY C D E", "C"), ("PRINT LEN(abc)", "abc")]),
    ("name$ = \"Ada\": PRINT \"Hello \" + name",
     "name is for a number, and name$ is for a text."),
    # In a wrong order.
    ("PAUSE \"a\"", "PAUSE is written like this: PAUSE seconds"),
    ("PRINT LEFT$(2, \"abc\")", "LEFT$ is written like this: LEFT$(a$, n)"),
    ("SWAP a, b$", "a text can't be swapped with a number."),
    ("FOR a$ = 1 TO 2", "FOR counts with a variable for a number."),
    # Words with too much or too little.
    ("PRINT SIN 3", "SIN needs a bracket: SIN(x)"),
    ("PRINT SIN()", "something is missing: SIN(x)"),
    ("PRINT LEFT$(\"a\")", "something is missing: LEFT$(a$, n)"),
    ("PRINT ABS(1, 2)", "this is too much for ABS: ABS(x)"),
    ("PRINT 1 + PI(3)", "PI doesn't take any values."),
    ("FOR i = 1 TO 1000000: x = PI(\"a\"): NEXT",
     "PI doesn't take any values."),
    ("CLS 5", "CLS doesn't take any values."),
    ("LOCATE 5", "something is missing: LOCATE row, column"),
    ("SIN(5)", "SIN gives a value: use it in PRINT or behind =."),
    # Blocks.
    ("NEXT", "there is no FOR for this NEXT."),
    ("FOR i = 1 TO 3\nNEXT j", "Line 2: there is no FOR j for this NEXT."),
    ("PRINT\nFOR i = 1 TO 3\nPRINT", "Line 2: this FOR has no NEXT."),
    ("FOR i = 1 TO 2\nFOR j = 1 TO 2\nNEXT i",
     "Line 3: the FOR in line 2 has no NEXT yet."),
    ("FOR i = 1", "there is no TO for this FOR."),
    ("WEND", "there is no WHILE for this WEND."),
    ("WHILE 1", "this WHILE has no WEND."),
    ("LOOP", "there is no DO for this LOOP."), ("DO", "this DO has no LOOP."),
    ("DO\nIF 1 THEN\nLOOP", "Line 3: the IF in line 2 has no END IF yet."),
    ("WHILE a < 3\na = a + 1\nLOOP",
     "Line 3: the WHILE in line 1 ends with WEND, not with LOOP."),
    ("DO WHILE a < 3\na = a + 1\nWEND",
     "Line 3: the DO in line 1 ends with LOOP, not with WEND."),
    ("FOR i = 1 TO 3\nLOOP",
     "Line 2: the FOR in line 1 ends with NEXT, not with LOOP."),
    ("WHILE 1\nELSE\nWEND", "Line 2: there is no IF for this ELSE."),
    ("WHILE 1\nEND WHILE", "Line 2: WHILE ends with WEND."),
    ("DO\nUNTIL a > 5", "Line 2: UNTIL belongs behind DO or LOOP: LOOP UNTIL "
     "a > 5"),
    ("DO\nIF a < 5 THEN LOOP", "Line 2: LOOP can't be behind THEN."),
    ("IF 1 PRINT", "there is no THEN for this IF."),
    ("ELSE", "there is no IF for this ELSE."),
    ("END IF", "there is no IF for this END IF."),
    # One that was meant to go on.
    ("IF a = 5 THEN PRINT 1\nELSE PRINT 2",
     "Line 2: there is no IF for this ELSE: " + OVER % 1),
    ("IF a THEN PRINT 1: PRINT 2: END IF",
     "Line 1: there is no IF for this END IF: " + OVER % 1),
    ("IF a THEN\nIF b THEN PRINT 1\nEND IF\nEND IF",
     "Line 4: there is no IF for this END IF: " + OVER % 2),
    ("IF a THEN\nIF b THEN PRINT 1: END IF\nEND IF",
     "Line 2: there is no IF for this END IF: " + OVER % 2),
    ("ELSEIF 1 THEN", "there is no IF for this ELSEIF."),
    ("IF 1 THEN\nELSE\nELSE\nEND IF",
     "Line 3: the IF in line 1 has an ELSE already."),
    ("IF 1 THEN\nELSE\nELSEIF 1 THEN\nEND IF",
     "Line 3: this ELSEIF comes behind the ELSE of its IF."),
    ("IF 1 THEN FOR i = 1 TO 3\nNEXT",
     "this FOR has no NEXT in the same line."),
    ("EXIT FOR", "this EXIT FOR isn't in a FOR."),
    ("EXIT SUB", "this EXIT SUB isn't in a SUB."),
    # Labels.
    ("GOTO 500", "there is no line with the number 500."),
    ("GOSUB x", "there is no label x."),
    ("GOTO 10.5", "10.5 can't be the number of a line."),
    ("10 PRINT\n10 PRINT", "Line 2 (10): there is a line 10 already, in line "
     "1."), ("x: PRINT\nx: PRINT",
             "Line 2: there is a label x already, in line 1."),
    ("SUB a\nGOTO b\nEND SUB\nb: PRINT",
     "Line 2: this can't lead into a SUB or FUNCTION, or out of one."),
    ("ON 1 PRINT", "ON needs a GOTO or GOSUB: ON n GOTO 100, 200"),
    # Routines.
    ("SUB a\nPRINT", "a has no END SUB."),
    ("SUB a\nSUB b\nEND SUB\nEND SUB", "a has no END SUB."),
    ("END SUB", "there is no SUB for this END SUB."),
    ("SUB a\nEND FUNCTION", "Line 2: a has to end with END SUB."),
    ("SUB a: END SUB\nSUB a: END SUB",
     "Line 2: there is a SUB a already, in line 1."),
    ("SUB a$: END SUB",
     "a SUB gives no value, so its name can't end with $."),
    ("SUB a(x, x): END SUB", "two parameters can't have the same name."),
    ("SUB a(x()): END SUB", "a SUB or FUNCTION can't take a whole array."),
    ("SUB a(x): END SUB: a", "a needs 1 value, not 0."),
    ("SUB a(x, y): END SUB: a 1", "a needs 2 values, not 1."),
    ("SUB a: END SUB: a 1", "a doesn't take any values."),
    ("SUB a(x): END SUB: a \"x\"", TEXT),
    ("SUB a: END SUB: PRINT a", "a is a SUB, which gives no value."),
    ("SUB a: END SUB: a = 5", "a is a SUB and can't have a value."),
    ("FUNCTION f(): END FUNCTION: f = 1",
     "f is a FUNCTION: RETURN gives its value."),
    ("FUNCTION f(x): f(x) = x * 2: END FUNCTION",
     "f is a FUNCTION: RETURN gives its value."),
    ("FUNCTION n(): END FUNCTION\nSUB s(n): PRINT n: END SUB",
     "Line 2: there is a FUNCTION n already, in line 1."),
    ("SUB n: END SUB\nSUB s: LOCAL n: END SUB",
     "Line 2: there is a SUB n already, in line 1."),
    ("FUNCTION f(): RETURN \"a\": END FUNCTION", TEXT),
    ("CALL x", "there is no SUB x."),
    ("RETURN 5", "only a FUNCTION can RETURN a value."),
    ("LOCAL x", "LOCAL can only be in a SUB or FUNCTION."),
    ("SUB a: LOCAL x(5): END SUB", "an array can't be LOCAL."),
    ("SUB a(x): LOCAL x: END SUB", "x belongs to this SUB already."),
    ("SUB a: x = 1: LOCAL x: END SUB",
     "x is used here before it is LOCAL."),
    # Arrays.
    ("DIM a(10)\na(11) = 1", "Line 2: a(11) is outside of the array."),
    ("DIM b$(2, 3)\nPRINT b$(1, -1)",
     "Line 2: b$(1, -1) is outside of the array."),
    ("DIM c(1, 2, 3)\nPRINT c(1, 2, 3.5); c(1, 2, 4)",
     "0\nLine 2: c(1, 2, 4) is outside of the array."),
    ("a(3) = 1", "a( isn't known: there is no DIM and no SUB for it."),
    ("PRINT a(3)",
     "a( isn't known: there is no DIM and no FUNCTION for it."),
    ("READ a(3)", "there is no DIM for a."),
    ("DIM a(3): a(1, 2) = 1", "a has 1 index in its DIM, not 2."),
    ("DIM a", "DIM needs the largest index: DIM a(10)"),
    ("DIM a(1, 2, 3, 4)", "an array can't have more than 3 indexes."),
    ("DIM a(1), a(1, 2)",
     "a has another number of indexes in another DIM."),
    ("SUB a: END SUB: DIM a(1)", "a can't be an array and a SUB or FUNCTION."
     ), ("DIM a(1): SUB a: END SUB", "an array has this name already."),
    ("DIM a(-1)", "-1 can't be the largest index of an array."),
    ("PRINT 1: a(1) = 5: DIM a(3)", "1\nLine 1: the DIM of a has to come "
     "first."), ("DIM a(1e9)", "there isn't enough memory for the array a."),
    # Numbers without a result.
    ("PRINT 1 / 0", "1 / 0 has no result."),
    ("PRINT 5 MOD 0", "5 MOD 0 has no result."),
    ("PRINT 2.5 \\ 0", "2.5 \\ 0 has no result."),
    ("PRINT 0 ^ -1", "0 ^ -1 has no result."),
    ("PRINT (-8) ^ 0.5", "-8 ^ 0.5 has no result."),
    ("x = -8: x = x ^ 0.5", "-8 ^ 0.5 has no result."),
    ("PRINT SQR(-1)", "SQR(-1) has no result."),
    ("PRINT LOG(0)", "LOG(0) has no result."),
    ("PRINT 1e300 * 1e10", "the result is too big."),
    ("PRINT EXP(1000)", "the result is too big."),
    ("PRINT (-10) ^ 401", "the result is too big."),
    ("PRINT 1 AND 1e10",
     "NOT, AND, OR and XOR need numbers below 2147483648."),
    ("PRINT VAL(\"1e999\")", "the number in this text is too big."),
    # Texts.
    ("PRINT MID$(\"abc\", 0)", "MID$ counts the letters from 1, not from 0."),
    ("PRINT INSTR(0, \"a\", \"b\")",
     "INSTR counts the letters from 1, not from 0."),
    ("PRINT CHR$(-1)", "CHR$(-1) isn't a letter."),
    ("PRINT STRING$(32768, \"a\")",
     "a text can't have more than 32767 bytes."),
    ("a$ = STRING$(20000, \"é\")",
     "a text can't have more than 32767 bytes."),
    ("a$ = STRING$(20000, \"a\"): a$ = a$ + a$",
     "a text can't have more than 32767 bytes."),
    # Files.
    ("OPEN", OPEN), ("OPEN #1, \"x\"", OPEN), ("OPEN \"x\"", WAYS),
    ("OPEN \"x\" FOR INPUT", OPEN), ("OPEN \"x\" FOR INPUT #1", OPEN),
    ("OPEN \"x\" FOR INPUT AS", OPEN),
    ("OPEN \"x\" FOR INPUT AS \"y\"", OPEN),
    ("OPEN \"x\" FOR WRITE AS #1", WAYS),
    ("OPEN \"x\" FOR RANDOM AS #1 LEN = 20", WAYS),
    ("OPEN \"x\" AS #1 LEN = 20", WAYS), ("OPEN \"I\", #1, \"x\"", WAYS),
    ("OPEN x FOR INPUT AS #1",
     "x is for a number. For a text, write \"x\" or STR$(x)."),
    *((line, ". doesn't belong here. A text, such as the name of a file, "
       "stands between two \".") for line in (
           "OPEN x.txt FOR INPUT AS #1", "PRINT EXISTS(x.txt)")),
    ("PRINT #", PRINT_FILE), ("PRINT #1 5", PRINT_FILE),
    ("PRINT #\"x\", 5", PRINT_FILE), ("PRINT 5 #1", "# doesn't belong here."),
    ("WRITE 5", WRITE_FILE), ("WRITE #1 5", WRITE_FILE),
    ("WRITE #1, 5 6", "6 doesn't belong here."),
    ("INPUT #1", INPUT_FILE), ("INPUT #1 a", INPUT_FILE),
    ("INPUT 1, a$", INPUT_FILE), ("LINE INPUT \"x\"", LINE_INPUT),
    ("LINE INPUT #1", LINE_FILE), ("LINE INPUT #1, a$, b$",
                                   ", doesn't belong here."),
    *((line, "a is for a number. The name for a text ends with $: a$")
      for line in ("LINE INPUT a", "LINE INPUT #1, a")),
    ("READ #1, a", "READ takes what is in DATA. This reads from a file: "
     "INPUT #1, a, b$"),
    ("CLOSE \"x\"", "CLOSE is written like this: CLOSE #1"),
    ("PRINT EOF", "EOF needs a bracket: EOF(1)"),
    ("PRINT EOF(\"x\")", "EOF is written like this: EOF(1)"),
    ("KILL 5", "KILL is written like this: KILL \"a.txt\""),
    ("OPEN \"x\" FOR OUTPUT AS #0", NUMBERS + "0."),
    ("PRINT #n, 5", NUMBERS + "0."), ("CLOSE 9", NUMBERS + "9."),
    ("PRINT EOF(8.99); EOF(1e9)", "file #8 isn't open."),
    ("PRINT EOF(-1.5)", NUMBERS + "-1.5."),
    ("OPEN n$ FOR OUTPUT AS #1", "the name of this file is empty."),
    *((line, "there is no file gone.txt. EXISTS(\"gone.txt\") tells whether "
       "there is one.") for line in ("OPEN \"gone.txt\" FOR INPUT AS #1",
                                     "KILL \"gone.txt\"")),
    # Of a long name, only the end is said.
    ("OPEN STRING$(47, \"n\") FOR INPUT AS #1",
     f"there is no file {47 * 'n'}. EXISTS(\"{47 * 'n'}\") tells whether there "
     "is one."),
    *((f"OPEN \"{name}\" FOR INPUT AS #1",
       f"there is no file ...{end}. EXISTS(\"...{end}\") tells whether there "
       "is one.") for name, end in (
           (48 * "n", 44 * "n"), (40 * "é" + "xyz.txt", 18 * "é" + "xyz.txt"))),
    *((line, "file #1 isn't open.") for line in (
        "PRINT #1, 5", "WRITE #1, 5", "INPUT #1, a$", "LINE INPUT #1, a$",
        "PRINT EOF(1)")),
    *(("OPEN \"hello.txt\" FOR INPUT AS #2: " + line, "file #2 is open for "
       "INPUT, so nothing can be written to it.") for line in (
           "PRINT #2, 5", "WRITE #2, 5")),
    *((f"OPEN \"x\" FOR {way} AS #3: {line}", f"file #3 is open for {way}, so "
       "nothing can be read from it.") for way, line in (
           ("OUTPUT", "INPUT #3, a"), ("APPEND", "PRINT EOF(3)"))),
    *((f"OPEN \"x\" FOR OUTPUT AS #1\n{line}",
       "Line 2: x is open already: CLOSE #1 comes first.") for line in (
           "OPEN \"X\" FOR INPUT AS #2", "OPEN \"y\" FOR OUTPUT AS #1",
           "KILL \"x\"")),
    ("OPEN \"hello.txt\" FOR INPUT AS #1\nLINE INPUT #1, a$\n"
     "LINE INPUT #1, a$",
     "Line 3: there is no more to read in hello.txt. EOF(1) tells when."),
    ("OPEN \"hello.txt\" FOR INPUT AS #1: INPUT #1, n",
     "this INPUT needs a number, but hello.txt has \"Hello\" here."),
    # What PRINT # has written, and isn't for INPUT #.
    *((f"OPEN \"x\" FOR OUTPUT AS #1: PRINT #1, {what}, 5: CLOSE\n"
       f"OPEN \"x\" FOR INPUT AS #1: INPUT #1, a$, a", f"Line 2: {wrong}. "
       "WRITE # writes values as INPUT # reads them.") for what, wrong in (
           ("\"Ada\"", "x has too few values for this INPUT"),
           ("\"Lovelace, Ada\"",
            "this INPUT needs a number, but x has \"Ada\" here"))),
    *(("a$ = STRING$(30000, \"x\"): OPEN \"x\" FOR OUTPUT AS #1\n"
       "PRINT #1, a$; a$: CLOSE: OPEN \"x\" FOR INPUT AS #1\n"
       f"{line} #1, a$", "Line 3: a text can't have more than 32767 bytes, "
       "but x has a longer one here.") for line in ("INPUT", "LINE INPUT")),
    # The rest.
    ("RETURN", "there is no GOSUB for this RETURN."),
    ("10 GOSUB 10", "Line 1 (10): there are too many GOSUBs without a "
     "RETURN."),
    ("FUNCTION f(n)\nRETURN f(n + 1)\nEND FUNCTION\nPRINT f(1)",
     "Line 2: f calls itself again and again."),
    ("READ a: DATA abc", "this READ needs a number, but the DATA is abc."),
    ("READ a, b\nDATA 5", "there is no more DATA to READ."),
    ("RESTORE 5", "there is no line with the number 5."),
    *((line, ON_ERROR) for line in ("ON ERROR", "ON ERROR GOSUB 10",
                                     "ON ERROR PRINT \"x\"")),
    ("ON ERROR RESUME",
     "ON ERROR is written like this: ON ERROR RESUME NEXT"),
    ("ON ERROR GOTO", MISSING),
    ("ON ERROR GOTO 10", "there is no line with the number 10."),
    ("ON ERROR GOTO 1, 2", ", doesn't belong here."),
    ("ON ERROR GOTO x\nSUB s\nx: PRINT\nEND SUB", "Line 1: this can't lead "
     "into a SUB or FUNCTION, or out of one."),
    ("ERROR", "something is missing: ERROR n"),
    ("ERROR 0", "ERROR goes from 1 to 255."),
    ("ERROR 61", "the disk is full."), ("ERROR 200", "this is ERROR 200."),
    ("RESUME NEXT", NO_MISTAKE), ("RESUME x", "there is no label x."),
    ("ON ERROR GOTO x: ERROR 1\nx: s\nSUB s: RESUME: END SUB",
     "Line 3: RESUME can't be in a SUB or FUNCTION that the handler calls. ON "
     "ERROR works again only after a RESUME."),
    ("SOUND 5, 1", "SOUND goes from 20 to 20000, and 0 is silence."),
    ("PLAY \"C D X\"", "PLAY doesn't know X."),
    ("PLAY \"T9\"", "T in PLAY needs a number from 32 to 255."),
    ("PLAY \"C99\"", "a note in PLAY has a length from 1 to 64."),
    ("PLAY \"O8 >\"", "PLAY has octaves from 1 to 8 only."),
    # What isn't there, on purpose.
    ("PRINT PEEK(5)", "this BASIC has no PEEK."),
    *((f"{word} #1, 5",
       f"this BASIC has no {word} #: INPUT # and WRITE # do it.")
      for word in ("GET", "PUT")),
    ("FIELD #1, 20 AS a$",
     "this BASIC has no FIELD #: INPUT # and WRITE # do it."),
    ("n = FREEFILE",
     "this BASIC has no FREEFILE: a number from 1 to 8 does it."),
    ("PRINT LOF(1)", "this BASIC has no LOF: EOF does it."),
    ("MKDIR \"x\"", "this BASIC has no MKDIR."),
    ("NAME \"a\" AS \"b\"", "this BASIC has no NAME."),
    ("DEF FNA(x) = 2", "this BASIC has no DEF: FUNCTION does it."),
    ("PRINT USING \"##\"; 5", "this BASIC has no USING: ROUND does it."),
    ("PRINT USING a$; 5", "this BASIC has no USING: ROUND does it."),
    ("PRINT SQRT(5)", "this BASIC has no SQRT: SQR does it."),
    # Only with a picture.
    *((line, re.match(r"(?:PRINT )?(\w+)", line)[1] +
       " works only in a window.") for line in (
          "WINDOW 100, 100", "COLOR 1", "PEN 1", "PLOT 1, 1", "LINE 1, 2, 3, 4",
          "BOX 1, 2, 3, 4", "FILLBOX 1, 2, 3, 4", "CIRCLE 1, 2, 3",
          "FILLCIRCLE 1, 2, 3", "OVAL 1, 2, 3, 4", "FILLOVAL 1, 2, 3, 4",
          "PAINT 1, 2", "TEXT 1, 2, \"x\"", "PICTURE \"x.bmp\", 1, 2",
          "PRINT POINT(1, 2)", "PRINT WIDTH", "PRINT HEIGHT", "PRINT MOUSEX",
          "PRINT MOUSEY", "PRINT MOUSEB")),
]


def wanted(what):
    """All that is printed for this mistake."""
    if not re.search(r"^Line \d", what, re.M):
        what = "Line 1: " + what
    return utf8(what) + "\nexit code 1\n"


def test_mistakes(image):
    with with_programs(image, [text for text, _ in MISTAKES]) as v:
        for i, (text, what) in enumerate(MISTAKES):
            out = v.cmd(f"basic {i}.bas", 30)
            assert out == wanted(what), (text, out, what)


def test_all_mistakes_have_been_made(image):
    """Is there a test for every sentence in the source?"""
    source = "".join(p.read_text() for p in sorted(BASIC.glob("*.c")))
    # Those of the picture, of little memory and of things nested too deeply
    # are somewhere else.
    elsewhere = ("goes from", "enough memory", "nested too", "too long",
                 "fonts 0 and 1", "no more to read", "floating-point",
                 "PLAY only knows", "can't be a", "INPUT can't ask",
                 "can't take more than", "PICTURE needs")
    said = "\n".join(what for _, what in MISTAKES)
    for call in re.findall(r"(?:mistake|stop)\((?:c|b), ((?:[^;]|;\s\")+?)\);",
                           source, re.S):
        for text in re.findall(r'"((?:[^"\\]|\\.)*)"', re.sub(
                r'"\s*"', "", call)):
            text = text.replace('\\"', '"').replace("\\\\", "\\")
            text = text.replace("\\n", " ")     # in front of advice
            if len(text) < 12 or any(e in text for e in elsewhere):
                continue
            pattern = re.sub(r"%[sdc]", ".*", re.escape(text).replace(
                r"\%", "%"))
            assert re.search(pattern, said), text


# ---- ON ERROR --------------------------------------------------------------

def test_a_mistake_isnt_the_end(image):
    """ON ERROR GOTO, and all that RESUME can do."""
    prints(image, [
        ("ON ERROR GOTO oops\nPRINT 1 / 0\nPRINT \"next\"\nEND\n"
         "oops:\nPRINT ERR; \" \"; ERL; \" \"; ERROR$\nRESUME NEXT",
         "11 2 1 / 0 has no result.\nnext\n"),
        # The same statement once more, and all of it.
        ("ON ERROR GOTO oops\nDIM a(9)\na(1) = 5: PRINT 1; a(1) / n: PRINT 2\n"
         "END\noops: n = n + 1: PRINT ERR: RESUME", "111\n15\n2\n"),
        ("ON ERROR GOTO oops: PRINT 1 / n: END\noops: n = 4: RESUME 0",
         "0.25\n"),
        # Somewhere else, also out of a loop, and again and again.
        ("ON ERROR GOTO oops\nDO: n = n + 1\nFOR i = 1 TO 3: ERROR 40 + n\n"
         "NEXT: LOOP\nout: PRINT \"out\"; n; i\nIF n < 3 THEN GOTO more\nEND\n"
         "more: n = n + 1: ERROR 99\noops: PRINT ERR; ERROR$\nRESUME out",
         "41this is ERROR 41.\nout11\n99this is ERROR 99.\nout21\n"
         "99this is ERROR 99.\nout31\n"),
        # A GOSUB is still there for its RETURN.
        ("ON ERROR GOTO oops\nGOSUB sr: PRINT \"back\": GOSUB two\n"
         "PRINT \"end\": END\nsr: ERROR 7\nPRINT \"no\"\nbye: RETURN\n"
         "two: x = 1: ERROR 8: PRINT \"never\"\n"
         "oops: IF x THEN RETURN ELSE GOSUB say: RESUME bye\n"
         "say: PRINT ERR: RETURN", "7\nback\nend\n"),
        # Handlers can change, and be switched off.
        ("ON ERROR GOTO a: ERROR 1: ON ERROR GOTO b: ERROR 2\n"
         "ON ERROR GOTO 0: PRINT ERR; ERL; ERROR$: x = 1 / 0\n"
         "a: PRINT \"a\"; ERR: RESUME NEXT\nb: PRINT \"b\"; ERR: RESUME NEXT",
         "a1\nb2\n21this is ERROR 2.\n" +
         wanted("Line 2: 1 / 0 has no result.")),
        # A handler that isn't for this.
        ("10 ON ERROR GOTO 90\n20 PRINT SQR(-4)\n30 END\n"
         "90 IF ERR = 53 THEN RESUME 30\n95 PRINT \"?\": ON ERROR GOTO 0",
         "?\n" + wanted("Line 2 (20): SQR(-4) has no result.")),
        ("ON ERROR GOTO x\nPRINT SQR(-4)\nx: IF ERR = 5 THEN ERROR ERR\n",
         wanted("Line 2: SQR(-4) has no result.")),
        # Outside of one, that is a new mistake with the old sentence.
        ("ON ERROR RESUME NEXT: x = LOG(0): ON ERROR GOTO 0\nIF ERR THEN "
         "ERROR ERR", wanted("Line 2: LOG(0) has no result.")),
        # What goes wrong in a handler ends the program.
        ("ON ERROR GOTO x: ERROR 1\nx: PRINT ERR: PRINT 2 / 0: PRINT 3",
         "1\n" + wanted("Line 2: 2 / 0 has no result. ON ERROR works again "
                        "only after a RESUME.")),
        ("ON ERROR GOTO x\na: n = n + 1: PRINT 1 / (n - 1): PRINT 1 / (n - 2)"
         "\nEND\nx: PRINT ERR: GOTO a",
         "11\n1\n" + wanted("Line 2: 1 / 0 has no result. ON ERROR works again "
                            "only after a RESUME.")),
        # Unless it says itself that it doesn't matter.
        ("ON ERROR GOTO x: ERROR 1: ERROR 2: END\nx: PRINT ERR; ERROR$\n"
         "ON ERROR RESUME NEXT: a = 1 / 0: PRINT ERR: ON ERROR GOTO 0\n"
         "PRINT \"off\": RESUME NEXT",
         "1this is ERROR 1.\n11\noff\n" + wanted("this is ERROR 2.")),
        # The old sentence is only for ERROR ERR, and gone with ERR = 0.
        ("ON ERROR RESUME NEXT: OPEN \"none\" FOR INPUT AS #1\nERROR 53: PRINT "
         "ERROR$: ERR = 0: PRINT \"[\"; ERROR$; \"]\"\nx = 1 / 0: ERROR ERR: "
         "PRINT ERROR$", "there is no such file.\n[]\n1 / 0 has no result.\n"),
        # A program that has run into its handler, also if that would catch it.
        ("ON ERROR GOTO x\nx: PRINT \"[\"; ERROR$; \"]\"\nRESUME",
         "[]\n" + wanted(f"Line 3: {NO_MISTAKE}")),
        # An old one asks for another file, and has a line for the rest.
        ('10 ON ERROR GOTO 1000\n20 READ F$: PRINT "FILE: ";F$\n'
         '30 OPEN F$ FOR INPUT AS #1\n40 IF EOF(1) THEN 70\n'
         '50 LINE INPUT#1,L$:PRINT L$\n60 GOTO 40\n70 CLOSE #1\n'
         '80 PRINT 1/0\n90 END\n100 DATA NONE.TXT,HELLO.TXT\n'
         '1000 IF ERR=53 AND ERL=30 THEN PRINT "NOT FOUND":RESUME 20\n'
         '1010 PRINT "ERROR"ERR"IN"ERL\n1020 ON ERROR GOTO 0',
         "FILE: NONE.TXT\nNOT FOUND\nFILE: HELLO.TXT\n"
         "Hello from the OctoOS filesystem!\nERROR11IN80\n" +
         wanted("Line 8 (80): 1 / 0 has no result.")),
    ])


PHONES = """10 REM PHONE LIST
20 DIM N$(50), P$(50)
30 ON ERROR GOTO 900
40 OPEN "PHONE.DAT" FOR INPUT AS #1
50 FOR I = 1 TO 50
60 INPUT #1, N$(I), P$(I)
70 C = I
80 NEXT I
90 CLOSE #1
100 PRINT "1 ADD  2 LIST  3 SAVE  4 QUIT"
110 INPUT "CHOICE"; K
120 IF K < 1 OR K > 4 THEN ERROR 200
130 ON K GOSUB 200, 300, 400, 500
140 GOTO 100
200 C = C + 1: INPUT "NAME"; N$(C): INPUT "PHONE"; P$(C): RETURN
300 FOR I = 1 TO C: PRINT N$(I), P$(I): NEXT: RETURN
400 OPEN "PHONE.DAT" FOR OUTPUT AS #1
410 FOR I = 1 TO C: WRITE #1, N$(I), P$(I): NEXT
420 CLOSE #1: RETURN
500 END
900 IF ERR = 53 AND ERL = 40 THEN RESUME 100
910 IF ERR = 62 AND ERL = 60 THEN CLOSE #1: RESUME 100
920 IF ERR = 200 THEN PRINT "FROM 1 TO 4, PLEASE": RESUME 100
930 PRINT "ERROR"; ERR; "IN"; ERL: RESUME NEXT
"""


def test_an_old_program_that_handles_mistakes(image):
    with with_programs(image, [PHONES]) as v:
        for known in [], ["Ada", "Bob"]:
            v.send("basic 0.bas\r")
            for line in "7", "1", "Ada", "123", "1", "Bob", "45", "3", "2":
                v.expect("? ")
                v.send(line + "\r")
            said = v.expect("CHOICE? ")
            assert re.findall(r"(\w+) {13}(\d+)", said) == [
                (name, "123" if name == "Ada" else "45")
                for name in known + ["Ada", "Bob"]], said
            v.send("4\r")
            v.expect(PROMPT)
        assert v.cmd("cat phone.dat") == 2 * '"Ada","123"\n"Bob","45"\n'


def test_the_next_statement(image):
    """It is the one that a reader takes for that."""
    prints(image, [
        ("ON ERROR RESUME NEXT\n" + text, want) for text, want in [
            ("PRINT ERR; ERL; \"[\"; ERROR$; \"]\": a = 5: a = 1 / 0: PRINT a; "
             "ERR; ERL; ERROR$", "00[]\n51121 / 0 has no result.\n"),
            ("IF 1 / 0 THEN PRINT 1: PRINT 2 ELSE PRINT 3\nPRINT 4", "4\n"),
            ("IF 1 THEN PRINT 1 / 0: PRINT 2 ELSE PRINT 3\nPRINT 4", "2\n4\n"),
            ("IF 0 THEN PRINT 1 ELSE PRINT 1 / 0: PRINT 3\nPRINT 4", "3\n4\n"),
            ("IF 1 THEN IF 1 / 0 THEN PRINT 1 ELSE PRINT 2 ELSE PRINT 3\n"
             "PRINT 4", "4\n"),
            ("IF 1 / 0 THEN\nPRINT 1\nELSEIF 1 THEN\nPRINT 2\nELSE\nPRINT 3\n"
             "END IF\nPRINT 4", "4\n"),
            ("IF 0 THEN\nPRINT 1\nELSEIF 1 / 0 THEN\nPRINT 2\nELSE\nPRINT 3\n"
             "END IF\nPRINT 4", "4\n"),
            ("IF 0 THEN\nPRINT 1\nELSE IF 1 / 0 THEN\nPRINT 2\nELSE\nPRINT 3\n"
             "END IF: PRINT 4", "4\n"),
            ("IF 1 THEN\nPRINT 1 / 0\nELSE\nPRINT 3\nEND IF: PRINT 4", "4\n"),
            ("i = 7: FOR i = 1 TO 1 / 0: PRINT 1: NEXT: PRINT i", "7\n"),
            ("FOR i = 1 TO 3: PRINT i / (i - 2): PRINT i: NEXT",
             "-1\n1\n2\n3\n3\n"),
            ("FOR i = 1 TO 2: FOR j = 1 TO 1 / 0: PRINT 5: NEXT j, i: PRINT i",
             "3\n"),
            ("FOR i = 1e308 TO 1.5e308 STEP 1e308: PRINT 1: NEXT: PRINT 2",
             "1\n2\n"),
            ("DIM a(2): FOR i = 1 TO 1 / 0: IF a(i) THEN NEXT: PRINT 1\n"
             "PRINT 2", "1\n2\n"),
            ("WHILE 1 / 0: PRINT 1: WEND: PRINT 2", "2\n"),
            ("DO WHILE SQR(-1): PRINT 1: LOOP: PRINT 2", "2\n"),
            ("DO UNTIL n = 1 / 0: PRINT 1: LOOP: PRINT 2", "2\n"),
            ("DO: PRINT 1: LOOP UNTIL n = 1 / 0: PRINT 2", "1\n2\n"),
            ("DO: n = n + 1: IF 1 / 0 THEN EXIT DO\nPRINT n: LOOP UNTIL n = 2",
             "1\n2\n"),
            ("ON 1 / 0 GOTO a, b\nPRINT 1\na: PRINT 2\nb: PRINT 3",
             "1\n2\n3\n"),
            ("GOSUB a: PRINT 1: END\na: x = 1 / 0: PRINT 2: RETURN", "2\n1\n"),
            ("s 1 / 0: PRINT 2\nSUB s(n): PRINT n: END SUB", "2\n"),
            ("RETURN: PRINT 1", "1\n"),
            # With RESUME a condition is looked at once more.
            ("ON ERROR GOTO x: a = 1: IF a = 2 THEN\nPRINT 1\nELSEIF 1 / n = 1 "
             "THEN\nPRINT 2\nEND IF\nWHILE 2 / m > 1: PRINT 3: m = 2: WEND: END"
             "\nx: n = 1: m = 1: RESUME", "2\n3\n"),
        ]])


def test_mistakes_in_routines(image):
    prints(image, [
        # RESUME comes back into it, and the numbers and texts of the
        # expression that waits are still there.
        ("ON ERROR GOTO oops\nPRINT \"a\" + STR$(5 + half(0) * 2) + \"b\"\n"
         "PRINT 1 + half(2): END\noops: x = (3 + 4) * (5 + twice(1))\n"
         "t$ = \"x\" + STR$(x) + \"y\": PRINT t$: RESUME NEXT\n"
         "FUNCTION half(n): LOCAL h: h = 7: h = n / n: PRINT h\nRETURN h\n"
         "END FUNCTION\nFUNCTION twice(n): RETURN 2 * n: END FUNCTION",
         "x49y\n7\na19b\n1\n2\n"),
        # One of its own is over at its end, and the caller's is back.
        ("ON ERROR GOTO a: s: ERROR 2: s: END\na: PRINT \"a\"; ERR: RESUME NEXT"
         "\nSUB s: ERROR 1: ON ERROR GOTO b: ERROR 3: PRINT \"s\": EXIT SUB\n"
         "b: PRINT \"b\"; ERR: RESUME NEXT\nEND SUB",
         "a1\nb3\ns\na2\na1\nb3\ns\n"),
        ("s: PRINT ERR: PRINT 1 / 0\nSUB s: ON ERROR RESUME NEXT: x = SQR(-1)"
         "\nEND SUB", "5\n" + wanted("1 / 0 has no result.")),
        # It holds in what is called from there, too.
        ("a 1\nSUB a(n): LOCAL i: ON ERROR GOTO bad: i = 5: b n + 1: PRINT "
         "\"a\"; n; i: EXIT SUB\nbad: PRINT ERR; n; i: i = 6: RESUME NEXT\n"
         "END SUB\nSUB b(n): ERROR 9: PRINT \"b\"; n: ERROR 8: END SUB",
         "915\nb2\n816\na16\n"),
        # A handler of a routine can leave that, in each way, and all that it
        # has called is over.
        ("FOR i = 1 TO 3: PRINT f$(i) + \"!\": NEXT: PRINT ERR\nPRINT 1 / 0\n"
         "FUNCTION f$(n): LOCAL t$: ON ERROR GOTO bad: t$ = \"t\" + STR$(n)\n"
         "RETURN \"no\" + g$(t$)\nbad: IF n = 1 THEN RETURN t$ + \"r\"\n"
         "IF n = 2 THEN EXIT FUNCTION\nEND FUNCTION\n"
         "FUNCTION g$(t$): LOCAL n: n = 5: RETURN t$ + CHR$(-1): END FUNCTION",
         "t1r!\n!\n!\n5\n" + wanted("Line 2: 1 / 0 has no result.")),
        ("PRINT f(1); f(2)\nFUNCTION f(n): ON ERROR GOTO h: ERROR 1\n"
         "h: GOSUB out\nout: RETURN 2 * n: END FUNCTION", "24\n"),
        # The one outside of all, as old programs have it.
        ("s: s: END\nmain: PRINT ERR: RESUME NEXT\n"
         "SUB s: ON ERROR GOTO main: ERROR 4: PRINT \"s\": END SUB",
         "4\ns\n4\ns\n"),
        # RESUME with a name leaves all that was called from there. What waited
        # in between gets back what it had.
        ("PRINT x$(1, \"one\")\nFUNCTION x$(n, t$): IF n = 1 THEN a\n"
         "IF n = 2 THEN RETURN \"p\" + t$ + bad$(\"q\")\n"
         "RETURN t$ + STR$(n): END FUNCTION\nSUB a: ON ERROR GOTO h\n"
         "PRINT x$(2, \"two\"): EXIT SUB\nh: RESUME out\n"
         "out: PRINT \"out\": END SUB\n"
         "FUNCTION bad$(u$): RETURN \"r\" + u$ + CHR$(-1): END FUNCTION",
         "out\none1\n"),
        ("ON ERROR GOTO oops\nagain: k = k + 1: IF k < 2000 THEN x = r(9)\n"
         "PRINT k: END\noops: RESUME again\nFUNCTION r(n): LOCAL t$\n"
         "t$ = STRING$(99, \"x\"): IF n = 0 THEN RETURN LEN(t$ + CHR$(-1))\n"
         "GOSUB down: RETURN 0\ndown: t$ = t$ + STR$(LEN(t$) + r(n - 1))\n"
         "RETURN: END FUNCTION", "2000\n"),
        # As deep as it can go.
        ("ON ERROR GOTO oops\nPRINT f(1): END\noops: PRINT ERR; ERROR$\n"
         "RESUME out\nout: PRINT g(9000)\nFUNCTION f(n): RETURN f(n + 1)\n"
         "END FUNCTION\nFUNCTION g(n): IF n THEN RETURN g(n - 1) + 1\n"
         "END FUNCTION", "28f calls itself again and again.\n9000\n"),
        # What a handler says about ON ERROR is meant for its own routine, also
        # if one in between has put away the old one.
        ("ON ERROR GOTO a: s: ERROR 2: END\na: PRINT \"a\"; ERR: ON ERROR GOTO "
         "b: RESUME NEXT\nb: PRINT \"b\"; ERR: RESUME NEXT\nSUB s: t: ERROR 1: "
         "PRINT \"s\": END SUB\nSUB t: LOCAL a: ERROR 3: ON ERROR GOTO 0\n"
         "END SUB", "a3\nb1\ns\nb2\n"),
        # And it isn't meant for one that has another one of its own.
        ("s: PRINT \"end\": ERROR 6\nmain: PRINT \"main\"; ERR: ON ERROR GOTO "
         "other: RESUME NEXT\nother: PRINT \"other\"; ERR: RESUME NEXT\n"
         "SUB s: ON ERROR GOTO a: t: ERROR 1: EXIT SUB\n"
         "a: PRINT \"a\"; ERR: RESUME NEXT: END SUB\n"
         "SUB t: ON ERROR GOTO main: u: ERROR 5: END SUB\n"
         "SUB u: LOCAL m: ERROR 3: ON ERROR RESUME NEXT: ERROR 4: END SUB",
         "main3\nother5\na1\nend\n" + wanted("Line 1: the result is too big.")),
        # A handler isn't in the routines that it calls.
        ("ON ERROR GOTO oops: ERROR 1: PRINT 2: END\noops: s: PRINT 1: RESUME "
         "NEXT\nSUB s: ON ERROR RESUME NEXT: ERROR 5: ON ERROR GOTO 0: PRINT "
         "ERR: END SUB", "5\n1\n2\n"),
        ("ON ERROR GOTO oops: ERROR 1\noops: s\nSUB s: RESUME NEXT: END SUB",
         wanted("Line 3: RESUME can't be in a SUB or FUNCTION that the handler "
                "calls. ON ERROR works again only after a RESUME.")),
        ("ON ERROR GOTO oops: s\noops: RETURN\nSUB s: ERROR 1: END SUB",
         wanted("Line 2: there is no GOSUB for this RETURN. ON ERROR works "
                "again only after a RESUME.")),
    ])


def test_half_a_statement(image):
    """What was wrong leaves nothing behind, and what is wrong in a file is
    passed over."""
    prints(image, [
        ("ON ERROR RESUME NEXT\nOPEN \"t\" FOR OUTPUT AS #1\n"
         "PRINT #1, \"a\"; 5, 1 / 0: WRITE #1, \"b\", 1, SQR(-1)\n"
         "PRINT #1, \"c\";: PRINT #1, \"d\", LOG(0): PRINT #1, \"e\"\n"
         "WRITE #1, \"f\", 2: WRITE #1, 1 / 0: CLOSE\nOPEN \"t\" FOR INPUT AS "
         "#1\nDO UNTIL EOF(1): LINE INPUT #1, a$: PRINT a$: LOOP",
         "ce\n\"f\",2\n"),
        ("ON ERROR RESUME NEXT\nDIM b(3): b(2) = 7: a = 1\n"
         "READ a: PRINT a; ERR: READ a: PRINT a: READ c$, a: PRINT c$; a; ERR\n"
         "SWAP a, b(9): SWAP b(2), b(-1): b(4) = 5: PRINT a; b(2)\n"
         "DIM b(1e9): PRINT b(2); ERR: DIM b(-1): PRINT b(2); ERR\n"
         "PRINT VAL(\"1e999\"); \"no\"\nPRINT ERR\nDATA 12x, 3, four",
         "113\n3\nfour34\n37\n77\n79\n6\n"),
        # Also if the handler leaves the statement, and writes itself.
        ("ON ERROR GOTO oops\nOPEN \"t\" FOR OUTPUT AS #1: PRINT #1, \"begin\""
         "\nFOR i = 0 TO 2: PRINT #1, \"share \"; i; \" is \"; share(i)\nagain:\n"
         "NEXT: CLOSE: OPEN \"t\" FOR INPUT AS #1\nDO UNTIL EOF(1): LINE INPUT "
         "#1, a$: PRINT a$: LOOP: END\n"
         "oops: PRINT #1, \"(no share: \"; ERROR$; \")\": RESUME again\n"
         "FUNCTION share(n): RETURN 100 / n: END FUNCTION",
         "begin\n(no share: 100 / 0 has no result.)\nshare 1 is 100\n"
         "share 2 is 50\n"),
        # What others have written stays, whatever happens to the number of the
        # file, and a FUNCTION writes whole lines.
        ("ON ERROR GOTO oops: n = 2: OPEN \"a\" FOR OUTPUT AS #1\n"
         "OPEN \"b\" FOR OUTPUT AS #2: PRINT #1, \"Ada\": PRINT #1, \"Bob\"\n"
         "PRINT #n, \"half of \"; f(0)\nout: PRINT #2, \"x\"; f(2); \"y\"\n"
         "WRITE #2, \"z\", f(3), \"-\": CLOSE\nOPEN \"a\" FOR INPUT AS #1\n"
         "OPEN \"b\" FOR INPUT AS #2: FOR n = 1 TO 2: DO UNTIL EOF(n)\n"
         "LINE INPUT #n, a$: PRINT a$: LOOP: NEXT: END\n"
         "oops: n = 1: RESUME out\nFUNCTION f(k)\n"
         "PRINT #2, \"f\"; k: RETURN 6 / k: END FUNCTION",
         "Ada\nBob\nf0\nf2\nx3y\nf3\n\"z\",2,\"-\"\n"),
        # Very many parts.
        ("ON ERROR RESUME NEXT: a$ = \"abc\": OPEN \"t\" FOR OUTPUT AS #1\n"
         "PRINT #1, " + "a$; 7,; " * 60 + "LEN(a$)\nWRITE #1, " +
         "a$, 7, " * 60 + "8\nCLOSE: OPEN \"t\" FOR INPUT AS #1: LINE INPUT "
         "#1, b$: PRINT LEN(b$); RIGHT$(b$, 17)\nDO UNTIL EOF(1): INPUT #1, a$"
         ": n = n + 1: LOOP: PRINT n; a$", "961abc7            3\n1218\n"),
        ("OPEN \"t\" FOR OUTPUT AS #1: PRINT #1, \"1\": PRINT #1, \"two,2\"\n"
         "PRINT #1, \"3\": CLOSE: ON ERROR RESUME NEXT\nOPEN \"t\" FOR INPUT AS"
         " #1\nDO UNTIL EOF(1): a = 0: INPUT #1, a: PRINT a; ERR: LOOP\n"
         "INPUT #1, a: PRINT ERR", "10\n013\n213\n313\n62\n"),
        # The file isn't open after an OPEN that didn't work, and the name is
        # free.
        ("ON ERROR RESUME NEXT\nOPEN \"none\" FOR INPUT AS #1: PRINT ERR\n"
         "PRINT EOF(1): PRINT ERR\nOPEN \"none\" FOR OUTPUT AS #1: CLOSE\n"
         "PRINT EXISTS(\"none\")", "53\n52\n-1\n"),
    ])
    # A tune that isn't right isn't heard, and changes nothing.
    with with_programs(image, ["ON ERROR RESUME NEXT: PLAY \"T40 L1 O2 C X\"\n"
                               "PRINT ERROR$: PLAY \"C\": PRINT TIMER"]) as v:
        assert v.cmd("test/shapes.elf 0.bas") == \
            "PLAY doesn't know X.\ntone 262\ntone 0\n0.5\n"


def test_reading_once_more(image):
    """RESUME goes back to what was read already, unless that was wrong, or
    the handler has been somewhere else itself."""
    lines = "OPEN \"t\" FOR OUTPUT AS #1: PRINT #1, \"one\": PRINT #1, \"2\"" \
        "\nPRINT #1, \"3\": PRINT #1, \"4\": CLOSE: OPEN \"t\" FOR INPUT AS #1\n"
    more = "DO UNTIL EOF(1): LINE INPUT #1, a$: PRINT a$; \" \";: LOOP\n"
    prints(image, [
        ("ON ERROR GOTO oops\nFOR i = 1 TO 3: READ a(i): NEXT\n"
         "PRINT a(1); a(2); a(3): READ x, b(x): PRINT x; b(0): END\n"
         "oops: IF ERL = 2 THEN DIM a(10): RESUME\nDIM b(0): RESTORE k: RESUME"
         "\nDATA 1, 2, 3, 4, 5\nk: DATA 0, 6, 7", "123\n06\n"),
        ("READ x, a$: ON ERROR GOTO oops\nREAD x, a$: PRINT x; a$: END\n"
         "oops: PRINT ERR: RESTORE: RESUME\nDATA 1, two", "4\n1two\n"),
        ("ON ERROR GOTO oops: READ a, b: PRINT a; b: END\n"
         "oops: PRINT ERR; a; b: RESUME\nDATA 1, x, 2, 3", "1310\n23\n"),
        # A line isn't lost if there is no place for it yet, also if the handler
        # has made a mistake of its own.
        (lines + "DIM a$(3): i = 9: ON ERROR GOTO oops\nLINE INPUT #1, a$(i)\n"
         "PRINT a$(1): INPUT #1, n, a$(n * 2): PRINT n; a$(4): " + more +
         "END\noops: i = 1: DIM a$(4): ON ERROR RESUME NEXT: KILL \"none\"\n"
         "ON ERROR GOTO oops: RESUME", "one\n23\n4 "),
        # The handler reads on, or takes another file.
        (lines + "ON ERROR GOTO oops: LINE INPUT #1, a$: INPUT #1, a(1)\n"
         "PRINT a(1): END\noops: LINE INPUT #1, a$: PRINT \"(\"; a$; \")\"\n"
         "DIM a(1): RESUME", "(3)\n4\n"),
        # The place where its text begins is the one where the old one was left.
        ("OPEN \"t\" FOR OUTPUT AS #1: PRINT #1, \"a,1\";: CLOSE: OPEN \"t2\" "
         "FOR OUTPUT AS #1\nPRINT #1, CHR$(65279); \"new, 5\": CLOSE: ON ERROR "
         "GOTO oops\nOPEN \"t\" FOR INPUT AS #1: INPUT #1, a$, a(1): PRINT a$; "
         "a(1): END\noops: CLOSE: DIM a(1): OPEN \"t2\" FOR INPUT AS #1: "
         "RESUME", "new5\n"),
        # A FUNCTION has read as well, and the number of the file changes.
        (lines + "ON ERROR GOTO oops: LINE INPUT #1, a$: INPUT #1, a, b(f(a))\n"
         "PRINT a; b(0): END\noops: DIM b(3): n = 1: RESUME\n"
         "FUNCTION f(x): IF n = 0 THEN INPUT #1, x\nEND FUNCTION", "23\n"),
        # And so has the handler, while the statement was waiting.
        (lines + "ON ERROR GOTO oops: LINE INPUT #1, a$: INPUT #1, a, b(f(a))\n"
         "PRINT a; b(0): END\noops: PRINT ERR\n"
         "IF ERR = 11 THEN READ y: RESUME NEXT\nDIM b(3): RESUME\nDATA 5\n"
         "FUNCTION f(x): x = 1 / n: n = 1: END FUNCTION", "11\n9\n23\n"),
        (lines + "LINE INPUT #1, a$: n = 1: INPUT #n, n, a, b: PRINT n; a; b",
         "234\n"),
    ])


HANDLED = [
    ("RETURN", 3, "there is no GOSUB for this RETURN."),
    ("RESTORE none: READ q", 4, "there is no more DATA to READ."),
    ("PRINT SQR(-1)", 5, "SQR(-1) has no result."),
    ("PRINT (-8) ^ 0.5", 5, "-8 ^ 0.5 has no result."),
    ("PRINT CHR$(-1)", 5, "CHR$(-1) isn't a letter."),
    ("PRINT MID$(\"abc\", 0)", 5, "MID$ counts the letters from 1, not from "
     "0."),
    ("SOUND 5, 1", 5, "SOUND goes from 20 to 20000, and 0 is silence."),
    ("PLAY \"C99\"", 5, "a note in PLAY has a length from 1 to 64."),
    ("ERROR 256", 5, "ERROR goes from 1 to 255."),
    ("PRINT 1e300 * 1e10", 6, "the result is too big."),
    ("PRINT VAL(\"1e999\")", 6, "the number in this text is too big."),
    ("PRINT 1 AND 1e10", 6,
     "NOT, AND, OR and XOR need numbers below 2147483648."),
    ("DIM a(1e9)", 7, "there isn't enough memory for the array a."),
    ("PRINT a(1)", 9, "the DIM of a has to come first."),
    ("DIM a(2): PRINT a(3)", 9, "a(3) is outside of the array."),
    ("PRINT 1 MOD 0", 11, "1 MOD 0 has no result."),
    ("PRINT 0 ^ -1", 11, "0 ^ -1 has no result."),
    ("RESTORE x: READ q", 13, "this READ needs a number, but the DATA is x."),
    ("PRINT STRING$(32768, \"a\")", 15,
     "a text can't have more than 32767 bytes."),
    ("PRINT #9, 1", 52, "a file has a number from 1 to 8, not 9."),
    ("PRINT EOF(1)", 52, "file #1 isn't open."),
    ("OPEN \"no\" FOR INPUT AS #1", 53,
     "there is no file no."),
    ("OPEN \"hello.txt\" FOR INPUT AS #1: PRINT #1, 1", 54, "file #1 is open "
     "for INPUT, so nothing can be written to it."),
    ("OPEN \"no\" FOR INPUT AS #1", 55,
     "hello.txt is open already: CLOSE #1 comes first."),
    ("INPUT #1, q", 13, "this INPUT needs a number, but hello.txt has "
     "\"Hello\" here."),
    ("LINE INPUT #1, q$: LINE INPUT #1, q$", 62,
     "there is no more to read in hello.txt."),
    ("OPEN \"\" FOR INPUT AS #2", 64, "the name of this file is empty."),
    ("OPEN \"a?b\" FOR OUTPUT AS #2", 64, "a?b couldn't be saved."),
    ("OPEN \"/bin/ls\" FOR OUTPUT AS #2", 70,
     "programs in BASIC can't change what is in /bin."),
    ("KILL \"/BIN/basic.elf\"", 70,
     "programs in BASIC can't change what is in /bin."),
    ("OPEN \"no/x\" FOR OUTPUT AS #2", 76, "no/x couldn't be saved."),
    ("OPEN \"hello.txt/x\" FOR OUTPUT AS #2", 76,
     "hello.txt/x couldn't be saved."),
    ("OPEN \"bin\" FOR OUTPUT AS #2", 70, "bin couldn't be saved."),
    ("ERROR 61", 61, "the disk is full."),
    ("ERROR 53", 53, "there is no such file."),
    ("ERROR 200", 200, "this is ERROR 200."),
]


def test_the_numbers_of_mistakes(image):
    """For each its old number, and the sentence that is shown otherwise, but
    without advice for programmers. The README has them all."""
    text = "ON ERROR RESUME NEXT\n" + "".join(
        f"{line}\nPRINT ERR; \" \"; ERROR$\n" for line, _, _ in HANDLED) + \
        "x: DATA x\nnone: PRINT\n"
    with with_programs(image, [text]) as v:
        said = [line for line in v.cmd("basic 0.bas").split("\n")
                if re.match(r"\d+ ", line)]
        for (line, n, what), got in zip(HANDLED, said):
            assert got == f"{n} {what}", (line, got)
        assert len(said) == len(HANDLED)
        # Those of the usual sentences that nothing else says.
        usual = re.findall(r"\{ (\w+), \"(.+)\" \},",
                           (BASIC / "mistakes.c").read_text())
        assert len(usual) > 20
        table = (ROOT / "README.md").read_text(encoding="utf-8")
        table = table[table.index("| 3 | `RETURN`"):]
        table = table[:table.index("\n\n")]
        numbers = {int(n) for cell in re.findall(r"\| ([\d, ]+) (?=\|)", table)
                   for n in cell.split(",")}
        assert len(numbers) == len(usual)
        assert {n for _, n, _ in HANDLED if n < 200} <= numbers


KEEP = """OPEN "keep.txt" FOR OUTPUT AS #1
FOR i = 1 TO 4000: PRINT #1, "a line for the disk "; i: NEXT
"""
FULL = "disk full or write error: /keep.txt not saved\n"


@contextmanager
def with_a_full_disk(image, programs):
    """There is no room for another KEEP, but for small files."""
    def setup(v):
        v.put("/keep.txt", b"old\n")
        for i, text in enumerate(programs):
            v.put(f"/{i}.bas", text.encode())
        fill(v, 50000)

    with VM(image, setup=setup) as v:
        yield v
        check(v)


def test_a_full_disk_isnt_the_end(image):
    """What CLOSE can't save isn't lost."""
    programs = [
        "ON ERROR GOTO x: " + KEEP + "CLOSE: IF ERR THEN PRINT \"not saved\"\n"
        "END\nx: PRINT ERR; ERROR$: RESUME NEXT",
        # It is still open, until another one has its number or name.
        "ON ERROR RESUME NEXT\n" + KEEP + "CLOSE #1: PRINT ERR\n"
        "OPEN \"new.txt\" FOR OUTPUT AS #2: PRINT #1, \"more\"\nPRINT #2, 2\n"
        "CLOSE: PRINT ERR; EXISTS(\"new.txt\")\n"
        "OPEN \"keep.txt\" FOR INPUT AS #2: INPUT #2, a$: PRINT a$\nCLOSE\n"
        "PRINT EOF(1): PRINT ERR\n" + KEEP + "CLOSE\n"
        "ON ERROR RESUME NEXT: OPEN \"keep.txt\" FOR OUTPUT AS #1\n"
        "PRINT #1, \"short\": CLOSE: PRINT ERR",
        # Also if there was another mistake in between.
        "ON ERROR GOTO x: " + KEEP + "CLOSE\nPRINT 1 / n: OPEN \"empty.txt\" "
        "FOR OUTPUT AS #1: END\nx: PRINT ERR: IF ERR = 11 THEN n = 1: RESUME\n"
        "RESUME NEXT",
        "ON ERROR GOTO x: " + KEEP + "CLOSE\nPRINT \"saved\": END\n"
        "x: PRINT ERR: KILL \"filler.bin\": RESUME"]
    with with_a_full_disk(image, programs) as v:
        assert v.cmd("basic 0.bas", 60) == FULL + \
            "61keep.txt couldn't be saved. The disk is full.\nnot saved\n" + \
            FULL
        assert v.cmd("cat keep.txt") == "old\n"
        assert v.cmd("basic 1.bas", 60) == f"{FULL}61\n{FULL}61-1\nold\n" \
            f"52\n{FULL}0\n"
        assert v.cmd("cat keep.txt") == "short\n"
        assert v.cmd("basic 2.bas", 60) == FULL + "61\n11\n1\n"
        assert v.cmd("basic 3.bas", 60) == FULL + "61\nsaved\n"
        assert v.cmd("wc keep.txt").startswith("4000 ")


def test_a_full_disk_at_the_end(image):
    """The end saves all it can. What the program doesn't know of yet is a
    mistake, and what it knows of is tried once more."""
    programs = [
        "ON ERROR GOTO x: " + KEEP + "PRINT \"end\"\nEND\n"
        "x: n = n + 1: PRINT \"x\"; ERR; ERL\n"
        "IF n < 3 THEN RESUME ELSE RESUME NEXT",
        "ON ERROR GOTO x: " + KEEP + "END\nx: PRINT ERR: END",
        # Nobody has asked for ERR, and there is no next statement.
        "ON ERROR RESUME NEXT: OPEN \"empty.txt\" FOR OUTPUT AS #2\n" + KEEP +
        "PRINT \"written\"",
        # A CLOSE that doesn't work isn't in the way of the next one, and a
        # KILL makes room, also of the old file.
        "ON ERROR RESUME NEXT: OPEN \"new.txt\" FOR OUTPUT AS #2\n" + KEEP +
        "CLOSE #1, #2: PRINT ERR; EXISTS(\"new.txt\")\nPRINT 1 / n\n"
        "KILL \"keep.txt\": PRINT ERR: KILL \"filler.bin\""]
    with with_a_full_disk(image, programs) as v:
        assert v.cmd("basic 0.bas", 60) == "end\n" + 3 * (FULL + "x614\n") + \
            FULL
        assert v.cmd("basic 1.bas", 60) == FULL + "61\n" + FULL
        assert v.cmd("basic 2.bas", 60) == "written\n" + FULL + \
            wanted("Line 4: keep.txt couldn't be saved. The disk is full.")
        assert v.cmd("cat empty.txt") == ""
        assert v.cmd("cat keep.txt") == "old\n"
        assert v.cmd("basic 3.bas", 60) == FULL + "61-1\n11\n"
        assert v.cmd("wc keep.txt").startswith("4000 ")


def test_too_little_memory_isnt_the_end(image):
    """If a program lets go of something, it can go on."""
    text = """ON ERROR GOTO oops
DIM t$(500): DIM big(1e6)
again:
i = 0
DO: i = i + 1: t$(i) = STRING$(1000, STR$(i MOD 10)): LOOP
oops: PRINT ERR; " "; ERROR$
IF ERL = 2 THEN RESUME NEXT
FOR k = 1 TO i: t$(k) = "": NEXT: n = n + 1: PRINT i > 40; i < 110
IF n < 4 THEN RESUME again
"""
    # An array stays if a larger one doesn't fit, even without it.
    larger = "ON ERROR RESUME NEXT: DIM a(5000), b(4000): a(1) = 7\n" \
        "DIM a(9000): PRINT ERR; a(1): DIM a(6000): PRINT ERR; a(1); a(6000)"
    # Nothing is left for a handler here.
    hungry = "ON ERROR GOTO x: DIM t$(3000)\nDO: i = i + 1: t$(i) = \"x\" + " \
        "STR$(i): LOOP\nx: a$ = ERROR$ + STR$(ERR): PRINT a$"
    full = "there isn't enough memory for "
    with with_programs(image, [text, hungry, larger]) as v:
        assert v.cmd("test/shapes.elf 0.bas 1000 100") == \
            f"7 {full}the array big.\n" + 4 * f"7 {full}this.\n-1-1\n"
        assert v.cmd("test/shapes.elf 1.bas 1000 80").startswith(
            f"3 Line 3: {full}this.")
        assert v.cmd("test/shapes.elf 2.bas 1000 100") == "77\n700\n"


def test_the_end_of_the_input(image):
    """A program can find it once: it would ask for ever if it said RESUME."""
    programs = [
        "ON ERROR GOTO x\nDO: INPUT \"\", a: s = s + a: LOOP\n"
        "x: PRINT \"sum \"; s; \" \"; ERR: END",
        "ON ERROR GOTO x: INPUT \"\", a, b\nINPUT \"\", a, b\n"
        "x: PRINT ERROR$: RESUME",
        "ON ERROR RESUME NEXT\nDO: LINE INPUT \"\", a$: LOOP",
        "PRINT 1: PRINT 1: PRINT 1"]
    with with_programs(image, programs) as v:
        nobody = "there is no more to read for this INPUT."
        v.cmd("write 2.txt 20,3")
        assert v.cmd("basic 3.bas > in.txt") == ""
        out = v.cmd("basic 0.bas < in.txt")
        assert out == "\n\n\n\nsum 3 62\n", out
        out = v.cmd("basic 1.bas < 2.txt")
        assert out == f"\n\n{nobody}\n\n" + wanted(f"Line 2: {nobody}"), out
        out = v.cmd("basic 2.bas < in.txt")
        assert out == "\n\n\n\n\n" + wanted(f"Line 2: {nobody}"), out


def test_words_for_mistakes_as_names(image):
    """As those for files: they came later than many programs."""
    prints(image, [
        ("err = 5: erl = 6: resume = 7: error = 8: error$ = \"x\"\n"
         "PRINT err; erl; resume; error; error$: IF resume THEN resume = 0\n"
         "PRINT resume: READ err, resume: PRINT err; resume\n"
         "FOR error = 1 TO 2: PRINT error;: NEXT error: SWAP err, error\n"
         "PRINT err; error\nDATA 3, 4", "5678x\n0\n34\n1233\n"),
        ("DIM err(3), resume(3), error$(3), error(2): err(1) = 1\n"
         "resume(2) = err(1) + 1: error$(3) = \"e\": error(1) = 5\n"
         "PRINT err(1); resume(2); error$(3); error(1)", "12e5\n"),
        ("err 5: resume: error \"x\": resume: CALL error(\"y\"): GOSUB erl\n"
         "END\nerl: PRINT erl: RETURN\nSUB err(n): PRINT n: END SUB\n"
         "SUB resume: PRINT \"resume\": END SUB\n"
         "SUB error(a$): PRINT \"error \"; a$: END SUB",
         "5\nresume\nerror x\nresume\nerror y\n0\n"),
        ("GOTO resume\nPRINT \"no\"\nresume: PRINT \"yes\": GOSUB error: GOTO "
         "err\nerror: PRINT \"e\": RETURN\nerr: PRINT \"end\"",
         "yes\ne\nend\n"),
        ("s 1, 2, 3\nSUB s(err, resume, error): LOCAL erl: erl = err + resume "
         "* error: PRINT erl: END SUB", "7\n"),
        # But this is no label, as nothing leads there.
        ("ON ERROR GOTO x: PRINT 1 / n: END\nx: n = 1\nRESUME: PRINT 3", "1\n"),
        # With ON ERROR in the program, ERR can still get a value.
        ("ON ERROR RESUME NEXT: ERROR 9: PRINT ERR: ERR = 0: PRINT ERR\n"
         "ERROR 8: PRINT ERR", "9\n0\n8\n"),
    ])


# ---- programs that try to harm ---------------------------------------------

def test_hostile_programs(image):
    rnd = random.Random(8)
    words = re.findall(r'^    \{ "(\S+)"', (BASIC / "words.c").read_text(),
                       re.M) + list("()+-*/=<>;:,.\"'#?") + [
        "1", "0", "-5", "1e300", "a", "b$", "a(1)", "\n", "\n", "\n10 "]
    junk = [bytes(rnd.randrange(256) for _ in range(rnd.randrange(3000)))
            for _ in range(8)]
    junk += [" ".join(rnd.choice(words) for _ in range(rnd.randrange(400)))
             for _ in range(30)]
    ends = [
        "PRINT " + 300 * "(" + "1" + 300 * ")", "PRINT " + 300 * "-" + "1",
        "PRINT " + 90 * "ABS(" + "-1" + 90 * ")",
        "x = " + "+".join(["1"] * 5000) + ": PRINT x",
        "a$ = " + "+".join(['"ab"'] * 3000) + ": PRINT LEN(a$)",
        200 * "IF 1 THEN " + "PRINT 1", 200 * "FOR i = 1 TO 2\n",
        "PRINT \"" + 40000 * "x" + "\"", 300 * "SUB a\n", 70000 * ":\n",
        70000 * "a=1\n", "DIM a(2147483647, 2147483647, 2147483647)",
        "DIM a$(300000): DIM a(100000): PRINT \"room\"",
        "FUNCTION f$(a$)\nRETURN f$(a$ + a$ + \"x\")\nEND FUNCTION\n"
        "PRINT f$(\"\")",
        "DIM a$(999): FOR i = 0 TO 999: a$(i) = STRING$(32767, \"x\"): NEXT",
        "PRINT \"\x00\"; 5", "PRINT CHR$(0); CHR$(27); CHR$(155); 1",
        60000 * "x=1e300:",     # each number takes strtod long
    ]
    said = ["nested too deeply", "nested too deeply", "1\n", "5000\n",
            "6000\n", "nested too deeply", "nested too deeply",
            "more than 32767", "there is a SUB a already", "", "too long",
            "enough memory for the array a", "room", "more than 32767",
            "enough memory", "5\n", "1\n", "too long"]
    with with_programs(image, junk + ends) as v:
        for i in range(len(junk)):
            # They may wait for a line, make a long noise or never end.
            v.send(f"basic {i}.bas < hello.txt &\r")
            v.expect(PROMPT)
        for i in range(len(junk)):
            v.send(CTRL_D)
        for pid in set(re.findall(r"^(\d+) .* basic", v.cmd("ps"), re.M)):
            v.cmd("kill " + pid)
        for i, want in enumerate(said):
            out = v.cmd(f"basic {len(junk) + i}.bas", 60)
            assert want in out if want else not out, (ends[i][:60], out[-300:])
            assert "fault" not in out and "killed" not in out, out
        # Ctrl-C ends what doesn't end by itself.
        assert v.cmd("echo alive") == "alive\n"
        assert "fault" not in v.tail(100000)


def test_endless_programs(image):
    programs = ["10 GOTO 10", "DO: PRINT \"x\": LOOP", "PAUSE 1e300",
                "SOUND 440, 1e9", "FOR i = 1 TO 10 STEP 0: NEXT"]
    with with_programs(image, ["PRINT \"x\"\n" + text
                               for text in programs]) as v:
        for i in range(5):
            v.send(f"basic {i}.bas\r")
            v.expect("\nx\r\n")                 # it runs
            v.send(CTRL_C)
            v.expect("^C\r\n", 30)
            v.expect(PROMPT)
        # Nobody reads what this one writes.
        assert v.cmd("basic 1.bas | head -n 3") == "x\nx\nx\n"


def test_memory_is_used_again(image):
    """What a program doesn't need any more, others of its texts get."""
    text = """DIM t$(50)
FOR i = 1 TO 6000
  k = i MOD 50: t$(k) = STRING$(i MOD 999, "ab") + STR$(i)
  IF i > 100 THEN a$ = t$(k): b$ = MID$(a$, 5) + LEFT$(a$, 7): SWAP a$, b$
NEXT
' 100 MB went through its hands, and now small ones.
FOR i = 1 TO 20000: a$ = "x" + STR$(i) + STRING$(i MOD 30, "y"): NEXT
FOR i = 1 TO 200: DIM big(2000 + i): NEXT
SUB s(a$): LOCAL b$: b$ = a$ + a$: END SUB
FOR i = 1 TO 3000: s STRING$(500, "z"): NEXT
FOR i = 1 TO 300: x = f(500): NEXT
FUNCTION f(n): LOCAL q$: q$ = STR$(n): IF n THEN RETURN f(n - 1)
END FUNCTION
PRINT "still here"
"""
    with with_programs(image, [text], args=["-m", "4"]) as v:
        assert v.cmd("basic 0.bas", 90) == "still here\n"


# ---- the program -----------------------------------------------------------

def test_usage_and_files(image):
    with with_programs(image, ["PRINT \"é\", 1/3", "PRINT \"a\";\nx\n",
                               "PRINT \"a\";: PRINT 1/0"]) as v:
        for line in "basic", "basic -x", "basic a b":
            out = v.cmd(line)
            assert out.startswith("usage: basic <file> ") and \
                out.endswith("exit code 1\n"), out
        assert v.cmd("basic gone.bas") == \
            "no such file or directory: /gone.bas\nexit code 1\n"
        assert v.cmd("basic 0.bas > out.txt") == ""
        assert v.cmd("cat out.txt") == utf8("é" + 15 * " " + "0.333333333\n")
        # Mistakes go to the console, in a line of their own.
        assert v.cmd("basic 1.bas > out.txt") == \
            "Line 2: x isn't known.\nexit code 1\n"
        assert v.cmd("basic 2.bas") == \
            "a\nLine 1: 1 / 0 has no result.\nexit code 1\n"
        assert v.cmd("basic 2.bas > out.txt") == \
            "Line 1: 1 / 0 has no result.\nexit code 1\n"
        assert v.cmd("cat out.txt") == "a"


def test_without_a_floating_point_unit(image):
    with with_programs(image, ["PRINT 1.5"], args=NO_FPU) as v:
        assert v.cmd("basic 0.bas") == \
            "BASIC needs a computer with a floating-point unit.\n" \
            "exit code 1\n"


def test_the_example_in_the_readme(image):
    text = (ROOT / "README.md").read_text(encoding="utf-8")
    program = re.search(r"```\n(' Guess a number\n.*?)```", text, re.S)[1]
    with with_programs(image, [program]) as v:
        v.send("basic 0.bas\r")
        low, high, tries, says = 0, 101, 0, "Your guess? "
        while "That took" not in says:
            v.expect("Your guess? ")
            guess, tries = (low + high) // 2, tries + 1
            v.send(f"{guess}\r")
            says = v.expect(re.compile(rb"\n(More|Less|That took.*)[!.]\r\n"))
            if "More" in says:
                low = guess
            else:
                high = guess
        assert f"That took you {tries} guesses." in says
        v.expect(PROMPT)


def test_saving_something_as_in_the_readme(image):
    text = (ROOT / "README.md").read_text(encoding="utf-8")
    program = re.search(r"```\n(' How often\?\n.*?)```", text, re.S)[1]
    with with_programs(image, [program]) as v:
        for i in range(1, 4):
            assert v.cmd("basic 0.bas") == f"This program has run {i} times.\n"
        assert v.cmd("cat count.txt") == "3\n"


def test_handling_mistakes_as_in_the_readme(image):
    text = (ROOT / "README.md").read_text(encoding="utf-8")
    show = re.search(r"```\n(' Show a file\n.*?)```", text, re.S)[1]
    save = re.search(r"```\n(ON ERROR RESUME NEXT\n.*?)```", text, re.S)[1]
    programs = [show, "x" * 40000, save,
                save.replace("best.txt", "no/best.txt")]
    with with_programs(image, programs) as v:
        v.send("basic 0.bas\r")
        v.expect("Which file? ")
        # The second one goes wrong in the middle, when it is open.
        for name, wrong in (
                ("gone.txt", "\nSorry, there is no file gone.txt.\n"),
                ("1.bas", "1.bas has a longer one here.\n")):
            v.send(name + "\r")
            assert wrong in v.expect("Which file? ")
        v.send("hello.txt\r")
        assert "Hello from the OctoOS filesystem!" in v.expect(PROMPT)
        assert v.cmd("basic 2.bas") == ""
        assert v.cmd("cat best.txt") == "0\n"
        # The first reason counts, not that no file is open after it.
        assert v.cmd("basic 3.bas").endswith(
            "\nSorry, no/best.txt couldn't be saved.\n")


def test_the_readme_knows_all_words(image):
    text = (ROOT / "README.md").read_text(encoding="utf-8")
    text = text[text.index("\n### BASIC"):]
    text = text[:text.index("\n## ")]
    source = (BASIC / "words.c").read_text()
    source = source[source.index("words[] = {"):source.index("#define WORDS")]
    words = re.findall(r'^    \{ "(\S+)"', source, re.M)
    assert len(words) > 90 and words == sorted(words), words
    for word in words:
        assert re.search(r"(?<![\w$])" + re.escape(word) + r"(?![\w$])",
                         text), word
