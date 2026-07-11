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
  // Roulette breaks the strict per-history balance, and so does an active
  // importance map (downward crossings roulette; non-integer ratios split
  // stochastically) — those balance in ensemble only.
  const bool strict = !cfg_.vr.roulette && !cfg_.vr.importances_active();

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
    }

    commit_tallies(tallies_);
    source_acc.add(source_energy);
    deposited_acc.add(hist.deposited);
    escaped_acc.add(hist.escaped);

    // V4: strict per-history balance holds exactly in analog / implicit
    // capture (deterministic weight cuts). Assert it in Debug builds.
    if(strict)
    {
      const double residual = source_energy - hist.deposited - hist.escaped;
      assert(std::abs(residual) <= 1e-9 * (source_energy + 1e-30) &&
             "per-history energy conservation violated");
      (void)residual;
    }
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
