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

// Shared parameter check for direct source users and scenario validation.
// Throws invalid_argument for non-finite/invalid scalars or overflowing a^2 b
// arithmetic in the implemented sampler (including its intermediate a^2).
void check_watt_parameters(double a, double b, double e_max);
inline constexpr unsigned kMaxWattAttempts = 65536;

// Watt fission-spectrum energy DECORATOR (Phase 8 N5, N5-D3). Wraps any inner
// Source (chosen over a subclass so position/direction/species sampling is
// never duplicated — PointIsotropic under it in the cask, PencilBeam under it
// in a benchmark): emit() delegates to the inner source, then OVERWRITES the
// energy with a Watt draw W(E) ~ exp(-E/a) sinh(sqrt(bE)). The inner source
// draws first, then the Watt draws (u1,u2,u3 for the Maxwellian, u4 for the
// shift — the pinned order, V-N5f).
//
// Sampling is the exact closed-form MCNP/OpenMC construction (no rejection in
// the base draw): w = -a (ln u1 + ln u2 cos^2(pi u3 / 2)) from a Maxwellian at
// temperature `a`, then E = w + a^2 b/4 + (2 u4 - 1) sqrt(a^2 b w). The Watt
// tail is unbounded but a neutron above the material data-window ceiling is a
// hard error (N2-D6), so the decorator carries `e_max` (the library ceiling)
// and RESAMPLES the whole draw at or above it; the clipped fraction is
// negligible for a Cf-252 spectrum at 20 MeV (order 1e-6, edge_cases). The
// variable draw count is per-history-substream-safe (the free-gas precedent).
// After kMaxWattAttempts rejected draws, or a non-finite draw, sampling throws
// runtime_error. No clipping or fallback distribution is substituted.
class WattSpectrumSource final : public Source
{
public:
  // `a` (MeV) and `b` (1/MeV) are the Watt parameters; `e_max` (MeV) is the
  // resample ceiling. Throws std::invalid_argument unless a > 0, b >= 0,
  // e_max > 0, all finite, and the derived arithmetic is representable (see
  // check_watt_parameters). Holds the inner source by reference; it must
  // outlive this decorator.
  WattSpectrumSource(const Source &inner, double a, double b, double e_max);

  Particle emit(random::Rng &rng, std::uint64_t history) const override;

  // Draw one Watt energy (MeV) with the resample ceiling applied. Exposed for
  // the V-N5b sampler gate (moments / pdf shape at the committed a, b).
  double sample_energy(random::Rng &rng) const;

private:
  const Source &inner_;
  double a_;
  double b_;
  double e_max_;
};

// Cf-252 spontaneous-fission Watt parameters (MCNP manual / ENDF), MeV and
// 1/MeV. Named here so the cask preset and the sampler gate share one source
// of truth; the gate validates the sampler AT these values, so correctness is
// independent of the literature question.
inline constexpr double kCf252WattA = 1.025; // MeV
inline constexpr double kCf252WattB = 2.926; // 1/MeV

} // namespace nse::transport
