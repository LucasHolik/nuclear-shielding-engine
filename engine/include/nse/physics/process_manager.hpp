#pragma once

// ProcessManager (seam) — the per-particle-type registry of Processes (plan
// section 2). It owns the Sigma_total / Sigma_absorption / Sigma_scatter
// split and the partial-xs selection at a collision. Everything is a sum over
// the registered processes, so:
//
//   * adding a process = add() one here; the transport loop is untouched
//     (Open/Closed);
//   * implicit capture reads Sigma_absorption / Sigma_scatter with no
//     per-process knowledge (data-driven variance reduction).
//
// Selection and summation run once per collision (not per flight step), so a
// virtual macro_xs read per registered process is acceptable.

#include "nse/data/material.hpp"
#include "nse/physics/process.hpp"
#include "nse/random/rng.hpp"

#include <memory>
#include <vector>

namespace nse::physics
{

class ProcessManager
{
public:
  struct Sigmas
  {
    double total = 0.0;      // sum over all processes [1/cm]
    double absorption = 0.0; // sum over absorbing processes
    double scatter = 0.0;    // sum over scattering processes
  };

  void add(std::unique_ptr<Process> process)
  {
    processes_.push_back(std::move(process));
  }
  std::size_t size() const { return processes_.size(); }
  const std::vector<std::unique_ptr<Process>> &processes() const
  {
    return processes_;
  }

  // Macroscopic cross sections in `mat` at energy E, split by kind.
  Sigmas sigmas(const data::Material &mat, double energy) const;

  // JUST the macroscopic total [1/cm] — the flight-step hot path needs only
  // this (the {absorption, scatter} split is consumed at collisions, orders
  // of magnitude rarer). Same registration-order summation as sigmas().total,
  // so a loop reading sigma_total() per flight step and sigmas() per collision
  // gets bit-for-bit-identical totals (N2-D1 move 1: narrow the flight step
  // without touching the fp arithmetic).
  double sigma_total(const data::Material &mat, double energy) const;

  // Select a collision process proportional to its macroscopic xs among ALL
  // processes (analog). Returns nullptr only if the total is zero. The
  // `sigma_total` overload avoids a redundant Sigma pass when the caller
  // (the hot loop) already has the total from sigmas().
  const Process *select_collision(const data::Material &mat, double energy,
                                  random::Rng &rng) const;
  const Process *select_collision(const data::Material &mat, double energy,
                                  double sigma_total, random::Rng &rng) const;

  // Select among SCATTERING processes proportional to their macroscopic xs
  // (implicit capture, after absorption weight is removed). Returns nullptr
  // if no scattering is possible (Sigma_scatter == 0). The `sigma_scatter`
  // overload reuses a total the caller already computed.
  const Process *select_scatter(const data::Material &mat, double energy,
                                random::Rng &rng) const;
  const Process *select_scatter(const data::Material &mat, double energy,
                                double sigma_scatter, random::Rng &rng) const;

  // Select among ABSORBING processes proportional to their macroscopic xs
  // (Phase 6 D5: implicit capture's expected-value absorption runs the
  // selected absorber on a phantom copy so absorption-born secondaries are
  // not swallowed). Symmetric to select_scatter; nullptr if no absorption
  // is possible (Sigma_absorption == 0).
  const Process *select_absorber(const data::Material &mat, double energy,
                                 random::Rng &rng) const;
  const Process *select_absorber(const data::Material &mat, double energy,
                                 double sigma_absorption,
                                 random::Rng &rng) const;

private:
  std::vector<std::unique_ptr<Process>> processes_;
};

// Factory for the standard Phase 4 photon process set: Compton, Rayleigh,
// photoelectric, and the two pair-production channels (nuclear + electron).
ProcessManager make_photon_processes();

// The same set with coherent (Rayleigh) omitted — the configuration the
// Beer-Lambert uncollided-beam validation runs in (Sigma_total ==
// Material's total-without-coherent; plan Step 5 / V2).
ProcessManager make_photon_processes_without_coherent();

// The Phase 6 full-cascade set: the same five processes with the
// photoelectric relaxation cascade (via `relaxation`, which must outlive
// the manager) and the annihilation-photon pair enabled.
// `production_cutoff` (MeV) bounds the cascade. Passing nullptr rebuilds
// the pure-kerma set EXACTLY — the A/B switch the cascade validation and
// the existing Phase 4/5 regressions rely on.
//
// `couple_charged` (Phase 7 E2, U2): flip the photon -> electron coupling ON
// — Compton recoils, photoelectrons and pair leptons stop depositing as
// kerma and become real particles for the ElectronLoop, and pair production
// stops emitting the creation-point annihilation photons (the transported
// positron annihilates at its end of path). Default false reproduces the
// kerma / Phase 6 behaviour bit-for-bit (the non-negotiable A/B and
// regression floor). Coupled runs pair this with a matching
// ElectronProcessManager and Materials bound at the run's thresholds.
ProcessManager make_photon_processes(const data::RelaxationData *relaxation,
                                     double production_cutoff = 1e-3,
                                     bool couple_charged = false);
ProcessManager
make_photon_processes_without_coherent(const data::RelaxationData *relaxation,
                                       double production_cutoff = 1e-3,
                                       bool couple_charged = false);

} // namespace nse::physics
