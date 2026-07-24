#include "nse/transport/source.hpp"

#include <cmath>
#include <numbers>
#include <stdexcept>

namespace nse::transport
{

// Out-of-line anchor for the vtable (one translation unit owns it).
Source::~Source() = default;

Particle PencilBeam::emit(random::Rng & /*rng*/, std::uint64_t history) const
{
  Particle p;
  p.type = type_;
  p.alive = true;
  p.energy = energy_;
  p.position = origin_;
  p.direction = direction_;
  p.weight = 1.0;
  p.history = history;
  return p;
}

Particle PointIsotropic::emit(random::Rng &rng, std::uint64_t history) const
{
  Particle p;
  p.type = type_;
  p.alive = true;
  p.energy = energy_;
  p.position = origin_;
  p.direction = rng.isotropic_direction();
  p.weight = 1.0;
  p.history = history;
  return p;
}

WattSpectrumSource::WattSpectrumSource(const Source &inner, double a, double b,
                                       double e_max)
    : inner_(inner), a_(a), b_(b), e_max_(e_max)
{
  if(!(a_ > 0.0))
    throw std::invalid_argument("WattSpectrumSource: a must be > 0");
  if(!(b_ >= 0.0))
    throw std::invalid_argument("WattSpectrumSource: b must be >= 0");
  if(!(e_max_ > 0.0))
    throw std::invalid_argument("WattSpectrumSource: e_max must be > 0");
}

double WattSpectrumSource::sample_energy(random::Rng &rng) const
{
  // Exact closed-form Watt draw (MCNP/OpenMC), resampled whole above the
  // ceiling. Draw order pinned: (u1,u2,u3) Maxwellian, u4 shift (N5-D3/V-N5f).
  // next_double() is [0,1); 1 - next_double() maps to (0,1] so the logs are
  // always finite.
  for(;;)
  {
    const double u1 = 1.0 - rng.next_double();
    const double u2 = 1.0 - rng.next_double();
    const double u3 = rng.next_double();
    const double u4 = rng.next_double();
    // Maxwellian energy w at temperature a: M(w) ~ sqrt(w) exp(-w/a).
    const double c = std::cos(0.5 * std::numbers::pi * u3);
    const double w = -a_ * (std::log(u1) + std::log(u2) * c * c);
    // Shift into the Watt spectrum.
    const double e = w + 0.25 * a_ * a_ * b_ + (2.0 * u4 - 1.0) *
                                                   std::sqrt(a_ * a_ * b_ * w);
    // A negative draw is possible only from round-off at tiny w; the ceiling
    // guard also rejects it, keeping the returned energy in (0, e_max).
    if(e > 0.0 && e < e_max_)
      return e;
  }
}

Particle WattSpectrumSource::emit(random::Rng &rng, std::uint64_t history) const
{
  // The inner source draws first (position/direction/species), then the Watt
  // energy overwrites whatever energy the inner set (N5-D3).
  Particle p = inner_.emit(rng, history);
  p.energy = sample_energy(rng);
  return p;
}

} // namespace nse::transport
