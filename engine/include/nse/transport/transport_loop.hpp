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
// the driver to drain. It returns the weighted energy it deposited, the
// weighted energy that escaped, and the net energy its VR weight games
// created or destroyed, so the driver can run the per-history
// energy-conservation audit (V4) with every VR mode active.

#include "nse/geometry/navigator.hpp"
#include "nse/physics/process_manager.hpp"
#include "nse/random/rng.hpp"
#include "nse/tally/energy_deposition_tally.hpp"
#include "nse/tally/mesh_tally.hpp"
#include "nse/tally/surface_tally.hpp"
#include "nse/tally/track_length_tally.hpp"
#include "nse/transport/particle.hpp"
#include "nse/transport/particle_stack.hpp"
#include "nse/transport/track_recorder.hpp"

#include <array>
#include <cstddef>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace nse::transport
{

// Resource bound per crossing, in either direction. No silent clamping: an
// unsupported jump is a configuration error. Shared by scenario validation
// and the concrete flight policy, including arbitrary Navigator geometries.
inline constexpr double kMaxImportanceRatio = 1024.0;
inline constexpr bool importance_ratio_supported(double ratio) noexcept
{
  return ratio >= 1.0 / kMaxImportanceRatio && ratio <= kMaxImportanceRatio;
}

// Variance-reduction policy the loop consults generically (plan section 5).
// All-false is analog transport. Implicit capture and roulette are driven by
// Sigma_a/Sigma_t from the ProcessManager, so enabling them needs no
// per-process or loop edits.
struct WeightControl
{
  bool implicit_capture = false; // survival biasing (docs @eq:implicit)
  bool roulette = false;         // Russian roulette below roulette_weight
  double roulette_weight = 1e-4; // w_min
  // Survival probability p in (0, 1]. The closed end is deliberate and is what
  // sim::validate() R16 accepts: p = 1 is inert (the particle always survives
  // and its weight is unchanged), not invalid — which is exactly why R22 does
  // NOT accept "roulette is on" as a substitute for a positive weight_cutoff
  // under implicit capture. This comment said (0, 1); the rule set and the
  // format spec both said (0, 1], and they are the ones with a test — which,
  // when the comment moved, bracketed the interval (0 and 1.5) and so pinned
  // every value except the endpoint under dispute. p = 1 is now REQUIRED to
  // validate, from the accepting side (test_scenario.cpp, R16), so tightening
  // the rule back is a red test rather than a silent reversal.
  double roulette_survival = 0.25;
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
  // handles the Navigator hands out, one entry per cell, every value finite
  // and > 0. Each actual crossing must satisfy importance_ratio_supported.
  // Empty = feature off. On crossing from importance I1 to I2 the loop
  // splits (I2 > I1) or roulettes (I2 < I1) the particle; the classic
  // starting heuristic is a factor-of-2 ratio per mean free path toward
  // the tally.
  std::vector<double> importances;
};

// Electron multiple-scattering model select (Phase 7 E3): the production
// Goudsmit-Saunderson sampler (full large-angle tail — the backscatter acid
// test) versus the Highland/Gaussian small-angle A/B cross-check (D-E3-1).
enum class MsModel
{
  goudsmit_saunderson,
  highland,
};

struct LoopConfig
{
  double energy_cutoff = 1e-3;      // MeV; below this, deposit & die
  bool terminal_collisions = false; // V2 Beer-Lambert: any collision kills
  // Electron/positron CSDA stepping (Phase 7 E1, ElectronLoop): maximum
  // fractional energy loss per step, taken from the range table. Shared
  // energy_cutoff applies to electrons too (plan W3; a separate knob only
  // if W5 measurements argue for one). Pure accuracy/perf trade in E1 —
  // it earns physics teeth at E3.
  double electron_f_max = 0.05;
  // Class II production thresholds (Phase 7 E2): energy transfers above these
  // become discrete delta rays (w_cut) / bremsstrahlung photons (k_cut);
  // below stays a restricted continuous loss. +inf reproduces the E1
  // TOTAL-stopping behaviour exactly (the kerma-grade A/B mode, U6). The
  // caller must pass the SAME thresholds to Material::bind_electron — the
  // Material owns the tables these describe; LoopConfig carries them as the
  // single validated run knob (ElectronLoop checks w_cut, k_cut >
  // energy_cutoff when finite). A physically-sane coupled start is a few keV
  // above the cutoff (the E2 coupled runs use 0.01 MeV).
  double electron_w_cut = std::numeric_limits<double>::infinity();
  double electron_k_cut = std::numeric_limits<double>::infinity();
  // Electron/positron elastic multiple scattering (Phase 7 E3, ElectronLoop).
  // DEFAULT OFF: the E1/E2 straight-line transport runs bit-for-bit (no MS
  // RNG drawn), the same "draw nothing when the channel is closed" guard the
  // E2 thresholds use — every pre-E3 suite passes unchanged. When on, the
  // paired Material MUST be bound with an MsConfig (bind_electron(..., ms)).
  bool electron_ms = false;
  MsModel electron_ms_model = MsModel::goudsmit_saunderson;
  // Step-size control (D-E3-3): the maximum path length per step in transport
  // mean-free-path units (equivalently a cap on <1 - cos theta> per step). It
  // caps step length only while MS is ON; with MS off it is inert. s_max =
  // +inf with MS on still deflects (unbounded step, not "off").
  double electron_s_max = 0.3;
  // Boundary-faithful stepping (Phase 7 E5, D-E5-1): the interrupted random
  // hinge. When on (requires electron_ms — there is no MS step to make
  // boundary-faithful without it; the ElectronLoop ctor enforces this), the
  // step length is chosen WITHOUT the pre-emptive distance-to-boundary cap
  // and each hinge sub-move is ray-traced against the Navigator, truncating
  // the step at the first face crossed — no condensed-history step straddles
  // two materials, by construction. The deflection is drawn LAZILY at a
  // reached hinge only, so truncated-before-hinge steps draw no MS RNG.
  // DEFAULT OFF: the E3/E4 hinge/boundary reconciliation runs bit-for-bit.
  bool electron_exact_boundaries = false;
  // Sub-threshold energy-loss straggling (Phase 7 E5, D-E5-2): replace the
  // deterministic per-step soft loss with a moment-matched sample (mean from
  // the restricted range inversion, variance Omega2 * ds from the Material's
  // soft-collision straggling coefficient). Only the RESTRICTED (< w_cut)
  // continuous loss fluctuates — the hard delta/brems events already
  // fluctuate the rest event-by-event (Class II). DEFAULT OFF: no straggling
  // RNG is drawn, every pre-E5 stream is bit-for-bit (U6).
  bool electron_straggling = false;
  WeightControl vr;
};

// The tallies the loop scores into (any may be null). `transmission` counts
// weighted forward escapes; `uncollided` counts only forward escapes that
// never scattered (for the buildup ratio B = total/uncollided); `flux` is a
// track-length estimator (whole-geometry or per-cell — the loop always
// hands it the cell, the tally's mode decides); `deposition` is per-cell
// kerma.
//
// `flux_photon` / `flux_neutron` / `flux_electron` (Phase 8 N5, N5-D2) are the
// per-SPECIES track-length slots a coupled run needs: a neutron cask emits
// secondary photons, and the two spectra fold with DIFFERENT dose tables, so
// they must tally apart. Each loop resolves its own slot ONCE at construction
// (its species is a compile-time property of the FlightLoop Physics policy /
// the ElectronLoop's fixed species) and scores it alongside the species-blind
// `flux` — one extra null-check in the scoring block, no ParticleType branch,
// no work when the slot is null. All default null, so every pre-N5 run is
// bit-for-bit (the slots are unwired). When all four are present the partition
// identity flux_photon + flux_neutron + flux_electron == flux holds bin by bin
// exactly (V-N5e).
//
// `mesh` / `mesh_photon` / `mesh_neutron` / `mesh_electron` (Phase 9 G3-D7) are
// the SPATIAL estimator's slots and they MIRROR THE FLUX FOUR EXACTLY - one
// species-blind slot plus one per species, each loop resolving its own once at
// construction beside its `flux` slot, all four default null. That mirroring is
// the whole design: a mesh riding the existing `flux` slots as a second tally
// type would need either a virtual score() on the flux path (forbidden - it is
// consulted once per SEGMENT) or a variant (a branch per segment for a feature
// that is off in most runs). Four pointers that are null is what "off" costs,
// and it is the idiom this struct already uses seven times.
struct Tallies
{
  tally::SurfaceTally *transmission = nullptr;
  tally::SurfaceTally *uncollided = nullptr;
  tally::TrackLengthTally *flux = nullptr;
  tally::EnergyDepositionTally *deposition = nullptr;
  tally::TrackLengthTally *flux_photon = nullptr;
  tally::TrackLengthTally *flux_neutron = nullptr;
  tally::TrackLengthTally *flux_electron = nullptr;
  tally::MeshTally *mesh = nullptr;
  tally::MeshTally *mesh_photon = nullptr;
  tally::MeshTally *mesh_neutron = nullptr;
  tally::MeshTally *mesh_electron = nullptr;
};

// THE SLOTS AS A FLAT LIST, AND THEIR NAMES, IN ONE PLACE - beside the struct
// they describe, so nothing that walks the wiring can disagree with anything
// else about what the slots are or what they are called. `sizeof(Tallies)` is
// asserted against this count in sim/chunk_partial.hpp, which is what makes
// "eleven" a checked claim rather than a remembered one.
inline std::array<const void *, 11> tally_slots(const Tallies &t)
{
  return {t.transmission, t.uncollided,   t.flux,          t.deposition,
          t.flux_photon,  t.flux_neutron, t.flux_electron, t.mesh,
          t.mesh_photon,  t.mesh_neutron, t.mesh_electron};
}

inline const char *tally_slot_name(std::size_t i)
{
  static constexpr const char *const kNames[] = {
      "transmission", "uncollided",   "flux",          "deposition",
      "flux_photon",  "flux_neutron", "flux_electron", "mesh",
      "mesh_photon",  "mesh_neutron", "mesh_electron"};
  return kNames[i];
}

// TWO SLOTS MUST NEVER POINT AT ONE OBJECT, and this is the ONE definition of
// that rule - the run path and the chunked reduction both call it.
//
// Such a wiring is wrong before any threading enters: commit_tallies() commits
// each non-null slot once per history, so one object in two slots is committed
// TWICE per history, its history count inflated, its mean halved and its error
// bar meaningless. Nothing in the tree does it and, until stage G2, nothing
// ever detected it - the run simply produced a wrong number with a confident
// uncertainty on it. It is also unclonable: a chunk partial cannot make two
// private tallies out of one shared object without merging it twice.
//
// Checked where a run is BUILT (Simulation's constructor) and at both of the
// partial's doors, because a wiring can reach the fold without ever passing
// through a Simulation.
inline void require_distinct_tally_slots(const Tallies &t, const char *who)
{
  const std::array<const void *, 11> slots = tally_slots(t);
  for(std::size_t i = 0; i < slots.size(); ++i)
  {
    if(slots[i] == nullptr)
      continue;
    for(std::size_t j = i + 1; j < slots.size(); ++j)
      if(slots[j] == slots[i])
        throw std::invalid_argument(
            std::string(who) + ": tally slots '" + tally_slot_name(i) +
            "' and '" + tally_slot_name(j) +
            "' point at the same object. One object scored through two slots "
            "is committed twice per history, which inflates its history count "
            "- wire each slot to its own tally.");
  }
}

// THE INSTRUMENTS THE LOOP WRITES TO, as opposed to the tallies it SCORES
// into (Phase 9 G4-D1). A tally reduces a history to a number in a bin; an
// instrument keeps a record of what a particle did. The two are wired the same
// way and for the same reasons - one struct of raw pointers to caller-owned
// objects, every slot defaulting to null so that a run which asks for nothing
// takes no branch it did not have before - but they are deliberately NOT one
// struct: a recorder scores nothing, has no moments, no normalisation and no
// settle, and putting it in `Tallies` would make every reader of that struct
// carry a slot that answers none of the questions the others do.
//
// WHY A STRUCT AT ALL FOR ONE POINTER: it is the SEAM (G4-D15). The observer's
// live-read callback takes an `Instrumentation`, exactly as it takes a
// `Tallies`, so a second instrument added later changes no signature and
// breaks no implementer. A `TrackRecorder *` in those places would have to be
// widened by hand at every call site the day a second one arrives.
//
// There is no slot list and no distinctness check beside this one, and that is
// not an oversight: `tally_slots` exists because two tally slots pointing at
// one object is committed twice per history, and with a single slot there is
// nothing to walk and nothing to alias. It gains both the day it gains a
// second slot - and `sizeof(Instrumentation)` is asserted in
// sim/chunk_partial.hpp so that day cannot pass unnoticed.
struct Instrumentation
{
  TrackRecorder *tracks = nullptr;
};

// Weighted energy bookkeeping for one transported particle.
struct StepAudit
{
  double deposited = 0.0; // sum of weight * energy deposited locally
  double escaped = 0.0;   // sum of weight * energy that left the geometry
  // Net weighted energy CREATED (+) / DESTROYED (-) by the variance-
  // reduction weight games: roulette kills and survival boosts (both the
  // low-weight roulette and the importance map's downward crossings) and
  // the residual of stochastic non-integer splits. Deterministic
  // integer-ratio splits contribute exactly zero. Zero in expectation
  // always, so ensemble results are unbiased; per history it makes the
  // books close exactly: source + vr_delta = deposited + escaped — which
  // keeps the driver's strict energy audit live under EVERY VR mode.
  double vr_delta = 0.0;
  // Net weighted energy the NUCLEAR Q ledger created (+) / absorbed (-) at
  // collisions (Phase 8 N2, D10): a capture releases the neutron separation
  // energy (+S_n), an inelastic banks -Q into the nucleus, a free-gas
  // upscatter draws from the thermal bath. Booked exactly at each neutron
  // collision from the sampled reaction's evaluated Q, so the strict identity
  // grows one named term: source + vr_delta + q_released = deposited +
  // escaped. Photon and electron transport never touch nuclei, so this stays
  // identically zero for them and their books/streams are unchanged.
  double q_released = 0.0;
};

// The generic flight loop and the photon policy are implementation details
// behind the transport seam (engine/src/transport/flight_loop.hpp — not
// installed): TransportLoop is the PHOTON instantiation, its public header,
// name and constructor unchanged (N2-D1). Forward-declared here so the
// public header stays free of the detail template.
namespace detail
{
struct PhotonPhysics;
template <class Physics> class FlightLoop;
} // namespace detail

class TransportLoop
{
public:
  // Throws std::invalid_argument when cfg.vr.importances is non-empty but
  // does not carry one positive value per Navigator cell.
  //
  // `instr` (Phase 9 G4) is the instrument wiring, defaulted to all-null so
  // that every pre-G4 call site compiles unchanged and takes no branch it did
  // not take before.
  TransportLoop(const geometry::Navigator &nav,
                const physics::ProcessManager &pm, LoopConfig cfg,
                Tallies tallies, Instrumentation instr = {});
  ~TransportLoop();

  // Transport `p` to termination. Scores into the wired tallies (but does
  // NOT commit them — the driver commits once per history), pushes any
  // secondaries onto `secondaries`, and returns the energy audit.
  StepAudit transport(Particle &p, random::Rng &rng,
                      ParticleStack &secondaries) const;

private:
  std::unique_ptr<detail::FlightLoop<detail::PhotonPhysics>> impl_;
};

} // namespace nse::transport
