#include "nse/sim/simulation.hpp"

#include "nse/core/constants.hpp"
#include "nse/tally/moment_accumulator.hpp"
#include "nse/transport/electron_loop.hpp"
#include "nse/transport/neutron_loop.hpp"

#include <cassert>
#include <chrono>
#include <cmath>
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
} // namespace

RunResult Simulation::run(std::uint64_t n_histories) const
{
  transport::TransportLoop loop(nav_, pm_, cfg_, tallies_);
  transport::ElectronLoop electron_loop(nav_, cfg_, tallies_, epm_);
  // The neutron loop exists only when a neutron process set is wired (the
  // third loop object, D11); a neutron primary without it is a hard error.
  std::optional<transport::NeutronLoop> neutron_loop;
  if(npm_ != nullptr)
    neutron_loop.emplace(nav_, *npm_, cfg_, tallies_);
  transport::ParticleStack stack;

  tally::MomentAccumulator source_acc, deposited_acc, escaped_acc, q_acc;

  const auto t0 = std::chrono::steady_clock::now();
  for(std::uint64_t k = 0; k < n_histories; ++k)
  {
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
          throw std::logic_error(
              "Simulation: neutron primary but no NeutronProcessManager wired");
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

    commit_tallies(tallies_);
    source_acc.add(source_energy);
    deposited_acc.add(hist.deposited);
    escaped_acc.add(hist.escaped);
    q_acc.add(hist.q_released);

    // V4: the loop books every VR weight game (roulette kills/boosts,
    // stochastic split residuals) into vr_delta and every nuclear reaction's
    // Q into q_released (Phase 8 N2, D10), so the grown per-history balance
    //   source + vr_delta + q_released = deposited + escaped
    // closes exactly in EVERY mode — both deltas are identically zero for
    // photon/electron analog transport. Assert it in Debug builds. The
    // tolerance scales with the total energy in play (source plus whatever
    // the Q ledger injected), since a capture can deposit several MeV of S_n
    // on top of a sub-eV neutron.
    const double residual = source_energy + hist.vr_delta + hist.q_released -
                            hist.deposited - hist.escaped;
    const double scale =
        source_energy + std::abs(hist.q_released) + 1e-30;
    assert(std::abs(residual) <= 1e-9 * scale &&
           "per-history energy conservation violated");
    (void)residual;
    (void)scale;
  }
  const auto t1 = std::chrono::steady_clock::now();

  RunResult r;
  r.histories = n_histories;
  r.seconds = std::chrono::duration<double>(t1 - t0).count();
  r.mean_source_energy = source_acc.mean();
  r.mean_deposited_energy = deposited_acc.mean();
  r.mean_escaped_energy = escaped_acc.mean();
  r.mean_q_released = q_acc.mean();
  return r;
}

} // namespace nse::sim
