# scripts/

Developer helper scripts, in two languages by platform:

- **`.sh` — Linux and macOS.** POSIX tools, bash 3.2-safe, so they run on
  Apple's stock `/bin/bash` as well as Linux bash 4/5. They do **not** run on
  Windows, and nothing here asks you to find a bash for one.
- **`.bat` — Windows.** `build.bat`, `build_and_test.bat`, `ci-windows.bat` and `ci-linux-docker.bat`
  are the Windows counterparts. Between them a Windows box can do everything
  the `.sh` scripts do except the macOS jobs, which need a Mac.

The `ci-*` scripts here are one CI leg — the fast gate, run before a push.
The **sanitiser leg** is a second one, run on demand because it costs tens of
minutes, and it lives in its own directory:
**[`sanitiser/`](sanitiser/README.md)**. It has two jobs: the whole suite under
ASan+UBSan, and the threaded cases under TSan.

One more directory, and it is not what its name suggests:
**[`lint/`](lint/README.md)** holds the static checks that are **not**
formatters — the thread-safety checker, which asks clang's AST whether the
engine still holds anything two worker threads would share. `format.sh` is the
formatter and is not in there. Both halves run in the `lint` job — and its
half is **one command**, `lint/check_thread_safety_all.py`, which is both how
to run those checks without the formatters and the one definition of which
checks the `lint` job runs. (`ci.yml` still names a step per driver, so the
ORDER has one more copy there; [`lint/README.md`](lint/README.md) says why.)

| Task                        | Linux / macOS         | Windows                  |
| --------------------------- | --------------------- | ------------------------ |
| Configure + build only      | `build.sh`            | `build.bat`              |
| Configure + build + test    | `build_and_test.sh`   | `build_and_test.bat`     |
| The Linux CI jobs, natively | `ci-linux.sh`         | —                        |
| The Linux CI jobs, container| `ci-linux-docker.sh`  | `ci-linux-docker.bat`    |
| The macOS CI jobs           | `ci-mac.sh` (Mac)     | — (needs a Mac)          |
| The Windows CI jobs         | —                     | `ci-windows.bat`         |
| The sanitiser leg (ASan+UBSan, and TSan) | `sanitiser/sanitise-linux.sh` (add `--docker` on a Mac) | `sanitiser/sanitise-linux-docker.bat` |
| Format the tree             | `format.sh`           | `format.sh` via the container runner's `lint` job |
| Prepare an agent's cloud container (once per container) | [`agents/setup-cloud-env.sh`](agents/README.md) | — |
| The thread-safety checks, without the rest of `lint` | `lint/check_thread_safety_all.py` (Linux) — or `thread-safety-docker.sh` (any host with Docker, and what a Mac needs to get CI's answer) | `thread-safety-docker.bat` |

## `build.sh` and `build_and_test.sh` (Linux and macOS)

> **On Windows use [`build.bat` and `build_and_test.bat`](#buildbat-and-build_and_testbat-windows)**,
> which do the same job through MSVC. The `.sh` scripts use bash and are not
> intended to be run on Windows even where a bash exists: the two differ in more
> than syntax (see the `build.bat` section for why one build tree, not two).

`build.sh` configures (CMake/FetchContent) and builds in parallel (without
running `ctest`); `build_and_test.sh` delegates configure and build to `build.sh`
and then runs `ctest`. Both build out-of-source (`build*/` is gitignored), locate
the repo root themselves (run from anywhere), and use **all CPU cores** by
default (`nproc` on Linux, `sysctl -n hw.ncpu` on macOS).

```sh
./scripts/build.sh                    # Release: configure + build all cores
./scripts/build_and_test.sh           # Release: configure + build + ctest
./scripts/build.sh --debug            # Debug: assertions on (energy-conservation audit)
./scripts/build.sh --no-app           # engine + tests only; no GUI deps fetched
./scripts/build_and_test.sh --clean --werror  # fresh build + ctest, warnings-as-errors
./scripts/build.sh --run              # build, then launch the GUI app
./scripts/build.sh --help             # full option list
```

| Option              | Effect                                                                                         |
| ------------------- | ---------------------------------------------------------------------------------------------- |
| `-d, --debug`       | Debug build (assertions on, incl. per-history energy-conservation audit). Uses `build-debug/`. |
| `-r, --release`     | Release build (default).                                                                       |
| `--no-app`          | Engine + tests only (`-DNSE_BUILD_APP=OFF`); GUI deps are never fetched.                       |
| `--no-tests`        | Skip building the Catch2 suite (and skip `ctest` in `build_and_test.sh`).                      |
| `--werror`          | Warnings-as-errors (`-DNSE_WERROR=ON`), as CI runs.                                            |
| `-c, --clean`       | Delete the build dir first (fresh configure + re-fetch).                                       |
| `-j, --jobs N`      | Parallel job count (default: all cores).                                                       |
| `-b, --build-dir D` | Build directory (default: `build`, or `build-debug` for `--debug`).                            |
| `--run`             | Launch the GUI app after a successful build (and after `ctest` in `build_and_test.sh`).        |
| `-v, --verbose`     | Verbose compiler command lines.                                                                |

Exit status is nonzero if any step fails.

## `build.bat` and `build_and_test.bat` (Windows)

The Windows counterparts of `build.sh` (configure + build) and
`build_and_test.sh` (configure + build + `ctest`), with the same option names
and MSVC instead of GCC/Clang. Needs **MSVC** ("Desktop development with C++")
and **`cmake` on `PATH`**: Visual Studio ships a cmake
but puts it on `PATH` only inside a *Developer Command Prompt*, so from an
ordinary cmd or PowerShell either open that prompt or install cmake separately
(`scoop install cmake`, winget, choco, or `pip install cmake`).

```bat
scripts\build.bat                     :: Release: configure + build, all cores
scripts\build_and_test.bat            :: Release: configure + build + ctest
scripts\build.bat --debug             :: Debug: assertions on (energy audit)
scripts\build.bat --no-app            :: engine + tests only; no GUI deps fetched
scripts\build_and_test.bat --clean --werror  :: fresh build + ctest, warnings-as-errors
scripts\build.bat --run               :: build, then launch the GUI app
scripts\build.bat --help              :: full option list
```

The options are `build.sh`'s, spelled the same way (`-d/--debug`, `-r/--release`,
`--no-app`, `--no-tests`, `--werror`, `-c/--clean`, `-j/--jobs N`,
`-b/--build-dir D`, `--run`, `-v/--verbose`, `-h/--help`).

**Two deliberate differences from `build.sh`, both because Visual Studio is a
multi-config generator:**

- **One build tree, not two.** `build.sh` keeps `build/` and `build-debug/`
  apart because a single-config generator bakes the configuration into its
  cache. Visual Studio carries both in one tree and chooses at build/test time,
  so `--debug` and `--release` share `build\` here and neither invalidates the
  other.
- **No `-DCMAKE_BUILD_TYPE`.** It does nothing under this generator and makes
  every configure print *"Manually-specified variables were not used by the
  project"*. `ci.yml` does pass it on Windows and is right to — one command line
  there serves all three OSes — but a Windows-only script has no such excuse.

Binaries nest under the configuration: `build\app\Release\nse_app.exe`,
`build\cli\Release\nse_cli.exe`.

## `format.sh` — format all source in place (the repo's "prettier")

Runs both formatters from their committed configs, so a plain
`./scripts/format.sh` normalises the whole tree the same way on every machine:

- **C++** → `clang-format` using `.clang-format` (LLVM base, **2-space** indent,
  custom bracing). Applied under `engine/`, `app/`, and `tests/`.
- **Python** → `ruff format` using `tools/data_pipeline/pyproject.toml`
  (`[tool.ruff]`, PEP-8 **4-space** indent). Applied under `tools/data_pipeline/`.

```sh
./scripts/format.sh            # format everything in place
./scripts/format.sh --check    # don't write; nonzero exit if anything differs
./scripts/format.sh --cpp      # C++ only    (--py for Python only)
./scripts/format.sh --help
```

`--check` is the CI/pre-push gate — it reports unformatted files without editing,
and it is what the `lint` job runs.

**Both formatter versions are PINNED**, because a formatter's version is part of
the style: two clang-format majors reading one `.clang-format` produce different
bytes. `format.sh` refuses a wrong one rather than reformatting the tree to it.
The versions live with the styles they belong to (`.clang-format`,
`tools/data_pipeline/pyproject.toml`), and the pip wheels are the same binary on
every OS — including Windows on ARM, where the system package managers are the
problem:

```sh
pip install clang-format==22.1.8 ruff==0.16.1
```

A system `clang-format` 22 or `ruff` 0.16 does just as well; the pin is on the
version, not the install route. `CLANG_FORMAT=<path>` and `RUFF=<path>` pick a
binary that isn't on `PATH`.

## `ci-linux.sh` — run the Linux CI jobs natively on Linux

Runs the six Linux CI jobs (`build-test`, `engine-headless`,
`app-smoke`, `debug-build`, `lint`, `pipeline`) **directly on a Linux host**, on that host's
own architecture — CI runs the Linux leg on both, `ubuntu-latest` (x86-64) and
`ubuntu-24.04-arm`, and a native runner can only ever be one of them — no Docker, no image
build, no bind-mount — so it's the fastest way to gate a push when you're
already on Linux. Build dirs are `build-ci/linux*`, separate from your dev
trees. The `app-smoke` job is headless (xvfb + software GL), so it works over
SSH or in a TTY; it needs `xvfb` and `libgl1-mesa-dri` installed (the script's
`--help` prints the full apt line). The `lint` job needs the two pinned
formatters above — the container runner carries them in the image instead, which
is the one job where a native run can differ from CI by version — and, for the
thread-safety check, the `libclang` Python bindings plus a `clang` installation
to borrow builtin headers from (`pip install libclang==18.1.1`, `apt-get install
clang`); the checker says exactly that if either is missing. The `pipeline`
job needs Python 3.12 — the one version `tools/data_pipeline/pyproject.toml`
declares — with the package's whole dependency set installed, openmc included,
and the nuclear-data binaries (`data/processed/*.bin`) fetched from GitHub
Releases (`python3 scripts/fetch_data.py`); `PYTHON=<path>` picks the
interpreter. Since Phase 10 P4a the whole set installs with no compiler (pip
builds openmc from a git tag, so it needs `git` on `PATH`), so a conda env is
the simplest route: `conda create -n nse python=3.12 && conda activate nse`,
then `pip install -e "tools/data_pipeline[test]"`; the active env's Python is
the default (with a venv active as well, whichever was activated last). It refuses another Python, or a numpy, openmc or
endf other than the pin, rather than running under it — and that check is
`tools/data_pipeline/tests/run_suite.py`, the one command every runner and
`ci.yml` call, so the four copies of it the runners once held cannot drift
apart.

```sh
./scripts/ci-linux.sh             # all six Linux jobs, natively
./scripts/ci-linux.sh test debug  # a subset (aliases accepted)
./scripts/ci-linux.sh --clean     # hermetic: fresh configure + re-fetch
./scripts/ci-linux.sh --help
```

## `ci-linux-docker.sh` — run the Linux CI jobs in a Docker container

Reproduces the same six jobs inside one Ubuntu container, so you can gate a
push from **any** host — Mac, Windows, or Linux — in CI's exact pinned
`ubuntu:24.04` environment. Slower to start than `ci-linux.sh` (it builds an
image the first time) but host-independent. See **`../docker/README.md`** for
usage, the job table, and caveats.

```sh
./scripts/ci-linux-docker.sh          # all six Linux jobs
./scripts/ci-linux-docker.sh smoke    # just one (aliases accepted)
./scripts/ci-linux-docker.sh --help
```

## `ci-linux-docker.bat` — the same six Linux jobs, from Windows

Same image, same container, same jobs, invoked from `cmd`/PowerShell. Only the
**host** half is ported: the container half is already bash running inside
Ubuntu, so the `.bat` builds the image and then re-enters
`ci-linux-docker.sh` *inside* the container. The job bodies therefore live in
one file — a second copy is exactly what the CI parity rule exists to prevent.

```bat
scripts\ci-linux-docker.bat                 :: all six Linux jobs, in CI order
scripts\ci-linux-docker.bat smoke           :: just the app-smoke GL run
scripts\ci-linux-docker.bat test headless   :: a subset (aliases accepted)
scripts\ci-linux-docker.bat --clean         :: fresh configure + re-fetch
scripts\ci-linux-docker.bat --amd64         :: run as x86_64
scripts\ci-linux-docker.bat --rebuild-image :: after editing the Dockerfile
scripts\ci-linux-docker.bat --help
```

Needs **Docker Desktop in Linux-container mode** (its default); the script
checks and says so rather than failing with a manifest error. Note that Docker
Desktop cannot always be installed inside a **Windows VM** — it needs WSL2 or
Hyper-V, hence nested virtualisation — in which case run the Linux jobs from the
host OS instead; see `../docker/README.md`. The Windows jobs need no Docker. Nothing else has
to be installed on the host — `app-smoke` gets xvfb and software GL from the
image, `lint` gets the two pinned formatters from it, and `pipeline` gets the
package's dependency set (numpy, pandas, openmc, endf, pytest) from it, so none
of them needs a display, a GL driver, or a Python environment on Windows. That
`pipeline` runs under the image's Linux Python, though: since Phase 10 P3
`ci-windows.bat` runs the same suite **natively**, against the Windows C
runtime and code page, which is the run that can find a Windows defect (P3
found one before it had run anywhere — text I/O that named no encoding). Since
Phase 10 P4a the package installs natively on Windows x86-64 with no compiler,
so that run is a plain conda env away (see `ci-windows.bat` below).

**One-time fix for a Windows clone older than the `*.sh` line-ending pin.**
`.gitattributes` keeps shell scripts LF, but a git attribute applies only when a
file is checked out, so an older clone keeps CRLF copies of any `.sh` no later
commit rewrote — and bash in the container cannot run those. The runner checks
before starting any job and prints the remedy: from the repo root,
`Remove-Item scripts\*.sh; git checkout -- scripts` (the five scripts this
runner can invoke all sit directly in `scripts/`; add `-Recurse` to sweep
`sanitiser/` too, though nothing there can be affected — the `*.sh` pin
predates every file in it). Deleting first is what forces the re-checkout — an intact CRLF
copy looks unmodified to git. Nothing is committed and no content changes; the
files are already LF in git, only the working copy differs. The whole-tree
variant `git rm --cached -r . && git reset --hard` also works but discards
uncommitted changes.

Cross-platform coverage, in full:

| Jobs           | Linux                                | macOS                            | Windows                        |
| -------------- | ------------------------------------ | -------------------------------- | ------------------------------ |
| Linux (6)      | `ci-linux.sh`, `ci-linux-docker.sh`  | `ci-linux-docker.sh`             | `ci-linux-docker.bat`          |
| macOS (5)      | —                                    | `ci-mac.sh`                      | —                              |
| Windows (4)    | —                                    | —                                | `ci-windows.bat`               |
| Sanitiser (2)  | `sanitiser/sanitise-linux.sh`        | `sanitiser/sanitise-linux.sh --docker` | `sanitiser/sanitise-linux-docker.bat` |

The native mac/windows scripts exist because neither OS can be containerised
from elsewhere: macOS containers don't exist, and Windows containers need a
Windows host. **macOS is the only leg with no local route from another
platform** — with no Mac at hand, the GitHub `workflow_dispatch` run is the
backstop for it. The sanitiser row reaches every host, by the same split as the
Linux row: one bash runner that also does the container, plus a `.bat` front end
for Windows.

### When the platform you need isn't the one in front of you

That backstop is no longer all-or-nothing. `ci.yml`'s **Run workflow** button
takes two dropdowns, so a hosted run can be narrowed to exactly the gap your
desk has:

| `jobs`                                                                | `platforms`                                                                       |
| --------------------------------------------------------------------- | --------------------------------------------------------------------------------- |
| `all`, or one of `build-test` `engine-headless` `app-smoke` `debug-build` `lint` `pipeline` | `all`, or `linux-all` `linux-x64` `linux-arm64` `macos` `windows-all` `windows-x64` `windows-arm64` |

`jobs` is the same selection the scripts here have always taken as arguments
(`./scripts/ci-linux.sh lint`). `platforms` is the one axis they **cannot**
offer — a local runner runs on the machine it was started on — and it is why
`ubuntu-24.04-arm` and `windows-11-arm` are now in the matrices alongside the
x86-64 runners. Some useful pairs:

| You have                        | Dispatch                                    |
| ------------------------------- | ------------------------------------------- |
| A Mac and a Windows box, no Linux | `jobs: all`, `platforms: linux-all`        |
| Any machine, a formatting doubt   | `jobs: lint` (~30 s, one runner)           |
| No Windows-on-ARM machine         | `jobs: build-test`, `platforms: windows-arm64` |
| A tag to cut                      | nothing — a tag push sends no inputs and gets the full sweep |

A pair that doesn't exist (`app-smoke` on `windows-x64`; `lint` on
`linux-arm64` — both jobs are Linux-only, and `lint` is x86-64 Linux only)
**fails** at the `verdict` job rather than reporting a green tick for a run
that tested nothing.

## `thread-safety-docker.sh` / `.bat` — one tool out of `lint`, in the image

The container route to
[`lint/check_thread_safety_all.py`](lint/README.md), for hosts that should not
run it natively. The checks need libclang **and** a clang installation, and the
`lint` job is Linux-only. On Windows that is the whole story — there is no clang
to put the question to. On a **Mac** there is one, and a native run would appear
to succeed while answering about a different tree: the verdict is one host's
AST, so Apple's `#if` branches are live where CI's Linux ones are not. The image
is how either host gets the answer CI gets.

```sh
./scripts/thread-safety-docker.sh                  # all three, cheapest first
./scripts/thread-safety-docker.sh units            # or engine / selftest
./scripts/thread-safety-docker.sh --rebuild-image  # after editing the Dockerfile
./scripts/thread-safety-docker.sh --amd64          # what the hosted lint job is
./scripts/thread-safety-docker.sh --help
```

```bat
scripts\thread-safety-docker.bat                   :: the same, from Windows
```

**On Linux you do not need them** — run
`scripts/lint/check_thread_safety_all.py` directly: same checks, no image, no
container.

Three things worth knowing about the pair:

- **They are front ends, not checks.** What runs inside is exactly the one
  command CI runs, so if a front end and the `lint` job ever disagree, the front
  end is wrong. Neither adds a check, a flag or an ordering of its own.
- **They take no job names, and are not called `ci-*`.** The `ci-*` runners'
  words are CI's job names; one that `ci.yml` has no job for is the drift the
  `ci parity` case exists to refuse. That check globs its runners out of
  `scripts/ci-*.{sh,bat}` — broadly, so an unrecognised file there is an error
  rather than a silent skip — which is the other half of the same reason for
  the name. The words these do take (`units`, `engine`, `selftest`) are the
  checker's own selectors, passed through unchanged.
- **The exit status is the checker's**, unflattened: `0` clean, `1` the tree has
  findings, `2` the checker could not run. Telling the last two apart is what
  distinguishes a red engine from a broken check.

## `sanitiser/sanitise-linux.sh` — the sanitiser leg

Two jobs: the whole suite plus `nse_cli` under ASan + UBSan, and the
**threaded** cases plus a short threaded `nse_cli run` under TSan (a separate
build — the two sanitisers claim the same shadow memory). A **separate CI leg**
with its own workflow (`.github/workflows/sanitisers.yml`) and its own cadence,
because at ~17 minutes on current hardware (~50 on 4 cores) against the `ci-*`
gate's ~2 it cannot live inside that gate without killing it. See
**[`sanitiser/README.md`](sanitiser/README.md)** for the jobs, the flags, what
TSan can and cannot see, and who owns a red run.

```sh
./scripts/sanitiser/sanitise-linux.sh            # both jobs, natively on Linux
./scripts/sanitiser/sanitise-linux.sh tsan       # one of them
./scripts/sanitiser/sanitise-linux.sh --docker   # in the local-CI image, from a Mac
./scripts/sanitiser/sanitise-linux.sh --help
```

```bat
scripts\sanitiser\sanitise-linux-docker.bat      :: the same, from Windows
```

## `ci-mac.sh` — run the CI jobs natively on macOS

No Docker involved — and deliberately so: there are no macOS containers, and
native is higher fidelity anyway (Apple clang + libc++ + real GL is exactly the
combination that has caught bugs the Linux jobs are structurally blind to:
libc++-only link errors, newer-CMake test discovery). Runs all five macOS jobs
natively: `build-test` (Release + `-Werror`), `engine-headless`, `debug-build`,
`pipeline` — the four ci.yml runs on macOS — plus `app-smoke` (a real window
opens for the scripted pass, so it needs a logged-in GUI session), which ci.yml
declares as a local-only macOS gap. `lint` is ubuntu-only and so is not here.
Build dirs are `build-ci/mac*`, separate from your dev trees.

`pipeline` needs Python 3.12 with the package's whole dependency set installed,
openmc included. `PYTHON=<path>` picks the interpreter; unset, the job uses the
active conda env's or activated venv's python (with both active, whichever was
activated last - the one whose `bin/` is first on `PATH`), else `python3`. The stock `python3` is the Command
Line Tools' 3.9 and is **refused** with the remedy. Use a conda env — while it
is active the job runs its python, whatever `python3` is first on `PATH` (a
start-up file that re-adds Homebrew can put Homebrew's first). pip builds
openmc from a git tag, so `git` must be on `PATH` (no compiler is needed):

```sh
conda create -n nse python=3.12 && conda activate nse
pip install -e "tools/data_pipeline[test]"
./scripts/ci-mac.sh pipeline
```

About 13 s without the raw data; with it the rebuild cases run too, and it
takes a few minutes more.

```sh
./scripts/ci-mac.sh              # all five jobs, natively
./scripts/ci-mac.sh test debug   # a subset (same aliases as the other ci-* scripts)
./scripts/ci-mac.sh --clean      # hermetic: fresh configure + re-fetch
./scripts/ci-mac.sh --help
```

## `ci-windows.bat` — run the CI jobs natively on Windows (MSVC)

Run **on a Windows machine** — Windows containers require a Windows host, so
this cannot run in Docker from a Mac. The three C++ jobs need Visual Studio
("Desktop development with C++") and CMake on `PATH`; `pipeline` needs neither,
and needs Python 3.12 with the package installed instead. Reproduces
the `windows-latest` CI leg (`build-test`: Release + `/WX`) plus `debug-build`
(sharing one multi-config build tree), `engine-headless` and `pipeline`. Build dirs are
`build-ci\win*`. There is no app-smoke job (CI doesn't run one on Windows
either); smoke by hand with the scripted form the other platforms run:
`build-ci\win\app\Release\nse_app.exe --frames 200 --scenario examples\cask.nse --autorun 200`
— the binary itself exits 1 naming any panel that never drew, so the by-hand
run is the same check the hosted one is.

`pipeline` picks its interpreter with `PYTHON` (default `python`, relative to
the repo root). A bare `python` may be the Microsoft Store alias, which runs
nothing; the job says so. Since Phase 10 P4a the package's whole dependency
set, openmc included, installs natively with **no compiler** (pip builds openmc
from a git tag, so `git` must be on `PATH`). From the repo root, in an Anaconda
Prompt:

```bat
conda create -n nse python=3.12
conda activate nse
pip install -e "tools/data_pipeline[test]"
scripts\ci-windows.bat pipeline
```

**Windows on ARM:** the env's Python must be **native arm64** — since Phase 10 P4b
every dependency has a `win_arm64` wheel, so the job tests the arm64 C runtime.
The job's first line prints the machine (`ARM64`, or `AMD64` if an emulated x64
Python was picked up instead), so the log says which ran. The hosted matrix
runs it on `windows-11-arm` too.

```bat
scripts\ci-windows.bat            :: build-test + engine-headless + debug-build + pipeline
scripts\ci-windows.bat test       :: a subset (test / headless / debug / pytest)
scripts\ci-windows.bat --clean
scripts\ci-windows.bat --help
```

### Caveats

- **First configure needs network.** FetchContent downloads the pinned
  GLFW/ImGui/ImPlot/Catch2 the first time a build dir is configured, then
  caches them under `build*/_deps`. `--clean` re-fetches; `--no-app` skips the
  GUI downloads entirely (only Catch2).
- **Linux GUI build deps** (for the app) are system packages, not fetched —
  see _Prerequisites_ in the top-level README. `--no-app` needs none of them.
- **Debug and Release use separate build dirs** (`build-debug/` vs `build/`) so
  a single-config generator doesn't reconfigure the whole tree when you switch.
- **Data binaries are not regenerated here** - `data/processed/*.bin` is a
  regenerable cache fetched from GitHub Releases (`python3 scripts/fetch_data.py`,
  or `python scripts\fetch_data.py` on Windows) and validated by `ctest`
  (SHA-256). Regenerate via the offline Python pipeline in
  `tools/data_pipeline/`, not this script.
- **`--run` needs a display.** For a headless smoke check use
  `./build/app/nse_app --frames N --autorun N` instead: `--frames` is the hard
  bound that makes the app terminate, `--autorun` starts a real run once the
  window is up, and the app prints a frame-coverage line per panel at exit —
  and exits 1 naming any panel that never drew in the docked layout, so the
  pass is an assertion and not a printout (the focus cycle reaches the last
  panel on frame 45, so 46 is the smallest budget that passes clean; the CI
  jobs use 200).
