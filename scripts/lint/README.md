# `scripts/lint/` — the static checks that are **not** formatters

**The formatter is not in here.** It is [`scripts/format.sh`](../format.sh),
one level up. This directory is the other half of the `lint` CI job: checks
that read committed source, build nothing, and return the same verdict on
every machine.

That distinction is the thing this file exists to say out loud, because "lint"
usually means style and here it does not. The `lint` **job** runs the pinned
formatters *and* what is in this directory; the `lint` **directory** holds only
the second kind.

Today that is one family of tools, the **thread-safety checker**.

## Why the thread-safety checker lives here and not in `tests/`

It used to be in `tests/` — two ctest cases scanning the engine's source text
from CMake string operations. That version never reported a wrong number about
the engine, but it never converged either: five review passes closed twenty-one
gaps in it, every one another spelling of C++ its string operations had not been
taught. The only thing that answers questions about C++ declaration syntax
correctly by construction is a compiler, so the question is now put to **clang's
AST**.

That is what moved it. An AST query needs libclang and a clang installation, and
that dependency has no business in the engine's build — so it cannot be a ctest
case any more. What is left is the job that runs tools over committed source
without building anything, which is `lint`. There is a note where the old cases
used to be (`tests/CMakeLists.txt`) so the absence is recorded rather than
silent.

The cost is honest and written down: this check runs on **Linux only**, like the
formatters, instead of everywhere ctest runs.

## What is in here

| Path | What it is |
| --- | --- |
| `check_thread_safety.py` | The command. Wires the package together and turns a verdict into an exit code. |
| `thread_safety/` | The work, cut one reason-to-change each: `environment` (the clang toolchain), `rules` (the rules file's format), `classify` (what one declaration MEANS), `scan` (how the engine's code is reached), `report` (the verdict and every sentence), `result` (the codes, which are the interface). |
| `thread_safety_rules.txt` | The declarations: the allowlist, and every preprocessor-skipped region with the reason it is not scanned. |
| `check_thread_safety_units.py` | Driver one: the classifier, one declaration at a time, in-process. |
| `check_thread_safety_selftest.py` | Driver two: the whole command over synthetic trees, for reach and exit codes. |
| `mutate_thread_safety.py` | Disables one guard at a time and asserts which driver notices. **In no CI job** — a sweep is tens of minutes. Run it when the checker itself changes. |
| `.ruff.toml` | Extends `tools/data_pipeline/pyproject.toml`, so this directory is linted under the rule set that file NAMES rather than under the installed ruff's defaults. |

## Running it

Needs libclang and a clang installation (the wheel ships the library but not the
builtin headers):

```sh
pip install libclang==18.1.1
sudo apt-get install -y clang          # or CLANG=<path>, or NSE_CLANG_RESOURCE_DIR=<dir>
```

Then, cheapest first — which is the order the `lint` job runs them in, so a
broken classifier is known before anything reads a verdict about the engine:

```sh
scripts/lint/check_thread_safety_units.py      # the classifier's own table
scripts/lint/check_thread_safety.py            # the engine declares no shared mutable state
scripts/lint/check_thread_safety_selftest.py   # the checker still refuses what it claims to
```

All three are also what `scripts/ci-linux.sh lint` runs, alongside the two
formatters.

**Exit status:** `0` clean, `1` the tree has findings, `2` the checker could not
run. Keeping the last two apart is what lets a caller tell a red engine from a
broken check. `--format json` renders the same result object for anything that
wants to read it, this checker's own tests first.

## Where the rest of the reasoning lives

- **`ARCHITECTURE.md`** — the `scripts/lint/` row: the module split and how it
  maps onto the project's SOLID seams.
- **`CLAUDE.md`** — the CI convention: why `lint` is one platform, and why every
  preprocessor-skipped region has to be declared.
- **`plan.txt`** (`G2b-C0`…`C0f`) — how this got here and every review pass over
  it since.
- **`docs/edge_cases.txt`** — the behaviours that are odd, correct, and staying.
