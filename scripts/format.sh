#!/usr/bin/env bash
#
# format.sh — format all source in place (the repo's "prettier").
#
# Two formatters, driven by their committed configs:
#     C++     -> clang-format   (.clang-format: LLVM base, 2-space indent)
#     Python  -> ruff format    (tools/data_pipeline/pyproject.toml: 4-space)
#
# C++ is formatted under engine/, app/, and tests/. The legacy prototype
# (cpp/, root main.cpp) is intentionally left alone. Python is formatted
# under tools/data_pipeline/.
#
# Usage:
#     scripts/format.sh [options]
#
# Options:
#     -c, --check    Don't write; exit nonzero if anything is unformatted
#                    (for CI / a pre-push check). Default is format in place.
#         --cpp      Only run clang-format.
#         --py       Only run ruff.
#     -h, --help     Show this help.
#
# Exit status is nonzero if a formatter is missing or (--check) files differ.

set -euo pipefail

# --- locate the repo root so the script works from any cwd -------------------
SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" >/dev/null 2>&1 && pwd)"
REPO_ROOT="$(cd -- "${SCRIPT_DIR}/.." >/dev/null 2>&1 && pwd)"
cd "${REPO_ROOT}"

# --- defaults ----------------------------------------------------------------
CHECK=0
WANT_CPP=0   # set to 1 by --cpp
WANT_PY=0    # set to 1 by --py

# --- arg parsing -------------------------------------------------------------
while [[ $# -gt 0 ]]; do
  case "$1" in
    -c|--check) CHECK=1 ;;
    --cpp)      WANT_CPP=1 ;;
    --py)       WANT_PY=1 ;;
    -h|--help)
      sed -n '2,23p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
      exit 0 ;;
    *)
      echo "format.sh: unknown option '$1' (try --help)" >&2
      exit 2 ;;
  esac
  shift
done

# Selection: if neither --cpp nor --py was given, do both. If either was
# given, do only what was asked (both, if both flags were passed).
if [[ "${WANT_CPP}" -eq 0 && "${WANT_PY}" -eq 0 ]]; then
  DO_CPP=1; DO_PY=1
else
  DO_CPP="${WANT_CPP}"; DO_PY="${WANT_PY}"
fi

status=0

# --- C++ (clang-format) ------------------------------------------------------
if [[ "${DO_CPP}" -eq 1 ]]; then
  if ! command -v clang-format >/dev/null 2>&1; then
    echo "format.sh: clang-format not found." >&2
    echo "  macOS:  brew install clang-format" >&2
    echo "  Debian: apt-get install clang-format" >&2
    exit 1
  fi

  # Collect C++ sources under the active dirs (legacy cpp/ and root main.cpp
  # are excluded by not searching them). `mapfile` is bash 4+, so populate the
  # array with a read loop to stay bash 3.2-safe (Apple's stock /bin/bash).
  cpp_files=()
  while IFS= read -r f; do
    cpp_files+=("$f")
  done < <(
    find engine app tests -type f \
      \( -name '*.cpp' -o -name '*.hpp' -o -name '*.h' -o -name '*.cc' -o -name '*.hh' \) \
      2>/dev/null | sort)

  if [[ "${#cpp_files[@]}" -gt 0 ]]; then
    if [[ "${CHECK}" -eq 1 ]]; then
      echo "==> clang-format --dry-run --Werror (${#cpp_files[@]} files)"
      if ! clang-format --dry-run --Werror "${cpp_files[@]}"; then
        status=1
      fi
    else
      echo "==> clang-format -i (${#cpp_files[@]} files)"
      clang-format -i "${cpp_files[@]}"
    fi
  else
    echo "==> no C++ files found under engine/ app/ tests/"
  fi
fi

# --- Python (ruff format) ----------------------------------------------------
if [[ "${DO_PY}" -eq 1 ]]; then
  PY_DIR="tools/data_pipeline"
  if ! command -v ruff >/dev/null 2>&1; then
    echo "format.sh: ruff not found." >&2
    echo "  pip install ruff   (or: pipx install ruff)" >&2
    exit 1
  fi
  if [[ "${CHECK}" -eq 1 ]]; then
    echo "==> ruff format --check ${PY_DIR}"
    if ! ruff format --check "${PY_DIR}"; then
      status=1
    fi
  else
    echo "==> ruff format ${PY_DIR}"
    ruff format "${PY_DIR}"
  fi
fi

if [[ "${CHECK}" -eq 1 && "${status}" -ne 0 ]]; then
  echo "format.sh: files are not formatted; run scripts/format.sh to fix." >&2
fi
exit "${status}"
