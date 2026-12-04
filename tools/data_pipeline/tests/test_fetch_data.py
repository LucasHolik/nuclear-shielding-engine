"""Offline unit tests for scripts/fetch_data.py."""

from __future__ import annotations

import gzip
import hashlib
import importlib.util
import io
import json
import struct
import sys
import tarfile
import urllib.request
from pathlib import Path

import pytest

_REPO_ROOT = Path(__file__).resolve().parents[3]
_FETCH_DATA_PATH = _REPO_ROOT / "scripts" / "fetch_data.py"


def _load_fetch_data():
    spec = importlib.util.spec_from_file_location("fetch_data", _FETCH_DATA_PATH)
    assert spec is not None and spec.loader is not None
    module = importlib.util.module_from_spec(spec)
    sys.modules["fetch_data"] = module
    spec.loader.exec_module(module)
    return module


fetch_data_mod = _load_fetch_data()
DataError = fetch_data_mod.DataError

_HEADER_STRUCT = struct.Struct("<4sIIIQQQQ32s")
_LFS_POINTER = (
    b"version https://git-lfs.github.com/spec/v1\n"
    b"oid sha256:0000000000000000000000000000000000000000000000000000000000000000\n"
    b"size 1024\n"
)


def _make_nsdb_bytes(payload: bytes, *, toc_count: int = 0) -> tuple[bytes, str]:
    payload_sha = hashlib.sha256(payload).digest()
    payload_offset = 80 + toc_count * 32
    header = _HEADER_STRUCT.pack(
        b"NSDB",
        1,
        0x01020304,
        80,
        80,
        toc_count,
        payload_offset,
        len(payload),
        payload_sha,
    )
    toc = b"\x00" * (toc_count * 32)
    return header + toc + payload, payload_sha.hex()


def _write_manifest(directory: Path, library: str, payload_sha256: str) -> Path:
    path = directory / f"{library}.json"
    path.write_text(
        json.dumps({"library": library, "payload_sha256": payload_sha256}) + "\n",
        encoding="utf-8",
        newline="\n",
    )
    return path


def _write_valid_library(
    directory: Path, library: str, payload: bytes, *, toc_count: int = 1
) -> str:
    raw_bytes, sha_hex = _make_nsdb_bytes(payload, toc_count=toc_count)
    _write_manifest(directory, library, sha_hex)
    (directory / f"{library}.bin").write_bytes(raw_bytes)
    return sha_hex


def _build_tar_gz(
    archive_path: Path, entries: list[tuple[tarfile.TarInfo, bytes | None]]
) -> None:
    with archive_path.open("wb") as raw_f:
        with gzip.GzipFile(
            filename="", mode="wb", fileobj=raw_f, compresslevel=6, mtime=0
        ) as gz_f:
            with tarfile.TarFile(fileobj=gz_f, mode="w") as tf:
                for info, data in entries:
                    if data is None:
                        tf.addfile(info)
                    else:
                        tf.addfile(info, io.BytesIO(data))


def _reg_info(name: str, data: bytes) -> tarfile.TarInfo:
    info = tarfile.TarInfo(name=name)
    info.size = len(data)
    info.mode = 0o644
    info.type = tarfile.REGTYPE
    return info


# --- discover_manifests & verify_nsdb_file -----------------------------------


def test_discover_manifests_ignores_validation_reports(tmp_path):
    _write_manifest(tmp_path, "photon", "a" * 64)
    (tmp_path / "xcom_validation_report.json").write_text(
        json.dumps({"pass": True, "counts": {"failed": 0}}) + "\n",
        encoding="utf-8",
        newline="\n",
    )
    assert fetch_data_mod.discover_manifests(tmp_path) == {"photon.bin": "a" * 64}


@pytest.mark.parametrize(
    "setup_fn",
    [
        lambda d: None,
        lambda d: (d / "bad.json").write_text(
            "{not json", encoding="utf-8", newline="\n"
        ),
        lambda d: (d / "photon.json").write_text(
            json.dumps({"library": "electron", "payload_sha256": "a" * 64}) + "\n",
            encoding="utf-8",
            newline="\n",
        ),
        lambda d: (d / "photon.json").write_text(
            json.dumps({"library": "photon", "payload_sha256": "A" * 64}) + "\n",
            encoding="utf-8",
            newline="\n",
        ),
        lambda d: (d / "photon.json").write_text(
            json.dumps({"library": "photon", "payload_sha256": "abcd"}) + "\n",
            encoding="utf-8",
            newline="\n",
        ),
    ],
)
def test_discover_manifests_rejects_invalid_inputs(tmp_path, setup_fn):
    setup_fn(tmp_path)
    with pytest.raises(DataError):
        fetch_data_mod.discover_manifests(tmp_path)


def test_verify_nsdb_file_accepts_valid_file(tmp_path):
    sha_hex = _write_valid_library(tmp_path, "alpha", b"payload-1234", toc_count=2)
    fetch_data_mod.verify_nsdb_file(tmp_path / "alpha.bin", sha_hex)


def test_verify_nsdb_file_rejects_missing_and_lfs_pointer(tmp_path):
    with pytest.raises(DataError, match="missing"):
        fetch_data_mod.verify_nsdb_file(tmp_path / "missing.bin", "0" * 64)

    ptr = tmp_path / "alpha.bin"
    ptr.write_bytes(_LFS_POINTER)
    with pytest.raises(DataError, match="Git LFS pointer"):
        fetch_data_mod.verify_nsdb_file(ptr, "0" * 64)


def test_verify_nsdb_file_rejects_header_and_digest_defects(tmp_path):
    payload = b"0123456789abcdef"
    valid_bytes, sha_hex = _make_nsdb_bytes(payload, toc_count=1)
    p = tmp_path / "probe.bin"

    # Truncated header
    p.write_bytes(valid_bytes[:40])
    with pytest.raises(DataError, match="truncated"):
        fetch_data_mod.verify_nsdb_file(p, sha_hex)

    # Truncated payload
    p.write_bytes(valid_bytes[:-2])
    with pytest.raises(DataError, match="size mismatch"):
        fetch_data_mod.verify_nsdb_file(p, sha_hex)

    # Trailing bytes
    p.write_bytes(valid_bytes + b"\x00")
    with pytest.raises(DataError, match="size mismatch"):
        fetch_data_mod.verify_nsdb_file(p, sha_hex)

    # Bad magic
    p.write_bytes(b"NOPE" + valid_bytes[4:])
    with pytest.raises(DataError, match="magic"):
        fetch_data_mod.verify_nsdb_file(p, sha_hex)

    # Bad version
    bad_ver = _HEADER_STRUCT.pack(
        b"NSDB", 2, 0x01020304, 80, 80, 1, 112, len(payload), bytes.fromhex(sha_hex)
    )
    p.write_bytes(bad_ver + valid_bytes[80:])
    with pytest.raises(DataError, match="format_version"):
        fetch_data_mod.verify_nsdb_file(p, sha_hex)

    # Bad endian marker
    bad_end = _HEADER_STRUCT.pack(
        b"NSDB", 1, 0x04030201, 80, 80, 1, 112, len(payload), bytes.fromhex(sha_hex)
    )
    p.write_bytes(bad_end + valid_bytes[80:])
    with pytest.raises(DataError, match="endian_marker"):
        fetch_data_mod.verify_nsdb_file(p, sha_hex)

    # Bad header_size
    bad_hdr_sz = _HEADER_STRUCT.pack(
        b"NSDB", 1, 0x01020304, 64, 80, 1, 112, len(payload), bytes.fromhex(sha_hex)
    )
    p.write_bytes(bad_hdr_sz + valid_bytes[80:])
    with pytest.raises(DataError, match="header_size"):
        fetch_data_mod.verify_nsdb_file(p, sha_hex)

    # Bad toc_offset
    bad_toc_off = _HEADER_STRUCT.pack(
        b"NSDB", 1, 0x01020304, 80, 96, 1, 112, len(payload), bytes.fromhex(sha_hex)
    )
    p.write_bytes(bad_toc_off + valid_bytes[80:])
    with pytest.raises(DataError, match="toc_offset"):
        fetch_data_mod.verify_nsdb_file(p, sha_hex)

    # Bad payload_offset
    bad_pay_off = _HEADER_STRUCT.pack(
        b"NSDB", 1, 0x01020304, 80, 80, 1, 120, len(payload), bytes.fromhex(sha_hex)
    )
    p.write_bytes(bad_pay_off + valid_bytes[80:])
    with pytest.raises(DataError, match="payload_offset"):
        fetch_data_mod.verify_nsdb_file(p, sha_hex)

    # Header digest mismatch (flipped byte in payload)
    corrupted = bytearray(valid_bytes)
    corrupted[-1] ^= 0xFF
    p.write_bytes(bytes(corrupted))
    with pytest.raises(DataError, match="NSDB header"):
        fetch_data_mod.verify_nsdb_file(p, sha_hex)

    # Manifest digest mismatch (valid file, wrong expected hash)
    p.write_bytes(valid_bytes)
    with pytest.raises(DataError, match="manifest"):
        fetch_data_mod.verify_nsdb_file(p, "f" * 64)


# --- package_data ------------------------------------------------------------


def test_package_data_is_deterministic(tmp_path):
    src = tmp_path / "data"
    src.mkdir()
    _write_valid_library(src, "beta", b"beta-payload")
    _write_valid_library(src, "alpha", b"alpha-payload")
    (src / "xcom_validation_report.json").write_text(
        json.dumps({"pass": True}) + "\n", encoding="utf-8", newline="\n"
    )

    out1 = tmp_path / "dist1" / "out.tar.gz"
    out2 = tmp_path / "dist2" / "out.tar.gz"
    _, size1, sha1 = fetch_data_mod.package_data(src, out1)
    _, size2, sha2 = fetch_data_mod.package_data(src, out2)

    assert size1 == size2
    assert sha1 == sha2
    assert out1.read_bytes() == out2.read_bytes()

    with out1.open("rb") as raw_f:
        with gzip.GzipFile(fileobj=raw_f, mode="rb") as gz_f:
            with tarfile.TarFile(fileobj=gz_f, mode="r") as tf:
                members = tf.getmembers()
    assert [m.name for m in members] == ["alpha.bin", "beta.bin"]
    for member in members:
        assert (member.uid, member.gid, member.uname, member.gname, member.mtime) == (
            0,
            0,
            "",
            "",
            0,
        )
        assert member.mode == 0o644


def test_package_data_refuses_missing_pointer_and_bad_sha(tmp_path):
    # Missing binary
    d_missing = tmp_path / "missing"
    d_missing.mkdir()
    _write_manifest(d_missing, "alpha", "0" * 64)
    with pytest.raises(DataError, match="missing"):
        fetch_data_mod.package_data(d_missing, tmp_path / "a.tar.gz")

    # LFS pointer
    d_ptr = tmp_path / "ptr"
    d_ptr.mkdir()
    _write_manifest(d_ptr, "alpha", "0" * 64)
    (d_ptr / "alpha.bin").write_bytes(_LFS_POINTER)
    with pytest.raises(DataError, match="Git LFS pointer"):
        fetch_data_mod.package_data(d_ptr, tmp_path / "b.tar.gz")

    # Payload SHA mismatch against manifest
    d_bad = tmp_path / "bad"
    d_bad.mkdir()
    raw_bytes, _ = _make_nsdb_bytes(b"hello")
    _write_manifest(d_bad, "alpha", "f" * 64)
    (d_bad / "alpha.bin").write_bytes(raw_bytes)
    with pytest.raises(DataError, match="manifest"):
        fetch_data_mod.package_data(d_bad, tmp_path / "c.tar.gz")


# --- fetch_data & extract_and_install ----------------------------------------


def test_fetch_data_from_archive_extracts_and_verifies(tmp_path):
    src = tmp_path / "src"
    dst = tmp_path / "dst"
    src.mkdir()
    dst.mkdir()

    sha_a = _write_valid_library(src, "alpha", b"alpha-bytes")
    sha_b = _write_valid_library(src, "beta", b"beta-bytes")
    _write_manifest(dst, "alpha", sha_a)
    _write_manifest(dst, "beta", sha_b)

    archive = tmp_path / "bundle.tar.gz"
    fetch_data_mod.package_data(src, archive)

    installed = fetch_data_mod.fetch_data(dst, archive=archive, quiet=True)
    assert installed == ["alpha.bin", "beta.bin"]
    assert fetch_data_mod.check_data_dir(dst) == []
    assert (dst / "alpha.bin").read_bytes() == (src / "alpha.bin").read_bytes()
    assert (dst / "beta.bin").read_bytes() == (src / "beta.bin").read_bytes()


def test_fetch_data_idempotent_without_force_and_reruns_with_force(tmp_path):
    src = tmp_path / "src"
    dst = tmp_path / "dst"
    src.mkdir()
    dst.mkdir()
    sha_a = _write_valid_library(src, "alpha", b"alpha-bytes")
    _write_manifest(dst, "alpha", sha_a)
    (dst / "alpha.bin").write_bytes((src / "alpha.bin").read_bytes())

    # Without --force, unreachable URL is never touched.
    result = fetch_data_mod.fetch_data(
        dst, url=(tmp_path / "does-not-exist.tar.gz").as_uri(), force=False, quiet=True
    )
    assert result == ["alpha.bin"]

    # With --force, download IS attempted and fails on missing URL.
    with pytest.raises(DataError):
        fetch_data_mod.fetch_data(
            dst,
            url=(tmp_path / "does-not-exist.tar.gz").as_uri(),
            force=True,
            quiet=True,
        )

    # With --force and valid archive, reinstall succeeds.
    archive = tmp_path / "bundle.tar.gz"
    fetch_data_mod.package_data(src, archive)
    assert fetch_data_mod.fetch_data(dst, archive=archive, force=True, quiet=True) == [
        "alpha.bin"
    ]


def test_fetch_data_atomic_failure_leaves_existing_binaries_intact(tmp_path):
    dst = tmp_path / "dst"
    dst.mkdir()
    sha_a = _write_valid_library(dst, "alpha", b"good-alpha")
    sha_b = _write_valid_library(dst, "beta", b"good-beta")
    orig_alpha = (dst / "alpha.bin").read_bytes()
    orig_beta = (dst / "beta.bin").read_bytes()

    # Archive has valid alpha.bin, but beta.bin has wrong payload for manifest.
    bad_beta_bytes, _ = _make_nsdb_bytes(b"wrong-beta")
    bad_archive = tmp_path / "bad.tar.gz"
    _build_tar_gz(
        bad_archive,
        [
            (_reg_info("alpha.bin", orig_alpha), orig_alpha),
            (_reg_info("beta.bin", bad_beta_bytes), bad_beta_bytes),
        ],
    )
    assert sha_a != sha_b

    with pytest.raises(DataError, match="manifest"):
        fetch_data_mod.fetch_data(dst, archive=bad_archive, force=True, quiet=True)

    assert (dst / "alpha.bin").read_bytes() == orig_alpha
    assert (dst / "beta.bin").read_bytes() == orig_beta
    assert list(dst.glob(".fetch-data-*")) == []


@pytest.mark.parametrize(
    "bad_name",
    [
        "../evil.bin",
        "/tmp/photon.bin",
        "C:\\photon.bin",
        "sub/../photon.bin",
    ],
)
def test_extract_rejects_unsafe_paths(tmp_path, bad_name):
    data, sha = _make_nsdb_bytes(b"ok")
    archive = tmp_path / "unsafe.tar.gz"
    _build_tar_gz(archive, [(_reg_info(bad_name, data), data)])

    with pytest.raises(DataError):
        fetch_data_mod.extract_and_install(
            archive, tmp_path / "out", {"photon.bin": sha}
        )


def test_extract_rejects_symlink_unexpected_duplicate_and_missing(tmp_path):
    data, sha = _make_nsdb_bytes(b"ok")
    out_dir = tmp_path / "out"

    # Symlink
    sym = tarfile.TarInfo(name="photon.bin")
    sym.type = tarfile.SYMTYPE
    sym.linkname = "/etc/passwd"
    sym_archive = tmp_path / "sym.tar.gz"
    _build_tar_gz(sym_archive, [(sym, None)])
    with pytest.raises(DataError, match="link"):
        fetch_data_mod.extract_and_install(sym_archive, out_dir, {"photon.bin": sha})

    # Hardlink
    lnk = tarfile.TarInfo(name="photon.bin")
    lnk.type = tarfile.LNKTYPE
    lnk.linkname = "/etc/passwd"
    lnk_archive = tmp_path / "lnk.tar.gz"
    _build_tar_gz(lnk_archive, [(lnk, None)])
    with pytest.raises(DataError, match="link"):
        fetch_data_mod.extract_and_install(lnk_archive, out_dir, {"photon.bin": sha})

    # FIFO / special file
    fifo = tarfile.TarInfo(name="photon.bin")
    fifo.type = tarfile.FIFOTYPE
    fifo_archive = tmp_path / "fifo.tar.gz"
    _build_tar_gz(fifo_archive, [(fifo, None)])
    with pytest.raises(DataError, match="non-regular"):
        fetch_data_mod.extract_and_install(fifo_archive, out_dir, {"photon.bin": sha})

    # Unexpected file
    extra_archive = tmp_path / "extra.tar.gz"
    _build_tar_gz(
        extra_archive,
        [
            (_reg_info("photon.bin", data), data),
            (_reg_info("rogue.bin", data), data),
        ],
    )
    with pytest.raises(DataError, match="unexpected"):
        fetch_data_mod.extract_and_install(extra_archive, out_dir, {"photon.bin": sha})

    # Duplicate entry
    dup_archive = tmp_path / "dup.tar.gz"
    _build_tar_gz(
        dup_archive,
        [
            (_reg_info("photon.bin", data), data),
            (_reg_info("./photon.bin", data), data),
        ],
    )
    with pytest.raises(DataError, match="duplicate"):
        fetch_data_mod.extract_and_install(dup_archive, out_dir, {"photon.bin": sha})

    # Missing expected binary
    missing_archive = tmp_path / "missing.tar.gz"
    _build_tar_gz(missing_archive, [(_reg_info("photon.bin", data), data)])
    with pytest.raises(DataError, match="missing expected"):
        fetch_data_mod.extract_and_install(
            missing_archive, out_dir, {"photon.bin": sha, "electron.bin": sha}
        )


def test_extract_skips_plain_directory_entries(tmp_path):
    data, sha = _make_nsdb_bytes(b"ok")
    dir_info = tarfile.TarInfo(name="./")
    dir_info.type = tarfile.DIRTYPE
    dir_info.mode = 0o755
    archive = tmp_path / "with_dir.tar.gz"
    _build_tar_gz(archive, [(dir_info, None), (_reg_info("./photon.bin", data), data)])

    out_dir = tmp_path / "out"
    installed = fetch_data_mod.extract_and_install(
        archive, out_dir, {"photon.bin": sha}
    )
    assert installed == ["photon.bin"]
    assert (out_dir / "photon.bin").read_bytes() == data


def test_fetch_data_file_url_and_env_override(tmp_path, monkeypatch):
    src = tmp_path / "src"
    src.mkdir()
    sha = _write_valid_library(src, "alpha", b"url-payload")
    archive = tmp_path / "bundle.tar.gz"
    fetch_data_mod.package_data(src, archive)

    dst1 = tmp_path / "dst1"
    dst1.mkdir()
    _write_manifest(dst1, "alpha", sha)
    assert fetch_data_mod.fetch_data(dst1, url=archive.as_uri(), quiet=True) == [
        "alpha.bin"
    ]

    dst2 = tmp_path / "dst2"
    dst2.mkdir()
    _write_manifest(dst2, "alpha", sha)
    monkeypatch.setenv("NSE_DATA_URL", archive.as_uri())
    assert fetch_data_mod.fetch_data(dst2, quiet=True) == ["alpha.bin"]


# --- Redirect handler, token resolution, CLI ---------------------------------


def test_strip_auth_redirect_handler():
    handler = fetch_data_mod._StripAuthRedirectHandler()
    headers = {
        "Authorization": "Bearer secret-token",
        "Accept": "application/octet-stream",
    }

    same_origin_req = urllib.request.Request(
        "https://api.github.com/repos/a/b", headers=headers
    )
    kept = handler.redirect_request(
        same_origin_req, None, 302, "Found", {}, "https://api.github.com:443/other"
    )
    assert kept is not None
    assert kept.get_header("Authorization") == "Bearer secret-token"
    assert kept.get_header("Accept") == "application/octet-stream"

    cross_host = handler.redirect_request(
        same_origin_req,
        None,
        302,
        "Found",
        {},
        "https://objects.githubusercontent.com/asset.tar.gz",
    )
    assert cross_host is not None
    assert cross_host.get_header("Authorization") is None
    assert cross_host.get_header("Accept") == "application/octet-stream"

    downgrade = handler.redirect_request(
        same_origin_req, None, 302, "Found", {}, "http://api.github.com/other"
    )
    assert downgrade is not None
    assert downgrade.get_header("Authorization") is None


def test_resolve_token_precedence(monkeypatch):
    monkeypatch.delenv("GITHUB_TOKEN", raising=False)
    monkeypatch.delenv("GH_TOKEN", raising=False)
    assert fetch_data_mod.resolve_token(None) is None
    assert fetch_data_mod.resolve_token("  ") is None

    monkeypatch.setenv("GH_TOKEN", "gh-tok")
    assert fetch_data_mod.resolve_token(None) == "gh-tok"

    monkeypatch.setenv("GITHUB_TOKEN", "github-tok")
    assert fetch_data_mod.resolve_token(None) == "github-tok"
    assert fetch_data_mod.resolve_token("cli-tok") == "cli-tok"


def test_cli_main_exit_codes(tmp_path):
    src = tmp_path / "src"
    dst = tmp_path / "dst"
    src.mkdir()
    dst.mkdir()
    sha = _write_valid_library(src, "alpha", b"cli-payload")
    _write_manifest(dst, "alpha", sha)

    assert fetch_data_mod.main(["check", "--data-dir", str(src)]) == 0
    assert fetch_data_mod.main(["check", "--data-dir", str(dst)]) == 1

    archive = tmp_path / "pkg.tar.gz"
    assert (
        fetch_data_mod.main(
            ["package", "--data-dir", str(src), "--output", str(archive)]
        )
        == 0
    )
    assert archive.is_file()

    # Bare flags default to `fetch`.
    assert (
        fetch_data_mod.main(
            ["--archive", str(archive), "--data-dir", str(dst), "--quiet"]
        )
        == 0
    )
    assert fetch_data_mod.main(["check", "--data-dir", str(dst)]) == 0

    # Unsupported URL scheme fails cleanly with exit code 1.
    assert (
        fetch_data_mod.main(
            [
                "--url",
                "ftp://example.invalid/data.tar.gz",
                "--data-dir",
                str(dst),
                "--force",
                "--quiet",
            ]
        )
        == 1
    )


def test_real_processed_dir_verified(processed_dir):
    assert fetch_data_mod.check_data_dir(processed_dir) == []
