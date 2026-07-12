#pragma once

// Vacancy-cascade sampler (Phase 6 D2) — the atomic-relaxation physics that
// follows an inner-shell ionisation. Pure sampling over the RelaxationData
// views: no file formats, no Material, no transport (SRP; unit-testable
// against the EADL tables in isolation, like kinematics).
//
// Energy closure by construction: the sampler's books are
//
//   sum(emitted photon energies) + energy_deposited_locally == binding(d0)
//
// computed as a closing residual (deposit = binding(d0) - sum(photons)),
// NOT by trusting the EADL transition energies to add up — they are
// approximate and need not close exactly against the binding energies. A
// sampled radiative photon that would overdraw the remaining budget (a
// data inconsistency) is deposited locally instead of emitted, so the
// residual is never negative. This is what keeps the strict per-history
// energy audit (V4) exact with cascades on (docs/edge_cases.txt).

#include "nse/data/relaxation_data.hpp"
#include "nse/random/rng.hpp"

#include <cstdint>
#include <vector>

namespace nse::physics
{

// Sample the relaxation cascade of one vacancy in subshell `d0` of the
// element viewed by `el` (RangeError when d0 is not one of its subshells).
//
// LIFO vacancy stack seeded with d0; popping a vacancy d:
//   * no transition table for d, or binding(d) < production_cutoff ->
//     that branch terminates (its energy joins the local deposit via the
//     closure rule);
//   * otherwise one transition is sampled proportional to the tabulated
//     probabilities (normalised over the table);
//   * radiative: a photon of the tabulated transition energy is APPENDED
//     to `photons_out` if it is >= production_cutoff and within the
//     remaining budget (else it joins the local deposit); the filling
//     subshell is pushed as a new vacancy;
//   * non-radiative (Auger / Coster-Kronig): the ejected electron's energy
//     deposits locally (kerma until Phase 7); BOTH the filling and the
//     ejected subshells are pushed as new vacancies.
//
// Returns the energy deposited locally (MeV). `photons_out` is appended
// to, never cleared — the caller owns the buffer (and can reuse it across
// collisions to keep the hot path allocation-free).
//
// The production cutoff bounds the cascade: outer-shell transitions in the
// eV range collapse into the local deposit instead of flooding the stack
// (Pb L X-rays ~10-15 keV and M X-rays ~2-3 keV survive the default
// 1 keV = LoopConfig::energy_cutoff).
double sample_vacancy_cascade(const data::RelaxationData::Element &el,
                              std::uint64_t d0, double production_cutoff,
                              random::Rng &rng,
                              std::vector<double> &photons_out);

} // namespace nse::physics
