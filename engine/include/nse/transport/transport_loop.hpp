#pragma once

// TransportLoop (hot path; SOLID relaxed) — the history/flight-step inner
// loop (plan sections 2, 5). It samples a free path, takes the nearer of the
// next collision and the next boundary, moves (scoring track length),
// crosses & resamples OR collides, applies the variance-reduction policy
// generically, and repeats until the photon escapes, drops below E_cut, or is
// rouletted. It contains NO per-process code and needs NO edit to add a
// process (Open/Closed): everything physical goes through the Process /
// ProcessManager / Navigator / Tally seams.
//
// The loop transports ONE particle to termination, scoring into whatever
// tallies are wired in and pushing any secondaries onto the shared stack for
// the driver to drain. It returns the weighted energy it deposited and the
// weighted energy that escaped, so the driver can run the per-history
// energy-conservation audit (V4).

#include "nse/geometry/navigator.hpp"
#include "nse/physics/process_manager.hpp"
#include "nse/random/rng.hpp"
#include "nse/tally/energy_deposition_tally.hpp"
#include "nse/tally/surface_tally.hpp"
#include "nse/tally/track_length_tally.hpp"
#include "nse/transport/particle.hpp"
#include "nse/transport/particle_stack.hpp"

#include <vector>

namespace nse::transport
{

// Variance-reduction policy the loop consults generically (plan section 5).
// All-false is analog transport. Implicit capture and roulette are driven by
// Sigma_a/Sigma_t from the ProcessManager, so enabling them needs no
// per-process or loop edits.
struct WeightControl
{
  bool implicit_capture = false;   // survival biasing (docs @eq:implicit)
  bool roulette = false;           // Russian roulette below roulette_weight
  double roulette_weight = 1e-4;   // w_min
  double roulette_survival = 0.25; // survival probability p in (0,1)
  // Deterministic floor: when implicit capture shrinks the weight below
  // this, deposit the remaining (negligible) weighted energy locally and
  // stop. Unlike roulette this is energy-conserving and unbiased-in-the-
  // limit, and it guarantees termination of the shrinking-weight swarm even
  // with roulette off (at low energy absorption dominates, so the weight
  // collapses in a few collisions). Never fires in analog mode (weight
  // stays 1).
  double weight_cutoff = 1e-12;

  // Cell importances for geometry splitting / roulette (Phase 5, D6/D7).
  // A transport/VR concern, NOT a geometry one: indexed by the same cell
  // handles the Navigator hands out, one entry per cell, every value > 0.
  // Empty = feature off. On crossing from importance I1 to I2 the loop
  // splits (I2 > I1) or roulettes (I2 < I1) the particle; the classic
  // starting heuristic is a factor-of-2 ratio per mean free path toward
  // the tally.
  std::vector<double> importances;

  // Does the importance map actually do anything? (Non-empty and not all
  // equal.) When it does, downward crossings roulette, so the strict
  // per-history energy audit no longer holds — the driver checks this.
  bool importances_active() const
  {
    if(importances.empty())
      return false;
    for(double v : importances)
      if(v != importances.front())
        return true;
    return false;
  }
};

struct LoopConfig
{
  double energy_cutoff = 1e-3;      // MeV; below this, deposit & die
  bool terminal_collisions = false; // V2 Beer-Lambert: any collision kills
  WeightControl vr;
};

// The tallies the loop scores into (any may be null). `transmission` counts
// weighted forward escapes; `uncollided` counts only forward escapes that
// never scattered (for the buildup ratio B = total/uncollided); `flux` is a
// track-length estimator (whole-geometry or per-cell — the loop always
// hands it the cell, the tally's mode decides); `deposition` is per-cell
// kerma.
struct Tallies
{
  tally::SurfaceTally *transmission = nullptr;
  tally::SurfaceTally *uncollided = nullptr;
  tally::TrackLengthTally *flux = nullptr;
  tally::EnergyDepositionTally *deposition = nullptr;
};

// Weighted energy bookkeeping for one transported particle.
struct StepAudit
{
  double deposited = 0.0; // sum of weight * energy deposited locally
  double escaped = 0.0;   // sum of weight * energy that left the geometry
};

class TransportLoop
{
public:
  // Throws std::invalid_argument when cfg.vr.importances is non-empty but
  // does not carry one positive value per Navigator cell.
  TransportLoop(const geometry::Navigator &nav,
                const physics::ProcessManager &pm, LoopConfig cfg,
                Tallies tallies);

  // Transport `p` to termination. Scores into the wired tallies (but does
  // NOT commit them — the driver commits once per history), pushes any
  // secondaries onto `secondaries`, and returns the energy audit.
  StepAudit transport(Particle &p, random::Rng &rng,
                      ParticleStack &secondaries) const;

private:
  // Nudge (cm) used only to disambiguate which cell lies across a boundary;
  // far smaller than any slab, so it never skips a region.
  static constexpr double kBoundaryBump = 1e-9;

  const geometry::Navigator &nav_;
  const physics::ProcessManager &pm_;
  LoopConfig cfg_;
  Tallies tallies_;
};

} // namespace nse::transport
