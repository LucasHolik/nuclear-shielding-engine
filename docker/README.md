# docker/ — run the Linux CI jobs locally

GitHub Actions minutes are finite; every push used to fire a 3-OS matrix. This
directory lets you reproduce **all of the Linux CI jobs on your own machine** so
day-to-day validation costs nothing, and the GitHub workflow only runs when you
ask for it (manual dispatch) or tag a release.

- `Dockerfile` — an `ubuntu:24.04` image with the exact apt deps the
  `ubuntu-latest` CI jobs install (GLFW build deps, plus `xvfb` +
  `libgl1-mesa-dri` for the software-GL smoke run) and the toolchain
  (`build-essential`, `cmake`, `ninja`, `git`). It also carries **`clang`**,
  which only the sanitiser leg uses — none of the C++ jobs above is a clang
  build; they are gcc. That
  is not a spare: gcc's ASan runtime costs ~189x on allocation-heavy code on
  aarch64 against clang's ~3x, which is the difference between a 50-minute leg
  and an unusable one from an Apple-Silicon host. Since Phase 10 P2 it also
  carries the `pipeline` job's Python packages — since P4a the data pipeline's
  whole declared dependency set, **openmc included** (pure Python from a git
  tag, fetched at image build time) — which is not a compiler job at all, so an
  image built before that has to be rebuilt once (`--rebuild-image`; the job
  says so rather than failing with a bare import error, and does the same
  when a pin in `tools/data_pipeline/pyproject.toml` has moved since the image
  was built).
- `../scripts/ci-linux-docker.sh` — host wrapper: builds the image once, then
  runs the jobs in a container with the repo bind-mounted.
- `../scripts/ci-linux-docker.bat` — the same wrapper for a **Windows** host.
  It ports the host half only and re-enters the `.sh` inside the container, so
  the jobs are defined once. Needs Docker Desktop in Linux-container mode.
- `../scripts/sanitiser/sanitise-linux.sh --docker` (and
  `../scripts/sanitiser/sanitise-linux-docker.bat` from a Windows host) — a
  **second CI leg**
  (two jobs, on demand: ASan+UBSan over the whole suite, and TSan over the
  threaded cases) reusing this same image rather than adding one of its
  own — the image carries `clang` for it, which is the leg's one requirement
  beyond what the gcc jobs already need. It builds the image under the same name
  and runs a container with `--cap-add=SYS_PTRACE`, which is what LeakSanitizer
  needs to walk the process at exit. See
  [`../scripts/sanitiser/README.md`](../scripts/sanitiser/README.md).

> Already on Linux and don't need the pinned `ubuntu:24.04` environment?
> `scripts/ci-linux.sh` runs the same six jobs **natively** on your host —
> no image build, no container — for a faster gate. Use the container path
> here when you want CI's exact environment, or when you're not on Linux.

## Usage

```sh
scripts/ci-linux-docker.sh                 # all six Linux jobs, in CI order
scripts/ci-linux-docker.sh smoke           # just the app-smoke GL run
scripts/ci-linux-docker.sh test headless   # a subset (aliases accepted)
scripts/ci-linux-docker.sh --clean         # fresh configure + re-fetch of pinned deps
scripts/ci-linux-docker.sh --amd64         # run as x86_64 (the other Linux CI arch)
scripts/ci-linux-docker.sh --rebuild-image # rebuild the image (after editing Dockerfile)
scripts/ci-linux-docker.sh --help
```

On **Windows**, the same flags with `scripts\ci-linux-docker.bat`.

Jobs mirror `.github/workflows/ci.yml` exactly (same cmake flags, same
`-DNSE_WERROR=ON`, same headless-X smoke run):

| Job               | What it proves                                                                                                                           |
| ----------------- | ---------------------------------------------------------------------------------------------------------------------------------------- |
| `build-test`      | Release + warnings-as-errors, engine + app + tests all green.                                                                            |
| `engine-headless` | `NSE_BUILD_APP=OFF` — GUI deps never fetched. **Dependency-Inversion enforcement**: fails if engine code ever picks up a GUI dependency. Since G2c it also runs the **cross-thread-count CSV comparison** (~16 s): the reference scenario at `--threads 1` and `--threads 4`, exported CSVs compared byte for byte. |
| `app-smoke`       | GLFW/GL 3.3/ImGui/FBO path runs and shuts down clean under software GL.                                                                  |
| `debug-build`     | Debug + `-Werror`; the per-history energy-conservation assertion is live.                                                                |
| `lint`            | Formatting (C++ **and** Python) under the pinned formatters, ruff's rule set over `tools/data_pipeline` and `scripts/lint`, and one call to `scripts/lint/check_thread_safety_all.py`, which is the definition of the thread-safety trio (the classifier's unit table, then the engine scan, then the checker's self-test). The image carries both formatter pins, plus libclang and clang for the AST query. |
| `pipeline`        | The offline data pipeline's own pytest suite, against `data/processed/*.bin` (fetched from GitHub Releases via `python3 scripts/fetch_data.py`), in the package's whole declared environment (openmc included since Phase 10 P4a); Phase 0 is a project gate, and before Phase 10 P2 nothing ran it. The image carries that environment; the suite asserts its own size, so a run that collapsed to "everything skipped" fails rather than reporting green. |

Container build dirs are `build-ci/linux-docker`, `build-ci/linux-docker-headless`,
`build-ci/linux-docker-debug` (nested under `build-ci/`, gitignored via `build*/`) —
deliberately separate from your native macOS `build/` so Linux object files
never clobber it. They persist on the host between runs, so only the first run
fetches deps and does a full compile.

### One tool out of the `lint` job, from a Mac or Windows host

The thread-safety checks need libclang and a clang installation, and the `lint`
job they belong to is Linux-only. A Windows box has no clang to put the question
to at all; a Mac has one, and a native run there would appear to succeed while
answering about a different tree — the verdict is one host's AST, so Apple's
`#if` branches are live where CI's Linux ones are not. Either way the image is
how a non-Linux host gets the answer CI gets, and there is a front end per host
that runs **only** those checks in it:

```sh
scripts/thread-safety-docker.sh                 # all three, cheapest first
scripts/thread-safety-docker.sh units           # or one of units/engine/selftest
scripts/thread-safety-docker.sh --rebuild-image # after editing the Dockerfile
```

```bat
scripts\thread-safety-docker.bat                :: the same, from Windows
```

They build the image if it is missing (the same image, from the same
`Dockerfile`) and then run one command in it — `scripts/lint/check_thread_safety_all.py`,
which is where the trio is defined. The exit status is the checker's own: `0`
clean, `1` the tree has findings, `2` the checker could not run. Underneath,
that is no more than:

```sh
docker run --rm -v "$PWD:/work" -w /work \
  nse-ci-linux-docker python3 scripts/lint/check_thread_safety_all.py
```

(`python3 <path>` rather than the path alone: the container's kernel is what
reads a shebang, so a checkout carrying CRLF — Git for Windows' default, and
`.gitattributes` only pins files at checkout time — would fail as
`env: 'python3\r': No such file or directory` from a file nobody had touched.
The two scripts above name the interpreter for that reason.)

**These are not runners and they take no job names.** `ci-linux-docker.sh`'s
words are CI's job names, and one that `ci.yml` has no job for is the drift the
`ci parity` case exists to refuse — which is also why these two are not called
`ci-*`: that check globs its runners out of `scripts/ci-*.{sh,bat}`, broadly on
purpose, so an unrecognised file there is an error rather than a silent skip.

They also build no code and leave no build tree behind: the container build
dirs described above the heading belong to the job runner, not to these two.
(Not *nothing*, and the mount is read-write for that reason — importing the
checker's package leaves `__pycache__` beside it.)

## Caveats

- **The Windows JOBS cannot run in Docker from a Mac or Linux** — but a
  Windows HOST can now run these Linux jobs. Two different directions, so keep
  them apart. Docker on macOS runs Linux containers only (Windows containers
  require a Windows host), so the MSVC leg (`/W4 /WX`, MSVC C++20 quirks,
  Windows-only warnings) cannot be built here: for that, run
  `scripts\ci-windows.bat` natively on an actual Windows machine, or trigger
  the GitHub workflow (`workflow_dispatch`) as the backstop. In the other
  direction there is no obstacle at all — `scripts\ci-linux-docker.bat` runs
  everything on this page from a Windows box, because the container abstracts
  the host away.
- **Docker Desktop may be unavailable inside a Windows VM.** It needs WSL2 or
  Hyper-V, which need hardware virtualisation *inside the guest* — nested
  virtualisation — and not every hypervisor provides it. A Windows-on-ARM guest
  on an Apple-Silicon Mac is a case in point: Docker cannot be installed there,
  so `ci-linux-docker.bat` cannot run. Nothing is lost by it. Run the Linux jobs
  from the host OS instead (`scripts/ci-linux-docker.sh` on the Mac builds the
  same image, arm64 by default), and note that the Windows jobs never needed
  Docker at all — `scripts\ci-windows.bat` is native MSVC.
- **macOS is covered natively by `scripts/ci-mac.sh`, not here.** There are no
  macOS containers (and Docker on a Mac is a Linux VM), so the script runs all
  four jobs it has directly on the host — deliberately higher fidelity than any
  runner: Apple clang + libc++ + real GL is exactly the combination that has
  caught bugs the Linux jobs are blind to (libc++-only link errors,
  newer-CMake test discovery).
- **arm64 vs x86_64.** On Apple Silicon — and on Windows on ARM — the container
  is arm64 by default. Both architectures are hosted CI runners now
  (`ubuntu-24.04-arm` and `ubuntu-latest`), so the default container reproduces
  the arm64 Linux jobs natively and `--amd64` reproduces the x86-64 ones under
  emulation (slower, and the reason it is not the default). Warnings and tests
  are almost always identical between the two — almost: AArch64 is where a
  non-ASCII test name broke `catch_discover_tests`, which is exactly why both
  are in CI rather than one.
- **Ubuntu version can drift.** The Dockerfile pins `ubuntu:24.04` to match what
  `ubuntu-latest` resolves to today. When GitHub bumps `ubuntu-latest`, bump the
  `FROM` tag to stay in sync.
- **First run needs network** (FetchContent clones the pinned GLFW/ImGui/ImPlot/
  Catch2). After that they're cached in the persisted `build-ci/*/_deps`.
- **A Windows clone made before the `*.sh` line-ending pin needs one refresh.**
  `.gitattributes` keeps shell scripts LF, but a git attribute only applies when
  a file is *checked out*, so an older clone keeps CRLF copies of every `.sh` no
  later commit happened to rewrite — and bash in the container cannot run those
  (`/usr/bin/env: 'bash\r': No such file or directory`). The runner detects this
  up front and prints the fix; from the repo root, in PowerShell:

  ```
  Remove-Item scripts\*.sh; git checkout -- scripts
  ```

  That is the whole of what **this** runner needs: the five scripts it can
  invoke all sit directly in `scripts/`. Use `Remove-Item -Recurse scripts\*.sh`
  to sweep `scripts/sanitiser/` as well — though that one cannot be affected:
  the `*.sh` pin predates every file in it, and a git attribute applies at
  checkout, so those have never been checked out without it.
  Deleting first is what forces the re-checkout: with the file gone git has
  something to restore, whereas an intact CRLF copy looks *unmodified* to it,
  its own copy already matching once the CRLF is stripped on read. Nothing is
  committed and no content changes — the files are already LF in git; only the
  working copy differs. The whole-tree equivalent,
  `git rm --cached -r . && git reset --hard`, also works but discards any
  uncommitted changes, so commit or stash first if you use it.
- **Third-party deprecation warnings are expected.** ImGui and ImPlot are
  compiled with the toolchain's defaults, not our warning flags
  (`nse_warnings` is applied to our targets only), so GCC's C++20
  `-Wdeprecated-enum-enum-conversion` notices about `ImGuiButtonFlags_ |
  ImGuiButtonFlagsPrivate_` appear in the log. They are upstream's to fix, they
  are not errors, and they clear on the next pinned-version bump.
- **Data binaries aren't regenerated here** - `data/processed/*.bin` is a
  SHA-256-validated cache fetched from GitHub Releases via
  `python3 scripts/fetch_data.py` (or regenerated by the offline Python
  pipeline in `tools/data_pipeline/`), not by any build job.
