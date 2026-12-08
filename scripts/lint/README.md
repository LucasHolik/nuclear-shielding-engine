# `scripts/lint/` - static checks (not formatters)

**Formatting is not in here** - that lives one level up in [`scripts/format.sh`](../format.sh).
This directory holds the AST-based static checks for the `lint` CI job: checks
that read committed source, build nothing, and return the same verdict on every
machine. Today that is the **thread-safety checker**, which queries **clang's
AST** (via `libclang`) rather than `ctest` text scans so C++ declaration syntax
is parsed accurately; because it requires `libclang` and `clang`, it runs in
the Linux `lint` job rather than `ctest` (noted in [`tests/CMakeLists.txt`](../../tests/CMakeLists.txt)).

## Contents

| Path | Role |
| --- | --- |
| `check_thread_safety_all.py` | Wrapper running the three drivers below (`units`, `engine`, `selftest`) cheapest-first, stopping on first failure; called by [`ci-linux.sh`](../ci-linux.sh), [`ci-linux-docker.sh`](../ci-linux-docker.sh), and [`ci.yml`](../../.github/workflows/ci.yml). |
| `check_thread_safety_units.py` | Driver (`units`): tests the `classify` verdict table in-process per C++ declaration. |
| `check_thread_safety.py` | Driver (`engine`): scans `engine/include` and `engine/src` against `thread_safety_rules.txt`. |
| `check_thread_safety_selftest.py` | Driver (`selftest`): exercises reach, preprocessor skipping, and exit codes over synthetic trees plus one real-tree injection. |
| `thread_safety/` | Package modules: `environment` (clang/libclang probe), `rules`, `classify`, `scan`, `report`, `result` (codes and exit-status mapping). |
| `thread_safety_rules.txt` | Allowlist and declared `#if`-skipped regions with rationale. |
| `mutate_thread_safety.py` | Mutation harness (disables one guard at a time; not in CI, run when modifying the checker). |
| `.ruff.toml` | Extends `tools/data_pipeline/pyproject.toml` so ruff lints this directory under the same rule set. |

## Usage

Requires `libclang` and a `clang` installation (the wheel ships the library, not
builtin headers such as `stddef.h`):

```sh
pip install libclang==18.1.1
sudo apt-get install -y clang   # or set CLANG=<path> / NSE_CLANG_RESOURCE_DIR=<dir>
```

Run all three drivers in CI order, or pass one selector (`units`, `engine`,
`selftest`) matching [`ci.yml`](../../.github/workflows/ci.yml)'s three named steps:

```sh
scripts/lint/check_thread_safety_all.py            # units -> engine -> selftest
scripts/lint/check_thread_safety_all.py engine     # single driver
```

Invoke individual drivers directly when passing driver-specific flags (for
example `check_thread_safety.py --format json` or `check_thread_safety_selftest.py --no-real-tree`).

## Non-Linux hosts (Mac-AST vs Linux caveat)

The `lint` job is Linux-only: Windows has no system `clang` installation, and
although macOS has `clang` and `libclang`, running natively on macOS parses
Apple `#if` branches and macOS paths (`/tmp` symlinked to `/private/tmp`, which
`thread_safety/scan.py` explicitly guards against) rather than CI's Linux AST.
Use the local-CI Docker container instead (see [`docker/README.md`](../../docker/README.md)):

```sh
scripts/thread-safety-docker.sh [units|engine|selftest]          # macOS / any Docker host
scripts/thread-safety-docker.sh --amd64                          # exact x86-64 hosted lint match
```

```bat
scripts\thread-safety-docker.bat [units^|engine^|selftest]       :: Windows
```

Both wrappers accept `--rebuild-image` and forward selectors and exit codes unchanged.

## Exit codes

- `0`: clean.
- `1`: tree has findings (or driver assertions failed).
- `2`: checker could not run (missing `libclang`/headers, parse error, malformed rules, or Docker wrapper error).

`check_thread_safety.py --format json` emits the structured `Result` object.

## Further reading

- [`ARCHITECTURE.md`](../../ARCHITECTURE.md): `scripts/lint/` module split and SOLID seams.
- [`AGENTS.md`](../../AGENTS.md): CI `lint` convention and declared preprocessor-skipped regions.
- [`docs/completed_plan.md`](../../docs/completed_plan.md): consolidated history of the thread-safety checker.
- [`docs/edge_cases.md`](../../docs/edge_cases.md): accepted checker limits (for example pointer/reference writes inside `const` methods).
