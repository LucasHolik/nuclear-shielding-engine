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
