// The edit model, its reader and its two message lists (Phase 9 G5d A9).
//
// THREE CLAIMS ARE UNDER TEST HERE and they are worth naming, because two of
// them are refusals that only ever fire on a keystroke:
//
//   * EVERY NUMERIC BOX IN THE APP REFUSES WHAT `refuse_parameters` REFUSES, AT
//     THE BOX (G5d-D3). ImGui's U64 box read a typed "-1" as
//     18446744073709551615 and the threads box CLAMPED one to 0, which means
//     "every core" - two of G5b's review findings, both booked here by name.
//     Neither is a clamp now and neither is a wrap: the reader says why, and
//     the model keeps the value it had;
//   * THE WORKING SCENARIO IS THE MODEL'S (G5d-D1), so an edit cannot reach a
//     run already going. The four `[threads]` cases at the foot of this file
//     are that claim driven rather than argued - Apply while running, the
//     scenario replaced under a live run, cancel-then-apply-then-run-again, and
//     the model destroyed with an edit outstanding;
//   * A MACHINE PROBLEM IS NOT A TYPING MISTAKE (G5d-D4). validate() consults
//     the DataSet "only for availability questions", and the model reads that
//     distinction out into two lists: Run is greyed on the first alone.
//
// THE COMMITTED CASK IS THE FIXTURE, as everywhere else in this directory, and
// the history counts are chosen against its ~25 ms a history: the cases that
// drive a run to completion use tens, and the ones about a run STILL GOING use
// a count nothing can reach and end on the next chunk boundary.

#include "app_run_fixture.hpp"
#include "edit_model.hpp"
#include "run_controller.hpp"

#include "nse/data/data_set.hpp"
#include "nse/sim/run_options.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <limits>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using nse::app::EditModel;
using nse::app::NumberBox;
using nse::app::NumberBoxes;
using nse::app::NumberRead;
using nse::app::RunController;
using nse::app::RunState;
using nse::sim::Scenario;

namespace
{

using nse_test_app::drain;

// A data directory that was never created, UNDER THE REPOSITORY'S OWN data/
// rather than in the system temp directory: /tmp is shared, so a name there is
// one any other process can create underneath a REQUIRE.
std::filesystem::path absent_data_dir()
{
  return std::filesystem::path(NSE_TEST_DATA_DIR) / "nse-no-such-data-dir";
}

// Run until the controller reports it is transporting, or give up. The runaway
// guard is `drain`'s argument: a case that hung would cost a whole CI job.
bool wait_for_progress(RunController &controller)
{
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(60);
  while(controller.progress().histories_done == 0 && controller.busy() &&
        std::chrono::steady_clock::now() < deadline)
  {
    controller.poll();
    std::this_thread::yield();
  }
  return controller.progress().histories_done > 0;
}

} // namespace

TEST_CASE("edit model: a count box refuses what it cannot read", "[app][edit]")
{
  std::uint64_t value = 7;

  SECTION("a leading minus is refused, not wrapped")
  {
    // WHAT AN ImGui U64 BOX USED TO DO WITH THIS EXACT TEXT: parse it with
    // sscanf("%llu") and hand back 18446744073709551615.
    const NumberRead read = nse::app::read_u64("-1", value);
    CHECK_FALSE(read.ok);
    CHECK(read.message.find("negative") != std::string::npos);
    CHECK(value == 7); // the model is not written while the text does not read
  }

  SECTION("empty is a message rather than a zero")
  {
    const NumberRead read = nse::app::read_u64("", value);
    CHECK_FALSE(read.ok);
    CHECK_FALSE(read.message.empty());
    CHECK(value == 7);
  }

  SECTION("trailing rubbish is refused rather than truncated")
  {
    const NumberRead read = nse::app::read_u64("12x", value);
    CHECK_FALSE(read.ok);
    CHECK(read.message.find("trailing") != std::string::npos);
    CHECK(value == 7);
  }

  SECTION("past the top of the type is refused rather than saturated")
  {
    // strtoull SUBSTITUTES ULLONG_MAX here and sets ERANGE, which is the
    // silently-substituted value this project turns down everywhere in its
    // input handling.
    const NumberRead read =
        nse::app::read_u64("18446744073709551616", value); // 2^64
    CHECK_FALSE(read.ok);
    CHECK(read.message.find("larger") != std::string::npos);
    CHECK(value == 7);
  }

  SECTION("the largest value a box can hold reads")
  {
    const NumberRead read = nse::app::read_u64("18446744073709551615", value);
    CHECK(read.ok);
    CHECK(read.message.empty());
    CHECK(value == std::numeric_limits<std::uint64_t>::max());
  }

  SECTION("surrounding space is the user's typing, not their intent")
  {
    const NumberRead read = nse::app::read_u64("  1024  ", value);
    CHECK(read.ok);
    CHECK(value == 1024);
  }
}

TEST_CASE("edit model: a threads box refuses a negative rather than making it "
          "every core",
          "[app][edit]")
{
  // G5b's OTHER deferred finding, and it is the same defect wearing the
  // opposite sign: the panel used to CLAMP a negative to 0, and 0 means "every
  // core" (reduction_workers). A value the user did not type, chosen for them.
  unsigned threads = 4;
  const NumberRead negative = nse::app::read_unsigned("-1", threads);
  CHECK_FALSE(negative.ok);
  CHECK(threads == 4);

  // AND REFUSED RATHER THAN TRUNCATED at the narrower type: taking the low bits
  // of a number that does not fit is the same substitution one width down.
  unsigned narrow = 4;
  const NumberRead wide = nse::app::read_unsigned("4294967296", narrow); // 2^32
  CHECK_FALSE(wide.ok);
  CHECK(narrow == 4);

  CHECK(nse::app::read_unsigned("0", threads).ok);
  CHECK(threads == 0); // typed on purpose, which is what "every core" is

  std::size_t voxels = 8;
  CHECK_FALSE(nse::app::read_size("-2", voxels).ok);
  CHECK(voxels == 8);
  CHECK(nse::app::read_size("64", voxels).ok);
  CHECK(voxels == 64);
}

TEST_CASE("edit model: a measurement box takes a minus sign and refuses the "
          "rest",
          "[app][edit]")
{
  // THE ONE PLACE A MINUS IS LEGITIMATE. A box corner at -50 cm and a source at
  // z = -3 are ordinary values, which is why the double reader is a different
  // function rather than the same one with a flag.
  double value = 1.0;
  REQUIRE(nse::app::read_double("-50", value).ok);
  CHECK(value == -50.0);
  REQUIRE(nse::app::read_double("6.25e-3", value).ok);
  CHECK(value == 6.25e-3);

  value = 1.0;
  CHECK_FALSE(nse::app::read_double("", value).ok);
  CHECK_FALSE(nse::app::read_double("abc", value).ok);
  CHECK_FALSE(nse::app::read_double("1.5 cm", value).ok);
  // A MAGNITUDE NO DOUBLE HOLDS, and the two non-finite spellings a box is the
  // only way to type: validate() refuses a non-finite in every field that
  // carries one (R17, R25, R28) because no scenario file can spell it, so the
  // box refuses it where it is typed.
  CHECK_FALSE(nse::app::read_double("1e999", value).ok);
  CHECK_FALSE(nse::app::read_double("inf", value).ok);
  CHECK_FALSE(nse::app::read_double("nan", value).ok);
  CHECK(value == 1.0);
}

TEST_CASE("edit model: the text a box starts from reads back as the same "
          "number",
          "[app][edit]")
{
  // THE PROPERTY THAT MAKES A BOX SAFE TO TAB THROUGH: the model's value is
  // rendered, and reading that text back gives the identical bits. Without it,
  // clicking into a field and out again would quietly round a scenario.
  for(const double original : {0.1, 1.0 / 3.0, 1e-300, 1.7976931348623157e308,
                               -6.02214076e23, 0.0, -0.0})
  {
    double round_tripped = 42.0;
    const std::string text = nse::app::number_text(original);
    INFO("text: " << text);
    REQUIRE(nse::app::read_double(text, round_tripped).ok);
    CHECK(round_tripped == original);
  }

  std::uint64_t count = 0;
  const std::uint64_t big = std::numeric_limits<std::uint64_t>::max();
  REQUIRE(nse::app::read_u64(nse::app::number_text(big), count).ok);
  CHECK(count == big);

  // AND THE BOX ITSELF CARRIES THE TEXT, terminated, whatever it was handed.
  // Reached through a `BoxScope` because that is the only way to a box since
  // G5e-D3 - the scope is what ties one to the scenario it was typed against.
  EditModel model(nse_test_app::repo_data_handle(),
                  nse_test_app::cask_scenario());
  NumberBoxes boxes;
  const nse::app::BoxScope scope(boxes, model);
  NumberBox &box = scope.box("histories");
  box.set("123456");
  CHECK(box.view() == "123456");
  box.set("");
  CHECK(box.view().empty());
  // The same key is the same box: a panel's buffer survives the frame.
  scope.box("histories").set("77");
  CHECK(scope.box("histories").view() == "77");
  CHECK(scope.box("seed").view().empty());
}

TEST_CASE("edit model: a replaced scenario forgets every box", "[app][edit]")
{
  // G5e-D3, AND THE FAILURE IT IS AGAINST. `prepare()` re-seeds a box from the
  // model only when it is NEITHER focused NOR refusing, which is the whole of
  // "a refused keystroke leaves the field alone" - so a box holding "12abc"
  // keeps that text and its message indefinitely. Open, New and Revert change
  // EVERY field at once, across five panels that each hold a private
  // `NumberBoxes`, and there is no call that reaches all of them: without this
  // the refusal typed against one file would sit against the next one.
  EditModel model(nse_test_app::repo_data_handle(),
                  nse_test_app::cask_scenario());
  NumberBoxes boxes;

  const std::uint64_t first = model.generation();
  {
    const nse::app::BoxScope scope(boxes, model);
    scope.box("##r_out0").set("12abc");
    scope.box("##r_out0").message = "is not a number.";
    CHECK(scope.box("##r_out0").view() == "12abc");
  }

  // AN ORDINARY EDIT IS NOT A REPLACEMENT: the box over the field a user is
  // typing in must keep what they typed, which is what the generation NOT
  // moving here means.
  model.edit().histories = 99;
  CHECK(model.generation() == first);
  {
    const nse::app::BoxScope scope(boxes, model);
    CHECK(scope.box("##r_out0").view() == "12abc");
    CHECK_FALSE(scope.box("##r_out0").message.empty());
  }

  // A DIFFERENT SCENARIO ENTIRELY - what Open does - and the box is gone with
  // its message.
  model.replace(nse_test_app::cask_scenario(16));
  CHECK(model.generation() != first);
  {
    const nse::app::BoxScope scope(boxes, model);
    CHECK(scope.box("##r_out0").view().empty());
    CHECK(scope.box("##r_out0").message.empty());
  }

  // AND SO DOES REVERT, the other call that changes every field at once.
  const std::uint64_t second = model.generation();
  {
    const nse::app::BoxScope scope(boxes, model);
    scope.box("##half_h0").set("oops");
    scope.box("##half_h0").message = "is not a number.";
  }
  model.revert();
  CHECK(model.generation() != second);
  {
    const nse::app::BoxScope scope(boxes, model);
    CHECK(scope.box("##half_h0").view().empty());
    CHECK(scope.box("##half_h0").message.empty());
  }
}

TEST_CASE("edit model: the working scenario is the model's, and dirty is "
          "against the last save",
          "[app][edit][committed]")
{
  EditModel model(nse_test_app::repo_data_handle(),
                  nse_test_app::cask_scenario(8));
  CHECK_FALSE(model.dirty());
  CHECK(model.scenario() == model.saved());

  model.edit().histories = 64;
  CHECK(model.dirty());
  CHECK(model.scenario().histories == 64);
  CHECK(model.saved().histories == 8); // the file's value, untouched

  // REVERT IS AGAINST THE SAVED VALUE, which is the whole reason the flag is
  // computed that way rather than against whatever is running.
  model.revert();
  CHECK_FALSE(model.dirty());
  CHECK(model.scenario().histories == 8);

  model.edit().histories = 64;
  model.mark_saved();
  CHECK_FALSE(model.dirty());
  CHECK(model.saved().histories == 64);

  // A different scenario entirely arrives SAVED, because it is what a file
  // says (A12's Open takes this path).
  Scenario other = nse_test_app::cask_scenario(2);
  other.name = "other";
  model.replace(other);
  CHECK_FALSE(model.dirty());
  CHECK(model.scenario().name == "other");
}

TEST_CASE("edit model: validation is live, and it is the engine's own",
          "[app][edit][committed]")
{
  EditModel model(nse_test_app::repo_data_handle(),
                  nse_test_app::cask_scenario(8));
  CHECK(model.problems().empty());
  CHECK(model.runnable());

  // A TYPING MISTAKE, of the kind D11 asks Apply to be greyed on.
  REQUIRE_FALSE(model.scenario().shells.empty());
  model.edit().shells.front().outer_radius_cm = 0.0;
  model.refresh();
  CHECK_FALSE(model.problems().empty());
  CHECK_FALSE(model.runnable());

  // AND IT IS validate()'s OWN LIST, not a paraphrase: the same scenario put
  // to the engine gives the same messages in the same order.
  const std::vector<std::string> engine =
      nse::sim::validate(model.scenario(), nse_test_app::repo_data());
  CHECK(model.problems() == engine);

  model.revert();
  CHECK(model.problems().empty());
  CHECK(model.runnable());
}

TEST_CASE("edit model: a machine problem is not a typing mistake",
          "[app][edit][committed]")
{
  // G5d-D4, driven in the configuration it exists for: the app-smoke job's
  // second arm, where the data directory does not exist and EVERY scenario
  // carries availability messages.
  const std::filesystem::path absent = absent_data_dir();
  REQUIRE_FALSE(std::filesystem::exists(absent));
  auto data = std::make_shared<const nse::data::DataSet>(absent);

  EditModel model(data, nse_test_app::cask_scenario(8));
  // The committed cask is a perfectly good scenario; what it cannot get here
  // is data. So the second list is not empty and the first one is.
  CHECK_FALSE(model.unavailable().empty());
  CHECK(model.problems().empty());
  // AND RUN IS NOT GREYED FOR IT: a library that did not load is refused by
  // compile(), through the controller's message, which is where G5-D4 puts
  // every engine failure.
  CHECK(model.runnable());

  // BOTH LISTS TOGETHER ARE validate()'s, exactly - nothing is dropped in the
  // split and nothing is invented by it.
  std::vector<std::string> both = model.problems();
  both.insert(both.end(), model.unavailable().begin(),
              model.unavailable().end());
  const std::vector<std::string> engine =
      nse::sim::validate(model.scenario(), *data);
  CHECK(both.size() == engine.size());
  for(const std::string &message : engine)
  {
    INFO("message: " << message);
    const bool availability = nse::app::is_availability_message(message);
    const std::vector<std::string> &expected =
        availability ? model.unavailable() : model.problems();
    CHECK(std::find(expected.begin(), expected.end(), message) !=
          expected.end());
  }

  // AND THE TWO KINDS SIDE BY SIDE, which is the sentence the split exists to
  // stop being one list: a typing mistake and a missing library at once.
  model.edit().shells.front().outer_radius_cm = 0.0;
  model.refresh();
  CHECK_FALSE(model.problems().empty());
  CHECK_FALSE(model.unavailable().empty());
  CHECK_FALSE(model.runnable());
}

TEST_CASE("edit model: a complete data set has nothing to be unavailable",
          "[app][edit][committed]")
{
  // THE OTHER SIDE OF THE SPLIT, and the reason it is exact where it matters:
  // every library in the repository's data directory opens, so no rule that
  // consults the DataSet can fire and the availability list is empty by
  // construction rather than by matching a sentence.
  EditModel model(nse_test_app::repo_data_handle(),
                  nse_test_app::cask_scenario(8));
  CHECK(model.unavailable().empty());

  // Including for a scenario that asks for everything at once.
  model.edit().physics.neutrons = true;
  model.edit().physics.photon_cascade = true;
  model.edit().physics.coupling = nse::sim::CouplingMode::coupled;
  model.refresh();
  CHECK(model.unavailable().empty());
}

TEST_CASE("edit model: a run takes the scenario by value, so an edit cannot "
          "reach it",
          "[app][edit][committed]")
{
  // G5d-D1's headline, driven with no threads in sight: what start() compiled
  // is what start() was handed, and the model moving afterwards moves nothing
  // the run holds.
  EditModel model(nse_test_app::repo_data_handle(),
                  nse_test_app::cask_scenario(8));
  RunController controller(nse_test_app::repo_data_handle());

  REQUIRE(controller.start(model.scenario()));
  model.edit().histories = 4096;
  model.edit().name = "edited";
  REQUIRE(drain(controller));
  REQUIRE(controller.state() == RunState::finished);
  REQUIRE(controller.setup() != nullptr);
  CHECK(controller.setup()->scenario().histories == 8);
  CHECK(controller.setup()->scenario().name != "edited");
  REQUIRE(controller.result().has_value());
  CHECK(controller.result()->histories == 8);

  // AND THE NEXT RUN IS THE EDITED ONE, recompiled because the scenario moved
  // rather than because anything kept a flag saying so.
  model.edit().histories = 16;
  REQUIRE(controller.start(model.scenario()));
  REQUIRE(drain(controller));
  REQUIRE(controller.state() == RunState::finished);
  CHECK(controller.setup()->scenario().name == "edited");
  CHECK(controller.result()->histories == 16);
}

TEST_CASE("edit model: Apply stops the run and starts the edited scenario",
          "[app][edit][threads]")
{
  // THE SEQUENCE, IN ORDER, WITH NOTHING REPLACED UNDER A LIVE WORKER (G5-D5).
  // A history count nothing can reach, so "while it is running" is a fact
  // rather than a hope; the cancel lands on the next chunk boundary, so this
  // costs one chunk of 8.
  constexpr std::uint64_t kUnreachable = 100000;
  EditModel model(nse_test_app::repo_data_handle(),
                  nse_test_app::cask_scenario(kUnreachable));
  RunController controller(nse_test_app::repo_data_handle());
  controller.parameters().chunk = 8;
  controller.parameters().threads = 2;

  REQUIRE(controller.start(model.scenario()));
  REQUIRE(wait_for_progress(controller));

  // The edit lands in the model while the worker is going, and reaches nothing
  // it holds - which is what makes the model the PENDING scenario D11 asks for
  // rather than a second buffer.
  model.edit().histories = 16;
  model.edit().name = "applied";
  CHECK(controller.setup()->scenario().histories == kUnreachable);

  controller.request_apply(model.scenario());
  CHECK(controller.apply_pending());
  CHECK(controller.state() == RunState::cancelling);
  // The old run is still the one in flight: Apply cancels, it does not replace.
  CHECK(controller.setup()->scenario().histories == kUnreachable);

  // The frame loop takes it from here: poll() collects the cancelled run and
  // starts the new one in the frame the old one ends in.
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(120);
  while((controller.apply_pending() || controller.setup() == nullptr ||
         controller.setup()->scenario().histories == kUnreachable) &&
        std::chrono::steady_clock::now() < deadline)
  {
    controller.poll();
    std::this_thread::yield();
  }
  REQUIRE_FALSE(controller.apply_pending());
  REQUIRE(drain(controller));

  CHECK(controller.state() == RunState::finished);
  CHECK(controller.message().empty());
  REQUIRE(controller.setup() != nullptr);
  CHECK(controller.setup()->scenario().name == "applied");
  REQUIRE(controller.result().has_value());
  CHECK(controller.result()->histories == 16);
  CHECK_FALSE(controller.result()->cancelled);
}

TEST_CASE("edit model: the scenario replaced under a live run is the model's, "
          "not the run's",
          "[app][edit][threads]")
{
  // WHAT G5e's OPEN WILL TAKE, booked here rather than at A12 because the
  // dangerous half is the run, not the file: replacing the whole working
  // scenario mid-run must leave the worker's compiled setup exactly where it
  // was, and the run must finish as itself.
  constexpr std::uint64_t kHistories = 32;
  EditModel model(nse_test_app::repo_data_handle(),
                  nse_test_app::cask_scenario(kHistories));
  RunController controller(nse_test_app::repo_data_handle());
  controller.parameters().chunk = 4;
  controller.parameters().threads = 2;

  REQUIRE(controller.start(model.scenario()));
  REQUIRE(nse_test_app::wait_compiling(controller));

  Scenario opened = nse_test_app::cask_scenario(4);
  opened.name = "opened";
  model.replace(opened);
  CHECK_FALSE(model.dirty());
  CHECK(controller.setup()->scenario().histories == kHistories);

  REQUIRE(drain(controller));
  CHECK(controller.state() == RunState::finished);
  REQUIRE(controller.result().has_value());
  CHECK(controller.result()->histories == kHistories);
  CHECK(controller.setup()->scenario().name != "opened");
}

TEST_CASE("edit model: cancel then apply then run again",
          "[app][edit][threads]")
{
  // THE ONE THAT CATCHES A CONTROLLER THAT SURVIVES A CANCEL BY WEDGING
  // ITSELF. Stop by hand, let it land, THEN apply an edit, then run once more:
  // three transitions through the same state machine with a live worker in the
  // middle of the first.
  constexpr std::uint64_t kUnreachable = 100000;
  EditModel model(nse_test_app::repo_data_handle(),
                  nse_test_app::cask_scenario(kUnreachable));
  RunController controller(nse_test_app::repo_data_handle());
  controller.parameters().chunk = 8;
  controller.parameters().threads = 2;

  REQUIRE(controller.start(model.scenario()));
  REQUIRE(wait_for_progress(controller));
  controller.request_stop();
  CHECK_FALSE(controller.apply_pending()); // a Stop is not an Apply
  REQUIRE(drain(controller));
  REQUIRE(controller.state() == RunState::finished);
  REQUIRE(controller.result().has_value());
  CHECK(controller.result()->cancelled);

  // APPLY WITH NOTHING TO STOP IS SIMPLY A START, which is the arm that would
  // otherwise sit in `pending_` waiting for a run that already ended.
  model.edit().histories = 8;
  controller.request_apply(model.scenario());
  CHECK_FALSE(controller.apply_pending());
  REQUIRE(drain(controller));
  CHECK(controller.state() == RunState::finished);
  REQUIRE(controller.result().has_value());
  CHECK(controller.result()->histories == 8);
  CHECK_FALSE(controller.result()->cancelled);

  // And a plain Run after all that still works.
  model.edit().histories = 16;
  REQUIRE(controller.start(model.scenario()));
  REQUIRE(drain(controller));
  CHECK(controller.state() == RunState::finished);
  CHECK(controller.result()->histories == 16);

  // STOP AFTER APPLY IS A STOP. Once the Apply has raised the cancel flag, the
  // restart is the only part of that press still to happen - so a Stop pressed
  // while the panel says "Restarting" has to take it back, or it is a button
  // whose press is followed by the run starting again.
  model.edit().histories = kUnreachable;
  REQUIRE(controller.start(model.scenario()));
  REQUIRE(wait_for_progress(controller));
  model.edit().histories = 8;
  controller.request_apply(model.scenario());
  CHECK(controller.apply_pending());
  controller.request_stop();
  CHECK_FALSE(controller.apply_pending());
  REQUIRE(drain(controller));
  CHECK(controller.state() == RunState::finished);
  REQUIRE(controller.result().has_value());
  CHECK(controller.result()->cancelled);
  // The cancelled run is the one that was going, and nothing started after it.
  CHECK(controller.result()->histories < kUnreachable);
  CHECK(controller.setup()->scenario().histories == kUnreachable);
}

TEST_CASE("edit model: the model goes away under a live run with an edit "
          "outstanding",
          "[app][edit][threads]")
{
  // G5b's A4 already drives the CONTROLLER destroyed mid-run; what this adds is
  // the MODEL going away underneath it, with an Apply outstanding that names a
  // scenario the controller has taken a copy of. If the controller held a
  // reference to the model's value rather than a copy, this is where it would
  // read freed memory - which is why the case carries [threads] and sits inside
  // the tsan job's selection.
  constexpr std::uint64_t kUnreachable = 100000;
  std::uint64_t seen = 0;
  bool still_running = false;
  {
    RunController controller(nse_test_app::repo_data_handle());
    controller.parameters().chunk = 8;
    controller.parameters().threads = 2;
    {
      EditModel model(nse_test_app::repo_data_handle(),
                      nse_test_app::cask_scenario(kUnreachable));
      REQUIRE(controller.start(model.scenario()));
      REQUIRE(wait_for_progress(controller));
      // A SHORT RUN TO RESTART INTO: the first run is one nothing can reach so
      // that "mid-run" is a fact, and the second is eight histories so that
      // driving it to the end costs a chunk rather than an afternoon.
      model.edit().name = "pending";
      model.edit().histories = 8;
      controller.request_apply(model.scenario());
      seen = controller.progress().histories_done;
      still_running = controller.busy();
      // ... and the model is gone, with the Apply still outstanding.
    }
    CHECK(controller.apply_pending());
    // The pending scenario is the controller's own copy, so the restart it
    // drives is a run of a value nothing else owns any more.
    REQUIRE(drain(controller, 300.0));
    REQUIRE(controller.setup() != nullptr);
    CHECK(controller.setup()->scenario().name == "pending");
  }
  CHECK(seen > 0);
  CHECK(seen < kUnreachable);
  CHECK(still_running);
}

TEST_CASE("edit model: a shell added is a shell that validates",
          "[app][edit][committed]")
{
  // A BUTTON THAT PRODUCES AN ERROR IS NOT AN EDIT. R3 wants both dimensions
  // strictly increasing outward, so a new shell at the inner one's radius would
  // grey the Run button the moment it appeared.
  EditModel model(nse_test_app::repo_data_handle(),
                  nse_test_app::cask_scenario(8));
  REQUIRE(model.problems().empty());
  const std::size_t before = model.scenario().shells.size();
  const nse::sim::ShellSpec inner = model.scenario().shells.back();

  nse::app::add_shell(model.edit());
  model.refresh();
  REQUIRE(model.scenario().shells.size() == before + 1);
  const nse::sim::ShellSpec &added = model.scenario().shells.back();
  CHECK(added.outer_radius_cm > inner.outer_radius_cm);
  CHECK(added.half_height_cm > inner.half_height_cm);
  CHECK(added.material == inner.material); // a new layer of the same stuff
  INFO("first problem: " << (model.problems().empty()
                                 ? std::string("(none)")
                                 : model.problems().front()));
  CHECK(model.problems().empty());

  // AND THE FIRST SHELL OF AN EMPTY SCENARIO IS ALSO ONE THAT VALIDATES: a
  // material from the catalogue, and both dimensions positive.
  model.edit().shells.clear();
  nse::app::add_shell(model.edit());
  model.refresh();
  REQUIRE(model.scenario().shells.size() == 1);
  const nse::sim::ShellSpec &only = model.scenario().shells.front();
  CHECK(only.outer_radius_cm > 0.0);
  CHECK(only.half_height_cm > 0.0);
  CHECK(nse::sim::resolve_material(only.material) != nullptr);
}

TEST_CASE("edit model: moving a layer moves what it is made of, not the "
          "nesting",
          "[app][edit][committed]")
{
  // THE RULE WITH THE DEFECT IN IT (see the header). Swapping the whole
  // ShellSpec would carry the RADII along, producing a stack that no longer
  // increases outward - which R3 refuses and which nobody means by "put the
  // lead inside the concrete".
  EditModel model(nse_test_app::repo_data_handle(),
                  nse_test_app::cask_scenario(8));
  REQUIRE(model.scenario().shells.size() >= 3);
  const std::vector<nse::sim::ShellSpec> before = model.scenario().shells;

  nse::app::swap_shell_contents(model.edit(), 0, 1);
  model.refresh();
  const std::vector<nse::sim::ShellSpec> &after = model.scenario().shells;
  CHECK(after[0].material == before[1].material);
  CHECK(after[1].material == before[0].material);
  CHECK(after[0].label == before[1].label);
  // The geometry did not move, so the scenario still validates.
  CHECK(after[0].outer_radius_cm == before[0].outer_radius_cm);
  CHECK(after[1].outer_radius_cm == before[1].outer_radius_cm);
  CHECK(after[0].half_height_cm == before[0].half_height_cm);
  CHECK(model.problems().empty());

  // Swapping back is the identity.
  nse::app::swap_shell_contents(model.edit(), 1, 0);
  CHECK(model.scenario().shells == before);

  // AND THE SPLITTING LADDER DOES NOT MOVE EITHER, which is the second review
  // pass's finding. `importance` is a schedule over DEPTH - the committed cask
  // reads 1, 1, 2, 4, 8, 16 outward - so a rung carried along with its material
  // leaves a ladder that steps DOWN somewhere on the way out, and R4 asks only
  // that an importance be finite and positive, so nothing refuses it and the
  // run is simply much noisier for the same seconds.
  //
  // SHELLS 2 AND 3 AND NOT 0 AND 1, deliberately: the cask's first two rungs
  // are both 1, so the swap this is about is invisible there - which is how it
  // survived A11's own case. These two are 2 and 4.
  const std::size_t inner = 2;
  const std::size_t outer = 3;
  REQUIRE(before.size() > outer);
  REQUIRE(before[inner].importance != before[outer].importance);
  nse::app::swap_shell_contents(model.edit(), inner, outer);
  model.refresh();
  const std::vector<nse::sim::ShellSpec> &ladder = model.scenario().shells;
  CHECK(ladder[inner].material == before[outer].material);
  CHECK(ladder[inner].importance == before[inner].importance);
  CHECK(ladder[outer].importance == before[outer].importance);
  // Which is to say the ladder still only ever climbs outward.
  for(std::size_t i = 1; i < ladder.size(); ++i)
  {
    INFO("shell " << i);
    CHECK(ladder[i].importance >= ladder[i - 1].importance);
  }
  CHECK(model.problems().empty());
  nse::app::swap_shell_contents(model.edit(), outer, inner);
  CHECK(model.scenario().shells == before);

  // AN INDEX PAST THE LAST IS A NO-OP, not a crash: a panel's buttons and the
  // model can be a frame apart.
  nse::app::swap_shell_contents(model.edit(), 0, 99);
  nse::app::swap_shell_contents(model.edit(), 99, 0);
  nse::app::swap_shell_contents(model.edit(), 1, 1);
  CHECK(model.scenario().shells == before);
  nse::app::remove_shell(model.edit(), 99);
  CHECK(model.scenario().shells == before);

  nse::app::remove_shell(model.edit(), 0);
  CHECK(model.scenario().shells.size() == before.size() - 1);
  CHECK(model.scenario().shells.front().label == before[1].label);
}

TEST_CASE("edit model: the recommended electron set is D13's, field by field",
          "[app][edit][committed]")
{
  // D13 NAMES THE SET, so the case names it too rather than comparing against
  // whatever the function happens to write: w_cut = k_cut = 0.01 MeV,
  // Goudsmit-Saunderson with the mixed split at mu_cut = 0.9, exact
  // boundaries, straggling and in-flight annihilation.
  EditModel model(nse_test_app::repo_data_handle(),
                  nse_test_app::cask_scenario(8));
  const nse::sim::Scenario before = model.scenario();
  CHECK_FALSE(nse::app::has_recommended_electron_switches(model.scenario()));

  nse::app::apply_recommended_electron_switches(model.edit());
  const nse::sim::ElectronSwitches &e = model.scenario().physics.electrons;
  CHECK(e.w_cut_MeV == 0.01);
  CHECK(e.k_cut_MeV == 0.01);
  CHECK(e.ms);
  CHECK(e.ms_model == nse::transport::MsModel::goudsmit_saunderson);
  CHECK(e.mu_cut == 0.9);
  CHECK(e.exact_boundaries);
  CHECK(e.straggling);
  CHECK(e.in_flight_annihilation);
  CHECK(nse::app::has_recommended_electron_switches(model.scenario()));

  // IT IS A PRESET AND NOT A MODE: it touches the electron switches and
  // nothing else - not the coupling, not the cutoffs, not the tallies - because
  // those are separate decisions a user makes for their own reasons.
  CHECK(model.scenario().physics.coupling == before.physics.coupling);
  CHECK(model.scenario().physics.neutrons == before.physics.neutrons);
  CHECK(model.scenario().physics.energy_cutoff_MeV ==
        before.physics.energy_cutoff_MeV);
  CHECK(model.scenario().physics.production_cutoff_MeV ==
        before.physics.production_cutoff_MeV);
  CHECK(model.scenario().tallies == before.tallies);
  CHECK(model.scenario().shells == before.shells);
  // The two step-size controls are left where the user had them.
  CHECK(e.f_max == before.physics.electrons.f_max);
  CHECK(e.s_max == before.physics.electrons.s_max);

  // AND THE ENGINE DEFAULTS ARE NOT THIS, which is the whole point of it being
  // a button: every committed regression keeps its meaning.
  CHECK_FALSE(
      nse::app::has_recommended_electron_switches(nse::sim::Scenario{}));

  // AND THE TWO FIELDS THE PRESET LEAVES ALONE ARE NOT PART OF THE QUESTION.
  // The panel puts a box on `f_max` and a switch on `s_max` directly under the
  // button, so tuning either is an ordinary thing to do next - and the label
  // said "(not in force)" for it while every switch the button sets was exactly
  // what the button had set, with a second press unable to change the answer
  // because the button does not touch those two either.
  model.edit().physics.electrons.f_max = 0.02;
  model.edit().physics.electrons.s_max =
      std::numeric_limits<double>::infinity();
  CHECK(nse::app::has_recommended_electron_switches(model.scenario()));
  // A switch the preset DOES write, moved, is still the answer it always was.
  model.edit().physics.electrons.mu_cut = 0.5;
  CHECK_FALSE(nse::app::has_recommended_electron_switches(model.scenario()));
}

TEST_CASE("edit model: number_text uses shortest round-trip form and preserves "
          "sign",
          "[app][edit]")
{
  CHECK(nse::app::number_text(0.05) == "0.05");
  CHECK(nse::app::number_text(0.3) == "0.3");
  CHECK(nse::app::number_text(0.0) == "0");

  const std::string neg_zero = nse::app::number_text(-0.0);
  CHECK(neg_zero == "-0");
  double parsed_neg_zero = 1.0;
  REQUIRE(nse::app::read_double(neg_zero, parsed_neg_zero).ok);
  CHECK(parsed_neg_zero == 0.0);
  CHECK(std::signbit(parsed_neg_zero));

  for(const double original :
      {0.05, 0.3, 1.0 / 3.0, 1e-300, 1e-315,
       std::numeric_limits<double>::denorm_min(),
       std::numeric_limits<double>::min(), std::numeric_limits<double>::max(),
       std::numeric_limits<double>::lowest(),
       std::numeric_limits<double>::epsilon(), -6.02214076e23, 0.0, -0.0})
  {
    const std::string text = nse::app::number_text(original);
    INFO("text: " << text);
    double round_tripped = 42.0;
    REQUIRE(nse::app::read_double(text, round_tripped).ok);
    CHECK(std::memcmp(&round_tripped, &original, sizeof(double)) == 0);
  }

  double sentinel = 1.0;
  CHECK_FALSE(nse::app::read_double("1e-315 cm", sentinel).ok);
  CHECK(sentinel == 1.0);
}

TEST_CASE("edit model: set_data updates data handle and refreshes validation",
          "[app][edit][committed]")
{
  EditModel model(nullptr, nse_test_app::cask_scenario(8));
  CHECK(model.problems().empty());
  CHECK(model.unavailable().empty());

  const std::filesystem::path absent = absent_data_dir();
  auto missing = std::make_shared<const nse::data::DataSet>(absent);
  model.set_data(missing);
  CHECK(model.problems().empty());
  CHECK_FALSE(model.unavailable().empty());

  model.set_data(nse_test_app::repo_data_handle());
  CHECK(model.problems().empty());
  CHECK(model.unavailable().empty());
}

TEST_CASE("edit model: section_problems routes every validate error to its "
          "section",
          "[app][edit][committed]")
{
  using nse::app::ScenarioSection;

  Scenario bad = nse_test_app::cask_scenario(8);
  // General
  bad.name.clear();
  bad.histories = 0;
  // Geometry
  REQUIRE_FALSE(bad.shells.empty());
  bad.shells.front().outer_radius_cm = 0.0;
  // Source
  bad.source.position = {1.0e6, 0.0, 0.0};
  bad.source.energy_MeV = 0.0;
  bad.source.watt_a_MeV = 0.0;
  // Physics & VR
  bad.physics.energy_cutoff_MeV = 0.0;
  bad.physics.electrons.f_max = 1.0;
  bad.vr.roulette_weight = 0.0;
  bad.vr.implicit_capture = true;
  bad.vr.weight_cutoff = 0.0;
  // Tallies & tracks
  bad.tallies.photon.enabled = true;
  bad.tallies.photon.edges_MeV = {1.0};
  bad.tallies.mesh.enabled = true;
  bad.tallies.mesh.nx = 0;
  bad.tracks.caps.max_histories = 0;

  EditModel model(nse_test_app::repo_data_handle(), bad);
  REQUIRE_FALSE(model.problems().empty());

  const auto general = model.section_problems(ScenarioSection::general);
  const auto geometry = model.section_problems(ScenarioSection::geometry);
  const auto source = model.section_problems(ScenarioSection::source);
  const auto physics = model.section_problems(ScenarioSection::physics);
  const auto tallies = model.section_problems(ScenarioSection::tallies);

  CHECK(general.size() >= 2);
  CHECK_FALSE(geometry.empty());
  CHECK(source.size() >= 3);
  CHECK(physics.size() >= 4);
  CHECK(tallies.size() >= 3);

  CHECK(general.size() + geometry.size() + source.size() + physics.size() +
            tallies.size() ==
        model.problems().size());

  // Verify specific messages route where expected (including source position
  // mentioning "outermost shell" and neutron source/transport contradiction).
  CHECK(nse::app::problem_section(
            "source position (1e6, 0, 0) cm is not strictly inside the "
            "outermost shell (radius 100 cm, half height 100 cm).") ==
        ScenarioSection::source);
  CHECK(nse::app::problem_section("the geometry needs at least one shell.") ==
        ScenarioSection::geometry);
  CHECK(nse::app::problem_section("track recorder: max_histories is 0.") ==
        ScenarioSection::tallies);
  CHECK(nse::app::problem_section(
            "the source emits neutrons but neutron transport is off: switch "
            "neutrons on or change the source species.") ==
        ScenarioSection::source);
}

TEST_CASE("edit model: read_double separates invalid syntax from overflow",
          "[app][edit]")
{
  double value = 12.5;
  for(const char *bad :
      {"abc1", "--5", "+-1", "1e1e1", ".e1", "+", "-", ".", "1e+"})
  {
    const NumberRead read = nse::app::read_double(bad, value);
    INFO("input: " << bad << " message: " << read.message);
    CHECK_FALSE(read.ok);
    CHECK(read.message == "is not a number.");
    CHECK(value == 12.5);
  }

  for(const char *overflow : {"1e999", "-1e999", "+1e999", "1.5e999", ".5e999"})
  {
    const NumberRead read = nse::app::read_double(overflow, value);
    INFO("input: " << overflow << " message: " << read.message);
    CHECK_FALSE(read.ok);
    CHECK(read.message == "is larger than a double can hold.");
    CHECK(value == 12.5);
  }
}

TEST_CASE("edit model: BoxScope tracks errors and erases prefixes",
          "[app][edit]")
{
  EditModel model(nse_test_app::repo_data_handle(),
                  nse_test_app::cask_scenario(8));
  NumberBoxes boxes;
  const nse::app::BoxScope scope(boxes, model);

  CHECK_FALSE(scope.any_error());
  scope.box("shell_0_r").set("10");
  scope.box("shell_1_r").set("20");
  scope.box("source_x").set("0");
  CHECK_FALSE(scope.any_error());

  scope.box("shell_1_r").message = "radius is not a number.";
  CHECK(scope.any_error());

  scope.erase_prefix("shell_");
  CHECK_FALSE(scope.any_error());
  CHECK(scope.box("source_x").view() == "0");
  CHECK(scope.box("shell_0_r").view().empty());

  scope.box("source_x").message = "source x is empty.";
  CHECK(scope.any_error());
  scope.clear();
  CHECK_FALSE(scope.any_error());
}

TEST_CASE("edit model: mesh, tracks, and cell tally problem filters",
          "[app][edit][committed]")
{
  Scenario bad = nse_test_app::cask_scenario(8);
  bad.tallies.photon.enabled = true;
  bad.tallies.photon.edges_MeV = {1.0};
  bad.tallies.mesh.enabled = true;
  bad.tallies.mesh.nx = 0;
  bad.tracks.caps.max_histories = 0;

  EditModel model(nse_test_app::repo_data_handle(), bad);
  const auto all_tallies =
      model.section_problems(nse::app::ScenarioSection::tallies);
  const auto mesh = model.mesh_problems();
  const auto tracks = model.tracks_problems();
  const auto cell = model.cell_tally_problems();

  REQUIRE_FALSE(mesh.empty());
  REQUIRE_FALSE(tracks.empty());
  REQUIRE_FALSE(cell.empty());
  for(const std::string &p : mesh)
    CHECK(p.starts_with("mesh tally:"));
  for(const std::string &p : tracks)
    CHECK(p.starts_with("track recorder:"));
  for(const std::string &p : cell)
  {
    CHECK_FALSE(p.starts_with("mesh tally:"));
    CHECK_FALSE(p.starts_with("track recorder:"));
    CHECK(nse::app::problem_section(p) == nse::app::ScenarioSection::tallies);
  }
  CHECK(mesh.size() + tracks.size() + cell.size() == all_tallies.size());
}

TEST_CASE("edit model: shell thickness and insert_shell_after helpers",
          "[app][edit][committed]")
{
  Scenario empty;
  CHECK(nse::app::shell_radial_thickness_cm(empty, 0) == 0.0);
  CHECK(nse::app::shell_axial_thickness_cm(empty, 0) == 0.0);
  nse::app::insert_shell_after(empty, 0);
  REQUIRE(empty.shells.size() == 1);
  CHECK(empty.shells[0].outer_radius_cm > 0.0);
  CHECK(empty.shells[0].half_height_cm > 0.0);

  Scenario s;
  nse::sim::ShellSpec s0;
  s0.label = "inner";
  s0.material.preset = "Water";
  s0.outer_radius_cm = 10.0;
  s0.half_height_cm = 20.0;
  s0.importance = 2.0;
  nse::sim::ShellSpec s1;
  s1.label = "outer";
  s1.material.preset = "Lead";
  s1.outer_radius_cm = 30.0;
  s1.half_height_cm = 50.0;
  s1.importance = 4.0;
  s.name = "test";
  s.histories = 10;
  s.shells = {s0, s1};

  CHECK(nse::app::shell_radial_thickness_cm(s, 0) == 10.0);
  CHECK(nse::app::shell_axial_thickness_cm(s, 0) == 20.0);
  CHECK(nse::app::shell_radial_thickness_cm(s, 1) == 20.0);
  CHECK(nse::app::shell_axial_thickness_cm(s, 1) == 30.0);
  CHECK(nse::app::shell_radial_thickness_cm(s, 2) == 0.0);
  CHECK(nse::app::shell_axial_thickness_cm(s, 2) == 0.0);

  nse::app::insert_shell_after(s, 0);
  REQUIRE(s.shells.size() == 3);
  CHECK(s.shells[1].outer_radius_cm == 20.0);
  CHECK(s.shells[1].half_height_cm == 35.0);
  CHECK(s.shells[1].material == s0.material);
  CHECK(s.shells[1].importance == 2.0);
  CHECK(s.shells[1].label == "shell 3");
  CHECK(nse::app::shell_radial_thickness_cm(s, 1) == 10.0);
  CHECK(nse::app::shell_radial_thickness_cm(s, 2) == 10.0);
  CHECK(nse::sim::validate(s, *nse_test_app::repo_data_handle()).empty());

  nse::app::insert_shell_after(s, 99);
  REQUIRE(s.shells.size() == 4);
  CHECK(s.shells[3].outer_radius_cm == 40.0);
  CHECK(s.shells[3].half_height_cm == 60.0);
}

TEST_CASE("edit model: mesh fit, energy edges, and dose table helpers",
          "[app][edit]")
{
  Scenario empty;
  empty.tallies.mesh.lo_cm = {-2.0, -2.0, -2.0};
  empty.tallies.mesh.hi_cm = {2.0, 2.0, 2.0};
  CHECK_FALSE(nse::app::fit_mesh_to_geometry(empty));
  CHECK(empty.tallies.mesh.lo_cm.x == -2.0);
  CHECK(empty.tallies.mesh.hi_cm.x == 2.0);

  Scenario invalid = empty;
  invalid.shells.push_back({"bad", {"Water", {}}, 0.0, 5.0, 1.0});
  CHECK_FALSE(nse::app::fit_mesh_to_geometry(invalid));
  CHECK(invalid.tallies.mesh.lo_cm.x == -2.0);

  invalid.shells.front().outer_radius_cm =
      std::numeric_limits<double>::quiet_NaN();
  CHECK_FALSE(nse::app::fit_mesh_to_geometry(invalid));
  CHECK(invalid.tallies.mesh.hi_cm.z == 2.0);

  Scenario valid;
  valid.shells.push_back({"inner", {"Water", {}}, 12.0, 15.0, 1.0});
  valid.shells.push_back({"outer", {"Lead", {}}, 25.0, 40.0, 2.0});
  REQUIRE(nse::app::fit_mesh_to_geometry(valid));
  CHECK(valid.tallies.mesh.lo_cm == nse::core::Vec3{-25.0, -25.0, -40.0});
  CHECK(valid.tallies.mesh.hi_cm == nse::core::Vec3{25.0, 25.0, 40.0});

  // Energy edge generation: rejections
  CHECK(nse::app::generate_energy_edges(0.0, 1.0, 4, true).empty());
  CHECK(nse::app::generate_energy_edges(-1.0, 1.0, 4, false).empty());
  CHECK(nse::app::generate_energy_edges(2.0, 1.0, 4, false).empty());
  CHECK(nse::app::generate_energy_edges(1.0, 1.0, 4, false).empty());
  CHECK(nse::app::generate_energy_edges(1.0, 2.0, 0, false).empty());
  CHECK(nse::app::generate_energy_edges(1.0, 2.0, 4097, true).empty());
  CHECK(nse::app::generate_energy_edges(std::numeric_limits<double>::infinity(),
                                        2.0, 4, false)
            .empty());
  CHECK(nse::app::generate_energy_edges(
            1.0, std::numeric_limits<double>::quiet_NaN(), 4, true)
            .empty());
  const double tiny_hi = std::nextafter(1.0, 2.0);
  CHECK(nse::app::generate_energy_edges(1.0, tiny_hi, 2, false).empty());

  const auto lin = nse::app::generate_energy_edges(0.5, 4.5, 4, false);
  REQUIRE(lin.size() == 5);
  CHECK(lin.front() == 0.5);
  CHECK(lin.back() == 4.5);
  for(std::size_t i = 1; i < lin.size(); ++i)
    CHECK(lin[i] > lin[i - 1]);

  const auto loge = nse::app::generate_energy_edges(0.01, 100.0, 4, true);
  REQUIRE(loge.size() == 5);
  CHECK(loge.front() == 0.01);
  CHECK(loge.back() == 100.0);
  CHECK(std::abs(loge[2] - 1.0) < 1e-12);
  for(std::size_t i = 1; i < loge.size(); ++i)
    CHECK(loge[i] > loge[i - 1]);

  // Dose table metadata helpers
  const auto photon_range = nse::app::dose_table_energy_range("icru95_photon");
  REQUIRE(photon_range.has_value());
  CHECK(photon_range->first < photon_range->second);
  const auto neutron_range =
      nse::app::dose_table_energy_range("icrp74_neutron");
  REQUIRE(neutron_range.has_value());
  CHECK(neutron_range->first < neutron_range->second);
  CHECK_FALSE(nse::app::dose_table_energy_range("").has_value());
  CHECK_FALSE(nse::app::dose_table_energy_range("unknown").has_value());

  using PT = nse::transport::ParticleType;
  CHECK(nse::app::dose_table_matches_species("", PT::photon));
  CHECK(nse::app::dose_table_matches_species("", PT::neutron));
  CHECK(nse::app::dose_table_matches_species("", PT::electron));
  CHECK(nse::app::dose_table_matches_species("icru95_photon", PT::photon));
  CHECK_FALSE(
      nse::app::dose_table_matches_species("icru95_photon", PT::neutron));
  CHECK(nse::app::dose_table_matches_species("icrp74_neutron", PT::neutron));
  CHECK_FALSE(
      nse::app::dose_table_matches_species("icrp74_neutron", PT::photon));
  CHECK_FALSE(nse::app::dose_table_matches_species("unknown", PT::photon));
}
