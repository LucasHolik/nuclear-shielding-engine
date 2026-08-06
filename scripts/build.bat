@echo off
rem build.bat - configure, build, and test the nuclear-shielding-engine on
rem WINDOWS, in one go. The Windows counterpart of scripts/build.sh, which is
rem bash and runs on Linux and macOS only.
rem
rem Mirrors the flow documented in README.md ("Build, test, run"):
rem     configure (CMake/FetchContent) -^> build (parallel) -^> ctest
rem
rem Requires MSVC ("Desktop development with C++") and cmake on PATH. Visual
rem Studio ships a cmake but puts it on PATH only inside a Developer Command
rem Prompt, so from an ordinary cmd or PowerShell either open that prompt or
rem install cmake separately (scoop/winget/choco, or `pip install cmake`).
rem
rem TWO THINGS DIFFER FROM build.sh, both because Visual Studio is a
rem MULTI-CONFIG generator:
rem   * ONE BUILD TREE, NOT TWO. build.sh uses build/ for Release and
rem     build-debug/ for Debug, because a single-config generator bakes the
rem     configuration into its cache and switching would reconfigure the whole
rem     tree. Visual Studio carries both configurations in one tree and picks
rem     between them at build and test time, so -d and -r share `build` here
rem     and neither invalidates the other.
rem   * NO -DCMAKE_BUILD_TYPE. It does nothing under this generator - the
rem     configuration comes from `--build --config` and `ctest -C` - and
rem     passing it makes every configure print "Manually-specified variables
rem     were not used by the project". ci.yml DOES pass it on Windows, and
rem     deliberately: one command line there serves all three OSes, and the
rem     two that need it outnumber the one that does not. A Windows-only
rem     script has no such excuse (docs/edge_cases.txt).
rem
rem Binaries nest under the configuration directory, e.g.
rem     build\app\Release\nse_app.exe        build\cli\Release\nse_cli.exe
rem
rem Usage:
rem     scripts\build.bat [options]
rem Options:
rem     -d, --debug        Debug build (assertions on, incl. the per-history
rem                        energy-conservation audit). Default is Release.
rem     -r, --release      Release build (default).
rem         --no-app       Engine + tests only; GUI deps are never fetched
rem                        (-DNSE_BUILD_APP=OFF). Faster, no network for
rem                        GLFW/ImGui.
rem         --no-tests     Skip building/running the Catch2 suite.
rem         --werror       Treat warnings as errors (matches CI: /WX).
rem     -c, --clean        Delete the build dir first (fresh configure).
rem     -j, --jobs N       Parallel job count (default: NUMBER_OF_PROCESSORS).
rem     -b, --build-dir D  Build directory (default: build).
rem         --run          Launch the GUI app after a successful build.
rem     -v, --verbose      Verbose compiler command lines.
rem     -h, --help         Show this help.
rem
rem Exit status is nonzero if any step (configure/build/test) fails.
rem
rem Portability notes are ci-windows.bat's, for the same reasons: every tool
rem runs via `call`; errors are checked with `if errorlevel 1`, not `||`; the
rem file is CRLF (enforced by .gitattributes).

setlocal

cd /d "%~dp0.."

set "CONFIG=Release"
set "BUILD_APP=ON"
set "BUILD_TESTS=ON"
set "WERROR=OFF"
set "CLEAN=0"
set "RUN_APP=0"
set "VERBOSE="
set "BUILD_DIR="
set "NJOBS="

:parse_args
if "%~1"=="" goto :args_done
if /i "%~1"=="-d"          (set "CONFIG=Debug" & goto :next_arg)
if /i "%~1"=="--debug"     (set "CONFIG=Debug" & goto :next_arg)
if /i "%~1"=="-r"          (set "CONFIG=Release" & goto :next_arg)
if /i "%~1"=="--release"   (set "CONFIG=Release" & goto :next_arg)
if /i "%~1"=="--no-app"    (set "BUILD_APP=OFF" & goto :next_arg)
if /i "%~1"=="--no-tests"  (set "BUILD_TESTS=OFF" & goto :next_arg)
if /i "%~1"=="--werror"    (set "WERROR=ON" & goto :next_arg)
if /i "%~1"=="-c"          (set "CLEAN=1" & goto :next_arg)
if /i "%~1"=="--clean"     (set "CLEAN=1" & goto :next_arg)
if /i "%~1"=="--run"       (set "RUN_APP=1" & goto :next_arg)
if /i "%~1"=="-v"          (set "VERBOSE=--verbose" & goto :next_arg)
if /i "%~1"=="--verbose"   (set "VERBOSE=--verbose" & goto :next_arg)
if /i "%~1"=="-j"          goto :opt_jobs
if /i "%~1"=="--jobs"      goto :opt_jobs
if /i "%~1"=="-b"          goto :opt_build_dir
if /i "%~1"=="--build-dir" goto :opt_build_dir
if /i "%~1"=="-h"          goto :show_help
if /i "%~1"=="--help"      goto :show_help
echo build.bat: unknown option '%~1' (try --help) 1>&2
exit /b 2

:opt_jobs
if "%~2"=="" (echo build.bat: --jobs needs a number 1>&2 & exit /b 2)
set "NJOBS=%~2"
goto :next_arg2

:opt_build_dir
if "%~2"=="" (echo build.bat: --build-dir needs a path 1>&2 & exit /b 2)
set "BUILD_DIR=%~2"
goto :next_arg2

:next_arg
shift
goto :parse_args
:next_arg2
shift
shift
goto :parse_args
:args_done

if "%BUILD_DIR%"=="" set "BUILD_DIR=build"
if "%NJOBS%"=="" set "NJOBS=%NUMBER_OF_PROCESSORS%"
if "%NJOBS%"=="" set "NJOBS=1"

rem --run implies the app is built.
if "%RUN_APP%"=="1" if "%BUILD_APP%"=="OFF" (
  echo build.bat: --run needs the app; ignoring --no-app 1>&2
  set "BUILD_APP=ON"
)

echo ==^> config=%CONFIG% app=%BUILD_APP% tests=%BUILD_TESTS% werror=%WERROR% jobs=%NJOBS% dir=%BUILD_DIR%

if "%CLEAN%"=="1" (
  echo ==^> cleaning %BUILD_DIR%
  if exist "%BUILD_DIR%" rd /s /q "%BUILD_DIR%"
)

rem First configure fetches the pinned deps (network); later runs are cached.
rem CMAKE_EXPORT_COMPILE_COMMANDS is passed for parity with build.sh; the
rem Visual Studio generator does not produce compile_commands.json, so it is
rem inert here and costs nothing.
echo ==^> configuring
call cmake -B "%BUILD_DIR%" ^
  -DNSE_BUILD_APP=%BUILD_APP% ^
  -DNSE_BUILD_TESTS=%BUILD_TESTS% ^
  -DNSE_WERROR=%WERROR% ^
  -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
if errorlevel 1 exit /b 1

echo ==^> building (-j %NJOBS%, %CONFIG%)
call cmake --build "%BUILD_DIR%" --config %CONFIG% --parallel %NJOBS% %VERBOSE%
if errorlevel 1 exit /b 1

if "%BUILD_TESTS%"=="ON" (
  echo ==^> testing
  call ctest --test-dir "%BUILD_DIR%" -C %CONFIG% --output-on-failure --parallel %NJOBS%
  if errorlevel 1 exit /b 1
) else (
  echo ==^> tests disabled ^(--no-tests^); skipping ctest
)

if "%RUN_APP%"=="1" (
  echo ==^> launching %BUILD_DIR%\app\%CONFIG%\nse_app.exe
  call "%BUILD_DIR%\app\%CONFIG%\nse_app.exe"
  if errorlevel 1 exit /b 1
)

echo ==^> done.
exit /b 0

:show_help
rem Self-contained echo block: extracting the header with findstr/for-f is
rem flaky across cmd implementations.
echo build.bat - configure, build and test on Windows (MSVC), in one go.
echo The Windows counterpart of scripts/build.sh, which is bash (Linux/macOS).
echo.
echo Needs MSVC ("Desktop development with C++") and cmake on PATH - either
echo open a Developer Command Prompt or install cmake separately.
echo.
echo Usage:    scripts\build.bat [options]
echo   -d, --debug        Debug (assertions on, incl. the energy audit)
echo   -r, --release      Release (default)
echo       --no-app       Engine + tests only; GUI deps never fetched
echo       --no-tests     Skip building/running the Catch2 suite
echo       --werror       Warnings as errors (/WX), as CI runs
echo   -c, --clean        Delete the build dir first
echo   -j, --jobs N       Parallel jobs (default: NUMBER_OF_PROCESSORS)
echo   -b, --build-dir D  Build directory (default: build)
echo       --run          Launch the GUI app after a successful build
echo   -v, --verbose      Verbose compiler command lines
echo   -h, --help         Show this help
echo.
echo Visual Studio is multi-config: Debug and Release SHARE one build tree
echo here (unlike build.sh, which uses build/ and build-debug/), and the
echo binaries nest under the configuration, e.g.
echo     build\app\Release\nse_app.exe
exit /b 0
