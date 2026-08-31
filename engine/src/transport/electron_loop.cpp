#include "nse/transport/electron_loop.hpp"

#include "nse/core/constants.hpp"
#include "nse/data/material.hpp"
#include "nse/data/soft_loss_sampler.hpp"
#include "nse/geometry/surface.hpp"
#include "nse/physics/kinematics.hpp"

#include <array>
#include <cassert>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <utility>

namespace nse::transport
{

namespace
{

// THE RECORDER IS REACHED THROUGH ONE NULL CHECK AND NOTHING ELSE (G4-D1):
// `record_vertex` is called once per scored sub-move, and CLAUDE.md's hot-path
// rule allows a virtual call per COLLISION and forbids one per flight step.
//
// Spelled here rather than shared with the flight loop's three members, on
// traverse_void's precedent one file over ("duplicated rather than shared:
// both loops are hot paths kept deliberately small and separate", U1) - and
// because the alternative would put them in transport_loop.hpp, which is a
// third seam edited for three lines of null check.
inline void begin_track(const Instrumentation &instr, const Particle &p)
{
  if(instr.tracks)
    instr.tracks->begin_track(p);
}

inline void record_vertex(const Instrumentation &instr,
                          const core::Vec3 &position, double energy)
{
  if(instr.tracks)
    instr.tracks->vertex(position, energy);
}

inline void end_track(const Instrumentation &instr, TrackEnd reason)
{
  if(instr.tracks)
    instr.tracks->end_track(reason);
}

} // namespace

ElectronLoop::ElectronLoop(const geometry::Navigator &nav, LoopConfig cfg,
                           Tallies tallies,
                           const physics::ElectronProcessManager *epm,
                           Instrumentation instr)
    : nav_(nav), cfg_(std::move(cfg)), tallies_(tallies), instr_(instr),
      epm_(epm), species_flux_(tallies.flux_electron),
      species_mesh_(tallies.mesh_electron)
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
  // E5 (D-E5-1): boundary-faithful stepping is a property OF the MS hinge;
  // without MS the straight-line loop's d_bound cap is already exact, so
  // requesting the switch there is a configuration error, not a no-op.
  if(cfg_.electron_exact_boundaries && !cfg_.electron_ms)
    throw std::invalid_argument(
        "ElectronLoop: electron_exact_boundaries requires electron_ms "
        "(there is no MS step to make boundary-faithful)");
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

  // THE LOOP OWNS THE TRACK (G4-D3): one track per particle, from the moment
  // this call receives it to the moment it dies. The capacity gate is
  // `p.history`, read off the particle we are already holding, so no driver is
  // involved and which tracks exist is a function of the history index and the
  // caps and of nothing else.
  begin_track(instr_, p);
  // ONE local for the end reason, and ONE end_track() per place control
  // actually leaves (G4-D7). This loop has SEVEN exits - the early return
  // below and SIX `break`s out of `while(p.alive)`. The sixth break is the one
  // G4b's own count missed, and it is the one exit that was not a `break` at
  // all until this fix: a hard event can destroy the primary inside
  // `proc->sample()`, and the loop used to leave through the `while(p.alive)`
  // condition itself, naming no reason (see the Stop::hard branch below).
  // `unknown` is never a recorded value: end_track()'s Debug assertion turns
  // an exit that forgot to name itself into a failing test rather than a wrong
  // colour in G6.
  TrackEnd reason = TrackEnd::unknown;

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
      // The one exit that is not a `break`, and it needs the close as much as
      // the five that are: a track begun and never ended poisons the recorder's
      // merge door for the rest of the chunk, deliberately.
      end_track(instr_, TrackEnd::escaped);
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
      reason = TrackEnd::cutoff;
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

    // Boundary distance along the incoming direction. Legacy (E3/E4) mode
    // caps the step with it pre-emptively; exact mode (E5, D-E5-1) uses it
    // only as the first sub-move's trace — the step length is chosen without
    // the cap and truncated at the first face actually crossed.
    const bool exact = cfg_.electron_exact_boundaries;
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
      reason = TrackEnd::escaped;
      break;
    }

    if(!exact && d_bound <= ds)
    {
      ds = d_bound;
      stop = Stop::boundary;
    }

    // Class II hard-event free path (E2), sampled at the STEP-START energy
    // (the f_max cap bounds the per-step cross-section drift; W3). Only when
    // a hard-event set is wired AND the material has open hard channels here
    // — otherwise no RNG is drawn, so E1 runs keep their exact stream. The
    // total is type-aware since E5 (in-flight annihilation is positron-only,
    // D-E5-3).
    const double sigma_hard =
        epm_ != nullptr ? epm_->sigma_hard_total(mat, p.energy, p.type) : 0.0;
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
    // drawn (bit-for-bit). MS on, legacy mode: apply the step's net angular
    // deflection via the random-hinge mechanics (E3, D-E3-4). An INTERIOR
    // step splits the path at a uniform hinge and rotates the direction
    // between the two sub-moves (correct longitudinal + transverse moments).
    // A boundary-limited step moves straight to the boundary — keeping the
    // crossing point exact — and rotates only the OUTGOING direction; the
    // sub-move split across the face is the named E3 imperfection E5 fixes.
    // MS on, EXACT mode (E5, D-E5-1, the interrupted random hinge): pick the
    // hinge FIRST, ray-trace each straight sub-move against the Navigator,
    // and truncate the step at the first face crossed — booking only the
    // path actually walked in this cell. The deflection (sampled for the
    // FULL intended s — the documented second-order trade on truncated
    // steps) is drawn lazily at a REACHED hinge only, so a step cut before
    // its hinge draws no MS RNG at all.
    double traversed = ds;
    bool crossed = false;

    // THE MESH IS SCORED PER STRAIGHT SUB-MOVE, NOT ALONG THE CHORD (G3-D8),
    // and this is the one place in the stage where the obvious wiring is
    // silently WRONG rather than merely imprecise. With multiple scattering on,
    // a condensed-history step is not a straight line: the random hinge splits
    // it into two straight sub-moves with a rotation between them. A mesh
    // handed (step start, step end, traversed) would lay the whole path length
    // along the CHORD - through voxels the electron never entered, and not
    // through ones it did - and NOTHING ELSE IN THE SUITE WOULD NOTICE, because
    // the total would still balance: the length is right and only its placement
    // is wrong, which is exactly the class of defect a heatmap exists to show
    // and a scalar tally cannot.
    //
    // So the four move shapes each record what they actually walked, and they
    // are all one or two straight moves whose lengths sum to `traversed`: MS
    // off (one), legacy interior (two), legacy boundary-limited (one), exact
    // mode (one when the face comes before the hinge, two otherwise). Recorded
    // rather than scored inline so the scoring sits with the flux tally's,
    // below, at the same step-start energy - and recorded only when a mesh or a
    // recorder is actually wired, so a run without either pays one predictable
    // branch.
    //
    // AND THE TRACK RECORDER CONSUMES THE SAME ARRAY (G4-D10), WHICH IS THE ONE
    // PLACE IN G4 WHERE THE OBVIOUS WIRING IS SILENTLY WRONG. A polyline built
    // per STEP has the identical defect the paragraph above describes and a
    // worse consequence, because the picture IS the output: the drawn track
    // would cut the corner the electron turned, and every total would still
    // balance. G4 therefore WIDENS THIS GATE rather than adding a push of its
    // own - no new decomposition, no second definition of what the four move
    // shapes are, and the two-sub-move assertion below keeps covering both
    // consumers. A commit that added its own step-level push instead would be
    // re-introducing a defect this project has already paid to find.
    struct SubMove
    {
      core::Vec3 origin;
      core::Vec3 direction;
      double length;
    };
    std::array<SubMove, 2> moves{};
    std::size_t move_count = 0;
    const bool mesh_wired =
        tallies_.mesh != nullptr || species_mesh_ != nullptr;
    const bool moves_wanted = mesh_wired || instr_.tracks != nullptr;
    const auto note = [&](const core::Vec3 &origin, double length) {
      if(!moves_wanted)
        return;
      // TWO IS A PROPERTY OF THE FOUR MOVE SHAPES ABOVE, NOT OF THIS LAMBDA,
      // and a fifth shape that noted three sub-moves would run off the end of
      // a stack array in Release with nothing to say so. Asserted rather than
      // bounds-checked: the bound is a fact about the branches a few lines
      // down, so the Debug leg is where it belongs (the same footing as the
      // exact-mode landing assertion below).
      assert(move_count < moves.size() &&
             "ElectronLoop: a step recorded more straight sub-moves than the "
             "four move shapes can produce - grow `moves` with it (G3-D8)");
      moves[move_count++] = {origin, p.direction, length};
    };

    if(cfg_.electron_ms && exact)
    {
      const double tau = ds * rng.next_double();
      if(d_bound <= tau)
      {
        // Face before the hinge: end the step exactly on it, undeflected.
        note(p.position, d_bound);
        p.position += p.direction * d_bound;
        traversed = d_bound;
        crossed = true;
      }
      else
      {
        note(p.position, tau);
        p.position += p.direction * tau;
        const double cos_t =
            cfg_.electron_ms_model == MsModel::highland
                ? mat.sample_highland_deflection_cos(p.energy, ds, rng)
                : mat.sample_ms_deflection_cos(p.energy, ds, rng);
        const double phi = 2.0 * std::numbers::pi * rng.next_double();
        p.direction = physics::rotate_direction(p.direction, cos_t, phi);
        const double rest = ds - tau;
        const double d2 =
            nav_.distance_to_boundary(p.position, p.direction, cell);
        if(d2 <= rest)
        {
          note(p.position, d2);
          p.position += p.direction * d2;
          traversed = tau + d2;
          crossed = true;
        }
        else
        {
          note(p.position, rest);
          p.position += p.direction * rest;
        }
      }
    }
    else if(cfg_.electron_ms)
    {
      const double cos_t =
          cfg_.electron_ms_model == MsModel::highland
              ? mat.sample_highland_deflection_cos(p.energy, ds, rng)
              : mat.sample_ms_deflection_cos(p.energy, ds, rng);
      const double phi = 2.0 * std::numbers::pi * rng.next_double();
      if(stop == Stop::boundary)
      {
        note(p.position, ds);
        p.position += p.direction * ds;
        p.direction = physics::rotate_direction(p.direction, cos_t, phi);
      }
      else
      {
        const double tau = ds * rng.next_double();
        note(p.position, tau);
        p.position += p.direction * tau;
        p.direction = physics::rotate_direction(p.direction, cos_t, phi);
        note(p.position, ds - tau);
        p.position += p.direction * (ds - tau);
      }
    }
    else
    {
      note(p.position, ds);
      p.position += p.direction * ds;
    }
    // Score track length at the pre-step energy (the photon loop's
    // convention); exact mode books only the traversed part of the step.
    if(tallies_.flux)
      tallies_.flux->score(static_cast<std::size_t>(cell), p.weight, traversed,
                           p.energy);
    if(species_flux_)
      species_flux_->score(static_cast<std::size_t>(cell), p.weight, traversed,
                           p.energy);
    // The same step, spatially: each sub-move with its OWN origin, its own
    // direction and its own length, at the same step-start energy.
    for(std::size_t m = 0; m < move_count; ++m)
    {
      if(tallies_.mesh)
        tallies_.mesh->score(moves[m].origin, moves[m].direction,
                             moves[m].length, p.energy, p.weight);
      if(species_mesh_)
        species_mesh_->score(moves[m].origin, moves[m].direction,
                             moves[m].length, p.energy, p.weight);
    }
    // ...and the same step as POLYLINE VERTICES, one per sub-move (G4-D10),
    // at the same step-start energy the two estimators just used - which lands
    // on each sub-move's ENDPOINT and so belongs to the sub-move ARRIVING
    // there (G4-D5 as corrected in track_recorder.hpp; the range inversion
    // below is what makes the NEXT step's vertices carry a lower one).
    //
    // THE ENDPOINT IS RECOMPUTED FROM THE SUB-MOVE, AND IT IS THE SAME BITS.
    // note() runs BEFORE the move, so it cannot record where the move landed;
    // `origin + direction * length` is the very expression the advance above
    // evaluated (`p.position += p.direction * len` is `origin + direction *
    // len` component for component), so the two agree exactly rather than
    // nearly. That is a claim rather than an assumption, so the Debug leg
    // checks it on every step of every electron case: the LAST sub-move must
    // land on the position the step actually left the particle at.
    for(std::size_t m = 0; m < move_count; ++m)
      record_vertex(instr_,
                    moves[m].origin + moves[m].direction * moves[m].length,
                    p.energy);
    assert((move_count == 0 ||
            moves[move_count - 1].origin + moves[move_count - 1].direction *
                                               moves[move_count - 1].length ==
                p.position) &&
           "ElectronLoop: the last sub-move's endpoint is not where the step "
           "left the particle - the recorded polyline and the walked path have "
           "come apart (G4-D10)");

    // Continuous (restricted) energy loss by range inversion; the difference
    // deposits in this cell. traversed <= ds <= r_res keeps the argument at
    // or above the cutoff's range, so E_new lands in [E_cut, E) by
    // construction. Straggling (E5, D-E5-2): the deterministic soft loss is
    // replaced by the moment-matched sample — mean unchanged, variance
    // Omega2 * traversed — and the audit books the SAMPLED loss, so V4
    // closes per history by construction. No draw when the switch is off.
    double e_new = mat.electron_energy_at_restricted_range(r_here - traversed);
    if(cfg_.electron_straggling && e_new < p.energy && traversed > 0.0)
    {
      const double mean_loss = p.energy - e_new;
      const double variance =
          mat.electron_soft_loss_variance(p.energy) * traversed;
      const double loss = data::sample_soft_loss(
          mean_loss, variance, p.energy - cfg_.energy_cutoff, rng);
      e_new = p.energy - loss;
    }
    const double dep = p.weight * (p.energy - e_new);
    audit.deposited += dep;
    if(tallies_.deposition && dep > 0.0)
      tallies_.deposition->score(static_cast<std::size_t>(cell), p.weight,
                                 p.energy - e_new);
    p.energy = e_new;

    // MS interior steps in LEGACY mode can nudge the particle across a
    // nearby face (the documented E3 hinge-straddle imperfection):
    // re-resolve the cell from the landed position so the geometry state
    // stays valid before the next step's distance_to_boundary. A landing in
    // unclaimed space is a free-flight escape/void-crossing, exactly as a
    // boundary step handles it. In EXACT mode the sub-move tracing keeps
    // every landed position inside `cell` by construction, so the
    // re-resolution demotes to a Debug assertion (D-E5-1).
    if(cfg_.electron_ms && !exact && stop != Stop::boundary && p.alive)
    {
      int here = nav_.find_cell(p.position);
      if(here == geometry::Navigator::kOutside)
        here = traverse_void(p);
      if(here == geometry::Navigator::kOutside)
      {
        audit.escaped += p.weight * (p.energy + rest_budget);
        p.kill();
        reason = TrackEnd::escaped;
        break;
      }
      cell = here;
    }
    // An uncrossed endpoint within kSurfaceTolerance of a face may resolve
    // to the neighbour under the half-open find_cell convention; backing one
    // bump up the final sub-move (traversed inside `cell` by construction)
    // separates that benign face-grazing from a genuine straddle.
    assert((!exact || crossed || nav_.find_cell(p.position) == cell ||
            nav_.find_cell(p.position - p.direction * kBoundaryBump) == cell) &&
           "E5 exact-boundary mode: a completed step landed outside its "
           "cell");

    if(crossed || stop == Stop::boundary)
    {
      // Cross into whatever lies ahead — the next cell directly, or across
      // unclaimed vacuum in free flight. Nothing ahead = escape, kinetic
      // energy plus any unspent annihilation budget (U3, edge_cases.txt).
      const int next = traverse_void(p);
      if(next == geometry::Navigator::kOutside)
      {
        audit.escaped += p.weight * (p.energy + rest_budget);
        p.kill();
        reason = TrackEnd::escaped;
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
             epm_->select(mat, p.energy, p.type, rng))
      {
        const double local = proc->sample(p, mat, rng, secondaries);
        if(local > 0.0)
        {
          audit.deposited += p.weight * local;
          if(tallies_.deposition)
            tallies_.deposition->score(static_cast<std::size_t>(cell), p.weight,
                                       local);
        }
        // A HARD EVENT CAN DESTROY THE PRIMARY, AND THAT IS AN EXIT LIKE ANY
        // OTHER. In-flight annihilation (D-E5-3) kills the positron inside
        // sample() - the two photons carry the kinetic energy AND the 2 m_e
        // c^2 budget away, and the at-rest terminate() must not double-fire -
        // so the loop leaves through the `while(p.alive)` condition rather
        // than through a `break`. That is an exit that names no reason, and
        // G4-D7's whole mechanism is one local named immediately before each
        // exit: a wired recorder therefore closed the track as `unknown`,
        // which aborts a Debug run on end_track()'s assertion and is a wrong
        // colour in G6 in Release. Named here instead of left to the loop
        // condition; the `!p.alive` test is species-blind on purpose, so a
        // later process that kills its primary cannot re-open the hole.
        //
        // NOTHING ELSE MOVES: there is no code between here and the `continue`
        // below, so a dead primary took exactly this path already.
        if(!p.alive)
        {
          // A collision the primary did not survive - the flight loop's own
          // name for the same thing (`absorbed`), not `terminal_collision`,
          // which is the V2 every-collision-is-terminal mode.
          reason = TrackEnd::absorbed;
          break;
        }
      }
      continue;
    }

    if(stop == Stop::cutoff || p.energy <= cfg_.energy_cutoff)
    {
      terminate(p, cell, rng, secondaries, audit);
      reason = TrackEnd::cutoff;
      break;
    }
  }

  // The other close site (G4-D7): every `break` above lands here, having named
  // itself one line earlier.
  end_track(instr_, reason);
  return audit;
}

} // namespace nse::transport
