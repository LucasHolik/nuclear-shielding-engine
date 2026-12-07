#include "nse/sim/simulation.hpp"

#include "nse/core/constants.hpp"
#include "nse/sim/chunk_partial.hpp"
#include "nse/tally/mesh_tally.hpp"
#include "nse/tally/moment_accumulator.hpp"
#include "nse/transport/electron_loop.hpp"
#include "nse/transport/neutron_loop.hpp"
#include "nse/transport/track_recorder.hpp"

#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <exception>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace nse::sim
{

namespace
{
void commit_tallies(const transport::Tallies &t)
{
  if(t.transmission)
    t.transmission->commit();
  if(t.uncollided)
    t.uncollided->commit();
  if(t.flux)
    t.flux->commit();
  if(t.deposition)
    t.deposition->commit();
  // Per-species flux slots (N5-D2): each is committed once per history like
  // the species-blind flux, so its per-history variance is estimated the same
  // way (no correlated over-counting). Null slots are skipped.
  if(t.flux_photon)
    t.flux_photon->commit();
  if(t.flux_neutron)
    t.flux_neutron->commit();
  if(t.flux_electron)
    t.flux_electron->commit();
  // The mesh slots (G3-D7), committed once per history like every other slot.
  // A history that never touched the mesh still commits it: it scored a
  // genuine zero in every voxel, and a commit skipped is a history the mesh
  // does not know happened.
  if(t.mesh)
    t.mesh->commit();
  if(t.mesh_photon)
    t.mesh_photon->commit();
  if(t.mesh_neutron)
    t.mesh_neutron->commit();
  if(t.mesh_electron)
    t.mesh_electron->commit();
}

// SETTLING, ONCE PER CHUNK, IN THE WORKER (G3-D4). The mesh's commit costs what
// the history TOUCHED and leaves every untouched voxel owed one zero sample;
// settle() gives them all their zeros in closed form, O(voxels) and O(1) per
// voxel however many histories it missed. That is why it is here and not in
// commit_tallies: paid once per chunk it is the same order as the merge_into()
// that follows it, and paid once per history it would be the unconditional
// sweep over five million accumulators the sparse commit exists to avoid.
//
// Nothing else in the wiring has a settle step, and nothing else needs one -
// every other tally's commit brings every bin up to date by itself.
void settle_tallies(const transport::Tallies &t)
{
  if(t.mesh)
    t.mesh->settle();
  if(t.mesh_photon)
    t.mesh_photon->settle();
  if(t.mesh_neutron)
    t.mesh_neutron->settle();
  if(t.mesh_electron)
    t.mesh_electron->settle();
}

// Energy a particle carries into the books (U3): kinetic energy, plus a
// positron's 2 m_e c^2 annihilation budget — booked at emission, spent by
// the two 511 keV photons its termination pushes (or carried out with it
// if it escapes).
double booked_energy(const transport::Particle &p)
{
  const double budget = p.type == transport::ParticleType::positron
                            ? 2.0 * core::kElectronMassMeV
                            : 0.0;
  return p.weight * (p.energy + budget);
}

// COMPLETED-BUT-UNMERGED partials, found by chunk index. Not worth a heap:
// back-pressure holds this to `slack` entries (G2-D7), so the scan for the
// front is over two or three pointers.
using Pending = std::vector<std::pair<std::uint64_t, ChunkPartial *>>;

// Everything the workers share. READ THE LOCK DISCIPLINE HERE rather than
// deducing it from the call sites: `next_chunk` and `stop` are atomics touched
// outside the mutex - the claim is the one thing that has to be cheap - and
// EVERY other member is guarded by `mu`, including the master tallies and the
// run audit the drain folds into, and including the observer call.
struct Shared
{
  std::atomic<std::uint64_t> next_chunk{0};
  std::atomic<bool> stop{false};

  std::mutex mu;
  std::condition_variable pool_cv;
  std::vector<ChunkPartial *> free_list;
  Pending pending;
  std::uint64_t next_to_merge = 0;
  std::uint64_t histories_done = 0;
  std::uint64_t chunks_done = 0;
  bool cancel_seen = false;
  bool aborted = false;
  std::uint64_t error_chunk = 0;
  std::exception_ptr error;
  std::chrono::steady_clock::time_point last_observer{};
};
} // namespace

// --- the reduction's own arithmetic (G3c-D11) -------------------------------
//
// Declared in simulation.hpp because the CLI prints a meshed run's memory
// footprint, and the pool multiple must not be spelled a third time. run()
// below CALLS these rather than mirroring them, which is the property that
// makes the printed figure and the allocation the same arithmetic.

std::uint64_t chunk_count(std::uint64_t histories, std::uint64_t chunk)
{
  if(chunk == 0)
    return 0; // run() refuses a zero chunk; this answers rather than divides
  return histories / chunk + (histories % chunk == 0 ? 0 : 1);
}

unsigned reduction_workers(unsigned threads, std::uint64_t chunks)
{
  unsigned requested = threads;
  if(requested == 0)
  {
    requested = std::thread::hardware_concurrency();
    if(requested == 0)
      requested = 1; // a platform that will not say; one worker is the truth
  }
  // Capped at the chunk count: a worker with no chunk to claim is a thread
  // created to do nothing.
  return static_cast<unsigned>(
      std::min<std::uint64_t>(requested, std::max<std::uint64_t>(chunks, 1)));
}

std::uint64_t reduction_pool_slots(unsigned threads, std::uint64_t chunks)
{
  // THE ONE DEFINITION OF THE POOL MULTIPLE. mesh_tally.cpp quotes a figure
  // built on the same shape, and says in its comment that it is illustrative -
  // it is thrown before any run exists, where there is no thread count to be
  // right about.
  constexpr std::uint64_t kSlack = 2;
  // Capped at the chunk count for the same reason `workers` is: a third
  // partial for a two-chunk run is an allocation nothing can ever claim.
  const std::uint64_t pool =
      std::min<std::uint64_t>(reduction_workers(threads, chunks) + kSlack,
                              std::max<std::uint64_t>(chunks, 1));
  return pool + 1; // + the master tally the chunks merge into
}

// --- what a run will cost, from the spec side (G5d-D5, G5-D6) --------------

MeshFootprint mesh_footprint(const MeshTallySpec &spec)
{
  MeshFootprint out;

  // MODE DECIDES THE BINS, NOT THE EDGE LIST. A response is a WEIGHTING and not
  // a dimension, so a mode-A mesh holds one accumulator per voxel however many
  // edges its response is built over - the committed cask being exactly that
  // case (8x8x8 with 14 edges is 512 accumulators, not 7168). This is the
  // sentence R27 has always carried in a comment; since G5d it is the code.
  //
  // TOTAL OVER A SPEC NOTHING HAS VALIDATED, which is the other half of why
  // this function exists: a mode-B mesh with fewer than two edges has no bins
  // at all, and `edges.size() - 1` on an empty vector is a very large number.
  if(spec.mode == tally::MeshMode::EnergyBinned)
    out.bins = spec.edges_MeV.size() >= 2 ? spec.edges_MeV.size() - 1 : 0;

  // THE SAME OVERFLOW TESTS `MeshTally::checked_size` MAKES, in the same order,
  // and the reason they are TESTS rather than a wider type: `std::size_t` is
  // what a mesh is indexed by, so a product that does not fit is not a big
  // mesh, it is a mesh this machine cannot address.
  constexpr std::size_t kLimit = static_cast<std::size_t>(-1);
  if(spec.nx == 0 || spec.ny == 0 || spec.nz == 0)
  {
    out.voxels = 0;
    out.accumulators = 0;
    return out; // representable, and empty - a count of 0 is R26's to refuse
  }
  if(spec.nx > kLimit / spec.ny || spec.nx * spec.ny > kLimit / spec.nz)
  {
    out.voxels_representable = false;
    out.representable = false;
    return out;
  }
  out.voxels = spec.nx * spec.ny * spec.nz;
  if(out.bins == 0)
    return out; // 0 accumulators, and nothing to overflow
  if(out.voxels > kLimit / out.bins)
  {
    out.representable = false;
    return out;
  }
  out.accumulators = out.voxels * out.bins;
  return out;
}

RunFootprint run_footprint(const Scenario &scenario, const RunOptions &opts)
{
  RunFootprint out;

  // THE POOL MULTIPLE, THROUGH THE FUNCTION THE REDUCTION ITSELF SIZES THE POOL
  // WITH (G3c-D11). This is its fourth reader and not a fourth transcription.
  out.copies = reduction_pool_slots(
      opts.threads, chunk_count(scenario.histories, opts.chunk));

  if(scenario.tallies.mesh.enabled)
  {
    const MeshFootprint mesh = mesh_footprint(scenario.tallies.mesh);
    if(mesh.representable)
    {
      out.mesh_accumulators = static_cast<std::uint64_t>(mesh.accumulators);
      out.mesh_bytes_per_copy =
          static_cast<double>(mesh.accumulators) *
          static_cast<double>(tally::kBytesPerAccumulator);
    }
    else
    {
      // A NUMBER THE COMPARISON ANSWERS, not a state the caller branches on: a
      // mesh this machine cannot index is refused by the same `>` that refuses
      // 82 GiB, and R27 reports it in the user's own terms elsewhere.
      out.mesh_bytes_per_copy = std::numeric_limits<double>::infinity();
    }
  }

  if(scenario.tracks.enabled)
  {
    // IN DOUBLE, FROM `track_reserved_bytes`' OWN PER-SLOT COST rather than
    // from its std::size_t result: one vertex slot IS what that function
    // returns for a cap of one, so this is the same arithmetic widened rather
    // than a second spelling of `sizeof(Track) + sizeof(TrackVertex)`. R31
    // declines to bound `max_vertices` on purpose, so the wrap is reachable
    // from one keystroke and the case that wraps is the case a budget must
    // refuse.
    constexpr transport::TrackCaps kOneSlot{1, 1, 1};
    const double bytes_per_slot =
        static_cast<double>(transport::track_reserved_bytes(kOneSlot));
    out.track_bytes_per_copy =
        static_cast<double>(scenario.tracks.caps.max_vertices) * bytes_per_slot;
  }

  out.total_bytes = (out.mesh_bytes_per_copy + out.track_bytes_per_copy) *
                    static_cast<double>(out.copies);
  return out;
}

RunResult Simulation::run(std::uint64_t n_histories) const
{
  return run(n_histories, RunOptions{});
}

RunResult Simulation::run(std::uint64_t n_histories,
                          const RunOptions &opts) const
{
  if(opts.chunk == 0)
    throw std::invalid_argument(
        "Simulation::run: chunk must be at least 1. A zero chunk is refused "
        "rather than read as 'one chunk': the chunk size selects the "
        "summation order, so a caller that computed one and got zero would be "
        "given a different arithmetic without being told.");

  const std::uint64_t chunks = chunk_count(n_histories, opts.chunk);

  // WORKER 0 IS THE CALLING THREAD and runs the same body the spawned ones do
  // (G2-D6), so `workers` is never 0, threads = 1 spawns nothing, and neither
  // case takes a path of its own.
  const unsigned workers = reduction_workers(opts.threads, chunks);

  if(opts.live != nullptr)
  {
    opts.live->histories_simulated.store(0, std::memory_order_relaxed);
    opts.live->histories_merged.store(0, std::memory_order_relaxed);
    opts.live->histories_requested.store(n_histories,
                                         std::memory_order_relaxed);
    opts.live->chunks_claimed.store(0, std::memory_order_relaxed);
    opts.live->chunks_merged.store(0, std::memory_order_relaxed);
    opts.live->chunks_total.store(chunks, std::memory_order_relaxed);
    opts.live->active_workers.store(0, std::memory_order_relaxed);
  }

  // THE POOL IS THE BACK-PRESSURE (G2-D7), stated as one invariant rather than
  // as a second number: in flight + pending <= pool size, so with
  // pool = workers + slack at most `slack` completed-but-unmerged partials can
  // exist and a worker that finds none free WAITS rather than allocating. That
  // is what makes the memory bound in G2-O4 a bound rather than a hope, and it
  // is the knob that trades memory against merge stall. Pooled and CLEARED
  // rather than destroyed: cloning allocates the whole moment array, nothing
  // at the cask's ~210 accumulators and tens of megabytes at a mesh's.
  //
  // MINUS THE MASTER, because reduction_pool_slots() answers the question a
  // CALLER asks - "how many copies of my tally will this allocate" - and the
  // master is one of them (G3c-D11). This is the one place that difference
  // matters, and taking it here is what keeps the CLI's printed footprint and
  // the allocation it describes the same arithmetic.
  const std::uint64_t pool_size =
      reduction_pool_slots(opts.threads, chunks) - 1;

  Shared shared;
  AuditMoments audit;
  // Held by unique_ptr because view() hands out interior pointers: the vector
  // may reallocate, the partials may not move.
  std::vector<std::unique_ptr<ChunkPartial>> pool;
  pool.reserve(static_cast<std::size_t>(pool_size));
  if(chunks > 0)
    for(std::uint64_t i = 0; i < pool_size; ++i)
    {
      pool.push_back(std::make_unique<ChunkPartial>(tallies_, instr_));
      shared.free_list.push_back(pool.back().get());
    }

  const auto t0 = std::chrono::steady_clock::now();
  shared.last_observer = t0;

  const auto elapsed = [&t0] {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0)
        .count();
  };

  // --- the observer, throttled, called with `mu` HELD ----------------------
  //
  // A `final_seconds` IS THE FINAL CALL, and carrying the run's own wall clock
  // rather than a bool is what makes G2-O7's one pinned promise - the last
  // callback's numbers ARE the RunResult's - true of EVERY number rather than
  // of most of them. Both fields that can drift from the result are taken from
  // it here instead of being re-derived:
  //   * `seconds` re-read from the clock is a few microseconds LATER than the
  //     result's, so a progress bar's last word disagreed with the wall clock
  //     printed beside it in the same report;
  //   * `cancelled` mid-run means "a cancel has been seen, claiming has
  //     stopped", but the RESULT's means STOPPED SHORT (histories <
  //     requested), and above one thread those two disagree for a cancel
  //     raised after the last chunk was already claimed - every history runs,
  //     the run is complete, and the last thing the GUI is told is that it was
  //     cancelled.
  const auto observe = [&](const std::unique_lock<std::mutex> &lock,
                           std::optional<double> final_seconds) {
    // The lock is what makes the contract in run_options.hpp true - one
    // observer call at a time, never during a merge - so it is asserted rather
    // than left to the reader of the two call sites.
    assert(lock.owns_lock() &&
           "the observer must be called with the merge lock held");
    (void)lock;
    if(opts.observer == nullptr)
      return;
    const auto now = std::chrono::steady_clock::now();
    if(!final_seconds && opts.observer_interval_seconds > 0.0 &&
       std::chrono::duration<double>(now - shared.last_observer).count() <
           opts.observer_interval_seconds)
      return;
    shared.last_observer = now;
    RunProgress p;
    p.histories_done = shared.histories_done;
    p.histories_requested = n_histories;
    p.chunks_done = shared.chunks_done;
    p.chunks_total = chunks;
    p.seconds = final_seconds ? *final_seconds : elapsed();
    p.cancelled = final_seconds ? (shared.histories_done < n_histories)
                                : shared.cancel_seen;
    // The master wiring, both halves of it: the tallies the observer has been
    // handed since G2b and, since G4c T7, the instruments beside them
    // (G4-D15). Both are the caller's own objects mid-fold, both are valid for
    // this call only, and both are read under this one lock.
    opts.observer->on_progress(p, tallies_, instr_);
  };

  // --- the ordered drain, called with `mu` HELD ----------------------------
  //
  // Fold from `next_to_merge` for as long as the front is present, releasing
  // each partial back to the pool as it goes. THE ORDER IS THE WHOLE POINT
  // (G2-D3): execution order is free and load-balances a heavy tail; merge
  // order is a left fold in ascending chunk index and is a pure function of
  // (N, chunk).
  const auto drain = [&](std::unique_lock<std::mutex> &lock) {
    for(;;)
    {
      const auto it = std::find_if(shared.pending.begin(), shared.pending.end(),
                                   [&](const auto &entry) {
                                     return entry.first == shared.next_to_merge;
                                   });
      if(it == shared.pending.end())
        break;
      ChunkPartial *ready = it->second;
      shared.pending.erase(it);

      ready->merge_into(tallies_, audit, instr_);
      ready->clear();
      shared.free_list.push_back(ready);
      shared.pool_cv.notify_one();

      // The short last chunk, counted as `min(chunk, what is left)` rather
      // than as `min(N, first + chunk) - first`: the sum in that second form
      // overflows for an N near the top of the range and would then count a
      // whole run's worth of histories for one chunk. Same arithmetic
      // everywhere else, and the same reason chunk_count() is written the way
      // it is. `first < n_histories` for every chunk index a claim can hand
      // out, so the subtraction cannot wrap.
      const std::uint64_t first = shared.next_to_merge * opts.chunk;
      shared.histories_done += std::min(opts.chunk, n_histories - first);
      ++shared.chunks_done;
      ++shared.next_to_merge;
      if(opts.live != nullptr)
      {
        opts.live->histories_merged.store(shared.histories_done,
                                          std::memory_order_release);
        opts.live->chunks_merged.store(shared.chunks_done,
                                       std::memory_order_release);
      }
    }
    observe(lock, std::nullopt);
  };

  // --- one chunk's histories, into the partial's own tallies ---------------
  const auto transport_chunk = [&](ChunkPartial &into, std::uint64_t index,
                                   transport::ParticleStack &stack) {
    // The loops hold the partial's Tallies pointers, so they are built per
    // chunk (G2-O5: measured at C9, not assumed to be free).
    const transport::Tallies view = into.view();
    // AND THE PARTIAL'S OWN RECORDER, never the master's (G4c T6). This is the
    // line that makes a recording run thread-safe at all: one recorder per
    // pool slot, written by one worker, folded into the master under the merge
    // lock in ascending chunk index. All-null when the run wires no
    // instrument, so a non-recording run's loops are the loops they were.
    const transport::Instrumentation instr = into.instrumentation();
    transport::TransportLoop loop(nav_, pm_, cfg_, view, instr);
    transport::ElectronLoop electron_loop(nav_, cfg_, view, epm_, instr);
    // The neutron loop exists only when a neutron process set is wired (the
    // third loop object, D11); a neutron primary without it is a hard error.
    std::optional<transport::NeutronLoop> neutron_loop;
    if(npm_ != nullptr)
      neutron_loop.emplace(nav_, *npm_, cfg_, view, instr);

    // The short last chunk again, in the overflow-safe form the drain uses.
    const std::uint64_t first = index * opts.chunk;
    const std::uint64_t last =
        first + std::min(opts.chunk, n_histories - first);
    for(std::uint64_t k = first; k < last; ++k)
    {
      if(opts.abort != nullptr && opts.abort->load(std::memory_order_relaxed))
        return false;

      // The substream is a function of (run seed, history index) and nothing
      // else, which is why a chunk may be transported anywhere at any time.
      random::Rng rng(run_seed_, k);
      transport::Particle primary = source_.emit(rng, k);
      const double source_energy = booked_energy(primary);

      transport::StepAudit hist;
      stack.clear();
      stack.push(primary);
      while(!stack.empty())
      {
        transport::Particle p = stack.pop();
        // Per-type dispatch (Phase 7 E1, U1) — the one structural change of
        // the phase: photons take the existing TransportLoop untouched;
        // electrons and positrons take the CSDA ElectronLoop. A thin
        // non-virtual switch is deliberate while there are two loops
        // (a Transporter interface is not warranted yet; revisit at
        // Phase 8 when neutrons arrive).
        transport::StepAudit a;
        switch(p.type)
        {
        case transport::ParticleType::photon:
          a = loop.transport(p, rng, stack);
          break;
        case transport::ParticleType::electron:
        case transport::ParticleType::positron:
          a = electron_loop.transport(p, rng, stack);
          break;
        case transport::ParticleType::neutron:
          if(!neutron_loop)
            throw std::logic_error("Simulation: neutron primary but no "
                                   "NeutronProcessManager wired");
          a = neutron_loop->transport(p, rng, stack);
          break;
        default:
          throw std::logic_error(
              "Simulation: no transport loop for this particle type");
        }
        hist.deposited += a.deposited;
        hist.escaped += a.escaped;
        hist.vr_delta += a.vr_delta;
        hist.q_released += a.q_released;
      }

      commit_tallies(view);
      into.audit().source.add(source_energy);
      into.audit().deposited.add(hist.deposited);
      into.audit().escaped.add(hist.escaped);
      into.audit().q_released.add(hist.q_released);

      // V4: the loop books every VR weight game (roulette kills/boosts,
      // stochastic split residuals) into vr_delta and every nuclear reaction's
      // Q into q_released (Phase 8 N2, D10), so the grown per-history balance
      //   source + vr_delta + q_released = deposited + escaped
      // closes exactly in EVERY mode — both deltas are identically zero for
      // photon/electron analog transport. Assert it in Debug builds. It is a
      // PER-HISTORY identity, so it belongs here, inside the chunk, and stays
      // exact however the chunks are later spread over workers (V-P9i). The
      // tolerance scales with the total energy in play (source plus whatever
      // the Q ledger injected), since a capture can deposit several MeV of
      // S_n on top of a sub-eV neutron.
      const double residual = source_energy + hist.vr_delta + hist.q_released -
                              hist.deposited - hist.escaped;
      const double scale = source_energy + std::abs(hist.q_released) + 1e-30;
      assert(std::abs(residual) <= 1e-9 * scale &&
             "per-history energy conservation violated");
      (void)residual;
      (void)scale;

      if(opts.live != nullptr)
        opts.live->histories_simulated.fetch_add(1, std::memory_order_relaxed);
    }

    // THE CHUNK'S LAST ACT, before the partial is parked for the drain
    // (G3-D4). Every mesh slot owes its untouched voxels the zeros of this
    // chunk's histories; merge_into refuses an unsettled partial rather than
    // folding one in as though it had finished, so this is not an optimisation
    // with a fallback - it is where the chunk's bookkeeping is completed. A
    // chunk that transported nothing settles anyway, and it is a no-op.
    settle_tallies(view);
    return true;
  };

  // --- one worker ----------------------------------------------------------
  //
  // NOTHING ESCAPES THIS FUNCTION. A worker is a thread body: an exception
  // that left it would terminate the process, so every failure - transport,
  // the fold, and a throwing observer alike - is captured here and rethrown by
  // run() after the join (G2-D9).
  const auto worker = [&] {
    struct ActiveWorkerGuard
    {
      LiveCounters *live;
      bool active;
      ~ActiveWorkerGuard()
      {
        if(active && live != nullptr)
          live->active_workers.fetch_sub(1, std::memory_order_relaxed);
      }
    };
    const ActiveWorkerGuard active_guard{opts.live, chunks > 0};
    transport::ParticleStack stack;
    std::uint64_t claimed = 0;
    try
    {
      for(;;)
      {
        if(shared.stop.load(std::memory_order_relaxed))
          break;
        // IS THERE ANY WORK LEFT AT ALL? Not a claim - the counter only ever
        // grows, so a worker that sees it past the end knows no claim of its
        // own can succeed and may leave without touching the pool or reacting
        // to an abort/cancel raised after all chunks were already claimed. Two
        // things need this: a run of n = 0 has NO POOL AT ALL, so the wait
        // below would never end, and at the tail of any run it saves each
        // finished worker a round trip through a partial it would hand
        // straight back.
        if(shared.next_chunk.load(std::memory_order_relaxed) >= chunks)
          break;
        if(opts.abort != nullptr && opts.abort->load(std::memory_order_relaxed))
        {
          const std::lock_guard<std::mutex> lock(shared.mu);
          shared.stop.store(true, std::memory_order_relaxed);
          shared.cancel_seen = true;
          shared.aborted = true;
          shared.pool_cv.notify_all();
          break;
        }

        // A PARTIAL FIRST, AND THE CHUNK INDEX SECOND. The order matters and
        // the other one deadlocks: a worker that had claimed an index but
        // could not get a pool slot would block holding that claim, and if the
        // claim were the merge front then every parked partial above it would
        // be unmergeable and the pool would never refill. Taking the partial
        // first makes "holds a claim" imply "holds a partial", which is the
        // invariant back-pressure needs - the front chunk is then always in
        // flight with a worker that is not blocked, so a drain is always
        // coming. (Found by V-P9a hanging at 8 workers in Debug, which is what
        // driving the threads is for.)
        ChunkPartial *partial = nullptr;
        {
          std::unique_lock<std::mutex> lock(shared.mu);
          // BACK-PRESSURE: wait for the drain to hand one back rather than
          // allocating a partial the bound did not budget for.
          shared.pool_cv.wait(lock, [&] {
            return !shared.free_list.empty() ||
                   shared.stop.load(std::memory_order_relaxed);
          });
          if(shared.stop.load(std::memory_order_relaxed))
            break;
          partial = shared.free_list.back();
          shared.free_list.pop_back();
        }

        // Cancellation is polled BEFORE THE CLAIM and never inside a chunk
        // (G2-D8). Because claims ascend from one atomic counter the claimed
        // set is always a PREFIX {0..m-1}, and every claimed chunk runs to
        // completion and merges - so a cancelled run's master is the left fold
        // of a prefix. Which m it lands on is a race above one thread, and is
        // not supposed to be otherwise.
        if(shared.next_chunk.load(std::memory_order_relaxed) >= chunks)
        {
          const std::lock_guard<std::mutex> lock(shared.mu);
          shared.free_list.push_back(partial);
          shared.pool_cv.notify_one();
          break;
        }
        if(opts.abort != nullptr && opts.abort->load(std::memory_order_relaxed))
        {
          const std::lock_guard<std::mutex> lock(shared.mu);
          shared.free_list.push_back(partial);
          shared.stop.store(true, std::memory_order_relaxed);
          shared.cancel_seen = true;
          shared.aborted = true;
          shared.pool_cv.notify_all();
          break;
        }
        if(opts.cancel != nullptr &&
           opts.cancel->load(std::memory_order_relaxed))
        {
          const std::lock_guard<std::mutex> lock(shared.mu);
          shared.free_list.push_back(partial);
          shared.pool_cv.notify_one();
          shared.cancel_seen = true;
          break;
        }
        claimed = shared.next_chunk.fetch_add(1, std::memory_order_relaxed);
        if(claimed >= chunks)
        {
          const std::lock_guard<std::mutex> lock(shared.mu);
          shared.free_list.push_back(partial);
          shared.pool_cv.notify_one();
          break;
        }
        if(opts.live != nullptr)
          opts.live->chunks_claimed.fetch_add(1, std::memory_order_relaxed);

        if(!transport_chunk(*partial, claimed, stack))
        {
          const std::lock_guard<std::mutex> lock(shared.mu);
          partial->clear();
          shared.free_list.push_back(partial);
          shared.stop.store(true, std::memory_order_relaxed);
          shared.cancel_seen = true;
          shared.aborted = true;
          shared.pool_cv.notify_all();
          break;
        }

        // Park at this chunk's index and then drain from the front for as
        // long as it is present. This is the whole of G2-D7's "serialised
        // critical section, not a dedicated merging thread": the determinism
        // comes from the ORDER, and the order is a counter, not a thread
        // identity.
        std::unique_lock<std::mutex> lock(shared.mu);
        shared.pending.emplace_back(claimed, partial);
        drain(lock);
      }
    }
    catch(...)
    {
      const std::lock_guard<std::mutex> lock(shared.mu);
      // LOWEST CHUNK INDEX WINS, not first in time: a run that throws should
      // throw the SAME thing at 1 thread and at 8, which is the determinism
      // argument applied to failures, and it costs one comparison.
      if(!shared.error || claimed < shared.error_chunk)
      {
        shared.error = std::current_exception();
        shared.error_chunk = claimed;
      }
      shared.stop.store(true, std::memory_order_relaxed);
      // The partial this worker was holding is NOT returned to the pool: a
      // chunk that threw mid-history may have left a history open in it, and
      // the run is failing anyway. Waking every waiter is what stops the other
      // workers blocking on a pool that will never refill.
      shared.pool_cv.notify_all();
    }
  };

  std::vector<std::thread> spawned;
  spawned.reserve(workers - 1);
  if(opts.live != nullptr)
    opts.live->active_workers.store(chunks > 0 ? workers : 0u,
                                    std::memory_order_relaxed);
  try
  {
    for(unsigned i = 1; i < workers; ++i)
      spawned.emplace_back(worker);
  }
  catch(...)
  {
    // A thread that could not be created is a run-level failure like any
    // other, and the honest thing is to stop the ones that did start rather
    // than to finish short-handed and report a number nobody asked for.
    shared.stop.store(true, std::memory_order_relaxed);
    {
      const std::lock_guard<std::mutex> lock(shared.mu);
      shared.pool_cv.notify_all();
    }
    for(std::thread &t : spawned)
      t.join();
    if(opts.live != nullptr)
      opts.live->active_workers.store(0, std::memory_order_relaxed);
    throw;
  }
  worker(); // the calling thread IS worker 0 (G2-D6)
  for(std::thread &t : spawned)
    t.join();

  const double seconds = elapsed();

  if(shared.error)
    std::rethrow_exception(shared.error);

  // Every claimed chunk completes and parks, and whoever parks the front
  // drains it and everything contiguous above it, so a run that did not fail
  // has nothing left pending. When cooperatively aborted, incomplete chunks are
  // never parked and higher-indexed completed chunks still in `pending` are
  // discarded rather than merged out of order.
  if(shared.aborted)
  {
    shared.pending.clear();
  }
  else if(!shared.pending.empty())
  {
    throw std::logic_error(
        "Simulation::run: the reduction finished with completed chunks still "
        "unmerged - the ordered drain lost a chunk");
  }

  RunResult r;
  r.histories = shared.histories_done;
  r.histories_requested = n_histories;
  // Stopped short is the definition, rather than "a cancel was seen" or "an
  // abort was seen": a cancel or abort raised after the last chunk was already
  // claimed (or on a zero-history run) changes nothing if every history
  // finished, and reporting a complete run as cancelled would make
  // `histories == histories_requested` and `cancelled` disagree.
  r.cancelled = shared.histories_done < n_histories;
  r.chunk = opts.chunk;
  r.threads = workers;
  r.seconds = seconds;
  r.mean_source_energy = audit.source.mean();
  r.mean_deposited_energy = audit.deposited.mean();
  r.mean_escaped_energy = audit.escaped.mean();
  r.mean_q_released = audit.q_released.mean();

  // THE FINAL CALLBACK IS THE ONE THING PINNED ABOUT THE CADENCE (G2-O7):
  // made after every worker has joined - so still never concurrently with a
  // merge or with itself - unthrottled, and carrying exactly the RunResult's
  // numbers, which is why it is handed `r.seconds` rather than left to read
  // the clock again. A run that threw makes none: it has no results to report,
  // and it never reaches here.
  {
    std::unique_lock<std::mutex> lock(shared.mu);
    observe(lock, r.seconds);
  }
  return r;
}

} // namespace nse::sim
