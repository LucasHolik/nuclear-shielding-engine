// The Run button with the button taken off (Phase 9 G5b A4).
//
// THIS IS THE FIRST FILE IN THE PROJECT THAT DRIVES AN ENGINE CALL THE WAY THE
// FRAME LOOP WILL. Everything the app does inside a frame - compile(), start(),
// wait(), the progress arithmetic - happens in `RunController`, and G5-D4 says
// none of it may reach the loop as an exception. So the cases below are mostly
// FAILURES, injected one at a time, each asserting the same three things: the
// controller ends in a named state, it carries a message a panel can draw, and
// A SUBSEQUENT RUN STILL WORKS. That last clause is the one that catches a
// controller which survives a throw by wedging itself, and it is why several
// cases run twice.
//
// AND ONE OF THEM IS NOT A FAILURE AT ALL: a second Run over one scenario must
// produce the IDENTICAL numbers rather than a shrunken error bar. A TallySet
// accumulates and is never cleared, so a second run over the same compiled
// setup replays the identical histories into the same accumulators - the means
// hold still while the relative error falls by 1/sqrt(passes) on no new
// information, and nothing downstream can tell. `tally_set.hpp`,
// `run_setup.hpp` and two entries in docs/edge_cases.txt have each named a GUI
// Run button as the consumer that would meet that; the spent-setup rule
// (G5-D5) is the answer and this is its pin.
//
// THE COMMITTED CASK COSTS ~25 ms PER HISTORY on the machine this was written
// on, so every history count here is chosen against that: a case that drives a
// real run to COMPLETION uses tens of histories, not thousands, and the ones
// that need no transport at all use none.
//
// THE TWO THAT ARE ABOUT A RUN STILL GOING DO THE OPPOSITE, and the review pass
// that changed them says why: Stop and destroy-under-a-live-run are claims
// about a run IN FLIGHT, so a count the host can finish makes the host's speed
// the thing under test. Both use a count nothing can reach and end on the next
// chunk boundary instead - which costs one chunk, not the count.

#include "app_run_fixture.hpp"
#include "run_controller.hpp"

#include "nse/data/data_set.hpp"
#include "nse/sim/run_options.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using nse::app::RunController;
using nse::app::RunSnapshot;
using nse::app::RunState;
using nse::sim::Scenario;

namespace
{

// The frame loop with the frames taken out, SHARED rather than spelled twice:
// it moved into app_run_fixture.hpp when G5c's results cases needed the same
// thing, on the same argument the fixture's own header makes about the
// compiled cask.
using nse_test_app::drain;

// A data directory that was never created, UNDER THE REPOSITORY'S OWN data/
// rather than in the system temp directory: /tmp is shared, so a name there is
// one any other process can create underneath a REQUIRE (the reason
// test_storage_cask.cpp gives at length).
std::filesystem::path absent_data_dir()
{
  return std::filesystem::path(NSE_TEST_DATA_DIR) / "nse-no-such-data-dir";
}

} // namespace

TEST_CASE("controller: the rate and ETA arithmetic and its degenerate inputs",
          "[app][controller]")
{
  nse::sim::RunProgress progress;

  SECTION("nothing merged yet is not a rate of zero")
  {
    progress.histories_requested = 100;
    progress.histories_done = 0;
    progress.seconds = 1.5;
    const nse::app::RunRates rates = nse::app::run_rates(progress);
    CHECK(rates.fraction == 0.0);
    CHECK_FALSE(rates.rate_available);
    CHECK_FALSE(rates.eta_available);
  }

  SECTION("a clock that has not moved is not an infinite rate")
  {
    progress.histories_requested = 100;
    progress.histories_done = 8;
    progress.seconds = 0.0;
    const nse::app::RunRates rates = nse::app::run_rates(progress);
    CHECK(rates.fraction == 0.08);
    CHECK_FALSE(rates.rate_available);
    CHECK_FALSE(rates.eta_available);
  }

  SECTION("a run under way has both")
  {
    progress.histories_requested = 100;
    progress.histories_done = 25;
    progress.seconds = 5.0;
    const nse::app::RunRates rates = nse::app::run_rates(progress);
    CHECK(rates.fraction == 0.25);
    REQUIRE(rates.rate_available);
    CHECK(rates.histories_per_second == 5.0);
    REQUIRE(rates.eta_available);
    CHECK(rates.eta_seconds == 15.0);
  }

  SECTION("a finished run has a rate and no ETA")
  {
    progress.histories_requested = 100;
    progress.histories_done = 100;
    progress.seconds = 20.0;
    const nse::app::RunRates rates = nse::app::run_rates(progress);
    CHECK(rates.fraction == 1.0);
    CHECK(rates.rate_available);
    CHECK_FALSE(rates.eta_available);
  }

  SECTION("a cancelled run has no ETA, because those histories never run")
  {
    progress.histories_requested = 100;
    progress.histories_done = 32;
    progress.seconds = 8.0;
    progress.cancelled = true;
    const nse::app::RunRates rates = nse::app::run_rates(progress);
    CHECK(rates.rate_available);
    CHECK_FALSE(rates.eta_available);
  }

  SECTION("a run of no histories is complete rather than nowhere")
  {
    const nse::app::RunRates rates = nse::app::run_rates(progress);
    CHECK(rates.fraction == 1.0);
    CHECK_FALSE(rates.rate_available);
    CHECK_FALSE(rates.eta_available);
  }
}

TEST_CASE("controller: a duration reads the same at every scale",
          "[app][controller]")
{
  CHECK(nse::app::format_duration(0.0) == "0.0 s");
  CHECK(nse::app::format_duration(0.42) == "0.4 s");
  CHECK(nse::app::format_duration(9.9) == "9.9 s");
  CHECK(nse::app::format_duration(10.0) == "10 s");
  CHECK(nse::app::format_duration(59.4) == "59 s");
  CHECK(nse::app::format_duration(60.0) == "1m 00s");
  CHECK(nse::app::format_duration(187.0) == "3m 07s");
  CHECK(nse::app::format_duration(3600.0) == "1h 00m");
  CHECK(nse::app::format_duration(7500.0) == "2h 05m");
  // An ETA's divisor is a MEASURED rate, so these two are reachable in a way a
  // wall clock's difference is not - and "nan s" in a panel is a number
  // nothing produced.
  CHECK(nse::app::format_duration(-1.0) == "-");
  CHECK(nse::app::format_duration(std::numeric_limits<double>::quiet_NaN()) ==
        "-");
  CHECK(nse::app::format_duration(std::numeric_limits<double>::infinity()) ==
        "-");
}

TEST_CASE("controller: a run goes idle to finished and the numbers are the "
          "run's own",
          "[app][controller][threads]")
{
  const unsigned threads = GENERATE(unsigned{1}, 4);
  const Scenario scenario = nse_test_app::cask_scenario(32);
  RunController controller(nse_test_app::repo_data_handle());

  // The parameters are the ENGINE's reduction defaults - the chunk especially,
  // which selects the summation order and is a compatibility constant. The
  // history count and the seed are NOT here since G5d-D2: they are the
  // scenario's own fields, and reach a run through the value start() takes.
  CHECK(controller.parameters().chunk == nse::sim::RunOptions{}.chunk);
  CHECK(controller.state() == RunState::idle);
  CHECK(controller.setup() == nullptr);
  CHECK(controller.frame() == nullptr);

  controller.parameters().threads = threads;
  controller.parameters().chunk = 8;
  REQUIRE(controller.start(scenario));
  CHECK(controller.state() == RunState::running);
  // The compiled run exists the moment the run does, which is what the
  // Geometry panel reads its counts off.
  REQUIRE(controller.setup() != nullptr);
  CHECK(controller.setup()->scenario().histories == 32);

  REQUIRE(drain(controller));
  INFO("controller message: " << controller.message());
  REQUIRE(controller.state() == RunState::finished);
  CHECK(controller.message().empty());

  REQUIRE(controller.result().has_value());
  CHECK(controller.result()->histories == 32);
  CHECK_FALSE(controller.result()->cancelled);
  CHECK(controller.result()->threads == threads);
  CHECK(controller.result()->chunk == 8);

  // The frame the UI owns is the run's LAST word, and it agrees with the
  // result on the three numbers the stream pins (G2-O7).
  REQUIRE(controller.frame() != nullptr);
  const RunSnapshot &frame = *controller.frame();
  CHECK(frame.progress.histories_done == controller.result()->histories);
  CHECK(frame.progress.seconds == controller.result()->seconds);
  CHECK(frame.progress.cancelled == controller.result()->cancelled);
  CHECK(controller.progress().histories_done == 32);
  CHECK(nse::app::run_rates(controller.progress()).fraction == 1.0);
  CHECK(frame.neutron.enabled);
}

TEST_CASE("controller: a second Run produces the identical numbers, not a "
          "shrunken error bar",
          "[app][controller]")
{
  Scenario scenario = nse_test_app::cask_scenario(8);
  RunController controller(nse_test_app::repo_data_handle());

  REQUIRE(controller.start(scenario));
  REQUIRE(drain(controller));
  REQUIRE(controller.state() == RunState::finished);
  REQUIRE(controller.frame() != nullptr);
  const std::vector<double> first_flux = controller.frame()->neutron.flux;
  const std::vector<double> first_error =
      controller.frame()->neutron.relative_error;
  const double first_deposited = controller.result()->mean_deposited_energy;
  REQUIRE_FALSE(first_flux.empty());

  REQUIRE(controller.start(scenario));
  REQUIRE(drain(controller));
  REQUIRE(controller.state() == RunState::finished);
  REQUIRE(controller.frame() != nullptr);

  // THE PIN IS NOT A POINTER COMPARISON, and that is worth a sentence because
  // the obvious one does not work: the old setup is RELEASED BEFORE the new one
  // is compiled (G5-D5, so the peak stays at one compiled run), which leaves
  // the allocator free to hand the same address straight back - as it does
  // here. What a fresh compile is observable AS is the numbers below.
  //
  // THE IDENTICAL NUMBERS, bit for bit - the same histories drawn
  // from the same substreams and summed in the same order (V-P9a). The error
  // bars are the half a reviewer should look at first: over a REUSED setup the
  // means would still match here and only these would have moved.
  CHECK(controller.frame()->neutron.flux == first_flux);
  CHECK(controller.frame()->neutron.relative_error == first_error);
  CHECK(controller.result()->mean_deposited_energy == first_deposited);

  // THAT A RECOMPILE REALLY HAPPENS is visible from the other side: the seed is
  // a SCENARIO field and reaches a run only through compile(), so a new seed
  // that produced the same sample would mean the setup was reused.
  scenario.seed = scenario.seed + 1;
  REQUIRE(controller.start(scenario));
  REQUIRE(drain(controller));
  REQUIRE(controller.state() == RunState::finished);
  REQUIRE(controller.setup() != nullptr);
  CHECK(controller.setup()->scenario().seed == scenario.seed);
  CHECK(controller.frame()->neutron.flux != first_flux);
}

TEST_CASE("controller: the shape the Geometry panel lists is the compiled "
          "run's own",
          "[app][controller]")
{
  // THE THREE NUMBERS THE PANEL DRAWS, and this is the case that lets it draw
  // them without walking into `sim::Geometry` itself (run_panel.hpp's review
  // test, applied to the panel next door). Compared against the setup's own
  // accessors by EQUALITY rather than against numbers written here, so a
  // scenario edit moves both sides at once.
  const Scenario scenario = nse_test_app::cask_scenario(8);
  RunController controller(nse_test_app::repo_data_handle());

  // Before the first Run there is no compiled run, and that is an ANSWER: the
  // panel says "not compiled yet" rather than being handed a null to walk.
  const nse::app::RunShape before = controller.shape();
  CHECK_FALSE(before.compiled);
  CHECK(before.cells == 0);
  CHECK(before.surfaces == 0);
  CHECK(before.materials == 0);

  REQUIRE(controller.start(scenario));
  REQUIRE(drain(controller));
  REQUIRE(controller.setup() != nullptr);

  const nse::app::RunShape after = controller.shape();
  CHECK(after.compiled);
  CHECK(after.cells == controller.setup()->geometry().num_cells());
  CHECK(after.surfaces == controller.setup()->geometry().num_surfaces());
  CHECK(after.materials == controller.setup()->material_count());
  // And the cells are the scenario's shells 1:1, which is what the panel's
  // table lists a row per.
  CHECK(after.cells == static_cast<int>(scenario.shells.size()));
  CHECK(after.surfaces > 0);
  CHECK(after.materials > 0);
}

TEST_CASE("controller: a box that read a minus sign is refused, not run",
          "[app][controller]")
{
  // WHAT AN ImGui U64 BOX HANDS BACK FOR "-1". It parses with
  // `sscanf("%llu")`, which is strtoull's reading of a leading minus, so the
  // panel's four boxes can each produce 18446744073709551615 from one
  // keystroke - the wrap `--autorun`'s own reader refuses in as many words
  // (main.cpp). Neither of the two that matter is harmless: that many
  // histories is a run nothing finishes, and a chunk that large is ONE chunk,
  // so Stop never lands and the window's close blocks in the join for the rest
  // of the run.
  constexpr std::uint64_t kWrapped =
      static_cast<std::uint64_t>(-1); // what "-1" becomes

  Scenario scenario = nse_test_app::cask_scenario(8);
  RunController controller(nse_test_app::repo_data_handle());

  SECTION("histories")
  {
    scenario.histories = kWrapped;
    CHECK_FALSE(controller.start(scenario));
    CHECK(controller.message().find("histories") != std::string::npos);
  }

  SECTION("chunk")
  {
    controller.parameters().chunk = kWrapped;
    CHECK_FALSE(controller.start(scenario));
    CHECK(controller.message().find("chunk") != std::string::npos);
  }

  // REFUSED BEFORE THE ENGINE IS ASKED, and the null setup is what says so:
  // nothing was compiled for a run that was never going to be startable.
  CHECK(controller.state() == RunState::failed);
  CHECK(controller.setup() == nullptr);
  CHECK_FALSE(controller.result().has_value());

  // AND NOT WEDGED: the same controller runs once the boxes hold numbers.
  scenario = nse_test_app::cask_scenario(8);
  controller.parameters() = nse::app::RunParameters{};
  REQUIRE(controller.start(scenario));
  REQUIRE(drain(controller));
  CHECK(controller.state() == RunState::finished);
  CHECK(controller.message().empty());

  // AND A REFUSAL LEAVES THE LAST RUN'S NUMBERS STANDING, which is where a
  // refusal and a compile FAILURE part company: a compile failure is a run that
  // was attempted, so the previous run's result and picture are stale and go; a
  // refusal is a press that never became a run, and what is on screen is still
  // the truth. The clause that catches the other order is `histories_requested`
  // - taken from the very box being turned down, it made the progress line read
  // `0 / 18446744073709551615 histories`, a denominator nothing ever asked for.
  REQUIRE(controller.result().has_value());
  REQUIRE(controller.frame() != nullptr);
  const std::uint64_t ran = controller.result()->histories;
  const std::uint64_t requested = controller.progress().histories_requested;
  // The picture is compared by its CONTENTS rather than by its address: a
  // pointer kept across the call under test would be a dangling one to compare
  // if the call freed it, which is the failure this asserts against.
  const std::uint64_t drawn = controller.frame()->progress.histories_done;

  controller.parameters().chunk = kWrapped;
  CHECK_FALSE(controller.start(scenario));
  CHECK(controller.state() == RunState::failed);
  CHECK(controller.message().find("chunk") != std::string::npos);
  REQUIRE(controller.result().has_value());
  CHECK(controller.result()->histories == ran);
  CHECK(controller.progress().histories_requested == requested);
  REQUIRE(controller.frame() != nullptr);
  CHECK(controller.frame()->progress.histories_done == drawn);
}

TEST_CASE("controller: a seed that read a minus sign is a different run, not a "
          "refusal",
          "[app][controller]")
{
  // THE OTHER HALF OF THE RULE, so the refusal above is a decision rather than
  // a blanket. A seed is an ARBITRARY BIT PATTERN - there is no such thing as
  // one out of range - so a wrapped seed is simply a different run, and
  // refusing it would take a legal seed away for the sake of symmetry.
  Scenario scenario = nse_test_app::cask_scenario(8);
  scenario.seed = static_cast<std::uint64_t>(-1);
  RunController controller(nse_test_app::repo_data_handle());

  REQUIRE(controller.start(scenario));
  REQUIRE(drain(controller));
  CHECK(controller.state() == RunState::finished);
  REQUIRE(controller.setup() != nullptr);
  CHECK(controller.setup()->scenario().seed == static_cast<std::uint64_t>(-1));
}

TEST_CASE("controller: a scenario that cannot bind is a message, not a throw",
          "[app][controller]")
{
  // The app's oldest promise, one seam further in (G1-D2): a data directory
  // with nothing in it reaches the controller as a compile that fails, and
  // G5-O5's "it validated and then failed to compile" is the same fence.
  const std::filesystem::path absent = absent_data_dir();
  REQUIRE_FALSE(std::filesystem::exists(absent));
  auto data = std::make_shared<const nse::data::DataSet>(absent);

  const Scenario scenario = nse_test_app::cask_scenario(8);
  RunController controller(data);
  CHECK_FALSE(controller.start(scenario));
  CHECK(controller.state() == RunState::failed);
  CHECK_FALSE(controller.message().empty());
  CHECK(controller.setup() == nullptr);
  CHECK_FALSE(controller.result().has_value());

  // NOT WEDGED: a second press fails the same way rather than throwing, or
  // refusing on the strength of the first failure.
  const std::string first = controller.message();
  CHECK_FALSE(controller.start(scenario));
  CHECK(controller.state() == RunState::failed);
  CHECK(controller.message() == first);
}

TEST_CASE("controller: a scenario validate() refuses never reaches the engine",
          "[app][controller]")
{
  Scenario scenario = nse_test_app::cask_scenario(8);
  RunController controller(nse_test_app::repo_data_handle());
  // compile() calls validate() first and throws the FIRST message, so the
  // reason a user reads is the rule's own sentence rather than an exception
  // from somewhere deeper (run_setup.hpp).
  scenario.histories = 0;

  CHECK_FALSE(controller.start(scenario));
  CHECK(controller.state() == RunState::failed);
  CHECK(controller.message().find("histories") != std::string::npos);

  // And the same controller runs once the number is one it accepts.
  scenario.histories = 8;
  REQUIRE(controller.start(scenario));
  REQUIRE(drain(controller));
  CHECK(controller.state() == RunState::finished);
  CHECK(controller.message().empty());
}

TEST_CASE("controller: a run that throws is a message, and the next run still "
          "works",
          "[app][controller][threads]")
{
  const Scenario scenario = nse_test_app::cask_scenario(8);
  RunController controller(nse_test_app::repo_data_handle());

  // A CHUNK OF ZERO IS THE ENGINE'S OWN REFUSAL (G2-D6), and it is raised
  // INSIDE the worker: AsyncRun catches it there and rethrows it from wait().
  // That is the path this case is about - the controller meets a run that
  // threw, whatever threw it, and the engine's own case for a throwing
  // observer (test_async_run.cpp) exercises the other origin of the identical
  // path. What must not happen is the exception reaching a frame.
  controller.parameters().chunk = 0;
  // the failure is the RUN's, not the start's
  REQUIRE(controller.start(scenario));
  REQUIRE(drain(controller));

  CHECK(controller.state() == RunState::failed);
  CHECK_FALSE(controller.message().empty());
  // A run that threw has NO RESULT and its master tallies hold however many
  // chunks had merged (G2-D9), so the result is cleared rather than left
  // holding a previous run's.
  CHECK_FALSE(controller.result().has_value());

  controller.parameters().chunk = nse::sim::RunOptions{}.chunk;
  REQUIRE(controller.start(scenario));
  REQUIRE(drain(controller));
  CHECK(controller.state() == RunState::finished);
  CHECK(controller.message().empty());
  REQUIRE(controller.result().has_value());
  CHECK(controller.result()->histories == 8);
}

TEST_CASE("controller: a second start while a run is in flight is refused",
          "[app][controller][threads]")
{
  const Scenario scenario = nse_test_app::cask_scenario(32);
  RunController controller(nse_test_app::repo_data_handle());
  controller.parameters().chunk = 8;
  controller.parameters().threads = 2;

  REQUIRE(controller.start(scenario));
  // REFUSED, NOT OBEYED, and refused HERE rather than by AsyncRun's
  // std::logic_error: a second press must leave the live run alone.
  CHECK_FALSE(controller.start(scenario));
  CHECK(controller.state() == RunState::running);
  CHECK_FALSE(controller.message().empty());

  REQUIRE(drain(controller));
  CHECK(controller.state() == RunState::finished);
  REQUIRE(controller.result().has_value());
  CHECK(controller.result()->histories == 32);
}

TEST_CASE("controller: Stop returns in the frame it is pressed in",
          "[app][controller][threads]")
{
  // ONE THREAD AND A CHUNK OF 32, so a chunk of the committed cask is most of
  // a second of transport (~25 ms a history, measured and recorded at
  // scripts/check_cross_thread_csv.cmake). That is what gives the assertion
  // below something to discriminate: a Stop that called wait() would block for
  // the rest of the chunk in flight, which is hundreds of milliseconds, and a
  // Stop that only raises a flag is two stores.
  //
  // AND THE HISTORY COUNT IS ONE THE RUN CANNOT REACH, which is a correction
  // rather than a taste: this case is about a run that is STILL GOING when Stop
  // is pressed, and with a count the machine can finish it was the machine's
  // speed that decided whether it was. The controller runs at the engine's
  // default observer interval (0.25 s), so on a host fast enough to do the
  // whole run inside it the only callback is the FINAL one - `poll()` collects
  // the finished run, `request_stop()` correctly does nothing, and
  // `state() == cancelling` below fails on a controller that is behaving
  // perfectly. A count nothing can finish removes the host from the question
  // altogether; the cancel lands on the next chunk boundary, so the case still
  // costs one chunk, not a hundred thousand histories.
  constexpr std::uint64_t kUnreachable = 100000;
  const Scenario scenario = nse_test_app::cask_scenario(kUnreachable);
  RunController controller(nse_test_app::repo_data_handle());
  controller.parameters().chunk = 32;
  controller.parameters().threads = 1;

  // Idle: Stop does nothing at all, rather than raising a flag the next run
  // would inherit.
  controller.request_stop();
  CHECK(controller.state() == RunState::idle);

  REQUIRE(controller.start(scenario));
  // Wait for the run to actually be transporting before stopping it, so the
  // cancel has something to stop.
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(60);
  while(controller.progress().histories_done == 0 && controller.busy() &&
        std::chrono::steady_clock::now() < deadline)
  {
    controller.poll();
    std::this_thread::yield();
  }

  const auto pressed = std::chrono::steady_clock::now();
  controller.request_stop();
  const std::chrono::duration<double> took =
      std::chrono::steady_clock::now() - pressed;
  CHECK(took.count() < 0.4);
  // AND `cancelling` IS A STATE, NOT A MOMENT: the run is still going, and the
  // panel says "stopping" until poll() collects it.
  CHECK(controller.state() == RunState::cancelling);

  REQUIRE(drain(controller));
  CHECK(controller.state() == RunState::finished);
  REQUIRE(controller.result().has_value());
  // A cancel is polled BEFORE EACH CHUNK CLAIM (G2-D8), so the run ends on a
  // chunk boundary and its result is the left fold of a prefix - which is what
  // this equality says without depending on WHICH prefix, a race above one
  // chunk in flight and not supposed to be otherwise.
  CHECK(controller.result()->histories % 32 == 0);
  // AND IT REALLY STOPPED SHORT, which is the clause the unreachable count
  // above buys: a "cancelled" run that had finished anyway proves nothing.
  CHECK(controller.result()->histories < kUnreachable);
  CHECK(controller.result()->cancelled);
}

TEST_CASE("controller: destroying it under a live run cancels and joins",
          "[app][controller][threads]")
{
  // THE USE-AFTER-FREE THIS STAGE IS ACTUALLY ABOUT (G5-D5). The worker writes
  // through the RunSetup and calls into the publisher, and both are members of
  // the controller: the AsyncRun is declared LAST so it is destroyed FIRST, and
  // its destructor cancels and joins before either of them goes away. A
  // detached worker would go on writing through freed memory, which is why
  // this case carries [threads] and is inside the tsan job's selection.
  //
  // THE HISTORY COUNT IS ONE THE RUN CANNOT REACH, for this case's own reason:
  // "mid-run" has to be a FACT rather than a hope. With a count the machine can
  // finish, `seen > 0` was satisfied just as well by a run that had already
  // ENDED - the loop below leaves on `!busy()` too, and the final callback
  // carries the full history count - so the case could go quietly vacuous on a
  // fast host while still passing, which is the failure mode this project
  // refuses one level up (a check that reports a pass without having run).
  // 100000 histories of the committed cask is minutes of transport; the
  // destructor's cancel still ends it on the next chunk boundary, so the case
  // costs one chunk of 8.
  constexpr std::uint64_t kUnreachable = 100000;
  std::uint64_t seen = 0;
  bool still_running = false;
  {
    RunController controller(nse_test_app::repo_data_handle());
    controller.parameters().chunk = 8;
    controller.parameters().threads = 2;
    REQUIRE(controller.start(nse_test_app::cask_scenario(kUnreachable)));
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(60);
    while(controller.progress().histories_done == 0 && controller.busy() &&
          std::chrono::steady_clock::now() < deadline)
    {
      controller.poll();
      std::this_thread::yield();
    }
    seen = controller.progress().histories_done;
    still_running = controller.busy();
    // ... and out of scope, mid-run.
  }
  // Reaching here at all is the assertion. These two are what make it an
  // assertion about a LIVE run: histories had merged, and the run was still
  // going when the controller went out of scope underneath it.
  CHECK(seen > 0);
  CHECK(seen < kUnreachable);
  CHECK(still_running);
}

TEST_CASE("controller: the default mesh plane is the CLI's middle one",
          "[app][controller][committed]")
{
  // G5d-D8, and it is ASSERTED against the CLI rather than shared with it -
  // the one place this stage does not follow "one definition, both readers call
  // it". `nse_cli` links the engine and `nse_cli_io` and NOT `nse_app_core`, so
  // a shared home would have to be the engine (a third engine change in a stage
  // that has declared two, for one division), and the two sides do not even
  // take the same input: the CLI's `mesh_plane()` reads a compiled `MeshGrid`,
  // the app's reads the plane counts its snapshot already carries. So: the same
  // answer, checked.
  const Scenario scenario = nse_test_app::cask_scenario(8);
  REQUIRE(scenario.tallies.mesh.enabled);

  RunController controller(nse_test_app::repo_data_handle());
  // Before a run there is no mesh to index, which is why the default cannot be
  // resolved in the request struct.
  CHECK(controller.request().mesh_index == 0);

  REQUIRE(controller.start(scenario));
  REQUIRE(controller.setup() != nullptr);
  const nse::tally::MeshTally *mesh = controller.setup()->tallies().mesh();
  REQUIRE(mesh != nullptr);
  // `mesh_plane(grid, z).middle` is `nz / 2` - the CLI's own expression, over
  // the same compiled grid.
  CHECK(controller.request().mesh_axis == nse::sim::MeshAxis::z);
  CHECK(controller.request().mesh_index == mesh->grid().nz() / 2);
  REQUIRE(drain(controller));
  REQUIRE(controller.frame() != nullptr);
  CHECK(controller.frame()->mesh.available);
  CHECK(controller.frame()->mesh.index == mesh->grid().nz() / 2);

  // AN EXPLICIT CHOICE IS NEVER OVERRIDDEN BY A RECOMPILE, which is the other
  // half of the decision: the default applies until the user picks a plane.
  controller.request_mesh_slice(nse::sim::MeshAxis::x, 1);
  REQUIRE(controller.start(scenario));
  CHECK(controller.request().mesh_axis == nse::sim::MeshAxis::x);
  CHECK(controller.request().mesh_index == 1);
  REQUIRE(drain(controller));
}

TEST_CASE("controller: choosing a slice axis is not choosing a plane",
          "[app][controller][committed]")
{
  // THE SECOND REVIEW PASS'S FINDING, and it needs a mesh that is NOT A CUBE to
  // see: the committed cask is 8x8x8, so every axis has the same middle plane
  // and an index carried across an axis change looks right by coincidence. The
  // Tallies panel's two controls both went through `request_mesh_slice`, which
  // records that the user has CHOSEN - so picking an axis spent the default
  // (G5d-D8) and the run drew plane 0, or a plane past the end of the axis
  // actually being looked at.
  Scenario scenario = nse_test_app::cask_scenario(8);
  scenario.tallies.mesh.nx = 4;
  scenario.tallies.mesh.ny = 8;
  scenario.tallies.mesh.nz = 16;

  RunController controller(nse_test_app::repo_data_handle());
  controller.request_mesh_axis(nse::sim::MeshAxis::x);
  REQUIRE(controller.start(scenario));
  CHECK(controller.request().mesh_axis == nse::sim::MeshAxis::x);
  // The middle plane OF THIS AXIS - not 0, and not the z default's 8.
  CHECK(controller.request().mesh_index == 2);
  REQUIRE(drain(controller));
  REQUIRE(controller.frame() != nullptr);
  CHECK(controller.frame()->mesh.available);
  CHECK(controller.frame()->mesh.index == 2);

  // AND IT RE-RESOLVES, rather than keeping an index that means something else
  // on the new axis: 2 is a legal x plane and the middle of nothing in z.
  controller.request_mesh_axis(nse::sim::MeshAxis::z);
  REQUIRE(controller.start(scenario));
  CHECK(controller.request().mesh_index == 8);
  REQUIRE(drain(controller));

  // AND IT RE-RESOLVES WHEN THE AXIS MOVES, NOT ONLY AT THE NEXT start() - the
  // third review pass's finding, and the one that reaches a user without any
  // second run at all. The run above has ENDED at z:8 (the middle of 16), and
  // once it has, no further callback is ever made: an index left standing
  // across an axis change is the index the label shows and the index the EXPORT
  // writes, and 8 is a plane x does not have. So the answer here is the middle
  // of x, in the same press.
  controller.request_mesh_axis(nse::sim::MeshAxis::x);
  CHECK(controller.request().mesh_axis == nse::sim::MeshAxis::x);
  CHECK(controller.request().mesh_index == 2);
  // The picture is still the finished run's own plane - a request moved after a
  // run has ended changes the label and the export and nothing else
  // (docs/edge_cases.txt) - and what matters is that the request it changes to
  // is a plane the mesh HAS.
  REQUIRE(controller.frame() != nullptr);
  CHECK(controller.request().mesh_index <
        nse::app::mesh_planes(*controller.invariants(),
                              controller.request().mesh_axis));

  // A PLANE THE USER PICKED STILL SURVIVES ONE, which is the half that was
  // already right: an axis change carries an explicit choice across, and
  // neither the change nor start() overrides it.
  controller.request_mesh_slice(nse::sim::MeshAxis::y, 3);
  controller.request_mesh_axis(nse::sim::MeshAxis::x);
  CHECK(controller.request().mesh_index == 3);
  REQUIRE(controller.start(scenario));
  CHECK(controller.request().mesh_axis == nse::sim::MeshAxis::x);
  CHECK(controller.request().mesh_index == 3);
  REQUIRE(drain(controller));
}
