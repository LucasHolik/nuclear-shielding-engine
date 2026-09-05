// RunSnapshot and its pure functions (Phase 9 G5a A2), with no window and no
// publisher anywhere near them.
//
// This is the half of G5-D2 that makes the stage testable: everything a panel
// could get wrong about a number is in a function here, so it can be driven
// with no ImGui, no GL and no run at all where the input is synthetic. What is
// pinned:
//
//   * DECIMATION PRESERVES THE TOTALS at every budget, including 0 and a
//     budget larger than the set - which is V-P9f's own wording for the app,
//     and G4-D7's "never silently truncate the picture without saying so" one
//     seam over;
//   * the kept set is a PREFIX of the recorder's own ascending-history order,
//     so the picture does not reshuffle itself as the run grows;
//   * an out-of-range slice request is ANSWERED, never thrown -
//     fold_cell_dose's precedent for a stale selection in a panel;
//   * a run with no mesh and no recorder makes a VALID snapshot that says so,
//     rather than one that draws zeros looking like measurements;
//   * the freeze formula the copy-once rule rests on is the engine's own
//     (G4-D15), including the `min` branch a run shorter than its history gate
//     takes.

#include "run_snapshot.hpp"

#include "app_run_fixture.hpp"
#include "track_state.hpp"

#include "nse/sim/report.hpp"
#include "nse/tally/dose.hpp"
#include "nse/tally/mesh_tally.hpp"
#include "nse/tally/track_length_tally.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

using nse::app::decimate_tracks;
using nse::app::fill_mesh_slice;
using nse::app::fill_snapshot;
using nse::app::MeshSliceSnapshot;
using nse::app::read_invariants;
using nse::app::RunInvariants;
using nse::app::RunSnapshot;
using nse::app::SnapshotRequest;
using nse::app::TracksSnapshot;
using nse::transport::ParticleType;
using nse::transport::TrackCaps;
using nse::transport::TrackRecorder;

namespace
{

// The committed cask, run for a handful of histories, with its snapshot taken
// from the finished tallies. `fill_snapshot` is written for the observer's
// three parameters and does not care that the run is over - which is what lets
// most of this file be a plain unit test.
struct SnapshotOfCask
{
  std::unique_ptr<nse::sim::RunSetup> setup;
  RunInvariants invariants;
  RunSnapshot snapshot;
};

SnapshotOfCask snapshot_of_cask(const SnapshotRequest &request,
                                std::uint64_t histories = 8)
{
  SnapshotOfCask out;
  const nse::sim::Scenario scenario = nse_test_app::cask_scenario(histories);
  out.setup = nse_test_app::compile_cask(scenario);
  const nse::sim::RunResult result =
      nse::sim::make_simulation(*out.setup).run(histories);

  out.invariants = read_invariants(*out.setup, histories, 1024);
  nse::sim::RunProgress progress;
  progress.histories_done = result.histories;
  progress.histories_requested = histories;
  progress.seconds = result.seconds;
  fill_snapshot(out.snapshot, out.invariants, progress,
                out.setup->tallies().view(), request);
  return out;
}

} // namespace

TEST_CASE("snapshot: the invariants come off the compiled run",
          "[app][snapshot]")
{
  const nse::sim::Scenario scenario = nse_test_app::cask_scenario();
  const std::unique_ptr<nse::sim::RunSetup> setup =
      nse_test_app::compile_cask(scenario);
  const RunInvariants inv = read_invariants(*setup, scenario.histories, 1024);

  // The labels a panel puts beside a number, and they are the scenario's.
  REQUIRE(inv.cell_labels.size() == scenario.shells.size());
  CHECK(inv.cell_labels.front() == scenario.shells.front().label);
  CHECK(inv.cell_materials.size() == inv.cell_labels.size());
  CHECK(inv.cell_volumes == setup->cell_volumes());

  // THE AXIS THE TALLY CANNOT GIVE. TrackLengthTally keeps its edges private,
  // so a spectrum's x-axis is only reachable through the spec - which is the
  // whole reason read_invariants takes a RunSetup rather than the callback's
  // three parameters.
  REQUIRE(inv.photon.enabled);
  CHECK(inv.photon.edges_MeV == scenario.tallies.photon.edges_MeV);
  CHECK(inv.photon.edges_MeV.size() == inv.photon.bins + 1);
  CHECK(inv.photon.dose_table == scenario.tallies.photon.dose_table);
  CHECK(inv.photon.table != nullptr); // the committed cask names one
  REQUIRE(inv.neutron.enabled);
  CHECK(inv.neutron.table != nullptr);
  CHECK_FALSE(inv.electron.enabled); // off in the committed cask
  CHECK(inv.electron.table == nullptr);

  // The mesh's shape and the ONE sentence about what a voxel means, taken from
  // the engine's own mesh_quantity() rather than assembled here.
  REQUIRE(inv.has_mesh);
  CHECK(inv.mesh_nx == scenario.tallies.mesh.nx);
  CHECK(inv.mesh_ny == scenario.tallies.mesh.ny);
  CHECK(inv.mesh_nz == scenario.tallies.mesh.nz);
  CHECK(inv.mesh_quantity == nse::sim::mesh_quantity(*setup));

  // The committed cask records nothing, which is one of G4-D13's two arms.
  CHECK_FALSE(inv.has_tracks);
}

TEST_CASE("snapshot: the numbers are the tallies' own", "[app][snapshot]")
{
  const SnapshotOfCask taken = snapshot_of_cask(SnapshotRequest{});
  const nse::tally::TrackLengthTally *flux =
      taken.setup->tallies().flux(ParticleType::neutron);
  REQUIRE(flux != nullptr);

  const nse::app::SpeciesSnapshot &neutron = taken.snapshot.neutron;
  REQUIRE(neutron.enabled);
  REQUIRE(neutron.cells == flux->regions());
  REQUIRE(neutron.bins == flux->bins());
  for(std::size_t cell = 0; cell < neutron.cells; ++cell)
    for(std::size_t bin = 0; bin < neutron.bins; ++bin)
    {
      const std::size_t at = cell * neutron.bins + bin;
      // EQUALITY, not a tolerance: it is the same accumulator read twice, and
      // a tolerance here would pass exactly the transcription error this
      // exists to refuse. It is also the shape A7's identity case takes
      // against the engine's own writers.
      CHECK(neutron.flux[at] == flux->region_flux(cell, bin));
      CHECK(neutron.relative_error[at] ==
            flux->region_relative_error(cell, bin));
    }

  // The folded dose is the engine's fold, over the same edges and the same
  // per-bin values.
  REQUIRE(neutron.dose_available);
  for(std::size_t cell = 0; cell < neutron.cells; ++cell)
  {
    const nse::sim::DoseResult expected =
        nse::sim::fold_cell_dose(*taken.setup, ParticleType::neutron, cell);
    REQUIRE(expected.available);
    CHECK(neutron.dose[cell] == expected.value);
  }

  // An off species draws nothing rather than zeros that look like a
  // measurement.
  CHECK_FALSE(taken.snapshot.electron.enabled);
  CHECK(taken.snapshot.electron.flux.empty());

  // The deposition column, per cell, with its error bar beside it.
  REQUIRE(taken.snapshot.deposition_available);
  CHECK(taken.snapshot.deposited_MeV.size() ==
        taken.setup->cell_volumes().size());
  CHECK(taken.snapshot.deposited_relative_error.size() ==
        taken.snapshot.deposited_MeV.size());
}

TEST_CASE("snapshot: a mesh slice carries the planes it is one of",
          "[app][snapshot]")
{
  SnapshotRequest request;
  request.mesh_axis = nse::sim::MeshAxis::z;
  request.mesh_index = 3;
  const SnapshotOfCask taken = snapshot_of_cask(request);

  const MeshSliceSnapshot &slice = taken.snapshot.mesh;
  REQUIRE(slice.available);
  CHECK(slice.index == 3);
  CHECK(slice.rows == taken.invariants.mesh_nx);
  CHECK(slice.cols == taken.invariants.mesh_ny);
  CHECK(slice.value.size() == slice.rows * slice.cols);
  CHECK(slice.relative_error.size() == slice.value.size());
  // THE TOTAL THE PICTURE IS A PART OF (G5-D3): one plane of nz, and the
  // snapshot says which and of how many.
  CHECK(slice.planes == taken.invariants.mesh_nz);

  // The values are the tally's own, voxel for voxel, in i-outer order - the
  // ordering write_mesh_slice_csv walks, so the panel and the CSV cannot
  // disagree about which cell of the picture is which.
  const nse::tally::MeshTally *mesh = taken.setup->tallies().mesh();
  REQUIRE(mesh != nullptr);
  for(std::size_t i = 0; i < slice.rows; ++i)
    for(std::size_t j = 0; j < slice.cols; ++j)
    {
      const std::size_t voxel = mesh->grid().index(i, j, request.mesh_index);
      CHECK(slice.value[i * slice.cols + j] == mesh->voxel_flux(voxel));
      CHECK(slice.relative_error[i * slice.cols + j] ==
            mesh->voxel_relative_error(voxel));
    }
}

TEST_CASE("snapshot: a mode-B mesh slice folds the voxel spectrum",
          "[app][snapshot]")
{
  // THE OTHER MESH MODE, which the committed cask does not use - so without
  // this case the folding half of fill_mesh_slice has no caller in the suite
  // at all, and the mode-A half above would pass whatever it did. The scenario
  // is the committed one with `mode` flipped: `edges_MeV` serves both modes
  // (G3c-D2), so nothing else moves.
  nse::sim::Scenario scenario = nse_test_app::cask_scenario(64);
  scenario.tallies.mesh.mode = nse::tally::MeshMode::EnergyBinned;
  const std::unique_ptr<nse::sim::RunSetup> setup =
      nse_test_app::compile_cask(scenario);
  const nse::sim::RunResult result =
      nse::sim::make_simulation(*setup).run(scenario.histories);

  const RunInvariants inv = read_invariants(*setup, scenario.histories, 1024);
  REQUIRE(inv.has_mesh);
  REQUIRE(inv.mesh_energy_binned);
  REQUIRE(inv.mesh_table != nullptr); // the committed spec names one

  SnapshotRequest request;
  request.mesh_axis = nse::sim::MeshAxis::z;
  request.mesh_index = 4;
  RunSnapshot snapshot;
  nse::sim::RunProgress progress;
  progress.histories_done = result.histories;
  progress.histories_requested = scenario.histories;
  fill_snapshot(snapshot, inv, progress, setup->tallies().view(), request);
  REQUIRE(snapshot.mesh.available);

  // THE SPEC'S EDGES AND THE TALLY'S ARE ONE LIST, which is what lets the fold
  // ask the tally being read rather than the copy on the invariants: a mode-B
  // MeshTally is built as MeshTally(grid, spec.edges_MeV), and its constructor
  // is what checked them against its own bin count. Asserted rather than
  // assumed, because it is the whole argument for reading them there.
  const nse::tally::MeshTally *mesh = setup->tallies().mesh();
  REQUIRE(mesh != nullptr);
  CHECK(mesh->energy_edges() == scenario.tallies.mesh.edges_MeV);
  CHECK(mesh->bins() == mesh->energy_edges().size() - 1);

  // The value is the folded spectrum and the error bar is the worst among the
  // bins that CONTRIBUTED - write_mesh_slice_csv's own two rules, computed here
  // from the SPEC's side of that identity. The full comparison against that
  // writer's output is A7's.
  double slice_total = 0.0;
  for(std::size_t i = 0; i < snapshot.mesh.rows; ++i)
    for(std::size_t j = 0; j < snapshot.mesh.cols; ++j)
    {
      const std::size_t voxel = mesh->grid().index(i, j, request.mesh_index);
      const std::vector<double> spectrum = mesh->voxel_spectrum(voxel);
      const double folded = nse::tally::fold_flux_to_dose(
          scenario.tallies.mesh.edges_MeV, spectrum, *inv.mesh_table);
      double worst = 0.0;
      for(std::size_t bin = 0; bin < mesh->bins(); ++bin)
        if(spectrum[bin] > 0.0)
          worst = std::max(worst, mesh->voxel_relative_error(voxel, bin));

      const std::size_t at = i * snapshot.mesh.cols + j;
      CHECK(snapshot.mesh.value[at] == folded);
      CHECK(snapshot.mesh.relative_error[at] == worst);
      slice_total += snapshot.mesh.value[at];
    }
  // NOT A SLICE OF ZEROS: an identity over an untouched plane would hold for
  // any arithmetic at all, which is the vacuous half every check here has to
  // rule out.
  CHECK(slice_total > 0.0);
}

TEST_CASE("snapshot: an out-of-range slice request answers empty",
          "[app][snapshot]")
{
  const nse::sim::MeshAxis axis = GENERATE(
      nse::sim::MeshAxis::x, nse::sim::MeshAxis::y, nse::sim::MeshAxis::z);
  SnapshotRequest request;
  request.mesh_axis = axis;
  request.mesh_index = 40; // the committed mesh is 8 x 8 x 8
  const SnapshotOfCask taken = snapshot_of_cask(request);

  // ANSWERED, NOT DIAGNOSED. A stale selection in a panel - a slice index left
  // over from a bigger mesh - is the caller's own index, not a scenario
  // problem, and it must never reach the run as a throw: the observer runs
  // inside the merge critical section, where a throwing observer is a RUN
  // failure.
  CHECK_FALSE(taken.snapshot.mesh.available);
  CHECK(taken.snapshot.mesh.value.empty());
  CHECK(taken.snapshot.mesh.relative_error.empty());
  // And it still says how many planes there ARE, which is what a panel needs
  // to clamp the box back into range.
  CHECK(taken.snapshot.mesh.planes == 8);
  CHECK(taken.snapshot.mesh.index == 40);
}

TEST_CASE("snapshot: a run with no mesh and no recorder is valid and says so",
          "[app][snapshot]")
{
  nse::sim::Scenario scenario = nse_test_app::cask_scenario(4);
  scenario.tallies.mesh.enabled = false;
  scenario.tracks.enabled = false;
  const std::unique_ptr<nse::sim::RunSetup> setup =
      nse_test_app::compile_cask(scenario);
  const nse::sim::RunResult result =
      nse::sim::make_simulation(*setup).run(scenario.histories);

  const RunInvariants inv = read_invariants(*setup, scenario.histories, 1024);
  CHECK_FALSE(inv.has_mesh);
  CHECK_FALSE(inv.has_tracks);
  CHECK(inv.mesh_quantity == "none"); // the engine's own word for it

  RunSnapshot snapshot;
  nse::sim::RunProgress progress;
  progress.histories_done = result.histories;
  progress.histories_requested = scenario.histories;
  fill_snapshot(snapshot, inv, progress, setup->tallies().view(),
                SnapshotRequest{});

  // The spectra are still there - switching the mesh off costs the mesh and
  // nothing else.
  CHECK(snapshot.photon.enabled);
  CHECK(snapshot.progress.histories_done == result.histories);
  // And the two absences are STATED rather than left to be inferred from an
  // empty vector.
  CHECK_FALSE(snapshot.mesh.available);
  CHECK(snapshot.mesh.planes == 0);
  CHECK_FALSE(snapshot.has_tracks());
  CHECK(snapshot.tracks == nullptr);
}

TEST_CASE("snapshot: track decimation preserves the totals at every budget",
          "[app][snapshot][tracks]")
{
  // Twelve synthetic tracks, ascending by history, each with a different
  // vertex count so a wrong range shows up as a wrong shape rather than as a
  // plausible one.
  TrackRecorder recorder(TrackCaps{32, 64, 4096});
  constexpr std::size_t kTracks = 12;
  for(std::uint64_t h = 0; h < kTracks; ++h)
    nse_test::record_track(recorder, h, static_cast<std::size_t>(h % 5) + 1);
  REQUIRE(recorder.tracks_recorded() == kTracks);

  const std::size_t budget = GENERATE(std::size_t{0}, 1, 5, 11, 12, 13, 1000);
  TracksSnapshot snapshot;
  decimate_tracks(snapshot, recorder, budget);

  // THE TOTALS ARE THE RUN'S, NEVER THE PICTURE'S. This is what "decimation
  // preserves totals" means for a track set (V-P9f): a snapshot showing 5 of
  // 12 carries both numbers, so a panel can say so.
  CHECK(snapshot.total_tracks == recorder.tracks_recorded());
  CHECK(snapshot.total_vertices == recorder.vertices().size());
  CHECK(snapshot.tracks_dropped == recorder.tracks_dropped());
  CHECK(snapshot.vertices_dropped == recorder.vertices_dropped());

  const std::size_t kept = std::min(budget, kTracks);
  REQUIRE(snapshot.tracks.size() == kept);

  // A PREFIX OF THE RECORDER'S OWN ORDER, which is ascending history: the
  // track drawn at 10% of a run is in the same place at 100%, and the picture
  // does not reshuffle itself as it grows.
  std::size_t vertices_kept = 0;
  for(std::size_t t = 0; t < kept; ++t)
  {
    const nse::transport::Track &source = recorder.tracks()[t];
    const TracksSnapshot::Track &copy = snapshot.tracks[t];
    CHECK(copy.history == source.history);
    CHECK(copy.species == source.species);
    CHECK(copy.end == source.end);
    CHECK(copy.truncated == source.truncated);
    CHECK(copy.start_weight == source.start_weight);
    REQUIRE(copy.vertex_count == source.vertex_count);
    // The vertices came from the right RANGE, bit for bit: nothing recomputes
    // a vertex, so a copy holds the same doubles.
    for(std::size_t v = 0; v < copy.vertex_count; ++v)
    {
      CHECK(snapshot.vertices[copy.first_vertex + v].position ==
            recorder.vertices()[source.first_vertex + v].position);
      CHECK(snapshot.vertices[copy.first_vertex + v].energy ==
            recorder.vertices()[source.first_vertex + v].energy);
    }
    vertices_kept += copy.vertex_count;
  }
  CHECK(snapshot.vertices.size() == vertices_kept);
}

TEST_CASE("snapshot: decimation is repeatable and the picture only grows",
          "[app][snapshot][tracks]")
{
  // The recorder as it is at 4 tracks, and again once it holds 9: a panel
  // drawing the first 5 must see the SAME five tracks in the same order, which
  // is the property first-N-by-history buys and every-k-th would not.
  TrackRecorder recorder(TrackCaps{32, 64, 4096});
  for(std::uint64_t h = 0; h < 4; ++h)
    nse_test::record_track(recorder, h, 3);
  TracksSnapshot early;
  decimate_tracks(early, recorder, 5);
  REQUIRE(early.tracks.size() == 4);

  for(std::uint64_t h = 4; h < 9; ++h)
    nse_test::record_track(recorder, h, 3);
  TracksSnapshot late;
  decimate_tracks(late, recorder, 5);
  REQUIRE(late.tracks.size() == 5);

  for(std::size_t t = 0; t < early.tracks.size(); ++t)
  {
    CHECK(late.tracks[t].history == early.tracks[t].history);
    CHECK(late.tracks[t].vertex_count == early.tracks[t].vertex_count);
  }
  // ... and the totals moved, because the run did.
  CHECK(early.total_tracks == 4);
  CHECK(late.total_tracks == 9);
}

TEST_CASE("snapshot: the freeze chunk is the engine's own formula",
          "[app][snapshot][tracks]")
{
  // (min(max_histories, n_histories) - 1) / chunk, which is the callback after
  // which the recorder's track set is complete and unchanging (G4-D15). The
  // publisher copies the vertices there - not per callback, which is the cost
  // G4-O4 warns about, and not at the end, which would leave the picture blank
  // for the whole run.
  const auto freeze = [](std::uint64_t max_histories, std::uint64_t histories,
                         std::uint64_t chunk) {
    nse::sim::Scenario scenario = nse_test_app::cask_scenario(histories);
    scenario.tracks.enabled = true;
    scenario.tracks.caps.max_histories = max_histories;
    const std::unique_ptr<nse::sim::RunSetup> setup =
        nse_test_app::compile_cask(scenario);
    const RunInvariants inv = read_invariants(*setup, histories, chunk);
    REQUIRE(inv.has_tracks);
    CHECK(inv.track_caps.max_histories == max_histories);
    return inv.track_freeze_chunk;
  };

  // The ordinary case: the gate is inside the run, so the set is frozen well
  // before the end.
  CHECK(freeze(8, 64, 4) == 1); // histories 0..7 live in chunks 0 and 1
  CHECK(freeze(8, 64, 8) == 0); // ... and in chunk 0 alone at this size
  CHECK(freeze(9, 64, 4) == 2);
  // THE `min` BRANCH, which is not pedantry: a run SHORTER than its own
  // history gate records to its last chunk, and there the property arrives
  // with the final callback rather than before it.
  CHECK(freeze(64, 8, 4) == 1);
  CHECK(freeze(64, 5, 4) == 1);
  CHECK(freeze(64, 4, 4) == 0);
}
