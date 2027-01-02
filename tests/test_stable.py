"""What 1.0 promises: programs, disks and files made for it work with every
1.x. So these numbers never change. Something new gets a new number, and a line
here; what a structure has, and where, is for ever."""

import re

from octo import VM
from test_headers import header, layout, numbers

CALLS = """exit 1  putc 2  getc 3  puts 4  ticks 5  yield 6  open 7  close 8
    read 9  write 10  getargs 11  sbrk 12  conmode 13  sleep 14  waitkey 15
    tone 16  net_ready 20  net_info 21  net_ping 22  net_connect 23  net_udp 24
    net_listen 25  net_accept 26  net_wait 27  net_random 28  list_dir 29
    screen_take 30  screen_show 31  next_event 32  set_pointer 33
    console_look 34  console_type 35  remove 36  rename 37  make_dir 38
    last_message 39  machine_info 40  power 41  setting 42  keyboard_layout 43
    discard 44  disk_report 45  unsaved 46"""
# The same call with another argument.
ALSO = "net_begin 23  net_begin_udp 24  remove_any 36"

NUMBERS = """O_RDONLY 0  O_WRONLY 1  O_APPEND 2  O_TRY 3  E_MISSING -2
    ARGS_MAX 256  QUOTED_SPACE 31  FOREVER -1  SECOND 100
    NET_FAILED -1  NET_NO_CARD -3  NET_NO_CABLE -4  NET_NO_DHCP -5
    NET_NOT_YET -6  NET_NO_ROUTE -7  NET_NO_ANSWER -8  NET_REFUSED -9
    NET_RESET -10  NET_NO_ROOM -11  NET_PORT_USED -12  NET_LOST -13
    CAN_READ(3) 8  CAN_WRITE(3) 0x80000
    SCREEN_W 512  SCREEN_H 342  SCREEN_PITCH 64  CONSOLE_ROWS 25
    CONSOLE_COLS 80  EV_KEY 1  EV_DOWN 2  EV_UP 3  EV_MOVE 4  EV_CONSOLE 5
    MOD_SHIFT 1  MOD_CTRL 2  MOD_ALT 4  POWER_OFF 1  POWER_RESTART 2
    SET_KEYBOARD 0  SET_SOUND 1  SET_BACKGROUND 2  SET_WINDOWS 3  SET_CLOCK 4
    CLOCK_RIGHT 1410"""

# Where each part begins, and the size of all.
STRUCTS = {
    "dir_entry": """name 0  is_dir 256  size 260  year 264  month 268
        day 272  hour 276  minute 280  second 284  start 288  all 292""",
    "net_info": """card 0  mac 32  link 38  up 39  ip 40  mask 44  gateway 48
        dns 52  lease 60  received 64  sent 68  dropped 72  all 76""",
    "event": """type 0  x 4  y 8  buttons 12  mods 16  when 20  key 24
        all 32""",
    "pointer": "bits 0  mask 32  hot_x 64  hot_y 68  all 72",
    "console_view": """cells 0  goes_on 4000  row 4028  col 4032
        cursor_shown 4036  marks 4040  idle 4044  running 4048  all 4112""",
    "machine": """year 0  month 4  day 8  hour 12  minute 16  second 20
        disk_total 24  disk_free 28  memory_total 32  memory_free 36
        memory_for_programs 40  disk_changes 44  version 48  all 64""",
    "keyboard_layout": "name 0  country 8  all 48",
}
# What they are, if it isn't an int.
TYPES = {
    "dir_entry": {"name": "char[256]", "size": "unsigned", "start": "unsigned"},
    "net_info": {"card": "char[32]", "mac": "unsigned char[6]",
                 "link": "unsigned char", "up": "unsigned char",
                 "dns": "unsigned[2]",
                 **dict.fromkeys(("ip", "mask", "gateway", "lease", "received",
                                  "sent", "dropped"), "unsigned")},
    "event": {"when": "unsigned", "key": "char[8]"},
    "pointer": {"bits": "unsigned short[16]", "mask": "unsigned short[16]"},
    "console_view": {"cells": "unsigned short[25][80]",
                     "goes_on": "unsigned char[25]", "running": "char[64]"},
    "machine": {"version": "char[16]",
                **dict.fromkeys(("disk_total", "disk_free", "memory_total",
                                 "memory_free", "memory_for_programs",
                                 "disk_changes"), "unsigned")},
    "keyboard_layout": {"name": "char[8]", "country": "char[40]"},
}


def pairs(text):
    words = text.split()
    return dict(zip(words[::2], (int(n, 0) for n in words[1::2]), strict=True))


def test_the_calls_keep_their_numbers(image):
    found = {}
    for path in "user/syscall.h", "user/inet.h", "user/screen.h":
        for name, body in re.findall(
                r"static inline [^(;]*?(\w+)\([^{;]*\{(.*?)\}", header(path),
                re.S):
            for number in re.findall(r"_sys\((\d+),", body):
                found[name] = int(number)
    assert found == pairs(CALLS) | pairs(ALSO)
    # And nobody has given a number away twice.
    used = re.findall(r"#define SYS_\w+ +(\d+)", header("kernel/syscall.h"))
    assert sorted(map(int, used)) == sorted(pairs(CALLS).values())


def test_the_numbers_keep_their_meaning(image):
    headers = ["user/lib.h", "user/inet.h", "user/screen.h"]
    want = pairs(NUMBERS)
    got = numbers(headers, list(want))
    assert dict(zip(want, got)) == {k: n % 2 ** 32 for k, n in want.items()}
    for struct, parts in STRUCTS.items():
        want = pairs(parts)
        *fields, all_ = want
        assert all_ == "all"
        assert numbers(headers, layout(struct, " ".join(fields))) == \
            list(want.values()), struct
        # A text that got shorter would end somewhere else for old programs.
        same = numbers(headers, [
            f"__builtin_types_compatible_p(__typeof__(((struct {struct} *)0)"
            f"->{name}), {TYPES[struct].get(name, 'int')})" for name in fields])
        assert all(same), (struct, dict(zip(fields, same)))


def test_where_a_program_lies(image):
    """It is made for this place, and called in this way."""
    assert ". = 0x40000000;" in header("user/user.ld")
    kernel = numbers(["kernel/paging.h"], ["USER_BASE", "USER_STACK_TOP"])
    assert kernel == [0x40000000, 0x40400000]
    assert re.search(r'"int \$0x80"\s+: "=a"\(r\)\s+: "a"\(n\), "b"\(a\), '
                     r'"c"\(b\), "d"\(c\)', header("user/syscall.h"))


def test_what_is_not_known_is_refused(image):
    """If a later 1.x gives another number a meaning, this one must not do
    something else with it."""
    with VM(image, setup=lambda v: v.put("/KEEP", b"text")) as v:
        said = v.cmd("test/calls.elf")
        assert said.splitlines() == [
            "conmode 3: -1", "conmode -1: -1", "remove 2: -1", "take 2: -1",
            "connect 2: -1", "udp 2: -1", "open 4: -1", "unsaved 1: -1",
            "power 3: -1", "call 47: -1", "call 0: -1", "call 17: -1",
            "report to nowhere: -1", "report: 0"], said
        assert v.cmd("cat keep") == "text"
