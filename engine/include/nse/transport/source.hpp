#pragma once

// Source (seam; full SOLID). The one job: turn a per-history RNG stream into
// a primary Particle. emit() is called once per history — NOT the hot path —
// so virtual dispatch is free here. Adding a new source (a disk beam, a
// spectrum) is a new subclass; nothing downstream changes (Open/Closed).
//
// Phase 4 ships two monoenergetic sources (plan section 1):
//   * PencilBeam      — monodirectional, for HVL / analytic Beer-Lambert;
//   * PointIsotropic  — isotropic, for buildup-factor checks.
// Spectra and area/volume sources are deferred; the interface already admits
// them.

#include "nse/core/vec3.hpp"
#include "nse/random/rng.hpp"
#include "nse/transport/particle.hpp"

namespace nse::transport
{

class Source
{
public:
  virtual ~Source();

  // Emit one primary particle for history `history`, drawing any needed
  // randomness from `rng` (its substream is already seeded on `history`).
  // Weight is 1 and the particle is alive; energy/position/direction are
  // the source's to set.
  virtual Particle emit(random::Rng &rng, std::uint64_t history) const = 0;
};

// Monodirectional, monoenergetic pencil beam: every primary starts at the
// same point with the same direction and energy. The collimated limit used
// by the Beer-Lambert / half-value-layer validation. Since Phase 7 E1 the
// species is a constructor parameter (default photon: existing call sites
// unchanged) — an electron/positron beam drives the CSDA validation runs.
class PencilBeam final : public Source
{
public:
  PencilBeam(double energy_MeV, core::Vec3 origin, core::Vec3 direction,
             ParticleType type = ParticleType::photon)
      : energy_(energy_MeV), origin_(origin),
        direction_(direction.normalised()), type_(type)
  {}

  Particle emit(random::Rng &rng, std::uint64_t history) const override;

private:
  double energy_;
  core::Vec3 origin_;
  core::Vec3 direction_;
  ParticleType type_;
};

// Point-isotropic, monoenergetic source: primaries start at one point with a
// direction uniform on the sphere. Drives the buildup-factor runs.
class PointIsotropic final : public Source
{
public:
  PointIsotropic(double energy_MeV, core::Vec3 origin,
                 ParticleType type = ParticleType::photon)
      : energy_(energy_MeV), origin_(origin), type_(type)
  {}

  Particle emit(random::Rng &rng, std::uint64_t history) const override;

private:
  double energy_;
  core::Vec3 origin_;
  ParticleType type_;
};

} // namespace nse::transport
