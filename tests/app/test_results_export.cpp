// The Results panel's CSV export (Phase 9 G5c A8), with the button taken off.
//
// WHAT THIS PART PROMISES is that the app's export directory is the one
// `nse_cli run --csv` writes - the same SET and the same BYTES - for the same
// scenario, seed, chunk, thread count and mesh plane. Half of that is
// structural since G5c-D5: the file list and the dispatch are ONE definition
// in `nse::sim::report` and both binaries read it, so there is no second list
// here to drift. What is left for a case is the half that IS the app's: that
// every file named by that definition is written, that nothing else is, and
// that each one holds exactly the bytes its own writer produces at the plane
// the UI asked for.
//
// THE END-TO-END COMPARISON - two directories written by two different
// binaries, diffed - is the part's own gate and is RUN BY HAND at its close,
// because driving `nse_app` needs a window. What is here is the same claim
// taken one file at a time, which is what a suite can hold on every platform.
//
// AND THE REFUSAL IS A `[threads]` CASE, because it is only a refusal while a
// worker is running (G5c-D6). The engine's writers read the MASTER tallies
// with no lock and a worker folds into those same objects under the merge
// lock; the controller's refusal is the one thing between a button press and a
// torn read. No ordinary case would produce that race by accident, because
// only a button press produces it - so the case presses the button.

#include "results_export.hpp"

#include "app_run_fixture.hpp"
#include "file_model.hpp"
#include "run_controller.hpp"

#include "nse/sim/report.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

using nse::app::CsvExport;
using nse::app::export_results_csv;
using nse::app::RunController;
using nse::app::RunState;
using nse::app::SnapshotRequest;

namespace
{

// A directory OF THIS CASE'S OWN under the build tree's work directory, emptied
// before it is used.
//
// NOT the system temp directory: /tmp is shared, so a name there is one any
// other process can create underneath a REQUIRE - the reason G5a's first
// review pass moved a case off it, and the reason tests/CMakeLists.txt hands
// this suite a writable directory of its own instead. One per case, because
// two cases sharing a directory is the same problem one scope in.
std::filesystem::path work_dir(const std::string &name)
{
  const std::filesystem::path dir =
      std::filesystem::path(NSE_TEST_WORK_DIR) / name;
  std::error_code ec;
  std::filesystem::remove_all(dir, ec);
  return dir;
}

std::string read_file(const std::filesystem::path &path)
{
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in),
                     std::istreambuf_iterator<char>());
}

// One finished run, driven exactly as the frame loop drives it.
std::unique_ptr<RunController> finished_controller(std::uint64_t histories = 16)
{
  auto controller =
      std::make_unique<RunController>(nse_test_app::repo_data_handle());
  controller->parameters().chunk = 8;
  REQUIRE(controller->start(nse_test_app::cask_scenario(histories)));
  REQUIRE(nse_test_app::drain(*controller));
  REQUIRE(controller->state() == RunState::finished);
  return controller;
}

} // namespace

TEST_CASE("export: UTF-8 directories and failure messages preserve the name",
          "[app][export][committed]")
{
  const auto controller = finished_controller();
  const auto root = work_dir("export-utf8");
  const auto expected = root / std::filesystem::path(u8"r\u00e9acteur");
  const std::string typed = nse::app::path_text(root) + "/r\xc3\xa9"
                                                        "acteur";
  const CsvExport wrote =
      controller->export_results(nse::app::path_from_text(typed));
  INFO(wrote.message);
  REQUIRE(wrote.ok);
  CHECK(wrote.directory == expected);
  CHECK(nse::app::path_text(wrote.directory) == typed);
  for(const auto &file : wrote.files)
    CHECK_FALSE(read_file(expected / file).empty());

  // A file where a directory is wanted must report the same UTF-8 name,
  // including on Windows where path::string() uses the native code page.
  const auto blocked = root / std::filesystem::path(u8"bloqu\u00e9");
  {
    std::ofstream file(blocked);
    REQUIRE(file.good());
    file << "not a directory";
  }
  const CsvExport refused = controller->export_results(blocked);
  CHECK_FALSE(refused.ok);
  CHECK(refused.message.find(nse::app::path_text(blocked)) !=
        std::string::npos);
}

TEST_CASE(
    "export: every file is its own writer's bytes, at the plane asked for",
    "[app][export][committed]")
{
  const std::unique_ptr<RunController> controller = finished_controller();
  const std::filesystem::path dir = work_dir("export-bytes");

  // A NON-DEFAULT PLANE, so an export that ignored the request and wrote the
  // CLI's default middle z plane would fail here rather than agree by
  // coincidence. The committed cask's mesh is 8x8x8, so y:3 exists.
  controller->request_mesh_slice(nse::sim::MeshAxis::y, 3);
  const CsvExport wrote = controller->export_results(dir);
  INFO("export message: " << wrote.message);
  REQUIRE(wrote.ok);
  CHECK(wrote.message.empty());

  const nse::sim::RunSetup &setup = *controller->setup();
  const nse::sim::RunResult &result = *controller->result();

  std::set<std::string> expected;
  for(const nse::sim::CsvFile file : nse::sim::csv_files())
  {
    const std::string name = nse::sim::csv_file_name(file);
    expected.insert(name);
    INFO("file: " << name);
    REQUIRE(std::filesystem::exists(dir / name));

    std::ostringstream reference;
    nse::sim::write_csv(reference, file, setup, result, nse::sim::MeshAxis::y,
                        3);
    // BYTE FOR BYTE, not line for line: the export is an interchange format
    // and its consumer diffs it.
    CHECK(read_file(dir / name) == reference.str());
  }

  // THE SET, IN BOTH DIRECTIONS. A file the definition names is one the export
  // wrote (above), and a file in the directory is one the definition names -
  // the second is what would catch an export that quietly wrote something
  // extra, which is the shape a `--csv` consumer has to special-case.
  std::set<std::string> found;
  for(const auto &entry : std::filesystem::directory_iterator(dir))
    found.insert(entry.path().filename().string());
  CHECK(found == expected);
  CHECK(std::vector<std::string>(expected.begin(), expected.end()).size() ==
        wrote.files.size());
  // What it reports having written is what it wrote, in the definition's own
  // order.
  std::vector<std::string> names;
  for(const nse::sim::CsvFile file : nse::sim::csv_files())
    names.emplace_back(nse::sim::csv_file_name(file));
  CHECK(wrote.files == names);
  CHECK(wrote.directory == dir);

  // AND THE CONTROLLER ADDS ONLY THE REFUSAL. The export path is a core
  // function taking a directory precisely so a case can call it with no window
  // (A8), and the button calls the same one through the controller - so the
  // two must produce the same directory. Anything else would mean the
  // controller was choosing a plane, a setup or a result of its own.
  const std::filesystem::path direct = work_dir("export-bytes-direct");
  SnapshotRequest request;
  request.mesh_axis = nse::sim::MeshAxis::y;
  request.mesh_index = 3;
  const CsvExport plain = export_results_csv(direct, setup, result, request);
  REQUIRE(plain.ok);
  CHECK(plain.files == wrote.files);
  for(const std::string &name : names)
  {
    INFO("file: " << name);
    CHECK(read_file(direct / name) == read_file(dir / name));
  }
}

TEST_CASE("export: the slice it writes is the one the UI is looking at",
          "[app][export][committed]")
{
  // G5c-D7: `write_mesh_slice_csv` needs an axis and an index, and the app
  // passes the UI's current request - the plane the user is looking at, which
  // is the only answer that is not a surprise. Two exports of ONE run at two
  // planes therefore differ in exactly one file.
  const std::unique_ptr<RunController> controller = finished_controller();

  controller->request_mesh_slice(nse::sim::MeshAxis::z, 0);
  const std::filesystem::path first = work_dir("export-slice-z0");
  REQUIRE(controller->export_results(first).ok);

  controller->request_mesh_slice(nse::sim::MeshAxis::x, 5);
  const std::filesystem::path second = work_dir("export-slice-x5");
  REQUIRE(controller->export_results(second).ok);

  for(const nse::sim::CsvFile file : nse::sim::csv_files())
  {
    const std::string name = nse::sim::csv_file_name(file);
    INFO("file: " << name);
    const bool same = read_file(first / name) == read_file(second / name);
    CHECK(same == (file != nse::sim::CsvFile::mesh_slice));
  }
}

TEST_CASE("export: an out-of-range plane is answered, not refused",
          "[app][export][committed]")
{
  // The writer's own answer - the header and no rows - exactly as it is for
  // `nse_cli`, so nothing new refuses here. A stale selection in a panel is
  // the caller's index rather than a scenario problem
  // (`fold_cell_dose`'s precedent).
  const std::unique_ptr<RunController> controller = finished_controller(8);
  controller->request_mesh_slice(nse::sim::MeshAxis::z, 4000);
  const std::filesystem::path dir = work_dir("export-slice-past");
  const CsvExport wrote = controller->export_results(dir);
  INFO("export message: " << wrote.message);
  REQUIRE(wrote.ok);

  std::ostringstream reference;
  nse::sim::write_mesh_slice_csv(reference, *controller->setup(),
                                 nse::sim::MeshAxis::z, 4000);
  const std::string written = read_file(dir / "mesh_slice.csv");
  CHECK(written == reference.str());
  // The header and nothing else.
  CHECK(std::count(written.begin(), written.end(), '\n') == 1);
}

TEST_CASE("export: turning a finished mesh a different way up still writes a "
          "plane",
          "[app][export][committed]")
{
  // THE THIRD REVIEW PASS'S FINDING, in the place a user meets it: the CSV.
  // The default plane used to be resolved at `start()` alone, so an axis chosen
  // after a run had ENDED carried the old axis's index across - and on a mesh
  // that is not a cube that index can be past the end of the new axis. No
  // further callback is made once a run has ended, so nothing corrected it and
  // the export followed the request into a file with a header and no rows.
  //
  // A MESH THAT IS NOT A CUBE, for the reason the controller's own case gives:
  // on the committed 8x8x8 every axis has the same middle plane and a carried
  // index is right by coincidence. 4 x 8 x 16 makes the z default (8) a plane
  // x does not have.
  nse::sim::Scenario scenario = nse_test_app::cask_scenario(16);
  REQUIRE(scenario.tallies.mesh.enabled);
  scenario.tallies.mesh.nx = 4;
  scenario.tallies.mesh.ny = 8;
  scenario.tallies.mesh.nz = 16;

  RunController controller(nse_test_app::repo_data_handle());
  controller.parameters().chunk = 8;
  REQUIRE(controller.start(scenario));
  REQUIRE(nse_test_app::drain(controller));
  REQUIRE(controller.state() == RunState::finished);
  // The default the run resolved: the middle plane along z.
  REQUIRE(controller.request().mesh_index == 8);

  controller.request_mesh_axis(nse::sim::MeshAxis::x);
  const std::filesystem::path dir = work_dir("export-axis-after-run");
  const CsvExport wrote = controller.export_results(dir);
  INFO("export message: " << wrote.message);
  REQUIRE(wrote.ok);

  // THE ASSERTION IS THE ROWS. The plane is x's middle one (4 planes, so 2),
  // and the file holds the header plus one row per voxel of that plane -
  // ny x nz = 128 - rather than the header alone.
  const std::string written = read_file(dir / "mesh_slice.csv");
  CHECK(std::count(written.begin(), written.end(), '\n') == 1 + 8 * 16);
  std::ostringstream reference;
  nse::sim::write_mesh_slice_csv(reference, *controller.setup(),
                                 nse::sim::MeshAxis::x, 2);
  CHECK(written == reference.str());
}

TEST_CASE("export: with no finished run there is nothing to export",
          "[app][export][committed]")
{
  RunController controller(nse_test_app::repo_data_handle());
  const std::filesystem::path dir = work_dir("export-no-run");
  const CsvExport before = controller.export_results(dir);
  CHECK_FALSE(before.ok);
  CHECK_FALSE(before.message.empty());
  CHECK(before.files.empty());
  // NOTHING WAS WRITTEN, which is the half a message alone would not say: a
  // refusal that had already made the directory would leave a consumer looking
  // at an empty export rather than at no export.
  CHECK_FALSE(std::filesystem::exists(dir));
}

TEST_CASE("export: the button's query and the refusal are one function",
          "[app][export][committed]")
{
  // A PANEL MAY NOT ASSEMBLE A PREDICATE THE CONTROLLER ALREADY OWNS. The
  // Export button greys on `can_export()` and `export_results` refuses on the
  // same function, so the affordance and the refusal cannot come apart - which
  // is the two-lists defect this part spent a commit removing one seam over,
  // in a smaller register.
  RunController controller(nse_test_app::repo_data_handle());
  const std::filesystem::path dir = work_dir("export-can");

  CHECK_FALSE(controller.can_export()); // no run yet
  CHECK_FALSE(controller.export_results(dir).ok);

  REQUIRE(controller.start(nse_test_app::cask_scenario(8)));
  CHECK_FALSE(controller.can_export()); // in flight
  CHECK_FALSE(controller.export_results(dir).ok);

  REQUIRE(nse_test_app::drain(controller));
  REQUIRE(controller.state() == RunState::finished);
  CHECK(controller.can_export());
  CHECK(controller.export_results(dir).ok);
}

TEST_CASE("export: a directory that cannot be made is a message, not a throw",
          "[app][export][committed]")
{
  // G5-D4's fence, at the one call in this part that touches the filesystem.
  // The path's PARENT is an ordinary file, so creating it fails on every
  // platform without needing a permission the test process may or may not
  // have - and gating on a capability rather than on a proxy for it is this
  // suite's own rule (`if(EXISTS "/dev/full")`, never `if(UNIX)`).
  const std::unique_ptr<RunController> controller = finished_controller(8);
  const std::filesystem::path base = work_dir("export-blocked");
  std::filesystem::create_directories(base);
  const std::filesystem::path blocker = base / "not-a-directory";
  {
    std::ofstream out(blocker, std::ios::binary);
    out << "this is a file\n";
  }
  REQUIRE(std::filesystem::is_regular_file(blocker));

  const CsvExport wrote = controller->export_results(blocker / "csv");
  CHECK_FALSE(wrote.ok);
  CHECK(wrote.message.find("export directory") != std::string::npos);
  CHECK(wrote.files.empty());

  // AND A PATH THAT IS ITSELF A FILE, which is the arm that carries the
  // REASON - and the one the G5c review pass found the message losing it in.
  // The two arms fail the same way and report differently: for a path whose
  // PARENT is a file the `is_directory` query fails too and has ENOTDIR to
  // give, but for a path that IS a file the query simply answers "no, and no
  // error" - it looked, and what it found was a file. The export therefore has
  // to have kept `create_directories`' own code rather than the query's, which
  // is a distinction only this arm can see: reusing one `std::error_code`
  // across both calls passes above and prints a bare path here.
  //
  // THE REASON IS DERIVED, NOT SPELLED, because the text is the platform's
  // own: asking the same question the export asked, on the same box, is what
  // makes the assertion platform-independent without gating on a platform.
  const CsvExport onto_a_file = controller->export_results(blocker);
  CHECK_FALSE(onto_a_file.ok);
  CHECK(onto_a_file.message.find("export directory") != std::string::npos);
  CHECK(onto_a_file.files.empty());
  std::error_code why;
  std::filesystem::create_directories(blocker, why);
  INFO("create_directories said: " << why.message());
  REQUIRE(why); // the export's own failure, reproduced
  CHECK(onto_a_file.message.find(why.message()) != std::string::npos);
  // The file is still a file: a refused export writes nothing, and least of
  // all over the thing that refused it.
  CHECK(std::filesystem::is_regular_file(blocker));

  // AND AN EMPTY PATH IS ITS OWN REFUSAL, because the panel's path box starts
  // empty and a press with nothing typed must not write into the working
  // directory.
  const CsvExport nowhere = controller->export_results(std::filesystem::path{});
  CHECK_FALSE(nowhere.ok);
  CHECK_FALSE(nowhere.message.empty());
}

TEST_CASE("export: refused while a run is in flight, taken once it is not",
          "[app][export][committed][threads]")
{
  // THE ONE RACE IN THIS PART, and the only way to reach it is a button press
  // (G5c-D6). The writers read the master tallies with no lock; a worker folds
  // into those same objects under the merge lock, which a UI-thread writer
  // does not hold.
  //
  // A HISTORY COUNT NOTHING CAN REACH, on G5b's own review finding: a case
  // that asserts something about a run IN FLIGHT over a count the host can
  // finish makes the host's speed the thing under test. This costs one chunk,
  // not the count - a cancel lands on the next chunk boundary.
  RunController controller(nse_test_app::repo_data_handle());
  controller.parameters().chunk = 4;
  REQUIRE(controller.start(nse_test_app::cask_scenario(1'000'000)));
  REQUIRE(controller.busy());

  const std::filesystem::path dir = work_dir("export-in-flight");
  const CsvExport refused = controller.export_results(dir);
  CHECK_FALSE(refused.ok);
  CHECK(refused.message.find("in flight") != std::string::npos);
  CHECK(refused.files.empty());
  CHECK_FALSE(std::filesystem::exists(dir));

  REQUIRE(nse_test_app::wait_compiling(controller));
  controller.request_stop();
  REQUIRE(nse_test_app::drain(controller));
  REQUIRE(controller.state() == RunState::finished);
  REQUIRE(controller.result().has_value());
  CHECK(controller.result()->cancelled);

  // AND THE SAME EXPORT SUCCEEDS ONCE THE RUN HAS BEEN COLLECTED - a cancelled
  // run is a finished run with fewer histories in it, not a fragment, so its
  // numbers are exportable and the summary says `cancelled,1`.
  const CsvExport taken = controller.export_results(dir);
  INFO("export message: " << taken.message);
  REQUIRE(taken.ok);
  CHECK(taken.files.size() == nse::sim::csv_files().size());
  CHECK(read_file(dir / "summary.csv").find("cancelled,1") !=
        std::string::npos);
}

TEST_CASE("export: stopping during compile cancels cleanly with nothing to "
          "export",
          "[app][export][committed][threads]")
{
  RunController controller(nse_test_app::repo_data_handle());
  REQUIRE(controller.start(nse_test_app::cask_scenario(1'000'000)));
  REQUIRE(controller.state() == RunState::compiling);
  REQUIRE(controller.busy());

  const std::filesystem::path dir = work_dir("export-stop-compiling");
  const CsvExport refused = controller.export_results(dir);
  CHECK_FALSE(refused.ok);
  CHECK(refused.message.find("in flight") != std::string::npos);
  CHECK_FALSE(std::filesystem::exists(dir));

  controller.request_stop();
  CHECK(controller.state() == RunState::cancelling);
  REQUIRE(nse_test_app::drain(controller));
  CHECK(controller.state() == RunState::idle);
  CHECK_FALSE(controller.can_export());
  CHECK_FALSE(controller.result().has_value());
  CHECK(controller.setup() == nullptr);
}

TEST_CASE("export: the display budget never reaches the CSV",
          "[app][export][committed]")
{
  // THE FULL-RESOLUTION CSV STAYS ON THE ENGINE'S WRITER (Phase 9 C-D5). G6c
  // gives the GUI a display budget and a voxel selection so a large plane can
  // be drawn at a bounded cost; an EXPORT is not a picture, and a file that
  // silently held a sampled texture instead of the plane would be the same
  // defect as a tally that quietly reported part of its answer. So the export
  // is taken twice over one finished run - once with no cap, once with a cap
  // that really does sample the drawn picture - and the bytes are compared.
  const auto controller = finished_controller();
  const auto first = work_dir("export-budget-full");
  const CsvExport full = controller->export_results(first);
  INFO(full.message);
  REQUIRE(full.ok);

  controller->request_display_budget(4);
  controller->select_mesh_voxel(0, 0);
  controller->poll();
  // The PICTURE is sampled, which is what makes the comparison below mean
  // something: without this the two exports would be identical for the trivial
  // reason that nothing changed.
  REQUIRE(controller->frame() != nullptr);
  REQUIRE(controller->frame()->mesh.available);
  REQUIRE(controller->frame()->mesh.sampled);

  const auto second = work_dir("export-budget-capped");
  const CsvExport capped = controller->export_results(second);
  INFO(capped.message);
  REQUIRE(capped.ok);
  REQUIRE(capped.files == full.files);
  for(const auto &name : full.files)
    CHECK(read_file(second / name) == read_file(first / name));
}
