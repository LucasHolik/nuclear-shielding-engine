#include "nse/transport/neutron_loop.hpp"

#include "nse/physics/neutron_process_manager.hpp"
#include "transport/flight_loop.hpp"

#include <stdexcept>
#include <string>
#include <utility>

namespace nse::transport
{

namespace detail
{

// NeutronPhysics — the neutron instantiation's policy (N2-D1). The flight step
// reads the flat material union-grid Sigma_t (one binary search + fma, the D7
// hot path); termination is the data-window floor (no E_cut, D11/N2-D6);
// collisions are the joint (nuclide, channel) draw with the Q ledger. Holds
// the manager by pointer (trivially copyable, like PhotonPhysics).
struct NeutronPhysics
{
  const physics::NeutronProcessManager *npm;

  double flight_sigma_total(const data::Material &mat, double energy) const
  {
    return npm->sigma_total(mat, energy);
  }
  // N2-D6: a neutron reaching a material whose window floor is above its
  // energy deposits locally and dies; one above the window ceiling is a
  // configuration error (the source lies outside the evaluated data window —
  // and static targets guarantee transport never up-scatters past it).
  bool terminate_on_entry(const data::Material &mat, double energy) const
  {
    if(energy > mat.neutron_e_max())
      throw std::invalid_argument(
          "NeutronLoop: neutron energy " + std::to_string(energy) +
          " MeV is above the material data-window ceiling " +
          std::to_string(mat.neutron_e_max()) + " MeV (source out of window)");
    return energy < mat.neutron_e_min();
  }
  bool below_floor(const data::Material &mat, double energy) const
  {
    return energy < mat.neutron_e_min();
  }
  // N5-D2: the neutron instantiation scores the neutron flux slot.
  tally::TrackLengthTally *species_flux_slot(const Tallies &t) const
  {
    return t.flux_neutron;
  }
  // G3-D7, the same resolution one slot family over: this instantiation's
  // species MESH. Picked once at construction, so the scoring block gains one
  // null check and no ParticleType branch.
  tally::MeshTally *species_mesh_slot(const Tallies &t) const
  {
    return t.mesh_neutron;
  }
  FlightSigmas collision_sigmas(const data::Material &mat, double energy) const
  {
    const physics::NeutronProcessManager::Sigmas s = npm->sigmas(mat, energy);
    return {s.total, s.absorption, s.scatter};
  }
  CollisionOutcome sample_collision(Particle &p, const data::Material &mat,
                                    double energy, double sigma_total,
                                    random::Rng &rng,
                                    ParticleStack &secondaries) const
  {
    const physics::NeutronSampleResult r =
        npm->sample_collision(p, mat, energy, sigma_total, rng, secondaries);
    return {r.energy_deposited, r.q_released, r.survived};
  }
  CollisionOutcome sample_scatter(Particle &p, const data::Material &mat,
                                  double energy, double sigma_scatter,
                                  random::Rng &rng,
                                  ParticleStack &secondaries) const
  {
    const physics::NeutronSampleResult r =
        npm->sample_scatter(p, mat, energy, sigma_scatter, rng, secondaries);
    return {r.energy_deposited, r.q_released, r.survived};
  }
  CollisionOutcome sample_absorber(Particle &p, const data::Material &mat,
                                   double energy, double sigma_absorption,
                                   random::Rng &rng,
                                   ParticleStack &secondaries) const
  {
    const physics::NeutronSampleResult r = npm->sample_absorber(
        p, mat, energy, sigma_absorption, rng, secondaries);
    return {r.energy_deposited, r.q_released, r.survived};
  }
};

} // namespace detail

NeutronLoop::NeutronLoop(const geometry::Navigator &nav,
                         const physics::NeutronProcessManager &npm,
                         LoopConfig cfg, Tallies tallies, Instrumentation instr)
    : impl_(std::make_unique<detail::FlightLoop<detail::NeutronPhysics>>(
          nav, detail::NeutronPhysics{&npm}, std::move(cfg), tallies, instr))
{}

NeutronLoop::~NeutronLoop() = default;

StepAudit NeutronLoop::transport(Particle &p, random::Rng &rng,
                                 ParticleStack &secondaries) const
{
  return impl_->transport(p, rng, secondaries);
}

} // namespace nse::transport
