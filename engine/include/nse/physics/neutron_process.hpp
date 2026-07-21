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
class ElasticScatterProcess final : public NeutronProcess
{
public:
  ElasticScatterProcess() = default;
  bool handles(data::neutron::NeutronChannelClass cls) const override
  {
    return cls == data::neutron::NeutronChannelClass::elastic;
  }
  NeutronSampleResult
  sample(transport::Particle &p, const data::Material &mat, std::size_t nuclide,
         const data::Material::NeutronChannelView &ch, random::Rng &rng,
         transport::ParticleStack &secondaries) const override;
};

// Absorption with (from N3) photon production — the ONE class behind every D8
// absorption-with-photon channel: radiative capture (MT=102) and the
// charged-particle partials (MT 103-107, 600-849). At N2 it absorbs only:
// kill the neutron, deposit E_n + Q locally, book q_released = Q (capture
// adds +S_n; the gamma emission arrives in N3 behind a constructor switch,
// the Phase 6 idiom). It ALSO serves the staged inelastic mapping (N2-D4):
// the discrete levels and continuum terminate here with Q = -E_level, until
// N3's InelasticProcess takes them over — a documented staging error, not an
// edge case.
class AbsorptionProcess final : public NeutronProcess
{
public:
  AbsorptionProcess() = default;
  bool handles(data::neutron::NeutronChannelClass cls) const override
  {
    return cls == data::neutron::NeutronChannelClass::absorption ||
           cls == data::neutron::NeutronChannelClass::inelastic;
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
