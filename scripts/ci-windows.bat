@echo off
rem ci-windows.bat - run the CI jobs natively on Windows (MSVC).
rem
rem The Windows leg cannot run in Docker from a Mac or Linux machine:
rem Windows containers require a WINDOWS host (Docker Desktop on macOS runs
rem a Linux VM), and even on one, MSVC build containers are heavyweight and
rem GL support inside them is poor. So run this ON a Windows machine. The three
rem C++ jobs need Visual Studio (MSVC, "Desktop development with C++") and
rem CMake on PATH; the pipeline job needs neither, and needs a Python in range
rem instead (below). It reproduces the windows-latest CI leg (build-test:
rem Release + /WX) plus the Debug, engine-headless and pipeline jobs, using the
rem Visual Studio multi-config generator (Release and Debug share one tree).
rem
rem Jobs (default: all four):
rem     build-test       Release + /WX, engine + app + tests  (the Windows CI leg)
rem     engine-headless  NSE_BUILD_APP=OFF (Dependency-Inversion enforcement),
rem                      plus the cross-thread-count CSV comparison (~16 s)
rem     debug-build      Debug + /WX (per-history energy-conservation audit)
rem     pipeline         the offline data pipeline's own pytest suite, against
rem                      the nuclear-data binaries (~13 s without the raw data;
rem                      a few minutes more with it, when the rebuild cases
rem                      run)
rem
rem All jobs require data\processed\*.bin fetched from GitHub Releases once after
rem cloning via `python scripts\fetch_data.py`.
rem
rem pipeline runs the suite NATIVELY - against the Windows C runtime's log and
rem the Windows code page, which is what the Linux container cannot stand in
rem for (Phase 10 P3-D3 was a cp1252 defect invisible on Linux and macOS). It
rem needs Python 3.12 - the ONE version the package declares (Phase 10
rem P4-D1) - with the package's whole dependency set installed, openmc
rem included: since Phase 10 P4a that installs on native Windows with NO
rem compiler (openmc 0.15.3 is pure Python; future_work.txt FW-1 Part A). pip
rem builds openmc from a git tag, so `git` must be on PATH. From the repo root,
rem in an Anaconda Prompt:
rem     conda create -n nse python=3.12
rem     conda activate nse
rem     pip install -e "tools/data_pipeline[test]"
rem     scripts\ci-windows.bat pipeline
rem While the env is active the job runs its python.exe; otherwise set
rem PYTHON=<path> (relative to the repo root).
rem A bare `python` may be the Microsoft Store alias, which runs nothing and
rem exits 9009; the job says so rather than failing obscurely.
rem WINDOWS ON ARM: the env's Python must be NATIVE arm64 - since Phase 10 P4b
rem every dependency has a win_arm64 wheel, so the job tests the arm64 C
rem runtime. The wrapper's first line prints the machine (ARM64, or AMD64 if an
rem emulated x64 Python was picked up by mistake), so the log says which ran.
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
rem Jobs:     build-test  engine-headless  debug-build  pipeline
rem           (aliases: test, headless, debug, pytest)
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
if /i "%~1"=="pipeline"         (set "JOBS=%JOBS% pipeline" & goto :next_arg)
if /i "%~1"=="pytest"           (set "JOBS=%JOBS% pipeline" & goto :next_arg)
echo ci-windows.bat: unknown option/job '%~1' (try --help) 1>&2
exit /b 2
:next_arg
shift
goto :parse_args
:args_done

if "%JOBS%"=="" set "JOBS=build-test engine-headless debug-build pipeline"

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
if "%~1"=="pipeline"        goto :job_pipeline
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

:job_pipeline
echo ::: pipeline (the offline data pipeline's own pytest suite) :::
rem Phase 0 is a PROJECT GATE (CLAUDE.md), and since Phase 10 P3 its suite is
rem a job on this OS too. THE BODY IS ONE CALL: how many cases must pass and
rem which skips are legitimate are the SUITE's assertions (conftest.py), and
rem the interpreter range, the pins, PYTHONPATH (whose separator differs
rem here) and the one line saying what ran are
rem tools\data_pipeline\tests\run_suite.py's - shared with ci.yml and every
rem other runner, because `ci parity` compares job NAMES and five copies of
rem those checks could drift apart in green. What is this file's own: which
rem interpreter, and the Store-alias check.
rem
rem WRITTEN IN GOTO STYLE, NO PARENTHESISED BLOCK, for the portability notes'
rem reason plus one: %PYTHON% is expanded when a block is PARSED, so a path
rem under "C:\Program Files (x86)\" would close the block at its own ")".
rem An ACTIVE conda env's own python.exe when PYTHON is unset, not whatever
rem `python` comes first on PATH (on a Mac, Homebrew's python3 was found ahead
rem of the active env's). One line each, no block: CONDA_PREFIX may contain ")".
rem An ACTIVATED venv's python.exe likewise. WITH BOTH ACTIVE, the one
rem activated LAST wins, and that is plain `python`: activating either puts
rem its python.exe at the front of PATH. Neither order is safe as a fixed
rem rule: an Anaconda Prompt activates `base`, so a venv on top of it is the
rem user's choice, and an editor that auto-activates a repo .venv in every
rem terminal (VS Code does) puts a `conda activate nse` on top of a venv the
rem user never chose.
if not defined PYTHON if defined VIRTUAL_ENV if defined CONDA_PREFIX set "PYTHON=python"
if not defined PYTHON if defined VIRTUAL_ENV set "PYTHON=%VIRTUAL_ENV%\Scripts\python.exe"
if not defined PYTHON if defined CONDA_PREFIX set "PYTHON=%CONDA_PREFIX%\python.exe"
if not defined PYTHON set "PYTHON=python"
call "%PYTHON%" -c "import sys" > nul 2>&1
if errorlevel 1 goto :pipeline_no_python
call "%PYTHON%" tools\data_pipeline\tests\run_suite.py
if errorlevel 1 exit /b 1
exit /b 0

:pipeline_no_python
rem ANY failure of a bare `import sys` lands here, not only 9009: that is cmd's
rem "not recognised" AND the Microsoft Store alias's exit (the WindowsApps
rem python.exe stub that stands in for a Python not installed), but whether a
rem `call` hands 9009 through unchanged is cmd-version lore, and an interpreter
rem that cannot import sys is not one to run the suite under either way.
set "RC=%ERRORLEVEL%"
echo ci-windows.bat: pipeline needs a Python interpreter, and "%PYTHON%" did not run 1>&2
echo   (exit %RC%; 9009 means not on PATH, or the Microsoft Store alias for a 1>&2
echo   Python that is not installed). From the repo root, in an Anaconda Prompt: 1>&2
echo       conda create -n nse python=3.12 1>&2
echo       conda activate nse 1>&2
echo       pip install -e "tools/data_pipeline[test]" 1>&2
exit /b 1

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
echo Debug, engine-headless and pipeline jobs, via the Visual Studio
echo multi-config generator. The three C++ jobs require MSVC ("Desktop
echo development with C++") and CMake on PATH. Windows containers need a
echo Windows host, so no Docker here.
echo.
echo pipeline needs neither: it needs Python 3.12 with the package installed
echo (no compiler, and git on PATH). From the repo root, in an Anaconda Prompt:
echo     conda create -n nse python=3.12
echo     conda activate nse
echo     pip install -e "tools/data_pipeline[test]"
echo While the env is active the job runs its python.exe; otherwise set
echo PYTHON=^<path^> (relative to the repo root).
echo On Windows on ARM the env's Python must be native arm64 (every dependency
echo has a win_arm64 wheel); the log's first line should then say ARM64.
echo.
echo Usage:    scripts\ci-windows.bat [options] [job ...]
echo Jobs:     build-test  engine-headless  debug-build  pipeline  (default: all four)
echo Aliases:  test        headless         debug        pytest
echo Options:  --clean     delete the ci build dirs first (fresh configure)
echo           --help      show this help
echo.
echo Build dirs: build-ci\win, build-ci\win-headless. App smoke by hand (exit 1
echo names any panel that never drew):
echo     build-ci\win\app\Release\nse_app.exe --frames 200 --scenario examples\cask.nse --autorun 200
exit /b 0
