#pragma once

// The one compiled run tests/app/ is written against (Phase 9 G5a).
//
// Every case in this directory needs the same three things - the repo's
// committed nuclear data, the committed cask cut down to a handful of
// histories, and the RunSetup it compiles to - and two files need them
// already (the snapshot's cases and the publisher's). It is the shape
// test_report.cpp uses one directory over, with the same reason for using the
// COMMITTED scenario rather than a bespoke one: a fixture built by hand drifts
// from the file the CLI and the app actually read, and using the real one
// exercises the parser on every run.
//
// THE DATA IS LOADED ONCE, and deliberately: a DataSet memory-maps five
// libraries and verifies their digests, which is seconds rather than
// milliseconds. It is `const` and shared, which is exactly the arrangement the
// engine's own threaded cases rest on (nothing a run reaches is writable), so
// the publisher's `[threads]` cases can use it too.

#include "nse/data/data_set.hpp"
#include "nse/sim/run_setup.hpp"
#include "nse/sim/scenario.hpp"
#include "nse/sim/scenario_io.hpp"
#include "nse/sim/simulation.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>

namespace nse_test_app
{

inline const nse::data::DataSet &repo_data()
{
  static const nse::data::DataSet data{
      std::filesystem::path(NSE_TEST_DATA_DIR)};
  return data;
}

// The committed cask, cut to `histories`. Everything else is the file's.
inline nse::sim::Scenario cask_scenario(std::uint64_t histories = 8)
{
  nse::sim::Scenario scenario = nse::sim::read_scenario_file(
      std::filesystem::path(NSE_EXAMPLES_DIR) / "cask.nse");
  scenario.histories = histories;
  return scenario;
}

inline std::unique_ptr<nse::sim::RunSetup>
compile_cask(const nse::sim::Scenario &scenario)
{
  return nse::sim::compile(scenario, repo_data());
}

} // namespace nse_test_app
