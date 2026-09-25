"""`cli._extract_members`: the ENDF/B-VIII.0 subset leaves its tarball in ONE
forward pass, and an interrupted extraction leaves nothing the next run trusts.

Every case builds its own small .tar.xz in memory, so none needs the 3.4 GB
tarball, the network or openmc.
"""

import functools
import io
import random
import tarfile

import pytest

from data_pipeline import cli

_NAMES = tuple(f"lib/neutron/N{i:02d}.h5" for i in range(12))


def _payload(name: str) -> bytes:
    # Incompressible, and 12 of them several times cli._TAR_READ, so "stopped
    # early" and "interrupted mid-member" happen inside the archive rather
    # than inside its first read.
    return random.Random(name).randbytes(3 * cli._TAR_READ // 8)


@functools.cache
def _tarball(names=_NAMES, *, link: str | None = None) -> bytes:
    buf = io.BytesIO()
    with tarfile.open(fileobj=buf, mode="w:xz") as tf:
        for name in names:
            data = _payload(name)
            info = tarfile.TarInfo(name)
            info.size = len(data)
            tf.addfile(info, io.BytesIO(data))
        if link is not None:
            info = tarfile.TarInfo(link)
            info.type = tarfile.SYMTYPE
            info.linkname = "/etc/passwd"
            tf.addfile(info)
    return buf.getvalue()


class _Interrupted(Exception):
    """Stands in for Ctrl-C or a killed process, part-way through a read."""


class _ForwardOnly(io.RawIOBase):
    """A file that can only be read forwards, and counts what was read: a
    reader that rewound would raise here, and one that re-read would show.
    With `stop_after`, the read that crosses that many bytes is interrupted."""

    def __init__(self, data: bytes, stop_after: int | None = None):
        self._src = io.BytesIO(data)
        self.bytes_read = 0
        self._stop_after = stop_after

    def readable(self):
        return True

    def seekable(self):
        return False

    def readinto(self, b):
        n = self._src.readinto(b)
        self.bytes_read += n
        if self._stop_after is not None and self.bytes_read > self._stop_after:
            raise _Interrupted
        return n


def test_extracts_out_of_order_members_in_one_forward_pass(tmp_path):
    """The (Z, A) order the build asks in is not the archive's; asking in
    REVERSE archive order is the worst case for a reader that seeks."""
    data = _tarball()
    wanted = _NAMES[::-3]
    src = _ForwardOnly(data)
    cli._extract_members(src, tmp_path, wanted, log=lambda _: None)
    for name in _NAMES:
        path = tmp_path.joinpath(*name.split("/"))
        if name in wanted:
            assert path.read_bytes() == _payload(name)
        else:
            assert not path.exists()
    assert src.bytes_read <= len(data)


def test_stops_reading_once_every_member_is_out(tmp_path):
    data = _tarball()
    src = _ForwardOnly(data)
    cli._extract_members(src, tmp_path, [_NAMES[0]], log=lambda _: None)
    assert src.bytes_read < len(data)


def test_a_missing_member_is_an_error_that_names_it(tmp_path):
    with pytest.raises(RuntimeError, match=r"lib/neutron/Zz\.h5"):
        cli._extract_members(
            io.BytesIO(_tarball()),
            tmp_path,
            [_NAMES[3], "lib/neutron/Zz.h5"],
            log=lambda _: None,
        )


def _only_whole_members_written(root):
    written = sorted(p for p in root.rglob("*") if p.is_file())
    assert written and all(p.suffix == ".h5" for p in written), written
    for p in written:
        assert p.read_bytes() == _payload(p.relative_to(root).as_posix())


@pytest.mark.parametrize("keep", [0.37, 0.61])
def test_an_interrupted_extraction_leaves_no_partial_file(tmp_path, keep):
    """Killed mid-member (Ctrl-C on a long extraction). Before this function
    the member being written stayed as a truncated .h5, and the next run's
    exists() check accepted it as extracted."""
    data = _tarball()
    with pytest.raises(_Interrupted):
        cli._extract_members(
            _ForwardOnly(data, stop_after=int(len(data) * keep)),
            tmp_path,
            list(_NAMES),
            log=lambda _: None,
        )
    _only_whole_members_written(tmp_path)


@pytest.mark.parametrize("keep", [0.37, 0.5, 0.61])
def test_a_cut_archive_is_an_error_and_leaves_no_partial_file(tmp_path, keep):
    """Cut mid-member, tarfile says "unexpected end of data"; cut at a member
    boundary (0.5 here), it sees a SHORTER archive, and only the missing-member
    check says so. Either way it is an error, never a quiet partial subset."""
    data = _tarball()
    with pytest.raises((tarfile.TarError, RuntimeError)):
        cli._extract_members(
            io.BytesIO(data[: int(len(data) * keep)]),
            tmp_path,
            list(_NAMES),
            log=lambda _: None,
        )
    _only_whole_members_written(tmp_path)


def test_a_wanted_name_that_is_not_a_regular_file_is_refused(tmp_path):
    name = "lib/thermal/c_H_in_H2O.h5"
    with pytest.raises(RuntimeError, match="not a file"):
        cli._extract_members(
            io.BytesIO(_tarball(link=name)), tmp_path, [name], log=lambda _: None
        )
    assert not tmp_path.joinpath(*name.split("/")).exists()


def test_progress_names_each_file_as_it_starts_and_reports_the_pass(tmp_path):
    """The pass takes minutes and is mostly spent on members nobody asked for,
    so the log says which file is starting, how many of how many, and how far
    through the archive it is, every 5%."""
    data = _tarball()
    wanted = list(_NAMES[1::2])
    lines = []
    cli._extract_members(
        io.BytesIO(data), tmp_path, wanted, total_bytes=len(data), log=lines.append
    )
    starts = [line.split() for line in lines if "] lib/" in line]
    assert starts == [
        [f"[{k}/{len(wanted)}]", name] for k, name in enumerate(wanted, start=1)
    ]
    pcts = [int(line.split()[1].rstrip("%")) for line in lines if "% of the" in line]
    assert len(pcts) >= 5 and pcts == sorted(set(pcts)), pcts
    assert lines[-1].split()[:2] == ["done:", f"{len(wanted)}/{len(wanted)}"]
