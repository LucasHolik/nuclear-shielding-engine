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
| `check_thread_safety_all.py` | The command and the two drivers above — `units`, then `engine`, then `selftest` — cheapest first, stopping at the first failure. **The definition** of what the `lint` job runs: ci.yml and both Linux runners call this rather than listing the three themselves. |
| `mutate_thread_safety.py` | Disables one guard at a time and asserts which driver notices. **In no CI job** — a sweep is tens of minutes. Run it when the checker itself changes. |
| `.ruff.toml` | Extends `tools/data_pipeline/pyproject.toml`, so this directory is linted under the rule set that file NAMES rather than under the installed ruff's defaults. |

## Running it

Needs libclang and a clang installation (the wheel ships the library but not the
builtin headers):

```sh
pip install libclang==18.1.1
sudo apt-get install -y clang          # or CLANG=<path>, or NSE_CLANG_RESOURCE_DIR=<dir>
```

Then, one command:

```sh
scripts/lint/check_thread_safety_all.py
```

That runs all three, cheapest first — so a broken classifier is known before
anything reads a verdict about the engine — and stops at the first failure. It
is not a shortcut past the job: it is **the same file** `scripts/ci-linux.sh`,
`scripts/ci-linux-docker.sh` and `.github/workflows/ci.yml` call, so the paths
cannot drift and the two runners cannot disagree about the order. One remainder,
said rather than glossed: `ci.yml` names a step per driver — so a red hosted run
still says which of the three went red — and three steps in an order are a
second copy of that order, so a fourth driver added here needs a step there too
or it simply never runs in the hosted job. (About a minute here, against a
`lint` job that also formats 200-odd C++ files and lints 50-odd Python ones.)

Reach for the three directly when you want something finer — a flag, or one of
them under a profiler. They take different flags, which is why the wrapper
forwards none:

```sh
scripts/lint/check_thread_safety_units.py      # the classifier's own table
scripts/lint/check_thread_safety.py            # the engine declares no shared mutable state
scripts/lint/check_thread_safety_selftest.py   # the checker still refuses what it claims to
```

The wrapper takes a selector (`units`, `engine`, `selftest`) to run one of
them, which is how `ci.yml` keeps three separately named steps: a red run in
the hosted UI still says which of the three went red.

**Not on Linux?** The `lint` job is Linux-only, and so is this — but note WHICH
half of that is the reason. A Windows box has no clang installation to put the
question to. A **Mac has one**, and `pip install libclang` works there, so
running this natively will appear to succeed — and answer about a different
tree: the verdict is one host's AST, so Apple's `#if` branches are live where
CI's Linux ones are not, and `scan.py` names a macOS `/tmp` (a symlink to
`/private/tmp`) as exactly the shape of fault its path handling guards against.
The container is how a non-Linux host gets **the answer CI gets** rather than
an answer:

```sh
scripts/thread-safety-docker.sh          # a Mac (or any host with Docker)
```

```bat
scripts\thread-safety-docker.bat         :: Windows
```

Both take the same selectors, pass the exit status through unchanged, and run
this same file inside the container — they add nothing to it.
[`scripts/README.md`](../README.md) and [`docker/README.md`](../../docker/README.md)
have the rest.

**Exit status:** `0` clean, `1` the tree has findings, `2` the checker could not
run. Keeping the last two apart is what lets a caller tell a red engine from a
broken check. `--format json` renders the same result object for anything that
wants to read it, this checker's own tests first.

## Where the rest of the reasoning lives

- **`ARCHITECTURE.md`** — the `scripts/lint/` row: the module split and how it
  maps onto the project's SOLID seams.
- **`CLAUDE.md`** — the CI convention: why `lint` is one platform, and why every
  preprocessor-skipped region has to be declared.
- **`plan_finished.txt`** (`G2b-C0`…`C0f`, one line each since the G2 log was
  consolidated) — how this got here. The review passes themselves are in the
  commit messages: `git log --grep="G2b-C0"`.
- **`docs/edge_cases.txt`** — the behaviours that are odd, correct, and staying.
