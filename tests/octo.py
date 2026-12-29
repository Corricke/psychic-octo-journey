"""Drive OctoOS inside QEMU: boot an image, type at it, read it back.

Every VM works on a private copy of the disk image, so tests can run in
parallel and can damage their disk freely.
"""

import os
import re
import shutil
import socket
import subprocess
import tempfile
import threading
import time

QEMU = os.environ.get("QEMU", "qemu-system-i386")
QEMU_ARGS = os.environ.get("QEMU_ARGS", "").split()     # -accel kvm
FAT_OFFSET = 2048 * 512         # must match FAT_START in the Makefile
UTF8 = {**os.environ, "LC_ALL": "C.UTF-8"}      # for the names in mtools
stopping = False                # after Ctrl-C: no test starts another VM
LINE_END = "\x1b[?2004l"        # the terminal stops marking what is pasted
# The shell wraps a long one, as it does with the command.
PROMPT = re.compile(rb"octo:(?:[^\r\n>]|\r\n)*>(?:\r\n)? ")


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
        self.img = os.path.join(self.dir, "disk.img")
        shutil.copyfile(image, self.img)
        self.args = [*drive.format(self.img, dir=self.dir).split(), "-serial", serial,
                     "-display", "none", "-no-reboot", *QEMU_ARGS, *args]
        self.proc = self.mon = None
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
        mon = os.path.join(self.dir, "mon")
        if os.path.exists(mon):
            os.unlink(mon)
        self.proc = subprocess.Popen(
            [QEMU, "-monitor", f"unix:{mon},server,nowait", *self.args],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT, pass_fds=self.fds)
        threading.Thread(target=self._pump, args=(self.proc, self.out),
                         daemon=True).start()
        self.mon_path = mon
        self.mon = None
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

    def spin(self):
        """Start a program that only computes, in the background, and wait
        until it has said so. Returns its number."""
        start = len(self.out)
        self.send("test/spin.elf &\r")
        self.wait_for(lambda: b"spinning\r\n" in self.out[start:] and
                      PROMPT.search(self.out, start), 30)
        self.mark = len(self.out)
        return re.search(rb"\n\[(\d+)\]", self.out[start:])[1].decode()

    def run_for(self, seconds):
        """Let the machine run for so long. If this computer stops QEMU, that
        doesn't count: the monitor says nothing until it goes on."""
        for _ in range(round(seconds / 0.02)):
            time.sleep(0.02)
            self.monitor("info status")

    # ---- keyboard and screen -------------------------------------------

    def monitor(self, command):
        """Run a QEMU monitor command and return its output."""
        if not self.mon:
            self.mon = socket.socket(socket.AF_UNIX)
            self.mon.settimeout(10)
            self.wait_for(lambda: self.mon.connect_ex(self.mon_path) == 0)
            self._mon_read()
        self.mon.sendall(command.encode() + b"\n")
        return self._mon_read()

    def _mon_read(self):
        data = b""
        while not data.endswith(b"(qemu) "):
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

    def cursor_register(self, index):
        """One of the VGA's registers for the cursor. The kernel uses the same
        ports at any tick, so stop it, and leave them as they were."""
        def read(port):
            return int(self.monitor(f"i /b {port}").split("= ")[1].split()[0],
                       16)
        self.monitor("stop")
        chosen = read(0x3D4)
        self.monitor(f"o /b 0x3d4 {index}")
        value = read(0x3D5)
        self.monitor(f"o /b 0x3d4 {chosen}")
        self.monitor("cont")
        return value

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
