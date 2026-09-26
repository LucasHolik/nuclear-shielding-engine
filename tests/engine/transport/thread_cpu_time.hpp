#pragma once

// CPU time the calling thread has used, in seconds.
//
// For comparing the COST of two runs made in a process that shares the machine
// with others - ctest --parallel, a container on a busy host: wall clock
// charges a run for the time it spent waiting for a core, and that wait belongs
// to the machine, not to the run. Only the whole cost of a run made on the
// calling thread alone (RunResult::threads == 1).
//
// Declared here and defined in thread_cpu_time.cpp, NOT inline in a header:
// the Windows definition needs <windows.h>, whose macros (near, far, DELETE,
// ERROR, ...) must not reach every test file that includes cask_harness.hpp.
//
// Throws std::runtime_error if the platform clock fails.

namespace nse::test_support
{

double thread_cpu_seconds();

} // namespace nse::test_support
