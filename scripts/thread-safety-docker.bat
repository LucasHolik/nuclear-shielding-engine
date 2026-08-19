@echo off
rem thread-safety-docker.bat - run the thread-safety checks in the local-CI
rem image, from a WINDOWS host.
rem
rem The Windows-hosted twin of scripts/thread-safety-docker.sh: same image, same
rem container, same one command inside it -
rem scripts/lint/check_thread_safety_all.py, which is where the trio is defined.
rem
rem ONLY THE HOST HALF IS PORTED, and unlike ci-linux-docker.bat there is no
rem second half to re-enter: what runs in the container is a Python script, not
rem a job body, so both front ends name a PATH rather than copying anything. If
rem this script and the `lint` job ever disagree, this script is wrong.
rem
rem WHY THIS EXISTS AT ALL. The checks need libclang and a clang installation,
rem and the `lint` job they belong to is Linux-only, so a Windows box has no
rem native way to ask the question. The image already carries both for that
rem same job. For the Windows (MSVC) legs run scripts\ci-windows.bat - a
rem different job set, and not an alternative to this.
rem
rem WHY IT IS NOT A FLAG ON ci-linux-docker.bat, and why it is not called ci-*:
rem that runner's words are CI's JOB names, and a runner that accepts a word
rem ci.yml has no job for is the drift the `ci parity` ctest case exists to
rem refuse. That check globs its runners out of scripts/ci-*.{sh,bat},
rem deliberately broadly, so an unrecognised file there is an error rather than
rem a silent skip - which is the other half of the same reason for this name.
rem
rem Requires Docker Desktop in LINUX-container mode (its default). Windows
rem containers cannot serve here: the image is ubuntu:24.04.
rem
rem Usage:
rem     scripts\thread-safety-docker.bat [options] [units^|engine^|selftest]
rem
rem With no selector all three checks run, cheapest first, stopping at the first
rem failure. A selector runs one. Anything finer - a driver's own flags - is
rem that driver, run directly; see scripts\lint\README.md.
rem
rem Options:  --rebuild-image  rebuild the local-CI image (after editing
rem                            docker/Dockerfile)
rem           --amd64          run as linux/amd64 instead of the host's native
rem                            arch. The hosted `lint` job is x86-64 Linux
rem                            alone, so this is what reproduces it exactly
rem                            from an ARM Windows box
rem           -h, --help       show this help
rem
rem Exit status is the checker's, unchanged: 0 clean, 1 the tree has findings,
rem 2 the checker could not run. A front end that collapsed the last two would
rem throw away the distinction between a red engine and a broken check. This
rem script's OWN failures - no Docker, the wrong container mode, a bad argument,
rem an image that will not build - are 2 for the same reason: none of them is a
rem finding about the tree.
rem
rem Portability notes are ci-linux-docker.bat's, for the same reasons:
rem   * every tool runs via `call`, so a docker that resolves to a .bat/.cmd
rem     shim returns instead of chaining;
rem   * errors are checked with `if errorlevel 1`, not `||`;
rem   * argument parsing is a plain goto loop, not a parenthesized for-body;
rem   * the file is CRLF (enforced by .gitattributes) - cmd misparses goto
rem     labels in LF-only batch files. The .sh twin is pinned to LF by the same
rem     file.
rem
rem THE CHECKER IS STARTED AS `python3 <path>` AND NOT BY ITS SHEBANG, and on
rem this host that is the load-bearing line rather than a nicety. Git for
rem Windows defaults to core.autocrlf=true, and it is the container's KERNEL,
rem not Python, that reads a shebang - so a `#!/usr/bin/env python3` carrying a
rem CR fails as `env: 'python3\r': No such file or directory`, from a file
rem nobody has touched. .gitattributes pins *.py to LF, but a git attribute
rem applies only at CHECKOUT, so a clone older than that pin still has CRLF
rem copies; naming the interpreter does not care either way. (The same CR is
rem what scripts/ci-linux-docker.sh greps for before it starts a job.)

setlocal

cd /d "%~dp0.."

rem The SAME image the other front ends build, from the same docker/Dockerfile.
rem Nothing enforces this name matching theirs (ci-linux-docker.sh/.bat,
rem sanitiser\sanitise-linux.sh, and this file's own .sh twin): if you change it
rem there, change it here. future_work.txt FW-5 is that duplication written down.
set "IMAGE=nse-ci-linux-docker"
set "CHECKER=scripts/lint/check_thread_safety_all.py"

set "REBUILD=0"
set "PLATFORM_ARGS="
set "SELECTOR="

:parse_args
if "%~1"=="" goto :args_done
if /i "%~1"=="--rebuild-image"  (set "REBUILD=1" & goto :next_arg)
if /i "%~1"=="--amd64"          (set "PLATFORM_ARGS=--platform linux/amd64" & goto :next_arg)
if /i "%~1"=="--help"           goto :show_help
if /i "%~1"=="-h"               goto :show_help
rem The checker's own selectors, passed through unchanged - not job names, and
rem not aliases for any. check_thread_safety_all.py is what rejects a wrong one.
if /i "%~1"=="units"            goto :take_selector
if /i "%~1"=="engine"           goto :take_selector
if /i "%~1"=="selftest"         goto :take_selector
echo thread-safety-docker.bat: unknown option '%~1' (try --help) 1>&2
exit /b 2
:take_selector
rem Refused rather than last-one-wins, as in the .sh twin: the checker takes
rem ONE, so silently dropping the first of two would run something other than
rem what was asked for.
if not "%SELECTOR%"=="" (
  echo thread-safety-docker.bat: one selector at a time ^(got '%SELECTOR%' and '%~1'^) 1>&2
  exit /b 2
)
set "SELECTOR=%~1"
:next_arg
shift
goto :parse_args
:args_done

where docker >nul 2>nul
if errorlevel 1 (
  echo thread-safety-docker.bat: docker not found on PATH. 1>&2
  echo Install Docker Desktop and make sure it is running. 1>&2
  echo. 1>&2
  echo If this Windows is itself a VIRTUAL MACHINE, Docker Desktop may not 1>&2
  echo be installable at all ^(it needs nested virtualisation^). Run the 1>&2
  echo checks from the HOST OS instead - scripts/thread-safety-docker.sh on 1>&2
  echo a Mac, or scripts/lint/check_thread_safety_all.py on Linux, where no 1>&2
  echo container is needed at all. 1>&2
  exit /b 2
)

rem Linux-container mode is not the default everywhere, and the failure without
rem this check is an obscure manifest error rather than a useful sentence.
set "DOCKER_OS="
for /f "tokens=*" %%A in ('docker info --format "{{.OSType}}" 2^>nul') do set "DOCKER_OS=%%A"
if not "%DOCKER_OS%"=="linux" (
  echo thread-safety-docker.bat: Docker is not in Linux-container mode 1>&2
  if not "%DOCKER_OS%"=="" echo   docker info reports OSType=%DOCKER_OS% 1>&2
  if "%DOCKER_OS%"=="" echo   could not read 'docker info' - is Docker Desktop running? 1>&2
  echo   The CI image is ubuntu:24.04. Switch Docker Desktop to Linux 1>&2
  echo   containers ^(tray icon -^> "Switch to Linux containers"^). 1>&2
  exit /b 2
)

if "%REBUILD%"=="1" goto :build_image
call docker image inspect "%IMAGE%" >nul 2>nul
if errorlevel 1 goto :build_image
goto :image_ready

:build_image
echo ==^> building image '%IMAGE%'
call docker build %PLATFORM_ARGS% -t "%IMAGE%" -f "%CD%\docker\Dockerfile" "%CD%\docker"
rem 2, NOT docker's 1: an image that will not build is "the checker could not
rem run", and 1 is this script's own word for "the tree has findings".
if errorlevel 1 exit /b 2

:image_ready
rem %CD% is a Windows path; Docker Desktop translates it. The exit code is the
rem checker's own - passed straight out, never rewritten to 1. python3 names the
rem interpreter for the CR reason in the header.
call docker run --rm %PLATFORM_ARGS% ^
  -v "%CD%:/work" ^
  -w /work ^
  "%IMAGE%" ^
  python3 "%CHECKER%" %SELECTOR%
exit /b %ERRORLEVEL%

:show_help
rem Self-contained echo block: extracting the header with findstr/for-f is
rem flaky across cmd implementations.
echo thread-safety-docker.bat - run the thread-safety checks in the local-CI
echo image, from Windows. The host half of thread-safety-docker.sh, ported;
echo what runs inside is scripts/lint/check_thread_safety_all.py, the one
echo command the lint job runs.
echo.
echo Needs Docker Desktop in LINUX-container mode. For the Windows (MSVC) legs
echo run scripts\ci-windows.bat instead - a different job set, not an
echo alternative. Nothing else needs installing on the host.
echo.
echo Usage:    scripts\thread-safety-docker.bat [options] [units^|engine^|selftest]
echo           (no selector: all three, cheapest first, stopping at the first
echo           failure)
echo Options:  --rebuild-image  rebuild the image (after editing the Dockerfile)
echo           --amd64          run as linux/amd64 (what the hosted lint job is)
echo           -h, --help       show this help
echo.
echo Exit status: 0 clean, 1 the tree has findings, 2 the checker could not run.
exit /b 0
