#pragma once

// Per-library table-id meanings for relaxation.bin (docs/data_format.md
// section 3.3). Sibling of photon_tables.hpp: the container is generic
// over (z, table_id, component_id); giving table ids physical names is a
// physics concern that never touches the loader (Open/Closed).
//
// Subshells are identified by their EADL subshell *designator*: 1 = K,
// 2 = L1, 3 = L2, 4 = L3, 5 = M1, ..., 37 = Q1, 38 = Q2, 39 = Q3 (the
// standard EADL ordering; docs/data_format.md section 3). Table id
// 100 + d addresses the per-subshell table for designator d — the same
// convention photon.bin uses for its per-subshell photoelectric tables.

#include <cstdint>

namespace nse::data
{

// Element-level vector tables (kind `vector`, stored under component 2).
inline constexpr int relaxation_designators_table = 1; // u64, ascending
inline constexpr int relaxation_binding_table = 2;     // f64, MeV
inline constexpr int relaxation_occupancy_table = 3;   // f64, electrons

// Transitions that fill a vacancy in subshell d live in table 100 + d;
// subshells with no evaluated transitions (outermost shells) have no table.
inline constexpr int relaxation_transition_table_id(int designator)
{
  return 100 + designator;
}

// Transition-table component ids (one row per transition).
inline constexpr int transition_comp_filling = 1;     // u64 designator
inline constexpr int transition_comp_ejected = 2;     // u64; 0 = radiative
inline constexpr int transition_comp_energy = 3;      // f64, MeV
inline constexpr int transition_comp_probability = 4; // f64, per vacancy

// The ejected-designator value marking a radiative (fluorescence)
// transition: no Auger electron, a photon of the transition energy instead.
inline constexpr std::uint64_t kRadiativeTransition = 0;

// The EADL designator space is 1..39 (K through Q3).
inline constexpr std::uint64_t kMaxSubshellDesignator = 39;

// Human-readable subshell name for diagnostics and tests ("K", "L1", ...,
// "Q3"); "?" outside the EADL designator space.
constexpr const char *subshell_name(std::uint64_t designator)
{
  constexpr const char *names[] = {
      "?",  "K",  "L1", "L2", "L3", "M1", "M2", "M3",  "M4",  "M5",
      "N1", "N2", "N3", "N4", "N5", "N6", "N7", "O1",  "O2",  "O3",
      "O4", "O5", "O6", "O7", "O8", "O9", "P1", "P2",  "P3",  "P4",
      "P5", "P6", "P7", "P8", "P9", "P10", "P11", "Q1", "Q2", "Q3"};
  return designator <= kMaxSubshellDesignator ? names[designator] : "?";
}

} // namespace nse::data
