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
// Threads are not here. They are C5, and the whole point of the split is that
// the numbers moved in this commit and nothing concurrent was in the diff.

#include "nse/sim/simulation.hpp"

#include "nse/data/data_library.hpp"
#include "nse/data/material.hpp"
#include "nse/geometry/slab_geometry.hpp"
#include "nse/physics/process_manager.hpp"
#include "nse/sim/run_options.hpp"
#include "nse/tally/energy_deposition_tally.hpp"
#include "nse/tally/surface_tally.hpp"
#include "nse/tally/track_length_tally.hpp"
#include "nse/transport/source.hpp"
#include "nse/transport/transport_loop.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <stdexcept>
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

// The tallies one arm scores into, owned. Hand-wired, like half the suite -
// which is the wiring the partial has to serve too (G2-D4).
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

sim::RunResult run_arm(Wiring &into, std::uint64_t n,
                       const sim::RunOptions &opts)
{
  const Slab &s = slab();
  sim::Simulation simulation(s.navigator(), s.processes(), s.source(),
                             s.config(), into.view(), kSeed);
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

  void on_progress(const sim::RunProgress &p,
                   const transport::Tallies &t) override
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

  void on_progress(const sim::RunProgress &,
                   const transport::Tallies &) override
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
  // numbers are the RunResult's.
  const sim::RunProgress &last = rec.seen.back();
  REQUIRE(last.histories_done == r.histories);
  REQUIRE(last.chunks_done == last.chunks_total);
  REQUIRE(last.cancelled == r.cancelled);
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
    void on_progress(const sim::RunProgress &,
                     const transport::Tallies &) override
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

#endif // NSE_TEST_DATA_DIR
