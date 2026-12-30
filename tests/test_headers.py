"""What the kernel and the programs have to agree on is written twice, in
their own headers. Do both say the same? This needs only gcc."""

import re
import subprocess

from test_make import ROOT


def header(path):
    return (ROOT / path).read_text()


def numbers(headers, expressions):
    """What these constants are in C, by their order."""
    code = "".join(f'#include "{h}"\n' for h in headers) + "void f(void) {" + \
        "".join(f'asm("= %c0" :: "i"({e}));\n' for e in expressions) + "}"
    out = subprocess.run(
        ["gcc", "-m32", "-ffreestanding", "-S", "-o", "-", "-x", "c", "-"],
        input=code, capture_output=True, text=True, cwd=ROOT)
    assert out.returncode == 0, out.stderr
    found = re.findall(r"= (-?\d+)", out.stdout)
    assert len(found) == len(expressions), out.stdout
    return [int(n) % 2 ** 32 for n in found]


def layout(struct, fields):
    return [f"__builtin_offsetof(struct {struct}, {f})"
            for f in fields.split()] + [f"sizeof(struct {struct})"]


def test_the_same_numbers(image):
    both = re.findall(r"#define (NET_\w+) +-", header("kernel/net.h")) + \
        layout("net_info", "card mac link up ip mask gateway dns lease "
               "received sent dropped") + \
        ["O_RDONLY", "O_WRONLY", "O_APPEND", "O_TRY", "E_MISSING",
         "QUOTED_SPACE", "FOREVER"]
    pairs = [(e, e) for e in both] + [
        ("TASK_ARGS", "ARGS_MAX"), ("TIMER_HZ", "SECOND"),
        ("POLL_READ << 5", "CAN_READ(5)"),
        ("POLL_WRITE << 5", "CAN_WRITE(5)"),
        *zip(layout("fat_entry", "name is_dir size modified.year "
                    "modified.month modified.day modified.hour "
                    "modified.minute modified.second start"),
             layout("dir_entry", "name is_dir size year month day hour minute "
                    "second start"))]
    kernel = numbers(["kernel/net.h", "kernel/task.h", "kernel/file.h",
                      "kernel/syscall.h", "kernel/timer.h"],
                     [k for k, _ in pairs])
    user = numbers(["user/lib.h", "user/inet.h"], [u for _, u in pairs])
    for pair, k, u in zip(pairs, kernel, user):
        assert k == u, (pair, k, u)


def test_the_same_numbers_for_the_screen(image):
    """These have the same names on both sides."""
    both = """SCREEN_W SCREEN_H SCREEN_PITCH EV_KEY EV_DOWN EV_UP EV_MOVE
        EV_CONSOLE MOD_SHIFT MOD_CTRL MOD_ALT POWER_OFF POWER_RESTART
        """.split() + \
        layout("event", "type x y buttons mods when key") + \
        layout("pointer", "bits mask hot_x hot_y") + \
        layout("console_view", "cells goes_on row col cursor_shown marks idle "
               "running") + \
        layout("machine", "year month day hour minute second disk_total "
               "disk_free memory_total memory_free disk_changes version")
    kernel = numbers(["kernel/screen.h", "kernel/machine.h"], both)
    user = numbers(["user/screen.h"], both)
    for name, k, u in zip(both, kernel, user, strict=True):
        assert k == u, (name, k, u)


def test_every_system_call_has_a_wrapper(image):
    calls = re.findall(r"#define SYS_\w+ +(\d+)", header("kernel/syscall.h"))
    used = re.findall(r"\b_sys\((\d+),", header("user/syscall.h") +
                      header("user/inet.h") + header("user/inet.c") +
                      header("user/screen.h"))
    assert len(calls) == len(set(calls)) > 20
    assert set(calls) == set(used)


def test_the_keys_and_patterns_of_basic(image):
    """The interpreter doesn't know the desktop, but uses its numbers."""
    names = "UP DOWN RIGHT LEFT HOME END DELETE PAGE_UP PAGE_DOWN".split()
    assert numbers(["user/basic/basic.h"], ["BASIC_" + n for n in names]) == \
        numbers(["user/desktop/desktop.h"], ["KEY_" + n for n in names])
    # COLOR goes up to 15.
    assert numbers(["user/desktop/desktop.h"], ["PATTERNS"]) == [16]
