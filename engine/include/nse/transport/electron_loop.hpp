#pragma once

// ElectronLoop (hot path; SOLID relaxed like TransportLoop) — the Phase 7
// E1 condensed-history stepper for electron/positron primaries: continuous
// slowing down (CSDA) along straight lines, no discrete events, no angular
// deflection, no straggling (the documented staging errors; docs 7.7).
// Structurally separate from the photon TransportLoop (U1):
// stepping mechanics are different in kind from free-flight-and-collide,
// and the photon loop stays bit-for-bit untouched while electron stages
// land.
//
// Per step (plan W3): ds = min(f_max fractional-energy-loss step from the
// range table, distance to boundary, residual range to the energy cutoff);
// move in a straight line scoring track length; update the energy by range
// inversion E_new = energy_at_range(R(E) - ds), depositing the difference
// in the current cell. Per-step work is flat-table lookups on the Material
// tables bound cold at bind_electron() time (U4) — no virtual dispatch, no
// integration at runtime.
//
// Termination: below the energy cutoff or at range exhaustion the remainder
// deposits locally; positrons then annihilate at the stopping point (W4:
// two back-to-back 511 keV photons, isotropic axis, pushed for the driver
// to drain — end-of-transported-path annihilation for primaries, the first
// half of the docs' E4 promise). Escaping the geometry books the remaining
// kinetic energy — plus, for a positron, its unspent 2 m_e c^2 annihilation
// budget (U3) — as escaped. Vacuum gaps are crossed in free flight with
// zero loss, the same traverse_void semantics as photons.
//
// E1 electrons run analog: WeightControl (importances, roulette, implicit
// capture) is a collision-physics policy and is deliberately not consulted
// here — electron ranges are millimetres, deep-penetration VR has nothing
// to buy (plan W3; revisit when a stage needs it). Surface tallies
// (transmission/uncollided) are photon-beam diagnostics and are likewise
// not scored; the loop scores the track-length flux and deposition tallies.
//
// Phase 7 E3 — elastic multiple scattering (LoopConfig::electron_ms, default
// OFF = the E1/E2 straight line bit-for-bit, no MS RNG drawn). When on, the
// step gains an s_max transport-mfp cap and the net elastic deflection is
// applied by the random hinge: an interior step rotates the direction between
// two straight sub-moves (correct longitudinal + transverse moments); a
// boundary-limited step moves straight to the boundary (exact crossing point)
// and rotates the outgoing direction. The deflection comes from the Material's
// bound MultipleScatteringSampler (Goudsmit-Saunderson) or the Highland A/B
// model (electron_ms_model). MS changes DIRECTION only — no energy, so the V4
// audit is untouched. Enabling MS on a material not bound with an MsConfig is
// a hard error.
//
// Phase 7 E5 — the finishing stage, three independent default-off switches
// (each drawing NO RNG when off, so every pre-E5 stream is bit-for-bit, U6):
//   * electron_exact_boundaries (D-E5-1, requires electron_ms): the
//     interrupted random hinge. The step length drops the pre-emptive
//     boundary cap; the hinge is picked first and each straight sub-move is
//     ray-traced, truncating the step at the first face crossed — no
//     condensed-history step straddles two materials, and soft loss / track
//     length / deposition are booked for the path actually walked in the
//     cell it was walked in. The deflection is drawn lazily at a reached
//     hinge only; a truncated-before-hinge step draws none. The E3
//     hinge-straddle re-resolution demotes to a Debug assertion.
//   * electron_straggling (D-E5-2): the per-step soft (restricted) loss is
//     replaced by a moment-matched sample — mean from the range inversion,
//     variance Omega2 * traversed from the Material's soft-collision
//     straggling coefficient (data::sample_soft_loss). The audit books the
//     sampled loss, so V4 stays exact per history.
//   * in-flight annihilation rides the ElectronProcess seam, not a loop
//     switch: make_electron_processes(..., in_flight_annihilation) registers
//     the positron-only AnnihilationProcess and the free-path total /
//     selection became type-aware (D-E5-3).

#include "nse/geometry/navigator.hpp"
#include "nse/physics/electron_process_manager.hpp"
#include "nse/random/rng.hpp"
#include "nse/transport/particle.hpp"
#include "nse/transport/particle_stack.hpp"
#include "nse/transport/transport_loop.hpp"

namespace nse::transport
{

class ElectronLoop
{
public:
  // `epm` is the Class II hard-event set (Phase 7 E2); nullptr (the default)
  // runs pure E1 CSDA — no delta rays, no bremsstrahlung photons — over the
  // restricted range table (which equals the total range when the Material
  // was bound with +inf thresholds). When present it MUST be paired with a
  // Material bound at the SAME thresholds (LoopConfig::electron_w_cut/k_cut).
  // `instr` (Phase 9 G4) is the instrument wiring, defaulted to all-null - the
  // same trailing argument the two flight loops take, and the same guarantee:
  // every pre-G4 call site compiles unchanged.
  ElectronLoop(const geometry::Navigator &nav, LoopConfig cfg, Tallies tallies,
               const physics::ElectronProcessManager *epm = nullptr,
               Instrumentation instr = {});

  // Transport one electron or positron primary to termination. Scores into
  // the wired tallies (but does NOT commit them — the driver commits once
  // per history), pushes annihilation photons onto `secondaries`, and
  // returns the energy audit. Positron accounting convention (U3): the
  // audit covers kinetic energy plus the 2 m_e c^2 annihilation budget the
  // driver booked at emission — the budget is spent by the two pushed
  // photons at termination, or carried out as escaped energy if the
  // positron leaves the geometry (docs/edge_cases.txt).
  // Throws std::logic_error if a traversed material was never
  // bind_electron()-ed.
  StepAudit transport(Particle &p, random::Rng &rng,
                      ParticleStack &secondaries) const;

private:
  // Same tolerance-family constants as TransportLoop (documented there).
  static constexpr double kBoundaryBump = 1e-9;
  static constexpr int kMaxVoidHops = 64;

  // Deposit the particle's remaining energy in `cell` and, for a positron,
  // push the two annihilation photons from the stopping point.
  void terminate(Particle &p, int cell, random::Rng &rng,
                 ParticleStack &secondaries, StepAudit &audit) const;

  int traverse_void(Particle &p) const;

  const geometry::Navigator &nav_;
  LoopConfig cfg_;
  Tallies tallies_;
  // The instruments this loop writes to (G4-D1). Carried beside `tallies_`
  // because it is wired the same way and at the same moment; consulted by
  // nothing until G4b widens the sub-move gate onto it.
  Instrumentation instr_;
  const physics::ElectronProcessManager *epm_;
  // This loop's per-species flux slot (N5-D2): the electron slot, resolved
  // once from `tallies_` at construction; null when unwired (pre-N5 runs).
  tally::TrackLengthTally *species_flux_ = nullptr;
  // And its per-species MESH slot (G3-D7), resolved the same way; null when
  // unwired, which is every run that did not ask for a mesh.
  tally::MeshTally *species_mesh_ = nullptr;
};

} // namespace nse::transport
