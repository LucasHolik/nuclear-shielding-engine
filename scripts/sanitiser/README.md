# `scripts/sanitiser/` — the sanitiser leg

Two jobs. `asan-ubsan` is the whole test suite, plus `nse_cli`, under
**AddressSanitizer + UndefinedBehaviorSanitizer**; `tsan` is the **threaded**
cases, plus a short threaded `nse_cli run`, under **ThreadSanitizer** — a
separate build, for the reason under *TSan is the second job* below. This
directory is the local half of
[`.github/workflows/sanitisers.yml`](../../.github/workflows/sanitisers.yml),
exactly as `scripts/ci-*` is the local half of `ci.yml`, and the `ci parity`
ctest case holds the two halves to the same jobs on the same platforms.

```sh
./scripts/sanitiser/sanitise-linux.sh            # both jobs, natively on Linux (clang)
./scripts/sanitiser/sanitise-linux.sh tsan       # one of them
./scripts/sanitiser/sanitise-linux.sh --docker   # the leg, from any host
./scripts/sanitiser/sanitise-linux.sh --clean    # hermetic: fresh configure
./scripts/sanitiser/sanitise-linux.sh --help
```

## Why it is a separate leg, and not a sixth job in `ci.yml`

**Cost**, measured on three machines:

| Machine | `asan-ubsan` |
| --- | --- |
| Apple M5, 10 container cores | **~1000 s (~17 min)** |
| 4-core x86-64 | ~50 min (2816 s of ctest) |
| 4-core x86-64, G1 review | 2520 s for the suite |

against **~120 s** for the whole suite in Release. Expect the 17 on current
hardware and treat the 50 as the floor.

`tsan` is the cheap half — it runs 16 cases, not 500 — and still needs a build
of its own, because the two options cannot share one. On the 4-core x86-64 box:
~90 s to rebuild the project's own targets, **175 s** of ctest and **28 s** for
the threaded CLI run, so about five minutes. The `scripts/ci-*` runners are the gate
people actually run before pushing — for most changes they are the only CI that
ever runs — and a job of tens of minutes dropped into a 2-minute gate does not
get run. It gets skipped by
hand, every time, and then *"the local runners reproduce CI"* stops being true.

**Cadence.** `ci.yml` fires on `workflow_dispatch` and on version tags; this
leg is dispatched on its own occasions — it ran as a nightly until G2b, when
hosted runs became manual-only across both workflows. One workflow per cadence
keeps each file describing one thing.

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

## This leg is built with clang, and it is the only thing here that is

Every other job keeps its platform's compiler — gcc on Linux, Apple clang on
macOS, MSVC on Windows — because for those **the compiler is the thing under
test**: MSVC's `/W4 /WX`, Apple clang's libc++, the third standard library that
caught the `restrict_to_cone` bug. This leg is the opposite. It looks for memory
errors and undefined behaviour **in our source**, and a use-after-free is one
under either compiler. ASan is LLVM's own project; gcc carries a
periodically-merged port of it.

The reason is measured, not aesthetic. On **aarch64** — an Apple-Silicon Mac
running this leg in the container — gcc's ASan runtime is pathological on
allocation-heavy code, which a Monte Carlo transport suite entirely is:

| Allocation-churn benchmark, one machine, same flags | Time | Overhead |
| --- | --- | --- |
| no sanitiser | 0.21 s | — |
| **gcc** `-fsanitize=address,undefined` | 39.98 s | **189x** |
| **clang** `-fsanitize=address,undefined` | 0.65 s | 3.0x |

The clearest statement needs no extrapolation, because both were run on the
same M5: under gcc the leg was still **150 tests short after four hours**; under
clang it finishes in about **17 minutes**. It is not
the ASan options (`detect_leaks`, `malloc_context_size` change nothing), and not
emulation, memory or the bind mount — all measured and cleared; that same
machine is *faster* than the x86-64 reference at everything else. On x86-64 gcc
costs a normal 4.1x, so this is one runtime on one architecture, not a verdict
on gcc. `../../docs/edge_cases.txt` has the full account.

clang costs ~8% over gcc on x86-64 (3038 s against 2816 s for the full suite on
one 4-core box), builds the tree clean under `-Werror`, and passed 453/453 with
no findings. `CXX=<path>` overrides the choice.

**The version is deliberately not pinned**, unlike the formatters. A formatter's
version *is* the style — two clang-format majors produce different bytes from
one config — whereas a compiler version does not define the right answer, and a
newer one simply finds more. gcc, Apple clang and MSVC are all unpinned here
too. The container pins `ubuntu:24.04`, so everyone using it gets the same
clang in practice.

**Both halves of the leg name the compiler, and the `ci parity` case now
enforces it.** A leg may declare a compiler (`leg_compiler_<leg>` in
`check_ci_parity.cmake`); where it does, every file in that leg which configures
must name it, the workflow and at least one runner must name it at all, and a
mismatch fails the test. So a runner quietly moved to `g++` is caught, and so is
moving *both* halves consistently — changing the leg's compiler means editing
the declaration too, which makes it a decision rather than a drift. The `main`
leg declares none, because it deliberately uses each platform's own compiler.

`sanitise-linux-docker.bat` is exempt and correctly so: it invokes no `cmake`,
it runs `sanitise-linux.sh` in the container, so requiring a compiler there
would require the second copy of the job the `.bat` exists to avoid.

The `CMakeLists.txt` warning on gcc + aarch64 + sanitisers stays as the backstop
for a hand-run configure, which no CI check can see.

## TSan is the second job

It arrived at stage G2c with the code it is for — before G2b there was not a
thread in this project for it to have an opinion about.

**Two jobs, two builds, two build directories.** ThreadSanitizer cannot combine
with ASan (they claim the same shadow memory), so the root `CMakeLists.txt`
makes `NSE_SANITIZE` + `NSE_SANITIZE_THREAD` a configure error and a ctest case
pins that refusal. Sharing one directory would trip it on the *second* job of a
default run, because a CMake cache remembers an option — and the person meeting
that would be whoever ran the leg the ordinary way, not whoever wrote the job.
The deps caches are separate for the reason the ASan one is separate from every
other job's: instrumented object files must never be handed to a build that did
not ask for them.

**It runs a selection, and both ways of losing one are closed.** `ctest -L
threads` and one short threaded `nse_cli run`, not the whole suite: TSan sees
interleavings, and a sequential test has none, so instrumenting the rest would
cost this leg's budget twice over for runs that cannot race.

- the selection going **empty** — `--no-tests=error`, because a ctest `-L`
  selector that matches nothing exits 0, which would be a green TSan job over
  zero tests;
- the selection **thinning** — the suite asserts how many cases carry the tag
  (the `[threads]` floor in `tests/CMakeLists.txt`), so a case that quietly
  stopped being tagged is red on every ordinary run rather than only when
  someone dispatches this leg.

The short CLI run passes an explicit `--chunk` for a reason worth knowing:
workers are capped at the chunk count, so at the default chunk a short run
spawns no thread at all and the one part of this job that exercises the
executable would be instrumenting a sequential run.

**What it cannot see** stays open and is `plan_finished.txt` G2-O2: a race in a
code path no threaded test exercises is invisible to it. That is an argument for the
threading tests covering the coupled cask arm rather than a photon slab, not an
argument for running the whole suite under TSan.

## Linux only, and no `sanitise-mac.sh` / `sanitise-windows.bat`

That is a decision, not an omission, and it is written out at the job in
`sanitisers.yml` too:

- `--docker` runs these exact jobs from a **Mac**, in the same `ubuntu:24.04`
  image [`scripts/ci-linux-docker.sh`](../ci-linux-docker.sh) builds — which
  gained `clang` and its compiler-rt runtimes for this leg, and nothing else.
  One package carries both jobs' runtimes, so `tsan` needed nothing added to it.
  A per-platform runner would be a second copy of a job body for no new
  coverage.
- A **native** leg on those platforms would not even be the same check: macOS on
  arm64 has no LeakSanitizer, and MSVC has AddressSanitizer but no UBSan at all
  and no ThreadSanitizer whatsoever. The root `CMakeLists.txt` refuses both
  `-DNSE_SANITIZE=ON` and `-DNSE_SANITIZE_THREAD=ON` under MSVC rather than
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
than the ~17 minutes it takes natively.

The build directory is `build-ci\sanitise-docker`, deliberately not the native
path's — a CMake cache holds absolute paths and an absolute compiler, and the
same directory cannot be `/work/...` under the container's clang one minute and
a host path the next.

## Who notices when it goes red

Whoever dispatched it — the leg is manual-only since G2b, so every hosted run
has a human waiting on it, and there is no unattended red to route. What the
retired nightly bought and manual-only gives up: a failure that arrived the
morning after the commit that caused it, with one day's suspects. Run this leg
before a merge that touches memory handling and before a release, so the
suspect window stays small. If the cron is ever restored (`0 3 * * *`,
declared in sanitisers.yml), two properties of `schedule:` are worth
re-reading first: it runs only on the default branch, so a break on a feature
branch waits for the merge; GitHub disables scheduled workflows after 60 days
of repo inactivity (it emails first); and failure mail goes to whoever last
edited the cron line.

## If every sanitised binary dies at startup

```
==N==ERROR: AddressSanitizer: failed to allocate 0x... bytes
Shadow memory range interleaves with an existing memory mapping
```

That is the host kernel's ASLR entropy, not your change: more than 28 bits of
`vm.mmap_rnd_bits` puts ordinary mappings where ASan wants its shadow. It is a
boot-time sysctl, so **a container inherits its host's value** and rebuilding
the image will not help. The runner checks and names the remedy before spending
the whole run:

```sh
sudo sysctl -w vm.mmap_rnd_bits=28
```

It warns rather than refuses — newer sanitiser runtimes cope with 32 bits — so
this is "if it dies at startup, this is why", not a gate.
