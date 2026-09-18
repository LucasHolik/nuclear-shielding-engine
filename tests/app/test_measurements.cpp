// THE TWO MEASUREMENTS THE SMOKE CANNOT MAKE (Phase 9 G5f-D3), as HIDDEN cases.
//
// Both cases carry `[.]`, Catch2's hidden tag, so they are out of
// `--list-tests`, out of `catch_discover_tests`, out of the Catch floor and out
// of the inventory case: NOTHING GATES ON THEM. They are run by name -
//
//     nse_tests "[measure]"
//
// - and each prints its figures with WARN so they appear without a failure.
// That is the Phase 6 precedent every stage since has kept: a measurement is a
// number with a machine and a command beside it in the record, not an
// assertion that turns red on a slower box.
//
// WHY NOT THE SMOKE. The scripted pass at the default chunk sees ONE observer
// callback (docs/edge_cases.txt, "AT THE DEFAULT CHUNK THE SCRIPTED PASS SEES
// ONE CALLBACK"), so it cannot measure the publisher's cost per callback; and
// nothing in it isolates validate() from the rest of a frame. The frame time
// itself IS on the pass's exit line (G5f-D2) - that is the third measurement,
// and it is not here.
//
// WHY NO CLOCK INSIDE THE PUBLISHER. Instrumenting `SnapshotPublisher::
// on_progress` with a `steady_clock` read of its own would be a production read
// of the clock inside the merge critical section, for a one-off number. The
// clock is read HERE, either side of the call, by a forwarding observer the
// case owns - which is exactly what the engine's observer seam is for.

#include "app_run_fixture.hpp"
#include "edit_model.hpp"
#include "heatmap_view.hpp"
#include "run_snapshot.hpp"
#include "snapshot_publisher.hpp"
#include "track_view.hpp"

#include "nse/sim/async_run.hpp"
#include "nse/sim/run_options.hpp"
#include "nse/sim/scenario.hpp"
#include "nse/transport/particle.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

using nse::app::SnapshotPublisher;
using nse::sim::Scenario;

namespace
{

using Clock = std::chrono::steady_clock;

double seconds_since(Clock::time_point start)
{
  return std::chrono::duration<double>(Clock::now() - start).count();
}

// A RunObserver that forwards to the publisher and times each call. It holds
// the publisher and nothing else, and it is what `options.observer` points at;
// the engine serialises callbacks under the merge lock, so the plain members
// here are correct for the same reason the publisher's own are.
class TimedForwarder final : public nse::sim::RunObserver
{
public:
  explicit TimedForwarder(SnapshotPublisher &inner) : inner_(inner) {}

  void on_progress(const nse::sim::RunProgress &progress,
                   const nse::transport::Tallies &tallies,
                   const nse::transport::Instrumentation &instruments) override
  {
    const Clock::time_point start = Clock::now();
    inner_.on_progress(progress, tallies, instruments);
    const double dt = seconds_since(start);
    ++calls_;
    total_ += dt;
    max_ = std::max(max_, dt);
  }

  std::uint64_t calls() const { return calls_; }
  double mean_seconds() const
  {
    return calls_ == 0 ? 0.0 : total_ / static_cast<double>(calls_);
  }
  double max_seconds() const { return max_; }
  double total_seconds() const { return total_; }

private:
  SnapshotPublisher &inner_;
  std::uint64_t calls_ = 0;
  double total_ = 0.0;
  double max_ = 0.0;
};

// WHAT THE PICTURE COSTS TO KEEP, as distinct from what the RUN costs to hold
// (Phase 9 C-D6). `run_footprint` is the engine's figure - the tallies, the
// pool copies, the recorder - and it does not include a byte of this: the mesh
// slice, its index vectors and one selected voxel's spectrum are the app's own
// CPU staging, and G6-D4 says to report them ALONGSIDE the engine's rather than
// to imply the engine's already covers them. GPU storage is G6e/G6f's and is
// not claimed here.
std::size_t cpu_staging_bytes(const nse::app::RunSnapshot &frame)
{
  const nse::app::MeshSliceSnapshot &mesh = frame.mesh;
  return sizeof(double) * (mesh.value.size() + mesh.relative_error.size() +
                           mesh.selected.spectrum.size() +
                           mesh.selected.spectrum_relative_error.size()) +
         sizeof(std::size_t) * (mesh.row_index.size() + mesh.col_index.size());
}

// Run `scenario` once at ONE thread, calling the publisher at every drain, and
// report the publisher's cost per callback beside the chunk's own transport
// time. One thread, deliberately: the cost per callback does not depend on the
// thread count (each callback is one worker inside the lock). Subtract the
// measured callbacks from the whole run's wall time before dividing by the
// chunk count. This denominator includes transport, reduction and thread
// overhead, but not the publisher cost we are comparing against it (G5-O3).
void measure_publisher(const char *label, const Scenario &scenario,
                       std::uint64_t chunk,
                       std::size_t display_budget = nse::app::kNoDisplayCap,
                       bool select_voxel = false)
{
  const std::unique_ptr<nse::sim::RunSetup> setup =
      nse_test_app::compile_cask(scenario);
  SnapshotPublisher publisher(
      nse::app::read_invariants(*setup, scenario.histories, chunk));
  nse::app::SnapshotRequest request;
  request.mesh_axis = nse::sim::MeshAxis::z;
  request.mesh_index = scenario.tallies.mesh.nz / 2;
  request.max_display_voxels = display_budget;
  if(select_voxel)
    request.voxel = nse::app::MeshVoxelSelection{
        true, scenario.tallies.mesh.nx / 2, scenario.tallies.mesh.ny / 2};
  publisher.set_request(request);
  TimedForwarder forwarder(publisher);

  nse::sim::RunOptions opts;
  opts.threads = 1;
  opts.chunk = chunk;
  opts.observer = &forwarder;
  opts.observer_interval_seconds = 0.0; // every drain calls it

  nse::sim::AsyncRun async;
  const Clock::time_point run_started = Clock::now();
  async.start(*setup, scenario.histories, opts);
  const nse::sim::RunResult result = async.wait();
  const double non_callback_seconds =
      seconds_since(run_started) - forwarder.total_seconds();
  REQUIRE(result.histories == scenario.histories);
  REQUIRE(forwarder.calls() > 0);
  REQUIRE(non_callback_seconds > 0.0);

  const double chunks =
      static_cast<double>((scenario.histories + chunk - 1) / chunk);
  const double chunk_seconds = non_callback_seconds / chunks;
  const double per_history_ms =
      1e3 * non_callback_seconds / static_cast<double>(result.histories);

  std::unique_ptr<nse::app::RunSnapshot> frame;
  REQUIRE(publisher.take(frame));
  REQUIRE(frame->mesh.available);
  REQUIRE(frame->mesh.value.size() ==
          frame->mesh.shown_rows * frame->mesh.shown_cols);
  REQUIRE(frame->mesh.rows == scenario.tallies.mesh.nx);
  REQUIRE(frame->mesh.cols == scenario.tallies.mesh.ny);
  if(scenario.tracks.enabled)
  {
    REQUIRE(publisher.track_copies() == 1);
    REQUIRE(frame->has_tracks());
    REQUIRE_FALSE(frame->tracks->tracks.empty());
  }

  WARN("[measure] publisher, "
       << label << ": " << forwarder.calls() << " callbacks over "
       << scenario.histories << " histories at chunk " << chunk << " - mean "
       << 1e6 * forwarder.mean_seconds() << " us, max "
       << 1e6 * forwarder.max_seconds() << " us per callback; the chunk's "
       << "non-callback elapsed time is " << 1e3 * chunk_seconds << " ms ("
       << per_history_ms << " ms a history), so the mean callback is "
       << 100.0 * forwarder.mean_seconds() / chunk_seconds
       << " % of a chunk; track copies " << publisher.track_copies()
       << ", mesh slice " << (frame->mesh.available ? "available" : "absent")
       << " (" << frame->mesh.value.size() << " of "
       << frame->mesh.rows * frame->mesh.cols << " values"
       << (frame->mesh.sampled ? ", sampled" : ", full") << ", "
       << (frame->mesh.selected.available ? "one voxel selected"
                                          : "no voxel selected")
       << ", CPU staging " << cpu_staging_bytes(*frame) << " bytes)"
       << ", tracks " << (frame->has_tracks() ? "published" : "none"));
}

// The photon-only stressing case G5-O3 names: the committed cask with
// electrons and neutrons off, the mesh filled to its default cap and tracks
// on. A flat 1000x2000x1 mesh puts every accumulator in the requested z
// slice: the largest possible slice under the default cap. A near-cubic
// full-cap mesh would measure only a small fraction of that permitted cost.
Scenario photon_only_cask(std::uint64_t histories)
{
  Scenario s = nse_test_app::cask_scenario(histories);
  s.source.species = nse::transport::ParticleType::photon;
  s.source.spectrum = nse::sim::SpectrumKind::mono;
  s.source.energy_MeV = 1.0;
  s.physics.neutrons = false;
  s.physics.coupling = nse::sim::CouplingMode::kerma;
  // The neutron flux tally is a tally of a species the run no longer
  // transports; off, edges and table included, so validate() has nothing to
  // say about it.
  s.tallies.neutron = nse::sim::FluxTallySpec{};
  s.tallies.mesh.nx = 1000;
  s.tallies.mesh.ny = 2000;
  s.tallies.mesh.nz = 1;
  s.tallies.mesh.max_accumulators = nse::tally::kDefaultMeshAccumulatorCap;
  REQUIRE(nse::sim::mesh_footprint(s.tallies.mesh).accumulators ==
          s.tallies.mesh.max_accumulators);
  s.tracks.enabled = true;
  return s;
}

} // namespace

TEST_CASE("measure: the publisher's cost per callback", "[.][measure]")
{
  // The committed cask, and the photon-only stressing case. Chunk 8 so a
  // thousand histories make ~125 callbacks, which is enough for a mean.
  measure_publisher("committed cask", nse_test_app::cask_scenario(1000), 8);

  const Scenario photon = photon_only_cask(1000);
  {
    // The stressing scenario must be one the engine accepts, or the number is
    // about nothing.
    const std::vector<std::string> problems =
        nse::sim::validate(photon, nse_test_app::repo_data());
    INFO("first problem: " << (problems.empty() ? std::string("(none)")
                                                : problems.front()));
    REQUIRE(problems.empty());
  }
  measure_publisher("photon-only cask, mesh on, tracks on", photon, 8);

  // THE CEILING C-D6 SAYS TO MEASURE. 65,536 displayed voxels per plane is a
  // PLANNING CHOICE, not a performance result - so the bounded path is measured
  // at it, on the full-cap flat mesh whose one plane holds 2,000,000 voxels,
  // and the two numbers are printed side by side. The full-resolution arm above
  // is the same publisher with no cap, so the comparison is between two runs of
  // one function rather than between a measurement and a memory.
  measure_publisher("photon-only cask, mesh capped at the GUI ceiling", photon,
                    8, nse::app::kDisplayVoxelCeiling, /*select_voxel=*/true);

  // AND IN MODE B, where a voxel costs its BIN COUNT in reads rather than one
  // (C-D3): the dimension a voxel cap alone does not bound, with a selected
  // spectrum on top of the capped picture. The flat mesh is mode A's size, so
  // this is the committed mesh's shape with the mode flipped - `edges_MeV`
  // serves both modes (G3c-D2), so nothing else moves.
  Scenario binned = photon_only_cask(1000);
  binned.tallies.mesh.mode = nse::tally::MeshMode::EnergyBinned;
  binned.tallies.mesh.nx = 128;
  binned.tallies.mesh.ny = 128;
  binned.tallies.mesh.nz = 1;
  {
    const std::vector<std::string> problems =
        nse::sim::validate(binned, nse_test_app::repo_data());
    INFO("first problem: " << (problems.empty() ? std::string("(none)")
                                                : problems.front()));
    REQUIRE(problems.empty());
  }
  measure_publisher("photon-only cask, mode B 128x128x1, full resolution",
                    binned, 8);
  measure_publisher("photon-only cask, mode B 128x128x1, capped at 4,096 with "
                    "a selected spectrum",
                    binned, 8, 4'096, /*select_voxel=*/true);
}

TEST_CASE("measure: validate()'s cost per frame", "[.][measure]")
{
  // `EditModel::refresh()` runs `validate(scenario, data)` once a frame with
  // no cache (G5d-D4), and G5d's gate deferred its cost to here. A thousand
  // calls over the committed cask (six shells), then over a cask of sixty
  // shells built by `add_shell`, so the scaling with the shell count is a
  // second number rather than an assumption. Against a 16.7 ms frame.
  constexpr int kCalls = 1000;
  constexpr double kFrameMs = 1000.0 / 60.0;
  const nse::data::DataSet &data = nse_test_app::repo_data();

  const auto measure = [&](const char *label, const Scenario &scenario) {
    REQUIRE(nse::sim::validate(scenario, data).empty());
    std::size_t messages = 0; // so the calls cannot be optimised away
    const Clock::time_point start = Clock::now();
    for(int i = 0; i < kCalls; ++i)
      messages += nse::sim::validate(scenario, data).size();
    const double per_call_us = 1e6 * seconds_since(start) / kCalls;
    CHECK(messages == 0);
    WARN("[measure] validate(), "
         << label << " (" << scenario.shells.size()
         << " shells): " << per_call_us << " us per call over " << kCalls
         << " calls, which is " << 100.0 * per_call_us / (1e3 * kFrameMs)
         << " % of a " << kFrameMs << " ms frame");
  };

  const Scenario six = nse_test_app::cask_scenario(8);
  measure("committed cask", six);

  Scenario sixty = six;
  while(sixty.shells.size() < 60)
    nse::app::add_shell(sixty);
  measure("sixty-shell cask", sixty);
}

TEST_CASE("measure: the track segment build", "[.][measure]")
{
  // WHAT THE TRACK PICTURE COSTS TO STAGE (Phase 9 G6d-D8). The buffer is
  // rebuilt only when the upload key moves - a payload replacement, a run
  // change or a mapping change - so this is a per-EVENT cost rather than a
  // per-frame one, which is why there is no threshold beside it and no clock in
  // production code.
  //
  // TWO POINTS, because one number says nothing about the shape: the recorder's
  // DEFAULT caps (8 histories, 20,000 vertices), which is what a scenario that
  // flips `[tracks] enabled` on gets, and a payload two orders of magnitude
  // larger, which is what a user who types a bigger cap gets.
  const auto measure = [](const char *label, std::size_t tracks,
                          std::size_t vertices_per_track) {
    nse::app::TracksSnapshot payload;
    payload.vertices.reserve(tracks * vertices_per_track);
    for(std::size_t t = 0; t < tracks; ++t)
    {
      nse::app::TracksSnapshot::Track track;
      track.species = nse::transport::ParticleType::photon;
      track.first_vertex = payload.vertices.size();
      track.vertex_count = vertices_per_track;
      payload.tracks.push_back(track);
      for(std::size_t v = 0; v < vertices_per_track; ++v)
        payload.vertices.push_back(
            {{0.1 * static_cast<double>(v), 0.0, 0.2 * static_cast<double>(v)},
             1.0 - 0.5 * static_cast<double>(v) /
                       static_cast<double>(vertices_per_track)});
    }
    payload.total_tracks = payload.tracks.size();
    payload.total_vertices = payload.vertices.size();
    payload.complete = true;

    const nse::app::RenderMapping mapping{{0, 0, 0}, 10.0};
    const nse::app::TrackIntensityRange range =
        nse::app::track_intensity_range(1.0, 1e-3);
    constexpr int kBuilds = 50;
    std::size_t segments = 0;
    const Clock::time_point start = Clock::now();
    for(int i = 0; i < kBuilds; ++i)
      segments +=
          nse::app::build_track_segments(payload, mapping, range).segments();
    const double per_build_ms = 1e3 * seconds_since(start) / kBuilds;
    const nse::app::TrackDisplayCost cost =
        nse::app::track_display_cost(payload);
    CHECK(segments == cost.segments * kBuilds);
    WARN("[measure] track segment build, "
         << label << " (" << payload.tracks.size() << " tracks, "
         << payload.vertices.size() << " vertices): " << per_build_ms
         << " ms per build over " << kBuilds << " builds, " << cost.segments
         << " segments, " << 1e-6 * static_cast<double>(cost.staging_bytes)
         << " MB staged (and the same again on the GPU)");
  };

  // The recorder's default caps: 8 histories and 20,000 vertices in total.
  measure("default caps", 8, 2500);
  measure("a large payload", 800, 2500);
}

TEST_CASE("measure: the heatmap cell grid and scalar stream", "[.][measure]")
{
  // WHAT THE DRAWN SLICE COSTS TO STAGE (Phase 9 G6f, S13's list). G6c
  // measured the PUBLICATION - what a callback spends copying a plane out of
  // the tally - and left the cell grid and the scalar stream to be measured
  // here, where there is a picture to measure. Like the track buffer's, this is
  // a per-EVENT cost: the two streams are rebuilt only when their own upload
  // keys move (F-D2), so a camera gesture, a fade and a progress-only callback
  // spend none of it.
  //
  // TWO POINTS AND A THIRD: the committed cask's own 8 x 8 plane, the 65,536
  // GUI ceiling (`kDisplayVoxelCeiling`, which the Heatmap panel now asks for),
  // and a hundred times the ceiling - which is what an uncapped 2,000,000-voxel
  // plane would have cost had nothing asked for the ceiling (F-R1).
  const auto measure = [](const char *label, std::size_t rows,
                          std::size_t cols) {
    nse::app::RunInvariants invariants;
    invariants.has_mesh = true;
    invariants.mesh_nx = rows;
    invariants.mesh_ny = cols;
    invariants.mesh_nz = 1;
    invariants.mesh_quantity = "flux_per_cm2_per_history";
    invariants.scene.mesh_bounds = {true, {-50, -50, -10}, {50, 50, 10}};
    invariants.scene.mesh_nx = rows;
    invariants.scene.mesh_ny = cols;
    invariants.scene.mesh_nz = 1;

    nse::app::RunSnapshot frame;
    frame.run_id = 1;
    frame.progress.histories_done = 1;
    nse::app::MeshSliceSnapshot &slice = frame.mesh;
    slice.available = true;
    slice.axis = nse::sim::MeshAxis::z;
    slice.index = 0;
    slice.planes = 1;
    slice.rows = slice.shown_rows = rows;
    slice.cols = slice.shown_cols = cols;
    for(std::size_t row = 0; row < rows; ++row)
      slice.row_index.push_back(row);
    for(std::size_t col = 0; col < cols; ++col)
      slice.col_index.push_back(col);
    slice.value.assign(rows * cols, 0.0);
    slice.relative_error.assign(rows * cols, 0.1);
    for(std::size_t at = 0; at < slice.value.size(); ++at)
      slice.value[at] = 1.0 + static_cast<double>(at % 977);

    nse::app::SnapshotRequest request;
    const nse::app::HeatmapView view =
        nse::app::heatmap_view(nse::app::RunState::finished, &invariants,
                               &frame, request, nse::app::HeatmapDisplay{});
    REQUIRE(view.cells.available);
    const nse::app::RenderMapping mapping{{0, 0, 0}, 50.0};

    constexpr int kBuilds = 5;
    std::size_t vertices = 0;
    const Clock::time_point positions_start = Clock::now();
    for(int i = 0; i < kBuilds; ++i)
      vertices +=
          nse::app::build_heatmap_positions(view, mapping).vertices.size();
    const double positions_ms = 1e3 * seconds_since(positions_start) / kBuilds;
    const Clock::time_point scalars_start = Clock::now();
    for(int i = 0; i < kBuilds; ++i)
      vertices += nse::app::build_heatmap_scalars(view).vertices.size();
    const double scalars_ms = 1e3 * seconds_since(scalars_start) / kBuilds;

    const nse::app::HeatmapDisplayCost cost =
        nse::app::heatmap_display_cost(view);
    CHECK(vertices == 2 * cost.vertices * kBuilds);
    WARN("[measure] heatmap buffers, "
         << label << " (" << rows << " x " << cols << " = " << cost.cells
         << " cells): positions " << positions_ms << " ms, scalars "
         << scalars_ms << " ms, "
         << 1e-6 * static_cast<double>(cost.staging_bytes)
         << " MB staged (and the same again on the GPU)");
  };

  measure("the committed cask's plane", 8, 8);
  measure("the GUI display ceiling", 256, 256);
  measure("a hundred times the ceiling", 2560, 2560);
}
