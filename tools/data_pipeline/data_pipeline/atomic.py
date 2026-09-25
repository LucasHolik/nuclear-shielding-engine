"""Write output files whole or not at all, so Ctrl-C never leaves half a file.

Every file the pipeline writes into the tree - the .bin libraries, their
manifests, the generated C++ header and the validation reports - goes through
here. Each is written to `<name>.tmp` beside its target and renamed over it
only once complete; `os.replace` is atomic within a directory on POSIX and on
Windows, so a reader sees the old file or the new one, never a torn one. The
.tmp files are removed on ANY exit from the write, Ctrl-C included, so an
interrupted run leaves nothing new in `git status`. (A hard kill - SIGKILL,
power loss - skips that clean-up; the leftover is a stray `.tmp`, never a
target.)

A GROUP of files (a .bin and the manifest that records its hash) is written
as: every temporary file first, then the renames back to back. Two renames
cannot be one atomic step, so an interrupt landing between them leaves a new
.bin beside the old manifest; the window is two system calls rather than the
manifest's whole serialisation, and the pair's own hash check
(tests/test_committed_binaries.py) goes red on it if it ever happens.
"""

from __future__ import annotations

import os
from pathlib import Path


def write_files(files: dict[Path, bytes]) -> None:
    """Write each (path, bytes) whole, the group's renames back to back, in
    the dict's order."""
    staged: list[tuple[Path, Path]] = []
    try:
        for path, data in files.items():
            path = Path(path)
            path.parent.mkdir(parents=True, exist_ok=True)
            tmp = path.with_name(path.name + ".tmp")
            staged.append((tmp, path))
            with open(tmp, "wb") as f:
                f.write(data)
                # On disk BEFORE the rename: without it a power loss can
                # persist the rename ahead of the data and leave a target
                # that is empty or short - the torn file this module exists
                # to rule out.
                f.flush()
                os.fsync(f.fileno())
        for tmp, path in staged:
            tmp.replace(path)
    finally:
        for tmp, _ in staged:
            tmp.unlink(missing_ok=True)


def write_file(path: Path, data: bytes) -> None:
    write_files({path: data})


def write_utf8(path: Path, text: str) -> None:
    """UTF-8 with the text's own "\\n" line ends on every OS. Named for what
    it writes, not `write_text`: pathlib's method of that name uses the
    locale's encoding, and tests/test_text_encoding.py scans for it."""
    write_file(path, text.encode("utf-8"))
