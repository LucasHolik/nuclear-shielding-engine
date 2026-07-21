#include "nse/transport/transport_loop.hpp"

#include "nse/geometry/surface.hpp"

#include <cmath>
#include <stdexcept>
#include <utility>

namespace nse::transport
{

using physics::Process;
using physics::ProcessManager;

TransportLoop::TransportLoop(const geometry::Navigator &nav,
                             const physics::ProcessManager &pm, LoopConfig cfg,
                             Tallies tallies)
    : nav_(nav), pm_(pm), cfg_(std::move(cfg)), tallies_(tallies)
{
  // The bump must clear the geometry layer's crossing tolerance by orders
  // of magnitude, or a bumped particle could re-report the surface it just
  // crossed (the tolerance family is documented in surface.hpp).
  static_assert(kBoundaryBump > 100.0 * geometry::kSurfaceTolerance);

  const auto &imp = cfg_.vr.importances;
  if(!imp.empty())
  {
    if(imp.size() != static_cast<std::size_t>(nav_.num_cells()))
      throw std::invalid_argument(
          "TransportLoop: importances must have one entry per cell");
    for(double v : imp)
      if(!(v > 0.0))
        throw std::invalid_argument("TransportLoop: importances must be > 0");
  }
}

int TransportLoop::traverse_void(Particle &p) const
{
  for(int hop = 0; hop < kMaxVoidHops; ++hop)
  {
    const core::Vec3 probe = p.position + p.direction * kBoundaryBump;
    const int cell = nav_.find_cell(probe);
    if(cell != geometry::Navigator::kOutside)
      return cell; // the ordinary case: one probe, no hop
    // Unclaimed space is VACUUM, not oblivion: nothing to collide with,
    // nothing to score — fly straight to the entry into whatever geometry
    // lies ahead (an interior void, a gap between cells, a concave outer
    // boundary) and probe again. No entry ahead = a true escape.
    const double d_entry = nav_.distance_to_boundary(probe, p.direction);
    if(!std::isfinite(d_entry))
      return geometry::Navigator::kOutside;
    p.position = probe + p.direction * d_entry;
  }
  return geometry::Navigator::kOutside;
}

StepAudit TransportLoop::transport(Particle &p, random::Rng &rng,
                                   ParticleStack &secondaries) const
{
  StepAudit audit;
  int cell = nav_.find_cell(p.position);
  if(cell == geometry::Navigator::kOutside)
  {
    // Born in unclaimed space: vacuum, like anywhere else outside a cell.
    // Fly into the geometry if any lies ahead; otherwise the particle
    // escapes untouched (counted, so the energy books stay whole).
    cell = traverse_void(p);
    if(cell == geometry::Navigator::kOutside)
    {
      audit.escaped += p.weight * p.energy;
      p.kill();
      return audit;
    }
  }

  while(p.alive)
  {
    const data::Material &mat = *nav_.material(cell);

    // Flight step (N2-D1 move 1): the free path needs ONLY the total, so read
    // it alone here. The {absorption, scatter} split is computed in the
    // collision branch below, where it is actually consumed. sigma_total()
    // sums in the same registration order as sigmas().total, so d_coll is
    // bit-for-bit what the old `sigmas().total` gave.
    const double sigma_total = pm_.sigma_total(mat, p.energy);

    // Nearer of the next collision and the next boundary.
    const double d_coll = sigma_total > 0.0
                              ? rng.exponential_free_path(sigma_total)
                              : geometry::Navigator::infinity();
    const double d_bound =
        nav_.distance_to_boundary(p.position, p.direction, cell);

    // A particle sitting on the outermost boundary and heading outward gets
    // d_bound == +inf (Navigator contract: "already leaving through the
    // outermost surface"). By distance alone that is indistinguishable from
    // parallel-in-a-cell motion (also +inf), so probe one bump ahead: if it
    // lands outside, the photon is leaving now — escape it rather than
    // forcing a spurious in-medium collision at a point already outside the
    // geometry. The probe costs one find_cell, but only on the rare
    // infinite-d_bound branch, so the common flight step stays untouched.
    if(!std::isfinite(d_bound) &&
       nav_.find_cell(p.position + p.direction * kBoundaryBump) ==
           geometry::Navigator::kOutside)
    {
      audit.escaped += p.weight * p.energy;
      if(p.direction.x > 0.0)
      {
        if(tallies_.transmission)
          tallies_.transmission->score(p.weight);
        if(tallies_.uncollided && !p.collided)
          tallies_.uncollided->score(p.weight);
      }
      p.kill();
      break;
    }

    const double d = std::min(d_coll, d_bound);

    if(!std::isfinite(d))
    {
      // No collision and no boundary (void, travelling parallel to the
      // slabs): the photon leaves to infinity.
      audit.escaped += p.weight * p.energy;
      p.kill();
      break;
    }

    // Move, scoring track length in this cell.
    p.position += p.direction * d;
    if(tallies_.flux)
      tallies_.flux->score(static_cast<std::size_t>(cell), p.weight, d,
                           p.energy);

    if(d_bound <= d_coll)
    {
      // Boundary reached first: cross into whatever lies ahead — the next
      // cell directly, or across any stretch of unclaimed vacuum first.
      const int next = traverse_void(p);
      if(next == geometry::Navigator::kOutside)
      {
        // Escaped: nothing ahead anywhere. A forward exit (through +x) is
        // a transmission.
        audit.escaped += p.weight * p.energy;
        if(p.direction.x > 0.0)
        {
          if(tallies_.transmission)
            tallies_.transmission->score(p.weight);
          if(tallies_.uncollided && !p.collided)
            tallies_.uncollided->score(p.weight);
        }
        p.kill();
        break;
      }

      // Geometry splitting / roulette (D7): applied generically at the one
      // place the loop detects a cell change, exactly like the rest of the
      // WeightControl policy — no per-process code.
      if(!cfg_.vr.importances.empty())
      {
        const double ratio =
            cfg_.vr.importances[static_cast<std::size_t>(next)] /
            cfg_.vr.importances[static_cast<std::size_t>(cell)];
        if(ratio > 1.0)
        {
          // Split into n copies of weight w/ratio. Integer ratios split
          // deterministically (conserves weight * energy EXACTLY);
          // otherwise n = floor + Bernoulli(frac) (unbiased; the residual
          // is booked into vr_delta so the audit still closes).
          const double rounded = std::round(ratio);
          int n;
          if(std::abs(ratio - rounded) <= 1e-9 * rounded)
          {
            n = static_cast<int>(rounded);
          }
          else
          {
            const double lower = std::floor(ratio);
            n = static_cast<int>(lower) +
                (rng.next_double() < (ratio - lower) ? 1 : 0);
          }
          const double w_old = p.weight;
          p.weight /= ratio;
          audit.vr_delta += (n * p.weight - w_old) * p.energy;
          // Copies continue from just inside the new cell (the bump keeps
          // their position-only find_cell off the boundary they sit on).
          Particle copy = p;
          copy.position += p.direction * kBoundaryBump;
          for(int i = 1; i < n; ++i)
            secondaries.push(copy);
          // n == 0 cannot happen (ratio > 1), so p itself always survives.
        }
        else if(ratio < 1.0)
        {
          // Downward crossing: roulette with survival probability = ratio,
          // weight / ratio on survival. Expectation preserved, and the
          // weight created or destroyed is booked into vr_delta so the
          // per-history audit closes exactly anyway.
          if(rng.next_double() < ratio)
          {
            const double w_old = p.weight;
            p.weight /= ratio;
            audit.vr_delta += (p.weight - w_old) * p.energy;
          }
          else
          {
            audit.vr_delta -= p.weight * p.energy;
            p.kill();
            break;
          }
        }
      }

      cell = next;
      continue; // resample free path in the new material
    }

    // --- Collision -----------------------------------------------------
    const double e_in = p.energy;

    // The {total, absorption, scatter} split is consumed only here (N2-D1
    // move 1). sig.total == sigma_total above to fp round-off (identical
    // summation), so nothing downstream sees a different total.
    const ProcessManager::Sigmas sig = pm_.sigmas(mat, e_in);

    if(cfg_.terminal_collisions)
    {
      // V2 mode: any collision is terminal; deposit everything locally.
      const double dep = p.weight * e_in;
      audit.deposited += dep;
      if(tallies_.deposition)
        tallies_.deposition->score(static_cast<std::size_t>(cell), p.weight,
                                   e_in);
      p.kill();
      break;
    }

    if(cfg_.vr.implicit_capture && sig.scatter > 0.0)
    {
      // Survival biasing with expected-value secondaries (Phase 6 D5).
      // Depositing the absorbed fraction's FULL energy was exact only
      // while absorbers pushed no secondaries; with the photon cascade it
      // would silently delete every fluorescence and annihilation photon
      // under implicit capture — a real bias. Instead the absorbed weight
      // fraction runs a real absorber sample() on a phantom copy: its
      // energy_deposited scores as the absorbed deposit and its pushed
      // secondaries ride the stack with the absorbed weight (the standard
      // expected-value treatment). Books per collision:
      // w_abs*(dep + sum(secondary E)) + w_surv*E == w*E — the strict V4
      // audit closes with no vr_delta involvement. Still a generic
      // WeightControl concern: no per-process code in the loop.
      const double f_abs = sig.absorption / sig.total;
      if(f_abs > 0.0)
      {
        const Process *absorber =
            pm_.select_absorber(mat, e_in, sig.absorption, rng);
        Particle phantom = p;
        phantom.weight = p.weight * f_abs;
        const physics::SampleResult ra =
            absorber->sample(phantom, mat, rng, secondaries);
        audit.deposited += phantom.weight * ra.energy_deposited;
        if(tallies_.deposition && ra.energy_deposited > 0.0)
          tallies_.deposition->score(static_cast<std::size_t>(cell),
                                     phantom.weight, ra.energy_deposited);
      }
      p.weight *= (1.0 - f_abs);

      const Process *proc = pm_.select_scatter(mat, e_in, sig.scatter, rng);
      const physics::SampleResult r = proc->sample(p, mat, rng, secondaries);
      p.collided = true;
      const double dep = p.weight * r.energy_deposited;
      audit.deposited += dep;
      if(tallies_.deposition && r.energy_deposited > 0.0)
        tallies_.deposition->score(static_cast<std::size_t>(cell), p.weight,
                                   r.energy_deposited);
    }
    else
    {
      // Analog collision (also the fallback when a pure absorber has no
      // scattering channel): select any process proportional to Sigma.
      const Process *proc = pm_.select_collision(mat, e_in, sig.total, rng);
      const physics::SampleResult r = proc->sample(p, mat, rng, secondaries);
      if(r.survived)
        p.collided = true; // a surviving collision is a scatter
      const double dep = p.weight * r.energy_deposited;
      audit.deposited += dep;
      if(tallies_.deposition && r.energy_deposited > 0.0)
        tallies_.deposition->score(static_cast<std::size_t>(cell), p.weight,
                                   r.energy_deposited);
      if(!r.survived)
      {
        p.kill();
        break;
      }
    }

    // Energy cutoff OR deterministic weight floor: deposit the remainder
    // locally and stop. The weight floor terminates the shrinking-weight
    // swarm implicit capture creates (energy-conserving, so the strict V4
    // balance still holds); it never fires in analog mode.
    if(p.energy < cfg_.energy_cutoff || p.weight < cfg_.vr.weight_cutoff)
    {
      const double dep = p.weight * p.energy;
      audit.deposited += dep;
      if(tallies_.deposition)
        tallies_.deposition->score(static_cast<std::size_t>(cell), p.weight,
                                   p.energy);
      p.kill();
      break;
    }

    // Russian roulette on a low-weight survivor (expectation preserved;
    // the weight created or destroyed is booked into vr_delta, so the
    // driver's per-history audit stays exact with roulette on).
    if(cfg_.vr.roulette && p.weight < cfg_.vr.roulette_weight)
    {
      if(rng.next_double() < cfg_.vr.roulette_survival)
      {
        const double w_old = p.weight;
        p.weight /= cfg_.vr.roulette_survival;
        audit.vr_delta += (p.weight - w_old) * p.energy;
      }
      else
      {
        audit.vr_delta -= p.weight * p.energy;
        p.kill();
        break;
      }
    }
  }

  return audit;
}

} // namespace nse::transport
