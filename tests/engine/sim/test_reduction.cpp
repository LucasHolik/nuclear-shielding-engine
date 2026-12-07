// THE CHUNKED REDUCTION (Phase 9 G2b-C4): a run is a left fold of per-chunk
// partials in ascending chunk index, and this is where that sentence is
// pinned against an actual run rather than against a hand-built partial
// sequence (which is test_chunk_partial.cpp's job, one level down).
//
// What is pinned here:
//   * the parameters that shaped a result travel WITH it (G2-D10), because a
//     report that does not carry the chunk size cannot be reproduced from its
//     own contents;
//   * `chunk` selects the summation order and NOTHING ELSE - the counts, the
//     maxima and the physics are identical across chunk sizes, and the means
//     and second moments agree to rounding. The last ulps are ALLOWED to move
//     here, which is exactly why no committed test pins one across a regroup;
//   * the degenerate inputs are code, not luck: a zero chunk is refused, and
//     `n = 0` is a legal run that allocates nothing and still reports;
//   * V-P9d IN ITS LITERAL FORM, which is assertable only at one thread: the
//     cancel is raised FROM THE OBSERVER, so it lands exactly between two
//     claims, and the cancelled run is bit-identical to an uncancelled run of
//     the history count it reports;
//   * the observer's invariants (G2-O7): monotone counts, and a final
//     callback whose numbers are the RunResult's.
//
// THREADS ARRIVED AT C5, at the foot of this file: V-P9a (bit-identical across
// thread counts, with a negative control), the cancellation prefix driven from
// a FOREIGN thread rather than the observer, and G2-D9's rule that a run which
// throws throws the same thing at 1 thread and at 8. The cases above stay
// single-threaded on purpose - they are the ones that say the NUMBERS moved in
// C4, in a diff with nothing concurrent in it.

#include "nse/sim/simulation.hpp"

#include "nse/data/data_library.hpp"
#include "nse/data/material.hpp"
#include "nse/geometry/slab_geometry.hpp"
#include "nse/physics/process_manager.hpp"
#include "nse/sim/run_options.hpp"
#include "nse/tally/energy_deposition_tally.hpp"
#include "nse/tally/mesh_tally.hpp"
#include "nse/tally/surface_tally.hpp"
#include "nse/tally/track_length_tally.hpp"
#include "nse/transport/source.hpp"
#include "nse/transport/transport_loop.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace nse;

#ifdef NSE_TEST_DATA_DIR
namespace
{

constexpr std::uint64_t kSeed = 0x9E3779B97F4A7C15ull;
// Not a round multiple of the chunk sizes below, deliberately: the last chunk
// is short, and a reduction that assumed every chunk was full would report the
// wrong history count and nothing else would say so.
constexpr std::uint64_t kHistories = 1200;
constexpr std::uint64_t kChunk = 128;
const std::vector<double> kEdges = {1.0e-3, 0.1, 0.5, 1.0};

// One photon slab, built once for the whole file. Cheap per history (this is
// not a physics test), and every case below runs several arms of it.
class Slab
{
public:
  Slab()
  {
    water_.bind(lib_);
    // Built in place rather than from stack(): the geometry holds a pointer to
    // `water_`, which only exists once this object does.
    geo_.emplace(std::vector<double>{0.0, 8.0},
                 std::vector<const data::Material *>{&water_});
    cfg_.vr.implicit_capture = true;
    cfg_.vr.roulette = true;
  }

  Slab(const Slab &) = delete;
  Slab &operator=(const Slab &) = delete;

  const nse::geometry::Navigator &navigator() const { return *geo_; }
  const physics::ProcessManager &processes() const { return pm_; }
  const transport::Source &source() const { return beam_; }
  const transport::LoopConfig &config() const { return cfg_; }

private:
  data::DataLibrary lib_ = data::DataLibrary::open(
      std::filesystem::path(NSE_TEST_DATA_DIR) / "processed" / "photon.bin");
  data::Material water_ =
      data::Material::from_atom_fractions("H2O", {{1, 2.0}, {8, 1.0}}, 1.0);
  std::optional<nse::geometry::SlabGeometry> geo_;
  physics::ProcessManager pm_ = physics::make_photon_processes();
  transport::PencilBeam beam_{1.0, {0, 0, 0}, {1, 0, 0}};
  transport::LoopConfig cfg_;
};

const Slab &slab()
{
  static const Slab s;
  return s;
}

// The mesh every arm carries since G3b, laid over the slab: 4 x 2 x 2 voxels,
// mode A with the null response (plain track-length flux). Small, so it costs
// these runs nothing measurable, and scored densely enough that every voxel in
// it carries a real number - a thread-invariance gate over a mesh of zeros
// would be a gate over nothing.
//
// IT IS HERE RATHER THAN IN A CASE OF ITS OWN because V-P9a's wording is "every
// bin, every voxel, every region": the mesh has to ride the SAME comparison the
// rest of the wiring rides, at the same thread counts, against the same
// negative control.
const tally::MeshGrid kGrid({0.0, -4.0, -4.0}, {8.0, 4.0, 4.0}, 4, 2, 2);

// The tallies one arm scores into, owned. Hand-wired, like half the suite -
// which is the wiring the partial has to serve too (G2-D4).
struct Wiring
{
  tally::SurfaceTally transmission;
  tally::TrackLengthTally flux{8.0, kEdges};
  tally::EnergyDepositionTally deposition{1};
  tally::MeshTally mesh{kGrid, tally::MeshResponse{}};

  transport::Tallies view()
  {
    transport::Tallies t;
    t.transmission = &transmission;
    t.flux = &flux;
    t.deposition = &deposition;
    t.mesh = &mesh;
    return t;
  }
};

sim::RunResult run_arm(Wiring &into, std::uint64_t n,
                       const sim::RunOptions &opts, std::uint64_t seed = kSeed)
{
  const Slab &s = slab();
  sim::Simulation simulation(s.navigator(), s.processes(), s.source(),
                             s.config(), into.view(), seed);
  return simulation.run(n, opts);
}

// EVERY STORED NUMBER, not a summary of them: comparing means alone would pass
// a check that had lost the whole spread, and the spread is the half of the
// accumulator a regroup is most likely to move (G2-D2, V-P9a's wording).
void require_same_moments(const tally::MomentAccumulator &a,
                          const tally::MomentAccumulator &b)
{
  REQUIRE(a.count() == b.count());
  REQUIRE(a.mean() == b.mean());
  REQUIRE(a.m2() == b.m2());
  REQUIRE(a.max_score() == b.max_score());
}

void require_same_tallies(Wiring &a, Wiring &b)
{
  require_same_moments(a.transmission.results(), b.transmission.results());
  require_same_moments(a.deposition.results(0), b.deposition.results(0));
  for(std::size_t bin = 0; bin < a.flux.bins(); ++bin)
  {
    INFO("bin " << bin);
    require_same_moments(a.flux.region_results(0, bin),
                         b.flux.region_results(0, bin));
  }
  // PER VOXEL, which is V-P9a's wording since the mesh arrived. A run's master
  // is SETTLED by the fold - merge() settles itself - so these reads need no
  // settle() of their own, and the fact that they do not is itself part of what
  // is being pinned: a reader that had to settle a shared master would be a
  // const method mutating it.
  REQUIRE(a.mesh.settled());
  for(std::size_t voxel = 0; voxel < kGrid.voxels(); ++voxel)
  {
    INFO("voxel " << voxel);
    require_same_moments(a.mesh.voxel_results(voxel),
                         b.mesh.voxel_results(voxel));
  }
}

// A per-history score's MAXIMUM and its COUNT cannot move when the histories
// are merely regrouped - they are not sums. The mean and M2 can, in their last
// ulps, and this is the tolerance that says by how much (a regroup moves them
// at the eps*sqrt(N) floor, not at 1e-12).
void require_regrouped(const tally::MomentAccumulator &a,
                       const tally::MomentAccumulator &b)
{
  REQUIRE(a.count() == b.count());
  REQUIRE(a.max_score() == b.max_score());
  REQUIRE_THAT(a.mean(), Catch::Matchers::WithinRel(b.mean(), 1e-12));
  REQUIRE_THAT(a.m2(), Catch::Matchers::WithinRel(b.m2(), 1e-12));
}

// Records the callback stream and checks nothing itself - the assertions run
// in the test body, after the run.
struct Recorder : sim::RunObserver
{
  std::vector<sim::RunProgress> seen;
  std::vector<std::uint64_t> transmission_counts;

  void on_progress(const sim::RunProgress &p, const transport::Tallies &t,
                   const transport::Instrumentation &) override
  {
    seen.push_back(p);
    // Read the master through the pointers it was handed, which is what a GUI
    // does: the contract is that they are valid for the call's duration.
    transmission_counts.push_back(t.transmission->results().count());
  }
};

// Raises the caller's cancel flag once `after` callbacks have been made. THIS
// IS THE MECHANISM V-P9d's LITERAL FORM NEEDS (G2-D8): the observer runs at a
// merge, so the flag is raised exactly between two claims and the prefix is
// deterministic. It is deliberately NOT how a GUI's Stop button will work -
// that has a UI thread, and it is tested with the workers, at C5.
struct CancelAfter : sim::RunObserver
{
  std::atomic<bool> *flag;
  std::size_t after;
  std::size_t calls = 0;

  CancelAfter(std::atomic<bool> *f, std::size_t n) : flag(f), after(n) {}

  void on_progress(const sim::RunProgress &, const transport::Tallies &,
                   const transport::Instrumentation &) override
  {
    if(++calls >= after)
      flag->store(true);
  }
};

} // namespace

TEST_CASE("a run carries the parameters that shaped it", "[sim][reduction]")
{
  Wiring w;
  sim::RunOptions opts;
  opts.chunk = kChunk;
  const sim::RunResult r = run_arm(w, kHistories, opts);

  REQUIRE(r.histories == kHistories);
  REQUIRE(r.histories_requested == kHistories);
  REQUIRE(r.cancelled == false);
  REQUIRE(r.chunk == kChunk);
  // One worker, and it is the calling thread (G2-D6). The workers are C5.
  REQUIRE(r.threads == 1);
  REQUIRE(w.transmission.results().count() == kHistories);
}

TEST_CASE("a chunk of zero is refused rather than read as one chunk",
          "[sim][reduction]")
{
  Wiring w;
  sim::RunOptions opts;
  opts.chunk = 0;
  REQUIRE_THROWS_AS(run_arm(w, 10, opts), std::invalid_argument);
  // Refused before anything was transported: the master is untouched.
  REQUIRE(w.transmission.results().count() == 0);
}

TEST_CASE("a run of no histories is a legal run", "[sim][reduction]")
{
  Wiring w;
  Recorder rec;
  sim::RunOptions opts;
  opts.chunk = kChunk;
  opts.observer = &rec;
  opts.observer_interval_seconds = 0.0;
  const sim::RunResult r = run_arm(w, 0, opts);

  REQUIRE(r.histories == 0);
  REQUIRE(r.histories_requested == 0);
  REQUIRE(r.cancelled == false); // nothing was cut short - there was nothing
  REQUIRE(w.transmission.results().count() == 0);
  REQUIRE(r.mean_source_energy == 0.0);

  // Still exactly one callback, and it is the final one. A GUI that waits for
  // a final progress report must not hang because the run was empty.
  REQUIRE(rec.seen.size() == 1);
  REQUIRE(rec.seen.front().chunks_total == 0);
  REQUIRE(rec.seen.front().histories_done == 0);
}

TEST_CASE("run(n) takes the same reduction as run(n, defaults)",
          "[sim][reduction]")
{
  Wiring plain, explicit_opts;
  const sim::RunResult a = [&] {
    const Slab &s = slab();
    sim::Simulation simulation(s.navigator(), s.processes(), s.source(),
                               s.config(), plain.view(), kSeed);
    return simulation.run(kHistories);
  }();
  const sim::RunResult b =
      run_arm(explicit_opts, kHistories, sim::RunOptions{});

  REQUIRE(a.chunk == b.chunk);
  REQUIRE(a.histories == b.histories);
  REQUIRE(a.mean_deposited_energy == b.mean_deposited_energy);
  require_same_tallies(plain, explicit_opts);
}

TEST_CASE("the chunk size selects the summation order and nothing else",
          "[sim][reduction][committed]")
{
  Wiring fine, coarse;
  sim::RunOptions small, large;
  small.chunk = 1;
  large.chunk = kChunk;
  const sim::RunResult a = run_arm(fine, kHistories, small);
  const sim::RunResult b = run_arm(coarse, kHistories, large);

  // The physics is untouched: the same histories, drawn from the same
  // substreams, added up differently.
  REQUIRE(a.histories == b.histories);
  REQUIRE_THAT(a.mean_deposited_energy,
               Catch::Matchers::WithinRel(b.mean_deposited_energy, 1e-12));
  require_regrouped(fine.transmission.results(), coarse.transmission.results());
  require_regrouped(fine.deposition.results(0), coarse.deposition.results(0));
  for(std::size_t bin = 0; bin < fine.flux.bins(); ++bin)
  {
    INFO("bin " << bin);
    require_regrouped(fine.flux.region_results(0, bin),
                      coarse.flux.region_results(0, bin));
  }
  // AND THE MESH, where the chunk size changes more than the summation order:
  // the zeros an untouched voxel is owed are folded in once per CHUNK in
  // closed form (G3-D3(b)), so chunk = 1 gives a voxel 1200 separate
  // zero-fills where chunk = 128 gives it ten. Two arithmetics, one answer -
  // and the counts, which are integers, must still match exactly.
  for(std::size_t voxel = 0; voxel < kGrid.voxels(); ++voxel)
  {
    INFO("voxel " << voxel);
    require_regrouped(fine.mesh.voxel_results(voxel),
                      coarse.mesh.voxel_results(voxel));
  }
}

TEST_CASE("a chunk at least as large as the run is one chunk",
          "[sim][reduction]")
{
  Wiring exact, oversized;
  sim::RunOptions a, b;
  a.chunk = kHistories;
  b.chunk = 4 * kHistories;
  run_arm(exact, kHistories, a);
  run_arm(oversized, kHistories, b);
  // Same single fold into an empty master, so this one IS bit-exact - and it
  // is the case that catches an off-by-one in the short final chunk.
  require_same_tallies(exact, oversized);
}

TEST_CASE("V-P9d at one thread - cancelling from the observer lands between "
          "two chunks",
          "[sim][reduction][cancel][committed]")
{
  constexpr std::size_t kChunksBefore = 3;
  std::atomic<bool> cancel{false};
  CancelAfter stopper(&cancel, kChunksBefore);

  Wiring cancelled;
  sim::RunOptions opts;
  opts.chunk = kChunk;
  opts.cancel = &cancel;
  opts.observer = &stopper;
  opts.observer_interval_seconds = 0.0; // a callback at every merge
  const sim::RunResult r = run_arm(cancelled, kHistories, opts);

  // The literal form: at one thread the prefix is deterministic, because the
  // observer runs at a merge and the flag is polled at the next claim.
  REQUIRE(r.cancelled == true);
  REQUIRE(r.histories_requested == kHistories);
  REQUIRE(r.histories == kChunksBefore * kChunk);

  // And the refined form, which is the one that survives above one thread: the
  // cancelled run IS an uncancelled run of exactly the count it reports.
  Wiring reference;
  sim::RunOptions plain;
  plain.chunk = kChunk;
  const sim::RunResult ref = run_arm(reference, r.histories, plain);
  REQUIRE(ref.cancelled == false);
  REQUIRE(ref.histories == r.histories);
  REQUIRE(ref.mean_source_energy == r.mean_source_energy);
  REQUIRE(ref.mean_deposited_energy == r.mean_deposited_energy);
  REQUIRE(ref.mean_escaped_energy == r.mean_escaped_energy);
  REQUIRE(ref.mean_q_released == r.mean_q_released);
  require_same_tallies(cancelled, reference);
}

TEST_CASE("a cancel raised before the first claim runs nothing at all",
          "[sim][reduction][cancel]")
{
  std::atomic<bool> cancel{true};
  Wiring w;
  sim::RunOptions opts;
  opts.chunk = kChunk;
  opts.cancel = &cancel;
  const sim::RunResult r = run_arm(w, kHistories, opts);

  REQUIRE(r.histories == 0);
  REQUIRE(r.cancelled == true);
  REQUIRE(r.histories_requested == kHistories);
  REQUIRE(w.transmission.results().count() == 0);
}

TEST_CASE("the observer stream is monotone and its last call is the result",
          "[sim][reduction][observer]")
{
  Wiring w;
  Recorder rec;
  sim::RunOptions opts;
  opts.chunk = kChunk;
  opts.observer = &rec;
  opts.observer_interval_seconds = 0.0;
  const sim::RunResult r = run_arm(w, kHistories, opts);

  REQUIRE(rec.seen.size() >= 2);
  for(std::size_t i = 1; i < rec.seen.size(); ++i)
  {
    INFO("callback " << i);
    REQUIRE(rec.seen[i].histories_done >= rec.seen[i - 1].histories_done);
    REQUIRE(rec.seen[i].chunks_done >= rec.seen[i - 1].chunks_done);
    REQUIRE(rec.seen[i].seconds >= rec.seen[i - 1].seconds);
    // The master the callback reads is mid-fold, and it only ever grows.
    REQUIRE(rec.transmission_counts[i] >= rec.transmission_counts[i - 1]);
    REQUIRE(rec.seen[i].histories_requested == kHistories);
    REQUIRE(rec.seen[i].chunks_total == 10); // ceil(1200 / 128)
  }

  // THE ONE THING PINNED ABOUT THE CADENCE (G2-O7): the final callback's
  // numbers are the RunResult's. EVERY number, which is what the word means:
  // `seconds` was re-read from the clock at the callback rather than taken
  // from the result until this case asked for it, so the last thing a progress
  // bar was told about the run disagreed with the report printed beside it.
  const sim::RunProgress &last = rec.seen.back();
  REQUIRE(last.histories_done == r.histories);
  REQUIRE(last.histories_requested == r.histories_requested);
  REQUIRE(last.chunks_done == last.chunks_total);
  REQUIRE(last.cancelled == r.cancelled);
  REQUIRE(last.seconds == r.seconds);
  REQUIRE(rec.transmission_counts.back() == r.histories);
}

TEST_CASE("the observer sees only merged chunks, never one in flight",
          "[sim][reduction][observer]")
{
  Wiring w;
  Recorder rec;
  sim::RunOptions opts;
  opts.chunk = kChunk;
  opts.observer = &rec;
  opts.observer_interval_seconds = 0.0;
  run_arm(w, kHistories, opts);

  // A history that has been transported but not folded is invisible here, and
  // that is the guarantee: the counts a progress bar draws are counts the
  // master actually holds.
  for(std::size_t i = 0; i < rec.seen.size(); ++i)
  {
    INFO("callback " << i);
    REQUIRE(rec.transmission_counts[i] == rec.seen[i].histories_done);
  }
}

TEST_CASE("a throwing observer fails the run rather than being swallowed",
          "[sim][reduction][observer]")
{
  struct Thrower : sim::RunObserver
  {
    void on_progress(const sim::RunProgress &, const transport::Tallies &,
                     const transport::Instrumentation &) override
    {
      throw std::runtime_error("observer said no");
    }
  } thrower;

  Wiring w;
  sim::RunOptions opts;
  opts.chunk = kChunk;
  opts.observer = &thrower;
  opts.observer_interval_seconds = 0.0;
  // The alternative would be swallowing it at the merge, which is how a GUI
  // ends up drawing a run that failed (G2-D9). Cancel by raising the flag, not
  // by throwing.
  REQUIRE_THROWS_AS(run_arm(w, kHistories, opts), std::runtime_error);
}

// --- C5: the workers -------------------------------------------------------
//
// Everything below runs the SAME reduction the cases above do (G2-D6: worker 0
// is the calling thread and threads = 1 spawns nothing), so what these pin is
// that spreading the chunks over workers changes the wall clock and nothing
// else. Thread counts are EXPLICIT, never hardware_concurrency (G2-O6): a test
// whose thread count depends on the machine is a test that ran differently
// everywhere it passed. History budgets are small for the same reason - ctest
// already runs these in parallel with each other.

namespace
{

// A source that throws on chosen histories, so a run can be made to fail at a
// chosen CHUNK. The message names the history, which is how the lowest-index
// rule is read back.
class ThrowingSource final : public transport::Source
{
public:
  ThrowingSource(const transport::Source &inner, std::vector<std::uint64_t> at)
      : inner_(inner), at_(std::move(at))
  {}

  transport::Particle emit(random::Rng &rng,
                           std::uint64_t history) const override
  {
    for(std::uint64_t k : at_)
      if(k == history)
        throw std::runtime_error("history " + std::to_string(history) +
                                 " refused to emit");
    return inner_.emit(rng, history);
  }

private:
  const transport::Source &inner_;
  std::vector<std::uint64_t> at_;
};

sim::RunResult run_source_arm(Wiring &into, const transport::Source &source,
                              std::uint64_t n, const sim::RunOptions &opts)
{
  const Slab &s = slab();
  sim::Simulation simulation(s.navigator(), s.processes(), source, s.config(),
                             into.view(), kSeed);
  return simulation.run(n, opts);
}

// Raises the caller's flag from a thread that is NOT a worker - which is how a
// GUI's Stop button will do it, and the half of G2-D8 the observer-driven case
// cannot cover. It waits for the run to have merged something first, so the
// cancel lands in the middle rather than before the first claim.
struct ForeignCanceller : sim::RunObserver
{
  std::atomic<bool> *flag;
  std::atomic<bool> merged{false};
  std::thread thread;
  // The last callback the run made. Written by whichever worker held the merge
  // lock and read only after run() has joined them all, so it needs no
  // synchronisation of its own.
  sim::RunProgress last{};
  std::size_t calls = 0;

  explicit ForeignCanceller(std::atomic<bool> *f) : flag(f)
  {
    thread = std::thread([this] {
      while(!merged.load())
        std::this_thread::yield();
      flag->store(true);
    });
  }

  ~ForeignCanceller() override
  {
    merged.store(true); // release the thread even if the run never merged
    thread.join();
  }

  void on_progress(const sim::RunProgress &p, const transport::Tallies &,
                   const transport::Instrumentation &) override
  {
    last = p;
    ++calls;
    merged.store(true);
  }
};

} // namespace

TEST_CASE("V-P9a: the reduction is bit-identical across thread counts",
          "[sim][reduction][threads][committed]")
{
  // Explicit counts, and 3 is in the list deliberately: a bug that only shows
  // when the worker count does not divide the chunk count has to have somewhere
  // to show. chunk 64 over 1200 histories is 19 chunks, so at 8 workers the
  // pool (8 + 2) is smaller than the chunk count and BACK-PRESSURE is
  // exercised rather than merely present.
  const unsigned counts[] = {1, 2, 3, 8};
  constexpr std::uint64_t kFineChunk = 64;

  std::vector<std::unique_ptr<Wiring>> arms;
  std::vector<sim::RunResult> results;
  for(unsigned threads : counts)
  {
    arms.push_back(std::make_unique<Wiring>());
    sim::RunOptions opts;
    opts.chunk = kFineChunk;
    opts.threads = threads;
    results.push_back(run_arm(*arms.back(), kHistories, opts));
  }

  for(std::size_t i = 1; i < arms.size(); ++i)
  {
    INFO("threads " << counts[i] << " against " << counts[0]);
    // EVERY STORED NUMBER per bin and per cell (V-P9a's wording since O9
    // resolved): count, mean, M2 and max, not a derived summary of them.
    require_same_tallies(*arms[i], *arms[0]);

    // And every RunResult field but `seconds`, which is wall clock and is the
    // one thing threads are supposed to change (G2-D11).
    REQUIRE(results[i].histories == results[0].histories);
    REQUIRE(results[i].histories_requested == results[0].histories_requested);
    REQUIRE(results[i].cancelled == results[0].cancelled);
    REQUIRE(results[i].chunk == results[0].chunk);
    REQUIRE(results[i].threads == counts[i]);
    REQUIRE(results[i].mean_source_energy == results[0].mean_source_energy);
    REQUIRE(results[i].mean_deposited_energy ==
            results[0].mean_deposited_energy);
    REQUIRE(results[i].mean_escaped_energy == results[0].mean_escaped_energy);
    REQUIRE(results[i].mean_q_released == results[0].mean_q_released);
  }

  // THE MESH IS PART OF THE COMPARISON AND IT CARRIES REAL NUMBERS. A
  // thread-invariance gate over a mesh of zeros would pass at every thread
  // count and mean nothing, so every voxel is required to have been scored.
  for(std::size_t voxel = 0; voxel < kGrid.voxels(); ++voxel)
  {
    INFO("voxel " << voxel);
    REQUIRE(arms[0]->mesh.voxel_results(voxel).count() == kHistories);
    REQUIRE(arms[0]->mesh.voxel_results(voxel).mean() > 0.0);
  }

  // THE NEGATIVE CONTROL. A gate that compares two things must be shown to be
  // capable of going red, or it is only a check that both arms ran: one
  // different seed and the same comparison has to fail.
  Wiring other_seed;
  sim::RunOptions opts;
  opts.chunk = kFineChunk;
  opts.threads = 4;
  run_arm(other_seed, kHistories, opts, kSeed + 1);
  REQUIRE(other_seed.transmission.results().count() ==
          arms[0]->transmission.results().count());
  REQUIRE(other_seed.transmission.results().mean() !=
          arms[0]->transmission.results().mean());
  // ...and the mesh with it, voxel by voxel: same counts, different numbers.
  REQUIRE(other_seed.mesh.voxel_results(0).count() ==
          arms[0]->mesh.voxel_results(0).count());
  REQUIRE(other_seed.mesh.voxel_results(0).mean() !=
          arms[0]->mesh.voxel_results(0).mean());

  // V-P9i rides along in Debug builds: the strict per-history energy audit is
  // asserted INSIDE the worker, so these four runs are the threaded arm of it
  // - and since G3b they are the threaded arm of it WITH A MESH LIVE, which is
  // what that gate asks for. The mesh cannot move the audit (it scores no
  // energy and draws no RNG), and that is precisely why the assertion is worth
  // having: "cannot" is a claim about the code, and this is where it is run.
  //
  // The same four runs are also what the sanitiser leg's tsan job sees when it
  // selects `ctest -L threads`, so the thread checker now looks at a meshed
  // reduction rather than only at an unmeshed one (the G3 stage gate's answer
  // to G2-O2).
}

TEST_CASE("many small chunks keep every worker fed without stalling the fold",
          "[sim][reduction][threads][committed]")
{
  // THE DEADLOCK THIS EXISTS FOR, named so it cannot come back quietly: while
  // C5 was being written a worker claimed its chunk index BEFORE taking a
  // partial from the pool, so it could block holding a claim. When that claim
  // was the merge front, every completed partial above it was unmergeable, the
  // pool never refilled, and every worker ended up waiting on it. It needs
  // many more chunks than pool slots to show, which is what this case is: 150
  // chunks over 8 workers against a pool of 10.
  //
  // A REGRESSION HERE HANGS RATHER THAN FAILING, and that is worth knowing
  // when reading a red run: ctest's own timeout is what turns it back into a
  // failure. There is no assertion that can catch a lock nobody gets.
  Wiring w;
  sim::RunOptions opts;
  opts.chunk = 8; // 150 chunks
  opts.threads = 8;
  const sim::RunResult r = run_arm(w, kHistories, opts);
  REQUIRE(r.histories == kHistories);
  REQUIRE(w.transmission.results().count() == kHistories);

  // And the fold is still the fold: same run, same chunk size, one worker.
  Wiring sequential;
  sim::RunOptions one = opts;
  one.threads = 1;
  run_arm(sequential, kHistories, one);
  require_same_tallies(w, sequential);
}

TEST_CASE("workers are capped at the chunk count", "[sim][reduction][threads]")
{
  Wiring w;
  sim::RunOptions opts;
  opts.chunk = kHistories / 2; // exactly two chunks
  opts.threads = 8;
  const sim::RunResult r = run_arm(w, kHistories, opts);
  // A worker with no chunk to claim is a thread created to do nothing.
  REQUIRE(r.threads == 2);
  REQUIRE(r.histories == kHistories);
}

TEST_CASE("threads = 0 asks the platform, and still runs every history",
          "[sim][reduction][threads]")
{
  Wiring w;
  sim::RunOptions opts;
  opts.chunk = kChunk;
  opts.threads = 0;
  const sim::RunResult r = run_arm(w, kHistories, opts);
  // The count itself is the machine's, so it is not asserted - only that it is
  // a legal one and that the run is whole (G2-O6: never assert a machine's
  // hardware_concurrency).
  REQUIRE(r.threads >= 1);
  REQUIRE(r.threads <= 10); // ceil(1200 / 128) chunks
  REQUIRE(r.histories == kHistories);
  REQUIRE(w.transmission.results().count() == kHistories);
}

TEST_CASE("V-P9d above one thread - a cancelled run is a prefix, whatever the "
          "race",
          "[sim][reduction][cancel][threads][committed]")
{
  // Enough chunks that the cancel really does cut the run short in practice:
  // a worker holds ONE claim at a time and then blocks on the pool, so once
  // the first merge has happened only a handful of further chunks can be
  // claimed before the flag is seen. It is still not a GUARANTEE - a machine
  // slow enough to descheduled the canceller for the whole run would finish
  // all forty chunks - which is why what is asserted below is the SHAPE, not
  // a particular prefix. That is G2-D8's point rather than a weakness in the
  // test: which m a cancel lands on is a race, and is not supposed to be
  // otherwise.
  constexpr std::uint64_t kLongRun = 4800;
  constexpr std::uint64_t kLongChunk = 120; // 40 chunks
  std::atomic<bool> cancel{false};
  Wiring cancelled;
  sim::RunResult r;
  {
    ForeignCanceller stopper(&cancel);
    sim::RunOptions opts;
    opts.chunk = kLongChunk;
    opts.threads = 4;
    opts.cancel = &cancel;
    opts.observer = &stopper;
    opts.observer_interval_seconds = 0.0;
    r = run_arm(cancelled, kLongRun, opts);

    // THE FINAL CALLBACK IS THE RESULT (G2-O7), AND A CANCEL IS WHERE THE TWO
    // CAN DRIFT APART. `RunResult::cancelled` means STOPPED SHORT while the
    // progress flag means "a cancel was seen", and above one thread those
    // disagree for a cancel raised after the last chunk was already claimed:
    // every history runs, and the last thing the GUI is told is that the run
    // was cancelled. This is an INVARIANT rather than a reproduction of that
    // race - which prefix a cancel lands on is a race by G2-D8, so no case can
    // demand the window - and it is asserted where the window exists at all.
    REQUIRE(stopper.calls > 0);
    REQUIRE(stopper.last.histories_done == r.histories);
    REQUIRE(stopper.last.cancelled == r.cancelled);
    REQUIRE(stopper.last.seconds == r.seconds);
  }

  REQUIRE(r.histories <= kLongRun);
  REQUIRE((r.histories % kLongChunk == 0 || r.histories == kLongRun));
  REQUIRE(r.cancelled == (r.histories < kLongRun));
  REQUIRE(r.histories_requested == kLongRun);

  // THE REFINED FORM, which is the assertable one above a thread: THAT run is
  // bit-identical to an uncancelled run of exactly the count it reports.
  Wiring reference;
  sim::RunOptions plain;
  plain.chunk = kLongChunk;
  plain.threads = 1;
  const sim::RunResult ref = run_arm(reference, r.histories, plain);
  REQUIRE(ref.mean_deposited_energy == r.mean_deposited_energy);
  require_same_tallies(cancelled, reference);
}

TEST_CASE("a run that throws throws the same thing at one thread and at four",
          "[sim][reduction][threads][committed]")
{
  const Slab &s = slab();
  // Both throwing histories are in the FIRST FOUR chunks, so both chunks are
  // claimed immediately at either thread count (the first claims are handed
  // out before any work is done) and both exceptions really happen. The lowest
  // chunk index is then deterministic, which is the whole of G2-D9's promise:
  // a run that fails must fail the same way however many workers it had.
  const ThrowingSource source(s.source(), {2 * kChunk + 7, 5});

  for(unsigned threads : {1u, 4u})
  {
    INFO("threads " << threads);
    Wiring w;
    sim::RunOptions opts;
    opts.chunk = kChunk;
    opts.threads = threads;
    // Chunk 0 holds history 5; chunk 2 holds history 2*kChunk + 7. Chunk 0
    // wins because it is the lower index, not because it threw first.
    REQUIRE_THROWS_WITH(run_source_arm(w, source, kHistories, opts),
                        "history 5 refused to emit");
  }
}

TEST_CASE("a throwing run has no results and leaves the master half a run",
          "[sim][reduction][threads]")
{
  const Slab &s = slab();
  // A throw in chunk 2 at ONE thread: chunks 0 and 1 have merged, chunk 2 has
  // not, and the master is left holding exactly that. Said out loud in the
  // header because "the exception propagated and the tallies are half a run"
  // is a trap for a GUI that catches and then draws.
  const ThrowingSource source(s.source(), {2 * kChunk + 7});
  Wiring w;
  sim::RunOptions opts;
  opts.chunk = kChunk;
  opts.threads = 1;
  REQUIRE_THROWS_AS(run_source_arm(w, source, kHistories, opts),
                    std::runtime_error);
  REQUIRE(w.transmission.results().count() == 2 * kChunk);
}

TEST_CASE("live counters track intra-chunk histories and chunk merges "
          "monotonically",
          "[sim][reduction][live][threads]")
{
  constexpr std::uint64_t kRunHistories = 512;
  constexpr std::uint64_t kRunChunk = 64;
  constexpr unsigned kThreads = 4;

  sim::LiveCounters live;
  Wiring w;
  sim::RunOptions opts;
  opts.chunk = kRunChunk;
  opts.threads = kThreads;
  opts.live = &live;

  std::atomic<bool> done{false};
  std::string failure;
  std::thread reader([&] {
    sim::LiveProgress prev{};
    bool has_prev = false;
    while(!done.load(std::memory_order_acquire))
    {
      const sim::LiveProgress snap = live.snapshot();
      if(snap.histories_simulated > kRunHistories ||
         snap.histories_merged > kRunHistories || snap.chunks_claimed > 8 ||
         snap.chunks_merged > 8 || snap.active_workers > kThreads ||
         (snap.histories_requested != 0 &&
          snap.histories_requested != kRunHistories) ||
         (snap.chunks_total != 0 && snap.chunks_total != 8))
      {
        failure = "live counter exceeded run bounds";
        break;
      }
      if(snap.histories_simulated < snap.histories_merged ||
         snap.chunks_claimed < snap.chunks_merged)
      {
        failure = "merged counter exceeded simulated/claimed counter";
        break;
      }
      if(has_prev && (snap.histories_simulated < prev.histories_simulated ||
                      snap.histories_merged < prev.histories_merged ||
                      snap.chunks_claimed < prev.chunks_claimed ||
                      snap.chunks_merged < prev.chunks_merged))
      {
        failure = "live counter moved backwards";
        break;
      }
      prev = snap;
      has_prev = true;
      std::this_thread::yield();
    }
  });

  const sim::RunResult r = run_arm(w, kRunHistories, opts);
  done.store(true, std::memory_order_release);
  reader.join();

  INFO(failure);
  REQUIRE(failure.empty());

  REQUIRE(r.histories == kRunHistories);
  const sim::LiveProgress final_snap = live.snapshot();
  REQUIRE(final_snap.histories_simulated == kRunHistories);
  REQUIRE(final_snap.histories_merged == kRunHistories);
  REQUIRE(final_snap.histories_requested == kRunHistories);
  REQUIRE(final_snap.chunks_claimed == 8);
  REQUIRE(final_snap.chunks_merged == 8);
  REQUIRE(final_snap.chunks_total == 8);
  REQUIRE(final_snap.active_workers == 0);

  Wiring plain;
  sim::RunOptions plain_opts;
  plain_opts.chunk = kRunChunk;
  plain_opts.threads = kThreads;
  run_arm(plain, kRunHistories, plain_opts);
  require_same_tallies(w, plain);
}

TEST_CASE("intra-chunk progress updates before the first chunk merges",
          "[sim][reduction][live][threads]")
{
  // Use a non-const coordinator passed by pointer so emit() stays const
  // without adding `mutable` in engine/.
  struct GateState
  {
    std::mutex mu;
    std::condition_variable cv;
    bool entered = false;
    bool allow = false;
  };
  class CoordinatedSource final : public transport::Source
  {
  public:
    CoordinatedSource(const transport::Source &inner, GateState *state)
        : inner_(inner), state_(state)
    {}

    transport::Particle emit(random::Rng &rng,
                             std::uint64_t history) const override
    {
      if(history == 5)
      {
        std::unique_lock<std::mutex> lock(state_->mu);
        state_->entered = true;
        state_->cv.notify_all();
        state_->cv.wait(lock, [this] { return state_->allow; });
      }
      return inner_.emit(rng, history);
    }

  private:
    const transport::Source &inner_;
    GateState *state_;
  };

  const Slab &s = slab();
  GateState state;
  CoordinatedSource source(s.source(), &state);
  sim::LiveCounters live;
  Wiring w;
  sim::RunOptions opts;
  opts.chunk = 64;
  opts.threads = 1;
  opts.live = &live;

  sim::RunResult r;
  std::thread runner([&] { r = run_source_arm(w, source, 64, opts); });

  {
    std::unique_lock<std::mutex> lock(state.mu);
    state.cv.wait(lock, [&] { return state.entered; });
  }

  const sim::LiveProgress mid = live.snapshot();
  REQUIRE(mid.histories_simulated == 5);
  REQUIRE(mid.histories_merged == 0);
  REQUIRE(mid.histories_requested == 64);
  REQUIRE(mid.chunks_claimed == 1);
  REQUIRE(mid.chunks_merged == 0);
  REQUIRE(mid.chunks_total == 1);
  REQUIRE(mid.active_workers == 1);

  {
    const std::lock_guard<std::mutex> lock(state.mu);
    state.allow = true;
    state.cv.notify_all();
  }
  runner.join();

  REQUIRE(r.histories == 64);
  REQUIRE(r.cancelled == false);
  const sim::LiveProgress end = live.snapshot();
  REQUIRE(end.histories_simulated == 64);
  REQUIRE(end.histories_merged == 64);
  REQUIRE(end.chunks_claimed == 1);
  REQUIRE(end.chunks_merged == 1);
  REQUIRE(end.active_workers == 0);

  // Zero-history runs must not underflow active_workers.
  Wiring empty;
  run_arm(empty, 0, opts);
  const sim::LiveProgress zero_end = live.snapshot();
  REQUIRE(zero_end.histories_simulated == 0);
  REQUIRE(zero_end.histories_merged == 0);
  REQUIRE(zero_end.chunks_total == 0);
  REQUIRE(zero_end.active_workers == 0);
}

TEST_CASE("cooperative abort stops mid-chunk without corrupting tallies or "
          "leaving pending partials",
          "[sim][reduction][abort][threads]")
{
  const Slab &s = slab();

  SECTION("single-thread mid-chunk abort discards incomplete chunk")
  {
    class AbortAtHistory final : public transport::Source
    {
    public:
      AbortAtHistory(const transport::Source &inner,
                     std::atomic<bool> *abort_flag, std::uint64_t trigger)
          : inner_(inner), abort_flag_(abort_flag), trigger_(trigger)
      {}

      transport::Particle emit(random::Rng &rng,
                               std::uint64_t history) const override
      {
        if(history == trigger_)
          abort_flag_->store(true, std::memory_order_relaxed);
        return inner_.emit(rng, history);
      }

    private:
      const transport::Source &inner_;
      std::atomic<bool> *abort_flag_;
      std::uint64_t trigger_;
    };

    std::atomic<bool> abort_flag{false};
    AbortAtHistory source(s.source(), &abort_flag, 10);
    sim::LiveCounters live;
    Recorder rec;
    Wiring w;
    sim::RunOptions opts;
    opts.chunk = 64;
    opts.threads = 1;
    opts.abort = &abort_flag;
    opts.live = &live;
    opts.observer = &rec;
    opts.observer_interval_seconds = 0.0;

    const sim::RunResult r = run_source_arm(w, source, 128, opts);
    REQUIRE(r.cancelled == true);
    REQUIRE(r.histories == 0);
    REQUIRE(w.transmission.results().count() == 0);
    REQUIRE(w.mesh.settled());
    REQUIRE(w.mesh.voxel_results(0).count() == 0);
    const sim::LiveProgress end = live.snapshot();
    REQUIRE(end.histories_simulated == 11);
    REQUIRE(end.histories_merged == 0);
    REQUIRE(end.chunks_merged == 0);
    REQUIRE(end.active_workers == 0);
    REQUIRE(rec.seen.size() == 1);
    REQUIRE(rec.seen.back().histories_done == 0);
    REQUIRE(rec.seen.back().cancelled == true);
  }

  SECTION("multi-thread abort with parked higher chunks discards pending "
          "partials cleanly")
  {
    class ParkedPendingAbort final : public transport::Source
    {
    public:
      ParkedPendingAbort(const transport::Source &inner,
                         std::atomic<bool> *abort_flag,
                         const sim::LiveCounters *live)
          : inner_(inner), abort_flag_(abort_flag), live_(live)
      {}

      transport::Particle emit(random::Rng &rng,
                               std::uint64_t history) const override
      {
        if(history == 5)
        {
          // Hold chunk 0 so workers 1..3 finish higher chunks and park them
          // in shared.pending before abort is raised.
          while(live_->histories_simulated.load(std::memory_order_relaxed) < 32)
          {
            std::this_thread::yield();
          }
          abort_flag_->store(true, std::memory_order_relaxed);
        }
        return inner_.emit(rng, history);
      }

    private:
      const transport::Source &inner_;
      std::atomic<bool> *abort_flag_;
      const sim::LiveCounters *live_;
    };

    std::atomic<bool> abort_flag{false};
    sim::LiveCounters live;
    ParkedPendingAbort source(s.source(), &abort_flag, &live);
    Wiring w;
    sim::RunOptions opts;
    opts.chunk = 16;
    opts.threads = 4;
    opts.abort = &abort_flag;
    opts.live = &live;

    const sim::RunResult r = run_source_arm(w, source, 256, opts);
    REQUIRE(r.cancelled == true);
    REQUIRE(r.histories == 0);
    REQUIRE(w.transmission.results().count() == 0);
    REQUIRE(live.snapshot().histories_merged == 0);
    REQUIRE(live.snapshot().active_workers == 0);
  }

  SECTION("multi-thread abort after prefix merge preserves exact prefix "
          "tallies")
  {
    class PostMergeAbort final : public transport::Source
    {
    public:
      PostMergeAbort(const transport::Source &inner,
                     std::atomic<bool> *abort_flag,
                     const sim::LiveCounters *live)
          : inner_(inner), abort_flag_(abort_flag), live_(live)
      {}

      transport::Particle emit(random::Rng &rng,
                               std::uint64_t history) const override
      {
        if(history == 21)
        {
          while(live_->chunks_merged.load(std::memory_order_relaxed) < 1)
          {
            std::this_thread::yield();
          }
          abort_flag_->store(true, std::memory_order_relaxed);
        }
        return inner_.emit(rng, history);
      }

    private:
      const transport::Source &inner_;
      std::atomic<bool> *abort_flag_;
      const sim::LiveCounters *live_;
    };

    std::atomic<bool> abort_flag{false};
    sim::LiveCounters live;
    PostMergeAbort source(s.source(), &abort_flag, &live);
    Wiring w;
    sim::RunOptions opts;
    opts.chunk = 16;
    opts.threads = 4;
    opts.abort = &abort_flag;
    opts.live = &live;

    const sim::RunResult r = run_source_arm(w, source, 256, opts);
    REQUIRE(r.cancelled == true);
    REQUIRE(r.histories >= 16);
    REQUIRE(r.histories < 256);
    REQUIRE(r.histories % 16 == 0);
    REQUIRE(live.snapshot().histories_merged == r.histories);
    REQUIRE(live.snapshot().active_workers == 0);

    Wiring ref;
    sim::RunOptions ref_opts;
    ref_opts.chunk = 16;
    ref_opts.threads = 1;
    const sim::RunResult rr = run_arm(ref, r.histories, ref_opts);
    REQUIRE(rr.mean_deposited_energy == r.mean_deposited_energy);
    require_same_tallies(w, ref);
  }

  SECTION("zero-history run with pre-set abort returns histories == 0 and "
          "cancelled == false")
  {
    std::atomic<bool> abort_flag{true};
    sim::LiveCounters live;
    Recorder rec;
    Wiring w;
    sim::RunOptions opts;
    opts.chunk = 64;
    opts.threads = 4;
    opts.abort = &abort_flag;
    opts.live = &live;
    opts.observer = &rec;
    opts.observer_interval_seconds = 0.0;

    const sim::RunResult r = run_arm(w, 0, opts);
    REQUIRE(r.histories == 0);
    REQUIRE(r.histories_requested == 0);
    REQUIRE(r.cancelled == false);
    REQUIRE(w.transmission.results().count() == 0);
    REQUIRE(live.snapshot().active_workers == 0);
    REQUIRE(rec.seen.size() == 1);
    REQUIRE(rec.seen.back().histories_done == 0);
    REQUIRE(rec.seen.back().cancelled == false);
  }
}

#endif // NSE_TEST_DATA_DIR
