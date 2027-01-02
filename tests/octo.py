"""Drive OctoOS inside QEMU: boot an image, type at it, read it back.

Every VM works on a private copy of the disk image, so tests can run in
parallel and can damage their disk freely.
"""

import json
import os
import re
import shutil
import socket
import subprocess
import tempfile
import threading
import time
from pathlib import Path

QEMU = os.environ.get("QEMU", "qemu-system-i386")
QEMU_ARGS = os.environ.get("QEMU_ARGS", "").split()     # -accel kvm
ROOT = Path(__file__).resolve().parent.parent
VERSION = re.search(r'VERSION "(.+)"',
                    (ROOT / "kernel/machine.h").read_text())[1]
LITTLE = "-m", "3600K"          # for programs, 1.4 MB: it is soon used up
FAT_OFFSET = 2048 * 512         # must match FAT_START in the Makefile
UTF8 = {**os.environ, "LC_ALL": "C.UTF-8"}      # for the names in mtools
stopping = False                # after Ctrl-C: no test starts another VM
LINE_END = "\x1b[?2004l"        # the terminal stops marking what is pasted
# The shell wraps a long one, as it does with the command.
PROMPT = re.compile(rb"octo:(?:[^\r\n>]|\r\n)*>(?:\r\n)? ")


def the_users_disk(v):
    """For setup: what is on os.img, and not on the image for the tests."""
    shutil.copyfile(ROOT / "os.img", v.img)


class Timeout(AssertionError):
    pass


def utf8(text):
    """Text as send() and cmd() take and return it, a character per byte."""
    return text.encode().decode("latin1")


class VM:
    def __init__(self, image, args=(), setup=None, wait=True,
                 drive="-drive format=raw,file={}", serial="stdio", fds=()):
        """setup(vm) runs before the first boot, to prepare the disk.
        wait=False returns without waiting for a prompt on the serial port."""
        self.dir = tempfile.mkdtemp(prefix="octo-")
        self.image = image      # as it was built
        self.map = os.path.join(os.path.dirname(image), "kernel.map")
        self.img = os.path.join(self.dir, "disk.img")
        shutil.copyfile(image, self.img)
        self.args = [*drive.format(self.img, dir=self.dir).split(), "-serial", serial,
                     "-display", "none", "-no-reboot", *QEMU_ARGS, *args]
        self.proc = self.mon = self.qmp_file = None
        self.out = bytearray()  # what comes from the machine
        self.mark = 0           # everything before this has been consumed
        self.fds = fds          # more files for QEMU, such as sockets
        try:
            if setup:
                setup(self)
            self.start(wait)
        except BaseException:
            self.close()
            raise

    # ---- lifecycle ---------------------------------------------------

    def start(self, wait=True):
        """Power on (again), keeping whatever is on the disk."""
        if stopping:
            raise InterruptedError("the tests are being stopped")
        self.out = bytearray()
        self.mark = 0
        mon, qmp = (os.path.join(self.dir, name) for name in ("mon", "qmp"))
        for path in mon, qmp:
            if os.path.exists(path):
                os.unlink(path)
        self.proc = subprocess.Popen(
            [QEMU, "-monitor", f"unix:{mon},server,nowait",
             "-qmp", f"unix:{qmp},server,nowait", *self.args],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT, pass_fds=self.fds)
        threading.Thread(target=self._pump, args=(self.proc, self.out),
                         daemon=True).start()
        self.mon_path, self.qmp_path = mon, qmp
        self.mon = self.qmp_file = None
        if wait:
            self.expect(PROMPT, 30)

    @staticmethod
    def _pump(proc, out):
        while chunk := os.read(proc.stdout.fileno(), 4096):
            out.extend(chunk)

    def alive(self):
        return self.proc.poll() is None

    def poweroff(self, timeout=10):
        """Shut down from the shell; the machine must really power off."""
        self.send("shutdown\r")
        try:
            self.proc.wait(timeout)
        except subprocess.TimeoutExpired:
            raise Timeout("machine did not power off\n" + self.tail())

    def close(self):
        if self.proc and self.alive():
            self.proc.kill()
        if self.proc:
            self.proc.wait()
        if self.mon:
            self.mon.close()
        if self.qmp_file:
            self.qmp_file.close()
        shutil.rmtree(self.dir, ignore_errors=True)

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    # ---- serial console ----------------------------------------------

    def tail(self, n=1500):
        return bytes(self.out[-n:]).decode("latin1").replace("\r", "")

    def send(self, data):
        if isinstance(data, str):
            data = data.encode("latin1")
        self.proc.stdin.write(data)
        self.proc.stdin.flush()

    def expect(self, pattern, timeout=10):
        """Wait for a pattern in unread output; returns the text up to and
        including the match, and consumes it."""
        if isinstance(pattern, str):
            pattern = re.compile(re.escape(pattern.encode("latin1")))
        deadline = time.time() + timeout
        while True:
            dead = not self.alive()
            m = pattern.search(self.out, self.mark)
            if m:
                text = bytes(self.out[self.mark:m.end()])
                self.mark = m.end()
                return text.decode("latin1").replace("\r", "")
            if dead or time.time() > deadline:
                why = "machine died" if dead else "timed out"
                raise Timeout(f"{why} waiting for {pattern.pattern!r}; "
                              f"last output:\n{self.tail()}")
            time.sleep(0.01)

    def wait_for(self, condition, timeout=10):
        """Wait until condition() is true, whatever has been consumed."""
        deadline = time.time() + timeout
        while not condition():
            if time.time() > deadline or not self.alive():
                raise Timeout("condition not met; last output:\n" +
                              self.tail())
            time.sleep(0.01)

    def cmd(self, line, timeout=10):
        """Run a shell command; returns its output without echo or prompt.
        The shell shows its prompt and the line again if something in the
        background has printed, so the command begins where the line ends."""
        self.mark = len(self.out)
        self.send(line + "\r")
        self.expect(LINE_END, timeout)
        text = self.expect(PROMPT, timeout)
        return text[text.index("\n") + 1:text.rindex("octo:")]

    def prompt_until(self, condition):
        """Wait until condition() is true, with one prompt after the other.
        The shell tells only before a prompt that a program in the background
        has ended, and one that has printed all it has to say may not quite
        have ended yet."""
        def asked():
            if condition():
                return True
            self.cmd("")
            return condition()
        self.wait_for(asked)

    def spin(self):
        """Start a program that only computes, in the background, and wait
        until it has said so. Returns its number."""
        start = len(self.out)
        self.send("test/spin.elf &\r")
        self.wait_for(lambda: b"spinning\r\n" in self.out[start:] and
                      PROMPT.search(self.out, start), 30)
        self.mark = len(self.out)
        return re.search(rb"\n\[(\d+)\]", self.out[start:])[1].decode()

    def files_to_hold(self):
        """For hold_memory, while the machine is off."""
        self.put("/hold64", bytes(70_000))
        self.put("/hold8", bytes(8000))

    def hold_memory(self, leave):
        """Leave the kernel only about so many KiB for itself: programs in the
        background keep files open, and it has up to 64 KiB of each in its
        memory. Returns the numbers of these programs."""
        numbers = []
        for size in 64, 8:
            while True:
                free = int(re.search(r"largest free: (\d+)",
                                     self.cmd("heap", 30))[1])
                # Each program takes some as well, and so does each file.
                n = min((free - leave - 24) // (size + 2), 13)
                if n <= 0:
                    break
                start = len(self.out)
                self.cmd(f"test/hold.elf {n} /hold{size} &", 60)
                self.wait_for(lambda: b"holds %d\r\n" % n in
                              self.out[start:], 30)
                numbers += re.findall(r"\n\[(\d+)\] test/hold",
                                      self.out[start:].decode("latin1"))
        return numbers

    def run_for(self, seconds):
        """Let the machine run for so long. If this computer stops QEMU, that
        doesn't count: the monitor says nothing until it goes on."""
        for _ in range(round(seconds / 0.02)):
            time.sleep(0.02)
            self.monitor("info status")

    # ---- keyboard and screen -------------------------------------------

    def monitor(self, command):
        """Run QEMU monitor commands, one in a line, and return the output."""
        if not self.mon:
            self.mon = socket.socket(socket.AF_UNIX)
            self.mon.settimeout(10)
            self.wait_for(lambda: self.mon.connect_ex(self.mon_path) == 0)
            self._mon_read()
        self.mon.sendall(command.encode() + b"\n")
        return self._mon_read(command.count("\n") + 1)

    def _mon_read(self, prompts=1):
        data = b""
        while data.count(b"(qemu) ") < prompts:
            chunk = self.mon.recv(4096)
            if not chunk:
                break
            data += chunk
        return data.decode("latin1")

    def keys(self, *names, pause=0.05):
        """Press PS/2 keys by QEMU name ('a', 'ret', 'ctrl-c', 'up')."""
        for name in names:
            self.monitor(f"sendkey {name} {pause * 400:.0f}")
            time.sleep(pause)

    def screen(self):
        """The VGA text screen as 25 strings."""
        path = os.path.join(self.dir, "vga")
        self.monitor(f'pmemsave 0xb8000 4000 "{path}"')
        with open(path, "rb") as f:
            cells = f.read()[::2].decode("cp437")
        return [cells[i:i + 80].rstrip() for i in range(0, 2000, 80)]

    def vga_register(self, port, index):
        """One of the VGA's registers. The kernel uses the same ports at any
        tick, so stop it, and leave them as they were."""
        def read(port):
            return int(self.monitor(f"i /b {port}").split("= ")[1].split()[0],
                       16)
        self.monitor("stop")
        chosen = read(port)
        self.monitor(f"o /b {port} {index}")
        value = read(port + 1)
        self.monitor(f"o /b {port} {chosen}")
        self.monitor("cont")
        return value

    def cursor_register(self, index):
        return self.vga_register(0x3D4, index)

    # ---- the screen as a picture, and the mouse --------------------------

    def dump(self):
        """The screen as it is, whatever it shows: width, height and the
        bytes for red, green and blue of every dot."""
        path = os.path.join(self.dir, "dump")
        self.monitor(f'screendump "{path}"')
        with open(path, "rb") as f:
            kind, size, depth, dots = f.read().split(b"\n", 3)
        assert (kind, depth) == (b"P6", b"255"), (kind, depth)
        return (*map(int, size.split()), dots)

    def is_text(self):
        """Is the text there, and all of it? While the screen changes, it is
        dark: that is a bit in a register, which QEMU doesn't show."""
        return self.dump()[:2] == (720, 400) and \
            not self.vga_register(0x3C4, 1) & 0x20

    def picture(self):
        """The 342 rows of the picture, as strings of 512: # is black and
        . is white. See settle."""
        width, height, dots = self.dump()
        assert (width, height) == (512, 342), f"it is {width}x{height}"
        assert set(dots) <= {0, 255} and dots[::3] == dots[1::3] == dots[2::3]
        rows = dots[::3].translate(bytes([ord("#")]) + b"." * 255).decode()
        return [rows[i:i + 512] for i in range(0, 512 * 342, 512)]

    def screen_state(self):
        """What the kernel knows, from its memory: where the pointer is, which
        buttons are down, how many keys and clicks have come, and at how many
        ticks the program with the screen had nothing left to do."""
        if not hasattr(self, "state_at"):
            with open(self.map) as f:
                self.state_at = re.search(r"(0x\w+) +screen_state\n",
                                          f.read())[1]
        said = self.monitor(f"xp /5dw {self.state_at}")
        numbers = [int(n) for line in re.findall(r"[0-9a-f]+: (.*)", said)
                   for n in line.split()]
        return dict(zip(("x", "y", "buttons", "queued", "quiet"), numbers,
                        strict=True))

    def pointer(self):
        state = self.screen_state()
        return state["x"], state["y"]

    def settle(self, ticks=2, timeout=20):
        """Wait until the program that has the screen has done all that there
        is to do, and sleeps in next_event (not in sleep). Then the picture
        stays as it is. Of what was typed on the serial port, only that counts
        to which the shell or a program has reacted: expect that first. A
        higher number of ticks gives it a rest."""
        start = self.screen_state()["quiet"]
        self.wait_for(lambda: self.screen_state()["quiet"] - start >= ticks,
                      timeout)

    def move_to(self, x, y):
        """Move the mouse until the pointer is at this dot."""
        while (at := self.pointer()) != (x, y):
            # QEMU has room for five packets, so one after the other.
            step = [max(-100, min(100, to - now))
                    for to, now in zip((x, y), at)]
            goal = at[0] + step[0], at[1] + step[1]
            self.monitor("mouse_move {} {}".format(*step))
            self.wait_for(lambda: self.pointer() == goal)

    def button(self, down):
        """Press the left mouse button (1), or let it go (0). 2 is the right
        one, and 3 both."""
        self.monitor(f"mouse_button {down}")
        self.wait_for(lambda: self.screen_state()["buttons"] == down)

    def click(self, x, y, times=1):
        """Click there, or twice, so fast that nobody could take it for two
        clicks, however slow this computer is."""
        self.move_to(x, y)
        before = self.screen_state()["queued"]
        self.monitor("\n".join(["mouse_button 1", "mouse_button 0"] * times))
        self.wait_for(lambda: self.screen_state()["queued"] ==
                      before + 2 * times)

    def drag(self, x, y, to_x, to_y):
        self.move_to(x, y)
        self.button(1)
        self.move_to(to_x, to_y)
        self.button(0)

    def press(self, *names):
        """Press PS/2 keys, as keys() does, and wait until the program with
        the screen could get them. Each has to be one that types something."""
        for name in names:
            before = self.screen_state()["queued"]
            self.monitor(f"sendkey {name} 20")
            self.wait_for(lambda: self.screen_state()["queued"] > before)

    def qmp(self, command, **arguments):
        """The other monitor of QEMU, for what the first one can't do."""
        if not self.qmp_file:
            with socket.socket(socket.AF_UNIX) as qmp:
                qmp.settimeout(10)
                self.wait_for(lambda: qmp.connect_ex(self.qmp_path) == 0)
                self.qmp_file = qmp.makefile("rw")
            self.qmp_file.readline()
            self.qmp("qmp_capabilities")
        json.dump({"execute": command, "arguments": arguments}, self.qmp_file)
        self.qmp_file.flush()
        while "event" in (answer := json.loads(self.qmp_file.readline())):
            pass
        return answer["return"]

    def host_pointer(self, x, y, button=None):
        """Where the pointer of the computer is in QEMU's window, if there was
        one, and whether its left button is pressed or let go."""
        events = [{"type": "abs", "data": {"axis": axis,
                                           "value": v * 0x7FFF // size}}
                  for axis, v, size in (("x", x, 512), ("y", y, 342))]
        if button is not None:
            events.append({"type": "btn", "data": {"button": "left",
                                                   "down": bool(button)}})
        self.qmp("input-send-event", events=events)

    def key(self, name, down):
        """Press a key and hold it, or let it go."""
        self.qmp("input-send-event", events=[
            {"type": "key", "data": {"down": bool(down), "key": {
                "type": "qcode", "data": name}}}])

    # ---- disk, from the outside ------------------------------------------

    def fsck(self):
        """(clean?, report) for the FAT partition. Power off first."""
        part = os.path.join(self.dir, "fat.img")
        with open(self.img, "rb") as src, open(part, "wb") as dst:
            src.seek(FAT_OFFSET)
            shutil.copyfileobj(src, dst)
        r = subprocess.run(["fsck.fat", "-n", part], capture_output=True,
                           text=True)
        return r.returncode == 0, r.stdout + r.stderr

    def mtools(self, tool, *args, data=None):
        """Run an mtools command on the partition. Only while it's off."""
        r = subprocess.run([tool, "-i", f"{self.img}@@{FAT_OFFSET}", *args],
                           input=data, capture_output=True, env=UTF8)
        assert r.returncode == 0, (tool, args, r.stderr)
        return r.stdout

    def put(self, path, data):
        self.mtools("mcopy", "-o", "-", "::" + path, data=data)

    def poke(self, offset, data):
        """Overwrite raw bytes of the partition. Only while it's off."""
        with open(self.img, "r+b") as f:
            f.seek(FAT_OFFSET + offset)
            f.write(data)

    def disk_file(self, path):
        """A file's contents as read by mtools, or None."""
        r = subprocess.run(["mtype", "-i", f"{self.img}@@{FAT_OFFSET}",
                            "::" + path], capture_output=True, env=UTF8)
        return r.stdout if r.returncode == 0 else None
