#pragma once

// Process (seam; full SOLID) — the interface every photon interaction honours
// (plan sections 0, 2). One subclass per physics process; adding physics is a
// new subclass + a registration, and must NEVER touch the transport loop
// (Open/Closed). The Liskov contract, policed by the per-history
// energy-conservation audit (V4):
//
//   sample() conserves energy exactly (energy deposited locally + energy the
//   surviving photon carries away + energy of any pushed secondary == the
//   incident energy), returns a valid particle state, and reports whether the
//   incident photon survives (a scatter) or is absorbed.
//
// Virtual dispatch happens ONCE per collision here — the only indirection the
// inner loop pays (plan section 0). xs lookups and free-path sampling stay
// flat and non-virtual.

#include "nse/data/material.hpp"
#include "nse/data/photon_tables.hpp"
#include "nse/data/relaxation_data.hpp"
#include "nse/random/rng.hpp"
#include "nse/transport/particle.hpp"
#include "nse/transport/particle_stack.hpp"

namespace nse::physics
{

// The outcome of one collision (energies in MeV, unweighted — the loop
// applies the particle weight when it scores). `secondaries` are pushed onto
// the stack passed to sample(); Phase 4's kerma approximation pushes none.
struct SampleResult
{
  double energy_deposited; // deposited locally at the collision site
  bool survived;           // did the incident photon continue?
};

class Process
{
public:
  virtual ~Process();

  // Which Material cross-section table feeds this process' macroscopic xs.
  virtual data::PhotonProcess kind() const = 0;

  // Scattering (photon survives, redirected) vs absorbing (photon killed).
  // Drives the Sigma_scatter / Sigma_absorption split that implicit capture
  // reads — data-driven, so registering a process needs no loop edit.
  virtual bool is_scattering() const = 0;
  bool is_absorbing() const { return !is_scattering(); }

  // Macroscopic cross section of this process in `mat` at energy E (1/cm).
  // Non-virtual: every process reads it the same way, from its kind().
  double macro_xs(const data::Material &mat, double energy) const
  {
    return mat.sigma_macro(kind(), energy);
  }

  // Sample one collision of this process on `p` in `mat`. Updates `p` in
  // place (energy/direction for a scatter; caller kills it on absorption),
  // pushes any secondaries, and returns the deposited energy + survival.
  virtual SampleResult sample(transport::Particle &p, const data::Material &mat,
                              random::Rng &rng,
                              transport::ParticleStack &secondaries) const = 0;

protected:
  // Shared D3 helper: pick the struck element by walking the cumulative
  // per-element macroscopic shares of `kind()` (N_i * sigma_i(E)), the
  // independent-atom weighting the plan pins down (weight by Sigma-share,
  // not atom fraction). Returns the element's Z.
  int sample_struck_element(const data::Material &mat, double energy,
                            random::Rng &rng) const;
};

// Incoherent (Compton) scattering: Klein-Nishina angle with S(x,Z) binding
// suppression; the scattered photon survives with reduced energy and a new
// direction (this is what builds the buildup factor), the recoil-electron
// energy is deposited locally (kerma).
class ComptonProcess final : public Process
{
public:
  // `couple` (Phase 7 E2, U2): when true the recoil electron of energy E-E'
  // is pushed as a real electron along the Compton recoil direction instead
  // of depositing locally (kerma). Default false reproduces the Phase 4-6
  // kerma behaviour bit-for-bit — no electron pushed, no extra RNG drawn.
  explicit ComptonProcess(bool couple = false) : couple_(couple) {}
  data::PhotonProcess kind() const override
  {
    return data::PhotonProcess::incoherent;
  }
  bool is_scattering() const override { return true; }
  SampleResult sample(transport::Particle &p, const data::Material &mat,
                      random::Rng &rng,
                      transport::ParticleStack &secondaries) const override;

private:
  bool couple_ = false;
};

// Coherent (Rayleigh) scattering: F(x,Z)^2 * (1 + cos^2) angular shape. The
// photon changes direction only — no energy loss, no deposit.
class RayleighProcess final : public Process
{
public:
  data::PhotonProcess kind() const override
  {
    return data::PhotonProcess::coherent;
  }
  bool is_scattering() const override { return true; }
  SampleResult sample(transport::Particle &p, const data::Material &mat,
                      random::Rng &rng,
                      transport::ParticleStack &secondaries) const override;
};

// Photoelectric absorption. The photon is absorbed; the photoelectron's
// kinetic energy (E - binding) deposits locally (kerma until Phase 7).
// With relaxation data (Phase 6), the ionised subshell is sampled
// proportional to the per-subshell photoelectric shares and its
// fluorescence/Auger cascade is relaxed: fluorescence photons above the
// production cutoff ride the secondaries stack (isotropic, from the
// collision site), Auger/Coster-Kronig electrons deposit locally. With a
// null RelaxationData* the whole energy deposits locally — bit-for-bit
// the Phase 4/5 pure-kerma behaviour, and the A/B switch the cascade
// validation runs on. Absorbing.
class PhotoelectricProcess final : public Process
{
public:
  // Pure kerma (the Phase 4/5 set).
  PhotoelectricProcess() = default;
  // Cascade-enabled: `relaxation` must outlive this process (it views the
  // relaxation DataLibrary); nullptr reproduces pure kerma exactly.
  // `production_cutoff` (MeV) bounds the cascade — fluorescence below it
  // deposits locally (defaults mirror LoopConfig::energy_cutoff). `couple`
  // (Phase 7 E2, U2): when true the photoelectron (KE = E - binding) is
  // pushed as a real electron (isotropic, D-E2-5) instead of depositing
  // locally; the vacancy cascade is unchanged. Default false is the Phase 6
  // kerma-of-the-photoelectron behaviour, bit-for-bit.
  explicit PhotoelectricProcess(const data::RelaxationData *relaxation,
                                double production_cutoff = 1e-3,
                                bool couple = false)
      : relaxation_(relaxation), production_cutoff_(production_cutoff),
        couple_(couple)
  {}

  data::PhotonProcess kind() const override
  {
    return data::PhotonProcess::photoelectric;
  }
  bool is_scattering() const override { return false; }
  SampleResult sample(transport::Particle &p, const data::Material &mat,
                      random::Rng &rng,
                      transport::ParticleStack &secondaries) const override;

private:
  const data::RelaxationData *relaxation_ = nullptr;
  double production_cutoff_ = 1e-3; // MeV
  bool couple_ = false;
};

// Pair / triplet production above threshold: the photon is absorbed and the
// pair's kinetic energy E - 2 m_e c^2 deposited locally (kerma until Phase
// 7). With annihilation enabled (Phase 6), two photons of exactly
// m_e c^2 = 511 keV are pushed back-to-back from the collision point — the
// positron is assumed to annihilate at rest at its creation site (the
// documented interim until Phase 7 E4 moves it to the end of the positron
// path and adds in-flight annihilation). Disabled, everything deposits
// locally — bit-for-bit the Phase 4/5 behaviour. One instance per channel
// (nuclear id 4, electron / triplet id 5). Absorbing.
class PairProductionProcess final : public Process
{
public:
  // `emit_annihilation` (Phase 6): push the two 511 keV photons at the
  // creation point (the positron is assumed to annihilate at rest there).
  // `couple` (Phase 7 E2, U2): push a real electron and positron sharing
  // E - 2 m_e c^2 (equal split, D-E2-5) and DO NOT emit the creation-point
  // annihilation photons — the transported positron now annihilates at its
  // end-of-path (E1 W4). Coupling and creation-point annihilation are
  // mutually exclusive (or 1.022 MeV double-counts): `couple` supersedes
  // `emit_annihilation`. Both false is Phase 4/5 kerma, bit-for-bit.
  explicit PairProductionProcess(data::PhotonProcess channel,
                                 bool emit_annihilation = false,
                                 bool couple = false)
      : channel_(channel), emit_annihilation_(emit_annihilation),
        couple_(couple)
  {}
  data::PhotonProcess kind() const override { return channel_; }
  bool is_scattering() const override { return false; }
  SampleResult sample(transport::Particle &p, const data::Material &mat,
                      random::Rng &rng,
                      transport::ParticleStack &secondaries) const override;

private:
  data::PhotonProcess channel_;
  bool emit_annihilation_ = false;
  bool couple_ = false;
};

} // namespace nse::physics
