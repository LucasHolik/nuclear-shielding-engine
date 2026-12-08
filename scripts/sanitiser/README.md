# `scripts/sanitiser/` - the sanitiser leg

Local counterpart of [`.github/workflows/sanitisers.yml`](../../.github/workflows/sanitisers.yml),
kept separate from `scripts/ci-*` because a full `asan-ubsan` sweep takes ~17 minutes
on an Apple M5 (10 container cores) and ~50 minutes on 4 x86-64 cores (against ~2 minutes
for the standard gate). Held in parity with the workflow by the `ci parity` ctest
case ([`tests/process/check_ci_parity.cmake`](../../tests/process/check_ci_parity.cmake)).
Run this leg on demand before merging memory-handling changes or cutting a release.

## Usage

**Linux (native) or macOS/any Docker host (`--docker`):**

```sh
./scripts/sanitiser/sanitise-linux.sh            # both jobs, natively on Linux (clang++)
./scripts/sanitiser/sanitise-linux.sh tsan       # single job (aliases: asan, sanitise, threads)
./scripts/sanitiser/sanitise-linux.sh --docker   # run inside the local-CI Ubuntu container
./scripts/sanitiser/sanitise-linux.sh --rebuild-image  # rebuild image (implies --docker)
./scripts/sanitiser/sanitise-linux.sh --clean    # delete sanitiser build dirs and reconfigure
./scripts/sanitiser/sanitise-linux.sh --help
```

Native Linux requires `clang` and its compiler-rt runtimes (`sudo apt-get install -y clang libclang-rt-dev`).

**Windows host (via Docker Desktop in Linux-container mode):**

```bat
scripts\sanitiser\sanitise-linux-docker.bat            :: both jobs in the container
scripts\sanitiser\sanitise-linux-docker.bat tsan       :: single job
scripts\sanitiser\sanitise-linux-docker.bat --clean    :: fresh configure + re-fetch
scripts\sanitiser\sanitise-linux-docker.bat --rebuild-image  :: rebuild image after Dockerfile edits
scripts\sanitiser\sanitise-linux-docker.bat --help
```

`sanitise-linux-docker.bat` ports only the host wrapper and executes `sanitise-linux.sh`
inside the container. Neither `--docker` front end offers `--amd64` (emulated sanitiser
runs would take hours).

## Jobs

| Job | Build & flags | What it runs |
| --- | --- | --- |
| `asan-ubsan` | Debug, `NSE_BUILD_APP=OFF`, `-DNSE_WERROR=ON`, `-DNSE_SANITIZE=ON` (`-fsanitize=address,undefined -fno-sanitize-recover=undefined`) | Full `ctest` suite plus `nse_cli` (`validate`, `print`, `run`) with `ASAN_OPTIONS=detect_leaks=1:halt_on_error=1` and `UBSAN_OPTIONS=print_stacktrace=1`. |
| `tsan` | Debug, `NSE_BUILD_APP=OFF`, `-DNSE_WERROR=ON`, `-DNSE_SANITIZE_THREAD=ON` (`-fsanitize=thread`) | Threaded tests (`ctest -L threads --no-tests=error`) plus `nse_cli run --histories 40 --chunk 5 --threads 4` with `TSAN_OPTIONS=exitcode=66:halt_on_error=1:second_deadlock_stack=1`. |

Key constraints enforced in root [`CMakeLists.txt`](../../CMakeLists.txt) and [`tests/CMakeLists.txt`](../../tests/CMakeLists.txt):

- **Separate build directories (`build-ci/sanitise`, `build-ci/tsan`, and
  `build-ci/sanitise-docker`, `build-ci/tsan-docker`):**
  ASan and TSan claim the same shadow memory and cannot be combined (`NSE_SANITIZE` +
  `NSE_SANITIZE_THREAD` is a configure error), and sanitised object files must stay isolated
  from normal builds.
- **`NSE_BUILD_APP=OFF`:** Software GL drivers leak by design and would bury real findings.
- **TSan scope:** Runs `[threads]` cases (`--no-tests=error` prevents an empty-selection pass,
  and `tests/CMakeLists.txt` asserts the `[threads]` count floor). Sequential tests have no
  interleavings; races in paths unexercised by threaded tests remain out of reach
  (see [`docs/future_work.md`](../../docs/future_work.md)).
- **Flags live once:** All sanitiser flags are defined in root [`CMakeLists.txt`](../../CMakeLists.txt),
  not duplicated in scripts or workflows.

## Clang and Linux-only rationale

- **Why Clang on every host:** Unlike the main CI leg (which tests each platform's native
  compiler), this leg builds with `clang++` (`CXX=<path>` overrides). On `aarch64`, GCC's
  ASan runtime exhibits ~189x overhead on allocation-heavy Monte Carlo workloads (still
  unfinished after 4 hours on an M5) versus Clang's ~3.0x (~17 minutes total). Parity checks
  enforce `clang++` across both halves, and root `CMakeLists.txt` warns on GCC + AArch64 +
  sanitisers. See [`../../docs/edge_cases.md`](../../docs/edge_cases.md) for the full measurements.
- **Why Linux-only:** macOS `arm64` lacks LeakSanitizer (`detect_leaks=1` aborts), and MSVC
  lacks UBSan and TSan (root `CMakeLists.txt` refuses both sanitiser options under MSVC).
  Non-Linux hosts run the leg in the shared `ubuntu:24.04` image (see [`../../docker/README.md`](../../docker/README.md))
  with `--cap-add=SYS_PTRACE` so LeakSanitizer can walk threads at exit.

## Startup failure: `vm.mmap_rnd_bits=28`

If every sanitised binary dies before `main()` with:

```text
==N==ERROR: AddressSanitizer: failed to allocate 0x... bytes
Shadow memory range interleaves with an existing memory mapping
```

or `FATAL: ThreadSanitizer: unexpected memory mapping`, the host kernel's ASLR entropy
exceeds 28 bits (containers inherit the host sysctl). `sanitise-linux.sh` checks
`/proc/sys/vm/mmap_rnd_bits` up front and warns; lower it on the **host** kernel:

```sh
sudo sysctl -w vm.mmap_rnd_bits=28
```
