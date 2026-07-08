#pragma once

// ParticleStack: a LIFO bank of particles awaiting transport (plan
// section 2). A flat vector reused across histories — the keystone for
// coupled multi-particle transport: a process pushes secondaries, the loop
// pops until the bank drains. Only photons (the same scattered photon,
// re-pushed) use it today, but the shape is universal for Phase 6+.
//
// LIFO (depth-first) keeps the working set — and thus the bank size — small:
// a particle and its descendants are finished before a sibling is touched.

#include "nse/transport/particle.hpp"

#include <utility>
#include <vector>

namespace nse::transport {

class ParticleStack {
public:
    void push(const Particle& p) { stack_.push_back(p); }
    void push(Particle&& p) { stack_.push_back(std::move(p)); }

    // Precondition: !empty(). Returns and removes the top particle.
    Particle pop() {
        Particle p = stack_.back();
        stack_.pop_back();
        return p;
    }

    bool empty() const { return stack_.empty(); }
    std::size_t size() const { return stack_.size(); }

    // Drop everything without releasing capacity — reused each history so the
    // allocation amortises to zero (hot path).
    void clear() { stack_.clear(); }

private:
    std::vector<Particle> stack_;
};

}  // namespace nse::transport
