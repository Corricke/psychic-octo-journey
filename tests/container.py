#!/usr/bin/env python3
"""Does OctoOS come up in its container? This isn't one of the tests that
run.py runs, as it needs Docker: it builds the container, looks at the screen
as the page would and, if there is a Chrome, at the page itself, shuts down
with the mouse, and starts it again. It has a disk and a port of its own, and
leaves yours alone."""

import base64
import os
import shutil
import socket
import struct
import subprocess
import time

from desktop import ROOT, SYSTEM

PORT = os.environ.get("WEB_PORT", "18080")
HERE = f"127.0.0.1:{PORT}"
W, H = 512, 342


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
                           "--virtual-time-budget=5000", f"http://{HERE}/"],
                          capture_output=True, text=True).stdout
    return f'<canvas width="{W}" height="{H}"' in said


def shut_down():
    def menu():
        """Press on System. The first click may only end the welcome."""
        s.mouse(x, y, 1)
        found = SYSTEM.find(s.picture(), "Shut Down")
        if not found:
            s.mouse(x, y, 0)
        return found

    with Screen() as s:
        (x, y), = SYSTEM.find(s.picture(), "System")
        s.mouse(x, y, 0)
        (x, y), = wait_for(menu)
        s.mouse(x, y, 1)
        s.mouse(x, y, 0)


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

    shut_down()
    wait_for(ended)
    print("ok   Shut Down ends the container")

    # The disk is one of an older version now, with a file of somebody.
    compose("run", "--rm", "-T", "octoos", "sh", "-ec", """
        dd if=/dev/zero of=disk.img bs=512 seek=1 count=256 conv=notrunc
        mdel -i disk.img@@1M ::bin/desktop.elf
        echo mine | mcopy -i disk.img@@1M - ::mine.txt
        """, stderr=subprocess.DEVNULL)
    compose("up", "--detach")
    wait_for(desktop)
    mine = compose("exec", "-T", "octoos",
                   "mcopy", "-i", "disk.img@@1M", "::mine.txt", "-",
                   capture_output=True).stdout
    assert mine == b"mine\n", mine
    print("ok   an old disk is brought up to date, and keeps its files")


if __name__ == "__main__":
    try:
        main()
    except BaseException:
        compose("logs")
        raise
    finally:
        compose("down", "--volumes", "--rmi", "local")
