"""Parts of OctoOS that know nothing of each other, at the same time."""

import random
import re
import socket
import struct
import time

from netpeer import ACK, RST, Peer, checksum, seq_diff
from octo import PROMPT, VM, utf8
from test_fetch import page, web
from test_net import echo_reply, first_numbers
from test_storage import check
from test_usb import EHCI, SLOW, XHCI

BIG = random.Random(4).randbytes(700_000)


def slowly(data):
    def answer(handler):
        handler.wfile.write(page(b"", f"Content-Length: {len(data)}",
                                 length=False))
        for i in range(0, len(data), 7000):
            handler.wfile.write(data[i:i + 7000])
            time.sleep(0.005)
    return answer


def test_network_and_usb_stick(image):
    """The BIOS has the machine again and again, for as long as it takes to
    read or write some sectors. It knows nothing of the network card, which
    may even use the same interrupt."""
    def setup(v):
        v.put("/COPY", BIG)

    for drive, card in (EHCI, "e1000"), (EHCI, "rtl8139"), (XHCI, "e1000"):
        with web(image, {"/big": slowly(BIG)}, nic="user,model=" + card,
                 setup=setup, drive=drive) as v:
            assert "BIOS drive" in v.cmd("disk")
            assert ("8139" in v.cmd("net", 30)) == (card == "rtl8139")
            for i in range(3):
                v.cmd(f"fetch {v.url}/big got{i} > said{i} &")
            for _ in range(2):
                out = v.cmd("cp copy again", 60)
                assert "700000 bytes copied\n" in out, out
                # One can get lost, if the card has no more room for it.
                out = v.cmd("ping 10.0.2.2 -n 3", 60)
                assert re.search("[123] of 3 answered", out), out
            for i in range(3):
                while v.cmd(f"cat said{i}", 60) != "700000 bytes saved\n":
                    time.sleep(0.2)
            check(v)
            for i in range(3):
                assert v.disk_file(f"/got{i}") == BIG, (drive, i)
            assert v.disk_file("/again") == BIG, drive


def test_the_clock_while_the_bios_has_the_machine(image):
    """TCP takes its first numbers from the clock, 16 for each microsecond.
    There is a higher one every time, but they don't run ahead, either."""
    with Peer() as p, VM(image, args=p.args, fds=p.fds, drive=XHCI) as v:
        v.send("test/tcp.elf listen 7 c &\r")
        v.expect("listening", 30)
        began, found = time.time(), first_numbers(p, 40001)
        v.send("test/storm.elf\r")      # it writes small files
        while b"storm: " not in v.out:
            found += first_numbers(p, 40001, 2)
        v.expect("storm: finished")
        took = time.time() - began
        steps = [seq_diff(b, a) for a, b in zip(found, found[1:])]
        assert min(steps) > 0, [s for s in steps if s <= 0]
        assert sum(steps) / 16e6 < took * 1.02 + 0.5


def test_a_script_that_uses_everything(image):
    text = "Grüße aus dem Netz: Größe 5 €\n"
    startup = """\
keys de
ping 10.0.2.2 -n 1 | grep -i answered > da.txt
fetch {url}/%C3%9C "Grüße vom Ü.txt"
cat "GRÜßE VOM ü.txt" | grep -i GRÖß
sleep 0.2
fetch {url}/gone "Grüße vom Ü.txt"
echo done
"""
    pages = {"/%C3%9C": page(text.encode())}
    for drive in "-drive format=raw,file={}", XHCI:
        with web(image, pages, drive=drive) as v:
            v.poweroff()
            v.put("/startup", startup.format(url=v.url).encode())
            v.start(wait=False)
            out = v.expect("done\r\n", 60) + v.expect(PROMPT)
            assert utf8(text) in out, out
            assert "404" in out, out
            assert v.cmd("cat da.txt").startswith("1 of 1 answered"), out
            v.keys("minus")                 # which is a sharp s in German
            v.expect(utf8("ß"))
            v.keys("backspace")
            assert v.cmd(utf8("cat 'grüße vom ü.txt'")) == utf8(text)
            check(v)


def test_stopping_a_script_that_waits_for_the_network(image):
    def never(handler):
        handler.rfile.read(1)

    with web(image, {"/never": never}) as v:
        v.poweroff()
        v.put("/wait", f"echo a\nfetch {v.url}/never\necho b\n".encode())
        v.start()
        for _ in range(3):
            v.send("do wait\r")
            v.expect("a\r\n")
            time.sleep(1.5)             # the first use takes about a second
            v.send("\x03")
            v.expect("wait: stopped at line 2")
            v.expect(PROMPT)
            assert "fetch" not in v.cmd("ps")


def test_waiting_for_a_connection_as_for_a_key(image):
    """A socket can be a program's input, too."""
    with socket.create_server(("127.0.0.1", 0)) as server, \
            web(image, {}) as v:
        port = server.getsockname()[1]
        server.settimeout(30)
        for ticks, after, want in ((0, None, "waitkey 0 after"),
                                   (30, None, "waitkey 0 after 3"),
                                   (2000, b"hi", "waitkey 1 after"),
                                   ("-", b"hi", "waitkey 1 after"),
                                   (2000, b"", "waitkey 1 after")):
            v.send(f"test/timing.elf n {ticks} {port}\r")
            other, _ = server.accept()
            with other:
                v.expect("waiting")
                time.sleep(0.2)
                if after:
                    other.sendall(after)
                elif after == b"":
                    other.shutdown(socket.SHUT_WR)
                v.expect(want)
                if after is not None:
                    v.expect("read 2: 68 69 " if after else "read 0: ")
                v.expect(PROMPT)


def test_the_network_while_the_shell_waits_after_a_tab(image):
    """For 30 ms, as it could be part of a paste. Others have their turns
    meanwhile, so a ping is answered at once."""
    with Peer() as p, VM(image, args=p.args, fds=p.fds) as v:
        v.cmd("net", 30)
        for _ in range(5):              # on a busy computer it takes longer
            took = []
            for i in range(9):
                v.send("hel\t")
                v.expect("hel")
                start, before = len(p.frames), time.time()
                p.ping_guest(77, i)
                echo_reply(p, i, start)
                took.append(time.time() - before)
                v.send("\x15")          # Ctrl-U
                v.expect("   \b\b\b")
            if sorted(took)[4] < 0.01:
                break
        assert sorted(took)[4] < 0.01, took


class Neighbour(Peer):
    """With the address that test/timing.elf connects to."""
    IP, GUEST = "10.0.2.2", "10.0.2.15"


def test_an_answer_that_comes_while_the_disk_is_busy(image):
    """Nobody can run then. If the time to wait is over afterwards, it still
    counts that the answer was there before."""
    def is_ping(frame):
        return frame[12:14] == b"\x08\x00" and frame[23] == 1 and frame

    big = BIG + BIG[:340_000]
    with Neighbour(ping=False) as p, \
            VM(image, args=p.args, fds=p.fds, drive=SLOW,
               setup=lambda v: v.put("/BIG", big)) as v:
        # The network's task gets a later place than the programs below. So
        # they have their turn before it when the disk is done.
        idle = [re.search(r"\[(\d+)\]", v.cmd("sleep 1000 &"))[1]
                for _ in range(2)]
        v.cmd("net", 30)
        for pid in idle:
            v.cmd("kill " + pid)
        p.listen(9)
        for i in range(2):
            # Each of them waits for two seconds, and the disk takes four.
            start, began = len(p.frames), time.time()
            v.cmd("test/tcp.elf 10.0.2.2 9 p200 > said0 &")
            callers = [p.accept(9, skip=2 * i).handshake()]
            v.cmd("test/timing.elf n 200 9 > said1 &")
            callers.append(p.accept(9, skip=2 * i + 1).handshake())
            v.cmd("ping 10.0.2.2 -n 1 > said2 &")
            question = p.wait(is_ping, start=start)
            v.send("cat big > again\r")
            time.sleep(0.3)
            data = b"\0\0\0\0" + question[38:]
            p.send(p.ipv4(1, data[:2] + struct.pack(">H", checksum(data)) +
                          data[4:]))
            for t in callers:
                t.send(ACK, b"hi")
            in_time = time.time() - began < 2
            v.expect(PROMPT, 60)
            v.wait_for(lambda: v.cmd("ps").count("\n") == 4)       # all gone
            for n, want in enumerate(("connected\nready\n", "waitkey 1 after",
                                      "1 of 1 answered")):
                out = v.cmd(f"cat said{n}")
                assert want in out or not in_time, out
            for t in callers:
                t.send(RST | ACK)
