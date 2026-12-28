#!/usr/bin/env python3
"""Run the OctoOS boot tests: tests/run.py <image> [name-substring]

The environment can name another QEMU, and more arguments for it in
QEMU_ARGS: "-accel kvm -cpu host" tests on the real CPU. TEST_JOBS is how
many tests run at the same time, normally one per processor.

Tests are the test_* functions in tests/test_*.py. Each takes the image
path, boots its own virtual machines from it, and fails by raising.
"""

import importlib
import os
import sys
import time
import traceback
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path


def annotate(name, error):
    """Show a failure on the page of the GitHub run, not only in its log."""
    text = error if len(error) < 3000 else error[:1000] + "\n[...]\n" + \
        error[-2000:]
    for char, code in (("%", "%25"), ("\r", "%0D"), ("\n", "%0A")):
        text = text.replace(char, code)
    print(f"::error title={name}::{text}")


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

    def run(fn):
        t0 = time.time()
        try:
            fn(image)
            return None, time.time() - t0
        except Exception:
            return traceback.format_exc(), time.time() - t0

    start, failed = time.time(), 0
    with ThreadPoolExecutor(int(os.environ.get("TEST_JOBS") or
                                os.cpu_count() or 2)) as pool:
        jobs = {pool.submit(run, fn): name for name, fn in tests}
        try:
            for job in as_completed(jobs):
                error, took = job.result()
                print(f"{'FAIL' if error else 'ok  '} {jobs[job]} "
                      f"({took:.1f}s)", flush=True)
                if error:
                    failed += 1
                    print("    " + error.replace("\n", "\n    ").rstrip())
                    if "GITHUB_ACTIONS" in os.environ:
                        annotate(jobs[job], error)
        except KeyboardInterrupt:       # the QEMUs have been told as well
            print("stopping", flush=True)
            sys.modules["octo"].stopping = True
            pool.shutdown(cancel_futures=True)
            sys.exit(130)
    print(f"{len(tests) - failed}/{len(tests)} passed "
          f"in {time.time() - start:.1f}s")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
