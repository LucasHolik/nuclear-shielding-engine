#pragma once

// ElectronProcessManager (seam; Phase 7 E2) — the electron-side sibling of
// ProcessManager (D-E2-3). It owns the registry of hard ElectronProcesses and
// the per-event selection. Electrons run ANALOG at E2, so unlike the photon
// manager there is no Sigma_absorption / Sigma_scatter split — a hard event
// is neither a "scatter" nor an "absorb" in the implicit-capture sense. The
// interface is therefore just: total hard cross section (the loop's free-path
// competitor) and a proportional select() at the event.
//
// Selection and summation run once per HARD EVENT (rare), not per flight
// step, so a virtual macro_xs read per registered process is fine (U4). The
// per-step total the loop needs is read straight from the flat Material
// tables via sigma_hard_total.

#include "nse/data/material.hpp"
#include "nse/physics/electron_process.hpp"
#include "nse/random/rng.hpp"

#include <memory>
#include <vector>

namespace nse::physics
{

class ElectronProcessManager
{
public:
  void add(std::unique_ptr<ElectronProcess> process)
  {
    processes_.push_back(std::move(process));
  }
  std::size_t size() const { return processes_.size(); }
  const std::vector<std::unique_ptr<ElectronProcess>> &processes() const
  {
    return processes_;
  }

  // Total macroscopic hard cross section [1/cm] (sum over the processes
  // that apply to `type` — Phase 7 E5: in-flight annihilation is
  // positron-only) — the per-step free-path competitor the ElectronLoop
  // samples d_hard from.
  double sigma_hard_total(const data::Material &mat, double energy,
                          transport::ParticleType type) const;

  // Select a hard process proportional to its macroscopic xs among those
  // applying to `type`; nullptr only if the total is zero (no hard event
  // possible). The `sigma_total` overload reuses a total the loop already
  // has from sigma_hard_total.
  const ElectronProcess *select(const data::Material &mat, double energy,
                                transport::ParticleType type,
                                random::Rng &rng) const;
  const ElectronProcess *select(const data::Material &mat, double energy,
                                transport::ParticleType type,
                                double sigma_total, random::Rng &rng) const;

private:
  std::vector<std::unique_ptr<ElectronProcess>> processes_;
};

// The standard E2 hard-event set: hard ionisation (delta rays + relaxation
// cascade) and hard bremsstrahlung. `relaxation` supplies the binding
// energies and the vacancy cascade the hard-ionisation event feeds and MUST
// outlive the manager (and match the Material's bind_electron relaxation).
// `production_cutoff` (MeV) bounds the cascade, mirroring the photoelectric
// factory. `in_flight_annihilation` (Phase 7 E5, D-E5-3; the Phase 6
// ctor-switch idiom) additionally registers the positron-only
// AnnihilationProcess; the default OFF adds nothing to sigma_hard_total and
// draws no RNG, so every E2-E4 stream is bit-for-bit (U6).
ElectronProcessManager
make_electron_processes(const data::RelaxationData *relaxation,
                        double production_cutoff = 1e-3,
                        bool in_flight_annihilation = false);

} // namespace nse::physics
