// THE D16 AUDIT'S CENTRAL CLAIM, RUN RATHER THAN READ (plan.txt D16 /
// plan_finished.txt G2-D1(c)).
//
// The audit's result is a NEGATIVE one: the object graph a run touches -
// Navigator, ProcessManager and every Process, the bound Materials, the
// DataLibrary's mapping, the Source - holds nothing writable, so several
// workers may share one copy of it and only their tallies need cloning. Two
// things stand behind that today: a hand sweep, and a source scan that refuses
// the constructs which would break it. NEITHER EXECUTES ANYTHING. A scan reads
// text; it cannot see a write that arrives through a pointer, and it says so
// itself.
//
// This is the first thing in the project that actually runs the shared graph
// from more than one thread at once. Each thread transports THE SAME histories
// over THE SAME const graph into its OWN ChunkPartial, and every partial must
// come out bit-identical to a sequential run of those histories. If anything
// in the graph were written during transport - a cached lookup, a scratch
// buffer that is not thread_local, a lazily built table - the threads would
// interleave into it and the partials would differ in their last ulps, or in
// rather more than that.
//
// WHAT IT IS NOT. It is not the chunked reduction and it invents none of it:
// no pool, no chunk offsets, no run entry point, no cancellation. It was
// written a stage before those existed, and it stays at this level now that
// they do: every thread here spawns ITSELF and runs the same history range
// through the SAME `run(n)` the engine has had since Phase 4, so what it puts
// under load is the shared graph alone, with none of G2b's machinery between
// the threads and the failure. Nor is it proof of the absence of a race: a
// race can be lost a million times before it is won, and the evidence that
// closes this is V-P9a (bit-identical results ACROSS thread counts, over
// disjoint history ranges, in test_reduction.cpp since G2b) plus TSan, which
// is still to come. What it does is turn "nothing writable is shared" from a
// claim about the source into a claim something has tried to break.

#include "nse/data/data_library.hpp"
#include "nse/data/material.hpp"
#include "nse/geometry/slab_geometry.hpp"
#include "nse/physics/process_manager.hpp"
#include "nse/sim/chunk_partial.hpp"
#include "nse/sim/simulation.hpp"
#include "nse/tally/energy_deposition_tally.hpp"
#include "nse/tally/surface_tally.hpp"
#include "nse/tally/track_length_tally.hpp"
#include "nse/transport/source.hpp"
#include "nse/transport/transport_loop.hpp"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace nse;

#ifdef NSE_TEST_DATA_DIR
namespace
{

constexpr std::uint64_t kSeed = 0x51A9ED6BA9E5ull;
// Explicit, never hardware_concurrency (plan G2-O6): a test whose thread count
// depends on the machine is a test that ran differently everywhere it passed.
constexpr std::size_t kThreads = 4;
// Enough that the four transports genuinely OVERLAP. A handful of histories
// each would finish before the last thread had started, and a test where the
// threads never meet proves nothing about sharing - which is the whole
// subject. Sized to a few tenths of a second per thread in Release, against
// the 20000-history determinism cases the suite already carries in Debug.
constexpr std::uint64_t kHistories = 8000;
const std::vector<double> kEdges = {1.0e-3, 0.1, 0.5, 1.0};

// The tallies one run scores into, owned. Hand-wired, like half the suite and
// like the partial's own view.
struct Wiring
{
  tally::SurfaceTally transmission;
  tally::TrackLengthTally flux{8.0, kEdges};
  tally::EnergyDepositionTally deposition{1};

  transport::Tallies view()
  {
    transport::Tallies t;
    t.transmission = &transmission;
    t.flux = &flux;
    t.deposition = &deposition;
    return t;
  }
};

void require_same_moments(const tally::MomentAccumulator &a,
                          const tally::MomentAccumulator &b)
{
  REQUIRE(a.count() == b.count());
  REQUIRE(a.mean() == b.mean());
  REQUIRE(a.m2() == b.m2());
  REQUIRE(a.max_score() == b.max_score());
}

} // namespace

TEST_CASE("the shared object graph carries no writable state, under threads",
          "[sim][threads][chunk][committed]")
{
  // ONE of each, shared by every thread below as a const reference - which is
  // exactly how G2b's worker will hold them.
  const data::DataLibrary lib = data::DataLibrary::open(
      std::filesystem::path(NSE_TEST_DATA_DIR) / "processed" / "photon.bin");
  data::Material water =
      data::Material::from_atom_fractions("H2O", {{1, 2.0}, {8, 1.0}}, 1.0);
  water.bind(lib);
  const geometry::SlabGeometry geo =
      geometry::SlabGeometry::stack({{&water, 8.0}});
  const physics::ProcessManager pm = physics::make_photon_processes();
  const transport::PencilBeam beam(1.0, {0, 0, 0}, {1, 0, 0});
  transport::LoopConfig cfg;
  cfg.vr.implicit_capture = true;
  cfg.vr.roulette = true;

  // The reference: the same histories, transported by one thread.
  Wiring reference;
  sim::RunResult sequential;
  {
    sim::Simulation run(geo, pm, beam, cfg, reference.view(), kSeed);
    sequential = run.run(kHistories);
  }

  // Now the same work, four times over, at the same time.
  std::vector<std::unique_ptr<sim::ChunkPartial>> partials;
  for(std::size_t k = 0; k < kThreads; ++k)
    partials.push_back(std::make_unique<sim::ChunkPartial>(reference.view()));
  std::vector<sim::RunResult> results(kThreads);
  // Catch2's assertion macros are not thread-safe, so nothing is asserted
  // inside a worker: a thread records what happened and the checks run here,
  // after the join.
  std::vector<std::string> failures(kThreads);

  // A start line, so the four transports overlap for as much of their length
  // as possible rather than trailing each other by however long a thread takes
  // to spawn. Spun by hand rather than with std::barrier, which carries
  // platform availability this suite does not need to inherit.
  std::atomic<std::size_t> ready{0};

  std::vector<std::thread> workers;
  workers.reserve(kThreads);
  for(std::size_t k = 0; k < kThreads; ++k)
    workers.emplace_back([&, k] {
      try
      {
        sim::Simulation run(geo, pm, beam, cfg, partials[k]->view(), kSeed);
        ready.fetch_add(1, std::memory_order_acq_rel);
        while(ready.load(std::memory_order_acquire) < kThreads)
          std::this_thread::yield();
        results[k] = run.run(kHistories);
      }
      catch(const std::exception &e)
      {
        // Still count in, or the others spin for a thread that has given up.
        ready.fetch_add(kThreads, std::memory_order_acq_rel);
        failures[k] = e.what();
      }
    });
  for(std::thread &w : workers)
    w.join();

  for(std::size_t k = 0; k < kThreads; ++k)
  {
    INFO("thread " << k);
    REQUIRE(failures[k].empty());

    // EVERY STORED NUMBER, not a summary of them: with the Welford form a
    // comparison of means alone would pass a check that had lost the whole
    // spread, and the spread is where an interleaved write would show first.
    const transport::Tallies v = partials[k]->view();
    require_same_moments(v.transmission->results(),
                         reference.transmission.results());
    require_same_moments(v.deposition->results(0),
                         reference.deposition.results(0));
    for(std::size_t b = 0; b < reference.flux.bins(); ++b)
    {
      INFO("bin " << b);
      require_same_moments(v.flux->region_results(0, b),
                           reference.flux.region_results(0, b));
    }

    // And the driver's own books, which are not in the wiring struct.
    REQUIRE(results[k].histories == sequential.histories);
    REQUIRE(results[k].mean_source_energy == sequential.mean_source_energy);
    REQUIRE(results[k].mean_deposited_energy ==
            sequential.mean_deposited_energy);
    REQUIRE(results[k].mean_escaped_energy == sequential.mean_escaped_energy);
    REQUIRE(results[k].mean_q_released == sequential.mean_q_released);
  }

  // The partials are still ordinary partials afterwards: fold them, in index
  // order, and the master holds every history the four threads ran. (They are
  // not disjoint history sets here - that is the reduction's job, and
  // test_reduction.cpp's - so this checks the bookkeeping, not the physics.)
  Wiring master;
  sim::AuditMoments audit;
  for(std::size_t k = 0; k < kThreads; ++k)
    partials[k]->merge_into(master.view(), audit);
  REQUIRE(master.transmission.results().count() == kThreads * kHistories);
  REQUIRE(master.flux.region_results(0, 0).count() == kThreads * kHistories);
}

#endif // NSE_TEST_DATA_DIR
