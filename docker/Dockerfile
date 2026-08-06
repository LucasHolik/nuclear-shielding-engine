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
#   - clang : the SANITISER leg only (scripts/sanitiser/), which is a clang
#     build on every host. The five ci.yml jobs above still use gcc, so this
#     adds a compiler the main leg never invokes - paid for because gcc's ASan
#     runtime on aarch64 is ~189x on allocation-heavy code against clang's ~3x,
#     which makes the leg unusable from an Apple-Silicon host. The `clang`
#     package pulls its compiler-rt runtimes with it. See
#     ../scripts/sanitiser/README.md and ../docs/edge_cases.txt.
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
    && rm -rf /var/lib/apt/lists/*

# The two formatters the `lint` job runs, at the versions the repo pins:
# clang-format in .clang-format, ruff in tools/data_pipeline/pyproject.toml.
# scripts/format.sh refuses any other version, so an image that drifts fails
# loudly here rather than reformatting the tree to a different taste - keep
# these two lines in step with those two files.
# --break-system-packages: Ubuntu 24.04 marks its python3 as externally managed
# (PEP 668), and this image is a single-purpose CI container, not a workstation.
RUN pip install --no-cache-dir --break-system-packages \
      clang-format==22.1.8 \
      ruff==0.16.1

# The repo is bind-mounted here at run time (see scripts/ci-linux-docker.sh); nothing
# from the source tree is baked into the image, so the image stays valid across
# commits and only needs rebuilding when this Dockerfile changes.
WORKDIR /work
