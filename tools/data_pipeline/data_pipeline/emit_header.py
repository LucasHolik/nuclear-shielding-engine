"""Emit engine/include/nse/data/atomic_weights.hpp from photon.json.

Converting sigma (barns/atom) to macroscopic quantities needs A_i. The
Phase 0 gate used the manifest's `atomic_weight_amu` (openmc's standard
weights); the C++ XCOM regression must use bit-identical A_i to reproduce
the gate's numbers, and the engine does not parse JSON at runtime. So the
weights are baked into a committed, generated header — same policy as the
binaries: a regenerable cache whose source of truth is this script.

The manifest's `payload_sha256` is embedded too, so the C++ suite (which
runs no Python) can assert the header was regenerated together with
photon.bin: the committed-binary test compares this constant against
photon.bin's actual payload hash.

Float formatting: Python's `repr(float)` is the shortest decimal string
that round-trips to the same IEEE-754 double; C++ parses that same string
to the same bits (both round-to-nearest), so A_i is bit-identical across
the two stacks.

The rendered text is clang-format-clean under the repo's .clang-format
(Allman braces, trailing comments aligned per block), so scripts/format.sh
is a no-op on the committed header and regeneration stays byte-identical.
"""

from __future__ import annotations

from pathlib import Path

from . import manifest

MIN_Z = 1
MAX_Z = 100

HEADER_REL_PATH = Path("engine/include/nse/data/atomic_weights.hpp")


def render(atomic_weight_amu: dict[int, float], payload_sha256: str) -> str:
    """Return the full text of atomic_weights.hpp."""
    missing = [z for z in range(MIN_Z, MAX_Z + 1) if z not in atomic_weight_amu]
    if missing:
        raise ValueError(f"manifest missing atomic weights for Z={missing}")

    lines = [
        "#pragma once",
        "",
        "// GENERATED FILE — do not edit by hand.",
        "// Regenerate with:  python -m data_pipeline emit-header",
        "//",
        "// Standard atomic weights A_i (amu), Z = 1..100, copied verbatim",
        "// from data/processed/photon.json's atomic_weight_amu so the C++",
        "// stack uses the exact A_i the Phase 0 XCOM gate used. The embedded",
        "// payload hash ties this header to photon.bin: the committed-binary",
        "// test fails if the binary is regenerated without this header.",
        "",
        "#include <array>",
        "#include <string_view>",
        "",
        "namespace nse::data",
        "{",
        "",
        f"inline constexpr int atomic_weight_min_z = {MIN_Z};",
        f"inline constexpr int atomic_weight_max_z = {MAX_Z};",
        "",
        "// Indexed by Z - 1.",
        f"inline constexpr std::array<double, {MAX_Z}> atomic_weight_amu_table = {{{{",
    ]
    # Trailing comments aligned across the block (clang-format style):
    # every value padded to the widest "<repr>," in the table.
    width = max(len(repr(atomic_weight_amu[z])) + 1 for z in range(MIN_Z, MAX_Z + 1))
    for z in range(MIN_Z, MAX_Z + 1):
        value = f"{atomic_weight_amu[z]!r},"
        lines.append(f"    {value:<{width}} // Z = {z}")
    lines += [
        "}};",
        "",
        "// SHA-256 (hex) of photon.bin's payload, from its manifest.",
        "inline constexpr std::string_view photon_payload_sha256 =",
        f'    "{payload_sha256}";',
        "",
        "} // namespace nse::data",
        "",
    ]
    return "\n".join(lines)


def emit(repo_root: Path) -> Path:
    """Read photon.json, write the header; return the header path."""
    photon_json = repo_root / "data" / "processed" / "photon.json"
    doc = manifest.read_manifest(photon_json)
    weights = {int(z): float(a) for z, a in doc["atomic_weight_amu"].items()}
    out_path = repo_root / HEADER_REL_PATH
    text = render(weights, doc["payload_sha256"])
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text(text, encoding="utf-8", newline="\n")
    return out_path
