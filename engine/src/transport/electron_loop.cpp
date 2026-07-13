#include "nse/transport/electron_loop.hpp"

#include "nse/core/constants.hpp"
#include "nse/data/material.hpp"
#include "nse/geometry/surface.hpp"

#include <cmath>
#include <stdexcept>
#include <utility>

namespace nse::transport
{

ElectronLoop::ElectronLoop(const geometry::Navigator &nav, LoopConfig cfg,
                           Tallies tallies)
    : nav_(nav), cfg_(std::move(cfg)), tallies_(tallies)
{
  static_assert(kBoundaryBump > 100.0 * geometry::kSurfaceTolerance);
  if(!(cfg_.electron_f_max > 0.0 && cfg_.electron_f_max < 1.0))
    throw std::invalid_argument(
        "ElectronLoop: electron_f_max must be in (0, 1)");
}

int ElectronLoop::traverse_void(Particle &p) const
{
  // Identical semantics to TransportLoop::traverse_void (documented there):
  // unclaimed space is vacuum — an electron flies it in free flight with
  // zero loss (nothing to slow down in) and re-enters geometry ahead, or
  // truly escapes. Duplicated rather than shared: both loops are hot paths
  // kept deliberately small and separate (U1).
  for(int hop = 0; hop < kMaxVoidHops; ++hop)
  {
    const core::Vec3 probe = p.position + p.direction * kBoundaryBump;
    const int cell = nav_.find_cell(probe);
    if(cell != geometry::Navigator::kOutside)
      return cell;
    const double d_entry = nav_.distance_to_boundary(probe, p.direction);
    if(!std::isfinite(d_entry))
      return geometry::Navigator::kOutside;
    p.position = probe + p.direction * d_entry;
  }
  return geometry::Navigator::kOutside;
}

void ElectronLoop::terminate(Particle &p, int cell, random::Rng &rng,
                             ParticleStack &secondaries, StepAudit &audit) const
{
  // Sub-cutoff / range-exhausted remainder deposits locally (U3: every
  // MeV is a per-step deposit, a terminal deposit, or escaped).
  const double dep = p.weight * p.energy;
  if(dep > 0.0)
  {
    audit.deposited += dep;
    if(tallies_.deposition)
      tallies_.deposition->score(static_cast<std::size_t>(cell), p.weight,
                                 p.energy);
  }

  // W4: a stopped positron annihilates at the end of its transported path
  // — two back-to-back 511 keV photons, isotropic axis, weight and history
  // inherited. This spends the 2 m_e c^2 budget the driver booked at
  // emission; the photons' own transport closes the books.
  if(p.type == ParticleType::positron)
  {
    Particle photon = p;
    photon.type = ParticleType::photon;
    photon.alive = true;
    photon.collided = true;
    photon.energy = core::kElectronMassMeV;
    photon.direction = rng.isotropic_direction();
    secondaries.push(photon);
    photon.direction = -photon.direction;
    secondaries.push(photon);
  }

  p.kill();
}

StepAudit ElectronLoop::transport(Particle &p, random::Rng &rng,
                                  ParticleStack &secondaries) const
{
  StepAudit audit;

  // The positron's annihilation budget escapes WITH it (U3): an escaping
  // positron still carries the two 511 keV photons it never emitted.
  const double rest_budget =
      p.type == ParticleType::positron ? 2.0 * core::kElectronMassMeV : 0.0;

  int cell = nav_.find_cell(p.position);
  if(cell == geometry::Navigator::kOutside)
  {
    // Born in unclaimed space: vacuum — fly into the geometry if any lies
    // ahead, otherwise the particle escapes untouched.
    cell = traverse_void(p);
    if(cell == geometry::Navigator::kOutside)
    {
      audit.escaped += p.weight * (p.energy + rest_budget);
      p.kill();
      return audit;
    }
  }

  while(p.alive)
  {
    // Terminal check first: it needs no material query, so a sub-cutoff
    // source particle deposits (and a positron annihilates) at its birth
    // point even in an unbound material.
    if(p.energy <= cfg_.energy_cutoff)
    {
      terminate(p, cell, rng, secondaries, audit);
      break;
    }

    const data::Material &mat = *nav_.material(cell);
    if(!mat.is_electron_bound())
      throw std::logic_error("ElectronLoop: material '" + mat.name() +
                             "' was not bind_electron()-ed");

    // Residual range down to the cutoff, and the f_max fractional-energy
    // step from the range table (pure accuracy/perf knob in E1: nothing
    // depends on step size until E3's multiple scattering).
    const double r_here = mat.electron_csda_range(p.energy);
    const double r_res = r_here - mat.electron_csda_range(cfg_.energy_cutoff);
    const double e_frac = p.energy * (1.0 - cfg_.electron_f_max);
    const double ds_frac = e_frac <= cfg_.energy_cutoff
                               ? r_res
                               : r_here - mat.electron_csda_range(e_frac);
    // Taking the full residual range is terminal by construction — don't
    // re-derive that from the post-step energy, where a rounding ulp above
    // the cutoff would leave a zero-length next step.
    const bool to_cutoff = r_res <= ds_frac;
    double ds = to_cutoff ? r_res : ds_frac;

    const double d_bound =
        nav_.distance_to_boundary(p.position, p.direction, cell);

    // On the outermost boundary heading outward, d_bound is +inf (same
    // Navigator contract corner as the photon loop): probe one bump ahead
    // and escape now rather than depositing at a point outside geometry.
    if(!std::isfinite(d_bound) &&
       nav_.find_cell(p.position + p.direction * kBoundaryBump) ==
           geometry::Navigator::kOutside)
    {
      audit.escaped += p.weight * (p.energy + rest_budget);
      p.kill();
      break;
    }

    const bool to_boundary = d_bound <= ds;
    if(to_boundary)
      ds = d_bound;

    // Move in a straight line, scoring track length at the pre-step
    // energy (the photon loop's convention).
    p.position += p.direction * ds;
    if(tallies_.flux)
      tallies_.flux->score(static_cast<std::size_t>(cell), p.weight, ds,
                           p.energy);

    // Continuous energy loss by range inversion; the difference deposits
    // in this cell. ds <= r_res keeps the argument at or above the
    // cutoff's range, so E_new lands in [E_cut, E) by construction.
    const double e_new = mat.electron_energy_at_range(r_here - ds);
    const double dep = p.weight * (p.energy - e_new);
    audit.deposited += dep;
    if(tallies_.deposition && dep > 0.0)
      tallies_.deposition->score(static_cast<std::size_t>(cell), p.weight,
                                 p.energy - e_new);
    p.energy = e_new;

    if(to_boundary)
    {
      // Cross into whatever lies ahead — the next cell directly, or across
      // unclaimed vacuum in free flight. Nothing ahead = escape, kinetic
      // energy plus any unspent annihilation budget (U3, edge_cases.txt).
      const int next = traverse_void(p);
      if(next == geometry::Navigator::kOutside)
      {
        audit.escaped += p.weight * (p.energy + rest_budget);
        p.kill();
        break;
      }
      cell = next;
      continue;
    }

    if(to_cutoff || p.energy <= cfg_.energy_cutoff)
    {
      terminate(p, cell, rng, secondaries, audit);
      break;
    }
  }

  return audit;
}

} // namespace nse::transport
