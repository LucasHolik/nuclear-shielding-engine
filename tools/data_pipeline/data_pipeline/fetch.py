"""Download, verify, and cache the pinned upstream files.

Fetching is not parsing: this module knows nothing about what is inside the
files. It downloads each entry of ``sources.SOURCES`` into a cache directory,
verifies the pinned SHA-256, and is idempotent — a file that is already
present and verified is not re-downloaded.

Environment override: each source names its mirror variable
(``Source.mirror_env`` — ``NSE_EPICS_MIRROR`` for the EPICS2017 rows,
``NSE_ENDF_MIRROR`` for the ENDF/B-VIII.0 neutron library). When set, the
variable replaces the directory part of that source's URL and the source's
``filename`` is appended (for networks where the upstream host is
unreachable, point it at a local mirror). Hashes are enforced regardless
of where the bytes came from.
"""

from __future__ import annotations

import hashlib
import os
import shutil
import urllib.request
from pathlib import Path

from . import __version__
from .sources import SOURCES, Source

MIRROR_ENV = "NSE_EPICS_MIRROR"  # kept for backwards compatibility
NEUTRON_MIRROR_ENV = "NSE_ENDF_MIRROR"

_CHUNK = 1 << 20
# The IAEA server answers 403 to urllib's default "Python-urllib/x.y"
# User-Agent; identify ourselves honestly instead.
_USER_AGENT = f"nse-data-pipeline/{__version__}"
_TIMEOUT_S = 120.0  # per socket operation, not whole download


def sha256_of(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while chunk := f.read(_CHUNK):
            h.update(chunk)
    return h.hexdigest()


def resolve_url(source: Source) -> str:
    mirror = os.environ.get(source.mirror_env)
    if mirror:
        return mirror.rstrip("/") + "/" + source.filename
    return source.url


def fetch_one(source: Source, raw_dir: Path, *, log=print) -> Path:
    """Ensure one verified source file exists under raw_dir; return its path."""
    raw_dir.mkdir(parents=True, exist_ok=True)
    dest = raw_dir / source.filename

    if dest.exists():
        if sha256_of(dest) == source.sha256:
            log(f"  {source.filename}: cached, hash OK")
            return dest
        raise RuntimeError(
            f"{dest} exists but its SHA-256 does not match the pinned hash for "
            f"{source.name}. Refusing to overwrite; delete it and re-run fetch."
        )

    url = resolve_url(source)
    log(f"  {source.filename}: downloading {url}")
    tmp = dest.with_suffix(dest.suffix + ".part")
    request = urllib.request.Request(url, headers={"User-Agent": _USER_AGENT})
    try:
        with (
            urllib.request.urlopen(request, timeout=_TIMEOUT_S) as resp,
            open(tmp, "wb") as out,
        ):
            shutil.copyfileobj(resp, out, _CHUNK)
        got = sha256_of(tmp)
        if got != source.sha256:
            raise RuntimeError(
                f"SHA-256 mismatch for {source.name} downloaded from {url}:\n"
                f"  expected {source.sha256}\n"
                f"  got      {got}\n"
                f"The pinned inputs are frozen; a mismatch means the upstream "
                f"file changed or the download was corrupted. Not keeping it."
            )
        tmp.replace(dest)
    finally:
        tmp.unlink(missing_ok=True)
    log(f"  {source.filename}: verified")
    return dest


def fetch_all(raw_dir: Path, *, log=print) -> dict[str, Path]:
    """Fetch every pinned source; return {source name: verified path}."""
    return {s.name: fetch_one(s, raw_dir, log=log) for s in SOURCES}


def verified_path(name: str, raw_dir: Path) -> Path:
    """Path of an already-fetched source, re-verifying the hash. Hard error
    if missing — build never silently downloads."""
    from .sources import by_name

    source = by_name(name)
    dest = raw_dir / source.filename
    if not dest.exists():
        raise FileNotFoundError(
            f"{dest} is missing. Run `python -m data_pipeline fetch` first."
        )
    if sha256_of(dest) != source.sha256:
        raise RuntimeError(
            f"{dest} does not match the pinned SHA-256 for {source.name}; "
            f"delete it and re-run fetch."
        )
    return dest
