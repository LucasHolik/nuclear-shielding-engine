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
//
// AND SINCE G6c, THE BOUNDED PICTURE (C-D3, C-D4):
//
//   * the sampler's rule is a pure function and is driven as one, on the shapes
//     a mesh really takes - non-square, one cell wide, extremely oblong - at
//     budgets of 0, 1, one short of the plane, exactly the plane and far above
//     it;
//   * every shown value is an ACTUAL voxel's value read straight from the
//     tally, carrying the original in-plane indices the CSV names it by, with
//     the shown-versus-total counts beside it;
//   * the WORK IS BOUNDED and the bound is what is asserted - the fill reports
//     the voxel and bin reads it made, and the cases assert those, never
//     elapsed seconds;
//   * the selected voxel is exact and independent of the picture, including one
//     the sampler did not show, with mode A saying in as many words that it
//     holds no spectrum.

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
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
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
  nse::app::MeshFillWorkspace work;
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
                out.setup->tallies().view(), request, out.work);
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
  nse::app::MeshFillWorkspace work;
  fill_snapshot(snapshot, inv, progress, setup->tallies().view(), request,
                work);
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
  nse::app::MeshFillWorkspace work;
  fill_snapshot(snapshot, inv, progress, setup->tallies().view(),
                SnapshotRequest{}, work);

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

// --- G6c: the bounded picture and the exact voxel --------------------------

TEST_CASE("snapshot: the display budget's rule is a pure function of the plane",
          "[app][snapshot][mesh]")
{
  using nse::app::choose_mesh_display;
  using nse::app::kNoDisplayCap;
  using nse::app::MeshDisplayExtent;
  using nse::app::sampled_index;

  // THE DEFAULT IS THE BEHAVIOUR EVERY CALLER HAD BEFORE G6c: no cap is the
  // whole plane, and so is any budget the plane already fits in.
  CHECK(choose_mesh_display(8, 8, kNoDisplayCap).rows == 8);
  CHECK(choose_mesh_display(8, 8, kNoDisplayCap).cols == 8);
  CHECK(choose_mesh_display(8, 8, 64).rows == 8);
  CHECK(choose_mesh_display(8, 8, 64).cols == 8);
  CHECK(choose_mesh_display(8, 8, 1000).cols == 8);
  CHECK(SnapshotRequest{}.max_display_voxels == kNoDisplayCap);

  // ONE SHORT OF THE PLANE IS A SAMPLED PICTURE, and it stays within the
  // budget rather than rounding up to the plane.
  const MeshDisplayExtent tight = choose_mesh_display(8, 8, 63);
  CHECK(tight.rows * tight.cols <= 63);
  CHECK(tight.rows > 0);
  CHECK(tight.cols > 0);

  // ZERO IS AN EMPTY PICTURE, not a refusal and not a sentinel for "all of it".
  CHECK(choose_mesh_display(8, 8, 0).rows == 0);
  CHECK(choose_mesh_display(8, 8, 0).cols == 0);
  // ONE IS ONE VOXEL, and neither extent is allowed to fall to zero while the
  // other has room.
  CHECK(choose_mesh_display(8, 8, 1).rows == 1);
  CHECK(choose_mesh_display(8, 8, 1).cols == 1);

  // THE OBLONG PLANES ARE THE CASES, NOT THE AFTERTHOUGHTS (C-D3): a
  // 1 x 4,000,000 plane must come back as ONE ROW of sampled columns.
  const MeshDisplayExtent flat =
      choose_mesh_display(1, 4'000'000, nse::app::kDisplayVoxelCeiling);
  CHECK(flat.rows == 1);
  CHECK(flat.cols == 65'536);
  const MeshDisplayExtent tall = choose_mesh_display(4'000'000, 1, 65'536);
  CHECK(tall.rows == 65'536);
  CHECK(tall.cols == 1);
  // ... and a square one is square, at the ceiling this part measures - the
  // one constant a later heatmap panel will ask for, read rather than
  // transcribed.
  const MeshDisplayExtent square =
      choose_mesh_display(1000, 2000, nse::app::kDisplayVoxelCeiling);
  CHECK(nse::app::kDisplayVoxelCeiling == 65'536);
  CHECK(square.rows == 256);
  CHECK(square.cols == 256);
  CHECK(square.rows * square.cols <= 65'536);
  // A non-square plane with one extent already shorter than the square side
  // keeps that extent WHOLE and spends the rest on the other.
  const MeshDisplayExtent oblong = choose_mesh_display(100, 100'000, 65'536);
  CHECK(oblong.rows == 100);
  CHECK(oblong.cols == 655);
  CHECK(oblong.rows * oblong.cols <= 65'536);

  // A degenerate plane has no picture at all, which is what an empty mesh
  // dimension means rather than an error.
  CHECK(choose_mesh_display(0, 8, 64).rows == 0);
  CHECK(choose_mesh_display(8, 0, 64).cols == 0);

  // AND THE SPREAD RULE: strictly increasing, in range, first and last
  // representative. Driven over a sweep rather than at one size, because the
  // property is what is being asserted and not a table of answers.
  const std::size_t totals[] = {1, 2, 3, 7, 64, 4096};
  for(const std::size_t total : totals)
    for(std::size_t shown = 1; shown <= total; shown = shown * 2 + 1)
    {
      INFO("total " << total << ", shown " << shown);
      std::size_t previous = 0;
      for(std::size_t at = 0; at < shown; ++at)
      {
        const std::size_t index = sampled_index(total, shown, at);
        CHECK(index < total);
        if(at > 0)
          CHECK(index > previous);
        previous = index;
      }
      CHECK(sampled_index(total, shown, 0) == 0);
      if(shown > 1)
        CHECK(sampled_index(total, shown, shown - 1) == total - 1);
    }
}

TEST_CASE("snapshot: a capped mesh slice shows real voxels and says what it is "
          "a part of",
          "[app][snapshot][mesh]")
{
  // A MESH THAT IS NOT A CUBE, so a row/column mix-up cannot pass: the
  // committed 8x8x8 would read the same either way round.
  nse::sim::Scenario scenario = nse_test_app::cask_scenario(8);
  scenario.tallies.mesh.nx = 6;
  scenario.tallies.mesh.ny = 10;
  scenario.tallies.mesh.nz = 4;
  const std::unique_ptr<nse::sim::RunSetup> setup =
      nse_test_app::compile_cask(scenario);
  nse::sim::make_simulation(*setup).run(scenario.histories);
  const RunInvariants inv = read_invariants(*setup, scenario.histories, 1024);
  const nse::tally::MeshTally *mesh = setup->tallies().mesh();
  REQUIRE(mesh != nullptr);

  const nse::sim::MeshAxis axis = GENERATE(
      nse::sim::MeshAxis::x, nse::sim::MeshAxis::y, nse::sim::MeshAxis::z);
  const std::size_t budget =
      GENERATE(std::size_t{0}, 1, 5, 23, 24, 40, 60, 100'000);

  SnapshotRequest request;
  request.mesh_axis = axis;
  request.mesh_index = 1;
  request.max_display_voxels = budget;
  MeshSliceSnapshot slice;
  nse::app::MeshFillWorkspace work;
  fill_mesh_slice(slice, inv, mesh, request, work);

  INFO("axis " << static_cast<int>(axis) << ", budget " << budget);
  REQUIRE(slice.available);
  // THE FULL EXTENTS ARE STILL THE PLANE'S, whatever was shown: a picture that
  // quietly became the whole answer is what the counts exist to rule out.
  const std::size_t rows =
      axis == nse::sim::MeshAxis::x ? inv.mesh_ny : inv.mesh_nx;
  const std::size_t cols =
      axis == nse::sim::MeshAxis::z ? inv.mesh_ny : inv.mesh_nz;
  CHECK(slice.rows == rows);
  CHECK(slice.cols == cols);
  CHECK(slice.shown_rows <= slice.rows);
  CHECK(slice.shown_cols <= slice.cols);
  CHECK(slice.shown_rows * slice.shown_cols <= budget);
  CHECK(slice.sampled ==
        (slice.shown_rows != slice.rows || slice.shown_cols != slice.cols));
  CHECK(slice.value.size() == slice.shown_rows * slice.shown_cols);
  CHECK(slice.relative_error.size() == slice.value.size());
  REQUIRE(slice.row_index.size() == slice.shown_rows);
  REQUIRE(slice.col_index.size() == slice.shown_cols);
  // NEITHER EXTENT FALLS TO ZERO WHILE THE OTHER HAS ROOM.
  if(budget > 0)
  {
    CHECK(slice.shown_rows > 0);
    CHECK(slice.shown_cols > 0);
  }

  // The index sets are strictly increasing and in range - without that a
  // sampled picture is a picture of nowhere in particular.
  for(std::size_t a = 0; a < slice.shown_rows; ++a)
  {
    CHECK(slice.row_index[a] < slice.rows);
    if(a > 0)
      CHECK(slice.row_index[a] > slice.row_index[a - 1]);
  }
  for(std::size_t b = 0; b < slice.shown_cols; ++b)
  {
    CHECK(slice.col_index[b] < slice.cols);
    if(b > 0)
      CHECK(slice.col_index[b] > slice.col_index[b - 1]);
  }

  // EVERY SHOWN VALUE IS AN ACTUAL VOXEL'S, read straight from the tally by the
  // original indices. Equality, not a tolerance: it is the same accumulator
  // read twice, and an average of moments or an invented error bar would fail
  // here rather than pass by a whisker.
  for(std::size_t a = 0; a < slice.shown_rows; ++a)
    for(std::size_t b = 0; b < slice.shown_cols; ++b)
    {
      const std::size_t ra = slice.row_index[a];
      const std::size_t cb = slice.col_index[b];
      const std::size_t i =
          axis == nse::sim::MeshAxis::x ? request.mesh_index : ra;
      const std::size_t j = axis == nse::sim::MeshAxis::x   ? ra
                            : axis == nse::sim::MeshAxis::y ? request.mesh_index
                                                            : cb;
      const std::size_t k =
          axis == nse::sim::MeshAxis::z ? request.mesh_index : cb;
      const std::size_t voxel = mesh->grid().index(i, j, k);
      CHECK(slice.value[a * slice.shown_cols + b] == mesh->voxel_flux(voxel));
      CHECK(slice.relative_error[a * slice.shown_cols + b] ==
            mesh->voxel_relative_error(voxel));
    }

  // AND THE WORK IS BOUNDED BY WHAT WAS SHOWN, which is the claim this part
  // exists to make. Counted in READS rather than seconds: a case that asserted
  // elapsed time would go red on a slower box.
  CHECK(work.voxel_reads == slice.shown_rows * slice.shown_cols);
  CHECK(work.bin_reads == 0); // the committed mesh is mode A: no bins to read
}

TEST_CASE("snapshot: the selected voxel is exact whether or not the picture "
          "showed it",
          "[app][snapshot][mesh]")
{
  nse::sim::Scenario scenario = nse_test_app::cask_scenario(8);
  scenario.tallies.mesh.nx = 8;
  scenario.tallies.mesh.ny = 8;
  scenario.tallies.mesh.nz = 4;
  const std::unique_ptr<nse::sim::RunSetup> setup =
      nse_test_app::compile_cask(scenario);
  nse::sim::make_simulation(*setup).run(scenario.histories);
  const RunInvariants inv = read_invariants(*setup, scenario.histories, 1024);
  const nse::tally::MeshTally *mesh = setup->tallies().mesh();
  REQUIRE(mesh != nullptr);

  SnapshotRequest request;
  request.mesh_axis = nse::sim::MeshAxis::z;
  request.mesh_index = 2;
  // A BUDGET THAT CANNOT SHOW IT: 3x3 of an 8x8 plane samples rows and columns
  // {0, 3, 7}, so voxel (5, 2) is not in the picture at all - and is copied
  // exactly all the same, which is what keeps a picking seam honest.
  request.max_display_voxels = 9;
  request.voxel = nse::app::MeshVoxelSelection{true, 5, 2};

  MeshSliceSnapshot slice;
  nse::app::MeshFillWorkspace work;
  fill_mesh_slice(slice, inv, mesh, request, work);
  REQUIRE(slice.available);
  REQUIRE(slice.sampled);
  CHECK(std::find(slice.row_index.begin(), slice.row_index.end(),
                  std::size_t{5}) == slice.row_index.end());

  const nse::app::MeshVoxelSnapshot &voxel = slice.selected;
  REQUIRE(voxel.available);
  CHECK(voxel.row == 5);
  CHECK(voxel.col == 2);
  CHECK(voxel.i == 5);
  CHECK(voxel.j == 2);
  CHECK(voxel.k == 2);
  const std::size_t flat = mesh->grid().index(5, 2, 2);
  CHECK(voxel.value == mesh->voxel_flux(flat));
  CHECK(voxel.relative_error == mesh->voxel_relative_error(flat));
  // THE CSV's OWN CALL for the centre, so a panel and a file name one voxel.
  const nse::core::Vec3 centre = mesh->grid().voxel_centre(5, 2, 2);
  CHECK(voxel.x_cm == centre.x);
  CHECK(voxel.y_cm == centre.y);
  CHECK(voxel.z_cm == centre.z);
  // MODE A SAYS SO IN AS MANY WORDS rather than leaving an empty vector to be
  // read as a measurement of nothing - and the engine's own refusal is
  // ANSWERED, never provoked.
  CHECK_FALSE(voxel.spectrum_available);
  CHECK(voxel.spectrum.empty());
  CHECK_FALSE(voxel.spectrum_note.empty());
  // The selected voxel costs one read on top of what was shown.
  CHECK(work.voxel_reads == slice.shown_rows * slice.shown_cols + 1);

  // AN OUT-OF-RANGE SELECTION IS ANSWERED, not thrown: it is the caller's own
  // index, exactly as an out-of-range plane is.
  request.voxel = nse::app::MeshVoxelSelection{true, 99, 0};
  fill_mesh_slice(slice, inv, mesh, request, work);
  REQUIRE(slice.available);
  CHECK_FALSE(slice.selected.available);
  request.voxel = nse::app::MeshVoxelSelection{true, 0, 99};
  fill_mesh_slice(slice, inv, mesh, request, work);
  CHECK_FALSE(slice.selected.available);

  // AND SO IS A SELECTION IN A PLANE THAT DOES NOT EXIST - the payload comes
  // back unselected rather than pointing into a plane nothing filled.
  request.mesh_index = 40;
  request.voxel = nse::app::MeshVoxelSelection{true, 0, 0};
  fill_mesh_slice(slice, inv, mesh, request, work);
  CHECK_FALSE(slice.available);
  CHECK_FALSE(slice.selected.available);
  // Nothing was read for a plane that does not exist.
  CHECK(work.voxel_reads == 0);

  // NOTHING SELECTED IS THE DEFAULT, and it is a state rather than an absence.
  request.mesh_index = 2;
  request.voxel = nse::app::MeshVoxelSelection{};
  fill_mesh_slice(slice, inv, mesh, request, work);
  REQUIRE(slice.available);
  CHECK_FALSE(slice.selected.available);
  CHECK(slice.selected.spectrum_note.empty());
}

TEST_CASE("snapshot: a mode-B selected voxel carries every bin and its errors",
          "[app][snapshot][mesh]")
{
  // The committed cask with `mode` flipped, which is where the per-voxel
  // spectrum D6 promised ("click a voxel, read its spectrum") finally reaches
  // the app - until G6c it existed only inside the fold and was discarded.
  nse::sim::Scenario scenario = nse_test_app::cask_scenario(64);
  scenario.tallies.mesh.mode = nse::tally::MeshMode::EnergyBinned;
  const std::unique_ptr<nse::sim::RunSetup> setup =
      nse_test_app::compile_cask(scenario);
  nse::sim::make_simulation(*setup).run(scenario.histories);
  const RunInvariants inv = read_invariants(*setup, scenario.histories, 1024);
  const nse::tally::MeshTally *mesh = setup->tallies().mesh();
  REQUIRE(mesh != nullptr);
  REQUIRE(inv.mesh_energy_binned);
  REQUIRE(inv.mesh_table != nullptr);
  const std::size_t bins = mesh->bins();
  REQUIRE(bins > 1);

  SnapshotRequest request;
  request.mesh_axis = nse::sim::MeshAxis::z;
  request.mesh_index = 4;
  request.max_display_voxels = 4;
  request.voxel = nse::app::MeshVoxelSelection{true, 3, 3};
  MeshSliceSnapshot slice;
  nse::app::MeshFillWorkspace work;
  fill_mesh_slice(slice, inv, mesh, request, work);
  REQUIRE(slice.available);

  const nse::app::MeshVoxelSnapshot &voxel = slice.selected;
  REQUIRE(voxel.available);
  REQUIRE(voxel.spectrum_available);
  REQUIRE(voxel.spectrum.size() == bins);
  REQUIRE(voxel.spectrum_relative_error.size() == bins);
  CHECK(voxel.spectrum_note.empty());

  const std::size_t flat = mesh->grid().index(3, 3, request.mesh_index);
  double total = 0.0;
  double worst = 0.0;
  for(std::size_t bin = 0; bin < bins; ++bin)
  {
    CHECK(voxel.spectrum[bin] == mesh->voxel_flux(flat, bin));
    CHECK(voxel.spectrum_relative_error[bin] ==
          mesh->voxel_relative_error(flat, bin));
    total += voxel.spectrum[bin];
    if(voxel.spectrum[bin] > 0.0)
      worst = std::max(worst, mesh->voxel_relative_error(flat, bin));
  }
  // NOT A VOXEL OF ZEROS: an identity over an untouched voxel would hold for
  // any arithmetic at all.
  CHECK(total > 0.0);

  // THE FOLD IS THE WRITER'S, over the tally's own edges, and the diagnostic is
  // LABELLED as the diagnostic it is rather than as the folded value's own
  // uncertainty.
  const std::vector<double> spectrum = mesh->voxel_spectrum(flat);
  CHECK(voxel.value == nse::tally::fold_flux_to_dose(
                           mesh->energy_edges(), spectrum, *inv.mesh_table));
  CHECK(voxel.relative_error == worst);
  CHECK(voxel.worst_contributing_relative_error == worst);

  // AND THE BIN READS ARE BOUNDED BY THE COMPILED BIN COUNT times what was
  // read - the dimension C-D3 says to measure as well as the voxel cap, since a
  // capped picture of a many-binned mesh is not a constant-time callback.
  const std::size_t read = slice.shown_rows * slice.shown_cols + 1;
  CHECK(work.voxel_reads == read);
  CHECK(work.bin_reads >= read * bins);
  CHECK(work.bin_reads <= (2 * read + 1) * bins);
}

TEST_CASE("snapshot: a sampled slice names the voxels the mesh slice CSV names",
          "[app][snapshot][mesh][committed]")
{
  // THE IDENTITY IS A COMPARISON AND NOT A RE-DERIVATION (C-D5): the sampled
  // picture's values, its original indices and its selected voxel's centre are
  // checked against `sim::write_mesh_slice_csv`'s own rows for the same plane.
  // If the two ever disagreed, a user clicking a voxel and a user reading the
  // exported file would be looking at different numbers under the same name.
  nse::sim::Scenario scenario = nse_test_app::cask_scenario(16);
  scenario.tallies.mesh.nx = 5;
  scenario.tallies.mesh.ny = 9;
  scenario.tallies.mesh.nz = 3;
  const std::unique_ptr<nse::sim::RunSetup> setup =
      nse_test_app::compile_cask(scenario);
  nse::sim::make_simulation(*setup).run(scenario.histories);
  const RunInvariants inv = read_invariants(*setup, scenario.histories, 1024);

  const nse::sim::MeshAxis axis = GENERATE(
      nse::sim::MeshAxis::x, nse::sim::MeshAxis::y, nse::sim::MeshAxis::z);
  SnapshotRequest request;
  request.mesh_axis = axis;
  request.mesh_index = 1;
  request.max_display_voxels = 6;
  request.voxel = nse::app::MeshVoxelSelection{true, 2, 1};
  MeshSliceSnapshot slice;
  nse::app::MeshFillWorkspace work;
  fill_mesh_slice(slice, inv, setup->tallies().mesh(), request, work);
  REQUIRE(slice.available);
  REQUIRE(slice.sampled);

  // The writer's own rows, keyed by the `i,j` columns - which ARE the in-plane
  // indices the snapshot carries (C-R6).
  std::ostringstream csv;
  nse::sim::write_mesh_slice_csv(csv, *setup, axis, request.mesh_index);
  std::map<std::pair<std::size_t, std::size_t>, std::vector<double>> rows;
  {
    std::istringstream in(csv.str());
    std::string line;
    REQUIRE(std::getline(in, line)); // the header
    while(std::getline(in, line))
    {
      std::vector<std::string> fields;
      std::string field;
      std::istringstream row(line);
      while(std::getline(row, field, ','))
        fields.push_back(field);
      REQUIRE(fields.size() == 9);
      const std::size_t i = std::stoull(fields[0]);
      const std::size_t j = std::stoull(fields[1]);
      // x_cm, y_cm, z_cm, value, rel_error - written at %.17g, so a strtod
      // reading is the same double the writer held.
      rows[{i, j}] = {std::stod(fields[4]), std::stod(fields[5]),
                      std::stod(fields[6]), std::stod(fields[7]),
                      std::stod(fields[8])};
    }
  }
  REQUIRE(rows.size() == slice.rows * slice.cols);

  for(std::size_t a = 0; a < slice.shown_rows; ++a)
    for(std::size_t b = 0; b < slice.shown_cols; ++b)
    {
      const auto found = rows.find({slice.row_index[a], slice.col_index[b]});
      REQUIRE(found != rows.end());
      CHECK(slice.value[a * slice.shown_cols + b] == found->second[3]);
      CHECK(slice.relative_error[a * slice.shown_cols + b] == found->second[4]);
    }

  const auto selected = rows.find({2, 1});
  REQUIRE(selected != rows.end());
  REQUIRE(slice.selected.available);
  CHECK(slice.selected.x_cm == selected->second[0]);
  CHECK(slice.selected.y_cm == selected->second[1]);
  CHECK(slice.selected.z_cm == selected->second[2]);
  CHECK(slice.selected.value == selected->second[3]);
  CHECK(slice.selected.relative_error == selected->second[4]);
}
