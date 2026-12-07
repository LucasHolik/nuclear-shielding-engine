// The file model: new, open, save, save-as and the recent list (Phase 9 G5e
// A12).
//
// FOUR CLAIMS ARE UNDER TEST HERE, and the first is the part's whole reason for
// existing:
//
//   * THE SAVE IS VERIFIED, so the round trip is a property of EVERY save
//     rather than of one case (G5e-D1). The engine states `read(write(s)) == s`
//     with a qualifier - "for every `s` that validate() accepts" - and this
//     stage is the first thing in the project that can produce an `s` outside
//     that set, because a text box takes any characters and the reader TRIMS.
//     So a save writes the canonical bytes to a string, reads them back and
//     compares before it opens anything, and the one scenario a G5d box can
//     type that would not survive is refused with the target file untouched;
//   * THE BYTES ARE `nse_cli print`'s BY CONSTRUCTION (G5e-D1, second half).
//     `command_print` is `std::cout << write_scenario(scenario)` and nothing
//     else, and this model formats no key, no section and no newline - so the
//     identity is asserted against `write_scenario` rather than by running two
//     binaries into two directories and diffing them (G5c-Q1's rejected arm,
//     with the answer already in the tree);
//   * A READER FAILURE IS A MESSAGE AND THE MODEL IT HAD IS STILL STANDING
//     (G5e-D2, G1-D2's oldest promise), with the LINE NUMBER the engine
//     attaches - one case per failure mode;
//   * A REPLACED SCENARIO TAKES THE LAST RUN'S NUMBERS WITH IT (G5e-D8), so
//     the Results panel cannot draw one file's numbers under another file's
//     name and `Export CSV` cannot write them.
//
// AND THE RECENT LIST HAS A GRAMMAR (G5e-D7), small as it is: a cap, a
// de-duplication by resolved path, a prune of what no longer exists, UTF-8, and
// an entry that is not one line DROPPED rather than mangled. A headless run is
// handed no path at all, which is what makes "it writes no recent file" a
// property of the object rather than a branch inside a write (G5e-D6).

#include "app_run_fixture.hpp"
#include "edit_model.hpp"
#include "file_model.hpp"
#include "run_controller.hpp"
#include "run_snapshot.hpp"

#include "nse/sim/scenario.hpp"
#include "nse/sim/scenario_io.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <system_error>
#include <vector>

using nse::app::EditModel;
using nse::app::FileModel;
using nse::app::FileOutcome;
using nse::app::RunController;
using nse::app::RunState;
using nse::sim::Scenario;

namespace
{

using nse_test_app::cask_scenario;
using nse_test_app::drain;
using nse_test_app::repo_data_handle;

// A directory OF THIS CASE'S OWN under the build tree's work directory, emptied
// before it is used - `test_results_export.cpp`'s helper, and for its reason:
// /tmp is shared, so a name there is one any other process can create
// underneath a REQUIRE.
std::filesystem::path work_dir(const std::string &name)
{
  const std::filesystem::path dir =
      std::filesystem::path(NSE_TEST_WORK_DIR) / name;
  std::error_code failed;
  std::filesystem::remove_all(dir, failed);
  std::filesystem::create_directories(dir, failed);
  return dir;
}

std::string read_file(const std::filesystem::path &path)
{
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in),
                     std::istreambuf_iterator<char>());
}

void write_file(const std::filesystem::path &path, const std::string &text)
{
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out.write(text.data(), static_cast<std::streamsize>(text.size()));
}

EditModel cask_model(std::uint64_t histories = 8)
{
  return EditModel(repo_data_handle(), cask_scenario(histories));
}

// How many entries of a recent list carry this filename. The list holds
// RESOLVED paths, so a case that built its own absolute path would be asserting
// on `weakly_canonical`'s answer rather than on the list - the filename is the
// part this directory's fixtures make unique.
std::size_t count_named(const std::vector<std::filesystem::path> &paths,
                        const std::filesystem::path &filename)
{
  std::size_t found = 0;
  for(const std::filesystem::path &path : paths)
    if(path.filename() == filename)
      ++found;
  return found;
}

} // namespace

TEST_CASE("file model: a save is written, read back and compared before the "
          "file is opened",
          "[app][files][committed]")
{
  const std::filesystem::path dir = work_dir("file-model-round-trip");
  const std::filesystem::path target = dir / "saved.nse";

  EditModel model = cask_model();
  RunController controller(repo_data_handle());
  FileModel files;

  REQUIRE(files.save_as(target, model));
  INFO("message: " << files.message());
  CHECK(files.ok());
  CHECK(files.path() == target);
  // THE MODEL IS THE FILE'S NOW, which is the thing the close guard reads.
  CHECK_FALSE(model.dirty());

  // FIELD-EXACT INCLUDING BIT-EXACT DOUBLES, through the real filesystem and
  // the real reader - which is what `Scenario::operator==` means (G1-D4).
  const Scenario reopened = nse::sim::read_scenario_file(target);
  CHECK(reopened == model.scenario());

  // AND THE BYTES ARE THE CANONICAL WRITER'S, which is what makes them
  // `nse_cli print`'s: that command is `std::cout << write_scenario(scenario)`
  // and nothing else, and this model formats nothing of its own.
  CHECK(read_file(target) == nse::sim::write_scenario(model.scenario()));
}

TEST_CASE("file model: an open is a save's inverse, through the model",
          "[app][files][committed]")
{
  const std::filesystem::path dir = work_dir("file-model-reopen");
  const std::filesystem::path target = dir / "saved.nse";

  EditModel model = cask_model();
  RunController controller(repo_data_handle());
  FileModel files;

  // An edit, so the value on disk is not simply the committed file.
  model.edit().name = "edited cask";
  model.edit().histories = 4321;
  REQUIRE(model.dirty());
  REQUIRE(files.save_as(target, model));

  EditModel reopened(repo_data_handle(), Scenario{});
  FileModel reader;
  REQUIRE(reader.open(target, reopened, controller));
  CHECK(reopened.scenario() == model.scenario());
  // AN OPENED SCENARIO ARRIVES SAVED, because it is what the file says.
  CHECK_FALSE(reopened.dirty());
  CHECK(reader.path() == target);
}

TEST_CASE("file model: a scenario that would not survive the trip is refused "
          "and the target is left untouched",
          "[app][files][committed]")
{
  // THE ONE OF THE FOUR THAT A G5d BOX CAN ACTUALLY TYPE, checked against the
  // panels rather than reasoned about: `string_box` takes any characters, and
  // the reader TRIMS a value's surrounding whitespace - so a name with an edge
  // space comes back as a DIFFERENT scenario, quietly, which is the worse of
  // the four shapes. (The other three are unreachable from the controls G5d
  // shipped: `read_double` refuses the non-finite spellings, every combo is
  // drawn over a fixed table, and the material combo shows an inline
  // composition rather than offering to replace it.)
  const std::filesystem::path dir = work_dir("file-model-refused-save");
  const std::filesystem::path target = dir / "keep-me.nse";
  write_file(target, "this file must not be touched\n");

  EditModel model = cask_model();
  RunController controller(repo_data_handle());
  FileModel files;
  model.edit().name = " cask with an edge space ";

  CHECK_FALSE(files.save_as(target, model));
  CHECK_FALSE(files.ok());
  INFO("message: " << files.message());
  // THE MESSAGE NAMES WHAT WOULD HAVE BEEN LOST, which is what sends a user to
  // the box they have to fix.
  CHECK(files.message().find("scenario name") != std::string::npos);

  // THE TARGET IS UNTOUCHED - not truncated, not half written.
  CHECK(read_file(target) == "this file must not be touched\n");
  // AND THE MODEL IS STILL DIRTY, so the close guard still fires and the work
  // is still there to fix.
  CHECK(model.dirty());
  // A refused save adopts nothing.
  CHECK(files.path().empty());
}

TEST_CASE("file model: the round trip's difference names a field where it can",
          "[app][files][committed]")
{
  const Scenario original = cask_scenario();
  CHECK(nse::app::round_trip_difference(original, original).empty());

  // Each of these is a value the engine's writer emits and its reader trims,
  // so each is a scenario that comes back DIFFERENT rather than throwing.
  Scenario named = original;
  named.name = original.name + " ";
  CHECK(
      nse::app::round_trip_difference(named, original).find("scenario name") !=
      std::string::npos);

  REQUIRE_FALSE(original.shells.empty());
  Scenario labelled = original;
  labelled.shells.front().label = " " + original.shells.front().label;
  CHECK(nse::app::round_trip_difference(labelled, original).find("shell 1") !=
        std::string::npos);

  // A shell holding BOTH a preset and an inline composition: the writer emits
  // only the preset, so the whole composition would go.
  Scenario doubled = original;
  REQUIRE_FALSE(doubled.shells.front().material.preset.empty());
  doubled.shells.front().material.inline_spec.name = "a whole material";
  const std::string lost = nse::app::round_trip_difference(doubled, original);
  CHECK(lost.find("shell 1") != std::string::npos);
  CHECK(lost.find("inline") != std::string::npos);

  // And one that is not a text field at all still names its section.
  Scenario elsewhere = original;
  elsewhere.source.energy_MeV = original.source.energy_MeV * 2.0;
  CHECK(nse::app::round_trip_difference(elsewhere, original).find("source") !=
        std::string::npos);
}

TEST_CASE("file model: a scenario the format cannot spell is refused rather "
          "than written",
          "[app][files][committed]")
{
  // THE OTHER TWO WAYS A ROUND TRIP FAILS, which are loud rather than quiet:
  // the writer throws on an enum the format has no spelling for, and the
  // READER throws on a non-finite double outside the three keys that admit
  // `inf`. Neither is reachable from a G5d panel; both are reachable from a
  // file, and both must leave the target alone.
  const std::filesystem::path dir = work_dir("file-model-unwritable");
  const std::filesystem::path target = dir / "keep-me.nse";
  write_file(target, "untouched\n");

  Scenario unspellable = cask_scenario();
  unspellable.source.kind = static_cast<nse::sim::SourceKind>(99);
  const FileOutcome refused_write =
      nse::app::save_scenario(target, unspellable);
  CHECK_FALSE(refused_write.ok);
  CHECK(read_file(target) == "untouched\n");

  Scenario non_finite = cask_scenario();
  non_finite.source.energy_MeV = std::numeric_limits<double>::infinity();
  const FileOutcome refused_read = nse::app::save_scenario(target, non_finite);
  CHECK_FALSE(refused_read.ok);
  CHECK(read_file(target) == "untouched\n");

  // And the refusal never comes back with an empty explanation.
  CHECK_FALSE(refused_write.message.empty());
  CHECK_FALSE(refused_read.message.empty());
}

TEST_CASE("file model: a reader failure is a message and the model is still "
          "standing",
          "[app][files][committed]")
{
  // ONE CASE PER FAILURE MODE, which is what the part's gate asks for, driven
  // through the app's ONE loader (G5e-D2). The promise is G1-D2's oldest: the
  // window opens, the model it had is still there, and the message carries the
  // line number.
  const std::filesystem::path dir = work_dir("file-model-reader-failures");

  EditModel model = cask_model();
  RunController controller(repo_data_handle());
  FileModel files;
  const Scenario before = model.scenario();

  SECTION("a file that is not there")
  {
    CHECK_FALSE(files.open(dir / "no-such-file.nse", model, controller));
    CHECK_FALSE(files.message().empty());
  }

  SECTION("a directory where a file belongs")
  {
    CHECK_FALSE(files.open(dir, model, controller));
    CHECK_FALSE(files.message().empty());
  }

  SECTION("a file that will not parse, with the line it failed on")
  {
    // THE COMMITTED CASK WITH ONE LINE SPOILED, so the file is well formed
    // everywhere else and the line the message names is unambiguous. Built
    // rather than hand-written for the reason every fixture in this directory
    // is: a skeleton written here would drift from the format.
    const std::string text =
        nse::sim::write_scenario(nse_test_app::cask_scenario());
    std::vector<std::string> lines;
    for(std::size_t start = 0; start < text.size();)
    {
      const std::size_t end = text.find('\n', start);
      lines.push_back(text.substr(start, end - start));
      start = end == std::string::npos ? text.size() : end + 1;
    }
    std::size_t spoiled = 0;
    for(std::size_t i = 0; i < lines.size(); ++i)
    {
      if(lines[i].rfind("seed =", 0) == 0)
      {
        lines[i] = "seed = not-a-number";
        spoiled = i + 1; // the reader's line numbers are 1-based
        break;
      }
    }
    REQUIRE(spoiled > 0);

    std::string spoiled_text;
    for(const std::string &line : lines)
      spoiled_text += line + "\n";
    const std::filesystem::path bad = dir / "bad.nse";
    write_file(bad, spoiled_text);

    CHECK_FALSE(files.open(bad, model, controller));
    INFO("message: " << files.message());
    // "<origin>:<line>: <detail>" is `ScenarioSyntaxError::what()`, printed
    // verbatim - so the line number reaches the user without the app knowing
    // how one is spelled.
    CHECK(files.message().find(":" + std::to_string(spoiled) + ":") !=
          std::string::npos);
  }

  SECTION("an empty path")
  {
    CHECK_FALSE(files.open({}, model, controller));
    CHECK_FALSE(files.message().empty());
  }

  // WHATEVER FAILED, NOTHING MOVED: not the scenario, not the current path,
  // not the dirty flag.
  CHECK_FALSE(files.ok());
  CHECK(model.scenario() == before);
  CHECK(files.path().empty());
}

TEST_CASE("file model: New is a scenario that validates", "[app][files]")
{
  // G5e-D9. A default-constructed `Scenario` has an empty name, no shells and
  // no histories, so R1 and its neighbours fire at once: New over one would
  // open on a red problem list, a greyed Run and a picture with nothing in it -
  // the state a user reaches by DELETING everything rather than the one they
  // asked for.
  const Scenario fresh = nse::app::new_scenario();
  const std::vector<std::string> problems =
      nse::sim::validate(fresh, nse_test_app::repo_data());
  INFO("problems: " << problems.size());
  for(const std::string &problem : problems)
    INFO(problem);
  CHECK(problems.empty());

  // It compiles too, which is the other half of "a user can press Run on it".
  CHECK_NOTHROW(nse::sim::compile(fresh, nse_test_app::repo_data()));

  // AND IT ROUND-TRIPS, which is the property every save asserts and which a
  // brand-new scenario had better have before anything is typed into it.
  CHECK(nse::app::round_trip_difference(
            fresh, nse::sim::read_scenario(nse::sim::write_scenario(fresh),
                                           "<memory>"))
            .empty());
}

TEST_CASE("file model: New is untitled and clean", "[app][files][committed]")
{
  EditModel model = cask_model();
  RunController controller(repo_data_handle());
  FileModel files;

  model.edit().name = "edited";
  REQUIRE(model.dirty());

  files.create(model, controller);
  CHECK(files.ok());
  // ITS PATH IS EMPTY, WHICH IS WHAT "UNTITLED" MEANS HERE: Save with no path
  // is Save As, and the panel says so rather than inventing a filename.
  CHECK(files.path().empty());
  // AND THE DIRTY FLAG STARTS CLEAR - a scenario nobody has edited has nothing
  // to lose, so New followed by a close raises no guard.
  CHECK_FALSE(model.dirty());
  CHECK(model.scenario() == nse::app::new_scenario());

  // Save with no path is refused, in as many words rather than by writing
  // somewhere nobody asked for.
  CHECK_FALSE(files.save(model));
  CHECK_FALSE(files.ok());
  CHECK_FALSE(files.message().empty());
}

TEST_CASE("file model: an Open leaves nothing of the last run to export",
          "[app][files][committed]")
{
  // G5e-D8's second half, which has nothing to do with safety. The controller
  // holds `result_`, `frame_`, `invariants()` and a compiled `setup_` until the
  // next `start()`, so after an Open the Results panel would draw one file's
  // numbers under another file's name - and `Export CSV`, which greys on
  // `can_export()` and which a finished run passes, would WRITE them into a
  // directory the user believes holds the scenario they are looking at.
  const std::filesystem::path dir = work_dir("file-model-discard");
  const std::filesystem::path target = dir / "other.nse";

  EditModel model = cask_model(16);
  RunController controller(repo_data_handle());
  controller.parameters().chunk = 8;
  FileModel files;

  REQUIRE(files.save_as(target, model));
  REQUIRE(controller.start(model.scenario()));
  REQUIRE(drain(controller));
  REQUIRE(controller.state() == RunState::finished);
  REQUIRE(controller.can_export());
  REQUIRE(controller.setup() != nullptr);

  REQUIRE(files.open(target, model, controller));
  CHECK_FALSE(controller.can_export());
  CHECK(controller.setup() == nullptr);
  CHECK(controller.invariants() == nullptr);
  CHECK(controller.frame() == nullptr);
  CHECK_FALSE(controller.result().has_value());
  CHECK(controller.state() == RunState::idle);

  // And New does the same thing, for the same reason.
  REQUIRE(controller.start(model.scenario()));
  REQUIRE(drain(controller));
  REQUIRE(controller.can_export());
  files.create(model, controller);
  CHECK_FALSE(controller.can_export());
}

TEST_CASE("file model: the plane a user picked goes with the scenario",
          "[app][files][committed]")
{
  // G5e-D8's THIRD half, found by the second review pass. `discard_run()` drops
  // the result, the picture and the compiled setup - and left standing the one
  // thing that says WHICH PART of them was being looked at: the plane the user
  // picked out of the mesh. "An explicit choice is never overridden" (G5d-D8)
  // is a rule about one scenario being recompiled, and a plane is an INDEX into
  // a mesh, so across an Open it indexes a mesh that no longer exists.
  //
  // WHAT THAT COSTS IS THE SILENCE G5d's THIRD REVIEW PASS ALREADY CLOSED ONCE,
  // reached from the other side: a plane past the end of the new mesh is a
  // slice the Results panel draws nothing of and one `write_mesh_slice_csv`
  // answers with a header and no rows.
  const std::filesystem::path dir = work_dir("file-model-discard-plane");
  const std::filesystem::path target = dir / "shallow.nse";

  // TWO MESHES OF DIFFERENT DEPTHS, and the second is the shallower: 12 is a
  // legal plane of the first and past the end of the second.
  Scenario deep = cask_scenario(8);
  REQUIRE(deep.tallies.mesh.enabled);
  deep.tallies.mesh.nz = 32;
  Scenario shallow = deep;
  shallow.name = "the file on disk";
  shallow.tallies.mesh.nz = 4;
  REQUIRE(nse::app::save_scenario(target, shallow).ok);

  EditModel model(repo_data_handle(), deep);
  RunController controller(repo_data_handle());
  FileModel files;

  REQUIRE(controller.start(model.scenario()));
  REQUIRE(drain(controller));
  controller.request_mesh_slice(nse::sim::MeshAxis::z, 12);
  REQUIRE(controller.request().mesh_index == 12);

  REQUIRE(files.open(target, model, controller));
  // THE CHOICE IS SPENT, so the next run resolves the middle plane OF THE NEW
  // MESH rather than keeping one the new mesh does not have.
  CHECK(controller.request().mesh_index == 0);
  // AND THE AXIS STAYS: it is a way up rather than a plane, and legal for every
  // mesh.
  CHECK(controller.request().mesh_axis == nse::sim::MeshAxis::z);

  REQUIRE(controller.start(model.scenario()));
  REQUIRE(nse_test_app::wait_compiling(controller));
  CHECK(controller.request().mesh_index == shallow.tallies.mesh.nz / 2);
  REQUIRE(drain(controller));
  REQUIRE(controller.frame() != nullptr);
  // WHICH IS A SLICE WITH ROWS IN IT - the assertion that fails when the plane
  // travels: 12 planes into a mesh of 4 is `available == false` and no rows at
  // all, in the panel and in the CSV alike.
  CHECK(controller.frame()->mesh.available);
  CHECK(controller.frame()->mesh.index == shallow.tallies.mesh.nz / 2);
}

TEST_CASE("file model: an Open during a live run cancels it and starts nothing",
          "[app][files][threads][committed]")
{
  // G5e-D8's FIRST half, and the reason it is a `[threads]` case: the worker
  // writes through the compiled setup, so a discard that dropped it where it
  // stood would be a use-after-free. `discard_run()` is therefore a REQUEST -
  // cancel now, drop when `poll()` has collected the run - which is G5-D5's
  // sequence with the restart taken off, because opening a file is not asking
  // for a run.
  const std::filesystem::path dir = work_dir("file-model-open-mid-run");
  const std::filesystem::path target = dir / "other.nse";

  EditModel model = cask_model();
  RunController controller(repo_data_handle());
  FileModel files;

  // A different scenario on disk, so the Open is a real replacement.
  model.edit().name = "the file on disk";
  REQUIRE(files.save_as(target, model));

  // A run nothing finishes, ended by the cancel on the next chunk boundary.
  EditModel running = cask_model(1'000'000'000);
  controller.parameters().chunk = 1;
  REQUIRE(controller.start(running.scenario()));
  REQUIRE(controller.busy());

  REQUIRE(files.open(target, model, controller));
  // The scenario is the model's the moment the file is read - it is a value
  // nothing has copied, so nothing had to wait for it (G5d-D1).
  CHECK(model.scenario().name == "the file on disk");
  // The RUN is what waits: the cancel is up, the discard is outstanding, and
  // no new run is pending.
  CHECK(controller.discard_pending());
  CHECK_FALSE(controller.apply_pending());

  REQUIRE(drain(controller));
  CHECK_FALSE(controller.discard_pending());
  CHECK_FALSE(controller.busy());
  // AND STARTS NOTHING.
  CHECK(controller.state() == RunState::idle);
  CHECK(controller.setup() == nullptr);
  CHECK_FALSE(controller.can_export());
}

TEST_CASE("file model: the recent list caps, de-duplicates and prunes",
          "[app][files]")
{
  const std::filesystem::path dir = work_dir("file-model-recent");
  const std::filesystem::path recent_file = dir / "recent";

  EditModel model(repo_data_handle(), nse::app::new_scenario());
  RunController controller(repo_data_handle());

  std::vector<std::filesystem::path> written;
  {
    FileModel files(recent_file);
    // Two more than the cap, so the oldest fall off the end.
    for(int i = 0; i < static_cast<int>(nse::app::kRecentPathCap) + 2; ++i)
    {
      const std::filesystem::path path =
          dir / ("scenario" + std::to_string(i) + ".nse");
      REQUIRE(files.save_as(path, model));
      written.push_back(path);
    }
    REQUIRE(files.recent().size() == nse::app::kRecentPathCap);
    // NEWEST FIRST.
    CHECK(files.recent().front().filename() == written.back().filename());

    // DE-DUPLICATED BY RESOLVED PATH: the same file reached a second way is
    // one entry, moved to the head rather than added.
    //
    // OVER AN ENTRY THE CAP HAS NOT ALREADY DROPPED, and that is the whole
    // point of picking this one: re-saving a path that fell off the end would
    // leave the size equal whether or not anything de-duplicates, because the
    // cap accounts for it - an assertion that passes over a broken `adopt` is
    // not an assertion.
    const std::filesystem::path listed = written[written.size() - 2];
    REQUIRE(count_named(files.recent(), listed.filename()) == 1);
    const std::size_t before = files.recent().size();
    REQUIRE(files.save_as(dir / "." / listed.filename(), model));
    CHECK(files.recent().size() == before);
    CHECK(files.recent().front().filename() == listed.filename());
    CHECK(count_named(files.recent(), listed.filename()) == 1);

    // AND AN ENTRY THE CAP DROPPED COMES BACK AT THE HEAD, which is what the
    // two blocks below then read.
    REQUIRE(count_named(files.recent(), written.front().filename()) == 0);
    REQUIRE(files.save_as(dir / "." / written.front().filename(), model));
    CHECK(files.recent().size() == before);
    CHECK(files.recent().front().filename() == written.front().filename());
  }

  // IT PERSISTS: a second model over the same file sees the same list.
  {
    const FileModel reloaded(recent_file);
    CHECK(reloaded.recent().size() == nse::app::kRecentPathCap);
    CHECK(reloaded.recent().front().filename() == written.front().filename());
  }

  // AND WHAT NO LONGER EXISTS IS PRUNED WHEN IT IS LOADED: a recent entry for
  // a file that has been moved or deleted is a button that can only fail.
  std::error_code failed;
  std::filesystem::remove(written.front(), failed);
  REQUIRE_FALSE(failed);
  {
    const FileModel reloaded(recent_file);
    CHECK(reloaded.recent().size() == nse::app::kRecentPathCap - 1);
    for(const std::filesystem::path &path : reloaded.recent())
      CHECK(path.filename() != written.front().filename());
  }
}

TEST_CASE("file model: an entry that is not one line is dropped, not mangled",
          "[app][files]")
{
  // POSIX permits a newline IN a path; a line-per-entry file cannot hold one,
  // and a file that silently split it would offer a recent entry that opens
  // something else. Dropped means it is simply not remembered - the scenario
  // itself saves and opens fine (G5e-D7).
  CHECK(nse::app::is_one_line_path("ordinary.nse"));
  CHECK_FALSE(nse::app::is_one_line_path(std::filesystem::path("two\nlines")));
  CHECK_FALSE(nse::app::is_one_line_path(std::filesystem::path("with\rcr")));
  CHECK_FALSE(nse::app::is_one_line_path(std::filesystem::path()));

  const std::vector<std::filesystem::path> paths = {
      "one.nse", std::filesystem::path("two\nlines.nse"), "three.nse"};
  const std::string text = nse::app::format_recent_list(paths);
  CHECK(text == "one.nse\nthree.nse\n");

  // And the reader is its inverse over what the writer can emit, skipping
  // blank lines and a CR a text editor may have left behind.
  const std::vector<std::filesystem::path> parsed =
      nse::app::parse_recent_list("one.nse\r\n\nthree.nse\n");
  REQUIRE(parsed.size() == 2);
  CHECK(parsed[0] == std::filesystem::path("one.nse"));
  CHECK(parsed[1] == std::filesystem::path("three.nse"));
}

TEST_CASE("file model: a path is named in a message without an exception",
          "[app][files][committed]")
{
  // G5-D4, ON THE ONE CONVERSION THAT IS NOT AN ENGINE CALL. Every message this
  // model composes carries a path, the LAST of them is composed after the file
  // is already on disk, and the panel draws the same paths inside the frame
  // loop - so `path::string()`, which converts to the host's narrow encoding
  // and throws on Windows for a path it cannot represent, is the wrong thing in
  // all three places. `path_text` is the one that answers instead.
  //
  // THE FALLBACK ARM IS NOT REACHABLE FROM THIS HOST and is not pretended to
  // be: on a POSIX system a path is bytes and `string()` cannot turn one down.
  // What IS asserted everywhere is that the function is total, that it is the
  // identity on the paths a user actually has, and that the save's messages go
  // through it rather than round the side of it.
  CHECK(nse::app::path_text(std::filesystem::path()).empty());
  CHECK(nse::app::path_text("cask.nse") == "cask.nse");

  // A NON-ASCII NAME COMES BACK AS ITS OWN BYTES. On Linux that is `string()`
  // passing bytes through; on Windows it is the wide path converted back. The
  // two are the same answer, which is what a recent list written on one machine
  // and read on it depends on. Spelled with an ESCAPE rather than with the
  // character itself, so the answer does not depend on this file's own encoding
  // reaching the compiler intact.
  const std::filesystem::path accented =
      std::filesystem::path(std::u8string(u8"r\u00e9acteur.nse"));
  const std::string accented_text = "r\xc3\xa9"
                                    "acteur.nse";
  CHECK(nse::app::path_text(accented) == accented_text);
  // ImGui fields contain UTF-8. The reverse conversion must use that same
  // encoding: path(string) uses the Windows ANSI code page and turns C3 A9
  // into two different characters on the systems this regression targets.
  CHECK(nse::app::path_from_text(accented_text) == accented);
  CHECK(nse::app::path_from_text(nse::app::path_text(accented)) == accented);

  // AND THE SAVE'S OWN MESSAGES NAME THE FILE THROUGH IT - the success message
  // included, which is the one composed after the write.
  const std::filesystem::path dir = work_dir("file-model-path-text");
  const std::filesystem::path target = dir / "named.nse";
  const FileOutcome wrote =
      nse::app::save_scenario(target, nse::app::new_scenario());
  REQUIRE(wrote.ok);
  CHECK(wrote.message.find(nse::app::path_text(target)) != std::string::npos);

  const FileOutcome refused = nse::app::save_scenario(
      dir / "no-such-directory" / "named.nse", nse::app::new_scenario());
  CHECK_FALSE(refused.ok);
  CHECK_FALSE(refused.message.empty());
}

TEST_CASE("file model: an unreadable recent file is an empty list, not an "
          "error",
          "[app][files]")
{
  // It is the app's own bookkeeping, not the user's data - G1-D2's non-fatal
  // contract applied to the one file the app owns.
  const std::filesystem::path dir = work_dir("file-model-recent-unreadable");

  const FileModel missing(dir / "never-written");
  CHECK(missing.recent().empty());

  // A directory where a file belongs is the same answer.
  const FileModel wrong_kind(dir);
  CHECK(wrong_kind.recent().empty());

  // And so is a file full of paths that are not there.
  const std::filesystem::path listing = dir / "recent";
  write_file(listing, "/no/such/file.nse\n/nor/this/one.nse\n");
  const FileModel pruned(listing);
  CHECK(pruned.recent().empty());
}

TEST_CASE("file model: a headless run is handed no recent-file path and "
          "writes none",
          "[app][files][committed]")
{
  // G5e-D6, THE CORE HALF. `main()` passes a recent-file path only when
  // `frames < 0`, so a scripted pass holds a model that CANNOT write one -
  // which is a value that makes the write impossible rather than a branch
  // inside a write, the same move G5d-D6 made for the memory budget. The
  // end-to-end half is the smoke job's, at A14.
  const std::filesystem::path dir = work_dir("file-model-headless");
  const std::filesystem::path target = dir / "saved.nse";

  EditModel model = cask_model();
  RunController controller(repo_data_handle());

  // No recent-file path at all - what `--frames` gets.
  FileModel files;
  REQUIRE(files.recent_file().empty());
  REQUIRE(files.save_as(target, model));
  REQUIRE(files.open(target, model, controller));

  // The save and the open both worked, and the list is remembered IN MEMORY -
  // it is ordinary state, and a session that cannot persist one has no reason
  // to stop having one. What cannot happen is the WRITE: the only file in the
  // directory is the scenario itself.
  CHECK(files.recent().size() == 1);
  std::size_t entries = 0;
  for(const std::filesystem::directory_entry &entry :
      std::filesystem::directory_iterator(dir))
  {
    CHECK(entry.path() == target);
    ++entries;
  }
  CHECK(entries == 1);
}

TEST_CASE("file model: set_recent_file switches backing path cleanly",
          "[app][files][committed]")
{
  const std::filesystem::path dir = work_dir("file-model-set-recent");
  const std::filesystem::path scenario_a = dir / "a.nse";
  const std::filesystem::path scenario_b = dir / "b.nse";
  const std::filesystem::path recent_one = dir / "recent_one";
  const std::filesystem::path recent_two = dir / "recent_two";

  EditModel model = cask_model();
  RunController controller(repo_data_handle());
  FileModel files(recent_one);

  REQUIRE(files.save_as(scenario_a, model));
  REQUIRE(files.open(scenario_a, model, controller));
  REQUIRE(files.save_as(scenario_b, model));

  // Switching to a new path that does not yet exist preserves and writes the
  // in-memory list to the new location.
  files.set_recent_file(recent_two);
  CHECK(files.recent_file() == recent_two);
  CHECK(files.recent().size() == 2);
  CHECK(std::filesystem::exists(recent_two));

  // Switching to an existing recent file reloads its stored entries.
  write_file(recent_one, nse::app::path_text(scenario_a) + "\n");
  files.set_recent_file(recent_one);
  CHECK(files.recent_file() == recent_one);
  REQUIRE(files.recent().size() == 1);
  CHECK(files.recent()[0].filename() == "a.nse");
}

TEST_CASE("file model: clear_recent empties list and clears backing file",
          "[app][files][committed]")
{
  const std::filesystem::path dir = work_dir("file-model-clear-recent");
  const std::filesystem::path scenario_a = dir / "a.nse";
  const std::filesystem::path recent_path = dir / "recent";

  EditModel model = cask_model();
  FileModel files(recent_path);
  REQUIRE(files.save_as(scenario_a, model));
  REQUIRE(files.recent().size() == 1);
  REQUIRE(std::filesystem::exists(recent_path));

  files.clear_recent();
  CHECK(files.recent().empty());
  CHECK(read_file(recent_path).empty());

  FileModel reloaded(recent_path);
  CHECK(reloaded.recent().empty());
}
