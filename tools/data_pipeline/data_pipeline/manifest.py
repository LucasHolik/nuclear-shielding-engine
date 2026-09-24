"""Provenance manifests — one JSON per binary, committed alongside it.

The manifest ties a binary to exactly what produced it: pinned source files
(with hashes), pipeline version and git commit, generation date, window,
units, element list, and the binary's payload hash. Regenerating from
identical inputs yields an identical payload hash (asserted by a test); the
manifest's `generated` timestamp is informational and excluded from that
determinism claim.
"""

from __future__ import annotations

import json
import subprocess
from datetime import datetime, timezone
from pathlib import Path

from . import __version__, window
from .sources import Source


def git_commit(repo_root: Path) -> str:
    try:
        out = subprocess.run(
            ["git", "rev-parse", "HEAD"],
            cwd=repo_root,
            check=True,
            capture_output=True,
            text=True,
            encoding="utf-8",
            timeout=10,
        )
        return out.stdout.strip()
    except (OSError, subprocess.SubprocessError):
        # Everything `subprocess.run` can raise here, named rather than
        # caught blind: no git on PATH or an unreadable cwd is an OSError,
        # and a non-zero exit (check=True) or the 10 s timeout is a
        # SubprocessError. A provenance field is not worth failing a build
        # over, which is why this returns "unknown" - but a blind `except`
        # also swallowed any mistake in the body above it, reporting a typo
        # here as a repository with no commit.
        return "unknown"


def write_manifest(
    path: Path,
    *,
    library: str,
    sources: list[Source],
    elements: list[int],
    payload_sha256: str,
    repo_root: Path,
    extra: dict | None = None,
) -> None:
    doc = {
        "library": library,
        "format": "NSDB",
        "format_version": 1,
        "spec": "docs/data_format.md",
        "generated": datetime.now(timezone.utc).isoformat(timespec="seconds"),
        "pipeline": {
            "package": "nse-data-pipeline",
            "version": __version__,
            "git_commit": git_commit(repo_root),
        },
        "sources": [
            {
                "name": s.name,
                "library": s.library,
                "sublibrary": s.sublibrary,
                "filename": s.filename,
                "url": s.url,
                "sha256": s.sha256,
            }
            for s in sources
        ],
        "transport_window_mev": [window.WINDOW_LO, window.WINDOW_HI],
        "units": {
            "energy": "MeV",
            "cross_section": "barns/atom",
            "momentum_transfer": "inverse angstroms",
        },
        "elements": elements,
        "payload_sha256": payload_sha256,
    }
    if extra:
        doc.update(extra)
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(
        json.dumps(doc, indent=2, sort_keys=False) + "\n",
        encoding="utf-8",
        newline="\n",
    )


def read_manifest(path: Path) -> dict:
    return json.loads(Path(path).read_text(encoding="utf-8"))
