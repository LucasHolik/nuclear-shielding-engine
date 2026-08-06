# `scripts/sanitiser/` — the sanitiser leg

The whole test suite, plus `nse_cli`, under **AddressSanitizer +
UndefinedBehaviorSanitizer**. This directory is the local half of
[`.github/workflows/sanitisers.yml`](../../.github/workflows/sanitisers.yml),
exactly as `scripts/ci-*` is the local half of `ci.yml`, and the `ci parity`
ctest case holds the two halves to the same jobs on the same platforms.

```sh
./scripts/sanitiser/sanitise-linux.sh            # the leg, natively on Linux
./scripts/sanitiser/sanitise-linux.sh --docker   # the leg, from any host
./scripts/sanitiser/sanitise-linux.sh --clean    # hermetic: fresh configure
./scripts/sanitiser/sanitise-linux.sh --help
```

## Why it is a separate leg, and not a sixth job in `ci.yml`

**Cost**, measured twice on 4 cores: **2520 s** for the suite during the G1
review, and **2816 s** on the run that landed this leg — **50 min end to end**
once the configure and the build are counted. Against **~120 s** for the same
suite in Release. The `scripts/ci-*` runners are the gate people actually run
before pushing — for most changes they are the only CI that ever runs — and a
50-minute job dropped into a 2-minute gate does not get run. It gets skipped by
hand, every time, and then *"the local runners reproduce CI"* stops being true.

**Cadence.** `ci.yml` fires on `workflow_dispatch` and on version tags; this leg
wants a nightly. A `schedule:` on `ci.yml` would fire all twelve of its jobs
every night to get one.

Separating them costs nothing in enforcement: `check_ci_parity.cmake` reads a
**list of legs**, this is one of them, and a workflow under `.github/workflows/`
belonging to no declared leg is an error there rather than a silence.

## The job

| Job          | What it proves                                                                                                                                   |
| ------------ | ------------------------------------------------------------------------------------------------------------------------------------------------ |
| `asan-ubsan` | Debug + `NSE_BUILD_APP=OFF`, `-fsanitize=address,undefined` with `-fno-sanitize-recover=undefined`, over the whole ctest suite and then `nse_cli`. |

`NSE_BUILD_APP=OFF` for two reasons: the GUI's driver stack is not ours to
sanitise (a software GL driver leaks by design and would bury the report), and
it holds the leg to the code a G2 race could ever reach.

The `nse_cli` checks are not redundant with the suite. The suite covers
`nse_cli_io`; it does not cover the **executable** — its `main()`, its argument
handling, its file I/O — and these three runs are the only place this leg sees
any of that.

**The flags live in the root `CMakeLists.txt`, behind `-DNSE_SANITIZE=ON`**, not
in the workflow and not in the runner. That is the parity argument one level
down: with the flags spelled out in two files, a leg could be "the same job" in
both while sanitising different things.

## TSan is not here

ThreadSanitizer cannot combine with ASan — they claim the same shadow memory —
so it is a **separate build**, and it has nothing to find until stage G2
introduces the first thread in the project. `plan.txt` D15 owns it; it arrives
with the code it is for.

## Linux only, and no `sanitise-mac.sh` / `sanitise-windows.bat`

That is a decision, not an omission, and it is written out at the job in
`sanitisers.yml` too:

- `--docker` runs this exact job from a **Mac**, in the same `ubuntu:24.04`
  image [`scripts/ci-linux-docker.sh`](../ci-linux-docker.sh) builds
  (`build-essential` already carries `libasan`/`libubsan`, so the `Dockerfile`
  needed no change). A per-platform runner would be a second copy of a job body
  for no new coverage.
- A **native** leg on those platforms would not even be the same check: macOS on
  arm64 has no LeakSanitizer, and MSVC has AddressSanitizer but no UBSan at all.
  The root `CMakeLists.txt` refuses `-DNSE_SANITIZE=ON` under MSVC rather than
  quietly building something weaker.

**A Windows host runs it through `sanitise-linux-docker.bat`**, the same way it
runs the main leg through `ci-linux-docker.bat`, and for the same reason that
one is a `.bat`: `--docker` is bash, and Git Bash is not the way round it —
the host half bind-mounts with `-v "${REPO_ROOT}:/work"` and MSYS rewrites that
path on the way through.

```bat
scripts\sanitiser\sanitise-linux-docker.bat            :: the leg, in the container
scripts\sanitiser\sanitise-linux-docker.bat --clean    :: fresh configure + re-fetch
scripts\sanitiser\sanitise-linux-docker.bat --help
```

It ports the **host half only** — image build, `docker run` — and runs
`sanitise-linux.sh` inside the container, so the job body stays in one file.
Its option set is that script's minus `--docker`, which is implicit. Neither
front end offers `--amd64`: under emulation this leg would run for hours rather
than ~50 minutes.

The build directory is `build-ci\sanitise-docker`, deliberately not the native
path's — a CMake cache holds absolute paths and an absolute compiler, and the
same directory cannot be `/work/...` under the container's gcc one minute and
`C:\...` the next.

## Who notices when the nightly goes red

Decided deliberately, because a nightly nobody reads is worse than no nightly.
GitHub sends scheduled-workflow failure notifications to whoever most recently
**edited the cron schedule**, so ownership follows the file: change that line
and you own the red builds after it. Two properties of `schedule:` worth
knowing — it runs only on the default branch, so a break on a feature branch
waits for the merge; and GitHub disables scheduled workflows in a repository
after 60 days of no activity (it emails first).

## If every sanitised binary dies at startup

```
==N==ERROR: AddressSanitizer: failed to allocate 0x... bytes
Shadow memory range interleaves with an existing memory mapping
```

That is the host kernel's ASLR entropy, not your change: more than 28 bits of
`vm.mmap_rnd_bits` puts ordinary mappings where ASan wants its shadow. It is a
boot-time sysctl, so **a container inherits its host's value** and rebuilding
the image will not help. The runner checks and names the remedy before spending
the 50 minutes:

```sh
sudo sysctl -w vm.mmap_rnd_bits=28
```

It warns rather than refuses — newer sanitiser runtimes cope with 32 bits — so
this is "if it dies at startup, this is why", not a gate.
