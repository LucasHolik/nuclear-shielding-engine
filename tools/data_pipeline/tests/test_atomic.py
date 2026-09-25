"""`atomic.py`: every file the pipeline writes into the tree is written whole or
not at all, and an interrupted write leaves no `.tmp` behind.

The interruptions are simulated at the two places a real Ctrl-C can land: while
the temporary files are being written, and between the renames of a group.
"""

import json
from pathlib import Path

import numpy as np
import pytest

from data_pipeline import atomic, binfmt, cli
from data_pipeline.sources import SOURCES


class _Interrupted(Exception):
    """Stands in for Ctrl-C."""


def _tree(root: Path) -> dict[str, bytes]:
    return {
        p.relative_to(root).as_posix(): p.read_bytes()
        for p in sorted(root.rglob("*"))
        if p.is_file()
    }


def test_write_utf8_is_utf8_with_lf_on_every_os(tmp_path):
    atomic.write_utf8(tmp_path / "a" / "r.json", '{\n  "µ": 1\n}\n')
    assert (tmp_path / "a" / "r.json").read_bytes() == '{\n  "µ": 1\n}\n'.encode()
    assert _tree(tmp_path).keys() == {"a/r.json"}


def test_a_group_replaces_existing_files_and_leaves_no_tmp(tmp_path):
    a, b = tmp_path / "x.bin", tmp_path / "x.json"
    a.write_bytes(b"old bin")
    b.write_bytes(b"old json")
    atomic.write_files({a: b"new bin", b: b"new json"})
    assert _tree(tmp_path) == {"x.bin": b"new bin", "x.json": b"new json"}


def test_interrupted_while_writing_leaves_every_target_untouched(tmp_path, monkeypatch):
    """Ctrl-C while the second temporary file is being written: no rename has
    happened, so neither target moved, and the first .tmp is cleaned up."""
    a, b = tmp_path / "x.bin", tmp_path / "x.json"
    a.write_bytes(b"old bin")
    b.write_bytes(b"old json")
    real_open, calls = open, []

    def open_then_interrupt(path, mode):
        calls.append(path)
        if len(calls) == 2:
            raise _Interrupted
        return real_open(path, mode)

    monkeypatch.setattr(atomic, "open", open_then_interrupt, raising=False)
    with pytest.raises(_Interrupted):
        atomic.write_files({a: b"new bin", b: b"new json"})
    assert _tree(tmp_path) == {"x.bin": b"old bin", "x.json": b"old json"}


def test_interrupted_between_renames_leaves_whole_files_and_no_tmp(
    tmp_path, monkeypatch
):
    """The one window two renames cannot close: the first target is new, the
    second old - each file whole, the pair mismatched (atomic.py says how that
    is caught), and nothing else left behind."""
    a, b = tmp_path / "x.bin", tmp_path / "x.json"
    a.write_bytes(b"old bin")
    b.write_bytes(b"old json")
    real_replace, calls = Path.replace, []

    def replace_then_interrupt(self, target):
        calls.append(target)
        if len(calls) == 2:
            raise _Interrupted
        return real_replace(self, target)

    monkeypatch.setattr(Path, "replace", replace_then_interrupt)
    with pytest.raises(_Interrupted):
        atomic.write_files({a: b"new bin", b: b"new json"})
    assert _tree(tmp_path) == {"x.bin": b"new bin", "x.json": b"old json"}


def test_every_file_is_synced_before_any_rename(tmp_path, monkeypatch):
    """A rename is only "old or new, never torn" across a power loss if the new
    bytes reached the disk first; otherwise the rename can land ahead of the
    data and leave an empty or short target."""
    events = []
    real_fsync, real_replace = atomic.os.fsync, Path.replace

    def fsync(fd):
        events.append("fsync")
        real_fsync(fd)

    def replace(self, target):
        events.append("replace")
        return real_replace(self, target)

    monkeypatch.setattr(atomic.os, "fsync", fsync)
    monkeypatch.setattr(Path, "replace", replace)
    atomic.write_files({tmp_path / "x.bin": b"bin", tmp_path / "x.json": b"json"})
    assert events == ["fsync", "fsync", "replace", "replace"]


def test_build_writes_the_bin_and_its_manifest_together(tmp_path, monkeypatch):
    """cli._build_library: one group, .bin first, and the manifest records the
    hash of exactly the bytes written beside it."""
    groups = []
    real_write_files = atomic.write_files

    def recording(files):
        groups.append([Path(p).name for p in files])
        real_write_files(files)

    monkeypatch.setattr(atomic, "write_files", recording)
    entries = binfmt.xs_table(
        1, 1, np.array([1e-3, 1.0, 10.0]), np.array([3.0, 2.0, 1.0])
    )
    cli._build_library("t", tmp_path, tmp_path, entries, [SOURCES[0]])
    assert groups == [["t.bin", "t.json"]]
    doc = json.loads((tmp_path / "t.json").read_text(encoding="utf-8"))
    assert doc["payload_sha256"] == binfmt.BinFile(tmp_path / "t.bin").payload_sha256
    assert _tree(tmp_path).keys() == {"t.bin", "t.json"}
