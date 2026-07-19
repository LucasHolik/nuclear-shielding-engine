#pragma once

// ElectronProcess (seam; Phase 7 E2, D-E2-3) — the narrow electron-side
// sibling of the photon Process. The Class II hard events (delta rays,
// bremsstrahlung) read threshold-dependent, bind-time hard cross sections
// from the Material and produce charged / photon secondaries — a different
// data contract from the photon Process (kind() -> PhotonProcess,
// mat.sigma_macro(PhotonProcess)). Rather than contort the photon hot path's
// seam (U1) or over-abstract before a third particle exists, E2 adds this
// minimal parallel family; unifying the two is deferred to Phase 8's neutrons
// (the same "don't build the interface until the third implementation"
// judgment the driver applied to its two transport loops).
//
// The Liskov contract mirrors the photon side and is policed by the same V4
// audit: sample() removes exactly (returned local deposit + pushed secondary
// energies) from the primary — every MeV is booked. Electrons run ANALOG at
// E2, so there is no scatter/absorb split (a hard event is neither): the
// manager is a flat proportional selection over macro_xs.

#include "nse/data/material.hpp"
#include "nse/data/relaxation_data.hpp"
#include "nse/random/rng.hpp"
#include "nse/transport/particle.hpp"
#include "nse/transport/particle_stack.hpp"

#include <vector>

namespace nse::physics
{

class ElectronProcess
{
public:
  virtual ~ElectronProcess();

  // Does this event apply to particles of `type`? Default: every charged
  // species the ElectronLoop transports (the E2-E4 processes ride the U7
  // electron-data interim for positrons). Phase 7 E5 (D-E5-3) adds the one
  // override: in-flight annihilation is positron-only. Consulted by the
  // manager's summation/selection, never per flight step beyond the flat
  // sigma_hard_total pass.
  virtual bool applies(transport::ParticleType /*type*/) const { return true; }

  // Macroscopic hard cross section of this event in `mat` at energy E
  // (1/cm); a flat Material lookup, so selection needs no per-process code.
  virtual double macro_xs(const data::Material &mat, double energy) const = 0;

  // Sample one hard event on `p` in `mat`: mutate `p` (energy, and the
  // secondary's direction per D-E2-5 — the primary itself is undeflected
  // until E3), push secondaries, and return the energy deposited LOCALLY
  // (unweighted; the loop applies the particle weight). The identity
  //   primary energy loss == local deposit + sum(pushed secondary energies)
  // holds exactly, which is what closes V4.
  virtual double sample(transport::Particle &p, const data::Material &mat,
                        random::Rng &rng,
                        transport::ParticleStack &secondaries) const = 0;
};

// Hard inelastic (delta-ray) production. The struck (element, subshell) is
// sampled proportional to the above-threshold ionisation shares; the delta
// energy W (> w_cut) comes from that subshell's recoil spectrum; a delta
// ELECTRON of energy W is pushed along the Moller recoil direction; the
// primary loses W + B_subshell; the binding B feeds the EXISTING Phase 6
// relaxation cascade (fluorescence photons pushed, Auger / sub-cutoff local),
// so electron-impact vacancies close the photon<->electron loop (U2).
// Requires RelaxationData (the binding energies and the cascade); it must
// outlive this process.
class HardIonisationProcess final : public ElectronProcess
{
public:
  explicit HardIonisationProcess(const data::RelaxationData *relaxation,
                                 double production_cutoff = 1e-3)
      : relaxation_(relaxation), production_cutoff_(production_cutoff)
  {}
  double macro_xs(const data::Material &mat, double energy) const override
  {
    return mat.electron_sigma_hard_ionisation(energy);
  }
  double sample(transport::Particle &p, const data::Material &mat,
                random::Rng &rng,
                transport::ParticleStack &secondaries) const override;

private:
  const data::RelaxationData *relaxation_;
  double production_cutoff_;
};

// Hard bremsstrahlung. The radiating element is sampled proportional to the
// above-threshold brems shares; a PHOTON of energy k (> k_cut) is pushed
// along the (undeflected) electron direction (D-E2-5); the primary loses k;
// nothing deposits locally (radiative loss is carried away). U2's
// electron -> photon coupling.
class HardBremsProcess final : public ElectronProcess
{
public:
  HardBremsProcess() = default;
  double macro_xs(const data::Material &mat, double energy) const override
  {
    return mat.electron_sigma_hard_bremsstrahlung(energy);
  }
  double sample(transport::Particle &p, const data::Material &mat,
                random::Rng &rng,
                transport::ParticleStack &secondaries) const override;
};

// Hard elastic scattering (Phase 7 E4, mixed / class-II elastic): the rare
// large-angle single Coulomb scatters (mu < MsConfig::mu_cut) resolved as
// discrete events, while the soft cone stays condensed in the GS sampler —
// the elastic mirror of the E2 energy-loss split. The struck element is
// sampled proportional to its hard elastic share; the deflection cosine
// comes from that element's angular law restricted below mu_cut; the primary
// is rotated in place. No energy moves: no secondaries, zero local deposit
// (nuclear recoil is neglected, docs/edge_cases.txt), so V4 is untouched by
// construction. macro_xs is 0 on materials without a mixed-elastic binding,
// making the process safe to register unconditionally.
class HardElasticProcess final : public ElectronProcess
{
public:
  HardElasticProcess() = default;
  double macro_xs(const data::Material &mat, double energy) const override
  {
    return mat.electron_sigma_hard_elastic(energy);
  }
  double sample(transport::Particle &p, const data::Material &mat,
                random::Rng &rng,
                transport::ParticleStack &secondaries) const override;
};

// Two-photon in-flight annihilation (Phase 7 E5, D-E5-3) — positron-only,
// the fourth process on the seam and the one that runs on a closed form
// (analytic Heitler; EEDL carries no annihilation data, the U7 family).
// The event samples the photon-energy split from the Heitler differential
// (closed-form CDF, inverted by bisection — per event, rare, U4 fine),
// pushes TWO photons whose lab energies sum to E_kin + 2 m_e c^2 with
// directions from two-body kinematics (non-collinear in flight), and kills
// the primary; zero local deposit. Audit convention (U3 extension): the
// pushed photons exceed the primary's kinetic loss by exactly the
// 2 m_e c^2 annihilation budget booked at emission — now spendable
// MID-flight. The at-rest terminate() annihilation cannot double-fire: the
// primary dies here, so the loop exits without terminate(). The target
// electron is free and at rest (binding, Doppler, one-/three-gamma
// channels neglected — D-E5-5, docs/edge_cases.txt).
class AnnihilationProcess final : public ElectronProcess
{
public:
  AnnihilationProcess() = default;
  bool applies(transport::ParticleType type) const override
  {
    return type == transport::ParticleType::positron;
  }
  double macro_xs(const data::Material &mat, double energy) const override
  {
    return mat.electron_sigma_annihilation(energy);
  }
  double sample(transport::Particle &p, const data::Material &mat,
                random::Rng &rng,
                transport::ParticleStack &secondaries) const override;
};

} // namespace nse::physics
