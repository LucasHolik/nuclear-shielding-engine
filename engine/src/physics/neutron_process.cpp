#include "nse/physics/neutron_process.hpp"

#include "nse/physics/neutron_kinematics.hpp"

#include <numbers>

namespace nse::physics
{

NeutronProcess::~NeutronProcess() = default;

NeutronSampleResult ElasticScatterProcess::sample(
    transport::Particle &p, const data::Material &mat, std::size_t nuclide,
    const data::Material::NeutronChannelView & /*ch*/, random::Rng &rng,
    transport::ParticleStack & /*secondaries*/) const
{
  const double e_in = p.energy;
  const double A = mat.neutron_nuclide_awr(nuclide);
  // Draw order (N2-D7): channel selection already happened; now mu_CM, then
  // the azimuth. Static target (free-gas motion is N4).
  const double mu_cm = mat.sample_neutron_elastic_mu(nuclide, e_in, rng);
  const double e_out = neutron_elastic_energy_out(e_in, A, mu_cm);
  const double mu_lab = neutron_elastic_mu_lab(A, mu_cm);
  const double phi = 2.0 * std::numbers::pi * rng.next_double();
  p.direction = neutron_elastic_scatter_direction(p.direction, mu_lab, phi);
  p.energy = e_out;
  // The recoil nucleus stops locally (micron range): its kinetic energy is
  // deposited as kerma. Elastic conserves energy exactly, so q_released = 0.
  const double recoil = e_in - e_out;
  return {recoil > 0.0 ? recoil : 0.0, 0.0, true};
}

NeutronSampleResult AbsorptionProcess::sample(
    transport::Particle &p, const data::Material & /*mat*/,
    std::size_t /*nuclide*/, const data::Material::NeutronChannelView &ch,
    random::Rng & /*rng*/, transport::ParticleStack & /*secondaries*/) const
{
  // v1 (N2): absorb only. Kill the neutron and deposit E_n + Q locally; book
  // q_released = Q (capture: +S_n; discrete level: -E_level, where the
  // reaction threshold guarantees E_n + Q > 0). The gamma emission is N3's,
  // behind the constructor switch.
  const double deposit = p.energy + ch.q;
  return {deposit, ch.q, false};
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
