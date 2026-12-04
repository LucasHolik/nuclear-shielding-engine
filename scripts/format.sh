#!/usr/bin/env bash
#
# format.sh — format all source in place (the repo's "prettier").
#
# Two formatters, driven by their committed configs:
#     C++     -> clang-format   (.clang-format: LLVM base, 2-space indent)
#     Python  -> ruff format    (tools/data_pipeline/pyproject.toml: 4-space)
#
# C++ is formatted under engine/, app/, cli/, and tests/. Python is formatted
# under tools/data_pipeline/ and scripts/lint/.
#
# BOTH FORMATTER VERSIONS ARE PINNED - clang-format's major (see .clang-format)
# and ruff's 0.x minor (see tools/data_pipeline/pyproject.toml's [dev] extra),
# each of which is that tool's breaking unit. This script REFUSES to run on a
# different one rather than reformatting the tree to another version's taste -
# the failure mode that makes a formatting run untrustworthy as a no-op, and so
# stops it being run at all. Set CLANG_FORMAT=/path/to/clang-format-22 or
# RUFF=/path/to/ruff to point at a specific binary when it is not on PATH.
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
# Exit status is nonzero if a formatter is missing, is the wrong version, or
# (--check) files differ.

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
      sed -n '2,32p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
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
  # The pinned major, and the exact build the committed formatting was produced
  # by. Keep both in step with .clang-format's header when bumping.
  CF_MAJOR=22
  CF_REFERENCE=22.1.8
  CF="${CLANG_FORMAT:-clang-format}"

  if ! command -v "${CF}" >/dev/null 2>&1; then
    echo "format.sh: '${CF}' not found. This repo pins clang-format ${CF_MAJOR}" >&2
    echo "  (reference build ${CF_REFERENCE}); the pip wheel is the same binary" >&2
    echo "  on every platform:" >&2
    echo "      pip install clang-format==${CF_REFERENCE}" >&2
    echo "  A system clang-format-${CF_MAJOR} is equally fine (apt.llvm.org, or" >&2
    echo "  'brew install clang-format' on macOS). Set CLANG_FORMAT=<path> to" >&2
    echo "  choose a binary that is not on PATH." >&2
    exit 1
  fi

  # `clang-format --version` prints e.g. "Ubuntu clang-format version 18.1.3
  # (1ubuntu1)" or "clang-format version 22.1.8" - take the first dotted number.
  cf_version="$("${CF}" --version | sed -n 's/.*version \([0-9][0-9.]*\).*/\1/p')"
  cf_major="${cf_version%%.*}"
  if [[ -z "${cf_version}" ]]; then
    echo "format.sh: could not read a version out of '${CF} --version':" >&2
    echo "    $("${CF}" --version)" >&2
    echo "  Refusing rather than guessing - a formatter of unknown version is" >&2
    echo "  exactly what the pin exists to stop." >&2
    exit 1
  fi
  if [[ "${cf_major}" != "${CF_MAJOR}" ]]; then
    echo "format.sh: '${CF}' is version ${cf_version}, but this repo is" >&2
    echo "  formatted with clang-format ${CF_MAJOR} (reference ${CF_REFERENCE})." >&2
    echo "  Running it would reformat files nobody touched, which is why this" >&2
    echo "  is a refusal and not a warning (.clang-format explains the rest)." >&2
    echo "      pip install clang-format==${CF_REFERENCE}" >&2
    echo "      CLANG_FORMAT=\$(python3 -m site --user-base)/bin/clang-format \\" >&2
    echo "          scripts/format.sh --cpp" >&2
    echo "  Bumping the pin is deliberate: see .clang-format's header." >&2
    exit 1
  fi

  # Collect C++ sources under the active dirs. `mapfile` is bash 4+, so populate
  # the array with a read loop to stay bash 3.2-safe (Apple's stock /bin/bash).
  cpp_files=()
  while IFS= read -r f; do
    cpp_files+=("$f")
  done < <(
    find engine app cli tests -type f \
      \( -name '*.cpp' -o -name '*.hpp' -o -name '*.h' -o -name '*.cc' -o -name '*.hh' \) \
      2>/dev/null | sort)

  if [[ "${#cpp_files[@]}" -gt 0 ]]; then
    if [[ "${CHECK}" -eq 1 ]]; then
      echo "==> ${CF} ${cf_version} --dry-run --Werror (${#cpp_files[@]} files)"
      if ! "${CF}" --dry-run --Werror "${cpp_files[@]}"; then
        status=1
      fi
    else
      echo "==> ${CF} ${cf_version} -i (${#cpp_files[@]} files)"
      "${CF}" -i "${cpp_files[@]}"
    fi
  else
    echo "==> no C++ files found under engine/ app/ tests/"
  fi
fi

# --- Python (ruff format) ----------------------------------------------------
if [[ "${DO_PY}" -eq 1 ]]; then
  # TWO PYTHON TREES NOW, and the second one is not the pipeline: the lint
  # job's thread-safety checker lives in scripts/lint/ (see
  # check_thread_safety.py). It is formatted and linted under the same pinned
  # ruff for the same reason everything else is - a tool nobody formats is a
  # tool whose diffs are noise - and it now says so in a file of its own:
  # scripts/lint/.ruff.toml EXTENDS tools/data_pipeline/pyproject.toml, because
  # ruff searches UPWARD for a configuration and the pipeline's is not an
  # ancestor of this directory. Without it, this tree was formatted and linted
  # under whatever the installed ruff defaults to - a rule set that changes
  # release to release, which is the one thing the pin exists to stop.
  PY_DIRS=("tools/data_pipeline" "scripts/lint" "scripts/fetch_data.py")
  # The pinned series, and the exact build the committed formatting was produced
  # by. ruff is 0.x, so the SERIES is major.minor. Keep both in step with
  # pyproject.toml's [dev] extra when bumping.
  RUFF_SERIES=0.16
  RUFF_REFERENCE=0.16.1
  RUFF_BIN="${RUFF:-ruff}"

  if ! command -v "${RUFF_BIN}" >/dev/null 2>&1; then
    echo "format.sh: '${RUFF_BIN}' not found. This repo pins ruff" >&2
    echo "  ${RUFF_SERIES} (reference build ${RUFF_REFERENCE}):" >&2
    echo "      pip install ruff==${RUFF_REFERENCE}" >&2
    echo "  or, with the rest of the pipeline's dev set:" >&2
    echo "      pip install -e 'tools/data_pipeline[dev]'" >&2
    echo "  Set RUFF=<path> to choose a binary that is not on PATH." >&2
    exit 1
  fi

  # `ruff --version` prints e.g. "ruff 0.16.1" - take the FIRST dotted number
  # (a greedy leading `.*` would walk past the dots and capture the patch alone).
  ruff_version="$("${RUFF_BIN}" --version | sed -n 's/[^0-9]*\([0-9][0-9.]*\).*/\1/p')"
  ruff_series="$(printf '%s' "${ruff_version}" | cut -d. -f1,2)"
  if [[ -z "${ruff_version}" ]]; then
    echo "format.sh: could not read a version out of '${RUFF_BIN} --version':" >&2
    echo "    $("${RUFF_BIN}" --version)" >&2
    echo "  Refusing rather than guessing - a formatter of unknown version is" >&2
    echo "  exactly what the pin exists to stop." >&2
    exit 1
  fi
  if [[ "${ruff_series}" != "${RUFF_SERIES}" ]]; then
    echo "format.sh: '${RUFF_BIN}' is version ${ruff_version}, but" >&2
    echo "  tools/data_pipeline is formatted with ruff ${RUFF_SERIES}" >&2
    echo "  (reference ${RUFF_REFERENCE}). Running it would reformat files" >&2
    echo "  nobody touched, which is why this is a refusal and not a warning." >&2
    echo "      pip install ruff==${RUFF_REFERENCE}" >&2
    echo "  Bumping the pin is deliberate: see pyproject.toml's [dev] extra." >&2
    exit 1
  fi

  if [[ "${CHECK}" -eq 1 ]]; then
    echo "==> ${RUFF_BIN} ${ruff_version} format --check ${PY_DIRS[*]}"
    if ! "${RUFF_BIN}" format --check "${PY_DIRS[@]}"; then
      status=1
    fi
  else
    echo "==> ${RUFF_BIN} ${ruff_version} format ${PY_DIRS[*]}"
    "${RUFF_BIN}" format "${PY_DIRS[@]}"
  fi
fi

if [[ "${CHECK}" -eq 1 && "${status}" -ne 0 ]]; then
  echo "format.sh: files are not formatted; run scripts/format.sh to fix." >&2
fi
exit "${status}"
