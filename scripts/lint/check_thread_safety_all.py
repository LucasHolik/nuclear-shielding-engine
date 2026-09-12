#!/usr/bin/env python3
"""check_thread_safety_all.py - the thread-safety checks, in one command.

WHAT THIS IS FOR, AND WHY IT IS A FIX RATHER THAN A CONVENIENCE. There are three
drivers, they run cheapest first, and a failure in one means the ones after it
are not worth running. Until this file existed that ORDER - and the three paths
- were written out in three places (.github/workflows/ci.yml, scripts/ci-linux.sh
and scripts/ci-linux-docker.sh) with nothing comparing them. The `ci parity`
case cannot: it compares job NAMES and PLATFORMS in both directions and nothing
about what a job DOES, so a fourth driver added to two of the three, or the order
changed in one, would have left it green. That is the same drift the sanitiser
flags are held to one definition to avoid - two halves agreeing on the name while
doing different things - so this file is the definition, and the three callers
call it.

What falls out of the fix is the thing that was asked for: one command to run the
thread checks without running the whole lint job (which also formats 200-odd C++
files and lints 50-odd Python ones).

THE ORDER IS THE ARGUMENT, and it is not new here - it is what the three callers
already did. The classifier's table is in-process, needs no tree and no
subprocess, and is well under a second, so a broken classifier is known BEFORE
anything reads a verdict about the engine. Then the engine itself. Then the
self-test, which drives the whole command over synthetic trees for reach and exit
codes and costs half a minute. Each is worth running only if the one before it
passed, so this STOPS AT THE FIRST FAILURE.

NO ARGUMENT PASSTHROUGH, and that is a decision rather than an omission. The
three drivers take different flags - `--no-real-tree` is the self-test's alone,
`--repo` / `--rules` / `--jobs` / `--format` the engine scan's - so a wrapper
that forwarded arguments would have to know which driver understood what, which
is the wrapper knowing more than "these three, in this order". Anything finer is
the driver, run directly: they do not stop being runnable, and the mutation
harness still invokes two of them by path.

NO DEPENDENCY PREFLIGHT OF ITS OWN, for the same reason. thread_safety's
`environment` module already refuses a missing libclang with the pip line and
exit 2, before argparse; the first driver to run hits it and says so. A second
copy of that check here would be a second sentence to keep in step with the
first.

Usage:
    scripts/lint/check_thread_safety_all.py [units|engine|selftest]

With no selector it runs all three. A selector runs one, which is what lets
ci.yml keep three separately named steps so a red run in the hosted UI still
says WHICH of the three went red.

OFF LINUX, THIS RUNS IN THE CI IMAGE, through scripts/thread-safety-docker.sh
(a Mac, or any host with Docker) or its .bat twin (Windows). Those two are
front ends and nothing more: they build the image if it is missing and run this
file inside it, passing selectors and the exit status straight through. They
add no check and no ordering, so this file stays the only definition.

EXIT STATUS IS THE FIRST FAILING DRIVER'S, unchanged - so the distinction the
checker works to keep (1 the TREE has findings, 2 the CHECKER could not run)
survives the wrapper rather than being flattened into "something failed".
"""

from __future__ import annotations

import argparse
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent

# THE DEFINITION: the three drivers, cheapest first, with the sentence each
# caller used to echo above it. WHAT a fourth would be, and in WHAT ORDER, is
# this row and nothing else for everything that calls this file BARE - both
# Linux runners, and so the gate most changes actually meet.
#
# TWO PLACES STILL HAVE TO HEAR ABOUT A FOURTH, and they are not equally loud,
# which is worth saying plainly rather than claiming a completeness this file
# does not have:
#   * the two thread-safety-docker front ends list the selectors they accept, so
#     a word they have not been taught is refused with exit 2 before Docker is
#     touched. LOUD, and on the first use.
#   * ci.yml names one step per driver - so a red hosted run still says WHICH of
#     the three went red - and that means its STEP ORDER is a second copy of the
#     order below. QUIET: a driver added here and not given a step is simply
#     never run in the hosted job (the runners still run it), and steps swapped
#     there reorder the hosted run without contradicting anything.
# The residue is ci.yml's alone and it is deliberate: the complete fix is
# teaching `ci parity` to compare job BODIES, which is a much larger idea (see
# plan_finished.txt, G2b-C0f). What this file removes is the three copies of the
# PATHS and the drift they could carry; what it leaves is one copy of the
# order, in the one caller that has a reason to enumerate the drivers at all.
DRIVERS: tuple[tuple[str, str, str], ...] = (
    ("units", "check_thread_safety_units.py", "the classifier's own table"),
    (
        "engine",
        "check_thread_safety.py",
        "the engine declares no shared mutable state",
    ),
    (
        "selftest",
        "check_thread_safety_selftest.py",
        "the checker still refuses what it claims to",
    ),
)


def run_driver(script: str, headline: str) -> int:
    """Run one driver, its output going straight to this process's streams.

    THROUGH `sys.executable` RATHER THAN THE SHEBANG: the drivers are executable
    and stay so, but a checkout on a filesystem without an executable bit (a
    Windows share, a zip export, a bind mount with `noexec`) would fail to start
    them for a reason that has nothing to do with thread safety. Naming the
    interpreter also guarantees all four processes are the same Python, which is
    what makes the version this reports true of what actually ran.
    """
    print(f"==> thread safety ({headline})", flush=True)
    return subprocess.run([sys.executable, str(HERE / script)], check=False).returncode


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(
        description=__doc__.splitlines()[0],
        epilog="With no selector, all three run cheapest first and the first "
        "failure stops the run. Pass flags to a driver by running it directly.",
    )
    parser.add_argument(
        "which",
        nargs="?",
        choices=[selector for selector, _, _ in DRIVERS],
        help="run one driver instead of all three (default: all three)",
    )
    options = parser.parse_args(argv)

    chosen = [row for row in DRIVERS if options.which in (None, row[0])]
    started = time.monotonic()
    for position, (_, script, headline) in enumerate(chosen):
        status = run_driver(script, headline)
        if status != 0:
            # STOP HERE. The drivers after this one ask questions that only mean
            # something if this one passed, and their output would bury the
            # failure a reader came for. The sentence says which of those two
            # things happened rather than claiming a stop that did not occur:
            # the last driver failing leaves nothing to stop.
            more_to_come = position + 1 < len(chosen)
            tail = (
                " - stopping, since what follows only means something if it passes."
                if more_to_come
                else "."
            )
            print(
                f"\ncheck_thread_safety_all.py: {script} failed (exit {status}){tail}",
                file=sys.stderr,
            )
            return status
    seconds = time.monotonic() - started

    # ONE SUMMARY LINE, and only when this run was the trio. A single selector's
    # driver has already printed its own last line, which says more than a
    # wrapper repeating "one of three, green" underneath it could.
    if options.which is None:
        print(
            f"thread safety, all three: {', '.join(row[2] for row in DRIVERS)} - "
            f"all green. [{seconds:.1f} s]"
        )
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
