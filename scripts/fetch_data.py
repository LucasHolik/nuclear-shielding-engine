#!/usr/bin/env python3
"""Fetch, verify, and package processed NSDB nuclear-data binaries.

Usage:
    python3 scripts/fetch_data.py [fetch] [options]
    python3 scripts/fetch_data.py check [--data-dir PATH]
    python3 scripts/fetch_data.py package [--data-dir PATH] [--output PATH]

The committed ``data/processed/*.json`` manifests remain in git and carry the
authoritative ``payload_sha256`` digest for each ``<library>.bin`` file.
"""

from __future__ import annotations

import argparse
import gzip
import hashlib
import json
import os
import re
import shutil
import struct
import sys
import tarfile
import tempfile
import urllib.error
import urllib.parse
import urllib.request
import zlib
from pathlib import Path
from typing import Sequence

DEFAULT_REPO = "LucasHolik/nuclear-shielding-engine"
DEFAULT_TAG = "data-v1"
DEFAULT_ASSET = "nse-nuclear-data-v1.tar.gz"

NSDB_MAGIC = b"NSDB"
NSDB_FORMAT_VERSION = 1
NSDB_ENDIAN_MARKER = 0x01020304
NSDB_HEADER_SIZE = 80
NSDB_TOC_ENTRY_SIZE = 32
LFS_MAGIC = b"version https://git-lfs"

_HEADER_STRUCT = struct.Struct("<4sIIIQQQQ32s")
_CHUNK_SIZE = 1024 * 1024
_SHA256_RE = re.compile(r"[0-9a-f]{64}")
_DRIVE_PREFIX_RE = re.compile(r"^[A-Za-z]:")
_ALLOWED_SCHEMES = ("https", "http", "file")
_REDIRECT_SCHEMES = ("https", "http")
_USER_AGENT = "nse-fetch-data/1"
_HTTP_TIMEOUT_S = 120

_REPO_ROOT = Path(__file__).resolve().parents[1]
DEFAULT_DATA_DIR = _REPO_ROOT / "data" / "processed"
DEFAULT_OUTPUT = _REPO_ROOT / "dist" / DEFAULT_ASSET


class DataError(RuntimeError):
    """Raised when nuclear data, manifests, archives, or downloads fail."""


class _HttpDownloadError(DataError):
    """HTTP failure preserving status code without leaking request headers."""

    def __init__(self, message: str, code: int) -> None:
        super().__init__(message)
        self.code = code


def is_lfs_pointer(path: Path) -> bool:
    """Return True iff ``path`` is a small Git LFS pointer file."""
    try:
        if not path.is_file():
            return False
        if path.stat().st_size >= 4096:
            return False
        with path.open("rb") as f:
            return f.read(len(LFS_MAGIC)) == LFS_MAGIC
    except OSError:
        return False


def discover_manifests(data_dir: Path) -> dict[str, str]:
    """Return sorted ``{filename.bin: payload_sha256}`` from NSDB manifests."""
    if not data_dir.is_dir():
        raise DataError(f"data directory does not exist: {data_dir}")

    manifests: dict[str, str] = {}
    for json_path in sorted(data_dir.glob("*.json")):
        if not json_path.is_file():
            continue
        try:
            raw_text = json_path.read_text(encoding="utf-8")
            obj = json.loads(raw_text)
        except (OSError, UnicodeDecodeError, json.JSONDecodeError) as exc:
            raise DataError(
                f"failed to parse JSON file {json_path.name}: {exc}"
            ) from exc

        if not isinstance(obj, dict):
            continue
        if "library" not in obj or "payload_sha256" not in obj:
            continue

        library = obj["library"]
        payload_sha256 = obj["payload_sha256"]
        if not isinstance(library, str) or not library or library != json_path.stem:
            raise DataError(
                f"manifest {json_path.name} has invalid 'library' field {library!r} "
                f"(expected {json_path.stem!r})"
            )
        if not isinstance(payload_sha256, str) or not _SHA256_RE.fullmatch(
            payload_sha256
        ):
            raise DataError(
                f"manifest {json_path.name} has invalid 'payload_sha256' "
                f"(expected 64 lowercase hex characters)"
            )
        manifests[f"{library}.bin"] = payload_sha256

    if not manifests:
        raise DataError(f"no NSDB manifest JSON files found in {data_dir}")

    return dict(sorted(manifests.items()))


def verify_nsdb_file(path: Path, expected_payload_sha256: str) -> None:
    """Validate NSDB v1 header layout and payload SHA-256 against manifest."""
    if not path.exists():
        raise DataError(f"missing nuclear-data binary: {path}")
    if is_lfs_pointer(path):
        raise DataError(
            f"{path.name} is a leftover Git LFS pointer file, not the nuclear data"
        )
    if not path.is_file():
        raise DataError(f"nuclear-data path is not a regular file: {path}")

    try:
        file_size = path.stat().st_size
    except OSError as exc:
        raise DataError(f"cannot stat {path}: {exc}") from exc

    if file_size < NSDB_HEADER_SIZE:
        raise DataError(
            f"{path.name} is truncated ({file_size} bytes, minimum {NSDB_HEADER_SIZE})"
        )

    try:
        with path.open("rb") as f:
            header_bytes = f.read(NSDB_HEADER_SIZE)
            if len(header_bytes) != NSDB_HEADER_SIZE:
                raise DataError(f"short read on NSDB header in {path.name}")

            (
                magic,
                format_version,
                endian_marker,
                header_size,
                toc_offset,
                toc_count,
                payload_offset,
                payload_length,
                header_sha_bytes,
            ) = _HEADER_STRUCT.unpack(header_bytes)

            if magic != NSDB_MAGIC:
                raise DataError(
                    f"{path.name} has invalid NSDB magic {magic!r} "
                    f"(expected {NSDB_MAGIC!r})"
                )
            if format_version != NSDB_FORMAT_VERSION:
                raise DataError(
                    f"{path.name} has unsupported NSDB format_version {format_version} "
                    f"(expected {NSDB_FORMAT_VERSION})"
                )
            if endian_marker != NSDB_ENDIAN_MARKER:
                raise DataError(
                    f"{path.name} has invalid endian_marker 0x{endian_marker:08x} "
                    f"(expected 0x{NSDB_ENDIAN_MARKER:08x})"
                )
            if header_size != NSDB_HEADER_SIZE:
                raise DataError(
                    f"{path.name} has unexpected header_size {header_size} "
                    f"(expected {NSDB_HEADER_SIZE})"
                )
            if toc_offset != NSDB_HEADER_SIZE:
                raise DataError(
                    f"{path.name} has unexpected toc_offset {toc_offset} "
                    f"(expected {NSDB_HEADER_SIZE})"
                )
            expected_payload_offset = NSDB_HEADER_SIZE + toc_count * NSDB_TOC_ENTRY_SIZE
            if payload_offset != expected_payload_offset:
                raise DataError(
                    f"{path.name} has unexpected payload_offset {payload_offset} "
                    f"(expected {expected_payload_offset})"
                )
            if payload_offset + payload_length != file_size:
                raise DataError(
                    f"{path.name} size mismatch: payload ends at "
                    f"{payload_offset + payload_length}, file size is {file_size}"
                )

            f.seek(payload_offset)
            digest = hashlib.sha256()
            remaining = payload_length
            while remaining > 0:
                chunk = f.read(min(_CHUNK_SIZE, remaining))
                if not chunk:
                    raise DataError(
                        f"{path.name} ended unexpectedly while hashing payload"
                    )
                digest.update(chunk)
                remaining -= len(chunk)
    except OSError as exc:
        raise DataError(f"I/O error reading {path.name}: {exc}") from exc

    actual_hex = digest.hexdigest()
    header_hex = header_sha_bytes.hex()
    if actual_hex != header_hex:
        raise DataError(
            f"{path.name} payload SHA-256 mismatch against NSDB header "
            f"(computed {actual_hex}, header {header_hex})"
        )
    if actual_hex != expected_payload_sha256:
        raise DataError(
            f"{path.name} payload SHA-256 mismatch against manifest "
            f"(file {actual_hex}, manifest {expected_payload_sha256})"
        )


def check_data_dir(data_dir: Path) -> list[str]:
    """Verify every expected binary in ``data_dir`` and return failure messages."""
    expected = discover_manifests(data_dir)
    failures: list[str] = []
    for filename, expected_sha in expected.items():
        try:
            verify_nsdb_file(data_dir / filename, expected_sha)
        except DataError as exc:
            failures.append(str(exc))
    return failures


def _sha256_file(path: Path) -> tuple[int, str]:
    digest = hashlib.sha256()
    size = 0
    with path.open("rb") as f:
        while True:
            chunk = f.read(_CHUNK_SIZE)
            if not chunk:
                break
            digest.update(chunk)
            size += len(chunk)
    return size, digest.hexdigest()


def _best_effort_fsync(fd: int) -> None:
    try:
        os.fsync(fd)
    except OSError:
        pass


def package_data(data_dir: Path, output_path: Path) -> tuple[Path, int, str]:
    """Verify ``data_dir`` binaries and write a deterministic ``.tar.gz`` archive."""
    expected = discover_manifests(data_dir)
    for filename, expected_sha in expected.items():
        verify_nsdb_file(data_dir / filename, expected_sha)

    output_path.parent.mkdir(parents=True, exist_ok=True)
    fd, tmp_name = tempfile.mkstemp(
        prefix=".package-data-", suffix=".tmp", dir=output_path.parent
    )
    tmp_path = Path(tmp_name)
    try:
        with os.fdopen(fd, "wb") as raw_f:
            with gzip.GzipFile(
                filename="", mode="wb", fileobj=raw_f, compresslevel=6, mtime=0
            ) as gz_f:
                with tarfile.TarFile(fileobj=gz_f, mode="w") as tf:
                    for filename in sorted(expected):
                        src_path = data_dir / filename
                        info = tarfile.TarInfo(name=filename)
                        info.size = src_path.stat().st_size
                        info.mode = 0o644
                        info.uid = 0
                        info.gid = 0
                        info.uname = ""
                        info.gname = ""
                        info.mtime = 0
                        info.type = tarfile.REGTYPE
                        with src_path.open("rb") as src_f:
                            tf.addfile(info, src_f)
            raw_f.flush()
            _best_effort_fsync(raw_f.fileno())

        byte_size, archive_sha256 = _sha256_file(tmp_path)
        os.replace(tmp_path, output_path)
    finally:
        tmp_path.unlink(missing_ok=True)

    return output_path, byte_size, archive_sha256


def _validate_archive_member_name(name: str, *, is_dir: bool) -> str:
    if not name:
        raise DataError("archive contains an entry with an empty name")
    if name.startswith(("/", "\\")) or "\\" in name or _DRIVE_PREFIX_RE.match(name):
        raise DataError(f"refusing unsafe path in archive: {name!r}")

    raw_parts = name.split("/")
    if ".." in raw_parts:
        raise DataError(f"refusing path traversal in archive: {name!r}")

    if is_dir:
        return ""

    parts = [part for part in raw_parts if part and part != "."]
    if not parts:
        raise DataError(f"invalid file path in archive: {name!r}")
    return parts[-1]


def extract_and_install(
    archive_path: Path, data_dir: Path, expected: dict[str, str]
) -> list[str]:
    """Extract, verify all NSDB binaries in staging, then atomically install."""
    if not archive_path.is_file():
        raise DataError(f"archive file does not exist: {archive_path}")

    data_dir.mkdir(parents=True, exist_ok=True)
    staging_dir = Path(tempfile.mkdtemp(prefix=".fetch-data-", dir=data_dir))
    try:
        seen: set[str] = set()
        try:
            with tarfile.open(archive_path, mode="r:*") as tf:
                for member in tf:
                    if member.issym() or member.islnk():
                        raise DataError(
                            f"refusing link entry in archive: {member.name!r}"
                        )
                    if member.isdir():
                        _validate_archive_member_name(member.name, is_dir=True)
                        continue
                    if member.isdev() or member.isfifo() or not member.isreg():
                        raise DataError(
                            f"refusing non-regular entry in archive: {member.name!r}"
                        )

                    filename = _validate_archive_member_name(member.name, is_dir=False)
                    if filename in seen:
                        raise DataError(
                            f"archive contains duplicate entry for {filename!r}"
                        )
                    if filename not in expected:
                        raise DataError(
                            f"archive contains unexpected file {filename!r}"
                        )

                    src_stream = tf.extractfile(member)
                    if src_stream is None:
                        raise DataError(
                            f"could not read regular file {member.name!r} from archive"
                        )
                    staged_path = staging_dir / filename
                    with src_stream:
                        with staged_path.open("wb") as dst_f:
                            shutil.copyfileobj(src_stream, dst_f)
                            dst_f.flush()
                            _best_effort_fsync(dst_f.fileno())
                    seen.add(filename)
        except (tarfile.TarError, OSError, EOFError, zlib.error) as exc:
            raise DataError(
                f"failed to read archive {archive_path.name}: {exc}"
            ) from exc

        missing = sorted(set(expected) - seen)
        if missing:
            raise DataError(
                f"archive is missing expected binaries: {', '.join(missing)}"
            )

        for filename in sorted(seen):
            verify_nsdb_file(staging_dir / filename, expected[filename])

        installed = sorted(seen)
        for filename in installed:
            os.replace(staging_dir / filename, data_dir / filename)
        return installed
    finally:
        shutil.rmtree(staging_dir, ignore_errors=True)


def _validate_url(url: str, allowed_schemes: tuple[str, ...]) -> None:
    parsed = urllib.parse.urlsplit(url)
    scheme = parsed.scheme.lower()
    if scheme not in allowed_schemes:
        raise DataError(
            f"unsupported URL scheme {parsed.scheme!r} "
            f"(allowed: {', '.join(allowed_schemes)})"
        )


def _url_origin(url: str) -> tuple[str, str, int | None]:
    parsed = urllib.parse.urlsplit(url)
    scheme = parsed.scheme.lower()
    host = (parsed.hostname or "").lower()
    port = parsed.port
    if port is None:
        port = {"http": 80, "https": 443}.get(scheme)
    return (scheme, host, port)


class _StripAuthRedirectHandler(urllib.request.HTTPRedirectHandler):
    """Strip ``Authorization`` headers when redirecting to a different origin."""

    def redirect_request(self, req, fp, code, msg, headers, newurl):
        new_req = super().redirect_request(req, fp, code, msg, headers, newurl)
        if new_req is None:
            return None

        target_url = urllib.parse.urljoin(req.full_url, new_req.full_url)
        _validate_url(target_url, _REDIRECT_SCHEMES)

        if _url_origin(req.full_url) != _url_origin(target_url):
            for header_dict in (new_req.headers, new_req.unredirected_hdrs):
                for key in list(header_dict):
                    if key.lower() == "authorization":
                        del header_dict[key]
        return new_req


def resolve_token(cli_token: str | None) -> str | None:
    """Resolve GitHub token from CLI argument, ``GITHUB_TOKEN``, or ``GH_TOKEN``."""
    for candidate in (
        cli_token,
        os.environ.get("GITHUB_TOKEN"),
        os.environ.get("GH_TOKEN"),
    ):
        if candidate is not None and candidate.strip():
            return candidate.strip()
    return None


def download_file(url: str, dest: Path, headers: dict[str, str] | None = None) -> None:
    """Stream ``url`` to ``dest`` while stripping auth across cross-host redirects."""
    _validate_url(url, _ALLOWED_SCHEMES)
    req_headers: dict[str, str] = {"User-Agent": _USER_AGENT}
    if headers:
        req_headers.update(headers)

    req = urllib.request.Request(url, headers=req_headers)
    opener = urllib.request.build_opener(_StripAuthRedirectHandler)
    try:
        with opener.open(req, timeout=_HTTP_TIMEOUT_S) as resp:
            with dest.open("wb") as out_f:
                shutil.copyfileobj(resp, out_f, length=_CHUNK_SIZE)
    except urllib.error.HTTPError as exc:
        raise _HttpDownloadError(
            f"HTTP {exc.code} downloading {url}: {exc.reason}", exc.code
        ) from None
    except (urllib.error.URLError, OSError) as exc:
        raise DataError(f"failed to download {url}: {exc}") from None


def download_github_release_asset(
    repo: str, tag: str, asset: str, dest: Path, token: str | None
) -> None:
    """Download a GitHub Release asset directly or via the GitHub Releases API."""
    if token is not None:
        api_url = f"https://api.github.com/repos/{repo}/releases/tags/{tag}"
        api_headers = {
            "User-Agent": _USER_AGENT,
            "Authorization": f"Bearer {token}",
            "Accept": "application/vnd.github+json",
            "X-GitHub-Api-Version": "2022-11-28",
        }
        req = urllib.request.Request(api_url, headers=api_headers)
        opener = urllib.request.build_opener(_StripAuthRedirectHandler)
        try:
            with opener.open(req, timeout=_HTTP_TIMEOUT_S) as resp:
                release_data = json.loads(resp.read().decode("utf-8"))
        except urllib.error.HTTPError as exc:
            raise DataError(
                f"HTTP {exc.code} querying GitHub release {tag!r} in {repo}: "
                f"{exc.reason}"
            ) from None
        except (
            urllib.error.URLError,
            OSError,
            UnicodeDecodeError,
            json.JSONDecodeError,
        ) as exc:
            raise DataError(
                f"failed to query GitHub release {tag!r} in {repo}: {exc}"
            ) from None

        assets = release_data.get("assets") if isinstance(release_data, dict) else None
        asset_url: str | None = None
        if isinstance(assets, list):
            for item in assets:
                if isinstance(item, dict) and item.get("name") == asset:
                    candidate = item.get("url")
                    if isinstance(candidate, str) and candidate:
                        asset_url = candidate
                        break

        if asset_url is None:
            raise DataError(
                f"asset {asset!r} not found in GitHub release {tag!r} of {repo}"
            )

        download_file(
            asset_url,
            dest,
            headers={
                "Authorization": f"Bearer {token}",
                "Accept": "application/octet-stream",
            },
        )
        return

    direct_url = f"https://github.com/{repo}/releases/download/{tag}/{asset}"
    try:
        download_file(direct_url, dest)
    except _HttpDownloadError as exc:
        if exc.code in (401, 403, 404):
            raise DataError(
                f"HTTP {exc.code} downloading release asset from {direct_url}. "
                "If this repository is private, set GITHUB_TOKEN or GH_TOKEN "
                "(or pass --token). Otherwise rebuild offline with "
                "`python -m data_pipeline all` (see tools/data_pipeline/README.md)."
            ) from None
        raise


def fetch_data(
    data_dir: Path = DEFAULT_DATA_DIR,
    *,
    repo: str = DEFAULT_REPO,
    tag: str = DEFAULT_TAG,
    asset: str = DEFAULT_ASSET,
    url: str | None = None,
    archive: Path | None = None,
    token: str | None = None,
    force: bool = False,
    quiet: bool = False,
) -> list[str]:
    """Ensure verified NSDB binaries are installed in ``data_dir``."""
    if url is not None and archive is not None:
        raise DataError("cannot specify both --url and --archive")

    expected = discover_manifests(data_dir)
    if not force:
        failures = check_data_dir(data_dir)
        if not failures:
            if not quiet:
                print(
                    f"Nuclear data already present and verified "
                    f"({len(expected)} files in {data_dir})."
                )
            return sorted(expected)

    if archive is not None:
        installed = extract_and_install(archive, data_dir, expected)
        if not quiet:
            print(
                f"Installed and verified {len(installed)} nuclear-data binaries "
                f"in {data_dir}."
            )
        return installed

    env_url = os.environ.get("NSE_DATA_URL")
    effective_url = url if url is not None else (env_url.strip() if env_url else None)
    resolved_token = resolve_token(token)

    with tempfile.TemporaryDirectory(prefix=".fetch-download-") as tmp_dir:
        tmp_archive = Path(tmp_dir) / asset
        if effective_url is not None:
            _validate_url(effective_url, _ALLOWED_SCHEMES)
            scheme = urllib.parse.urlsplit(effective_url).scheme.lower()
            dl_headers = (
                {"Authorization": f"Bearer {resolved_token}"}
                if resolved_token is not None and scheme in _REDIRECT_SCHEMES
                else None
            )
            download_file(effective_url, tmp_archive, headers=dl_headers)
        else:
            download_github_release_asset(repo, tag, asset, tmp_archive, resolved_token)
        installed = extract_and_install(tmp_archive, data_dir, expected)

    if not quiet:
        print(
            f"Installed and verified {len(installed)} nuclear-data binaries "
            f"in {data_dir}."
        )
    return installed


def _build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="fetch_data.py",
        description="Fetch, verify, and package processed NSDB nuclear-data binaries.",
    )
    sub = parser.add_subparsers(dest="command", required=True)

    fetch_p = sub.add_parser(
        "fetch",
        help="Download (or extract) and verify NSDB binaries (default command).",
    )
    fetch_p.add_argument(
        "--data-dir",
        type=Path,
        default=DEFAULT_DATA_DIR,
        help=f"Processed data directory (default: {DEFAULT_DATA_DIR})",
    )
    fetch_p.add_argument(
        "--repo",
        default=DEFAULT_REPO,
        help=f"GitHub owner/repo (default: {DEFAULT_REPO})",
    )
    fetch_p.add_argument(
        "--tag",
        default=DEFAULT_TAG,
        help=f"GitHub release tag (default: {DEFAULT_TAG})",
    )
    fetch_p.add_argument(
        "--asset",
        default=DEFAULT_ASSET,
        help=f"Release archive filename (default: {DEFAULT_ASSET})",
    )
    fetch_p.add_argument(
        "--url",
        default=None,
        help="Direct archive URL (overrides NSE_DATA_URL env var)",
    )
    fetch_p.add_argument(
        "--archive",
        type=Path,
        default=None,
        help="Local .tar.gz archive to verify and install offline",
    )
    fetch_p.add_argument(
        "--token",
        default=None,
        help="GitHub token (defaults to GITHUB_TOKEN or GH_TOKEN)",
    )
    fetch_p.add_argument(
        "--force",
        action="store_true",
        help="Re-download/re-install even if existing binaries verify cleanly",
    )
    fetch_p.add_argument(
        "--quiet",
        action="store_true",
        help="Suppress progress output on success",
    )

    check_p = sub.add_parser(
        "check",
        help="Verify existing NSDB binaries against committed manifests.",
    )
    check_p.add_argument(
        "--data-dir",
        type=Path,
        default=DEFAULT_DATA_DIR,
        help=f"Processed data directory (default: {DEFAULT_DATA_DIR})",
    )

    pkg_p = sub.add_parser(
        "package",
        help="Create a deterministic .tar.gz archive from verified binaries.",
    )
    pkg_p.add_argument(
        "--data-dir",
        type=Path,
        default=DEFAULT_DATA_DIR,
        help=f"Processed data directory (default: {DEFAULT_DATA_DIR})",
    )
    pkg_p.add_argument(
        "--output",
        type=Path,
        default=DEFAULT_OUTPUT,
        help=f"Output archive path (default: {DEFAULT_OUTPUT})",
    )

    return parser


def main(argv: Sequence[str] | None = None) -> int:
    """CLI entrypoint for ``fetch_data.py``."""
    args_list = list(sys.argv[1:] if argv is None else argv)
    if not args_list or args_list[0] not in (
        "fetch",
        "check",
        "package",
        "-h",
        "--help",
    ):
        args_list = ["fetch", *args_list]

    parser = _build_parser()
    args = parser.parse_args(args_list)

    try:
        if args.command == "check":
            expected = discover_manifests(args.data_dir)
            failures = check_data_dir(args.data_dir)
            if failures:
                for failure in failures:
                    print(f"ERROR: {failure}", file=sys.stderr)
                return 1
            print(
                f"OK: verified {len(expected)} nuclear-data binaries "
                f"in {args.data_dir}."
            )
            return 0

        if args.command == "package":
            out_path, byte_size, archive_sha = package_data(args.data_dir, args.output)
            print(f"Packaged {out_path} ({byte_size} bytes, sha256 {archive_sha})")
            return 0

        fetch_data(
            args.data_dir,
            repo=args.repo,
            tag=args.tag,
            asset=args.asset,
            url=args.url,
            archive=args.archive,
            token=args.token,
            force=args.force,
            quiet=args.quiet,
        )
        return 0
    except DataError as exc:
        print(f"fetch_data.py: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
