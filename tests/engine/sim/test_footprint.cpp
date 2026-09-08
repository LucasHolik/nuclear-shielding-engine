// What a run will COST, asked of the SPEC (Phase 9 G5d A10, G5d-D5, G5-D6).
//
// WHY THE ENGINE GREW A FUNCTION FOR A QUESTION IT COULD ALREADY ANSWER. It
// could answer it of a COMPILED run - `mesh->accumulators()`,
// `recorder->caps()` - and a GUI has to answer it while the user is still
// typing, which is before there is anything compiled to ask. So the arithmetic
// moved to the spec side, where the validator already needed it (R27's second
// half now READS `mesh_footprint` rather than spelling it), and the CLI's
// pre-run block reads the whole-run figure off `run_footprint`.
//
// THE PIN THAT KEEPS THE TWO PATHS HONEST is the first case below and it is
// TWO-SIDED (G5d-D7): the spec-side accumulator count equals the compiled
// tally's own, in BOTH MESH MODES - because the committed cask is a mode-A mesh
// with a fourteen-edge response grid, so a paraphrase that read `edges - 1`
// would be wrong on it by a factor of fourteen and right on every mode-B mesh.
//
// AND THE TRACK HALF IS THE ONE THAT WRAPS. `track_reserved_bytes` returns a
// std::size_t and R31 declines to bound `max_vertices` on purpose, so the
// figure a GUI budget is fed must be computed in double from the caps - which
// is what the last case here asserts, at a cap that really does wrap.

#include "nse/sim/simulation.hpp"

#include "nse/data/data_set.hpp"
#include "nse/sim/run_options.hpp"
#include "nse/sim/run_setup.hpp"
#include "nse/sim/scenario.hpp"
#include "nse/sim/scenario_io.hpp"
#include "nse/tally/mesh_tally.hpp"
#include "nse/transport/track_recorder.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <memory>

namespace
{

nse::sim::Scenario cask(std::uint64_t histories = 8)
{
  nse::sim::Scenario scenario = nse::sim::read_scenario_file(
      std::filesystem::path(NSE_EXAMPLES_DIR) / "cask.nse");
  scenario.histories = histories;
  return scenario;
}

} // namespace

TEST_CASE("footprint: the spec's accumulators are the compiled tally's, in "
          "both mesh modes",
          "[sim][footprint][committed]")
{
  const nse::data::DataSet data{std::filesystem::path(NSE_TEST_DATA_DIR)};

  SECTION("mode A - a response is a weighting, not a dimension")
  {
    // THE COMMITTED CASK, which is exactly the case a paraphrase gets wrong: a
    // response_weighted 8x8x8 mesh carrying 14 energy edges is 512
    // accumulators and not 7168.
    const nse::sim::Scenario scenario = cask();
    REQUIRE(scenario.tallies.mesh.enabled);
    REQUIRE(scenario.tallies.mesh.mode ==
            nse::tally::MeshMode::ResponseWeighted);
    REQUIRE(scenario.tallies.mesh.edges_MeV.size() > 2);

    const nse::sim::MeshFootprint footprint =
        nse::sim::mesh_footprint(scenario.tallies.mesh);
    CHECK(footprint.bins == 1);
    CHECK(footprint.voxels == scenario.tallies.mesh.nx *
                                  scenario.tallies.mesh.ny *
                                  scenario.tallies.mesh.nz);
    CHECK(footprint.accumulators == footprint.voxels);

    const std::unique_ptr<nse::sim::RunSetup> setup =
        nse::sim::compile(scenario, data);
    REQUIRE(setup->tallies().mesh() != nullptr);
    CHECK(nse::sim::run_footprint(scenario, nse::sim::RunOptions{})
              .mesh_accumulators == setup->tallies().mesh()->accumulators());
  }

  SECTION("mode B - the bins are the edges")
  {
    nse::sim::Scenario scenario = cask();
    scenario.tallies.mesh.mode = nse::tally::MeshMode::EnergyBinned;
    // A dose table is a MODE-A weighting; mode B folds nothing, and validate()
    // says so, so the flip is a pair of keys rather than one.
    scenario.tallies.mesh.dose_table.clear();

    const nse::sim::MeshFootprint footprint =
        nse::sim::mesh_footprint(scenario.tallies.mesh);
    REQUIRE(scenario.tallies.mesh.edges_MeV.size() >= 2);
    CHECK(footprint.bins == scenario.tallies.mesh.edges_MeV.size() - 1);
    CHECK(footprint.accumulators == footprint.voxels * footprint.bins);

    const std::unique_ptr<nse::sim::RunSetup> setup =
        nse::sim::compile(scenario, data);
    REQUIRE(setup->tallies().mesh() != nullptr);
    CHECK(nse::sim::run_footprint(scenario, nse::sim::RunOptions{})
              .mesh_accumulators == setup->tallies().mesh()->accumulators());
  }
}

TEST_CASE("footprint: it is total over a spec nothing has validated",
          "[sim][footprint]")
{
  // `validate()`'s own contract, and for `validate()`'s own reason: the GUI
  // asks while the user is still typing, so this is handed specs R25-R31 would
  // reject. It answers; it never throws and it never divides by a count of
  // zero.
  nse::sim::MeshTallySpec spec;
  spec.enabled = true;
  spec.nx = 0;
  const nse::sim::MeshFootprint zero = nse::sim::mesh_footprint(spec);
  CHECK(zero.representable);
  CHECK(zero.voxels == 0);
  CHECK(zero.accumulators == 0);

  // A mode-B mesh with no edge grid has NO BINS - the arithmetic a paraphrase
  // writes as `edges.size() - 1`, which on an empty vector is 2^64 - 1.
  spec.nx = 4;
  spec.ny = 4;
  spec.nz = 4;
  spec.mode = nse::tally::MeshMode::EnergyBinned;
  spec.edges_MeV.clear();
  const nse::sim::MeshFootprint no_edges = nse::sim::mesh_footprint(spec);
  CHECK(no_edges.bins == 0);
  CHECK(no_edges.accumulators == 0);
  CHECK(no_edges.representable);

  spec.edges_MeV = {1.0};
  CHECK(nse::sim::mesh_footprint(spec).bins == 0);
  spec.edges_MeV = {1.0, 2.0, 3.0};
  CHECK(nse::sim::mesh_footprint(spec).bins == 2);
  CHECK(nse::sim::mesh_footprint(spec).accumulators == 128);
}

TEST_CASE("footprint: a product that does not fit is said, not wrapped",
          "[sim][footprint]")
{
  // The two overflow guards R27 has always had, now the struct's two flags -
  // which is what lets a caller that must not throw skip the multiplication
  // rather than perform it and check afterwards.
  const std::size_t huge = std::numeric_limits<std::size_t>::max() / 4;

  nse::sim::MeshTallySpec voxels_overflow;
  voxels_overflow.enabled = true;
  voxels_overflow.nx = huge;
  voxels_overflow.ny = huge;
  voxels_overflow.nz = 2;
  const nse::sim::MeshFootprint a = nse::sim::mesh_footprint(voxels_overflow);
  CHECK_FALSE(a.voxels_representable);
  CHECK_FALSE(a.representable);

  nse::sim::MeshTallySpec bins_overflow;
  bins_overflow.enabled = true;
  bins_overflow.mode = nse::tally::MeshMode::EnergyBinned;
  bins_overflow.nx = huge;
  bins_overflow.ny = 1;
  bins_overflow.nz = 1;
  bins_overflow.edges_MeV = {1.0, 2.0, 3.0, 4.0, 5.0, 6.0}; // 5 bins
  const nse::sim::MeshFootprint b = nse::sim::mesh_footprint(bins_overflow);
  CHECK(b.voxels_representable);
  CHECK_FALSE(b.representable);
  CHECK(b.voxels == huge);
  CHECK(b.bins == 5);

  // AND IT REACHES THE WHOLE-RUN FIGURE AS +INF, which is a number a budget's
  // comparison answers rather than a state its caller has to branch on
  // (G5d-D7).
  nse::sim::Scenario scenario;
  scenario.histories = 1000;
  scenario.tallies.mesh = voxels_overflow;
  const nse::sim::RunFootprint run =
      nse::sim::run_footprint(scenario, nse::sim::RunOptions{});
  CHECK(std::isinf(run.total_bytes));
  CHECK(run.mesh_accumulators == 0);
}

TEST_CASE("footprint: the whole-run figure is the pool multiple's, and the "
          "track half does not wrap",
          "[sim][footprint][committed]")
{
  nse::sim::Scenario scenario = cask(100000);
  nse::sim::RunOptions options;
  options.chunk = 1024;
  options.threads = 8;

  const nse::sim::RunFootprint footprint =
      nse::sim::run_footprint(scenario, options);
  // THE POOL MULTIPLE IS THE REDUCTION'S OWN, not a fourth transcription of it
  // (G3c-D11): one copy per pool slot plus the master.
  CHECK(footprint.copies ==
        nse::sim::reduction_pool_slots(
            options.threads,
            nse::sim::chunk_count(scenario.histories, options.chunk)));
  CHECK(footprint.mesh_bytes_per_copy ==
        static_cast<double>(footprint.mesh_accumulators) *
            static_cast<double>(nse::tally::kBytesPerAccumulator));
  CHECK(footprint.total_bytes ==
        (footprint.mesh_bytes_per_copy + footprint.track_bytes_per_copy) *
            static_cast<double>(footprint.copies));

  SECTION("a recorder's reservation, at a cap that fits")
  {
    scenario.tracks.enabled = true;
    scenario.tracks.caps.max_histories = 64;
    scenario.tracks.caps.max_vertices_per_track = 256;
    scenario.tracks.caps.max_vertices = 100000;
    const nse::sim::RunFootprint with_tracks =
        nse::sim::run_footprint(scenario, options);
    // The engine's own function is the reference while it can be: below the
    // wrap the double arithmetic and the std::size_t one are the same number.
    CHECK(with_tracks.track_bytes_per_copy ==
          static_cast<double>(
              nse::transport::track_reserved_bytes(scenario.tracks.caps)));
  }

  SECTION("and at a cap that wraps, which R31 declines to bound")
  {
    // A `max_vertices` no machine can allocate is "a resource failure rather
    // than a defect in the scenario" (R31), and the CLI reports it as a run
    // failure. A GUI cannot: in a GUI the box IS the machine. So the figure a
    // budget is fed comes from the caps in DOUBLE - because
    // `track_reserved_bytes` multiplies in std::size_t, and a big enough cap
    // comes back as a SMALL number, which is the one case a budget must not
    // wave through.
    scenario.tracks.enabled = true;
    scenario.tracks.caps.max_histories = 1;
    scenario.tracks.caps.max_vertices_per_track = 1;
    scenario.tracks.caps.max_vertices =
        std::numeric_limits<std::uint64_t>::max() / 8;

    const double wrapped = static_cast<double>(
        nse::transport::track_reserved_bytes(scenario.tracks.caps));
    const nse::sim::RunFootprint with_tracks =
        nse::sim::run_footprint(scenario, options);
    CHECK(with_tracks.track_bytes_per_copy > wrapped);
    CHECK(with_tracks.track_bytes_per_copy > 1.0e20);
  }
}

TEST_CASE("footprint: a scenario with neither mesh nor recorder costs nothing "
          "but its copies",
          "[sim][footprint][committed]")
{
  nse::sim::Scenario scenario = cask(4096);
  scenario.tallies.mesh.enabled = false;
  scenario.tracks.enabled = false;
  const nse::sim::RunFootprint footprint =
      nse::sim::run_footprint(scenario, nse::sim::RunOptions{});
  CHECK(footprint.mesh_accumulators == 0);
  CHECK(footprint.mesh_bytes_per_copy == 0.0);
  CHECK(footprint.track_bytes_per_copy == 0.0);
  CHECK(footprint.total_bytes == 0.0);
  CHECK(footprint.copies > 0);
}
