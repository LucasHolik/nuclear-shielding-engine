@echo off
rem ci-windows.bat - run the CI jobs natively on Windows (MSVC).
rem
rem The Windows leg cannot run in Docker from a Mac or Linux machine:
rem Windows containers require a WINDOWS host (Docker Desktop on macOS runs
rem a Linux VM), and even on one, MSVC build containers are heavyweight and
rem GL support inside them is poor. So run this ON a Windows machine with
rem Visual Studio (MSVC, "Desktop development with C++") and CMake on PATH.
rem It reproduces the windows-latest CI leg (build-test: Release + /WX)
rem plus the Debug and engine-headless jobs, using the Visual Studio
rem multi-config generator (Release and Debug share one build tree).
rem
rem Jobs (default: all three):
rem     build-test       Release + /WX, engine + app + tests  (the Windows CI leg)
rem     engine-headless  NSE_BUILD_APP=OFF (Dependency-Inversion enforcement)
rem     debug-build      Debug + /WX (per-history energy-conservation audit)
rem There is no app-smoke job here (CI does not run one on Windows either);
rem on a desktop you can smoke it by hand:
rem     build-ci-win\app\Release\nse_app.exe --frames 60
rem
rem Build dirs (build-ci-win*) match the gitignored build*/ pattern and are
rem separate from any dev tree.
rem
rem Usage:
rem     scripts\ci-windows.bat [options] [job ...]
rem Jobs:     build-test  engine-headless  debug-build   (aliases: test, headless, debug)
rem Options:  --clean     delete the ci build dirs first (fresh configure + re-fetch)
rem           --help      show this help
rem
rem Exit status is the first failing job's status (fail-fast), matching a red CI.

setlocal
cd /d "%~dp0.."

set "DIR_MAIN=build-ci-win"
set "DIR_HEADLESS=build-ci-win-headless"
set "N=%NUMBER_OF_PROCESSORS%"

set "JOBS="
set "CLEAN=0"

:parse_args
if "%~1"=="" goto :args_done
if /i "%~1"=="--clean"          set "CLEAN=1" & goto :next_arg
if /i "%~1"=="-c"               set "CLEAN=1" & goto :next_arg
if /i "%~1"=="--help"           goto :show_help
if /i "%~1"=="-h"               goto :show_help
if /i "%~1"=="build-test"       set "JOBS=%JOBS% build-test" & goto :next_arg
if /i "%~1"=="test"             set "JOBS=%JOBS% build-test" & goto :next_arg
if /i "%~1"=="engine-headless"  set "JOBS=%JOBS% engine-headless" & goto :next_arg
if /i "%~1"=="headless"         set "JOBS=%JOBS% engine-headless" & goto :next_arg
if /i "%~1"=="debug-build"      set "JOBS=%JOBS% debug-build" & goto :next_arg
if /i "%~1"=="debug"            set "JOBS=%JOBS% debug-build" & goto :next_arg
echo ci-windows.bat: unknown option/job '%~1' (try --help) 1>&2
exit /b 2
:next_arg
shift
goto :parse_args
:args_done

if "%JOBS%"=="" set "JOBS=build-test engine-headless debug-build"

if "%CLEAN%"=="1" (
  echo ==^> cleaning ci build dirs
  if exist "%DIR_MAIN%" rd /s /q "%DIR_MAIN%"
  if exist "%DIR_HEADLESS%" rd /s /q "%DIR_HEADLESS%"
)

for %%J in (%JOBS%) do (
  call :run_job %%J
  if errorlevel 1 exit /b 1
)
echo ==^> all selected jobs passed.
exit /b 0

:run_job
if "%~1"=="build-test"      goto :job_build_test
if "%~1"=="engine-headless" goto :job_engine_headless
if "%~1"=="debug-build"     goto :job_debug_build
echo ci-windows.bat: internal error: unknown job '%~1' 1>&2
exit /b 2

:job_build_test
echo ::: build-test (Release, /WX, engine+app+tests - the Windows CI leg) :::
cmake -B "%DIR_MAIN%" -DCMAKE_BUILD_TYPE=Release -DNSE_WERROR=ON || exit /b 1
cmake --build "%DIR_MAIN%" --config Release --parallel %N% || exit /b 1
ctest --test-dir "%DIR_MAIN%" -C Release --output-on-failure --parallel %N% || exit /b 1
exit /b 0

:job_engine_headless
echo ::: engine-headless (NSE_BUILD_APP=OFF - GUI deps never fetched) :::
cmake -B "%DIR_HEADLESS%" -DNSE_BUILD_APP=OFF -DCMAKE_BUILD_TYPE=Release -DNSE_WERROR=ON || exit /b 1
cmake --build "%DIR_HEADLESS%" --config Release --parallel %N% || exit /b 1
ctest --test-dir "%DIR_HEADLESS%" -C Release --output-on-failure --parallel %N% || exit /b 1
exit /b 0

:job_debug_build
echo ::: debug-build (Debug, /WX - energy-conservation assertion) :::
rem Multi-config generator: Debug shares the build-test tree, no reconfigure.
cmake -B "%DIR_MAIN%" -DCMAKE_BUILD_TYPE=Debug -DNSE_WERROR=ON || exit /b 1
cmake --build "%DIR_MAIN%" --config Debug --parallel %N% || exit /b 1
ctest --test-dir "%DIR_MAIN%" -C Debug --output-on-failure --parallel %N% || exit /b 1
exit /b 0

:show_help
rem Print the header comment block (lines starting with 'rem ').
for /f "usebackq delims=" %%L in (`findstr /b /c:"rem" "%~f0"`) do echo %%L
exit /b 0
