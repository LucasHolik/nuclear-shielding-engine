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
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <memory>
#include <string>
#include <thread>
#include <utility>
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
  CHECK(controller.state() == RunState::compiling);
  REQUIRE(nse_test_app::wait_compiling(controller));
  CHECK(controller.state() == RunState::running);
  // The compiled run exists once compilation finishes, which is what the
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
  CHECK(controller.run_scene() == nullptr);

  REQUIRE(controller.start(scenario));
  REQUIRE(drain(controller));
  REQUIRE(controller.setup() != nullptr);
  REQUIRE(controller.run_scene() != nullptr);

  const auto &after = *controller.run_scene();
  CHECK(after.cells.size() == controller.setup()->geometry().cells.size());
  CHECK(after.unique_surfaces == controller.setup()->geometry().num_surfaces());
  CHECK(after.materials == controller.setup()->material_count());
  CHECK(after.cells.size() == scenario.shells.size());
  CHECK(after.unique_surfaces > 0);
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
  REQUIRE(nse_test_app::wait_compiling(controller));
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
  REQUIRE(nse_test_app::wait_compiling(controller));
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
  REQUIRE(nse_test_app::wait_compiling(controller));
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
  REQUIRE(nse_test_app::wait_compiling(controller));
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
  REQUIRE(nse_test_app::wait_compiling(controller));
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
  // What matters here is that the request it changes to is a plane the mesh
  // HAS. Since G6c the PICTURE follows it too, on the next `poll()` - the
  // finished-run refresh (C-D2) - so this checks both: the index is in range,
  // and one poll later the frame is of that plane rather than of the one it was
  // filled at.
  REQUIRE(controller.frame() != nullptr);
  CHECK(controller.request().mesh_index <
        nse::app::mesh_planes(*controller.invariants(),
                              controller.request().mesh_axis));
  controller.poll();
  REQUIRE(controller.frame()->mesh.available);
  CHECK(controller.frame()->mesh.axis == nse::sim::MeshAxis::x);
  CHECK(controller.frame()->mesh.index == 2);

  // A PLANE THE USER PICKED STILL SURVIVES ONE, which is the half that was
  // already right: an axis change carries an explicit choice across, and
  // neither the change nor start() overrides it.
  controller.request_mesh_slice(nse::sim::MeshAxis::y, 3);
  controller.request_mesh_axis(nse::sim::MeshAxis::x);
  CHECK(controller.request().mesh_index == 3);
  REQUIRE(controller.start(scenario));
  REQUIRE(nse_test_app::wait_compiling(controller));
  CHECK(controller.request().mesh_axis == nse::sim::MeshAxis::x);
  CHECK(controller.request().mesh_index == 3);
  REQUIRE(drain(controller));

  // AND THE VOXEL RULE AT THIS DOOR, WHICH NO CASE DROVE UNTIL NOW. G6c's own
  // review fixed `request_mesh_slice`, whose axis did not spend the selection;
  // this one spent it on EVERY call, which is a different rule again from the
  // one both headers state. Restating the axis the request already carries
  // states nothing, and a caller that names its current axis beside a pick -
  // which the G6e picking seam is exactly the caller to do - would otherwise
  // throw away the pick it had just been handed.
  controller.select_mesh_voxel(2, 5);
  controller.request_mesh_axis(nse::sim::MeshAxis::x);
  CHECK(controller.request().voxel.selected);
  CHECK(controller.request().voxel.row == 2);
  CHECK(controller.request().voxel.col == 5);
  // ... and a real change spends it, at this door as at the other one.
  controller.request_mesh_axis(nse::sim::MeshAxis::z);
  CHECK_FALSE(controller.request().voxel.selected);
}

// --- G6c: the finished-run refresh -----------------------------------------

namespace
{

// Everything a refresh MUST NOT MOVE. The request names a plane, a display
// budget, a voxel and a track budget; every other number in the frame belongs
// to the run and has to come back bit-identical to the final callback's - which
// is asserted field by field here rather than described in a comment (C-D2).
void check_run_numbers_unmoved(const RunSnapshot &before,
                               const RunSnapshot &after)
{
  CHECK(after.run_id == before.run_id);
  CHECK(after.progress.histories_done == before.progress.histories_done);
  CHECK(after.progress.histories_requested ==
        before.progress.histories_requested);
  CHECK(after.progress.chunks_done == before.progress.chunks_done);
  CHECK(after.progress.seconds == before.progress.seconds);
  CHECK(after.progress.cancelled == before.progress.cancelled);

  const auto species = [](const nse::app::SpeciesSnapshot &a,
                          const nse::app::SpeciesSnapshot &b) {
    CHECK(a.enabled == b.enabled);
    CHECK(a.cells == b.cells);
    CHECK(a.bins == b.bins);
    CHECK(a.flux == b.flux);
    CHECK(a.relative_error == b.relative_error);
    CHECK(a.dose_available == b.dose_available);
    CHECK(a.dose == b.dose);
  };
  species(after.photon, before.photon);
  species(after.neutron, before.neutron);
  species(after.electron, before.electron);

  CHECK(after.deposition_available == before.deposition_available);
  CHECK(after.deposited_MeV == before.deposited_MeV);
  CHECK(after.deposited_relative_error == before.deposited_relative_error);
  // THE FOM IS THE SENSITIVE ONE: it is computed from `progress.seconds`, so a
  // refresh that read the clock again rather than re-using the run's own
  // retained progress would move it and nothing else.
  CHECK(after.deposited_fom == before.deposited_fom);
  CHECK(after.deposited_max_score == before.deposited_max_score);
}

// A finished run over a mesh that is NOT a cube, so a row/column or axis
// mix-up in a refreshed picture cannot pass by symmetry.
Scenario oblong_mesh_cask(std::uint64_t histories = 16)
{
  Scenario scenario = nse_test_app::cask_scenario(histories);
  scenario.tallies.mesh.nx = 4;
  scenario.tallies.mesh.ny = 8;
  scenario.tallies.mesh.nz = 16;
  return scenario;
}

} // namespace

TEST_CASE("controller: a finished run refreshes the view its request asks for",
          "[app][controller][committed]")
{
  // WHAT G5 COULD NOT DO (G6-R4, C-D2). A slice, a display budget and a voxel
  // were answered only on an observer CALLBACK, and a finished run makes no
  // more of them - so moving a control after a run had ended changed the label
  // and the export and left the picture where it was. The controller owns the
  // compiled setup, the invariants and the retained progress, and after
  // `collect()` the worker is joined, which is the same precondition
  // `export_results` has read the master tallies under since G5c-D6.
  RunController controller(nse_test_app::repo_data_handle());
  controller.parameters().chunk = 8;
  REQUIRE(controller.start(oblong_mesh_cask()));
  REQUIRE(drain(controller));
  REQUIRE(controller.state() == RunState::finished);
  REQUIRE(controller.frame() != nullptr);
  CHECK_FALSE(controller.refresh_pending());

  const RunSnapshot before = *controller.frame();
  REQUIRE(before.mesh.available);
  CHECK(before.mesh.index == 8); // the z default, the middle of 16

  // THREE CONTROLS MOVED IN ONE FRAME, AND ONE REFRESH (C-D2): a hand moving an
  // axis, a plane and a voxel is one picture to build, not three.
  controller.request_mesh_slice(nse::sim::MeshAxis::x, 1);
  controller.request_display_budget(9);
  controller.select_mesh_voxel(5, 7);
  CHECK(controller.refresh_pending());
  CHECK(controller.refreshes() == 0);
  // ... and NOT UNTIL poll(), which is where every other collect-and-swap
  // happens and the one point at which no panel can be holding `frame()`.
  CHECK(controller.frame()->mesh.index == 8);

  controller.poll();
  CHECK_FALSE(controller.refresh_pending());
  // COUNTED, NOT ARGUED: three controls moved in one frame and the picture was
  // built once.
  CHECK(controller.refreshes() == 1);
  const RunSnapshot &after = *controller.frame();
  REQUIRE(after.mesh.available);
  CHECK(after.mesh.axis == nse::sim::MeshAxis::x);
  CHECK(after.mesh.index == 1);
  CHECK(after.mesh.rows == 8);  // ny
  CHECK(after.mesh.cols == 16); // nz
  CHECK(after.mesh.planes == 4);
  CHECK(after.mesh.sampled);
  CHECK(after.mesh.shown_rows * after.mesh.shown_cols <= 9);
  REQUIRE(after.mesh.selected.available);
  CHECK(after.mesh.selected.row == 5);
  CHECK(after.mesh.selected.col == 7);

  // THE RUN'S OWN NUMBERS DID NOT MOVE. It re-READS: it starts nothing,
  // re-runs nothing and folds nothing, so the spectra, the doses and the
  // diagnostics are the final callback's to the bit.
  check_run_numbers_unmoved(before, after);
  CHECK(controller.state() == RunState::finished);
  CHECK(controller.result().has_value());

  // A SECOND poll() WITH NOTHING ASKED CHANGES NOTHING, which is what keeps the
  // refresh a response to a request rather than a per-frame re-fill of a
  // finished run.
  const RunSnapshot refreshed = *controller.frame();
  controller.poll();
  CHECK(controller.refreshes() == 1);
  check_run_numbers_unmoved(refreshed, *controller.frame());
  CHECK(controller.frame()->mesh.index == 1);

  // AND AN OUT-OF-RANGE PLANE IS STILL ANSWERED rather than thrown, on this
  // side of the seam as on the other: an unavailable slice carrying the plane
  // count is what a panel clamps its box back into range with.
  controller.request_mesh_slice(nse::sim::MeshAxis::x, 40);
  controller.poll();
  CHECK_FALSE(controller.frame()->mesh.available);
  CHECK(controller.frame()->mesh.planes == 4);
  CHECK_FALSE(controller.frame()->mesh.selected.available);

  // AN AXIS CHANGE SPENDS THE VOXEL WHICHEVER CALL CARRIES IT (found reviewing
  // G6c). `request_mesh_axis` spent it and `request_mesh_slice` did not, so a
  // caller that moved both at once - which the picking seam G6e adds is exactly
  // the caller to do - carried a selection into a plane whose `row` and `col`
  // index different grid axes. The rule belongs to the AXIS, and this asserts
  // it at the door that did not have it.
  controller.request_mesh_slice(nse::sim::MeshAxis::x, 1);
  controller.select_mesh_voxel(5, 7);
  controller.poll();
  REQUIRE(controller.frame()->mesh.selected.available);
  controller.request_mesh_slice(nse::sim::MeshAxis::z, 3);
  CHECK_FALSE(controller.request().voxel.selected);
  controller.poll();
  REQUIRE(controller.frame()->mesh.available);
  CHECK(controller.frame()->mesh.axis == nse::sim::MeshAxis::z);
  CHECK_FALSE(controller.frame()->mesh.selected.available);

  // ... AND THE PLANE MOVING ALONG ONE AXIS DOES NOT, which is the other half
  // of the distinction: every plane of one stack indexes the same two grid
  // axes, so a crosshair holds still while a user steps through them.
  controller.select_mesh_voxel(2, 5);
  controller.request_mesh_slice(nse::sim::MeshAxis::z, 4);
  CHECK(controller.request().voxel.selected);
  controller.poll();
  REQUIRE(controller.frame()->mesh.selected.available);
  CHECK(controller.frame()->mesh.index == 4);
  CHECK(controller.frame()->mesh.selected.row == 2);
  CHECK(controller.frame()->mesh.selected.col == 5);
}

TEST_CASE("controller: a finished run refreshes the tracks its budget asks for",
          "[app][controller][committed]")
{
  // THE HALF OF C-D2 THAT SHIPPED WITHOUT A CASE (found reviewing G6c). The
  // committed cask records no tracks, so every controller case above runs with
  // a null recorder and the refresh's track path was never entered - while
  // docs/edge_cases.txt said it was pinned here. It is now.
  //
  // G6d's budget control is the consumer: a slider moved after a run has ended
  // has no callback to answer it, so the controller answers it off the run's
  // own recorder, which a collected run cannot change.
  nse::sim::Scenario scenario = oblong_mesh_cask();
  scenario.tracks.enabled = true;
  RunController controller(nse_test_app::repo_data_handle());
  controller.parameters().chunk = 8;
  REQUIRE(controller.start(scenario));
  REQUIRE(drain(controller));
  REQUIRE(controller.state() == RunState::finished);
  REQUIRE(controller.frame() != nullptr);
  REQUIRE(controller.frame()->has_tracks());

  const nse::app::TracksSnapshot &published = *controller.frame()->tracks;
  REQUIRE(published.complete);
  REQUIRE(published.total_tracks > 1);
  // The frozen set the budget below is measured against, and the run's own
  // numbers a track copy has no more licence to move than a mesh one does.
  const std::size_t total_tracks = published.total_tracks;
  const std::size_t total_vertices = published.total_vertices;
  const RunSnapshot run_before = *controller.frame();

  // A MESH CONTROL DOES NOT RE-TAKE THE VERTICES. The refresh is asked for by
  // whatever moved, and re-copying the picture for a plane change would be the
  // per-call cost G4-O4 warns about arriving on the UI thread. Asserted by
  // IDENTITY of the shared payload rather than by reading the code.
  const nse::app::TracksSnapshot *before = controller.frame()->tracks.get();
  controller.request_mesh_slice(nse::sim::MeshAxis::x, 1);
  controller.poll();
  CHECK(controller.frame()->tracks.get() == before);

  // THE BUDGET IS ANSWERED, AND THE TOTALS IT IS A PART OF SURVIVE IT (G4-D7's
  // rule, inherited): a picture showing 2 of however many says so.
  controller.request_track_budget(2);
  controller.poll();
  REQUIRE(controller.frame()->has_tracks());
  const nse::app::TracksSnapshot &capped = *controller.frame()->tracks;
  CHECK(capped.tracks.size() == 2);
  CHECK(capped.complete);
  CHECK(capped.total_tracks == total_tracks);
  CHECK(capped.total_vertices == total_vertices);
  // A PREFIX OF THE RECORDER'S OWN ORDER, with its vertices and nobody else's.
  std::size_t kept = 0;
  for(const auto &track : capped.tracks)
  {
    CHECK(track.first_vertex == kept);
    kept += track.vertex_count;
  }
  CHECK(capped.vertices.size() == kept);

  // AND A BUDGET LARGER THAN THE SET IS THE WHOLE SET, not a refusal.
  controller.request_track_budget(total_tracks + 100);
  controller.poll();
  CHECK(controller.frame()->tracks->tracks.size() == total_tracks);
  CHECK(controller.frame()->tracks->total_tracks == total_tracks);
  check_run_numbers_unmoved(run_before, *controller.frame());
}

TEST_CASE("controller: nothing refreshes a run that cannot be read",
          "[app][controller][committed]")
{
  SECTION("before there is a run at all")
  {
    RunController controller(nse_test_app::repo_data_handle());
    controller.request_mesh_slice(nse::sim::MeshAxis::x, 2);
    controller.select_mesh_voxel(1, 1);
    CHECK(controller.refresh_pending());
    controller.poll();
    // No frame, no publisher, no setup - and no throw. The request simply
    // stands until a run answers it.
    CHECK(controller.frame() == nullptr);
    CHECK(controller.refreshes() == 0);
    CHECK(controller.refresh_pending());
  }

  SECTION("a run that threw")
  {
    // A FAILED RUN REFRESHES NOTHING AND STAYS LABELLED FAILED. Its master
    // tallies hold however many chunks had merged, which is the FRAGMENT
    // `export_results` already refuses to write - and a fragment is not a
    // picture either. `chunk = 0` is the engine's own refusal, raised inside
    // the worker and rethrown from wait().
    RunController controller(nse_test_app::repo_data_handle());
    controller.parameters().chunk = 0;
    REQUIRE(controller.start(nse_test_app::cask_scenario(8)));
    REQUIRE(drain(controller));
    REQUIRE(controller.state() == RunState::failed);

    controller.request_mesh_slice(nse::sim::MeshAxis::x, 1);
    controller.poll();
    CHECK(controller.state() == RunState::failed);
    CHECK(controller.refreshes() == 0);
    CHECK_FALSE(controller.can_export());
    // The flag stands rather than being spent on a run that cannot answer it.
    CHECK(controller.refresh_pending());
  }

  SECTION("a scenario with no mesh")
  {
    Scenario scenario = nse_test_app::cask_scenario(8);
    scenario.tallies.mesh.enabled = false;
    RunController controller(nse_test_app::repo_data_handle());
    controller.parameters().chunk = 8;
    REQUIRE(controller.start(scenario));
    REQUIRE(drain(controller));
    REQUIRE(controller.frame() != nullptr);

    controller.select_mesh_voxel(0, 0);
    controller.poll();
    // Refreshed, and the answer is the same absence it was: a slice that is not
    // available and a voxel that is not selected, rather than zeros that look
    // like measurements.
    CHECK_FALSE(controller.refresh_pending());
    CHECK_FALSE(controller.frame()->mesh.available);
    CHECK(controller.frame()->mesh.planes == 0);
    CHECK_FALSE(controller.frame()->mesh.selected.available);
    CHECK(controller.frame()->photon.enabled);
  }

  SECTION("across a different run")
  {
    // A SELECTION NEVER CROSSES A SCENARIO. `discard_run()` spends the plane
    // (G5e's second review pass) and G6c spends the voxel with it, for the same
    // reason one level down: a voxel is an index into a plane of a mesh, and
    // the replacing file's mesh is a different one.
    RunController controller(nse_test_app::repo_data_handle());
    controller.parameters().chunk = 8;
    REQUIRE(controller.start(oblong_mesh_cask()));
    REQUIRE(drain(controller));
    controller.select_mesh_voxel(3, 3);
    controller.poll();
    REQUIRE(controller.frame()->mesh.selected.available);

    controller.discard_run();
    CHECK_FALSE(controller.request().voxel.selected);
    CHECK_FALSE(controller.refresh_pending());
    CHECK(controller.frame() == nullptr);
    // ... and the display budget STAYS, because it is a property of the window
    // rather than of the scenario.
    controller.request_display_budget(16);
    controller.discard_run();
    CHECK(controller.request().max_display_voxels == 16);
  }
}

TEST_CASE("controller: a cancelled run answers its controls too",
          "[app][controller][committed]")
{
  // A CANCEL IS A REAL RESULT OVER A PREFIX (G2-D8), so a stopped run is one a
  // user goes on exploring - which is the whole point of this part. The run is
  // asked for more histories than the case will wait for and stopped on the
  // next chunk boundary.
  RunController controller(nse_test_app::repo_data_handle());
  controller.parameters().chunk = 4;
  Scenario scenario = oblong_mesh_cask(1'000'000);
  REQUIRE(controller.start(std::move(scenario)));
  REQUIRE(nse_test_app::wait_compiling(controller));
  controller.request_stop();
  REQUIRE(drain(controller));
  REQUIRE(controller.state() == RunState::finished);
  REQUIRE(controller.result().has_value());
  CHECK(controller.result()->cancelled);
  REQUIRE(controller.frame() != nullptr);

  const RunSnapshot before = *controller.frame();
  controller.request_mesh_slice(nse::sim::MeshAxis::y, 2);
  controller.poll();
  const RunSnapshot &after = *controller.frame();
  REQUIRE(after.mesh.available);
  CHECK(after.mesh.axis == nse::sim::MeshAxis::y);
  CHECK(after.mesh.index == 2);
  // The cancelled run's own numbers - including that it WAS cancelled - are
  // untouched by the refresh.
  check_run_numbers_unmoved(before, after);
  CHECK(after.progress.cancelled);
}

TEST_CASE("controller: a refresh races a run that is completing",
          "[app][controller][threads][committed]")
{
  // THE PART'S REASON FOR THE TAG (C-D7), and it is the CONTROLLER's half of
  // it rather than the publisher's. What G6c adds is a UI-thread read of the
  // MASTER tallies - the objects a worker folds into under the merge lock -
  // fenced by nothing but `can_refresh()`, whose first clause is `!busy()`.
  // That fence is only ever tested at the moment it matters: the frame a run is
  // collected in, where `poll()` joins the worker and then, a few lines later,
  // reads what the worker was writing. So the loop below moves a control on
  // EVERY frame, which puts a refresh request outstanding at every poll
  // including that one, and TSan is the instrument that can say whether the
  // fence held.
  //
  // THE CONTROLLER IS STILL A ONE-THREAD OBJECT and this case does not pretend
  // otherwise: every call into it is made from this thread, exactly as a frame
  // loop makes them. The two threads are the frame loop and the run's own
  // workers, which is the only pair the design has. A case that drove the
  // controller from a second thread would be asserting a property it was never
  // built to have - the publisher is the object two threads touch, and its own
  // `[threads]` case covers that.
  // A HISTORY COUNT CHOSEN AGAINST THE JOB THIS CASE IS FOR. It carries
  // [threads], so it runs under TSan, where instrumented transport is a large
  // multiple of an ordinary run - and the interleaving under test is the FRAME
  // a run is collected in, which arrives once however many histories precede
  // it. Enough chunks to poll under (60 at chunk 4), and no more.
  RunController controller(nse_test_app::repo_data_handle());
  controller.parameters().chunk = 4;
  controller.parameters().threads = 3;
  REQUIRE(controller.start(oblong_mesh_cask(240)));

  // The frame loop, moving a control under every picture it takes. The
  // reader's verdict is ACCUMULATED rather than asserted per frame, the shape
  // the publisher's own threaded cases use: this loop spins as fast as a poll
  // takes, and a CHECK inside it would count hundreds of millions of
  // assertions to say one thing.
  std::string complaint;
  std::size_t inspected = 0;
  const auto started = std::chrono::steady_clock::now();
  for(std::size_t frames = 0; controller.busy(); ++frames)
  {
    controller.request_mesh_slice(nse::sim::MeshAxis::x, frames % 4);
    controller.select_mesh_voxel(frames % 8, frames % 16);
    controller.request_display_budget(9);
    controller.poll();
    if(const RunSnapshot *frame = controller.frame();
       frame != nullptr && frame->mesh.available)
    {
      // WHATEVER COMBINATION IT SAW, IT IS ONE SOMEBODY ASKED FOR: a slice that
      // is available is in range of its own plane count, and a selected voxel
      // is in range of the plane it was read in.
      ++inspected;
      if(complaint.empty() && frame->mesh.index >= frame->mesh.planes)
        complaint = "an available slice is out of its own plane count";
      if(complaint.empty() && frame->mesh.selected.available &&
         (frame->mesh.selected.row >= frame->mesh.rows ||
          frame->mesh.selected.col >= frame->mesh.cols))
        complaint = "a selected voxel is outside the plane it was read in";
      if(complaint.empty() &&
         frame->mesh.shown_rows * frame->mesh.shown_cols > 9)
        complaint = "more voxels shown than the budget allows";
    }
    const std::chrono::duration<double> elapsed =
        std::chrono::steady_clock::now() - started;
    if(elapsed.count() > 120.0)
    {
      controller.request_stop();
      break;
    }
  }
  REQUIRE(drain(controller));
  INFO("reader complaint: " << complaint);
  CHECK(complaint.empty());
  // Not vacuous: a loop that saw no picture would have checked nothing.
  CHECK(inspected > 0);

  // AND THE LAST REQUEST IS ANSWERED ONCE THE RUN HAS ENDED - the answer to
  // "the run completed between the request and the callback" (C-D2). The
  // requests above were made while the run was live, so the flag stood through
  // all of them and is spent exactly once here.
  controller.request_mesh_slice(nse::sim::MeshAxis::z, 3);
  controller.select_mesh_voxel(1, 2);
  controller.poll();
  REQUIRE(controller.frame() != nullptr);
  if(controller.state() == RunState::finished)
  {
    CHECK_FALSE(controller.refresh_pending());
    REQUIRE(controller.frame()->mesh.available);
    CHECK(controller.frame()->mesh.axis == nse::sim::MeshAxis::z);
    CHECK(controller.frame()->mesh.index == 3);
    REQUIRE(controller.frame()->mesh.selected.available);
    CHECK(controller.frame()->mesh.selected.row == 1);
    CHECK(controller.frame()->mesh.selected.col == 2);
  }
}

TEST_CASE("controller: GUI defaults to zero threads and compatibility chunk",
          "[app][controller]")
{
  const nse::app::RunParameters defaults;
  CHECK(defaults.threads == 0);
  CHECK(defaults.chunk == nse::sim::RunOptions{}.chunk);

  const RunController controller(nse_test_app::repo_data_handle());
  CHECK(controller.parameters().threads == 0);
  CHECK(controller.parameters().chunk == nse::sim::RunOptions{}.chunk);
}

TEST_CASE("controller: set_data updates handle while idle and is ignored "
          "while busy",
          "[app][controller][threads][committed]")
{
  RunController controller(nullptr);
  CHECK_FALSE(controller.start(nse_test_app::cask_scenario(8)));
  CHECK(controller.state() == RunState::failed);
  CHECK_FALSE(controller.message().empty());

  controller.set_data(nse_test_app::repo_data_handle());
  controller.parameters().chunk = 4;
  controller.parameters().threads = 2;
  REQUIRE(controller.start(nse_test_app::cask_scenario(1'000'000)));
  REQUIRE(controller.busy());

  // Ignored while busy() so the active compile/run cannot lose its data.
  controller.set_data(nullptr);
  REQUIRE(nse_test_app::wait_compiling(controller));
  controller.request_stop();
  REQUIRE(drain(controller));
  CHECK(controller.state() == RunState::finished);

  // Applied once idle.
  controller.set_data(nullptr);
  CHECK_FALSE(controller.start(nse_test_app::cask_scenario(8)));
  CHECK(controller.state() == RunState::failed);
}

TEST_CASE("controller: async compile handles background failure, stop, apply, "
          "and discard",
          "[app][controller][threads][committed]")
{
  SECTION("background compile failure surfaces via poll")
  {
    RunController controller(nse_test_app::repo_data_handle());
    // Passes validate() (positive finite energy) and throws inside compile()
    // because 200 MeV exceeds the bound photon library ceiling.
    Scenario bad_compile = nse_test_app::cask_scenario(8);
    bad_compile.source.species = nse::transport::ParticleType::photon;
    bad_compile.source.spectrum = nse::sim::SpectrumKind::mono;
    bad_compile.source.energy_MeV = 200.0;
    bad_compile.physics.neutrons = false;

    REQUIRE(controller.start(bad_compile));
    CHECK(controller.state() == RunState::compiling);
    REQUIRE(nse_test_app::wait_compiling(controller));
    CHECK(controller.state() == RunState::failed);
    CHECK_FALSE(controller.message().empty());
    CHECK(controller.setup() == nullptr);
    CHECK_FALSE(controller.results_stale(bad_compile));
  }

  SECTION("request_stop during compiling resets to idle")
  {
    RunController controller(nse_test_app::repo_data_handle());
    REQUIRE(controller.start(nse_test_app::cask_scenario(1'000'000)));
    CHECK(controller.state() == RunState::compiling);
    controller.request_stop();
    CHECK(controller.state() == RunState::cancelling);
    REQUIRE(drain(controller));
    CHECK(controller.state() == RunState::idle);
    CHECK(controller.setup() == nullptr);
    CHECK_FALSE(controller.result().has_value());
  }

  SECTION("request_apply during compiling starts replacement scenario")
  {
    RunController controller(nse_test_app::repo_data_handle());
    controller.parameters().chunk = 4;
    controller.parameters().threads = 2;
    REQUIRE(controller.start(nse_test_app::cask_scenario(1'000'000)));
    CHECK(controller.state() == RunState::compiling);

    Scenario replacement = nse_test_app::cask_scenario(8);
    replacement.name = "applied-during-compile";
    controller.request_apply(replacement);
    CHECK(controller.apply_pending());
    CHECK(controller.state() == RunState::cancelling);

    REQUIRE(drain(controller));
    CHECK_FALSE(controller.apply_pending());
    CHECK(controller.state() == RunState::finished);
    REQUIRE(controller.setup() != nullptr);
    CHECK(controller.setup()->scenario().name == "applied-during-compile");
    REQUIRE(controller.result().has_value());
    CHECK(controller.result()->histories == 8);
  }

  SECTION("discard_run during compiling resets cleanly to idle")
  {
    RunController controller(nse_test_app::repo_data_handle());
    REQUIRE(controller.start(nse_test_app::cask_scenario(1'000'000)));
    CHECK(controller.state() == RunState::compiling);

    controller.discard_run();
    CHECK(controller.discard_pending());
    CHECK(controller.state() == RunState::cancelling);
    REQUIRE(drain(controller));
    CHECK_FALSE(controller.discard_pending());
    CHECK(controller.state() == RunState::idle);
    CHECK(controller.setup() == nullptr);
    CHECK_FALSE(controller.result().has_value());
  }
}

TEST_CASE("controller: live_view tracks ticking clock, simulated rates, "
          "discard, and staleness",
          "[app][controller][threads][committed]")
{
  const Scenario scenario = nse_test_app::cask_scenario(1'000'000);
  Scenario edited = scenario;
  edited.histories = 64;

  RunController controller(nse_test_app::repo_data_handle());
  CHECK_FALSE(controller.results_stale(scenario));
  CHECK(controller.live_view(scenario).state == RunState::idle);
  CHECK_FALSE(controller.live_view(scenario).stale);

  // Large chunk ensures simulated counts advance well before chunk 0 merges.
  controller.parameters().chunk = 512;
  controller.parameters().threads = 2;
  REQUIRE(controller.start(scenario));
  CHECK(controller.state() == RunState::compiling);
  CHECK_FALSE(controller.results_stale(scenario));
  CHECK(controller.results_stale(edited));

  const nse::app::LiveRunView compiling_view = controller.live_view(edited);
  CHECK(compiling_view.state == RunState::compiling);
  CHECK(compiling_view.stale);
  CHECK(compiling_view.counts.histories_requested == scenario.histories);
  CHECK(compiling_view.counts.chunks_total ==
        nse::sim::chunk_count(scenario.histories, 512));

  REQUIRE(nse_test_app::wait_compiling(controller));

  nse::app::LiveRunView mid_chunk{};
  bool saw_mid_chunk = false;
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(60);
  while(std::chrono::steady_clock::now() < deadline && controller.busy())
  {
    controller.poll();
    mid_chunk = controller.live_view(scenario);
    if(mid_chunk.counts.histories_simulated > 0 &&
       mid_chunk.counts.histories_merged == 0 &&
       mid_chunk.live_elapsed_seconds > 0.0)
    {
      saw_mid_chunk = true;
      break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }

  REQUIRE(saw_mid_chunk);
  CHECK(mid_chunk.state == RunState::running);
  CHECK_FALSE(mid_chunk.stale);
  CHECK(mid_chunk.live_elapsed_seconds > 0.0);
  CHECK(mid_chunk.simulated_rates.rate_available);
  CHECK(mid_chunk.simulated_rates.histories_per_second > 0.0);
  CHECK(mid_chunk.simulated_rates.eta_available);
  CHECK_FALSE(mid_chunk.merged_rates.rate_available);

  // discard_run() fast-aborts the 512-history chunk rather than waiting it out.
  controller.discard_run();
  CHECK(controller.discard_pending());
  CHECK(controller.state() == RunState::cancelling);
  REQUIRE(drain(controller));
  CHECK(controller.state() == RunState::idle);
  CHECK_FALSE(controller.results_stale(scenario));

  // Verify live_view() once a short run completes cleanly.
  const Scenario short_run = nse_test_app::cask_scenario(8);
  controller.parameters().chunk = 8;
  REQUIRE(controller.start(short_run));
  REQUIRE(drain(controller));
  REQUIRE(controller.state() == RunState::finished);
  REQUIRE(controller.result().has_value());

  const nse::app::LiveRunView finished_view = controller.live_view(edited);
  CHECK(finished_view.state == RunState::finished);
  CHECK(finished_view.stale);
  CHECK_FALSE(controller.results_stale(short_run));
  CHECK(finished_view.live_elapsed_seconds == controller.result()->seconds);
  CHECK(finished_view.counts.histories_simulated == 8);
  CHECK(finished_view.counts.histories_merged == 8);
  CHECK(finished_view.counts.active_workers == 0);
}

TEST_CASE("controller: request_stop retains prefix-exact RunResult",
          "[app][controller][threads][committed]")
{
  RunController cancelled_ctrl(nse_test_app::repo_data_handle());
  cancelled_ctrl.parameters().chunk = 4;
  cancelled_ctrl.parameters().threads = 2;
  REQUIRE(cancelled_ctrl.start(nse_test_app::cask_scenario(1'000'000)));
  REQUIRE(nse_test_app::wait_compiling(cancelled_ctrl));

  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(60);
  while(cancelled_ctrl.progress().chunks_done == 0 && cancelled_ctrl.busy() &&
        std::chrono::steady_clock::now() < deadline)
  {
    cancelled_ctrl.poll();
    std::this_thread::yield();
  }
  REQUIRE(cancelled_ctrl.progress().chunks_done >= 1);

  cancelled_ctrl.request_stop();
  REQUIRE(drain(cancelled_ctrl));
  REQUIRE(cancelled_ctrl.state() == RunState::finished);
  REQUIRE(cancelled_ctrl.result().has_value());
  CHECK(cancelled_ctrl.result()->cancelled);
  const std::uint64_t completed = cancelled_ctrl.result()->histories;
  REQUIRE(completed > 0);
  REQUIRE(completed < 1'000'000);
  CHECK(completed % 4 == 0);

  // Prefix identity (V-P9d): an uncancelled run of `completed` histories at the
  // same chunk gives bit-identical moments.
  RunController prefix_ctrl(nse_test_app::repo_data_handle());
  prefix_ctrl.parameters().chunk = 4;
  prefix_ctrl.parameters().threads = 2;
  REQUIRE(prefix_ctrl.start(nse_test_app::cask_scenario(completed)));
  REQUIRE(drain(prefix_ctrl));
  REQUIRE(prefix_ctrl.result().has_value());
  CHECK_FALSE(prefix_ctrl.result()->cancelled);
  CHECK(cancelled_ctrl.result()->mean_deposited_energy ==
        prefix_ctrl.result()->mean_deposited_energy);
  REQUIRE(cancelled_ctrl.frame() != nullptr);
  REQUIRE(prefix_ctrl.frame() != nullptr);
  CHECK(cancelled_ctrl.frame()->neutron.flux ==
        prefix_ctrl.frame()->neutron.flux);
}

TEST_CASE("controller: request_stop halts a run even when all chunks are "
          "already claimed",
          "[app][controller][threads][committed]")
{
  RunController controller(nse_test_app::repo_data_handle());
  controller.parameters().chunk = 1024;
  controller.parameters().threads = 2;
  REQUIRE(controller.start(nse_test_app::cask_scenario(2000)));
  REQUIRE(nse_test_app::wait_compiling(controller));

  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(60);
  while(controller.busy() && std::chrono::steady_clock::now() < deadline)
  {
    controller.poll();
    const nse::app::LiveRunView live = controller.live_view();
    if(live.counts.chunks_claimed == 2 && live.counts.histories_simulated > 0)
      break;
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }

  REQUIRE(controller.busy());
  REQUIRE(controller.live_view().counts.chunks_claimed == 2);
  REQUIRE(controller.live_view().counts.histories_simulated > 0);

  controller.request_stop();
  CHECK(controller.state() == RunState::cancelling);
  CHECK(controller.live_view().cancelled);

  REQUIRE(drain(controller));
  REQUIRE(controller.state() == RunState::finished);
  REQUIRE(controller.result().has_value());
  CHECK(controller.result()->cancelled);
  CHECK(controller.result()->histories < 2000);
  CHECK(controller.result()->histories % 1024 == 0);

  const nse::app::LiveRunView finished = controller.live_view();
  CHECK(finished.cancelled);
  CHECK(finished.counts.histories_simulated == controller.result()->histories);
  CHECK(finished.counts.histories_merged == controller.result()->histories);
}

TEST_CASE("controller: results_stale ignores scenario name edits while "
          "tracking physics changes",
          "[app][controller][committed]")
{
  RunController controller(nse_test_app::repo_data_handle());
  controller.parameters().chunk = 8;
  const Scenario base = nse_test_app::cask_scenario(8);
  REQUIRE(controller.start(base));
  REQUIRE(drain(controller));
  REQUIRE(controller.state() == RunState::finished);

  Scenario renamed = base;
  renamed.name = "Renamed Cask Scenario";
  CHECK_FALSE(controller.results_stale(renamed));

  Scenario edited_histories = renamed;
  edited_histories.histories = 16;
  CHECK(controller.results_stale(edited_histories));

  Scenario edited_physics = renamed;
  edited_physics.physics.photon_cascade = !base.physics.photon_cascade;
  CHECK(controller.results_stale(edited_physics));

  Scenario edited_geometry = renamed;
  edited_geometry.shells.front().outer_radius_cm += 1.0;
  CHECK(controller.results_stale(edited_geometry));
}

TEST_CASE("controller: resolve_primary_run_control selects adaptive action "
          "and disable reasons",
          "[app][controller]")
{
  using nse::app::PrimaryRunAction;
  using nse::app::PrimaryRunControl;
  using nse::app::resolve_primary_run_control;

  // Idle, ready -> Run.
  {
    const PrimaryRunControl c = resolve_primary_run_control(
        false, true, true, "", false, false, false, false, false);
    CHECK(c.action == PrimaryRunAction::run);
    CHECK(std::string(c.label) == "Run");
    CHECK(c.enabled);
  }

  // Finished + stale -> Re-run.
  {
    const PrimaryRunControl c = resolve_primary_run_control(
        false, true, true, "", false, false, false, true, true);
    CHECK(c.action == PrimaryRunAction::rerun);
    CHECK(std::string(c.label) == "Re-run");
    CHECK(c.enabled);
  }

  // Busy + stale -> Restart with edits.
  {
    const PrimaryRunControl c = resolve_primary_run_control(
        false, true, true, "", false, true, false, true, true);
    CHECK(c.action == PrimaryRunAction::restart);
    CHECK(std::string(c.label) == "Restart with edits");
    CHECK(c.enabled);
  }

  // Busy + not stale -> disabled with "Already running."
  {
    const PrimaryRunControl c = resolve_primary_run_control(
        false, true, true, "", false, true, false, false, false);
    CHECK(c.action == PrimaryRunAction::run);
    CHECK_FALSE(c.enabled);
    CHECK(c.tooltip == "Already running.");
  }

  // Apply pending -> disabled.
  {
    const PrimaryRunControl c = resolve_primary_run_control(
        false, true, true, "", false, true, true, true, true);
    CHECK_FALSE(c.enabled);
    CHECK(c.tooltip == "Restart already pending.");
  }

  // Invalid numeric input -> disabled even when runnable == true.
  {
    const PrimaryRunControl c = resolve_primary_run_control(
        false, true, true, "", true, false, false, true, true);
    CHECK_FALSE(c.enabled);
    CHECK(c.tooltip == "Fix invalid numeric input before running.");
  }

  // Data loading / validation / footprint refusals.
  {
    const PrimaryRunControl loading = resolve_primary_run_control(
        true, true, true, "", false, false, false, false, false);
    CHECK_FALSE(loading.enabled);
    CHECK(loading.tooltip == "Waiting for nuclear data to finish loading.");

    const PrimaryRunControl invalid = resolve_primary_run_control(
        false, false, true, "", false, false, false, false, false);
    CHECK_FALSE(invalid.enabled);
    CHECK(invalid.tooltip == "Fix validation issues before running.");

    const PrimaryRunControl over = resolve_primary_run_control(
        false, true, false, "Estimated footprint 8 GiB exceeds 4 GiB.", false,
        false, false, false, false);
    CHECK_FALSE(over.enabled);
    CHECK(over.tooltip == "Estimated footprint 8 GiB exceeds 4 GiB.");
  }
}
