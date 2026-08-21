@echo off
rem sanitise-linux-docker.bat - run the SANITISER leg in a Docker container,
rem from a WINDOWS host.
rem
rem The Windows-hosted twin of scripts/sanitiser/sanitise-linux.sh --docker:
rem same image, same container, same job. Only the HOST half is ported. The
rem job body is already bash running inside Ubuntu, so this script builds the
rem image and then runs sanitise-linux.sh INSIDE the container - the job lives
rem in ONE file, which is the point rather than a shortcut (CLAUDE.md, "CI is
rem one definition").
rem
rem THIS RUNS A LINUX JOB ON A WINDOWS BOX, and there is no Windows sanitiser
rem job for it to be an alternative to. There is deliberately no native one
rem either: MSVC has AddressSanitizer but no UBSan at all - and no
rem ThreadSanitizer whatsoever - so a native Windows "asan-ubsan" would be half
rem the check wearing the whole name and a native "tsan" could not exist at all.
rem The root CMakeLists refuses both options under MSVC and says so.
rem
rem Requires Docker Desktop in LINUX-container mode (its default). Windows
rem containers cannot serve here: the image is ubuntu:24.04.
rem
rem Jobs (default: both):
rem     asan-ubsan   Debug + NSE_BUILD_APP=OFF, -fsanitize=address,undefined
rem                  with -fno-sanitize-recover=undefined, over the whole ctest
rem                  suite and then nse_cli against the reference scenario.
rem     tsan         Debug + NSE_BUILD_APP=OFF, -fsanitize=thread, over the
rem                  THREADED cases alone and then a short threaded nse_cli run.
rem                  A SEPARATE BUILD: TSan and ASan claim the same shadow
rem                  memory, so the two jobs have two build directories and the
rem                  root CMakeLists refuses the pair of options outright.
rem
rem THIS IS THE SLOW LEG. asan-ubsan is ~17 minutes on 10 recent cores and ~50 on
rem 4, against ~2 for the whole ci-linux-docker.bat gate, and a bind mount from
rem an NTFS path into the WSL2 backend is slower still; tsan adds about five
rem minutes on the 4-core box (its own build, 16 cases, one short CLI run).
rem Measure the first run
rem before concluding
rem something has hung. That cost is exactly why the sanitiser leg is separate
rem from ci.yml and the ci-* runners rather than a sixth job in them.
rem
rem Nothing needs installing on the Windows host - no compiler, no sanitiser
rem runtime, no Python. The image carries clang and its sanitiser runtimes;
rem this leg is a clang build on every host (see sanitise-linux.sh's header).
rem
rem Usage:
rem     scripts\sanitiser\sanitise-linux-docker.bat [options] [job ...]
rem Jobs:     asan-ubsan       (aliases: asan  sanitise)
rem           tsan             (alias: threads)
rem Options:  --rebuild-image  rebuild the local-CI image (after editing
rem                            docker/Dockerfile)
rem           -c, --clean      delete the container build dir first (fresh
rem                            configure + re-fetch of the pinned deps)
rem           -h, --help       show this help
rem
rem The option set is sanitise-linux.sh's minus --docker, which is implicit
rem here. Neither front end offers --amd64: under emulation this leg would run
rem for hours rather than tens of minutes, and the two front ends of one leg are
rem kept to one option set on purpose.
rem
rem Exit status is the job's status, matching a red CI.
rem
rem The container build dir (build-ci\sanitise-docker) is bind-mounted back to
rem the host, so it persists between runs and only the first run fetches deps.
rem It is a LINUX object tree, and a SANITISED one: never point a native
rem Windows build at it, and never link its objects into an ordinary build.
rem It is deliberately NOT the same directory the native path uses - a CMake
rem cache holds absolute paths and an absolute compiler.
rem
rem Portability notes are ci-linux-docker.bat's, for the same reasons:
rem   * every tool runs via `call`, so a docker that resolves to a .bat/.cmd
rem     shim returns instead of chaining;
rem   * errors are checked with `if errorlevel 1`, not `||`;
rem   * the argument loop is a plain goto loop, not a parenthesized for-body;
rem   * the file is CRLF (enforced by .gitattributes) - cmd misparses goto
rem     labels in LF-only batch files. The shell script it mounts is pinned to
rem     LF by the same file. That pin predates sanitise-linux.sh, so unlike the
rem     older scripts it CANNOT be carrying legacy CRLF from a clone made
rem     before the rule: a git attribute applies when a file is checked out,
rem     and this one has never been checked out without it. Hence no CRLF
rem     guard here. If it ever does bite, the symptom is
rem     "/usr/bin/env: 'bash\r': No such file or directory" and the remedy is
rem     `Remove-Item -Recurse scripts\*.sh; git checkout -- scripts`.

setlocal

cd /d "%~dp0..\.."

rem Deliberately the SAME image ci-linux-docker.bat builds, from the same
rem docker/Dockerfile: this leg needs nothing that image does not already
rem carry, so a second image would be a second gigabyte to keep in step.
set "IMAGE=nse-ci-linux-docker"

set "JOBS="
set "CLEAN=0"
set "REBUILD=0"

:parse_args
if "%~1"=="" goto :args_done
if /i "%~1"=="--rebuild-image"  (set "REBUILD=1" & goto :next_arg)
if /i "%~1"=="--clean"          (set "CLEAN=1" & goto :next_arg)
if /i "%~1"=="-c"               (set "CLEAN=1" & goto :next_arg)
if /i "%~1"=="--help"           goto :show_help
if /i "%~1"=="-h"               goto :show_help
if /i "%~1"=="asan-ubsan"       (set "JOBS=%JOBS% asan-ubsan" & goto :next_arg)
if /i "%~1"=="asan"             (set "JOBS=%JOBS% asan-ubsan" & goto :next_arg)
if /i "%~1"=="sanitise"         (set "JOBS=%JOBS% asan-ubsan" & goto :next_arg)
if /i "%~1"=="tsan"             (set "JOBS=%JOBS% tsan" & goto :next_arg)
if /i "%~1"=="threads"          (set "JOBS=%JOBS% tsan" & goto :next_arg)
echo sanitise-linux-docker.bat: unknown option/job '%~1' (try --help) 1>&2
exit /b 2
:next_arg
shift
goto :parse_args
:args_done

rem The DEFAULT job list - every job in sanitisers.yml. The `ci parity` ctest
rem case reads this one line out of this file and requires it to match that
rem workflow's Linux jobs, so it is spelled the way that check parses: a single
rem assignment of JOBS to a literal, lowercase list. The accumulator lines
rem above open with %JOBS%, which is what keeps them from looking like a second
rem default - the check refuses a file with two rather than guessing.
if "%JOBS%"=="" set "JOBS=asan-ubsan tsan"

where docker >nul 2>nul
if errorlevel 1 (
  echo sanitise-linux-docker.bat: docker not found on PATH. 1>&2
  echo Install Docker Desktop and make sure it is running. 1>&2
  echo. 1>&2
  echo If this Windows is itself a VIRTUAL MACHINE, Docker Desktop may not 1>&2
  echo be installable at all: it needs WSL2 or Hyper-V, which need hardware 1>&2
  echo virtualisation inside the guest ^(nested virtualisation^), and not 1>&2
  echo every hypervisor offers it. Run the leg from the HOST OS instead - 1>&2
  echo scripts/sanitiser/sanitise-linux.sh, natively on Linux or with 1>&2
  echo --docker from a Mac. It is the same job in the same image, and this 1>&2
  echo script adds nothing to it but a front end. 1>&2
  exit /b 1
)

rem Linux-container mode is not the default everywhere and the failure without
rem this check is an obscure manifest error rather than a useful sentence.
set "DOCKER_OS="
for /f "tokens=*" %%A in ('docker info --format "{{.OSType}}" 2^>nul') do set "DOCKER_OS=%%A"
if not "%DOCKER_OS%"=="linux" (
  echo sanitise-linux-docker.bat: Docker is not in Linux-container mode 1>&2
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
call docker build -t "%IMAGE%" -f "%CD%\docker\Dockerfile" "%CD%\docker"
if errorlevel 1 exit /b 1

:image_ready
rem --clean is passed THROUGH to the script as an argument, because that is how
rem sanitise-linux.sh takes it - unlike ci-linux-docker.sh, which reads a CLEAN
rem environment variable. Two runners, two conventions; each front end matches
rem the script it actually invokes.
set "PASS_ARGS=%JOBS%"
if "%CLEAN%"=="1" set "PASS_ARGS=--clean %JOBS%"

echo ==^> running in container: %JOBS%
echo ==^> the slow leg - ~17 min on 10 recent cores, ~50 on 4, more over a mount
rem SYS_PTRACE: LeakSanitizer stops the process and walks its threads through
rem ptrace at exit. Docker's default seccomp profile allows that on current
rem versions; this makes the leak check not depend on the host's Docker being
rem current, because a leak check that silently cannot run is worse than one
rem that fails. NSE_SANITISE_IN_CONTAINER picks the container-only build dir.
rem %CD% is a Windows path; Docker Desktop translates it.
call docker run --rm ^
  --cap-add=SYS_PTRACE ^
  -v "%CD%:/work" ^
  -w /work ^
  -e NSE_SANITISE_IN_CONTAINER=1 ^
  "%IMAGE%" ^
  bash scripts/sanitiser/sanitise-linux.sh %PASS_ARGS%
if errorlevel 1 exit /b 1
exit /b 0

:show_help
rem Self-contained echo block: extracting the header with findstr/for-f is
rem flaky across cmd implementations.
echo sanitise-linux-docker.bat - run the sanitiser leg in a Docker container,
echo from Windows. The host half of sanitise-linux.sh, ported; the job itself
echo still runs from that one file, inside the container.
echo.
echo Needs Docker Desktop in LINUX-container mode. Nothing else has to be
echo installed on the host - the image carries the toolchain and the sanitiser
echo runtimes. There is no native Windows sanitiser leg: MSVC has ASan but no
echo UBSan, so it could not be the same check.
echo.
echo Usage:    scripts\sanitiser\sanitise-linux-docker.bat [options] [job ...]
echo Jobs:     asan-ubsan  tsan (both by default; aliases: asan, sanitise,
echo                            threads)
echo Options:  --rebuild-image  rebuild the image (after editing the Dockerfile)
echo           -c, --clean      fresh configure + re-fetch of the pinned deps
echo           -h, --help       show this help
echo.
echo THE SLOW LEG: ~17 min on 10 recent cores, ~50 on 4; longer over a bind
echo mount. Measure
echo the first run before concluding it has hung.
echo.
echo Build dirs: build-ci\sanitise-docker and build-ci\tsan-docker. LINUX and
echo SANITISED object trees living in your Windows checkout - never point a
echo native build at either.
exit /b 0
