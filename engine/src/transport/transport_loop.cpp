#include "nse/transport/transport_loop.hpp"

#include "transport/flight_loop.hpp"

#include <utility>

namespace nse::transport
{

namespace detail
{

// PhotonPhysics — the photon instantiation's policy (N2-D1). The flight-step
// total is the ProcessManager macro_xs sum (its sigma_total, identical
// summation to sigmas().total); termination is E < energy_cutoff; there is no
// per-material entry rule; the Q ledger is inert (photons touch no nuclei, so
// every CollisionOutcome.q_released is 0). Trivially copyable — it holds the
// manager by pointer and the one cutoff scalar.
struct PhotonPhysics
{
  const physics::ProcessManager *pm;
  double energy_cutoff;

  double flight_sigma_total(const data::Material &mat, double energy) const
  {
    return pm->sigma_total(mat, energy);
  }
  // Photons have no per-material data-window; the entry hook is a no-op, so
  // the photon flight step is bit-for-bit what it was before the extraction.
  bool terminate_on_entry(const data::Material & /*mat*/,
                          double /*energy*/) const
  {
    return false;
  }
  bool below_floor(const data::Material & /*mat*/, double energy) const
  {
    return energy < energy_cutoff;
  }
  // N5-D2: the photon instantiation scores the photon flux slot.
  tally::TrackLengthTally *species_flux_slot(const Tallies &t) const
  {
    return t.flux_photon;
  }
  // G3-D7, the same resolution one slot family over: this instantiation's
  // species MESH. Picked once at construction, so the scoring block gains one
  // null check and no ParticleType branch.
  tally::MeshTally *species_mesh_slot(const Tallies &t) const
  {
    return t.mesh_photon;
  }
  FlightSigmas collision_sigmas(const data::Material &mat, double energy) const
  {
    const physics::ProcessManager::Sigmas s = pm->sigmas(mat, energy);
    return {s.total, s.absorption, s.scatter};
  }
  // The three collision samplers wrap the manager's select + Process::sample
  // in the SAME order and with the SAME RNG draws as the pre-extraction loop,
  // so the photon streams are unchanged.
  CollisionOutcome sample_collision(Particle &p, const data::Material &mat,
                                    double energy, double sigma_total,
                                    random::Rng &rng,
                                    ParticleStack &secondaries) const
  {
    const physics::Process *proc =
        pm->select_collision(mat, energy, sigma_total, rng);
    const physics::SampleResult r = proc->sample(p, mat, rng, secondaries);
    return {r.energy_deposited, 0.0, r.survived};
  }
  CollisionOutcome sample_scatter(Particle &p, const data::Material &mat,
                                  double energy, double sigma_scatter,
                                  random::Rng &rng,
                                  ParticleStack &secondaries) const
  {
    const physics::Process *proc =
        pm->select_scatter(mat, energy, sigma_scatter, rng);
    const physics::SampleResult r = proc->sample(p, mat, rng, secondaries);
    return {r.energy_deposited, 0.0, r.survived};
  }
  CollisionOutcome sample_absorber(Particle &p, const data::Material &mat,
                                   double energy, double sigma_absorption,
                                   random::Rng &rng,
                                   ParticleStack &secondaries) const
  {
    const physics::Process *proc =
        pm->select_absorber(mat, energy, sigma_absorption, rng);
    const physics::SampleResult r = proc->sample(p, mat, rng, secondaries);
    return {r.energy_deposited, 0.0, r.survived};
  }
};

} // namespace detail

TransportLoop::TransportLoop(const geometry::Navigator &nav,
                             const physics::ProcessManager &pm, LoopConfig cfg,
                             Tallies tallies, Instrumentation instr)
    : impl_(std::make_unique<detail::FlightLoop<detail::PhotonPhysics>>(
          nav, detail::PhotonPhysics{&pm, cfg.energy_cutoff}, std::move(cfg),
          tallies, instr))
{}

TransportLoop::~TransportLoop() = default;

StepAudit TransportLoop::transport(Particle &p, random::Rng &rng,
                                   ParticleStack &secondaries) const
{
  return impl_->transport(p, rng, secondaries);
}

} // namespace nse::transport
