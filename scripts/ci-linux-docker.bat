@echo off
rem ci-linux-docker.bat - run the GitHub Actions Linux CI jobs in a Docker
rem container, from a WINDOWS host.
rem
rem The Windows-hosted twin of scripts/ci-linux-docker.sh: same image, same
rem container, same jobs. Only the HOST half is ported. The container half is
rem already bash running inside Ubuntu, so this script builds the image and
rem then re-enters ci-linux-docker.sh INSIDE the container with
rem NSE_IN_CI_CONTAINER=1, exactly as the .sh does from a Mac or Linux host.
rem The job bodies therefore live in ONE file. That is the point rather than a
rem shortcut: a second copy of the job definitions is precisely what the CI
rem parity rule exists to prevent (CLAUDE.md, "CI is one definition").
rem
rem THIS RUNS THE LINUX LEGS ON A WINDOWS BOX. For the Windows legs themselves
rem run scripts\ci-windows.bat - MSVC, a different job set, and not an
rem alternative to this one. Between them a Windows machine can now run every
rem job in ci.yml except the macOS ones.
rem
rem Requires Docker Desktop in LINUX-container mode (its default). Windows
rem containers cannot serve here: the image is ubuntu:24.04.
rem
rem Jobs (default: all six):
rem     build-test       Release + -Werror, engine + app + tests
rem     engine-headless  NSE_BUILD_APP=OFF (Dependency-Inversion enforcement),
rem                      plus the cross-thread-count CSV comparison (~16 s)
rem     app-smoke        scripted headless-X GL pass (xvfb + software GL), both
rem                      data arms
rem     debug-build      Debug + -Werror (per-history energy-conservation audit)
rem     lint             formatting (C++ AND Python) + the Python lint rules
rem     pipeline         the offline data pipeline's own pytest suite (~13 s)
rem app-smoke needs NOTHING from the Windows host - no display, no GL driver:
rem xvfb and llvmpipe are in the image, so the whole GL run is inside the
rem container. lint needs nothing installed either; the image carries the two
rem pinned formatters, which is the one job where a native run can differ from
rem CI by version. pipeline is the same story with the package's dependency
rem set (numpy, pandas, openmc, endf, pytest), and here it runs under the
rem image's Linux python3 - since Phase 10 P3 ci-windows.bat runs the same
rem suite NATIVELY, against the Windows C runtime and the Windows code page,
rem which is the run that can find a Windows defect. That one needs a Python
rem 3.12 with the package installed, which since Phase 10 P4a works on native
rem Windows with no compiler (`pip install -e "tools/data_pipeline[test]"`).
rem
rem Usage:
rem     scripts\ci-linux-docker.bat [options] [job ...]
rem Jobs:     build-test  engine-headless  app-smoke  debug-build  lint
rem           pipeline
rem           (aliases: test  headless  smoke  debug  fmt/format  pytest)
rem Options:  --rebuild-image  rebuild the local-CI image (after editing
rem                            docker/Dockerfile)
rem           --amd64          run as linux/amd64 instead of the host's native
rem                            arch. Both are hosted CI runners now, so on an
rem                            ARM host the default reproduces the arm64 Linux
rem                            jobs and this reproduces the x86-64 ones
rem           -c, --clean      delete the container build dirs first (fresh
rem                            configure + re-fetch of the pinned deps)
rem           -h, --help       show this help
rem
rem Exit status is the first failing job's status (fail-fast), matching a red CI.
rem
rem The container build dirs (build-ci\linux-docker*) are bind-mounted back to
rem the host, so they persist between runs and only the first run fetches deps.
rem They are Linux object trees: never point a native Windows build at them.
rem
rem Portability notes are ci-windows.bat's, for the same reasons:
rem   * every tool runs via `call`, so a docker that resolves to a .bat/.cmd
rem     shim returns instead of chaining;
rem   * errors are checked with `if errorlevel 1`, not `||`;
rem   * the job loop is a plain goto loop, not a parenthesized for-body;
rem   * the file is CRLF (enforced by .gitattributes) - cmd misparses goto
rem     labels in LF-only batch files. The SHELL scripts it mounts are pinned
rem     to LF by the same file, which matters here more than anywhere else:
rem     a CRLF ci-linux-docker.sh is a bash syntax error inside the container.

setlocal

cd /d "%~dp0.."

set "IMAGE=nse-ci-linux-docker"

set "JOBS="
set "CLEAN=0"
set "REBUILD=0"
set "PLATFORM_ARGS="

:parse_args
if "%~1"=="" goto :args_done
if /i "%~1"=="--rebuild-image"  (set "REBUILD=1" & goto :next_arg)
if /i "%~1"=="--amd64"          (set "PLATFORM_ARGS=--platform linux/amd64" & goto :next_arg)
if /i "%~1"=="--clean"          (set "CLEAN=1" & goto :next_arg)
if /i "%~1"=="-c"               (set "CLEAN=1" & goto :next_arg)
if /i "%~1"=="--help"           goto :show_help
if /i "%~1"=="-h"               goto :show_help
if /i "%~1"=="build-test"       (set "JOBS=%JOBS% build-test" & goto :next_arg)
if /i "%~1"=="test"             (set "JOBS=%JOBS% build-test" & goto :next_arg)
if /i "%~1"=="engine-headless"  (set "JOBS=%JOBS% engine-headless" & goto :next_arg)
if /i "%~1"=="headless"         (set "JOBS=%JOBS% engine-headless" & goto :next_arg)
if /i "%~1"=="app-smoke"        (set "JOBS=%JOBS% app-smoke" & goto :next_arg)
if /i "%~1"=="smoke"            (set "JOBS=%JOBS% app-smoke" & goto :next_arg)
if /i "%~1"=="debug-build"      (set "JOBS=%JOBS% debug-build" & goto :next_arg)
if /i "%~1"=="debug"            (set "JOBS=%JOBS% debug-build" & goto :next_arg)
if /i "%~1"=="lint"             (set "JOBS=%JOBS% lint" & goto :next_arg)
if /i "%~1"=="fmt"              (set "JOBS=%JOBS% lint" & goto :next_arg)
if /i "%~1"=="format"           (set "JOBS=%JOBS% lint" & goto :next_arg)
if /i "%~1"=="pipeline"         (set "JOBS=%JOBS% pipeline" & goto :next_arg)
if /i "%~1"=="pytest"           (set "JOBS=%JOBS% pipeline" & goto :next_arg)
echo ci-linux-docker.bat: unknown option/job '%~1' (try --help) 1>&2
exit /b 2
:next_arg
shift
goto :parse_args
:args_done

rem The DEFAULT job list - every Linux job in ci.yml, in CI order. The `ci
rem parity` ctest case reads this one line out of this file and requires it to
rem match ci.yml's Linux jobs, so it is spelled the way that check parses: a
rem single assignment of JOBS to a literal, lowercase list. The accumulator
rem lines above open with %JOBS%, which is what keeps them from looking like a
rem second default - the check refuses a file with two rather than guessing.
if "%JOBS%"=="" set "JOBS=build-test engine-headless app-smoke debug-build lint pipeline"

where docker >nul 2>nul
if errorlevel 1 (
  echo ci-linux-docker.bat: docker not found on PATH. 1>&2
  echo Install Docker Desktop and make sure it is running. 1>&2
  echo. 1>&2
  echo If this Windows is itself a VIRTUAL MACHINE, Docker Desktop may not 1>&2
  echo be installable at all: it needs WSL2 or Hyper-V, which need hardware 1>&2
  echo virtualisation inside the guest ^(nested virtualisation^), and not 1>&2
  echo every hypervisor offers it. Run the Linux jobs from the HOST OS 1>&2
  echo instead - they are the same jobs in the same image, and this script 1>&2
  echo adds nothing to them but a front end. The Windows jobs are 1>&2
  echo unaffected: scripts\ci-windows.bat needs no Docker. 1>&2
  exit /b 1
)

rem Linux-container mode is not the default everywhere and the failure without
rem this check is an obscure manifest error rather than a useful sentence.
set "DOCKER_OS="
for /f "tokens=*" %%A in ('docker info --format "{{.OSType}}" 2^>nul') do set "DOCKER_OS=%%A"
if not "%DOCKER_OS%"=="linux" (
  echo ci-linux-docker.bat: Docker is not in Linux-container mode 1>&2
  if not "%DOCKER_OS%"=="" echo   docker info reports OSType=%DOCKER_OS% 1>&2
  if "%DOCKER_OS%"=="" echo   could not read 'docker info' - is Docker Desktop running? 1>&2
  echo   The CI image is ubuntu:24.04. Switch Docker Desktop to Linux 1>&2
  echo   containers ^(tray icon -^> "Switch to Linux containers"^). 1>&2
  exit /b 1
)

if "%REBUILD%"=="1" goto :build_image
call docker image inspect "%IMAGE%" >nul 2>nul
if errorlevel 1 goto :build_image
goto :image_ready

:build_image
echo ==^> building image '%IMAGE%'
call docker build %PLATFORM_ARGS% -t "%IMAGE%" -f "%CD%\docker\Dockerfile" "%CD%\docker"
if errorlevel 1 exit /b 1

:image_ready
echo ==^> running jobs in container: %JOBS%
rem Bind-mount the repo read-write so the container build dirs persist on the
rem host between runs. %CD% is a Windows path; Docker Desktop translates it.
call docker run --rm %PLATFORM_ARGS% ^
  -v "%CD%:/work" ^
  -w /work ^
  -e NSE_IN_CI_CONTAINER=1 ^
  -e "JOBS=%JOBS%" ^
  -e "CLEAN=%CLEAN%" ^
  "%IMAGE%" ^
  bash scripts/ci-linux-docker.sh
if errorlevel 1 exit /b 1
exit /b 0

:show_help
rem Self-contained echo block: extracting the header with findstr/for-f is
rem flaky across cmd implementations.
echo ci-linux-docker.bat - run the Linux CI jobs in a Docker container, from
echo Windows. The host half of ci-linux-docker.sh, ported; the jobs themselves
echo still run from that one file, inside the container.
echo.
echo Needs Docker Desktop in LINUX-container mode. For the Windows (MSVC) legs
echo run scripts\ci-windows.bat instead - a different job set, not an
echo alternative. app-smoke, lint and pipeline need nothing installed on the
echo host.
echo.
echo Usage:    scripts\ci-linux-docker.bat [options] [job ...]
echo Jobs:     build-test  engine-headless  app-smoke  debug-build  lint
echo           pipeline    (default: all six, in CI order)
echo Aliases:  test        headless         smoke      debug        fmt/format
echo           pytest
echo Options:  --rebuild-image  rebuild the image (after editing the Dockerfile)
echo           --amd64          run as linux/amd64 (the other Linux CI arch)
echo           -c, --clean      fresh configure + re-fetch of the pinned deps
echo           -h, --help       show this help
echo.
echo Build dirs: build-ci\linux-docker, -headless, -debug. They are LINUX
echo object trees living in your Windows checkout - never point a native
echo build at them.
exit /b 0
