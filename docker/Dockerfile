# Local-CI image: reproduces the GitHub Actions `ubuntu-latest` runner closely
# enough to run every Linux CI job (build-test / engine-headless / app-smoke /
# debug-build / lint) on your own machine, so day-to-day validation costs zero
# GitHub minutes.
#
# Pinned to 24.04 to match what `ubuntu-latest` resolves to today. When GitHub
# bumps `ubuntu-latest`, bump this tag to stay faithful.
FROM ubuntu:24.04

# Match the toolchain + system packages the CI jobs rely on:
#   - build-essential / cmake / ninja / git : the toolchain (the GH runner ships
#     these preinstalled; our bare image must add them).
#   - xorg-dev libwayland-dev libxkbcommon-dev wayland-protocols : GLFW's Linux
#     build deps (the "Install Linux GLFW build deps" step).
#   - xvfb libgl1-mesa-dri : headless X server + software GL (llvmpipe) for the
#     app-smoke job's "Smoke run (60 frames, headless X)" step.
#   - clang + libclang-rt-dev : the SANITISER leg (scripts/sanitiser/) and, for
#     `clang` alone, the lint job's thread-safety check, which borrows the
#     builtin headers (stddef.h and friends) that the libclang wheel does not
#     ship. The sanitiser half is the expensive one, and it is a clang build on
#     every host. The five ci.yml jobs above still use
#     gcc, so this adds a compiler the main leg never invokes - paid for because
#     gcc's ASan runtime on aarch64 is ~189x on allocation-heavy code against
#     clang's ~3x, which makes the leg unusable from an Apple-Silicon host. See
#     ../scripts/sanitiser/README.md and ../docs/edge_cases.txt.
#     BOTH PACKAGES ARE REQUIRED, and the second is the one that is easy to
#     miss: libclang-rt-dev carries the compiler-rt sanitiser runtimes
#     (libclang_rt.asan*.a) and is NOT a dependency of `clang` - it arrives only
#     as a Recommends of the metapackage, which the --no-install-recommends
#     above deliberately drops. Without it the image compiles the whole tree and
#     then fails at LINK with "cannot find .../libclang_rt.asan-<arch>.a", which
#     is what it did on the first attempt, on x86-64 and aarch64 alike. Named
#     unversioned so it tracks the `clang` above across an ubuntu bump.
#   - python3 / python3-pip : to install the lint job's two formatters below at
#     their PINNED versions, rather than from apt - apt's clang-format is
#     whatever major that Ubuntu release froze (24.04 ships 18, four majors
#     behind the pin), and that is exactly the drift the pin exists to stop.
# ca-certificates is needed so CMake FetchContent can clone the pinned deps.
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
      ca-certificates \
      git \
      build-essential \
      cmake \
      ninja-build \
      xorg-dev \
      libwayland-dev \
      libxkbcommon-dev \
      wayland-protocols \
      xvfb \
      libgl1-mesa-dri \
      python3 \
      python3-pip \
      clang \
      libclang-rt-dev \
    && rm -rf /var/lib/apt/lists/*

# The two formatters the `lint` job runs, at the versions the repo pins:
# clang-format in .clang-format, ruff in tools/data_pipeline/pyproject.toml.
# scripts/format.sh refuses any other version, so an image that drifts fails
# loudly here rather than reformatting the tree to a different taste - keep
# these two lines in step with those two files.
# --break-system-packages: Ubuntu 24.04 marks its python3 as externally managed
# (PEP 668), and this image is a single-purpose CI container, not a workstation.
#
# libclang is the third of them and the odd one out: not a formatter, but the
# bindings the lint job's thread-safety check puts its question to (see
# scripts/lint/check_thread_safety.py). It reads clang's AST rather than the
# source text, and it borrows builtin headers from the `clang` installed above -
# the wheel ships the library and not stddef.h.
RUN pip install --no-cache-dir --break-system-packages \
      clang-format==22.1.8 \
      ruff==0.16.1 \
      libclang==18.1.1

# The repo is bind-mounted here at run time (see scripts/ci-linux-docker.sh); nothing
# from the source tree is baked into the image, so the image stays valid across
# commits and only needs rebuilding when this Dockerfile changes.
WORKDIR /work
