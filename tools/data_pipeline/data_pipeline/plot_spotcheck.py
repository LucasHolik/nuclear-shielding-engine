"""Visual spot-check of extracted photon tables (plan.txt step 4).

Usage: python -m data_pipeline.plot_spotcheck [output.png]

Plots the committed photon.bin cross sections for Pb and Al with the XCOM
reference points overlaid — edges, thresholds and magnitudes should agree
by eye (and do, per validate_xcom, everywhere the libraries are
methodologically comparable). Not part of the automated suite; matplotlib
only imported here.
"""

from __future__ import annotations

import sys
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402

from . import binfmt, extract_photon, manifest, validate_xcom  # noqa: E402
from .cli import find_repo_root  # noqa: E402

N_A = validate_xcom.N_AVOGADRO

PROCESSES = (
    ("photoelectric", extract_photon.TABLE_PHOTOELECTRIC, 3, "tab:red"),
    ("incoherent", extract_photon.TABLE_INCOHERENT, 2, "tab:blue"),
    ("coherent", extract_photon.TABLE_COHERENT, 1, "tab:green"),
    ("pair (nuclear)", extract_photon.TABLE_PAIR_NUCLEAR, 4, "tab:purple"),
    ("pair (electron)", extract_photon.TABLE_PAIR_ELECTRON, 5, "tab:orange"),
)


def main(argv: list[str]) -> int:
    out = Path(argv[1]) if len(argv) > 1 else Path("spotcheck.png")
    root = find_repo_root()
    bf = binfmt.BinFile(root / "data" / "processed" / "photon.bin")
    man = manifest.read_manifest(root / "data" / "processed" / "photon.json")
    files = validate_xcom.xcom_files(root / "data" / "photon")

    fig, axes = plt.subplots(1, 2, figsize=(14, 6), sharey=False)
    for ax, (z, label) in zip(axes, ((82, "Pb"), (13, "Al"))):
        to_cm2g = N_A * 1e-24 / man["atomic_weight_amu"][str(z)]
        rows = validate_xcom.parse_xcom_file(files[z])
        for name, tid, xcom_col, color in PROCESSES:
            energy = bf.get(z, tid, binfmt.COMP_E)
            sigma = bf.get(z, tid, binfmt.COMP_VALUE) * to_cm2g
            ax.plot(energy, sigma, color=color, lw=1.2,
                    label=f"{name} (EPDL2017)")
            mask = rows[:, xcom_col] > 0
            ax.plot(rows[mask, 0], rows[mask, xcom_col], ".", color=color,
                    ms=3.5, alpha=0.6)
        ax.set_xscale("log")
        ax.set_yscale("log")
        ax.set_xlim(1e-3, 1e2)
        ax.set_title(f"{label} (Z={z}) — lines: pipeline, dots: XCOM")
        ax.set_xlabel("photon energy [MeV]")
        ax.set_ylabel("mass attenuation [cm$^2$/g]")
        ax.grid(alpha=0.25, which="both")
        ax.legend(fontsize=8)
    fig.tight_layout()
    fig.savefig(out, dpi=140)
    print(f"wrote {out}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
