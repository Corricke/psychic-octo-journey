"""Parts of OctoOS that know nothing of each other, at the same time."""

import random
import re
import socket
import struct
import threading
import time
from contextlib import contextmanager

from desktop import open_menu, place, start
from netpeer import ACK, RST, Peer, checksum, seq_diff
from octo import PROMPT, VM, utf8
from test_edit import CUT, DOWN, QUIT, UP, Editor
from test_fetch import page, web
from test_files import click
from test_games import CTRL_C, Game, Snake, shows
from test_net import echo_reply, first_numbers
from test_serve import get
from test_storage import check
from test_usb import EHCI, SLOW, XHCI

BIG = random.Random(4).randbytes(700_000)


@contextmanager
def speakers(image, *texts):
    """A machine with a program in the background for each of the texts,
    which prints it when v.speak() is called with its number. That returns
    when all of it has been printed."""
    go = [threading.Event() for _ in texts]
    done = [threading.Event() for _ in texts]

    def speaker(i):
        def answer(handler):
            go[i].wait()
            handler.wfile.write(page(texts[i]))
            handler.rfile.read(1)       # it hangs up at the end
            done[i].set()
        return answer

    with web(image, {f"/{i}": speaker(i) for i in range(len(texts))}) as v:
        for i in range(len(texts)):
            v.cmd(f"fetch {v.url}/{i} &")
        v.wait_for(lambda: len(v.asked) == len(texts), 30)

        def speak(i):
            go[i].set()
            assert done[i].wait(30), v.tail()
        v.speak = speak
        yield v


def test_the_line_is_shown_again_after_others_have_printed(image):
    def rows():
        return [row for row in v.screen() if row]

    with speakers(image, b"GET / 200 OK\n", b"three\nrows, not ended",
                  b"more\n", b"\x1b[?1049h\x1b[31mred\n",
                  b"\x1b[?1049hblue\n") as v:
        v.send("rm notse")
        v.expect("rm notse")
        v.speak(0)
        v.send("\x7f\x7fes.txt")
        v.wait_for(lambda: rows()[-2:] == ["octo:/> rm notseGET / 200 OK",
                                          "octo:/> rm notes.txt"])
        v.mark = len(v.out)
        v.send("\x03")
        v.expect(PROMPT)

        # In the middle of a line that takes two rows.
        text = "x" * 90
        v.send("echo " + text + "\x1b[D" * 85)
        v.wait_for(lambda: rows()[-1] == "x" * 23)
        v.speak(1)
        v.send("y")
        line = "octo:/> echo xxxxxy" + "x" * 85
        v.wait_for(lambda: rows()[-2:] == [line[:80], line[80:]])
        v.mark = len(v.out)
        v.send("\r")
        v.expect("\nxxxxxy" + "x" * 85 + "\r\n")
        v.expect(PROMPT)

        # Without a key that changes something, there is Ctrl-L.
        v.send("echo so")
        v.expect("echo so")
        v.speak(2)
        v.send("\x0c")
        v.wait_for(lambda: rows()[-2:] == ["octo:/> echo somore",
                                          "octo:/> echo so"])
        v.send("\x0c")
        v.wait_for(lambda: rows()[-2:] == ["octo:/> echo so"] * 2)

        # The line is on the first screen.
        v.speak(3)
        v.send("on")
        v.wait_for(lambda: rows()[-2:] == ["octo:/> echo so",
                                          "octo:/> echo soon"])

        # So is what the shell says about a program.
        v.mark = len(v.out)
        v.send("\rgreet\r")
        v.expect("name? ")
        v.speak(4)
        v.send(CTRL_C)
        v.expect(PROMPT)
        assert any("^C" in row for row in rows()[-3:]), rows()


def test_tab_while_others_print(image):
    """What comes during the search isn't between the word and its rest."""
    with VM(image, setup=lambda v: v.put("/big", b"grep\n" * 40_000)) as v:
        v.send("grep e big &\r")
        v.expect("grep\r\ngrep\r\n", 60)
        v.send("wc lor\t")
        v.expect("octo:/> \x1b[?2004hwc lor\b\b\blorem.txt ")


def test_what_is_printed_while_a_program_has_the_screen(image):
    """It waits, whatever it is, and comes in full lines and characters. It
    is the end of it if it is a lot."""
    spoil = "\x1b[?1049l\x1b[?25l\x1b[2J\x1b[H\x1b[30m"
    line = "\x1b[31mgr\u00fcn\x1b[1;32m rot \u20ac\x1b[0m"
    lots = spoil + f"{line}\n" * 1000 + spoil + "the end"
    said = (lots.encode(), b"one\ntwo", b"three\n", b"four\n",
            "\u00fc".encode() * 3000 + b"x")   # of 4096, the first is half
    with speakers(image, *said) as v:
        def held(i, *keys):
            """What comes when the program in front gets these keys."""
            before, v.mark = v.screen(), len(v.out)
            v.speak(i)
            assert v.screen() == before
            assert said[i][-7:].strip() not in v.out[v.mark:]
            v.send("".join(keys))

        e = Editor(v, "lorem.txt")
        e.type("a", UP)
        e.at(1, 2)
        held(0, QUIT, "n")
        out = v.expect("the end\r\n").encode("latin1").decode()
        first, *lines, last, _ = out.split("...\n")[1].split("\n")
        assert {first, *lines} == {"gr\u00fcn rot \u20ac"} and last == "the end"
        assert 3900 < len("\n".join(lines).encode()) < 4096
        v.expect(PROMPT)

        v.send("more lorem.txt\r")
        v.expect("quit)")
        held(1, "\r")
        v.expect("\x1b[Kone\r\ntwo\r\nline 24 of ")
        v.expect("quit)")
        v.send("q")
        v.expect(PROMPT)

        # Programs that end without cleaning up, or are killed.
        v.send("cat lorem.txt | test/raw.elf\r")
        v.expect("raw: 0\r\n")
        held(2, "x")
        v.expect("key 78\r\n")
        v.expect("three\r\n")
        v.expect(PROMPT)
        v.send("cat lorem.txt | more\r")
        v.expect("quit)")
        held(3, "\x1c")
        v.expect("\r\nfour\r\n^C\r\n")
        v.expect(PROMPT)
        Editor(v, "lorem.txt")
        held(4, "\x1c")
        out = v.expect(PROMPT).encode("latin1").decode()
        assert "...\n" + "\u00fc" * 2047 + "x\n" in out, out
        # On the screen that stays.
        assert any("\u00fcx" in row for row in v.screen()), v.screen()


def test_what_others_print_during_a_game(image):
    """The game doesn't notice, and afterwards it is there."""
    with speakers(image, b"said\n") as v:
        g = Game(v, "snake -t -s 7")
        v.speak(0)
        shows(g, Snake(7))
        assert b"said" not in v.out
        v.send(CTRL_C)
        v.expect("said\r\nsnake: 0 points")
        v.expect(PROMPT)


def test_editing_a_page_while_it_is_looked_at(image):
    lines = [f"line {i}" for i in range(1, 23)]
    with VM(image, args=["-nic", "user,restrict=on,"
                         "hostfwd=tcp:127.0.0.1:0-:80"],
            setup=lambda v: v.put("/p.htm", "\n".join(lines).encode())) as v:
        v.port = int(re.findall(r"127\.0\.0\.1 +(\d+)",
                                v.monitor("info usernet"))[0])
        v.send("serve &\r")
        v.expect("the files are at", 30)
        e = Editor(v, "p.htm")
        e.type(DOWN * 21)
        before = e.at(22, 1)
        for _ in range(4):
            assert get(v, "/p.htm")[0] == 200
        assert v.screen() == before
        # The line that is cut is the one that can be seen there.
        e.type(UP * (21 - v.screen().index("line 12")), CUT)
        e.wait(lambda s: "line 12" not in s)
        e.same_on_serial()
        e.save()
        e.quit()
        assert sum("GET /p.htm" in row for row in v.screen()) == 4
        v.poweroff()
        lines.remove("line 12")
        assert v.disk_file("/p.htm").decode().split("\n") == lines


def test_from_the_windows_to_the_shell(image):
    """The text screen says how to get back, whatever goes on there."""
    back = "Type 'desktop' to go back to the windows."

    def leave():
        open_menu(v, "System")
        v.click(*place(v, "Text Screen"))
        v.wait_for(v.is_text)

    with VM(image) as v:
        start(v)
        v.cmd("clear")
        leave()
        v.wait_for(lambda: v.screen()[:4] == ["octo:/>", back, "octo:/>", ""])

        start(v)
        v.send("echo ha")
        v.expect("echo ha")
        leave()
        v.wait_for(lambda: v.screen()[3:6] == ["octo:/> echo ha", back,
                                               "octo:/> echo ha"])
        assert v.cmd("lf") == "half\n"

        # The editor has the screen to itself.
        start(v)
        v.send("edit hello.txt\r")
        v.expect("Line 1  Col 1")
        leave()
        v.wait_for(lambda: any("Line 1  Col 1" in row for row in v.screen()))
        assert back not in v.screen()
        v.send(QUIT)
        v.expect(back + "\r\nocto:/> ")
        v.wait_for(lambda: back in v.screen())


def test_a_long_text_in_little_memory(image):
    """When its window is closed, there is room for other programs again."""
    def free():
        return int(re.search(r"free frames: (\d+)", v.cmd("ps"))[1])

    text = b"A line of a long text that somebody has written.\n" * 16000
    with VM(image, args=["-m", "4M"],
            setup=lambda v: v.put("/long.txt", text)) as v:
        start(v)
        click(v, "OctoOS", 2)
        v.settle()
        before = free()
        click(v, "long.txt", 2)
        place(v, "long.txt")
        assert free() < before - len(text) // 4096
        v.press("ctrl-w")
        v.settle()
        assert free() > before - 20
        v.send("edit web/guide.html\r")
        v.expect("Line 1  Col 1")
        v.send(QUIT)
        v.expect(PROMPT)


def test_a_script_does_not_stop_the_server(image):
    """Nothing in it waits for anything."""
    def setup(v):
        v.put("/long", b"echo x >> log\n" * 100 + b"echo over\n")

    with VM(image, args=["-nic", "user,restrict=on,"
                         "hostfwd=tcp:127.0.0.1:0-:80"], setup=setup) as v:
        v.port = int(re.findall(r"127\.0\.0\.1 +(\d+)",
                                v.monitor("info usernet"))[0])
        v.send("serve &\r")
        v.expect("the files are at", 30)
        v.send("do long\r")
        v.expect("do long")
        answers = 0
        while not PROMPT.search(v.out, v.mark):
            answers += get(v, "/hello.txt")[0] == 200
        assert b"\nover\r\n" in v.out and answers > 2, answers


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
