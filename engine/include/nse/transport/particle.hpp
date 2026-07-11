#pragma once

// Particle: the value type the transport loop moves (plan section 2). A
// trivially-copyable POD held in flat banks — no methods that hide work, no
// virtuals. `weight` is first-class from day one (CLAUDE.md): every tally
// scores w * contribution, and variance reduction only ever adjusts it.
//
// Multi-particle from the start: `type` names the species even though Phase 4
// transports only photons. Electrons/positrons/neutrons get their own
// ProcessManager later and ride the SAME Particle/ParticleStack (plan
// section 2, "the shape is universal").

#include "nse/core/vec3.hpp"

#include <cstdint>

namespace nse::transport
{

enum class ParticleType : std::uint8_t
{
  photon = 0,
  electron = 1,
  positron = 2,
  neutron = 3,
};

struct Particle
{
  ParticleType type = ParticleType::photon;
  bool alive = true;
  // Has this particle ever scattered? Carried ON the particle (not loop-
  // local) so that stack round-trips — geometry-split copies, later real
  // secondaries — keep the uncollided tally honest.
  bool collided = false;
  double energy = 0.0;           // MeV
  core::Vec3 position{};         // cm
  core::Vec3 direction{0, 0, 1}; // unit vector
  double weight = 1.0;           // statistical weight (dimensionless)
  std::uint64_t history = 0;     // owning history index (RNG substream)

  // Kill the particle in place; the loop drops it after the current step.
  void kill() { alive = false; }
};

} // namespace nse::transport
