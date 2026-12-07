@echo off
rem build_and_test.bat - configure, build, and test the nuclear-shielding-engine
rem on WINDOWS. The Windows counterpart of scripts/build_and_test.sh, which is
rem bash and runs on Linux and macOS only.
rem
rem Runs:
rem     configure + build (via scripts\build.bat) -^> ctest
rem
rem Requires MSVC ("Desktop development with C++") and cmake on PATH.
rem
rem Usage:
rem     scripts\build_and_test.bat [options]
rem Options:
rem     -d, --debug        Debug build (assertions on, incl. the per-history
rem                        energy-conservation audit). Default is Release.
rem     -r, --release      Release build (default).
rem         --no-app       Engine + tests only; GUI deps are never fetched
rem                        (-DNSE_BUILD_APP=OFF). Faster, no network for
rem                        GLFW/ImGui.
rem         --no-tests     Skip building and running the Catch2 test suite.
rem         --werror       Treat warnings as errors (matches CI: /WX).
rem     -c, --clean        Delete the build dir first (fresh configure).
rem     -j, --jobs N       Parallel job count (default: NUMBER_OF_PROCESSORS).
rem     -b, --build-dir D  Build directory (default: build).
rem         --run          Launch the GUI app after tests pass.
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
echo build_and_test.bat: unknown option '%~1' (try --help) 1>&2
exit /b 2

:opt_jobs
if "%~2"=="" (echo build_and_test.bat: --jobs needs a number 1>&2 & exit /b 2)
set "NJOBS=%~2"
goto :next_arg2

:opt_build_dir
if "%~2"=="" (echo build_and_test.bat: --build-dir needs a path 1>&2 & exit /b 2)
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
  echo build_and_test.bat: --run needs the app; ignoring --no-app 1>&2
  set "BUILD_APP=ON"
)

set "CFG_FLAG=-r"
if /i "%CONFIG%"=="Debug" set "CFG_FLAG=-d"
set "APP_FLAG="
if "%BUILD_APP%"=="OFF" set "APP_FLAG=--no-app"
set "TESTS_FLAG="
if "%BUILD_TESTS%"=="OFF" set "TESTS_FLAG=--no-tests"
set "WERROR_FLAG="
if "%WERROR%"=="ON" set "WERROR_FLAG=--werror"
set "CLEAN_FLAG="
if "%CLEAN%"=="1" set "CLEAN_FLAG=-c"

call "%~dp0build.bat" %CFG_FLAG% %APP_FLAG% %TESTS_FLAG% %WERROR_FLAG% %CLEAN_FLAG% %VERBOSE% -j "%NJOBS%" -b "%BUILD_DIR%"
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
echo build_and_test.bat - configure, build and test on Windows (MSVC), in one go.
echo The Windows counterpart of scripts/build_and_test.sh, which is bash (Linux/macOS).
echo.
echo Needs MSVC ("Desktop development with C++") and cmake on PATH - either
echo open a Developer Command Prompt or install cmake separately.
echo.
echo Usage:    scripts\build_and_test.bat [options]
echo   -d, --debug        Debug (assertions on, incl. the energy audit)
echo   -r, --release      Release (default)
echo       --no-app       Engine + tests only; GUI deps never fetched
echo       --no-tests     Skip building and running the Catch2 test suite
echo       --werror       Warnings as errors (/WX), as CI runs
echo   -c, --clean        Delete the build dir first
echo   -j, --jobs N       Parallel jobs (default: NUMBER_OF_PROCESSORS)
echo   -b, --build-dir D  Build directory (default: build)
echo       --run          Launch the GUI app after tests pass
echo   -v, --verbose      Verbose compiler command lines
echo   -h, --help         Show this help
echo.
echo Visual Studio is multi-config: Debug and Release SHARE one build tree
echo here (unlike build_and_test.sh, which uses build/ and build-debug/), and
echo the binaries nest under the configuration, e.g.
echo     build\app\Release\nse_app.exe
exit /b 0
