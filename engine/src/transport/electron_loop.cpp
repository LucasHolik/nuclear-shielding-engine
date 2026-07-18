#include "nse/transport/electron_loop.hpp"

#include "nse/core/constants.hpp"
#include "nse/data/material.hpp"
#include "nse/geometry/surface.hpp"
#include "nse/physics/kinematics.hpp"

#include <cmath>
#include <numbers>
#include <stdexcept>
#include <utility>

namespace nse::transport
{

ElectronLoop::ElectronLoop(const geometry::Navigator &nav, LoopConfig cfg,
                           Tallies tallies,
                           const physics::ElectronProcessManager *epm)
    : nav_(nav), cfg_(std::move(cfg)), tallies_(tallies), epm_(epm)
{
  static_assert(kBoundaryBump > 100.0 * geometry::kSurfaceTolerance);
  if(!(cfg_.electron_f_max > 0.0 && cfg_.electron_f_max < 1.0))
    throw std::invalid_argument(
        "ElectronLoop: electron_f_max must be in (0, 1)");
  // Class II thresholds must sit above the transport cutoff (a delta ray or
  // brems photon at the cutoff is indistinguishable from the continuous
  // floor); +inf (the E1 A/B mode) is always valid.
  if(std::isfinite(cfg_.electron_w_cut) &&
     !(cfg_.electron_w_cut > cfg_.energy_cutoff))
    throw std::invalid_argument("ElectronLoop: electron_w_cut must exceed "
                                "energy_cutoff");
  if(std::isfinite(cfg_.electron_k_cut) &&
     !(cfg_.electron_k_cut > cfg_.energy_cutoff))
    throw std::invalid_argument("ElectronLoop: electron_k_cut must exceed "
                                "energy_cutoff");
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
    if(cfg_.electron_ms && !mat.is_scattering_bound())
      throw std::logic_error(
          "ElectronLoop: multiple scattering enabled but material '" +
          mat.name() + "' was not bound with an MsConfig (bind_electron ms)");
    // E4 mixed elastic: the soft cone only exists as a *pair* with the
    // discrete hard channel. Running a mixed-bound material without MS, with
    // the Highland model (full-sphere, knows nothing of mu_cut), or without
    // a process manager to fire the hard events would silently drop the
    // large-angle tail — a physics error, not a mode.
    if(mat.is_mixed_elastic_bound() &&
       (!cfg_.electron_ms ||
        cfg_.electron_ms_model != MsModel::goudsmit_saunderson ||
        epm_ == nullptr))
      throw std::logic_error(
          "ElectronLoop: material '" + mat.name() +
          "' has a mixed-elastic binding (MsConfig::mu_cut); it requires "
          "electron_ms on, the Goudsmit-Saunderson model, and a wired "
          "ElectronProcessManager (hard elastic events)");

    // Continuous stepping uses the RESTRICTED range table (soft loss only);
    // it equals the total range when the Material was bound at +inf
    // thresholds, so E1 runs are bit-for-bit unchanged. Residual range down
    // to the cutoff, and the f_max fractional-energy step (pure accuracy/perf
    // knob until E3's multiple scattering).
    const double r_here = mat.electron_restricted_range(p.energy);
    const double r_res =
        r_here - mat.electron_restricted_range(cfg_.energy_cutoff);
    const double e_frac = p.energy * (1.0 - cfg_.electron_f_max);
    const double ds_frac = e_frac <= cfg_.energy_cutoff
                               ? r_res
                               : r_here - mat.electron_restricted_range(e_frac);
    // Taking the full residual range is terminal by construction — don't
    // re-derive that from the post-step energy, where a rounding ulp above
    // the cutoff would leave a zero-length next step.
    enum class Stop
    {
      cont,
      cutoff,
      boundary,
      hard
    };
    double ds = ds_frac;
    Stop stop = Stop::cont;
    if(r_res <= ds_frac)
    {
      ds = r_res;
      stop = Stop::cutoff;
    }

    // Step-size control (E3, D-E3-3): cap the path length so the multiple-
    // scattering theory folds a modest deflection into one step. s_max is a
    // number of transport mean free paths; the cap is inert with MS off.
    if(cfg_.electron_ms)
    {
      const double sig_tr = mat.electron_sigma_transport(p.energy);
      if(sig_tr > 0.0 && std::isfinite(cfg_.electron_s_max))
      {
        const double ds_ms = cfg_.electron_s_max / sig_tr;
        if(ds_ms < ds)
        {
          ds = ds_ms;
          stop = Stop::cont;
        }
      }
    }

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

    if(d_bound <= ds)
    {
      ds = d_bound;
      stop = Stop::boundary;
    }

    // Class II hard-event free path (E2), sampled at the STEP-START energy
    // (the f_max cap bounds the per-step cross-section drift; W3). Only when
    // a hard-event set is wired AND the material has open hard channels here
    // — otherwise no RNG is drawn, so E1 runs keep their exact stream.
    const double sigma_hard =
        epm_ != nullptr ? epm_->sigma_hard_total(mat, p.energy) : 0.0;
    if(sigma_hard > 0.0)
    {
      const double d_hard = rng.exponential_free_path(sigma_hard);
      if(d_hard < ds)
      {
        ds = d_hard;
        stop = Stop::hard;
      }
    }

    // Advance over the step. MS off: E1/E2's straight-line move, no MS RNG
    // drawn (bit-for-bit). MS on: apply the step's net angular deflection via
    // the random-hinge mechanics (E3, D-E3-4). An INTERIOR step splits the
    // path at a uniform hinge and rotates the direction between the two
    // sub-moves (correct longitudinal + transverse moments). A boundary-
    // limited step moves straight to the boundary — keeping the crossing point
    // exact — and rotates only the OUTGOING direction; the sub-move split
    // across the face is the named E3 imperfection E4 fixes.
    if(cfg_.electron_ms)
    {
      const double cos_t =
          cfg_.electron_ms_model == MsModel::highland
              ? mat.sample_highland_deflection_cos(p.energy, ds, rng)
              : mat.sample_ms_deflection_cos(p.energy, ds, rng);
      const double phi = 2.0 * std::numbers::pi * rng.next_double();
      if(stop == Stop::boundary)
      {
        p.position += p.direction * ds;
        p.direction = physics::rotate_direction(p.direction, cos_t, phi);
      }
      else
      {
        const double tau = ds * rng.next_double();
        p.position += p.direction * tau;
        p.direction = physics::rotate_direction(p.direction, cos_t, phi);
        p.position += p.direction * (ds - tau);
      }
    }
    else
    {
      p.position += p.direction * ds;
    }
    // Score track length at the pre-step energy (the photon loop's convention).
    if(tallies_.flux)
      tallies_.flux->score(static_cast<std::size_t>(cell), p.weight, ds,
                           p.energy);

    // Continuous (restricted) energy loss by range inversion; the difference
    // deposits in this cell. ds <= r_res keeps the argument at or above the
    // cutoff's range, so E_new lands in [E_cut, E) by construction.
    const double e_new = mat.electron_energy_at_restricted_range(r_here - ds);
    const double dep = p.weight * (p.energy - e_new);
    audit.deposited += dep;
    if(tallies_.deposition && dep > 0.0)
      tallies_.deposition->score(static_cast<std::size_t>(cell), p.weight,
                                 p.energy - e_new);
    p.energy = e_new;

    // MS interior steps can nudge the particle across a nearby face (the
    // documented E3 hinge-straddle imperfection, E4's job): re-resolve the
    // cell from the landed position so the geometry state stays valid before
    // the next step's distance_to_boundary. A landing in unclaimed space is a
    // free-flight escape/void-crossing, exactly as a boundary step handles it.
    if(cfg_.electron_ms && stop != Stop::boundary && p.alive)
    {
      int here = nav_.find_cell(p.position);
      if(here == geometry::Navigator::kOutside)
        here = traverse_void(p);
      if(here == geometry::Navigator::kOutside)
      {
        audit.escaped += p.weight * (p.energy + rest_budget);
        p.kill();
        break;
      }
      cell = here;
    }

    if(stop == Stop::boundary)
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

    if(stop == Stop::hard)
    {
      // Fire the selected hard event at the step-end energy: it pushes the
      // delta / brems / cascade secondaries onto the shared stack and books
      // its local deposit (the primary's energy loss is split exactly, V4).
      // A null selection (hard xs vanished over the step) simply fizzles —
      // the electron continues, like a delta-tracking null collision.
      if(const physics::ElectronProcess *proc =
             epm_->select(mat, p.energy, rng))
      {
        const double local = proc->sample(p, mat, rng, secondaries);
        if(local > 0.0)
        {
          audit.deposited += p.weight * local;
          if(tallies_.deposition)
            tallies_.deposition->score(static_cast<std::size_t>(cell), p.weight,
                                       local);
        }
      }
      continue;
    }

    if(stop == Stop::cutoff || p.energy <= cfg_.energy_cutoff)
    {
      terminate(p, cell, rng, secondaries, audit);
      break;
    }
  }

  return audit;
}

} // namespace nse::transport
