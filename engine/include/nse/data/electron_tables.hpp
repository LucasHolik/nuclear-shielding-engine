#pragma once

// Per-library table-id meanings for electron.bin (docs/data_format.md
// section 3.2) — the electroatomic sibling of photon_tables.hpp /
// relaxation_tables.hpp. Giving table ids physical names is a physics
// concern; the generic DataLibrary loader never sees these.
//
// Phase 7 stage E1 consumes only the two derived stopping-power tables
// (section 2.5 of the format doc: xs encoding, value in MeV*barns/atom).
// The evaluated cross sections and spectra listed alongside become live at
// E2 (hard ionisation / bremsstrahlung) and E3 (elastic: the total elastic
// xs id 1 for the collision rate and the elastic angular distributions id 11
// for the multiple-scattering deflection).

namespace nse::data
{

// NSDB table ids in electron.bin (section 3.2).
enum class ElectronTable
{
  elastic = 1,             // MT=526, total elastic
  elastic_large_angle = 2, // MT=525
  bremsstrahlung = 3,      // MT=527
  excitation = 4,          // MT=528
  ionisation = 5,          // MT=522, total
  excitation_eloss = 6,    // MF=26 MT=528, mean energy loss
  brems_eloss = 7,         // MF=26 MT=527, mean photon energy
  brems_spectrum = 8,      // MF=26 MT=527, outgoing-photon spectra
  collision_stopping = 9,  // derived stopping xs, MeV*barn (E1)
  radiative_stopping = 10, // derived stopping xs, MeV*barn (E1)
  elastic_angular = 11,    // elastic angular distributions f(mu|E) (E3)
};

inline constexpr int electron_table_id(ElectronTable t)
{
  return static_cast<int>(t);
}

// Per-subshell tables, addressed by EADL designator d (1 = K, 2 = L1, ...):
// 100 + d = ionisation cross section, 200 + d = ionisation recoil spectra
// (the slower outgoing electron; support ends at (E - E_bind)/2).
inline constexpr int electron_subshell_table_id(int designator)
{
  return 100 + designator;
}
inline constexpr int electron_recoil_spectrum_table_id(int designator)
{
  return 200 + designator;
}

} // namespace nse::data
