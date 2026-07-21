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
    double absorption = 0.0; // non-elastic channels (capture/inelastic/residual)
    double scatter = 0.0;    // elastic only (at N2)
  };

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

  std::vector<std::unique_ptr<NeutronProcess>> processes_;
};

// The standard N2 neutron process set: elastic scatter, absorption-with-photon
// (photons arrive in N3; here absorb-only, and it also serves the staged
// inelastic mapping, N2-D4), and the D8 residual lump. Registration only — no
// loop knowledge (the make_electron_processes idiom).
NeutronProcessManager make_neutron_processes();

} // namespace nse::physics
