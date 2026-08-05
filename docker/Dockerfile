# Local-CI image: reproduces the GitHub Actions `ubuntu-latest` runner closely
# enough to run every Linux CI job (build-test / engine-headless / app-smoke /
# debug-build / python-lint) on your own machine, so day-to-day validation
# costs zero GitHub minutes.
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
#   - python3 / python3-pip : the python-lint job's ruff (installed below at
#     the pinned version, not from apt - apt's ruff, where it exists at all, is
#     whatever series that release froze).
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
    && rm -rf /var/lib/apt/lists/*

# ruff at the version tools/data_pipeline/pyproject.toml pins. scripts/format.sh
# refuses any other series, so an image that drifts fails loudly here rather
# than reformatting the tree to a different taste. Bump both together.
# --break-system-packages: Ubuntu 24.04 marks its python3 as externally managed
# (PEP 668), and this image is a single-purpose CI container, not a workstation.
RUN pip install --no-cache-dir --break-system-packages ruff==0.16.1

# The repo is bind-mounted here at run time (see scripts/ci-linux-docker.sh); nothing
# from the source tree is baked into the image, so the image stays valid across
# commits and only needs rebuilding when this Dockerfile changes.
WORKDIR /work
