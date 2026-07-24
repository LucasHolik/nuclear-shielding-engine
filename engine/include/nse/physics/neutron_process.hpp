#pragma once

// NeutronProcess (seam; Phase 8 N2, N2-D3) — the neutron-side sibling of the
// photon Process / electron ElectronProcess (the E2 parallel-family idiom,
// D11: no grand unification). A neutron collision is a joint (nuclide,
// channel) draw, so a NeutronProcess does not carry its own macroscopic cross
// section (that lives per-channel in the Material roster); instead it is
// dispatched with the SELECTED (nuclide, channel) and samples the physics of
// that reaction class. Which class a process handles is data-driven
// (handles()), so the collision walk and the loop never change when N3 swaps
// the class behind `inelastic` / `absorption` (Open/Closed).
//
// Liskov contract, audit-enforced (the D10 ledger): for one collision,
//   deposited + energy carried by the survivor + pushed secondary energies
//     == E_in + q_released
// exactly. Elastic conserves the neutron energy (q_released = 0, recoil
// deposited locally); an absorption releases the reaction Q (capture: +S_n;
// discrete level: -E_level) and books it into q_released.

#include "nse/data/material.hpp"
#include "nse/data/neutron_tables.hpp"
#include "nse/random/rng.hpp"
#include "nse/transport/particle.hpp"
#include "nse/transport/particle_stack.hpp"

#include <cstddef>

namespace nse::physics
{

struct NeutronSampleResult
{
  double energy_deposited = 0.0; // unweighted local deposit (kerma)
  double q_released = 0.0;       // the D10 ledger term (Q of the reaction)
  bool survived = false;         // does the neutron continue?
};

class NeutronProcess
{
public:
  virtual ~NeutronProcess();

  // Does this process handle a channel of transport class `cls`? The manager
  // dispatches a selected channel to the first registered process that does.
  virtual bool handles(data::neutron::NeutronChannelClass cls) const = 0;

  // Sample one collision of the SELECTED channel `ch` on `p` in `mat`, off
  // nuclide `nuclide` (a material-local index into the Material roster).
  // Mutate `p` (energy / direction / survival), push any secondaries, and
  // return {local deposit, q_released, survived} per the ledger.
  virtual NeutronSampleResult sample(transport::Particle &p,
                                     const data::Material &mat,
                                     std::size_t nuclide,
                                     const data::Material::NeutronChannelView &ch,
                                     random::Rng &rng,
                                     transport::ParticleStack &secondaries)
      const = 0;
};

// Elastic scattering (MT=2). Samples the CM cosine from the nuclide's bound
// angular table (N2-D5), boosts CM -> lab with the neutron kinematics (static
// target at N2; free-gas motion is N4), deposits the nuclear recoil
// E_in - E_out locally (the kerma of the recoiling nucleus — its range is
// negligible), and survives with the reduced energy. q_released = 0.
// Since N4, behind the constructor switches (the Phase 6 idiom): with
// `free_gas` set, a collision below E < threshold_kT * kT (and at ALL energies
// for H1, ZA 1001 - the MCNP convention) samples the target's Maxwellian
// motion (N4-D2), booking upscatter energy as q_released; static above the
// threshold, and the static path draws NO RNG (bit-for-bit with N3 when
// free_gas is off).
class ElasticScatterProcess final : public NeutronProcess
{
public:
  explicit ElasticScatterProcess(bool free_gas = true,
                                 double free_gas_threshold_kT = 400.0)
      : free_gas_(free_gas), free_gas_threshold_kT_(free_gas_threshold_kT)
  {
  }
  bool handles(data::neutron::NeutronChannelClass cls) const override
  {
    return cls == data::neutron::NeutronChannelClass::elastic;
  }
  NeutronSampleResult
  sample(transport::Particle &p, const data::Material &mat, std::size_t nuclide,
         const data::Material::NeutronChannelView &ch, random::Rng &rng,
         transport::ParticleStack &secondaries) const override;

private:
  bool free_gas_;
  double free_gas_threshold_kT_;
};

// Absorption with photon production — the ONE class behind every D8
// absorption-with-photon channel: radiative capture (MT=102) and the
// charged-particle partials (MT 103-107, 600-849). Kill the neutron, book
// q_released = Q (capture adds +S_n), and — since N3, behind the constructor
// switch (the Phase 6 PhotoelectricProcess idiom) — spend the per-collision
// budget E_avail = E_n + Q on de-excitation gammas from the channel's resolved
// photon source (N3-D2), the remainder (charged products + recoil + unemitted
// photons) depositing locally under the D10 residual-closure rule. With
// photons off it is the N2 behaviour bit-for-bit (deposit E_n + Q, no gammas,
// no RNG). When `serve_inelastic` is set (the N2-equivalence configuration
// where InelasticProcess is not registered) it ALSO terminates inelastic
// channels locally with Q = -E_level (the N2-D4 staged mapping).
class AbsorptionProcess final : public NeutronProcess
{
public:
  explicit AbsorptionProcess(bool photon_production = true,
                             double production_cutoff = 1e-3,
                             bool serve_inelastic = false)
      : photon_production_(photon_production),
        production_cutoff_(production_cutoff), serve_inelastic_(serve_inelastic)
  {
  }
  bool handles(data::neutron::NeutronChannelClass cls) const override
  {
    return cls == data::neutron::NeutronChannelClass::absorption ||
           (serve_inelastic_ &&
            cls == data::neutron::NeutronChannelClass::inelastic);
  }
  NeutronSampleResult
  sample(transport::Particle &p, const data::Material &mat, std::size_t nuclide,
         const data::Material::NeutronChannelView &ch, random::Rng &rng,
         transport::ParticleStack &secondaries) const override;

private:
  bool photon_production_;
  double production_cutoff_;
  bool serve_inelastic_;
};

// Inelastic scattering (N3-D5) — the discrete levels (MT 51-90) and the
// continuum (MT=91). The neutron SURVIVES with a reduced energy: a level uses
// exact two-body kinematics (N3-D4) from Q + AWR and its CM angular table, the
// continuum samples its stored law (Kalbach / tabulated_ae / spectrum+angular /
// evaporation), CM->lab boosted where the stored frame says so and clamped to
// E_out <= E_in. The de-excitation budget (a level: E_level = -Q; the continuum:
// E_in - E_out) is spent on gammas from the resolved photon source (N3-D2), the
// remainder (recoil + unresolved de-excitation) depositing. NET q_released = 0
// (a prompt-de-excitation scatter conserves energy). With photons off the whole
// budget deposits; the neutron still transports.
class InelasticProcess final : public NeutronProcess
{
public:
  explicit InelasticProcess(bool photon_production = true,
                            double production_cutoff = 1e-3)
      : photon_production_(photon_production),
        production_cutoff_(production_cutoff)
  {
  }
  bool handles(data::neutron::NeutronChannelClass cls) const override
  {
    return cls == data::neutron::NeutronChannelClass::inelastic;
  }
  NeutronSampleResult
  sample(transport::Particle &p, const data::Material &mat, std::size_t nuclide,
         const data::Material::NeutronChannelView &ch, random::Rng &rng,
         transport::ParticleStack &secondaries) const override;

private:
  bool photon_production_;
  double production_cutoff_;
};

// Thermal S(alpha,beta) scattering (N4-D5) — the ONE class behind both thermal
// channels of a material with a bound law. The neutron SURVIVES:
//   * thermal_inelastic: (E_out, mu) from the law's bound TabulatedAESampler
//     (2001, lab frame); booking per the N4-D2 dE rule (upscatter from the bath
//     books q_released, downscatter deposits the recoil), with the free-gas
//     ceiling clamp;
//   * thermal_elastic: E_out = E_in EXACTLY (the incoherent-elastic treatment:
//     momentum exchanged with the bound lattice, no energy - deposited = 0,
//     q_released = 0), mu from the closed-form inverse CDF of
//     p(mu) proportional to exp(-2 E W (1 - mu)).
// Registered unconditionally by make_neutron_processes: a material without a
// law exposes no thermal channel, and a channel that cannot fire draws nothing
// (the N2-D7 convention; process-set changes stay stream-safe).
class ThermalScatterProcess final : public NeutronProcess
{
public:
  ThermalScatterProcess() = default;
  bool handles(data::neutron::NeutronChannelClass cls) const override
  {
    return cls == data::neutron::NeutronChannelClass::thermal_inelastic ||
           cls == data::neutron::NeutronChannelClass::thermal_elastic;
  }
  NeutronSampleResult
  sample(transport::Particle &p, const data::Material &mat, std::size_t nuclide,
         const data::Material::NeutronChannelView &ch, random::Rng &rng,
         transport::ParticleStack &secondaries) const override;
};

// The D8 residual lump (table id 2): the neutron-multiplying / multi-particle
// thresholds ((n,2n), (n,3n), ...) collapsed to one channel. Kill, deposit
// E_n locally, Q booked exactly 0 — a deliberate, bounded, MEASURED
// approximation (these thresholds live above ~5-8 MeV; the residual fraction
// is a manifest statistic and an N5 acceptance item). (n,2n) as a real
// multiplying channel is the first Open/Closed follow-up: a new subclass, no
// loop edit.
class ResidualAbsorptionProcess final : public NeutronProcess
{
public:
  ResidualAbsorptionProcess() = default;
  bool handles(data::neutron::NeutronChannelClass cls) const override
  {
    return cls == data::neutron::NeutronChannelClass::residual;
  }
  NeutronSampleResult
  sample(transport::Particle &p, const data::Material &mat, std::size_t nuclide,
         const data::Material::NeutronChannelView &ch, random::Rng &rng,
         transport::ParticleStack &secondaries) const override;
};

} // namespace nse::physics
