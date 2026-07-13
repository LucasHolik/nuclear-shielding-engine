"""`python -m data_pipeline fetch|build|validate|all`

Orchestration only: resolves repository paths and glues fetch -> readers ->
extract -> binfmt -> manifest -> validate together. All real work lives in
the single-responsibility modules; this file changes only when the command
surface changes.
"""

from __future__ import annotations

import argparse
import os
import sys
from pathlib import Path

from . import (
    binfmt,
    emit_header,
    extract_electron,
    extract_photon,
    extract_relaxation,
    fetch,
    manifest,
    readers,
    validate_estar,
    validate_xcom,
)
from .sources import by_name

ROOT_ENV = "NSE_ROOT"


def find_repo_root(explicit: str | None = None) -> Path:
    if explicit:
        return Path(explicit).resolve()
    if ROOT_ENV in os.environ:
        return Path(os.environ[ROOT_ENV]).resolve()
    here = Path.cwd().resolve()
    for candidate in (here, *here.parents):
        if (candidate / "rough_plan.txt").exists() and (candidate / "data").is_dir():
            return candidate
    raise SystemExit(
        "cannot locate the repository root (looked for rough_plan.txt); "
        f"run from inside the repo, pass --root, or set {ROOT_ENV}"
    )


def _paths(root: Path) -> dict[str, Path]:
    return {
        "raw": root / "data" / "raw",
        "processed": root / "data" / "processed",
        "xcom": root / "data" / "photon",
        "estar": root / "data" / "electron",
    }


def cmd_fetch(root: Path) -> None:
    print("fetching pinned sources:")
    fetch.fetch_all(_paths(root)["raw"])


def _build_library(
    name: str, out_dir: Path, root: Path, entries, sources, extra=None
) -> None:
    bin_path = out_dir / f"{name}.bin"
    sha = binfmt.write(bin_path, entries)
    manifest.write_manifest(
        out_dir / f"{name}.json",
        library=name,
        sources=sources,
        elements=sorted({e.z for e in entries}),
        payload_sha256=sha,
        repo_root=root,
        extra=extra,
    )
    size_mb = bin_path.stat().st_size / 1e6
    print(
        f"  {bin_path.name}: {len(entries)} arrays, {size_mb:.1f} MB, "
        f"payload sha256 {sha[:12]}…"
    )


def cmd_build(root: Path) -> None:
    paths = _paths(root)
    raw, out = paths["raw"], paths["processed"]

    print("building photon.bin (EPDL2017)…")
    epdl = fetch.verified_path("epdl2017", raw)
    photon_raw = readers.read_photoatomic(epdl)
    weights = {z: photon_raw[z]["atomic_weight_amu"] for z in sorted(photon_raw)}
    _build_library(
        "photon",
        out,
        root,
        extract_photon.extract(photon_raw),
        [by_name("epdl2017")],
        extra={"atomic_weight_amu": weights},
    )
    del photon_raw

    print("building relaxation.bin (EADL2017)…")
    eadl = fetch.verified_path("eadl2017", raw)
    relaxation_raw = readers.read_relaxation(eadl)
    _build_library(
        "relaxation",
        out,
        root,
        extract_relaxation.extract(relaxation_raw),
        [by_name("eadl2017")],
    )

    print("building electron.bin (EEDL2017)…")
    eedl = fetch.verified_path("eedl2017", raw)
    binding_ev = {z: d["binding_energy_eV"] for z, d in relaxation_raw.items()}
    _build_library(
        "electron",
        out,
        root,
        extract_electron.extract(readers.read_electroatomic(eedl), binding_ev),
        [by_name("eedl2017"), by_name("eadl2017")],
    )


def cmd_emit_header(root: Path) -> None:
    out = emit_header.emit(root)
    print(f"wrote {out.relative_to(root)}")


def cmd_validate(root: Path) -> bool:
    paths = _paths(root)
    photon_bin = paths["processed"] / "photon.bin"
    photon_manifest = manifest.read_manifest(paths["processed"] / "photon.json")
    weights = {int(z): a for z, a in photon_manifest["atomic_weight_amu"].items()}

    report = validate_xcom.validate(photon_bin, paths["xcom"], weights)
    report_path = paths["processed"] / "xcom_validation_report.json"
    validate_xcom.write_report(report, report_path)

    c = report["counts"]
    print(
        f"XCOM validation: {c['compared']} comparisons across "
        f"{len(report['elements'])} elements"
    )
    print(
        f"  excluded: {c['out_of_window']} out-of-window points, "
        f"{c['near_edge']} near-edge points, "
        f"{c['non_dominant']} non-dominant process values"
    )
    print(f"  widened-tolerance comparisons: {report['widened_tolerance_counts']}")
    for name, w in sorted(report["worst_per_process"].items()):
        print(
            f"  worst {name}: {w['rel_diff']:+.3%} at "
            f"Z={w['z']}, {w['energy_mev']:.6g} MeV"
        )
    print(f"  failures: {c['failed']}")
    print(f"  report: {report_path}")
    print(f"  GATE {'PASS' if report['pass'] else 'FAIL'}")

    e_report = validate_estar.validate(
        paths["processed"] / "electron.bin", paths["estar"], weights
    )
    e_report_path = paths["processed"] / "estar_validation_report.json"
    validate_estar.write_report(e_report, e_report_path)

    ec = e_report["counts"]
    print(
        f"ESTAR validation: {ec['compared']} comparisons across "
        f"{len(e_report['materials'])} materials"
    )
    for name, w in sorted(e_report["worst_per_quantity"].items()):
        print(
            f"  worst {name}: {w['rel_diff']:+.3%} at "
            f"material {w['material']}, {w['energy_mev']:.6g} MeV"
        )
    print(f"  failures: {ec['failed']}")
    print(f"  report: {e_report_path}")
    print(f"  GATE {'PASS' if e_report['pass'] else 'FAIL'}")
    return report["pass"] and e_report["pass"]


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        prog="data_pipeline",
        description="Phase 0 evaluated-data pipeline: fetch EPICS2017, "
        "build NSDB binaries, validate against XCOM.",
    )
    parser.add_argument("--root", help="repository root (default: auto-detect)")
    parser.add_argument(
        "command", choices=["fetch", "build", "emit-header", "validate", "all"]
    )
    args = parser.parse_args(argv)
    root = find_repo_root(args.root)

    if args.command in ("fetch", "all"):
        cmd_fetch(root)
    if args.command in ("build", "all"):
        cmd_build(root)
    if args.command in ("emit-header", "all"):
        cmd_emit_header(root)
    if args.command in ("validate", "all"):
        if not cmd_validate(root):
            return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
