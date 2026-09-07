#pragma once

// The Results panel's CSV export (Phase 9 G5c A8), with the button taken off.
//
// WHAT IT WRITES IS WHAT `nse_cli run --csv` WRITES - the same SET and the
// same BYTES - and that is structural rather than careful (G5c-D5). The file
// list and the dispatch are ONE definition in `nse::sim::report`
// (`csv_files()`, `csv_file_name()`, `write_csv()`), which the CLI reads too,
// so there is no second list here to drift from the first. This file is the
// part that is genuinely the app's: opening a stream per file, and turning a
// filesystem failure into a message rather than an exception.
//
// IT IS A CORE FUNCTION AND NOT A BUTTON, which is what makes it testable: a
// case calls it with no window and compares each file it wrote against the
// writer that owns those bytes. The Export button calls exactly this, through
// the controller.
//
// THE SLICE IS THE UI's (G5c-D7). `write_mesh_slice_csv` needs an axis and an
// index - a 3D array has no natural CSV, so the mesh's export is a PLANE - and
// the plane this passes is the one the user is looking at, which is the only
// answer that is not a surprise. `nse_cli` defaults to the middle plane and
// takes `--mesh-slice` for any other, so "byte-identical" is a sentence about
// a plane both sides were TOLD. An out-of-range request is answered by the
// writer itself (header, no rows) exactly as it is for the CLI, so nothing
// here refuses one.
//
// AND IT IS AN IDLE-SIDE OPERATION (G5c-D6), which is NOT a tidiness rule.
// The writers read the MASTER tallies with no lock
// (`setup.tallies().flux(...)`, `mesh->voxel_flux(...)`) and a worker folds
// into those same objects under the merge lock, which a UI-thread writer does
// not hold. `RunController::export_results` is therefore the only thing that
// hands a setup and a result over, and it refuses while `busy()` - the one
// thing standing between a button press and a torn read.

#include "run_snapshot.hpp"

#include "nse/sim/run_setup.hpp"
#include "nse/sim/simulation.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace nse::app
{

// What an export did, in the shape a panel draws: it either wrote every file
// or it says which one it could not and why.
struct CsvExport
{
  bool ok = false;
  // Empty when `ok`. Otherwise the reason in the user's terms, naming the path
  // it failed on - the app's half of G5-D4's fence, which is that an engine or
  // filesystem failure becomes a message and never an exception in the frame
  // loop.
  std::string message;
  // The file NAMES written, in `csv_files()`'s own order. A panel says "7
  // files written to ..." from this rather than from a number it knows
  // separately.
  std::vector<std::string> files;
  // The directory they went to, as it was resolved.
  std::filesystem::path directory;
};

// Write the whole `--csv` set into `directory`, creating it if it is not
// there. Never throws: every failure - a directory that cannot be made, a file
// that cannot be opened, a write that fails part way - comes back as
// `ok == false` and a message.
//
// STOPS AT THE FIRST FAILURE, exactly as `nse_cli` does: a half-written export
// that reported success is the shape this project refuses everywhere, and a
// caller that wants to know how far it got has `files`.
CsvExport export_results_csv(const std::filesystem::path &directory,
                             const sim::RunSetup &setup,
                             const sim::RunResult &result,
                             const SnapshotRequest &request);

} // namespace nse::app
