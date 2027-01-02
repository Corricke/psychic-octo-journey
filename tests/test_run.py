"""The program that runs the tests."""

import os
import select
import signal
import subprocess
import sys
import tempfile
import time
from pathlib import Path

from octo import QEMU


def test_ctrl_c(image):
    """After it no test starts another machine, even if the signal came
    when it had none that could die from it. (Only run.py gets it here.)"""
    with tempfile.TemporaryDirectory(prefix="octo-") as d:
        log, qemu, seen = Path(d, "log"), Path(d, "qemu"), Path(d, "seen")
        log.touch()
        # The first machine waits until run.py says that it is stopping, so
        # that a slow computer doesn't come to the second one before.
        qemu.write_text(f'#!/bin/sh\necho >> "{log}"\n'
                        f'until [ -e "{seen}" ]; do sleep 0.01; done\n'
                        f'exec {QEMU} "$@"\n')
        qemu.chmod(0o755)
        p = subprocess.Popen(
            [sys.executable, Path(__file__).with_name("run.py"), image,
             "basics.files_persist_across_reboot"], stdout=subprocess.PIPE,
            text=True,
            # That one test is all, also if these are only a part of them.
            env={**os.environ, "QEMU": str(qemu), "TEST_PART": "1/1"},
            # Even if these tests run where Ctrl-C is ignored ('make test &').
            preexec_fn=lambda: signal.signal(signal.SIGINT, signal.SIG_DFL))
        while not log.read_text():
            assert p.poll() is None, p.stdout.read()
            time.sleep(0.01)
        p.send_signal(signal.SIGINT)
        try:
            assert select.select([p.stdout], [], [], 20)[0], "it goes on"
        finally:
            seen.touch()
        said = p.communicate(timeout=60)[0]
        assert p.returncode == 130 and "stopping" in said, said
        assert log.read_text() == "\n"
