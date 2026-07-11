#include "nse/sim/simulation.hpp"

#include "nse/tally/moment_accumulator.hpp"

#include <cassert>
#include <chrono>
#include <cmath>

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
}
} // namespace

RunResult Simulation::run(std::uint64_t n_histories) const
{
  transport::TransportLoop loop(nav_, pm_, cfg_, tallies_);
  transport::ParticleStack stack;

  tally::MomentAccumulator source_acc, deposited_acc, escaped_acc;

  const auto t0 = std::chrono::steady_clock::now();
  for(std::uint64_t k = 0; k < n_histories; ++k)
  {
    random::Rng rng(run_seed_, k);
    transport::Particle primary = source_.emit(rng, k);
    const double source_energy = primary.weight * primary.energy;

    transport::StepAudit hist;
    stack.clear();
    stack.push(primary);
    while(!stack.empty())
    {
      transport::Particle p = stack.pop();
      const transport::StepAudit a = loop.transport(p, rng, stack);
      hist.deposited += a.deposited;
      hist.escaped += a.escaped;
      hist.vr_delta += a.vr_delta;
    }

    commit_tallies(tallies_);
    source_acc.add(source_energy);
    deposited_acc.add(hist.deposited);
    escaped_acc.add(hist.escaped);

    // V4: the loop books every VR weight game (roulette kills/boosts,
    // stochastic split residuals) into vr_delta, so the per-history
    // balance source + vr_delta = deposited + escaped closes exactly in
    // EVERY mode — vr_delta is identically zero in analog / implicit
    // capture / integer-ratio splits. Assert it in Debug builds.
    const double residual =
        source_energy + hist.vr_delta - hist.deposited - hist.escaped;
    assert(std::abs(residual) <= 1e-9 * (source_energy + 1e-30) &&
           "per-history energy conservation violated");
    (void)residual;
  }
  const auto t1 = std::chrono::steady_clock::now();

  RunResult r;
  r.histories = n_histories;
  r.seconds = std::chrono::duration<double>(t1 - t0).count();
  r.mean_source_energy = source_acc.mean();
  r.mean_deposited_energy = deposited_acc.mean();
  r.mean_escaped_energy = escaped_acc.mean();
  return r;
}

} // namespace nse::sim
