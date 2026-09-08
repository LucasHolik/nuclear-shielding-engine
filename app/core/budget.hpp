#pragma once

// The GUI's memory police (Phase 9 G5-D6, G5d-D6; discharges G3-O4).
//
// WHAT IS ACTUALLY UNGUARDED, since this is the third answer to that question
// and the first two were wrong. The mesh's own cap (`max_accumulators`) bounds
// ONE COPY of one mesh, and R27 refuses above it. What nothing bounds is the
// POOL MULTIPLICATION - the reduction allocates one copy per pool slot as well
// as the master, so a mesh at the default 2M cap is 313 MiB across 4 copies at
// one thread and 10.0 GiB across 131 at a hundred and twenty-eight - and the
// TRACK CAPS, which R31 declines to bound on purpose ("a `max_vertices` no
// machine can allocate is a resource failure rather than a defect in the
// scenario", and the CLI reports either as a run failure). A GUI cannot say
// that: in a GUI the box IS the machine, and 100000000 vertices is 7.5 GiB per
// recorder and 82 GiB across eleven copies from one keystroke.
//
// A FIXED CEILING, AND WHY (G5-Q2, answered 2026-09-08). The assumed answer -
// `max_accumulators` times the pool multiple - cannot fire: read as a ceiling
// the footprint is under it by construction, and it is scaled by the very
// thread count the danger comes from. A fraction of physical memory is right in
// spirit and costs three platform paths plus a fallback inside a library that
// depends on the engine and the standard library and nothing else (G5-D1), and
// to be testable at all the query would have to become a fakeable seam. So: 4
// GiB, which sits above a legitimate default-capped mesh on an ordinary desktop
// (860 MiB at eight threads, 1.45 GiB at sixteen), below what would swap a 16
// GiB laptop, and refuses that same mesh at sixty-four threads - a workstation
// whose owner can raise the ceiling.
//
// REFUSE, NOT WARN (G5-D6, unchanged): a warning a user clicks through is D6's
// dialogue box with an extra step.
//
// AND THE REFUSAL NAMES THE COPIES AND THE THREAD COUNT, not only the bytes,
// because the figure is HOST-DEPENDENT at `threads == 0`: "every core" means
// this machine's, so the same scenario is refused on one machine and run on
// another, and that has to be a sentence a user can read.

#include "nse/sim/run_options.hpp"
#include "nse/sim/scenario.hpp"
#include "nse/sim/simulation.hpp"

#include <string>

namespace nse::app
{

// 4 GiB, as bytes. A VALUE ON THE POLICY OBJECT rather than a constant compiled
// into the check, which is what makes a settings-menu control additive (booked
// as FW-9; it is not G5d's).
inline constexpr double kDefaultMemoryCeilingBytes =
    4.0 * 1024.0 * 1024.0 * 1024.0;

// The environment variable that raises it, in whole MiB, on the data
// directory's own idiom (NSE_DATA_DIR / NSE_SCENARIO).
inline constexpr const char *kMemoryBudgetEnvVar = "NSE_MEMORY_BUDGET_MIB";

struct MemoryBudget
{
  double ceiling_bytes = kDefaultMemoryCeilingBytes;
  bool from_environment = false;
  // Why the environment variable was not used, when it was set and did not
  // read. Non-empty here is a message a panel shows - NOT a silent fallback to
  // the default, which is the accepted-and-ignored shape this project refuses
  // everywhere in its input handling.
  std::string message;
};

// The ceiling `text` asks for, or the default with a message saying why not.
// Null is "the variable is not set", which is the default and no message.
//
// SPLIT FROM THE LOOKUP so that the RULES have a case that needs no
// environment: a check whose rules are part of the check is this project's own
// rule, and a case that had to set a variable in its own process would be
// testing the host as much as the policy.
MemoryBudget memory_budget_from_text(const char *text);

// Read the ceiling from the environment, or keep the default. Never throws:
// this runs at startup in a program whose oldest promise is that the window
// opens anyway (G1-D2).
MemoryBudget memory_budget_from_environment();

// A byte count as a panel and a refusal say it: "6.7 GiB", "860 MiB". Not
// shared with the CLI's `mebibytes` or with `tally::accumulator_mebibytes`,
// which render two different things at two roundings for reasons each of them
// writes down; this one picks the unit, because a budget spans four orders of
// magnitude.
std::string format_bytes(double bytes);

// Empty when this run fits the budget; otherwise the refusal, in the user's
// terms, naming the figure, the copies and the thread count that produced it.
//
// TOTAL OVER A SCENARIO THAT DOES NOT VALIDATE, because `run_footprint` is
// (G5d-D7): the GUI asks while the user is still typing.
std::string refuse_over_budget(const sim::Scenario &scenario,
                               const sim::RunOptions &options,
                               const MemoryBudget &budget);

} // namespace nse::app
