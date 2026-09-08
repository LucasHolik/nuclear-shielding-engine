#include "budget.hpp"

#include "edit_model.hpp"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <ios>
#include <locale>
#include <sstream>

namespace nse::app
{

namespace
{

constexpr double kMiB = 1024.0 * 1024.0;
constexpr double kGiB = 1024.0 * kMiB;

} // namespace

MemoryBudget memory_budget_from_environment()
{
  // std::getenv is the portable read-only lookup; MSVC deprecates it in favour
  // of _dupenv_s and (under /WX) errors on C4996. Silenced just here rather
  // than defining _CRT_SECURE_NO_WARNINGS across the build - the same local
  // suppression main.cpp makes for the data directory.
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
  const char *const text = std::getenv(kMemoryBudgetEnvVar);
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
  return memory_budget_from_text(text);
}

MemoryBudget memory_budget_from_text(const char *text)
{
  MemoryBudget budget;
  if(text == nullptr)
    return budget;

  // THROUGH THE APP'S OWN READER, which is the reader every box goes through
  // (G5d-D3): a variable set to "-1" or to "lots" is refused with the reader's
  // own sentence rather than guessed at. The refusal is a MESSAGE and the
  // default stands - this runs at startup in a program whose oldest promise is
  // that the window opens anyway.
  std::uint64_t mib = 0;
  const NumberRead read = read_u64(text, mib);
  if(!read.ok)
  {
    budget.message = std::string(kMemoryBudgetEnvVar) + " " + read.message +
                     " Using the default budget of " +
                     format_bytes(kDefaultMemoryCeilingBytes) + ".";
    return budget;
  }
  if(mib == 0)
  {
    // A ceiling of zero refuses every run, including one that allocates
    // nothing - which is not a budget, it is a way to make the app useless
    // silently.
    budget.message = std::string(kMemoryBudgetEnvVar) +
                     " is 0, which would refuse every run. Using the default "
                     "budget of " +
                     format_bytes(kDefaultMemoryCeilingBytes) + ".";
    return budget;
  }
  budget.ceiling_bytes = static_cast<double>(mib) * kMiB;
  budget.from_environment = true;
  return budget;
}

std::string format_bytes(double bytes)
{
  // AN UNREPRESENTABLE FOOTPRINT IS A SENTENCE, not "inf GiB". It arrives from
  // a mesh whose voxel count does not fit in a std::size_t (G5d-D7), which is
  // a scenario R27 also refuses in its own terms.
  if(!std::isfinite(bytes))
    return "more memory than this machine can address";

  std::ostringstream out;
  // Through the classic locale for the reason every number this project prints
  // beside a typed one is: a GUI process may have imbued a comma-decimal
  // global locale.
  out.imbue(std::locale::classic());
  if(bytes >= kGiB)
    out << std::fixed << std::setprecision(1) << bytes / kGiB << " GiB";
  else if(bytes >= kMiB)
    out << std::fixed << std::setprecision(0) << bytes / kMiB << " MiB";
  else
    out << std::fixed << std::setprecision(0) << bytes / 1024.0 << " KiB";
  return out.str();
}

std::string refuse_over_budget(const sim::Scenario &scenario,
                               const sim::RunOptions &options,
                               const MemoryBudget &budget)
{
  const sim::RunFootprint footprint = sim::run_footprint(scenario, options);
  if(footprint.total_bytes <= budget.ceiling_bytes)
    return {};

  // THE THREAD COUNT THE FIGURE WAS COMPUTED AT, resolved rather than echoed:
  // `threads == 0` is "every core", and the copies come from what that resolved
  // to on THIS machine. A refusal quoting "0 threads" would be unreadable, and
  // one quoting only the bytes would leave a user unable to see why the same
  // scenario ran on the machine next to them.
  const unsigned workers = sim::reduction_workers(
      options.threads, sim::chunk_count(scenario.histories, options.chunk));

  std::ostringstream out;
  out.imbue(std::locale::classic());
  out << "this run would allocate " << format_bytes(footprint.total_bytes)
      << " across " << footprint.copies << " copies at " << workers
      << (options.threads == 0 ? " threads (every core)" : " threads")
      << ", which is over the " << format_bytes(budget.ceiling_bytes)
      << " budget. The reduction holds one copy of every mesh and recorder per "
         "pool slot as well as the master, so fewer voxels, fewer energy bins, "
         "a smaller track cap or fewer threads all bring it down - or raise "
      << kMemoryBudgetEnvVar << " deliberately.";
  return out.str();
}

} // namespace nse::app
