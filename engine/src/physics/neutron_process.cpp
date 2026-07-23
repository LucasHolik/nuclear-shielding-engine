#include "nse/physics/neutron_process.hpp"

#include "nse/physics/neutron_kinematics.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace nse::physics
{

NeutronProcess::~NeutronProcess() = default;

namespace
{

using NeutronPhotonView = data::Material::NeutronPhotonView;
using NeutronScatterView = data::Material::NeutronScatterView;

// The N4-D2 dE booking with the free-gas / thermal ceiling clamp, shared by the
// free-gas elastic and the thermal-inelastic samplers. Given the incident
// energy, the raw outgoing energy, and the material window ceiling, return the
// {local deposit, q_released, clamped outgoing energy} that closes the ledger
//   deposited + survivor == E_in + q_released
// exactly: downscatter deposits the recoil (q = 0), upscatter books the bath
// energy as q_released (deposit 0), and an above-ceiling outgoing energy is
// clamped with the excess deposited (counted, expected zero).
struct ThermalBooking
{
  double deposit;
  double q_released;
  double e_out;
};
ThermalBooking thermal_booking(double e_in, double e_out_raw, double e_max)
{
  const double q_released = e_out_raw > e_in ? e_out_raw - e_in : 0.0;
  const double e_out = e_out_raw > e_max ? e_max : e_out_raw;
  double deposit = e_in + q_released - e_out;
  if(deposit < 0.0)
    deposit = 0.0;
  return {deposit, q_released, e_out};
}

// Push one isotropic-lab neutron-born photon that inherits the parent's weight,
// position and history (the data stores no photon angular distributions —
// data_format 2.14; the Phase 6/7 intrinsic-angles edge_cases entry extends to
// cover this).
void push_photon(const transport::Particle &parent, double energy,
                 random::Rng &rng, transport::ParticleStack &out)
{
  transport::Particle g = parent;
  g.type = transport::ParticleType::photon;
  g.alive = true;
  g.collided = true; // keeps the uncollided tally honest
  g.energy = energy;
  g.direction = rng.isotropic_direction();
  out.push(g);
}

// Spend `budget` on de-excitation / capture gammas from the resolved photon
// source (N3-D2), the D10 residual-closure rule: walk the products in directory
// order (N3-D6), draw count = floor(Y) + Bernoulli(frac(Y)) per product, and
// per photon take its energy (continuous sample / primary-shifted line / plain
// line); a photon in [cutoff, remaining budget] is emitted (isotropic lab),
// else its energy stays in the local deposit. Returns the total emitted energy;
// the caller deposits `budget - emitted` plus any non-budget locals. With
// photons off, nothing is emitted and the whole budget deposits (no RNG drawn).
double emit_photons(const NeutronPhotonView &pv, double e_in, double budget,
                    double cutoff, bool photons_on,
                    const transport::Particle &parent, random::Rng &rng,
                    transport::ParticleStack &out)
{
  if(!photons_on || budget <= 0.0 ||
     pv.mode == data::neutron::NeutronPhotonMode::none)
    return 0.0;

  double emitted = 0.0;
  if(pv.mode == data::neutron::NeutronPhotonMode::level_fallback)
  {
    // One gamma of the level energy, isotropic (counted + documented).
    const double e = pv.level_energy;
    if(e >= cutoff && emitted + e <= budget)
    {
      push_photon(parent, e, rng, out);
      emitted += e;
    }
    return emitted;
  }

  const data::NeutronPhotonProduction &prod = *pv.production;
  const double primary_shift = pv.awr / (pv.awr + 1.0) * e_in;
  for(std::size_t p = 0; p < prod.products(); ++p)
  {
    const double y = prod.yield(p, e_in);
    if(!(y > 0.0))
      continue;
    int count = static_cast<int>(std::floor(y));
    const double frac = y - std::floor(y);
    if(frac > 0.0 && rng.next_double() < frac)
      ++count;
    for(int k = 0; k < count; ++k)
    {
      double e;
      if(prod.is_continuous(p))
        e = prod.continuous_spectrum().sample(e_in, rng);
      else if(prod.is_primary(p))
        e = prod.line_energy(p) + primary_shift;
      else
        e = prod.line_energy(p);
      // The D10 rule: a photon that would overdraw the budget (or falls below
      // the production cutoff) is not emitted; its energy deposits. The
      // per-event bias this introduces closes in the mean (V-N3a).
      if(e >= cutoff && emitted + e <= budget)
      {
        push_photon(parent, e, rng, out);
        emitted += e;
      }
    }
  }
  return emitted;
}

} // namespace

NeutronSampleResult ElasticScatterProcess::sample(
    transport::Particle &p, const data::Material &mat, std::size_t nuclide,
    const data::Material::NeutronChannelView & /*ch*/, random::Rng &rng,
    transport::ParticleStack & /*secondaries*/) const
{
  const double e_in = p.energy;
  const double A = mat.neutron_nuclide_awr(nuclide);

  // Applicability (N4-D2/D6): free-gas below E < threshold_kT * kT, and at ALL
  // energies for H1 (ZA 1001 - the MCNP convention; the roster carries ZA,
  // nothing is hard-coded). This decision draws NO RNG, so with free_gas off
  // the static branch below is bit-for-bit with N3.
  const bool use_free_gas =
      free_gas_ &&
      (mat.neutron_nuclide_za(nuclide) == data::neutron::thermal_bound_za ||
       e_in < free_gas_threshold_kT_ * mat.neutron_kT());

  if(!use_free_gas)
  {
    // Static target (the N2/N3 path, unchanged). Draw order (N2-D7): channel
    // selection already happened; now mu_CM, then the azimuth.
    const double mu_cm = mat.sample_neutron_elastic_mu(nuclide, e_in, rng);
    const double e_out = neutron_elastic_energy_out(e_in, A, mu_cm);
    const double mu_lab = neutron_elastic_mu_lab(A, mu_cm);
    const double phi = 2.0 * std::numbers::pi * rng.next_double();
    p.direction = neutron_elastic_scatter_direction(p.direction, mu_lab, phi);
    p.energy = e_out;
    // The recoil nucleus stops locally (micron range): its kinetic energy is
    // deposited as kerma. Elastic conserves energy exactly, q_released = 0.
    const double recoil = e_in - e_out;
    return {recoil > 0.0 ? recoil : 0.0, 0.0, true};
  }

  // Free-gas branch. Draw order (N4-D7): target-speed rejection loop + target
  // cosine, target azimuth, mu_CM at E_rel, scatter azimuth.
  const double kT = mat.neutron_kT();
  const FreeGasTarget target = sample_free_gas_target(e_in, A, kT, rng);
  const double phi_t = 2.0 * std::numbers::pi * rng.next_double();
  const double e_rel = free_gas_relative_energy(e_in, A, kT, target);
  const double mu_cm = mat.sample_neutron_elastic_mu(nuclide, e_rel, rng);
  const double phi = 2.0 * std::numbers::pi * rng.next_double();
  const FreeGasOutgoing out =
      free_gas_elastic_outgoing(p.direction, e_in, A, kT, target, phi_t, mu_cm,
                                phi);

  // Ledger (N4-D2, made concrete): dE = E_out - E_in. Downscatter deposits the
  // recoil (q_released = 0); upscatter draws dE from the thermal bath and books
  // it as q_released (deposited = 0), so deposited + survivor == E_in +
  // q_released exactly. A free-gas E_out above the material window ceiling
  // (Maxwellian-tail-impossible in practice) is clamped, the excess deposited
  // (counted, expected zero - edge_cases entry).
  const ThermalBooking b =
      thermal_booking(e_in, out.energy, mat.neutron_e_max());
  p.direction = out.direction;
  p.energy = b.e_out;
  return {b.deposit, b.q_released, true};
}

NeutronSampleResult AbsorptionProcess::sample(
    transport::Particle &p, const data::Material &mat, std::size_t nuclide,
    const data::Material::NeutronChannelView &ch, random::Rng &rng,
    transport::ParticleStack &secondaries) const
{
  const double e_in = p.energy;
  const double q = ch.q;

  // The staged inelastic mapping (N2-D4), used only in the N2-equivalence
  // configuration where no InelasticProcess is registered: kill and deposit
  // E_n + Q locally with no gammas (the reaction threshold guarantees
  // E_n + Q > 0). q_released = Q.
  if(ch.cls == data::neutron::NeutronChannelClass::inelastic)
    return {e_in + q, q, false};

  // Absorption: q_released = Q; the per-collision budget E_avail = E_n + Q is
  // spent on gammas from the resolved source, the remainder (charged products
  // + recoil + unemitted photons) deposits (the D8 kerma logic + D10 rule).
  const double budget = e_in + q;
  const NeutronPhotonView pv = mat.neutron_photon_source(nuclide, ch.channel);
  const double emitted =
      emit_photons(pv, e_in, budget, production_cutoff_, photon_production_, p,
                   rng, secondaries);
  const double deposit = budget - emitted;
  return {deposit > 0.0 ? deposit : 0.0, q, false};
}

NeutronSampleResult InelasticProcess::sample(
    transport::Particle &p, const data::Material &mat, std::size_t nuclide,
    const data::Material::NeutronChannelView &ch, random::Rng &rng,
    transport::ParticleStack &secondaries) const
{
  const double e_in = p.energy;
  const double A = mat.neutron_nuclide_awr(nuclide);
  const std::size_t c = ch.channel;

  // Select the outgoing-neutron law slot: single-slot is slot 0; a multi-law
  // reaction picks proportional to the applicability weights (N3-D2).
  const std::size_t n_slots = mat.neutron_scatter_slot_count(nuclide, c);
  std::size_t slot = 0;
  if(n_slots > 1)
  {
    double total = 0.0;
    for(std::size_t s = 0; s < n_slots; ++s)
      total += std::max(0.0, mat.neutron_scatter_applicability(nuclide, c, s, e_in));
    const double target = rng.next_double() * total;
    double acc = 0.0;
    for(std::size_t s = 0; s < n_slots; ++s)
    {
      acc += std::max(0.0, mat.neutron_scatter_applicability(nuclide, c, s, e_in));
      if(acc >= target)
      {
        slot = s;
        break;
      }
    }
  }
  const NeutronScatterView law = mat.neutron_scatter_slot(nuclide, c, slot);

  // Sample the outgoing (energy, lab cosine). A level uses two-body kinematics
  // from Q; a continuum samples its stored law and boosts CM->lab where flagged.
  double e_out = 0.0, mu_lab = 0.0;
  if(law.kind == data::neutron::NeutronScatterLawKind::level)
  {
    const double mu_cm = law.angular ? law.angular->sample_mu(e_in, rng)
                                     : 2.0 * rng.next_double() - 1.0;
    const NeutronOutgoing o = neutron_level_outgoing(e_in, A, law.q, mu_cm);
    e_out = o.energy;
    mu_lab = o.mu_lab;
  }
  else
  {
    double e_raw = 0.0, mu_raw = 0.0;
    if(law.kind == data::neutron::NeutronScatterLawKind::kalbach)
    {
      const data::KalbachSampler::Sample s = law.kalbach->sample(e_in, rng);
      e_raw = s.e_out;
      mu_raw = s.mu;
    }
    else if(law.kind == data::neutron::NeutronScatterLawKind::tabulated_ae)
    {
      const data::TabulatedAESampler::Sample s =
          law.tabulated_ae->sample(e_in, rng);
      e_raw = s.e_out;
      mu_raw = s.mu;
    }
    else if(law.kind == data::neutron::NeutronScatterLawKind::spectrum)
    {
      e_raw = law.spectrum->sample(e_in, rng);
      mu_raw = law.angular ? law.angular->sample_mu(e_in, rng)
                           : 2.0 * rng.next_double() - 1.0;
    }
    else // evaporation
    {
      const double theta = law.evaporation->y(e_in);
      const double u = law.evaporation->has_scalar() ? law.evaporation->scalar()
                                                      : 0.0;
      e_raw = sample_evaporation_energy(theta, u, e_in, rng);
      mu_raw = law.angular ? law.angular->sample_mu(e_in, rng)
                           : 2.0 * rng.next_double() - 1.0;
    }
    if(law.frame_cm)
    {
      const NeutronOutgoing o = neutron_cm_to_lab(e_in, A, e_raw, mu_raw);
      e_out = o.energy;
      mu_lab = o.mu_lab;
    }
    else
    {
      e_out = e_raw;
      mu_lab = std::clamp(mu_raw, -1.0, 1.0);
    }
    // Evaluated AVERAGE spectra can place E_out above E_in (a distribution-tail
    // artifact); clamp (counted, edge_cases). The budget rule keeps the ledger
    // exact regardless.
    if(e_out > e_in)
      e_out = e_in;
  }
  if(e_out < 0.0)
    e_out = 0.0;

  // The de-excitation budget: a level returns exactly E_level = -Q; a continuum
  // makes E_in - E_out available (recoil + de-excitation). Gammas spend it,
  // the remainder deposits. NET q_released = 0.
  const double budget = e_in - e_out;
  const NeutronPhotonView pv = mat.neutron_photon_source(nuclide, c);
  const double emitted =
      emit_photons(pv, e_in, budget, production_cutoff_, photon_production_, p,
                   rng, secondaries);
  const double deposit = budget - emitted;

  const double phi = 2.0 * std::numbers::pi * rng.next_double();
  p.direction = neutron_elastic_scatter_direction(p.direction, mu_lab, phi);
  p.energy = e_out;
  return {deposit > 0.0 ? deposit : 0.0, 0.0, true};
}

NeutronSampleResult ThermalScatterProcess::sample(
    transport::Particle &p, const data::Material &mat, std::size_t /*nuclide*/,
    const data::Material::NeutronChannelView &ch, random::Rng &rng,
    transport::ParticleStack & /*secondaries*/) const
{
  const double e_in = p.energy;

  if(ch.cls == data::neutron::NeutronChannelClass::thermal_elastic)
  {
    // Incoherent-elastic: E_out = E_in exactly (no energy transfer to the bound
    // lattice), mu from the closed-form inverse CDF of exp(-2 E W (1 - mu)):
    //   mu = 1 + ln(u (1 - e^{-4EW}) + e^{-4EW}) / (2 E W).
    // Draw order (N4-D7): one mu draw, then the azimuth. W -> 0 recovers the
    // isotropic limit; mu is clamped against rounding at the corners.
    const double W = mat.neutron_thermal_debye_waller();
    const double a = 2.0 * e_in * W;
    double mu;
    if(a <= 0.0)
      mu = 2.0 * rng.next_double() - 1.0; // isotropic when W -> 0
    else
    {
      const double e2a = std::exp(-2.0 * a);
      const double u = rng.next_double();
      mu = 1.0 + std::log(u * (1.0 - e2a) + e2a) / a;
      mu = std::clamp(mu, -1.0, 1.0);
    }
    const double phi = 2.0 * std::numbers::pi * rng.next_double();
    p.direction = neutron_elastic_scatter_direction(p.direction, mu, phi);
    // p.energy unchanged; deposited = 0, q_released = 0.
    return {0.0, 0.0, true};
  }

  // thermal_inelastic: (E_out, mu) from the bound lab-frame TabulatedAESampler.
  // Draw order (N4-D7): the sampler's draws (incident bracket, E_out inverse-
  // CDF, mu law), then the azimuth. Booking per the N4-D2 dE rule.
  const data::TabulatedAESampler &law = mat.neutron_thermal_inelastic_law();
  const data::TabulatedAESampler::Sample s = law.sample(e_in, rng);
  const double phi = 2.0 * std::numbers::pi * rng.next_double();
  p.direction = neutron_elastic_scatter_direction(p.direction, s.mu, phi);
  const ThermalBooking b = thermal_booking(e_in, s.e_out, mat.neutron_e_max());
  p.energy = b.e_out;
  return {b.deposit, b.q_released, true};
}

NeutronSampleResult ResidualAbsorptionProcess::sample(
    transport::Particle &p, const data::Material & /*mat*/,
    std::size_t /*nuclide*/, const data::Material::NeutronChannelView & /*ch*/,
    random::Rng & /*rng*/, transport::ParticleStack & /*secondaries*/) const
{
  // The D8 lump: kill, deposit E_n, Q booked exactly 0.
  return {p.energy, 0.0, false};
}

} // namespace nse::physics
