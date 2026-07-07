# ARCHITECTURE.md

The repository **map**: what each module is, the one responsibility it owns,
and which architectural seam it implements. CLAUDE.md holds the *policy*
(conventions, philosophy, workflow); this file holds the *layout*. Read the
"Design philosophy: modified SOLID" section of CLAUDE.md first — the seams
named there are the ones mapped below.

## How to keep this file honest

Update it when a **seam** is added, moved, or retired — a new `Process`
subclass, a new tally, the geometry/navigator landing, a new top-level
directory or CMake target — **not** on every file. Seam-level changes are
rare and already significant enough to document; a per-file inventory would
rot immediately (use `git ls-files` / `tree` for that). If a change to the
transport loop is needed to add physics, the design — not this doc — is
broken (see Open/Closed in CLAUDE.md). Keep entries to a sentence or two of
*intent*; do not paste signatures.

Current milestone: **Phase 3 (analytic attenuation baseline) complete** —
the data layer feeds a first physics seam (`nse/physics/`) and a live GUI
plot. The Monte Carlo transport engine is the next build-out. Modules that do
not yet exist are marked *(planned)* and describe the intended seam, not code
on disk.

## Top-level layout

| Path | Owns | Seam |
| --- | --- | --- |
| `engine/` | The `nse::engine` static library (`nse::engine` alias, public headers under `engine/include/nse/`). Pure C++20, **no GUI dependencies**. | The whole physics core; the engine/GUI boundary (Dependency Inversion). |
| `app/` | The `nse_app` GUI: GLFW/GL context (`platform/`), ImGui/ImPlot panels (`ui/`, incl. the live Attenuation baseline panel), our own 3D scene renderer (`render/`), and startup nuclear-data loading into preset Materials (`model/`, non-fatal on missing data). | Consumes the engine only through a narrow run/read/report interface (Interface Segregation). |
| `tools/data_pipeline/` | Offline Python preprocessor. The **only** place raw evaluated formats (ENDF-6/ACE/HDF5, via `openmc.data`) are read; emits the `.bin`/`.json` cache and the generated `atomic_weights.hpp`. | Keeps raw-format parsing out of the engine entirely (Dependency Inversion). |
| `data/processed/` | Runtime nuclear-data binaries (`photon.bin`, `electron.bin`, `relaxation.bin`) + JSON sidecars. A **regenerable cache**, committed for convenience, SHA-256-validated on open. | The data the engine actually memory-maps. |
| `data/photon/` | NIST XCOM per-element text data. **Validation/regression reference only — never the runtime source.** | Feeds the Phase 0 XCOM acceptance gate. |
| `docs/` | Physics & algorithms write-up (`physics_and_simulation.typ`/`.pdf`) and the binary-format contract (`data_format.md`). | The design authority the engine data layer is written against. |
| `cmake/` | One pinned FetchContent module per third-party dep (GLFW, ImGui, ImPlot, Catch2). | Dependency pinning; GUI deps declared only under `NSE_BUILD_APP`. |
| `tests/` | Catch2 unit tests, offline and headless. Mirrors `engine/`'s layout. | Enforces the acceptance criteria that graduate into permanent regressions. |
| `rough_plan.txt` | Locked decisions, interaction tables, milestone ladder. | Project-level source of truth. |
| `cpp/`, `main.cpp` | **Legacy prototype** (natural units, mass attenuation in cm²/g). May be referenced, **never extended.** | None — pre-rewrite code. |

## Engine internals (`engine/include/nse/`, `engine/src/`)

### Data layer — `nse/data/` (built)

The seam that turns bytes on disk into physics-ready lookups. Each class has
one job:

- `mapped_file` — memory-maps (or reads) a file into a read-only byte span;
  owns the mapping lifetime. Knows nothing about the format.
- `nsdb` — the on-disk NSDB format constants (magic, header/TOC sizes,
  component and dtype tags). The single in-code mirror of `docs/data_format.md`.
- `data_library` — opens an NSDB blob, verifies the payload SHA-256, and hands
  out typed component spans (`f64(z, table_id, component)` etc.). The engine's
  one entry point to the on-disk data.
- `cross_section_table` — interpolates a single log-log cross-section grid
  (with edge-side handling). **Only** interpolates; no material or transport
  knowledge.
- `photon_tables` — the photon process taxonomy (photoelectric, incoherent,
  coherent, pair-nuclear, pair-electron) and their table IDs / thresholds.
- `material` — composition → macroscopic cross-sections, combining per-element
  tables with atomic weights and number densities.
- `atomic_weight` / `atomic_weights` (generated) — element atomic-weight lookup;
  the `.hpp` is emitted by the data pipeline, not hand-edited.
- `sha256` — hashing for the payload-integrity check.
- `errors` — the data layer's exception types.

### Physics — `nse/physics/` (built)

The first physics seam consuming the data layer. Full SOLID applies (this is
not the hot path).

- `attenuation` — the closed-form Beer-Lambert uncollided-beam baseline
  (`T = exp(-mu x)`, mean-free-path / half- and tenth-value layers). Split by
  SRP into pure math (no data dependency, reusable by Phase 4's MC
  validation) and a thin **Material adapter** (`linear_attenuation`,
  `transmission_vs_thickness`, `attenuation_vs_energy`) — the narrow analytic
  interface the GUI consumes, handing back plain `Curve` arrays. It is the
  ground truth Phase 4's scatter-disabled Monte Carlo must reproduce.

### Transport core *(planned)*

The hot path and its seams, per `rough_plan.txt` and the physics write-up. When
these land, add them here:

- `Process` interface + `ProcessManager` — one subclass per physics process
  (photoelectric, Compton, Rayleigh, pair). Adding physics = new subclass +
  registration, **never** editing the transport loop (Open/Closed). Every
  `sample()` conserves energy and returns deposited energy + secondaries
  (Liskov, enforced by the per-history energy-conservation audit).
- `TransportLoop` — the history/flight-step inner loop. Data-oriented, flat
  arrays; SOLID relaxed here for cache locality (see CLAUDE.md).
- Geometry / `Navigator` — CSG primitives + booleans; transport sees only
  `distance_to_boundary` / `find_cell`, not the CSG tree (Interface
  Segregation).
- `Tally` — accumulates scores; every score carries first and second moments
  (error bars) and goes through the particle statistical `weight`.
- RNG — per-history deterministic counter-based substreams (thread-count-
  independent results).

## Build & target topology

Two first-class CMake targets from the root `CMakeLists.txt`:

- `nse_engine` (`nse::engine`) — always built.
- `nse_app` — built only when `NSE_BUILD_APP=ON` (default). GUI deps are
  `include()`d **only inside that branch**, so `-DNSE_BUILD_APP=OFF` never even
  downloads them — the structural guarantee that the engine has no GUI
  dependency. CI runs the engine-only configuration as its own job to keep that
  true.

Tests build under `NSE_BUILD_TESTS=ON` (default) and pull in Catch2 only.
`NSE_WERROR` gates warnings-as-errors (ON in CI). Full build/test/run commands
live in `README.md`.

## Data flow (end to end)

```
evaluated libraries (EPICS2017 / ENDF)         [external]
        │  openmc.data
        ▼
tools/data_pipeline/  ──►  data/processed/*.bin  +  atomic_weights.hpp
        │                          │
        │ (regenerable cache, SHA-256 stamped)
        ▼                          ▼
nse::data::DataLibrary  ──►  CrossSectionTable / Material  ──►  transport (planned)
                                                                   │
                                                                   ▼
                                                        tallies ──► app/ GUI
```

Raw evaluated formats are read **only** in the Python pipeline; the C++ engine
sees nothing but the NSDB binary described in `docs/data_format.md`.
