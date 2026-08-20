#include "nse/sim/simulation.hpp"

#include "nse/core/constants.hpp"
#include "nse/sim/chunk_partial.hpp"
#include "nse/tally/moment_accumulator.hpp"
#include "nse/transport/electron_loop.hpp"
#include "nse/transport/neutron_loop.hpp"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cmath>
#include <memory>
#include <optional>
#include <stdexcept>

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

// Chunks of `chunk` histories, the last one short. Written this way rather
// than as (n + chunk - 1) / chunk because that sum overflows for an n near the
// top of the range, and a run that asked for everything would get one chunk.
std::uint64_t chunk_count(std::uint64_t n, std::uint64_t chunk)
{
  return n / chunk + (n % chunk == 0 ? 0 : 1);
}
} // namespace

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

  // ONE PARTIAL, POOLED AND CLEARED rather than allocated per chunk: cloning
  // allocates the whole moment array, which is nothing at the cask's ~210
  // accumulators and is tens of megabytes at a mesh's (G2-O4). One is all a
  // single worker can hold; the pool grows to `workers + slack` when the
  // workers arrive (C5), and that is where back-pressure starts meaning
  // something. `n = 0` allocates none - a legal run with zero chunks.
  std::unique_ptr<ChunkPartial> partial;
  if(chunks > 0)
    partial = std::make_unique<ChunkPartial>(tallies_);

  AuditMoments audit;
  std::uint64_t histories_done = 0;
  std::uint64_t chunks_done = 0;
  bool cancel_seen = false;

  const auto t0 = std::chrono::steady_clock::now();
  auto last_observer = t0;

  const auto elapsed = [&t0] {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0)
        .count();
  };

  // --- the observer, throttled ---------------------------------------------
  const auto observe = [&](bool final_call) {
    if(opts.observer == nullptr)
      return;
    const auto now = std::chrono::steady_clock::now();
    if(!final_call && opts.observer_interval_seconds > 0.0 &&
       std::chrono::duration<double>(now - last_observer).count() <
           opts.observer_interval_seconds)
      return;
    last_observer = now;
    RunProgress p;
    p.histories_done = histories_done;
    p.histories_requested = n_histories;
    p.chunks_done = chunks_done;
    p.chunks_total = chunks;
    p.seconds = elapsed();
    p.cancelled = cancel_seen;
    opts.observer->on_progress(p, tallies_);
  };

  // --- one chunk's histories, into the partial's own tallies ---------------
  const auto transport_chunk = [&](ChunkPartial &into, std::uint64_t index,
                                   transport::ParticleStack &stack) {
    // The loops hold the partial's Tallies pointers, so they are built per
    // chunk (G2-O5: measured at C9, not assumed to be free).
    const transport::Tallies view = into.view();
    transport::TransportLoop loop(nav_, pm_, cfg_, view);
    transport::ElectronLoop electron_loop(nav_, cfg_, view, epm_);
    // The neutron loop exists only when a neutron process set is wired (the
    // third loop object, D11); a neutron primary without it is a hard error.
    std::optional<transport::NeutronLoop> neutron_loop;
    if(npm_ != nullptr)
      neutron_loop.emplace(nav_, *npm_, cfg_, view);

    const std::uint64_t first = index * opts.chunk;
    const std::uint64_t last = std::min(n_histories, first + opts.chunk);
    for(std::uint64_t k = first; k < last; ++k)
    {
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
    }
  };

  // --- the reduction -------------------------------------------------------
  //
  // Claim a chunk, transport it into the partial, fold the partial into the
  // master, clear it, take the next. THE FOLD ORDER IS THE POINT (G2-D3): the
  // master is the LEFT FOLD of the partial sequence in ascending chunk index,
  // and that sequence is a pure function of (N, chunk). At one thread the
  // claim order and the merge order are the same order; when workers arrive
  // (C5) execution order comes free of it and this fold does not move.
  transport::ParticleStack stack;
  for(std::uint64_t c = 0; c < chunks; ++c)
  {
    // Cancellation is polled BEFORE THE CLAIM and never inside a chunk
    // (G2-D8), so every claimed chunk runs to completion and merges and the
    // master is the left fold of a PREFIX. At one thread the prefix is
    // deterministic: a cancel raised from the observer runs at a merge and
    // therefore lands exactly between two claims.
    if(opts.cancel != nullptr && opts.cancel->load(std::memory_order_relaxed))
    {
      cancel_seen = true;
      break;
    }

    transport_chunk(*partial, c, stack);

    partial->merge_into(tallies_, audit);
    partial->clear();
    const std::uint64_t first = c * opts.chunk;
    histories_done += std::min(n_histories, first + opts.chunk) - first;
    ++chunks_done;
    observe(false);
  }

  RunResult r;
  r.histories = histories_done;
  r.histories_requested = n_histories;
  // Stopped short is the definition, rather than "a cancel was seen": a cancel
  // raised after the last chunk was already claimed changes nothing about the
  // run, and reporting a complete run as cancelled would make
  // `histories == histories_requested` and `cancelled` disagree.
  r.cancelled = histories_done < n_histories;
  r.chunk = opts.chunk;
  r.threads = 1;
  r.seconds = elapsed();
  r.mean_source_energy = audit.source.mean();
  r.mean_deposited_energy = audit.deposited.mean();
  r.mean_escaped_energy = audit.escaped.mean();
  r.mean_q_released = audit.q_released.mean();

  // THE FINAL CALLBACK IS THE ONE THING PINNED ABOUT THE CADENCE (G2-O7):
  // unthrottled, and carrying exactly the RunResult's numbers. A run that
  // threw makes none - it has no results to report, and it never reaches here.
  observe(true);
  return r;
}

} // namespace nse::sim
