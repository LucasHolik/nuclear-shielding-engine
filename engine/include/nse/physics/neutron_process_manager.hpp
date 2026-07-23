#pragma once

// NeutronProcessManager (seam; Phase 8 N2, N2-D2/D3) — the neutron-side
// sibling of ProcessManager. Unlike the photon manager, a neutron's
// cross sections are per-NUCLIDE per-channel and live in the Material roster,
// so this manager does NOT sum process->macro_xs; it walks (nuclide x
// channel) at a collision and dispatches the selected channel to the
// registered NeutronProcess that handles its class.
//
// It exposes the same shape the shared flight loop consumes (via the
// NeutronPhysics policy):
//   * sigma_total  — the flat material union-grid lookup (the flight-step hot
//     path; D7): mat.neutron_sigma_total(E);
//   * sigmas       — the {total, absorption, scatter} split from ONE roster
//     walk (per collision, rare), with a Debug assert that the walked total
//     equals the flat Sigma_t to fp round-off (N2-D2);
//   * sample_collision / sample_scatter / sample_absorber — the joint
//     (nuclide, channel) draws, mirroring the photon manager's roles so the
//     shared loop's analog and implicit-capture blocks work unchanged (D12:
//     variance reduction carries to neutrons because the loop is the same).
//
// Selection and summation run once per collision (orders of magnitude rarer
// than flight steps), so the per-nuclide walk is inside budget.

#include "nse/data/material.hpp"
#include "nse/physics/neutron_process.hpp"
#include "nse/random/rng.hpp"

#include <memory>
#include <vector>

namespace nse::physics
{

class NeutronProcessManager
{
public:
  struct Sigmas
  {
    double total = 0.0;      // walked sum (== flat Sigma_t to round-off) [1/cm]
    double absorption = 0.0; // killing channels (capture / partials / residual)
    double scatter = 0.0;    // surviving channels (elastic; + inelastic in N3)
  };

  // Whether inelastic channels SURVIVE (are transported by InelasticProcess and
  // so sit on the scatter side of the implicit-capture split, N3-D5) or are
  // treated as terminal absorption (the N2 staged mapping). Set by the factory.
  explicit NeutronProcessManager(bool inelastic_survives = false)
      : inelastic_survives_(inelastic_survives)
  {
  }

  void add(std::unique_ptr<NeutronProcess> process)
  {
    processes_.push_back(std::move(process));
  }
  std::size_t size() const { return processes_.size(); }
  const std::vector<std::unique_ptr<NeutronProcess>> &processes() const
  {
    return processes_;
  }

  // Flight-step total [1/cm]: the flat material lookup (one binary search +
  // fma). This is the Policy's flight-step hook.
  double sigma_total(const data::Material &mat, double energy) const;

  // The {total, absorption, scatter} split from one roster walk. Debug-asserts
  // the walked total matches the flat Sigma_t (N2-D2).
  Sigmas sigmas(const data::Material &mat, double energy) const;

  // Analog collision: draw (nuclide, channel) proportional to N_i sigma_c(E)
  // among ALL channels, and sample it. `sigma_total` is the split total the
  // loop already computed (used as the draw's normalisation).
  NeutronSampleResult sample_collision(transport::Particle &p,
                                       const data::Material &mat, double energy,
                                       double sigma_total, random::Rng &rng,
                                       transport::ParticleStack &secondaries)
      const;
  // Implicit capture: draw among SCATTER (elastic) channels / among
  // ABSORPTION (non-elastic) channels, and sample. The `sigma_*` argument is
  // the loop's already-computed partial total.
  NeutronSampleResult sample_scatter(transport::Particle &p,
                                     const data::Material &mat, double energy,
                                     double sigma_scatter, random::Rng &rng,
                                     transport::ParticleStack &secondaries)
      const;
  NeutronSampleResult sample_absorber(transport::Particle &p,
                                      const data::Material &mat, double energy,
                                      double sigma_absorption, random::Rng &rng,
                                      transport::ParticleStack &secondaries)
      const;

private:
  // The registered process handling class `cls` (first match). Throws
  // std::logic_error if none is registered (a construction error).
  const NeutronProcess *handler(data::neutron::NeutronChannelClass cls) const;

  // Shared roster walk: draw a channel whose class satisfies `include` with
  // cumulative weight `target`, dispatch it, and return the outcome. Returns
  // a zero-deposit dead outcome only on the impossible empty-roster path.
  template <class Include>
  NeutronSampleResult sample_walk(transport::Particle &p,
                                  const data::Material &mat, double energy,
                                  double sigma_partial, Include include,
                                  random::Rng &rng,
                                  transport::ParticleStack &secondaries) const;

  // A surviving channel (elastic, or inelastic when transported) sits on the
  // scatter side of the split; everything else is absorption.
  bool is_scatter(data::neutron::NeutronChannelClass cls) const
  {
    return cls == data::neutron::NeutronChannelClass::elastic ||
           cls == data::neutron::NeutronChannelClass::thermal_inelastic ||
           cls == data::neutron::NeutronChannelClass::thermal_elastic ||
           (inelastic_survives_ &&
            cls == data::neutron::NeutronChannelClass::inelastic);
  }

  bool inelastic_survives_ = false;
  std::vector<std::unique_ptr<NeutronProcess>> processes_;
};

// Options selecting the neutron physics (N3-D5). The defaults are the FULL N3
// physics: neutron-born photons ride the shared stack and inelastic scatters
// transport. The phase preamble's default-off rule is satisfied at the binding
// level (photon/electron runs never construct a neutron manager).
struct NeutronPhysicsOptions
{
  bool photon_production = true;   // emit de-excitation / capture gammas
  bool inelastic_transport = true; // transport inelastic (else N2 local absorb)
  double production_cutoff = 1e-3; // MeV; sampled gammas below it deposit
  // Free-gas thermal target motion (N4-D2/D6): below E < threshold_kT * kT
  // (and at ALL energies for H1) an elastic collision samples the target's
  // Maxwellian motion; static above (drawing no RNG - bit-for-bit with N3).
  // off = N3 static targets. S(alpha,beta) has no switch here: it is a
  // BINDING-level choice (declare the law or not), because the replacement
  // changes Sigma_t and free paths, not just collision sampling.
  bool free_gas = true;
  double free_gas_threshold_kT = 400.0;
};

// The neutron process set for the given options. Registration only — no loop
// knowledge (the make_electron_processes idiom). With both switches off it is
// the N2 process set bit-for-bit (V-N3e); the switches draw no new RNG when off
// (the "draw nothing when the channel is closed" convention).
NeutronProcessManager
make_neutron_processes(const NeutronPhysicsOptions &options = {});

} // namespace nse::physics
