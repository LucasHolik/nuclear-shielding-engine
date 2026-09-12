#pragma once

// FlightLoop (hot path; SOLID relaxed) — the generic neutral-particle
// history/flight-step inner loop, extracted from the photon TransportLoop at
// Phase 8 N2 (D11 / N2-D1). It is an IMPLEMENTATION DETAIL behind the
// transport seam: this header lives under engine/src/, is NOT installed under
// include/, and is included only by the two loop translation units that
// instantiate it. Public callers see `TransportLoop` (the photon
// instantiation) and `NeutronLoop` (the neutron instantiation), whose public
// headers, names and constructors are unchanged / minted fresh — the seam
// does not move.
//
// The loop consumes its physics set through a compile-time `Physics` policy
// (zero virtuals added to the flight step; everything binds at instantiation).
// The policy carries the only genuine per-species differences (N2-D1):
//   * the flight-step Sigma_t source (photon = manager macro_xs sum; neutron
//     = the flat material union-grid lookup);
//   * the termination rule (photon = E < energy_cutoff; neutron = the
//     data-window floor, with no E_cut);
//   * collision sampling (photon = Process/select; neutron = the joint
//     (nuclide, channel) draw with the D10 Q ledger).
// Everything else — void traversal, boundary/void geometry, the importance
// split/roulette block, implicit capture with expected-value secondaries,
// low-weight roulette, the weight floor, tally scoring, StepAudit bookkeeping
// — is SHARED VERBATIM. That sharing is the point (D12: variance reduction
// applies to neutrons because the loop is literally the same code).

#include "nse/geometry/navigator.hpp"
#include "nse/geometry/surface.hpp"
#include "nse/random/rng.hpp"
#include "nse/transport/particle.hpp"
#include "nse/transport/particle_stack.hpp"
#include "nse/transport/transport_loop.hpp" // WeightControl/LoopConfig/Tallies/StepAudit

#include <cmath>
#include <stdexcept>
#include <utility>

namespace nse::transport::detail
{

// The {total, absorption, scatter} macroscopic split a Physics policy reports
// at a collision. Species-neutral (the photon ProcessManager::Sigmas and the
// neutron roster walk both produce this shape).
struct FlightSigmas
{
  double total = 0.0;
  double absorption = 0.0;
  double scatter = 0.0;
};

// The outcome of ONE sampled collision (analog, or one half of implicit
// capture): the locally deposited (unweighted) energy, the D10 Q-ledger term
// the reaction released (photon/electron: always 0), and whether the primary
// survives. The loop applies the particle weight and books all three.
struct CollisionOutcome
{
  double energy_deposited = 0.0;
  double q_released = 0.0;
  bool survived = false;
};

template <class Physics> class FlightLoop
{
public:
  // `instr` (Phase 9 G4) is the instrument wiring: null by default, so a run
  // that asks for no track pays one predictable branch per scored move and
  // nothing else. The pushes are G4b's T4 and they must move no number and no
  // RNG stream - which is what the A/B in test_instrumentation_wiring.cpp
  // asserts, arm against arm, for exactly this loop.
  FlightLoop(const geometry::Navigator &nav, Physics physics, LoopConfig cfg,
             Tallies tallies, Instrumentation instr = {})
      : nav_(nav), phys_(std::move(physics)), cfg_(std::move(cfg)),
        tallies_(tallies), instr_(instr),
        species_flux_(phys_.species_flux_slot(tallies)),
        species_mesh_(phys_.species_mesh_slot(tallies))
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
            "FlightLoop: importances must have one entry per cell");
      for(double v : imp)
        if(!(v > 0.0) || !std::isfinite(v))
          throw std::invalid_argument(
              "FlightLoop: importances must be finite and > 0");
    }
  }

  StepAudit transport(Particle &p, random::Rng &rng,
                      ParticleStack &secondaries) const
  {
    StepAudit audit;

    // THE LOOP OWNS THE TRACK (G4-D3): one track per particle, from the moment
    // this call receives it to the moment it dies. No driver is involved and
    // there is no begin_history() - the capacity gate is `p.history`, read off
    // the particle we are already holding, so which tracks exist is a function
    // of the history index and the caps and of nothing else. The entry
    // position and energy are the track's first vertex.
    begin_track(p);
    // ONE local for the end reason, and ONE end_track() per place control
    // actually leaves (G4-D7). This loop has TEN exits - the early return
    // below and NINE `break`s out of `while(p.alive)` - and ten hand-written
    // end_track() calls would be ten chances to name the wrong reason silently
    // in a field no total can check. `unknown` is never a recorded value: the
    // Debug assertion in end_track() turns an exit that forgot to name itself
    // into a failing test rather than a wrong colour in G6.
    TrackEnd reason = TrackEnd::unknown;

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
        // The one exit that is not a `break`, and it needs the close as much
        // as the nine that are: a track begun and never ended poisons the
        // recorder's merge door for the rest of the chunk, deliberately.
        end_track(TrackEnd::escaped);
        return audit;
      }
    }

    while(p.alive)
    {
      const data::Material &mat = *nav_.material(cell);

      // Termination on ENTRY (N2-D6): a neutron reaching a material whose
      // data-window floor is above its energy deposits locally and dies; one
      // above the window ceiling is a configuration error (the policy throws).
      // Photons use their configured cutoff here, including tracks born
      // below it. Both policies stop before cross-section lookup or flight.
      if(phys_.terminate_on_entry(mat, p.energy))
      {
        deposit_locally(audit, p, cell);
        p.kill();
        reason = TrackEnd::cutoff; // a material's data window is a floor
        break;
      }

      // Flight step: the free path needs ONLY the total (N2-D1). The
      // {absorption, scatter} split is computed in the collision branch below.
      const double sigma_total = phys_.flight_sigma_total(mat, p.energy);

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
      // lands outside, the particle is leaving now — escape it rather than
      // forcing a spurious in-medium collision at a point already outside the
      // geometry. The probe costs one find_cell, but only on the rare
      // infinite-d_bound branch, so the common flight step stays untouched.
      if(!std::isfinite(d_bound) &&
         nav_.find_cell(p.position + p.direction * kBoundaryBump) ==
             geometry::Navigator::kOutside)
      {
        escape(audit, p);
        reason = TrackEnd::escaped;
        break;
      }

      const double d = std::min(d_coll, d_bound);

      if(!std::isfinite(d))
      {
        // No collision and no boundary (void, travelling parallel to the
        // slabs): the particle leaves to infinity.
        audit.escaped += p.weight * p.energy;
        p.kill();
        reason = TrackEnd::escaped;
        break;
      }

      // Move, scoring track length in this cell — both the species-blind flux
      // and this loop's own species slot (N5-D2; the slot was resolved once at
      // construction, so this is one extra null-check, no ParticleType branch).
      //
      // THE MESH TAKES THE SAME MOVE AS A SEGMENT (G3-D2): the pre-move
      // position, the direction, and `d` ITSELF — not the endpoint. Handing it
      // (p0, p1) would make it recover the length as |p1 - p0|, which differs
      // from `d` in its last ulps, and the identity M6 rests on — the mesh's
      // total scored length equals the flux tally's total track length — could
      // then only ever be asserted to a tolerance. The loop passes what it
      // already holds and nothing is recomputed. `from` is captured
      // unconditionally: three doubles beside a find_cell and an exponential
      // draw, and taking it inside the branch would mean reconstructing an
      // origin rather than remembering one.
      const core::Vec3 from = p.position;
      p.position += p.direction * d;
      if(tallies_.flux)
        tallies_.flux->score(static_cast<std::size_t>(cell), p.weight, d,
                             p.energy);
      if(species_flux_)
        species_flux_->score(static_cast<std::size_t>(cell), p.weight, d,
                             p.energy);
      if(tallies_.mesh)
        tallies_.mesh->score(from, p.direction, d, p.energy, p.weight);
      if(species_mesh_)
        species_mesh_->score(from, p.direction, d, p.energy, p.weight);
      // AND THE SAME MOVE AS ONE POLYLINE VERTEX (G4-D4, G4-D5). A vertex is
      // the end of a SCORED move - this site and no other, so the recorded
      // segments are exactly the segments the flux tally just booked. The
      // energy pushed with it is the one the score just used, which lands on
      // the move's ENDPOINT and so belongs to the segment ARRIVING there:
      // G4-D5 says "a segment's energy is its FIRST vertex's" and is one off,
      // corrected at the vertex's own definition in track_recorder.hpp and
      // pinned against a binned flux tally. The loop's other position
      // assignments -
      // traverse_void's hops and the split copy's boundary bump - are NOT
      // vertices: each moves the particle along its current direction with no
      // rotation before the next scored move, so every skipped position lies
      // ON the segment between the two recorded vertices that bracket it and
      // the polyline stays geometrically exact.
      record_vertex(p);

      if(d_bound <= d_coll)
      {
        // Boundary reached first: cross into whatever lies ahead — the next
        // cell directly, or across any stretch of unclaimed vacuum first.
        const int next = traverse_void(p);
        if(next == geometry::Navigator::kOutside)
        {
          escape(audit, p);
          reason = TrackEnd::escaped;
          break;
        }

        // Geometry splitting / roulette (D7): applied generically at the one
        // place the loop detects a cell change, exactly like the rest of the
        // WeightControl policy — no per-process code, and it carries over to
        // neutrons unchanged (D12).
        if(!cfg_.vr.importances.empty())
        {
          const double ratio =
              cfg_.vr.importances[static_cast<std::size_t>(next)] /
              cfg_.vr.importances[static_cast<std::size_t>(cell)];
          // Check the actual crossing, not global extrema: a graded sequence
          // may span many decades without one excessive neighbouring jump.
          // Refuse before integer conversion, weight changes or stack growth.
          if(!importance_ratio_supported(ratio))
            throw std::invalid_argument(
                "FlightLoop: importance crossing exceeds the supported "
                "factor of " +
                std::to_string(kMaxImportanceRatio));
          if(ratio > 1.0)
          {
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
            Particle copy = p;
            copy.position += p.direction * kBoundaryBump;
            for(int i = 1; i < n; ++i)
              secondaries.push(copy);
          }
          else if(ratio < 1.0)
          {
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
              reason = TrackEnd::rouletted; // an importance-crossing kill
              break;
            }
          }
        }

        cell = next;
        continue; // resample free path in the new material
      }

      // --- Collision -----------------------------------------------------
      const double e_in = p.energy;

      if(cfg_.terminal_collisions)
      {
        // V2 mode: any collision is terminal; deposit everything locally.
        deposit_locally(audit, p, cell);
        p.kill();
        reason = TrackEnd::terminal_collision;
        break;
      }

      const FlightSigmas sig = phys_.collision_sigmas(mat, e_in);

      if(cfg_.vr.implicit_capture && sig.scatter > 0.0)
      {
        // Survival biasing with expected-value secondaries (Phase 6 D5): the
        // absorbed weight fraction runs a real absorber sample() on a phantom
        // copy so absorption-born secondaries (fluorescence, annihilation,
        // and from N3 capture gammas) ride the stack rather than being
        // silently deleted. A generic WeightControl concern — no per-process
        // code, so it carries to neutrons as-is (D12).
        const double f_abs = sig.absorption / sig.total;
        if(f_abs > 0.0)
        {
          Particle phantom = p;
          phantom.weight = p.weight * f_abs;
          const CollisionOutcome ra = phys_.sample_absorber(
              phantom, mat, e_in, sig.absorption, rng, secondaries);
          audit.deposited += phantom.weight * ra.energy_deposited;
          audit.q_released += phantom.weight * ra.q_released;
          if(tallies_.deposition && ra.energy_deposited > 0.0)
            tallies_.deposition->score(static_cast<std::size_t>(cell),
                                       phantom.weight, ra.energy_deposited);
        }
        p.weight *= (1.0 - f_abs);

        const CollisionOutcome r =
            phys_.sample_scatter(p, mat, e_in, sig.scatter, rng, secondaries);
        p.collided = true;
        audit.deposited += p.weight * r.energy_deposited;
        audit.q_released += p.weight * r.q_released;
        if(tallies_.deposition && r.energy_deposited > 0.0)
          tallies_.deposition->score(static_cast<std::size_t>(cell), p.weight,
                                     r.energy_deposited);
      }
      else
      {
        // Analog collision (also the fallback when a pure absorber has no
        // scattering channel): select any process proportional to Sigma.
        const CollisionOutcome r =
            phys_.sample_collision(p, mat, e_in, sig.total, rng, secondaries);
        if(r.survived)
          p.collided = true; // a surviving collision is a scatter
        audit.deposited += p.weight * r.energy_deposited;
        audit.q_released += p.weight * r.q_released;
        if(tallies_.deposition && r.energy_deposited > 0.0)
          tallies_.deposition->score(static_cast<std::size_t>(cell), p.weight,
                                     r.energy_deposited);
        if(!r.survived)
        {
          p.kill();
          reason = TrackEnd::absorbed;
          break;
        }
      }

      // Termination floor OR deterministic weight floor: deposit the
      // remainder locally and stop. The energy floor is the species
      // termination rule (photon: E < energy_cutoff; neutron: the data-window
      // floor — thermal neutrons ARE the signal, so there is no E_cut). The
      // weight floor terminates the shrinking-weight swarm implicit capture
      // creates (energy-conserving, so V4 still holds); it never fires analog.
      //
      // ONE `break` AND TWO REASONS, so the test is named rather than
      // repeated: `below_floor` is the leftmost operand of the `||` and was
      // therefore always evaluated here anyway, so hoisting it changes no
      // call, no order and no stream - and it lets the exit say WHICH floor
      // it hit without asking the policy twice.
      const bool below_energy = phys_.below_floor(mat, p.energy);
      if(below_energy || p.weight < cfg_.vr.weight_cutoff)
      {
        deposit_locally(audit, p, cell);
        p.kill();
        reason = below_energy ? TrackEnd::cutoff : TrackEnd::weight_floor;
        break;
      }

      // Russian roulette on a low-weight survivor (expectation preserved; the
      // weight created/destroyed booked into vr_delta). Generic VR — carries
      // to neutrons unchanged (D12).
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
          reason = TrackEnd::rouletted;
          break;
        }
      }
    }

    // The other close site (G4-D7): every `break` above lands here, having
    // named itself one line earlier.
    end_track(reason);
    return audit;
  }

private:
  // Nudge (cm) used only to disambiguate which cell lies across a boundary;
  // far smaller than any slab, so it never skips a region. Sits at the top of
  // the geometry tolerance family documented in surface.hpp.
  static constexpr double kBoundaryBump = 1e-9;
  // Bound on consecutive unclaimed (vacuum) stretches crossed in one flight
  // leg; each hop spans a whole void region, so real geometries need one or
  // two — the bound only guards pathological inputs.
  static constexpr int kMaxVoidHops = 64;

  // THE RECORDER IS REACHED THROUGH ONE NULL CHECK AND NOTHING ELSE (G4-D1).
  // Not an interface: `record_vertex` is called once per scored move, which on
  // the cask is millions of times a second, and CLAUDE.md's hot-path rule
  // allows a virtual call per COLLISION and forbids one per flight step. Three
  // one-line members rather than three inline `if`s in the body, so the branch
  // is spelled once and the loop reads as the loop.
  void begin_track(const Particle &p) const
  {
    if(instr_.tracks)
      instr_.tracks->begin_track(p);
  }
  void record_vertex(const Particle &p) const
  {
    if(instr_.tracks)
      instr_.tracks->vertex(p.position, p.energy);
  }
  void end_track(TrackEnd reason) const
  {
    if(instr_.tracks)
      instr_.tracks->end_track(reason);
  }

  int traverse_void(Particle &p) const
  {
    for(int hop = 0; hop < kMaxVoidHops; ++hop)
    {
      const core::Vec3 probe = p.position + p.direction * kBoundaryBump;
      const int cell = nav_.find_cell(probe);
      if(cell != geometry::Navigator::kOutside)
        return cell; // the ordinary case: one probe, no hop
      const double d_entry = nav_.distance_to_boundary(probe, p.direction);
      if(!std::isfinite(d_entry))
        return geometry::Navigator::kOutside;
      p.position = probe + p.direction * d_entry;
    }
    return geometry::Navigator::kOutside;
  }

  // Escape through the geometry: book the carried energy, score a forward
  // (+x) exit as a transmission (and, if never scattered, an uncollided).
  void escape(StepAudit &audit, Particle &p) const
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
  }

  // Deposit the particle's full carried energy locally (terminal collision,
  // energy/weight floor, or a below-window entry).
  void deposit_locally(StepAudit &audit, const Particle &p, int cell) const
  {
    audit.deposited += p.weight * p.energy;
    if(tallies_.deposition)
      tallies_.deposition->score(static_cast<std::size_t>(cell), p.weight,
                                 p.energy);
  }

  const geometry::Navigator &nav_;
  Physics phys_;
  LoopConfig cfg_;
  Tallies tallies_;
  // The instruments this loop writes to (G4-D1). Carried beside `tallies_`
  // because it is wired the same way and at the same moment, and read through
  // the three members above - one null check each, no virtual anywhere.
  Instrumentation instr_;
  // This loop's per-species flux slot (N5-D2), picked from `tallies_` by the
  // compile-time Physics policy at construction; null when unwired (every
  // pre-N5 run) so the scoring block pays nothing.
  tally::TrackLengthTally *species_flux_ = nullptr;
  // And its per-species MESH slot (G3-D7), resolved the same way at the same
  // moment; null when unwired, which is every run that did not ask for a mesh.
  tally::MeshTally *species_mesh_ = nullptr;
};

} // namespace nse::transport::detail
