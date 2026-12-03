"""`python -m data_pipeline <command>`: fetch, build, build-epics,
build-neutron, emit-header, validate, all. `build` is build-epics (photon,
relaxation, electron) followed by build-neutron.

Orchestration only: resolves repository paths and glues fetch -> readers ->
extract -> binfmt -> manifest -> validate together. All real work lives in
the single-responsibility modules; this file changes only when the command
surface changes.
"""

from __future__ import annotations

import argparse
import os
import shutil
import sys
from pathlib import Path

from . import (
    atomic,
    binfmt,
    emit_header,
    extract_electron,
    extract_neutron,
    extract_photon,
    extract_relaxation,
    fetch,
    manifest,
    readers,
    validate_estar,
    validate_neutron,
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
        docs_plan = candidate / "docs" / "rough_plan.md"
        if docs_plan.exists() and (candidate / "data").is_dir():
            return candidate
    raise SystemExit(
        "cannot locate the repository root (looked for docs/rough_plan.md); "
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
    name: str,
    out_dir: Path,
    root: Path,
    entries,
    sources,
    extra=None,
    elements=None,
) -> None:
    bin_path = out_dir / f"{name}.bin"
    data, sha = binfmt.encode(entries)
    text = manifest.render_manifest(
        library=name,
        sources=sources,
        elements=(sorted({e.z for e in entries}) if elements is None else elements),
        payload_sha256=sha,
        repo_root=root,
        extra=extra,
    )
    # Together: a .bin and the manifest recording its hash (atomic.py).
    atomic.write_files({bin_path: data, out_dir / f"{name}.json": text.encode("utf-8")})
    size_mb = bin_path.stat().st_size / 1e6
    print(
        f"  {bin_path.name}: {len(entries)} arrays, {size_mb:.1f} MB, "
        f"payload sha256 {sha[:12]}…"
    )


def cmd_build(root: Path) -> None:
    cmd_build_epics(root)
    cmd_build_neutron(root)


def cmd_build_epics(root: Path) -> None:
    """photon, relaxation and electron: the three EPICS2017 libraries.

    Separate from neutron because the two need different raw inputs and are
    regenerated for different reasons - Phase 10 P5 regenerated these three
    and had to leave neutron's bytes (and manifests) untouched.
    """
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
    del relaxation_raw


# The official-library tarball's internal directory prefix.
_ENDF_TAR_PREFIX = "endfb-viii.0-hdf5"
# Stream-mode read size. tarfile's default is one 10 KiB record, so passing
# over the 12.7 GiB the tarball decompresses to is ~1.3 million small reads,
# and the Python per read, not liblzma, set the pace (see _extract_members).
_TAR_READ = 1 << 20


def _neutron_subset() -> tuple[list[tuple[str, int, int, float]], list[str]]:
    """(nuclide rows, thermal names) the preset materials need (D2)."""
    rows: list[tuple[str, int, int, float]] = []
    for symbol in extract_neutron.subset_elements():
        rows += readers.natural_isotopes(symbol)
    rows.sort(key=lambda r: (r[1], r[2]))
    return rows, sorted(extract_neutron.THERMAL_LAW_IDS)


def _ensure_neutron_files(raw: Path) -> Path:
    """Extract the subset's HDF5 members from the verified tarball into the
    raw cache (idempotent); returns the library directory."""
    rows, thermal = _neutron_subset()
    lib_dir = raw / _ENDF_TAR_PREFIX
    members = [f"{_ENDF_TAR_PREFIX}/neutron/{name}.h5" for name, *_ in rows]
    members += [f"{_ENDF_TAR_PREFIX}/thermal/{name}.h5" for name in thermal]
    missing = [m for m in members if not (raw / m).exists()]
    if not missing:
        return lib_dir
    name = by_name("endfb80_hdf5").filename
    _say(f"  checking the SHA-256 of {name} before extracting…")
    tar_path = fetch.verified_path("endfb80_hdf5", raw)
    size = tar_path.stat().st_size
    _say(
        f"  extracting {len(missing)} HDF5 files from {tar_path.name} in one "
        f"pass over {size / (1 << 30):.1f} GiB (minutes; progress every 5%)"
    )
    with open(tar_path, "rb") as f:
        _extract_members(f, raw, missing, total_bytes=size)
    return lib_dir


def _say(msg: str) -> None:
    """print, flushed: a long step's progress must show even when piped."""
    print(msg, flush=True)


def _extract_members(
    fileobj,
    dest_dir: Path,
    wanted: list[str],
    *,
    total_bytes: int | None = None,
    log=_say,
):
    """Extract the named regular files from an xz tarball in ONE forward pass.

    STREAM mode ("r|xz"), not "r:xz", and the reason is the whole function:
    an xz stream can only be decompressed forwards, so a random-access tarfile
    asked for members out of archive order - `missing` is in (Z, A) order -
    rewinds to the start and decompresses again for every backward step. Over
    the 3.4 GB ENDF/B-VIII.0 tarball that wrote 5 of 41 files in 24 minutes
    (plan.txt, P4). Stream mode cannot seek backwards at all, which is what
    makes "one pass" a property of the code rather than of the member order.

    Threads cannot help: the tarball is ONE xz block (`xz -l`: 1 stream, 1
    block, 12.7 GiB uncompressed), and a block decompresses only from its
    start, on one core, in every tool. Measured on one 4-core Linux box,
    2026-09-25: `xz -dc` alone 239 s, GNU tar 260 s, this function 270 s
    (701 s with tarfile's default 10 KiB reads, hence `_TAR_READ`).

    Each file is written to `<name>.part` and renamed, so an interrupted run
    never leaves a truncated .h5 that the next run's exists() check accepts.
    Destinations are built from `wanted`, never from the archive's own names.

    PROGRESS: a line as each wanted file STARTS, numbered out of the total;
    and, given `total_bytes`, a line each time another 5% of the compressed
    archive has been read - most of the pass is spent passing over members
    nobody asked for, and without it the run goes silent for minutes.
    """
    import tarfile
    import time

    n, left, start = len(wanted), set(wanted), time.monotonic()
    next_pct = 5

    def heartbeat() -> None:
        nonlocal next_pct
        if not total_bytes:
            return
        pct = 100 * fileobj.tell() // total_bytes
        if pct < next_pct:
            return
        log(
            f"    ... {pct}% of the archive read, {n - len(left)}/{n} files "
            f"done, {time.monotonic() - start:.0f} s"
        )
        next_pct = (pct // 5 + 1) * 5

    with tarfile.open(fileobj=fileobj, mode="r|xz", bufsize=_TAR_READ) as tf:
        for member in tf:
            heartbeat()
            if member.name not in left:
                continue
            if not member.isfile():
                raise RuntimeError(f"tarball member {member.name} is not a file")
            log(f"    [{n - len(left) + 1:>{len(str(n))}}/{n}] {member.name}")
            dest = dest_dir.joinpath(*member.name.split("/"))
            dest.parent.mkdir(parents=True, exist_ok=True)
            part = dest.with_name(dest.name + ".part")
            try:
                with tf.extractfile(member) as src, open(part, "wb") as out:
                    shutil.copyfileobj(src, out, 1 << 20)
                part.replace(dest)
            finally:
                part.unlink(missing_ok=True)
            left.discard(member.name)
            if not left:
                break
    if left:
        raise RuntimeError(f"tarball is missing members: {sorted(left)[:5]}")
    log(f"    done: {n}/{n} files in {time.monotonic() - start:.0f} s")


def cmd_build_neutron(root: Path) -> None:
    paths = _paths(root)
    raw, out = paths["raw"], paths["processed"]

    print("building neutron.bin (ENDF/B-VIII.0, 293.6 K)…")
    lib_dir = _ensure_neutron_files(raw)
    rows, thermal_names = _neutron_subset()
    abundances = {name: ab for name, _z, _a, ab in rows}
    nuclides = [
        readers.read_incident_neutron(lib_dir / "neutron" / f"{name}.h5")
        for name, *_ in rows
    ]
    thermal = [
        readers.read_thermal(lib_dir / "thermal" / f"{name}.h5")
        for name in thermal_names
    ]
    entries, thermal_entries, stats = extract_neutron.extract(
        nuclides, abundances, thermal
    )
    elements = sorted({z for _name, z, _a, _ab in rows})
    common = {
        "temperature": "293.6 K",
        "openmc_version": readers.openmc_version(),
    }
    _build_library(
        "neutron",
        out,
        root,
        entries,
        [by_name("endfb80_hdf5")],
        elements=elements,
        extra=common
        | {
            "preset_material_elements": {
                k: list(v) for k, v in extract_neutron.PRESET_MATERIAL_ELEMENTS.items()
            },
            "neutron": {"nuclides": stats["nuclides"]},
        },
    )
    _build_library(
        "neutron_thermal",
        out,
        root,
        thermal_entries,
        [by_name("endfb80_hdf5")],
        elements=[1],  # both v1 laws bind hydrogen
        extra=common | {"thermal": stats["thermal"]},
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

    n_report = validate_neutron.validate(
        paths["processed"] / "neutron.bin",
        paths["processed"] / "neutron_thermal.bin",
        root / "tests" / "references" / "neutron_thermal_reference.json",
    )
    n_report_path = paths["processed"] / "neutron_validation_report.json"
    validate_neutron.write_report(n_report, n_report_path)
    nc = n_report["counts"]
    print(
        f"Neutron validation: {nc['compared']} spot checks, "
        f"{nc['distributions_checked']} distributions checked"
    )
    for w in n_report["worst"][:5]:
        print(f"  worst {w['what']}: {w['rel_diff']:+.3%} ({w['nuclide']})")
    print(f"  failures: {nc['failed']}")
    print(f"  report: {n_report_path}")
    print(f"  GATE {'PASS' if n_report['pass'] else 'FAIL'}")
    return report["pass"] and e_report["pass"] and n_report["pass"]


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        prog="data_pipeline",
        description="Phase 0 evaluated-data pipeline: fetch EPICS2017, "
        "build NSDB binaries, validate against XCOM.",
    )
    parser.add_argument("--root", help="repository root (default: auto-detect)")
    parser.add_argument(
        "command",
        choices=[
            "fetch",
            "build",
            "build-epics",
            "build-neutron",
            "emit-header",
            "validate",
            "all",
        ],
    )
    args = parser.parse_args(argv)
    root = find_repo_root(args.root)

    if args.command in ("fetch", "all"):
        cmd_fetch(root)
    if args.command in ("build", "all"):
        cmd_build(root)
    if args.command == "build-epics":
        cmd_build_epics(root)
    if args.command == "build-neutron":
        cmd_build_neutron(root)
    if args.command in ("emit-header", "all"):
        cmd_emit_header(root)
    if args.command in ("validate", "all") and not cmd_validate(root):
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
