#include "thread_cpu_time.hpp"

#include <cstdint>
#include <stdexcept>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <time.h>
#endif

namespace nse::test_support
{

double thread_cpu_seconds()
{
#if defined(_WIN32)
  FILETIME created{}, exited{}, kernel{}, user{};
  if(!GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user))
    throw std::runtime_error("thread_cpu_seconds: GetThreadTimes failed");
  auto ticks = [](const FILETIME &t) {
    return (static_cast<std::uint64_t>(t.dwHighDateTime) << 32) |
           t.dwLowDateTime;
  };
  return static_cast<double>(ticks(kernel) + ticks(user)) * 1e-7; // 100 ns
#else
  timespec ts{};
  if(clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) != 0)
    throw std::runtime_error("thread_cpu_seconds: clock_gettime failed");
  return static_cast<double>(ts.tv_sec) +
         1e-9 * static_cast<double>(ts.tv_nsec);
#endif
}

} // namespace nse::test_support
