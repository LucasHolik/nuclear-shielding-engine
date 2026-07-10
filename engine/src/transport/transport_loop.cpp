#include "nse/transport/transport_loop.hpp"

#include <cmath>

namespace nse::transport {

using physics::Process;
using physics::ProcessManager;

StepAudit TransportLoop::transport(Particle& p, random::Rng& rng,
                                   ParticleStack& secondaries) const {
    StepAudit audit;
    int cell = nav_.find_cell(p.position);
    if (cell == geometry::Navigator::kOutside) return audit;  // born outside

    // Track whether the photon has ever scattered (for the uncollided tally).
    bool collided = false;

    while (p.alive) {
        const data::Material& mat = *nav_.material(cell);
        const ProcessManager::Sigmas sig = pm_.sigmas(mat, p.energy);

        // Nearer of the next collision and the next boundary.
        const double d_coll = sig.total > 0.0
                                  ? rng.exponential_free_path(sig.total)
                                  : geometry::Navigator::infinity();
        const double d_bound = nav_.distance_to_boundary(p.position, p.direction);

        // A particle sitting on the outermost boundary and heading outward gets
        // d_bound == +inf (Navigator contract: "already leaving through the
        // outermost surface"). By distance alone that is indistinguishable from
        // parallel-in-a-cell motion (also +inf), so probe one bump ahead: if it
        // lands outside, the photon is leaving now — escape it rather than
        // forcing a spurious in-medium collision at a point already outside the
        // geometry. The probe costs one find_cell, but only on the rare
        // infinite-d_bound branch, so the common flight step stays untouched.
        if (!std::isfinite(d_bound) &&
            nav_.find_cell(p.position + p.direction * kBoundaryBump) ==
                geometry::Navigator::kOutside) {
            audit.escaped += p.weight * p.energy;
            if (p.direction.x > 0.0) {
                if (tallies_.transmission) tallies_.transmission->score(p.weight);
                if (tallies_.uncollided && !collided)
                    tallies_.uncollided->score(p.weight);
            }
            p.kill();
            break;
        }

        const double d = std::min(d_coll, d_bound);

        if (!std::isfinite(d)) {
            // No collision and no boundary (void, travelling parallel to the
            // slabs): the photon leaves to infinity.
            audit.escaped += p.weight * p.energy;
            p.kill();
            break;
        }

        // Move, scoring track length in this cell.
        p.position += p.direction * d;
        if (tallies_.flux) tallies_.flux->score(p.weight, d, p.energy);

        if (d_bound <= d_coll) {
            // Boundary reached first: cross into the next cell.
            const int next = nav_.find_cell(p.position + p.direction * kBoundaryBump);
            if (next == geometry::Navigator::kOutside) {
                // Escaped. A forward exit (through +x) is a transmission.
                audit.escaped += p.weight * p.energy;
                if (p.direction.x > 0.0) {
                    if (tallies_.transmission) tallies_.transmission->score(p.weight);
                    if (tallies_.uncollided && !collided)
                        tallies_.uncollided->score(p.weight);
                }
                p.kill();
                break;
            }
            cell = next;
            continue;  // resample free path in the new material
        }

        // --- Collision -----------------------------------------------------
        const double e_in = p.energy;

        if (cfg_.terminal_collisions) {
            // V2 mode: any collision is terminal; deposit everything locally.
            const double dep = p.weight * e_in;
            audit.deposited += dep;
            if (tallies_.deposition)
                tallies_.deposition->score(static_cast<std::size_t>(cell),
                                           p.weight, e_in);
            p.kill();
            break;
        }

        if (cfg_.vr.implicit_capture && sig.scatter > 0.0) {
            // Survival biasing: deposit the absorbed weight's energy, shrink
            // the weight, then scatter (renormalised by Sigma_scatter). Energy
            // stays exactly balanced.
            const double f_abs = sig.absorption / sig.total;
            const double absorbed = p.weight * e_in * f_abs;
            audit.deposited += absorbed;
            if (tallies_.deposition)
                tallies_.deposition->score(static_cast<std::size_t>(cell),
                                           p.weight * f_abs, e_in);
            p.weight *= (1.0 - f_abs);

            const Process* proc = pm_.select_scatter(mat, e_in, sig.scatter, rng);
            const physics::SampleResult r = proc->sample(p, mat, rng, secondaries);
            collided = true;
            const double dep = p.weight * r.energy_deposited;
            audit.deposited += dep;
            if (tallies_.deposition && r.energy_deposited > 0.0)
                tallies_.deposition->score(static_cast<std::size_t>(cell),
                                           p.weight, r.energy_deposited);
        } else {
            // Analog collision (also the fallback when a pure absorber has no
            // scattering channel): select any process proportional to Sigma.
            const Process* proc = pm_.select_collision(mat, e_in, sig.total, rng);
            const physics::SampleResult r = proc->sample(p, mat, rng, secondaries);
            if (r.survived) collided = true;  // a surviving collision is a scatter
            const double dep = p.weight * r.energy_deposited;
            audit.deposited += dep;
            if (tallies_.deposition && r.energy_deposited > 0.0)
                tallies_.deposition->score(static_cast<std::size_t>(cell),
                                           p.weight, r.energy_deposited);
            if (!r.survived) {
                p.kill();
                break;
            }
        }

        // Energy cutoff OR deterministic weight floor: deposit the remainder
        // locally and stop. The weight floor terminates the shrinking-weight
        // swarm implicit capture creates (energy-conserving, so the strict V4
        // balance still holds); it never fires in analog mode.
        if (p.energy < cfg_.energy_cutoff || p.weight < cfg_.vr.weight_cutoff) {
            const double dep = p.weight * p.energy;
            audit.deposited += dep;
            if (tallies_.deposition)
                tallies_.deposition->score(static_cast<std::size_t>(cell),
                                           p.weight, p.energy);
            p.kill();
            break;
        }

        // Russian roulette on a low-weight survivor (expectation preserved;
        // energy conserved only in expectation, so V4 relaxes to an ensemble
        // balance when this is on).
        if (cfg_.vr.roulette && p.weight < cfg_.vr.roulette_weight) {
            if (rng.next_double() < cfg_.vr.roulette_survival) {
                p.weight /= cfg_.vr.roulette_survival;
            } else {
                p.kill();  // energy dropped, balanced only in expectation
                break;
            }
        }
    }

    return audit;
}

}  // namespace nse::transport
