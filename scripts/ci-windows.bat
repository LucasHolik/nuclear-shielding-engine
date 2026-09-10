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
rem     engine-headless  NSE_BUILD_APP=OFF (Dependency-Inversion enforcement),
rem                      plus the cross-thread-count CSV comparison (~16 s)
rem     debug-build      Debug + /WX (per-history energy-conservation audit)
rem There is no app-smoke job here (CI does not run one on Windows either);
rem on a desktop you can smoke it by hand, in the scripted form the Linux and
rem macOS jobs run (Phase 9 G5-D8 - a real run, then a coverage line per panel,
rem and since G5f-D1 exit 1 naming any panel that never drew):
rem     build-ci\win\app\Release\nse_app.exe --frames 200 --scenario examples\cask.nse --autorun 200
rem
rem Build dirs (build-ci\win*) match the gitignored build*/ pattern and are
rem separate from any dev tree.
rem
rem Usage:
rem     scripts\ci-windows.bat [options] [job ...]
rem Jobs:     build-test  engine-headless  debug-build   (aliases: test, headless, debug)
rem Options:  --clean     delete the ci build dirs first (fresh configure + re-fetch)
rem           --help      show this help
rem
rem Exit status is the first failing job's status (fail-fast), matching a red CI.
rem
rem Portability notes (hard-won; change with care):
rem   * every tool runs via `call`, so a cmake/ctest that resolves to a
rem     .bat/.cmd shim (scoop, choco, conda) returns instead of chaining;
rem   * errors are checked with `if errorlevel 1`, not `||` (misfires after
rem     `call` on some cmd implementations);
rem   * the job loop is a plain goto loop - breaking out of a parenthesized
rem     for-body is quirky across cmd implementations;
rem   * the file is CRLF (enforced by .gitattributes) - cmd misparses goto
rem     labels in LF-only batch files.

setlocal
cd /d "%~dp0.."

set "DIR_MAIN=build-ci\win"
set "DIR_HEADLESS=build-ci\win-headless"
set "N=%NUMBER_OF_PROCESSORS%"

rem NO -DCMAKE_BUILD_TYPE ANYWHERE BELOW, and that is a deliberate
rem divergence from ci.yml's command line rather than an omission. Under the
rem Visual Studio generator the configuration comes from `--build --config`
rem and `ctest -C`; the configure-time variable is read by nobody, so every
rem configure printed "Manually-specified variables were not used by the
rem project: CMAKE_BUILD_TYPE" for no gain. ci.yml still passes it and is
rem still right to: one command line there serves ubuntu, macos and windows,
rem and the two that need it outnumber the one that does not. This file has
rem no such excuse - it is Windows-only, and it already assumes multi-config
rem throughout (Release-nested binary paths, one tree shared by Debug and
rem Release), so the variable could only ever be inert here. Do not "restore
rem parity" by adding it back: the jobs are the parity unit, not the
rem characters, and nothing about what gets built differs.

set "JOBS="
set "CLEAN=0"

:parse_args
if "%~1"=="" goto :args_done
if /i "%~1"=="--clean"          (set "CLEAN=1" & goto :next_arg)
if /i "%~1"=="-c"               (set "CLEAN=1" & goto :next_arg)
if /i "%~1"=="--help"           goto :show_help
if /i "%~1"=="-h"               goto :show_help
if /i "%~1"=="build-test"       (set "JOBS=%JOBS% build-test" & goto :next_arg)
if /i "%~1"=="test"             (set "JOBS=%JOBS% build-test" & goto :next_arg)
if /i "%~1"=="engine-headless"  (set "JOBS=%JOBS% engine-headless" & goto :next_arg)
if /i "%~1"=="headless"         (set "JOBS=%JOBS% engine-headless" & goto :next_arg)
if /i "%~1"=="debug-build"      (set "JOBS=%JOBS% debug-build" & goto :next_arg)
if /i "%~1"=="debug"            (set "JOBS=%JOBS% debug-build" & goto :next_arg)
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

:next_job
if "%JOBS%"=="" goto :all_passed
for /f "tokens=1,* delims= " %%A in ("%JOBS%") do (
  set "CURRENT=%%A"
  set "JOBS=%%B"
)
call :run_job %CURRENT%
if errorlevel 1 exit /b 1
goto :next_job

:all_passed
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
call cmake -B "%DIR_MAIN%" -DNSE_WERROR=ON
if errorlevel 1 exit /b 1
call cmake --build "%DIR_MAIN%" --config Release --parallel %N%
if errorlevel 1 exit /b 1
call ctest --test-dir "%DIR_MAIN%" -C Release --output-on-failure --parallel %N%
if errorlevel 1 exit /b 1
call :cli_checks "%DIR_MAIN%"
if errorlevel 1 exit /b 1
exit /b 0

:job_engine_headless
echo ::: engine-headless (NSE_BUILD_APP=OFF - GUI deps never fetched) :::
call cmake -B "%DIR_HEADLESS%" -DNSE_BUILD_APP=OFF -DNSE_WERROR=ON
if errorlevel 1 exit /b 1
call cmake --build "%DIR_HEADLESS%" --config Release --parallel %N%
if errorlevel 1 exit /b 1
call ctest --test-dir "%DIR_HEADLESS%" -C Release --output-on-failure --parallel %N%
if errorlevel 1 exit /b 1
call :cli_checks "%DIR_HEADLESS%"
if errorlevel 1 exit /b 1
call :cross_thread_csv "%DIR_HEADLESS%"
if errorlevel 1 exit /b 1
exit /b 0

:job_debug_build
echo ::: debug-build (Debug, /WX - energy-conservation assertion) :::
rem Multi-config generator: Debug shares the build-test tree, no reconfigure.
call cmake -B "%DIR_MAIN%" -DNSE_WERROR=ON
if errorlevel 1 exit /b 1
call cmake --build "%DIR_MAIN%" --config Debug --parallel %N%
if errorlevel 1 exit /b 1
call ctest --test-dir "%DIR_MAIN%" -C Debug --output-on-failure --parallel %N%
if errorlevel 1 exit /b 1
exit /b 0

:cli_checks
rem nse_cli against the committed reference scenario (Phase 9 G1-D10):
rem validate, print-idempotence (byte for byte - this is where an accidental
rem locale or CRLF dependence surfaces first, which is exactly why it runs on
rem Windows), and a short real run. Called from BOTH build-test and
rem engine-headless, matching ci.yml: build-test is the windows-latest leg,
rem and reproducing that leg locally means reproducing its CLI step too.
rem %~1 is the build tree; the Visual Studio generator nests the binary under
rem the configuration directory.
echo ::: nse_cli (examples/cask.nse) :::
call "%~1\cli\Release\nse_cli.exe" validate examples\cask.nse
if errorlevel 1 exit /b 1
call "%~1\cli\Release\nse_cli.exe" print examples\cask.nse > "%TEMP%\nse_cask_print.nse"
if errorlevel 1 exit /b 1
rem fc /b compares bytes, so a stray CR fails here rather than silently passing.
call fc /b "%TEMP%\nse_cask_print.nse" examples\cask.nse > nul
if errorlevel 1 (echo nse_cli print is not byte-identical to examples\cask.nse & exit /b 1)
call "%~1\cli\Release\nse_cli.exe" run examples\cask.nse --histories 20 --quiet > nul
if errorlevel 1 exit /b 1
exit /b 0

:cross_thread_csv
rem V-P9a AT THE PROCESS LEVEL (Phase 9 G2-D13): the committed scenario run at
rem --threads 1 and --threads 4, everything else identical, must emit
rem byte-identical CSVs.
rem
rem The arms, the comparison set, the exclusions and the "not empty, not all
rem zeros" assertions are in check_cross_thread_csv.cmake, once, for the five
rem files this step exists in - and here that also spares this file a second
rem implementation in cmd. `fc /b` compares two files; the script compares
rem three pairs and then asks whether any of them carries a score, which is
rem findstr's regex against a 17-significant-figure float column. cmake -P is
rem the one interpreter every runner in this leg already has.
echo ::: cross-thread-count CSV comparison (--threads 1 vs 4) :::
call cmake -DNSE_CLI="%~1\cli\Release\nse_cli.exe" -DNSE_CASK=examples\cask.nse -DWORKDIR="%~1\cross-thread-csv" -P scripts\check_cross_thread_csv.cmake
if errorlevel 1 exit /b 1
exit /b 0

:show_help
rem Self-contained echo block: extracting the header with findstr/for-f is
rem flaky across cmd implementations.
echo ci-windows.bat - run the CI jobs natively on Windows (MSVC).
echo.
echo Runs the windows-latest CI leg (build-test: Release + /WX) plus the
echo Debug and engine-headless jobs, via the Visual Studio multi-config
echo generator. Requires MSVC ("Desktop development with C++") and CMake on
echo PATH. Windows containers need a Windows host, so no Docker here.
echo.
echo Usage:    scripts\ci-windows.bat [options] [job ...]
echo Jobs:     build-test  engine-headless  debug-build   (default: all three)
echo Aliases:  test        headless         debug
echo Options:  --clean     delete the ci build dirs first (fresh configure)
echo           --help      show this help
echo.
echo Build dirs: build-ci\win, build-ci\win-headless. App smoke by hand (exit 1
echo names any panel that never drew):
echo     build-ci\win\app\Release\nse_app.exe --frames 200 --scenario examples\cask.nse --autorun 200
exit /b 0
