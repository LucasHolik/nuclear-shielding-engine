// The GUI's memory police (Phase 9 G5d A10, G5d-D6; discharges G3-O4).
//
// WHAT THIS IS ACTUALLY GUARDING, since the first two answers to that question
// were wrong and both are written down at G5-Q2. Not the mesh's own cap - R27
// refuses above that, so one copy is bounded by construction. What nothing
// bounded is the POOL MULTIPLICATION (a validate-clean 2M-accumulator mesh is
// 313 MiB across 4 copies at one thread and 10.0 GiB across 131 at a hundred
// and twenty-eight) and the TRACK CAPS, which R31 declines to bound on purpose
// because "the CLI reports either as a run failure" - an answer a GUI does not
// have, since in a GUI the box IS the machine.
//
// REFUSE, NOT WARN, and refused at `start()` rather than only on the button:
// the panel greys on the same function the refusal uses, so the affordance and
// the refusal cannot come apart, and `--autorun` reaches start() through no
// button at all.

#include "app_run_fixture.hpp"
#include "budget.hpp"
#include "run_controller.hpp"

#include "nse/sim/run_options.hpp"
#include "nse/sim/scenario.hpp"
#include "nse/sim/simulation.hpp"
#include "nse/tally/mesh_tally.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <limits>
#include <string>

using nse::app::MemoryBudget;
using nse::app::RunController;
using nse::app::RunState;
using nse::sim::Scenario;

namespace
{

// A mesh at the DEFAULT cap, which is the scenario the enforcement exists for:
// validate() accepts it at any thread count, and what it costs is a function of
// the thread count alone.
Scenario capped_mesh_scenario(std::size_t voxels_per_side = 125)
{
  Scenario scenario = nse_test_app::cask_scenario(100000);
  scenario.tallies.mesh.enabled = true;
  scenario.tallies.mesh.mode = nse::tally::MeshMode::ResponseWeighted;
  scenario.tallies.mesh.nx = voxels_per_side;
  scenario.tallies.mesh.ny = voxels_per_side;
  scenario.tallies.mesh.nz = voxels_per_side;
  return scenario;
}

} // namespace

TEST_CASE("budget: a run over the ceiling is refused, naming the copies and "
          "the threads",
          "[app][budget][committed]")
{
  // 125^3 = 1953125 accumulators, just under the 2M default cap - so this is a
  // mesh validate() accepts at ANY thread count, and what it costs is a
  // function of the thread count alone. 76 MiB per copy; the pool multiple is
  // what takes it over 4 GiB.
  const Scenario scenario = capped_mesh_scenario();
  MemoryBudget budget;
  CHECK(budget.ceiling_bytes == nse::app::kDefaultMemoryCeilingBytes);

  nse::sim::RunOptions modest;
  modest.threads = 1;
  modest.chunk = 1024;
  CHECK(nse::app::refuse_over_budget(scenario, modest, budget).empty());

  nse::sim::RunOptions many;
  many.threads = 64;
  many.chunk = 1024;
  const std::string refusal =
      nse::app::refuse_over_budget(scenario, many, budget);
  REQUIRE_FALSE(refusal.empty());
  // THE FIGURE, THE COPIES AND THE THREAD COUNT (G5d-D7), because the number is
  // host-dependent at `threads == 0` and "the same scenario ran on the machine
  // next to me" has to be a sentence a user can answer.
  const nse::sim::RunFootprint footprint =
      nse::sim::run_footprint(scenario, many);
  CHECK(refusal.find(nse::app::format_bytes(footprint.total_bytes)) !=
        std::string::npos);
  CHECK(refusal.find(std::to_string(footprint.copies)) != std::string::npos);
  CHECK(refusal.find("64 threads") != std::string::npos);
  CHECK(refusal.find(nse::app::format_bytes(budget.ceiling_bytes)) !=
        std::string::npos);

  // AND "EVERY CORE" SAYS SO, because a refusal quoting "0 threads" is
  // unreadable and the resolved count is what produced the figure.
  nse::sim::RunOptions every_core;
  every_core.threads = 0;
  every_core.chunk = 1024;
  Scenario enormous = capped_mesh_scenario();
  enormous.tallies.mesh.max_accumulators =
      std::numeric_limits<std::size_t>::max();
  enormous.tallies.mesh.nx = 1024;
  enormous.tallies.mesh.ny = 1024;
  enormous.tallies.mesh.nz = 1024;
  const std::string host =
      nse::app::refuse_over_budget(enormous, every_core, budget);
  REQUIRE_FALSE(host.empty());
  CHECK(host.find("every core") != std::string::npos);
}

TEST_CASE("budget: the track caps are counted, in the arithmetic that does not "
          "wrap",
          "[app][budget][committed]")
{
  // R31's deliberate gap, closed where it can be closed: one keystroke into a
  // vertex-cap box is 7.5 GiB per recorder at 100000000 vertices, and a cap
  // large enough WRAPS `track_reserved_bytes`' std::size_t to a small number -
  // which is precisely the case a budget fed from that result would wave
  // through.
  Scenario scenario = nse_test_app::cask_scenario(100000);
  scenario.tallies.mesh.enabled = false;
  scenario.tracks.enabled = true;
  scenario.tracks.caps.max_histories = 64;
  scenario.tracks.caps.max_vertices_per_track = 512;
  scenario.tracks.caps.max_vertices = 100000000;

  nse::sim::RunOptions options;
  options.threads = 4;
  options.chunk = 1024;
  const MemoryBudget budget;
  CHECK_FALSE(nse::app::refuse_over_budget(scenario, options, budget).empty());

  scenario.tracks.caps.max_vertices =
      std::numeric_limits<std::uint64_t>::max() / 4;
  CHECK_FALSE(nse::app::refuse_over_budget(scenario, options, budget).empty());

  // A recorder a machine really can hold is not refused.
  scenario.tracks.caps.max_vertices = 100000;
  CHECK(nse::app::refuse_over_budget(scenario, options, budget).empty());
}

TEST_CASE("budget: a mesh this machine cannot index is refused like any other "
          "figure",
          "[app][budget]")
{
  // An unrepresentable mesh is +inf bytes (G5d-D7) - a number the comparison
  // answers rather than a state the caller branches on - and the refusal says
  // so in words rather than printing "inf GiB".
  Scenario scenario;
  scenario.histories = 1000;
  scenario.tallies.mesh.enabled = true;
  scenario.tallies.mesh.nx = std::numeric_limits<std::size_t>::max() / 2;
  scenario.tallies.mesh.ny = 4;
  scenario.tallies.mesh.nz = 4;

  const std::string refusal = nse::app::refuse_over_budget(
      scenario, nse::sim::RunOptions{}, MemoryBudget{});
  REQUIRE_FALSE(refusal.empty());
  CHECK(refusal.find("more memory than this machine can address") !=
        std::string::npos);
  CHECK(nse::app::format_bytes(std::numeric_limits<double>::infinity()) ==
        "more memory than this machine can address");
}

TEST_CASE("budget: a byte count reads as a figure a person compares against "
          "their machine",
          "[app][budget]")
{
  CHECK(nse::app::format_bytes(4.0 * 1024.0 * 1024.0 * 1024.0) == "4.0 GiB");
  CHECK(nse::app::format_bytes(860.0 * 1024.0 * 1024.0) == "860 MiB");
  CHECK(nse::app::format_bytes(1536.0) == "2 KiB");
}

TEST_CASE("budget: the controller refuses to start, and says the same thing "
          "the panel greys on",
          "[app][budget][committed]")
{
  // THE FENCE IS AT start() and the query is the SAME FUNCTION, which is
  // `can_export()`'s argument one seam over: a panel that re-spelled half the
  // condition is the two-lists defect this stage has spent commits removing.
  const Scenario scenario = capped_mesh_scenario();
  RunController controller(nse_test_app::repo_data_handle());
  controller.parameters().threads = 64;
  controller.parameters().chunk = 1024;

  const std::string refusal = controller.refuse_footprint(scenario);
  REQUIRE_FALSE(refusal.empty());
  CHECK_FALSE(controller.start(scenario));
  CHECK(controller.state() == RunState::failed);
  CHECK(controller.message() == refusal);
  // REFUSED BEFORE THE ENGINE IS ASKED: nothing was compiled for a run that was
  // never going to start, which is what stops the refusal costing the very
  // allocation it exists to prevent.
  CHECK(controller.setup() == nullptr);

  // AND NOT WEDGED: the same controller runs the committed cask once the
  // scenario is one that fits.
  REQUIRE(controller.start(nse_test_app::cask_scenario(8)));
  REQUIRE(nse_test_app::drain(controller));
  CHECK(controller.state() == RunState::finished);
  CHECK(controller.message().empty());
}

TEST_CASE("budget: the ceiling is a value, so raising it is not a code change",
          "[app][budget][committed]")
{
  // A SETTINGS-MENU CONTROL IS THE INTENDED NEXT STEP AND IS NOT G5d's (FW-9):
  // the ceiling is a value on the policy object, so a box that sets it reaches
  // no other file. This is that property, asserted rather than promised.
  const Scenario scenario = capped_mesh_scenario();
  nse::sim::RunOptions options;
  options.threads = 64;
  options.chunk = 1024;

  MemoryBudget generous;
  generous.ceiling_bytes = 1024.0 * 1024.0 * 1024.0 * 1024.0; // 1 TiB
  CHECK(nse::app::refuse_over_budget(scenario, options, generous).empty());

  RunController controller(nse_test_app::repo_data_handle());
  controller.parameters().threads = 64;
  controller.parameters().chunk = 1024;
  REQUIRE_FALSE(controller.refuse_footprint(scenario).empty());
  controller.set_budget(generous);
  CHECK(controller.refuse_footprint(scenario).empty());
}

TEST_CASE("budget: the environment variable is read, and a bad one is a "
          "message rather than a guess",
          "[app][budget]")
{
  // THE RULES, WITH NO ENVIRONMENT IN SIGHT: the lookup and the parsing are
  // separate functions precisely so this case tests the policy rather than the
  // host (and so that it cannot leave a variable set for whatever case runs
  // next in the same process).
  const MemoryBudget unset = nse::app::memory_budget_from_text(nullptr);
  CHECK(unset.ceiling_bytes == nse::app::kDefaultMemoryCeilingBytes);
  CHECK_FALSE(unset.from_environment);
  CHECK(unset.message.empty());

  const MemoryBudget raised = nse::app::memory_budget_from_text("16384");
  CHECK(raised.from_environment);
  CHECK(raised.ceiling_bytes == 16384.0 * 1024.0 * 1024.0);
  CHECK(raised.message.empty());

  // NEVER GUESSED AT: a variable that does not read leaves the default AND
  // says so, which is the difference between a fallback and a silent one.
  for(const char *bad : {"-1", "lots", "", "8 GiB", "99999999999999999999999"})
  {
    INFO("value: " << bad);
    const MemoryBudget refused = nse::app::memory_budget_from_text(bad);
    CHECK(refused.ceiling_bytes == nse::app::kDefaultMemoryCeilingBytes);
    CHECK_FALSE(refused.from_environment);
    CHECK_FALSE(refused.message.empty());
    CHECK(refused.message.find(nse::app::kMemoryBudgetEnvVar) !=
          std::string::npos);
  }

  // A CEILING OF ZERO REFUSES EVERY RUN, including one that allocates nothing,
  // which is a way to make the app useless rather than a budget.
  const MemoryBudget zero = nse::app::memory_budget_from_text("0");
  CHECK(zero.ceiling_bytes == nse::app::kDefaultMemoryCeilingBytes);
  CHECK_FALSE(zero.message.empty());
}
