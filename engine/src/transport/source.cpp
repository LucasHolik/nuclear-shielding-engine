#include "nse/transport/source.hpp"

namespace nse::transport {

// Out-of-line anchor for the vtable (one translation unit owns it).
Source::~Source() = default;

Particle PencilBeam::emit(random::Rng& /*rng*/, std::uint64_t history) const {
    Particle p;
    p.type = ParticleType::photon;
    p.alive = true;
    p.energy = energy_;
    p.position = origin_;
    p.direction = direction_;
    p.weight = 1.0;
    p.history = history;
    return p;
}

Particle PointIsotropic::emit(random::Rng& rng, std::uint64_t history) const {
    Particle p;
    p.type = ParticleType::photon;
    p.alive = true;
    p.energy = energy_;
    p.position = origin_;
    p.direction = rng.isotropic_direction();
    p.weight = 1.0;
    p.history = history;
    return p;
}

}  // namespace nse::transport
