# Design and code decisions

Open and closed design and code decisions (`D-001` onwards).

Pre-migration locked project decisions and phase-specific decisions remain in [docs/rough_plan.md](rough_plan.md), [docs/plan.md](plan.md) and [docs/completed_plan.md](completed_plan.md) under their original identifiers.

## Open

No new open decisions are recorded here yet. Phase 10's remaining open calls (`P3-O6`, `P4-O7` / `FW-1` openmc 0.16.0 residue, and the suggested workflow YAML-load check) continue to be tracked in [docs/plan.md](plan.md) until Phase 10 retires.

## Closed

### D-001: Target platforms

- **Question**: Which target platforms must the engine, GUI, CLI, data pipeline and tests support?
- **Context**: The user develops on macOS (Apple Silicon M5) and Windows 11 (x64, plus Windows on ARM verification), and agents and CI also run on Linux (x64 and ARM64).
- **Options considered**:
  - Support a single desktop operating system to avoid cross-platform toolchain and runtime variance.
  - Support macOS (Apple Silicon), Windows (x64 and ARM64) and Linux (x64 and ARM64) across the full stack.
- **Choice**: Support macOS (Apple Silicon), Windows (x64 and ARM64) and Linux (x64 and ARM64), with the C++ engine, CLI and test suite headless everywhere, the GUI requiring OpenGL 3.3 core, and the Python data pipeline tested on all five CI runner labels.
- **Reason**: Cross-platform portability is a core project goal. Testing on both x86-64 and AArch64 catches real architecture-dependent defects (for example `catch_discover_tests` JSON parsing differences and libm/numpy ULP differences across C runtimes).
- **Decided by**: Lucas (established in Phase 0 and Phase 10; recorded here on 2026-12-03).

### D-002: NIST XCOM / ESTAR validation tables licensing record

- **Question**: How should the NIST Standard Reference Data (XCOM SRD 8, ESTAR SRD 124) validation tables under `data/photon/` and `data/electron/` be licensed and attributed?
- **Context**: Both datasets are NIST Standard Reference Data protected under the Standard Reference Data Act (PL 90-396, 15 U.S.C. 290(e)), so keeping them in the repository without an unresolved-terms notice required either formal NIST permission or removing them in favour of on-demand fetching or independent tabulations.
- **Options considered**:
  - Obtain written permission from NIST for non-commercial offline validation-reference use in a public GitHub repository.
  - Remove the NIST reference files from git and fetch them on demand.
  - Replace the NIST reference files with independent tabulations.
- **Choice**: Keep the validation reference files committed in git with explicit citations and a 0BSD carve-out stating that 0BSD covers only this project's own code and documentation.
- **Reason**: On 2026-12-03, Dr Jack L. Glover (PhD, Radiation Physics Division, NIST, CC `data@nist.gov`) replied by email granting written permission: "The use cases you mentioned are fine, in my opinion. Just reference XCOM as appropriate."
- **Decided by**: Lucas (with NIST written confirmation from Dr Jack L. Glover, 2026-12-03).

### D-003: Nuclear-data binary distribution via GitHub Release assets and Python stdlib fetcher

- **Question**: How should `data/processed/*.bin` (~171 MB) be distributed and fetched once removed from Git LFS?
- **Context**: Clones and CI runs should consume zero Git LFS bandwidth without rewriting git history. The committed `data/processed/*.json` manifests remain in git and carry each binary's expected NSDB `payload_sha256` digest.
- **Options considered**:
  - CMake `-P` script: requires no Python, but cannot cleanly inspect NSDB binary headers, stream-hash a payload slice, or strip `Authorization` headers across GitHub Release cross-host redirects.
  - Python 3 stdlib script (`scripts/fetch_data.py`): zero external dependencies, runs on Python >= 3.9 (including stock macOS `/usr/bin/python3`, Linux `python3`, and Windows `python`), validates NSDB headers and payload SHA-256 against `data/processed/*.json`, supports local archive/URL overrides and `GITHUB_TOKEN`/`GH_TOKEN` authentication for private mirrors or higher API rate limits, and provides a deterministic `package` subcommand.
- **Choice**: Untrack `data/processed/*.bin`, distribute them as GitHub Release tag `data-v1` asset `nse-nuclear-data-v1.tar.gz` (tag `data-v1` avoids triggering `.github/workflows/ci.yml`'s `v*` push trigger, and gzip extracts quickly across all CI runners without extra dependencies), and ship `scripts/fetch_data.py` with `fetch` (default), `check`, and `package` modes.
- **Reason**: Zero LFS bandwidth, zero third-party dependencies, cross-platform across Linux/macOS/Windows, offline-testable, and verifies exact NSDB payload integrity before atomic installation.
- **Decided by**: Lucas (2026-12-03).
