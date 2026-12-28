"""Floating point: every program has its own FPU registers."""

from octo import QEMU_ARGS, VM

REAL_CPU = any("kvm" in arg for arg in QEMU_ARGS)
# The kernel saves the registers in another way if there is no fxsave.
CPUS = {"SSE2": [], "SSE": ["-cpu", "pentium3"],
        "x87 only": ["-cpu", "qemu32,-fxsr,-sse,-sse2,-sse3"]}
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
                       v.out.count(b"sum ") == 6 and b"killed" in v.out and
                       b"pending: still alive" in v.out, 60)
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
            assert "alive\n" in v.cmd("echo alive")


def test_new_programs_start_with_clean_registers(image):
    for name, args in CPUS.items():
        with VM(image, args=args) as v:
            assert fpu(v, "clean") == "clean: ok\n", name
            for what in ("dirty", "error", "junk 1", "sum 1"):
                fpu(v, what)
                out = fpu(v, "clean")
                assert out == "clean: ok\n", (name, what, out)
            v.cmd("test/fpu.elf hold 1 &")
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
        assert "device not available" in v.cmd("test/crash.elf f")
        assert v.cmd("wc lorem.txt") == "700 lines, 7700 words, 38392 bytes\n"
        assert v.cmd("ls | sort | head -n 1").startswith("BIN")
        assert v.cmd("echo alive") == "alive\n"
