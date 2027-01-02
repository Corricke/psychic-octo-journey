#!/usr/bin/env python3
"""Does OctoOS come up in its container? This isn't one of the tests that
run.py runs, as it needs Docker: it builds the container, looks at the screen
as the page would and, if there is a Chrome, at the page itself, takes files
out of OctoOS and puts some in, shuts down with the mouse, starts it again, and
listens to a tone in the same two ways, and in the page once more after a
restart. It has a disk and a port of its own, and leaves yours alone."""

import base64
import http.client
import json
import os
import select
import shutil
import socket
import struct
import subprocess
import tempfile
import time

from desktop import OCTOPUS, ROOT, SYSTEM

PORT = os.environ.get("WEB_PORT", "18080")
HERE = f"127.0.0.1:{PORT}"
W, H = 512, 342
RATE = 32000                    # samples in a second


def compose(*command, **options):
    return subprocess.run(["docker", "compose", "-p", "octoos-test", *command],
                          cwd=ROOT, check=True, **options,
                          env={**os.environ, "WEB_PORT": PORT})


def wait_for(what, seconds=60):
    end = time.monotonic() + seconds
    while not (result := what()):
        assert time.monotonic() < end, f"no {what.__name__}"
        time.sleep(0.5)
    return result


class Screen:
    """As the page gets it: VNC in a WebSocket, all of the picture at once."""

    def __init__(self, site=HERE):
        self.sock = socket.create_connection(("127.0.0.1", int(PORT)), 10)
        key = base64.b64encode(os.urandom(16)).decode()
        self.sock.sendall(
            f"GET /screen HTTP/1.1\r\nHost: {site}\r\n"
            f"Origin: http://{site}\r\n"
            "Connection: Upgrade\r\nUpgrade: websocket\r\n"
            "Sec-WebSocket-Version: 13\r\nSec-WebSocket-Protocol: binary\r\n"
            f"Sec-WebSocket-Key: {key}\r\n\r\n".encode())
        self.file = self.sock.makefile("rb")
        self.data = b""
        self.status = int(self.file.readline().split()[1])
        while self.file.readline().strip():
            pass
        if self.status != 101:
            return
        self.send(self.read(12))        # the version
        self.read(self.read(1)[0])
        self.send(b"\1")                # no password
        assert self.read(4) == bytes(4)
        self.send(b"\1")                # others may look, too
        self.w, self.h = struct.unpack(">HH", self.read(4))
        self.read(16)
        self.read(struct.unpack(">I", self.read(4))[0])

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.sock.close()

    def send(self, data):
        self.sock.sendall(bytes([0x82, 0x80 | len(data)]) + bytes(4) + data)

    def read(self, n):
        while len(self.data) < n:
            size = self.file.read(2)[1]
            if size > 125:
                size = int.from_bytes(self.file.read(2 if size == 126 else 8))
            self.data += self.file.read(size)
        data, self.data = self.data[:n], self.data[n:]
        return data

    def picture(self):
        """In # and ., as tests/desktop.py wants it."""
        self.send(struct.pack(">BxH", 2, 1) + bytes(4))
        self.send(struct.pack(">BBHHHH", 3, 0, 0, 0, self.w, self.h))
        kind, count = struct.unpack(">BxH", self.read(4))
        assert kind == 0, kind
        rows = [bytearray(self.w) for _ in range(self.h)]
        for _ in range(count):
            x, y, w, h, encoding = struct.unpack(">HHHHi", self.read(12))
            assert encoding == 0, encoding
            for row in range(y, y + h):
                rows[row][x:x + w] = self.read(4 * w)[::4]
        return [row.translate(b"#" + b"." * 255).decode() for row in rows]

    def mouse(self, x, y, down):
        self.send(struct.pack(">BBHH", 5, down, x, y))
        time.sleep(0.2)

    def key(self, code, down):
        """The code is that of X11. For a letter, that is the letter."""
        self.send(struct.pack(">BBxxI", 4, down, code))
        time.sleep(0.05)

    def choose(self, x, y, item):
        """From the menu that is there in the bar. The first click may only
        end the welcome."""
        def menu():
            self.mouse(x, y, 1)
            found = SYSTEM.find(self.picture(), item)
            if not found:
                self.mouse(x, y, 0)
            return found

        self.mouse(x, y, 0)
        (x, y), = wait_for(menu)
        self.mouse(x, y, 1)
        self.mouse(x, y, 0)


class Speaker(Screen):
    """The other connection of the page, which has the sound."""

    def __init__(self):
        super().__init__()
        self.send(struct.pack(">BxHi", 2, 1, -259))
        self.send(struct.pack(">BBHBBI", 255, 1, 2, 0, 1, RATE))
        self.send(struct.pack(">BBH", 255, 1, 0))

    def listen(self, n):
        """What it plays next, in so many samples: is it up or down?"""
        heard, sizes = b"", []
        while len(heard) < n:
            kind, what = struct.unpack(">BxH", self.read(4))
            if kind == 0:
                self.read(12)           # yes, there will be sound
            elif what == 2:
                sizes += struct.unpack(">I", self.read(4))
                heard += self.read(sizes[-1])
        # The last piece of a tone is lost, so they are 5 ms and not 10.
        assert sorted(sizes)[len(sizes) // 2] < RATE * 0.007, sizes
        return [sample >= 128 for sample in heard]


class Chrome:
    """With the page in it, as somebody has it. What it shall do comes through
    a pipe. EAR is where the page's sound ends."""

    EAR = """
        const connect = AudioNode.prototype.connect;
        AudioNode.prototype.connect = function (to, ...more) {
            if (to === this.context.destination) {
                window.ear = new AnalyserNode(this.context,
                                              { fftSize: 16384 });
                connect.call(this, ear);
            }
            return connect.call(this, to, ...more);
        };"""

    def __init__(self):
        (to, self.to), (self.answers, answers) = os.pipe(), os.pipe()
        self.profile = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)
        self.errors = tempfile.TemporaryFile()
        # It wants them as 3 and 4, and sh doesn't know numbers above 9.
        self.process = subprocess.Popen(
            ["bash", "-c", f'exec google-chrome "$@" 3<&{to} 4>&{answers}', "",
             "--headless", "--remote-debugging-pipe", "--no-first-run",
             "--disable-background-networking",
             f"--user-data-dir={self.profile.name}"],
            pass_fds=(to, answers), stderr=self.errors)
        os.close(to)
        os.close(answers)
        self.count, self.said, self.session = 0, b"", {}
        page = self.ask("Target.createTarget", url="about:blank")
        self.session = self.ask("Target.attachToTarget", flatten=True, **page)
        self.ask("Runtime.enable")
        self.ask("Page.enable")
        self.ask("Page.addScriptToEvaluateOnNewDocument", source=self.EAR)

    def ask(self, method, **params):
        self.count += 1
        os.write(self.to, json.dumps({"id": self.count, "method": method,
                                      "params": params, **self.session}
                                     ).encode() + b"\0")
        while True:
            while b"\0" not in self.said:
                more = select.select([self.answers], [], [], 60)[0] and \
                    os.read(self.answers, 65536)
                if not more:
                    self.errors.seek(0)
                    raise AssertionError("no answer from Chrome", method,
                                         self.errors.read().decode())
                self.said += more
            said, self.said = self.said.split(b"\0", 1)
            said = json.loads(said)
            assert said.get("method") != "Runtime.exceptionThrown", said
            if said.get("id") == self.count:
                assert "result" in said, said
                return said["result"]

    def run(self, script):
        return self.ask("Runtime.evaluate", expression=script,
                        returnByValue=True)["result"].get("value")

    def click(self, x, y):
        for what in "mousePressed", "mouseReleased":
            self.ask("Input.dispatchMouseEvent", type=what, x=x, y=y,
                     button="left", clickCount=1)

    def listen(self):
        """The last half second: is it up or down?"""
        return self.run("""(() => {
            const heard = new Float32Array(16384);
            window.ear?.getFloatTimeDomainData(heard);
            return Array.from(heard, sample => sample > 0);
        })()""")

    def __enter__(self):
        return self

    def __exit__(self, *_):
        os.close(self.to)               # then it ends, and tidies up
        self.process.wait(60)
        self.profile.cleanup()


def desktop():
    """Its picture, when it is there."""
    try:
        with Screen() as s:
            if s.status == 101 and (s.w, s.h) == (W, H) and \
                    SYSTEM.find(s.picture(), "Windows"):
                return s.picture()
    except (OSError, IndexError):
        pass                            # not yet
    return None


def page():
    """Has it got the screen, once its script has run?"""
    said = subprocess.run(["google-chrome", "--headless", "--dump-dom",
                           "--disable-background-networking",
                           "--virtual-time-budget=5000", f"http://{HERE}/"],
                          capture_output=True, text=True).stdout
    return f'<canvas width="{W}" height="{H}"' in said


def ask(path, data=None, site=HERE):
    """What nginx says about a file, or about one that is sent."""
    site_of_nginx = http.client.HTTPConnection("127.0.0.1", int(PORT), 60)
    site_of_nginx.request("GET" if data is None else "PUT", path, data,
                          {"Host": site})
    answer = site_of_nginx.getresponse()
    return answer.status, answer.read()


def share():
    """The files of OctoOS, which can't be had before its window is open."""
    def address():
        return SYSTEM.find(s.picture(), f"http://localhost:{PORT}/files/")

    status, text = ask("/files/")
    assert status in (502, 504) and b"Open <b>Share</b> in" in text, text
    with Screen() as s:
        s.choose(*OCTOPUS, "Share")
        wait_for(address)
    data = os.urandom(3_000_000)
    assert ask("/files/a%20b.bin", data)[0] == 201
    assert ask("/files/Downloads/a%20b.bin") == (200, data)
    status, text = ask("/files/b.bin", bytes(30_000_000))
    assert (status, text) == \
        (507, b"There isn't enough room for it on the disk.\n"), text
    for data in None, b"x":
        status, text = ask("/files/c.txt", data, "elsewhere.example")
        assert status == 403, "any page in the world can get in"


def share_in_the_page():
    """What its button Files leads to, and one more file."""
    def there():
        return chrome.run("location.pathname + "
                          "document.querySelector('.folder')?.innerText") == \
            "/files/Downloads"

    def it_has_come():
        return chrome.run("said.textContent.trim()") == \
            "“Grüße_.txt” is in the folder Downloads now."

    with Chrome() as chrome:
        chrome.ask("Page.navigate", url=f"http://{HERE}/share.html")
        wait_for(there)
        rows = chrome.run("[...document.querySelectorAll('tr a')].map(a => "
                          "a.closest('tr').className + ' ' + a.textContent)"
                          ".join('\\n')").split("\n")
        names = [row for row in rows if row != "file Save"]
        assert names == sorted(names, key=lambda row: (
            row.startswith("file"), row.lower())), rows
        assert "folder web" in rows and "file settings" in rows, rows
        assert len(names) < len(rows) < 2 * len(names), rows
        # Even if there was no room for it when the page looked last.
        chrome.run("free = 0; put([new File(['hello'], 'Grüße?.txt')])")
        wait_for(it_has_come)
        assert ask("/files/Downloads/Gr%C3%BC%C3%9Fe_.txt") == (200, b"hello")


def shut_down():
    with Screen() as s:
        (x, y), = SYSTEM.find(s.picture(), "System")
        s.choose(x, y, "Shut Down")


def play(hertz):
    """A program in BASIC, written and started in the page."""
    def window():
        return SYSTEM.find(s.picture(), "New Program")

    with Screen() as s:
        s.choose(*OCTOPUS, "BASIC")
        wait_for(window)
        for c in b"sound %d, 999" % hertz:
            s.key(c, 1)
            s.key(c, 0)
        control, g = 0xFFE3, b"g"[0]
        for code, down in (control, 1), (g, 1), (g, 0), (control, 0):
            s.key(code, down)


def is_the_tone(heard, hertz):
    """The steps up are as far from each other as they should be."""
    up = [i for i in range(1, len(heard)) if heard[i] and not heard[i - 1]]
    return len(up) > 1 and \
        abs(RATE * (len(up) - 1) / (up[-1] - up[0]) - hertz) < hertz / 220


def ended():
    said = compose("ps", "-a", "--format", "{{.State}} {{.ExitCode}}",
                   capture_output=True, text=True).stdout
    return said.strip() == "exited 0"


def main():
    compose("up", "--build", "--detach")
    wait_for(desktop)
    with Screen("elsewhere.example") as s:
        assert s.status == 403, "any page in the world can get in"
    print("ok   the screen is there")

    if shutil.which("google-chrome"):
        wait_for(page)
        print("ok   the page shows it")
    else:
        print("--   no google-chrome to look at the page with")

    assert f"OctoOS is at http://localhost:{PORT}/" in \
        compose("logs", capture_output=True, text=True).stdout
    share()
    print("ok   files get out of OctoOS, and into it")
    if shutil.which("google-chrome"):
        share_in_the_page()
        print("ok   and the page does that, too")

    shut_down()
    wait_for(ended)
    print("ok   Shut Down ends the container")

    # A copy of the disk, and back with it, as the guide says it.
    with tempfile.TemporaryFile() as copy:
        compose("run", "--rm", "-T", "octoos", "cat", "disk.img", stdout=copy,
                stderr=subprocess.DEVNULL)
        assert os.fstat(copy.fileno()).st_size == 16 << 20
        copy.seek(0)
        compose("run", "--rm", "-T", "octoos", "sh", "-c", "cat > disk.img",
                stdin=copy, stderr=subprocess.DEVNULL)

    # The disk is one of an older version now, with a file of somebody.
    compose("run", "--rm", "-T", "octoos", "sh", "-ec", """
        dd if=/dev/zero of=disk.img bs=512 seek=1 count=256 conv=notrunc
        mdel -i disk.img@@1M ::bin/desktop.elf ::bin/roots.pem \
            ::web/page.html ::bin/server.html
        echo mine | mcopy -i disk.img@@1M - ::mine.txt
        """, stderr=subprocess.DEVNULL)
    compose("up", "--detach")
    wait_for(desktop)
    for name, text in {"mine.txt": b"mine\n", **{
            name: (ROOT / ours).read_bytes() for name, ours in (
                ("web/page.html", "web/page.html"),
                ("bin/roots.pem", "certificates/roots.pem"),
                ("bin/server.html", "user/server.html"))}}.items():
        there = compose("exec", "-T", "octoos",
                        "mcopy", "-i", "disk.img@@1M", "::" + name, "-",
                        capture_output=True).stdout
        assert there == text, (name, there)
    print("ok   an old disk is brought up to date, and keeps its files")

    play(440)
    with Speaker() as s:
        # Long enough for the pieces to be small again if QEMU had to wait.
        assert is_the_tone(s.listen(3 * RATE), 440), "another tone"
    print("ok   the speaker is heard")

    # A page has two connections, and QEMU by itself takes only 32.
    many = [Screen() for _ in range(40)]
    del many

    if shutil.which("google-chrome"):
        def page_plays_it():
            chrome.click(5, 5)          # before that it may not
            return is_the_tone(chrome.listen(), 440)

        def page_plays_again():
            return is_the_tone(chrome.listen(), 880)

        with Chrome() as chrome:
            chrome.ask("Page.navigate", url=f"http://{HERE}/")
            wait_for(page_plays_it)
            print("ok   the page plays it")

            # It is asleep, as after a silent minute, and has to connect again.
            chrome.run("ear.context.suspend()")
            compose("restart")
            wait_for(desktop)
            play(880)
            wait_for(page_plays_again)
            print("ok   and goes on after a restart")


if __name__ == "__main__":
    try:
        main()
    except BaseException:
        compose("logs")
        raise
    finally:
        compose("down", "--volumes", "--rmi", "local")
