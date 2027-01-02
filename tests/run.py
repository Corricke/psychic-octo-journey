#!/usr/bin/env python3
"""Run the OctoOS boot tests: tests/run.py <image> [name-substring]

The environment can name another QEMU, and more arguments for it in
QEMU_ARGS: "-accel kvm -cpu host" tests on the real CPU. TEST_JOBS is how
many tests run at the same time, normally one per processor. TEST_PART is for
several computers that share the work: "1/3" are the first third of the tests.

Tests are the test_* functions in tests/test_*.py. Each takes the image
path, boots its own virtual machines from it, and fails by raising.
"""

import importlib
import os
import sys
import time
import traceback
from concurrent.futures import FIRST_COMPLETED, ThreadPoolExecutor, wait
from pathlib import Path


# These take long, most of them because they wait for something. They come
# first, or one of them would still run when all others are done.
LONG = """release.the_same_source net.silence_ends_it games.winning_snake
storage.broken_off net.download_on_a_bad_line fetch.big_files usb.an_odd_bios
robust.disk_survives_concurrent_writers fetch.a_server_falls_silent
net.lease_is_extended_and_lost http.silent_servers http.nobody_on_the_way
https.servers_that_keep_us_waiting usb.a_stick_that_refuses_to_write
update.it_is_never_half_done
complete.random_lines complete.more_random_lines net.nonsense""".split()


def annotate(kind, title, text):
    """Show something on the page of the GitHub run, not only in its log."""
    if "GITHUB_ACTIONS" not in os.environ:
        return
    if len(text) > 3500:
        text = text[:1000] + "\n[...]\n" + text[-2500:]
    for char, code in (("%", "%25"), ("\r", "%0D"), ("\n", "%0A")):
        text = text.replace(char, code)
    print(f"::{kind} title={title}::{text}")


def explain(error):
    """The exception, and what the machine in the test has printed last."""
    text, tb = "".join(traceback.format_exception(error)), error.__traceback__
    while tb:
        machine = tb.tb_frame.f_locals.get("v")
        tb = tb.tb_next
        if hasattr(machine, "tail"):
            text += "\nthe machine's last output:\n" + \
                machine.tail(1000).replace("\x1b", "^[")
            break
    return text


def main():
    if len(sys.argv) not in (2, 3):
        sys.exit(__doc__)
    image, want = sys.argv[1], sys.argv[2] if len(sys.argv) == 3 else ""

    here = Path(__file__).resolve().parent
    sys.path.insert(0, str(here))
    tests = []
    for path in sorted(here.glob("test_*.py")):
        mod = importlib.import_module(path.stem)
        tests += [(f"{path.stem[5:]}.{name[5:]}", fn)
                  for name, fn in vars(mod).items()
                  if name.startswith("test_") and callable(fn)]
    tests = [t for t in tests if want in t[0]]
    if not tests:
        sys.exit(f"no tests match {want!r}")
    tests.sort(key=lambda t: not t[0].startswith(tuple(LONG)))
    # (Not for the tests that run this file themselves.)
    part, parts = map(int, os.environ.pop("TEST_PART", "1/1").split("/"))
    assert 1 <= part <= parts
    tests = tests[part - 1::parts]

    def run(fn):
        t0 = time.time()
        try:
            fn(image)
            return None, time.time() - t0
        except Exception as error:
            return explain(error), time.time() - t0

    start, failed, times = time.time(), 0, []
    with ThreadPoolExecutor(int(os.environ.get("TEST_JOBS") or
                                os.cpu_count() or 2)) as pool:
        try:
            jobs = {pool.submit(run, fn): name for name, fn in tests}
            waiting = jobs
            while waiting:
                # Never for long: a Ctrl-C that comes just when Python begins
                # to wait is only noticed when that is over.
                done, waiting = wait(waiting, 0.5, FIRST_COMPLETED)
                for job in done:
                    error, took = job.result()
                    times.append((took, jobs[job]))
                    print(f"{'FAIL' if error else 'ok  '} {jobs[job]} "
                          f"({took:.1f}s)", flush=True)
                    if error:
                        failed += 1
                        print("    " + error.replace("\n", "\n    ").rstrip())
                        annotate("error", jobs[job], error)
        except KeyboardInterrupt:       # the QEMUs have been told as well
            sys.modules["octo"].stopping = True
            print("stopping", flush=True)
            pool.shutdown(cancel_futures=True)
            sys.exit(130)
    print(f"{len(tests) - failed}/{len(tests)} passed "
          f"in {time.time() - start:.1f}s")
    annotate("notice", f"{sum(t for t, _ in times):.0f}s in all, most of it in",
             "\n".join(f"{took:6.1f}s {name}"
                       for took, name in sorted(times)[:-31:-1]))
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
