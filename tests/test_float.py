"""Floating point: every program has its own FPU registers, and numbers and
math functions come out as in Python."""

import math
import random
import re
import struct

from octo import QEMU_ARGS, VM
from test_tools import vm_with

REAL_CPU = any("kvm" in arg for arg in QEMU_ARGS)
# The kernel saves the registers in another way if there is no fxsave.
# "max" is the real CPU under KVM. These win over a -cpu in QEMU_ARGS.
CPUS = {"SSE2": ["-cpu", "max"], "SSE": ["-cpu", "pentium3"],
        "x87 only": ["-cpu", "pentium"]}
NO_FPU = ["-cpu", "qemu32,-fpu,-mmx,-fxsr,-sse,-sse2,-sse3"]


def fpu(v, what):
    return v.cmd("test/fpu.elf " + what, 30)


# ---- registers -------------------------------------------------------------

def test_programs_keep_their_registers(image):
    """Many programs calculate at the same time. Others leave errors behind,
    or fill the registers with nonsense."""
    for name, args in CPUS.items():
        with VM(image, args=args) as v:
            for what in ("hold 1", "sum 1", "hold 2", "sum 2", "junk 5",
                         "pending 1", "late 1", "hold 3", "sum 3"):
                v.cmd(f"test/fpu.elf {what} &")
            v.wait_for(lambda: v.out.count(b"ok\r\n") == 4 and
                       len(re.findall(rb"sum \d: .*\r\n", v.out)) == 3 and
                       b"-- killed" in v.out and
                       b"pending: still alive\r\n" in v.out, 60)
            out = v.tail(5000)
            assert "FAILED" not in out, (name, out)
            assert out.count("floating-point error") == 1, (name, out)
            for n in (1, 2, 3):
                x = n * pow(16807, 400000, 2**31 - 1) % (2**31 - 1)
                y = [n, n + 1, n + 2, n + 3]
                if name != "x87 only":
                    # The same number comes back after 4096 steps.
                    for _ in range(2000000 % 4096):
                        y = [(i * 1021 + 7) % 4096 for i in y]
                want = f"sum {n}: {x} {' '.join(map(str, y))}\n"
                assert want in out, (name, want, out)
            v.send("echo alive\r")
            v.expect("\nalive\r\n")


def test_new_programs_start_with_clean_registers(image):
    for name, args in CPUS.items():
        with VM(image, args=args) as v:
            assert fpu(v, "clean") == "clean: ok\n", name
            for what in ("dirty", "error", "junk 1", "sum 1"):
                fpu(v, what)
                out = fpu(v, "clean")
                assert out == "clean: ok\n", (name, what, out)
            v.cmd("test/fpu.elf hold 1 > held &")
            for _ in range(5):
                assert "clean: ok\n" in fpu(v, "clean"), name


def test_floating_point_errors_kill_only_the_program(image):
    for name, args in CPUS.items():
        with VM(image, args=args) as v:
            error = "floating-point error in 'test/fpu.elf'"
            for what in ("error", "late"):
                assert "\n" + error in fpu(v, what), (name, what)
            assert fpu(v, "pending") == "pending: still alive\n"
            for what, why in (("sse", "SSE " + error),
                              ("mxcsr", "general protection"),
                              ("fxrstor", "general protection")):
                out = fpu(v, what)
                if name == "x87 only" and what == "fxrstor" and REAL_CPU:
                    continue    # it is there, although it is said not to be
                if name == "x87 only":
                    assert "invalid opcode" in out, (what, out)
                elif REAL_CPU:
                    assert why in out, (name, what, out)
                else:           # QEMU lets all of this pass
                    assert out == what + ": still alive\n", (name, out)
            assert fpu(v, "clean") == "clean: ok\n", name


def test_no_fpu(image):
    """Only programs that need it notice."""
    with VM(image, args=NO_FPU) as v:
        for line in ("test/crash.elf f", "calc 1+1"):
            assert "device not available" in v.cmd(line), line
        assert v.cmd("wc lorem.txt") == "700 lines, 7700 words, 38392 bytes\n"
        assert v.cmd("ls | sort | head -n 1").startswith("README.md")
        assert v.cmd("echo alive") == "alive\n"


# ---- numbers ---------------------------------------------------------------

def bits(x):
    return struct.pack(">d", x).hex()


def unbits(text):
    return struct.unpack(">d", bytes.fromhex(text))[0]


def ask(image, questions):
    """The answers of numbers.elf."""
    data = "".join(q + "\n" for q in questions).encode()
    with vm_with(image, ask_txt=data) as v:
        assert v.cmd("test/numbers.elf < ask.txt > answer.txt", 60) == ""
        v.poweroff()
        answers = v.disk_file("/ANSWER.TXT").decode().split("\n")
    assert len(answers) == len(questions) + 1
    return answers


def some_doubles(rnd, n):
    special = [0.0, -0.0, math.inf, -math.inf, math.nan, 5e-324,
               2.2250738585072014e-308, 2.225073858507201e-308,
               1.7976931348623157e308, 0.5, 1.5, 2.5, 0.125, 0.375, 1e15,
               999999.5, 0.0001, 0.00009999995, 1e22, 1e23, 2.0**53, 0.1]
    return special + [rnd.choice([
        lambda: struct.unpack("<d", rnd.randbytes(8))[0],
        lambda: rnd.uniform(-1000, 1000),
        lambda: rnd.randrange(-10**6, 10**6) / 1000,
        # Often exactly in the middle between two results.
        lambda: rnd.randrange(1, 10**6) / 2.0**rnd.randrange(1, 12),
        lambda: float(f"{rnd.randrange(10**9)}e{rnd.randrange(-330, 300)}"),
    ])() for _ in range(n)]


def test_printf_rounds_correctly(image):
    rnd = random.Random(1)
    questions, wanted = [], []
    for x in some_doubles(rnd, 3000):
        form = "%" + rnd.choice(["", "", "12", "30"]) + rnd.choice(
            ["", ".0", ".1", ".2", ".3", ".15", ".17", ".50"]) + \
            rnd.choice("fg")
        questions.append(f"{form} {bits(x)}")
        wanted.append(form % x)
    for q, got, want in zip(questions, ask(image, questions), wanted):
        assert got == want, (q, got, want)


def test_the_rest_of_printf(image):
    assert ask(image, ["others", "%% 0", "%5q 0"])[:3] == [
        "-120, -120,-120,4000000000,  4000000000,beef,     beef,"
        "abc,  abc,abc,x,%,-2147483648,0", "%", "q"]


def halfway(rnd):
    """All digits of the number exactly between two doubles, or a little
    more or less."""
    x = abs(rnd.choice([rnd.uniform(0, 10), rnd.uniform(0, 1e30),
                        math.ldexp(rnd.random(), rnd.randrange(-1074, -900))]))
    m, e = math.frexp(x)
    unit = max(e - 53, -1074)
    odd = int(math.ldexp(x, -unit)) * 2 + 1             # times 2^(unit - 1)
    if unit > 0:
        text = str(odd << unit - 1) + "."
    else:
        text = str(odd * 5**(1 - unit)).zfill(2 - unit)
        text = text[:unit - 1] + "." + text[unit - 1:]
    more = rnd.choice(["", "0" * rnd.randrange(900) + "1"])
    if not more and rnd.random() < 0.5 and text[-1] == "5":
        return text[:-1] + "4" + "9" * rnd.randrange(900)
    return text + more


def test_strtod_rounds_correctly(image):
    rnd = random.Random(2)
    texts = ["1.7976931348623158e308", "1.7976931348623159e308", "1e400",
             "2.4703282292062327e-324", "2.4703282292062328e-324", "1e-400",
             "-0", "0e999999999999", "000123.4500", ".5", "5.", "1e+5x", "1e",
             "1e-x", "1.2.3", "-.5e1", "+7", ".", "", "-", "x", "e5", "0x10",
             "0." + "0" * 400 + "1e401", "1" + "0" * 400 + "e-400"]
    texts += [repr(x) for x in some_doubles(rnd, 300) if math.isfinite(x)]
    texts += [f"{rnd.randrange(10**rnd.randrange(1, 40))}"
              f"e{rnd.randrange(-360, 320)}" for _ in range(300)]
    texts += [halfway(rnd) for _ in range(500)]
    answers = ask(image, ["strtod " + t for t in texts])
    for text, answer in zip(texts, answers):
        got, used = answer.split()
        want = 0.0
        for end in range(min(len(text), int(used) + 3), 0, -1):
            try:
                want = float(text[:end])
                break
            except ValueError:
                pass
        else:
            end = 0
        assert (got, int(used)) == (bits(want), end), (text, answer)


def test_math_functions(image):
    """Not one unit in the last place off, special cases included."""
    rnd = random.Random(3)

    def any_size():
        return rnd.choice([rnd.uniform(-10, 10), rnd.uniform(-1e6, 1e6),
                           rnd.choice([-1, 1]) *
                           math.ldexp(rnd.uniform(1, 2),
                                      rnd.randrange(-1000, 1020))])

    def near_pi():
        x = rnd.randrange(1, 10**rnd.randrange(1, 15)) * math.pi / 2
        return math.nextafter(x, rnd.choice([0, x, math.inf]))

    def positive():
        return rnd.choice([abs(any_size()), 1 + rnd.uniform(-1, 1) / 10**9,
                           5e-324, 1e-310])

    ranges = {
        "sqrt": positive, "log": positive, "log10": positive,
        "log2": positive, "exp": lambda: rnd.uniform(-745, 709),
        "sin": lambda: rnd.choice([any_size, near_pi])(),
        "asin": lambda: rnd.uniform(-1, 1), "atan": any_size,
        "floor": any_size,
    }
    ranges["cos"] = ranges["tan"] = ranges["sin"]
    ranges["acos"], ranges["ceil"] = ranges["asin"], ranges["floor"]

    special = [0.0, -0.0, 1.0, -1.0, 0.5, -0.5, 2.0, -2.0, 3.0, -3.0, 2.5,
               1e300, -1e300, math.pi, math.inf, -math.inf, math.nan]
    cases = [(name, (x,)) for name in ranges for x in special] + \
        [(name, (ranges[name](),)) for name in ranges for _ in range(200)] + \
        [("sin", (x,)) for x in (1e22, 6381956970095103 * 2.0**797)] + \
        [(name, (x, y)) for name in ("fmod", "pow", "atan2")
         for x in special for y in special] + \
        [(name, (any_size(), any_size())) for name in ("fmod", "atan2")
         for _ in range(200)] + \
        [("pow", (positive(), rnd.uniform(-20, 20))) for _ in range(300)] + \
        [("pow", (float(rnd.randrange(-9, 10)), float(rnd.randrange(-20, 20))))
         for _ in range(100)]

    answers = ask(image, [" ".join([name, *map(bits, args)])
                          for name, args in cases])
    for (name, args), answer in zip(cases, answers):
        got = unbits(answer)
        try:
            want = float(getattr(math, name)(*args))
            if name in ("floor", "ceil"):       # Python has no -0 here
                want = math.copysign(want, args[0])
        except OverflowError:                   # a result, or floor(inf)
            want = math.copysign(math.inf, args[0]) \
                if name != "pow" or args[1] % 2 == 1 else math.inf
        except ValueError:                      # nan, or log(0) and 0^-1
            want = math.nan
            if args[0] == 0 and name[:3] == "log":
                want = -math.inf
            elif args[0] == 0 and name == "pow":
                want = math.copysign(math.inf, args[0]) \
                    if args[1] % 2 == 1 else math.inf
        if name in ("sqrt", "floor", "ceil", "fmod") or \
                not math.isfinite(want) or want == 0:
            assert got == want and bits(got) == bits(want) or \
                math.isnan(got) and math.isnan(want), (name, args, got, want)
        else:
            assert abs(got - want) <= math.ulp(want), (name, args, got, want)
