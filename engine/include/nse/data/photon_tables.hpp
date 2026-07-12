#pragma once

// Per-library table-id meanings for photon.bin (docs/data_format.md
// section 3.1). These live here, not in DataLibrary — the container is
// generic over (z, table_id, component_id); giving table ids physical
// names is a physics concern (Open/Closed: a new library adds its own
// such header, never touches the loader).

#include <array>

namespace nse::data
{

// The five photoatomic cross-section processes summed by the engine.
// Values are the NSDB table ids (section 3.1).
enum class PhotonProcess
{
  photoelectric = 1, // MT=522, photoionisation total
  incoherent = 2,    // MT=504, Compton
  coherent = 3,      // MT=502, Rayleigh
  pair_nuclear = 4,  // MT=517, threshold 2 m_e c^2 ~ 1.022 MeV
  pair_electron = 5, // MT=515, triplet, threshold 4 m_e c^2 ~ 2.044 MeV
};

inline constexpr std::array<PhotonProcess, 5> all_photon_processes = {
    PhotonProcess::photoelectric, PhotonProcess::incoherent,
    PhotonProcess::coherent, PhotonProcess::pair_nuclear,
    PhotonProcess::pair_electron};

inline constexpr int photon_table_id(PhotonProcess p)
{
  return static_cast<int>(p);
}

// Threshold processes (pair production) simply omit grid points below
// their threshold: absence of coverage below the first grid point *is*
// the representation of "zero here" (docs/data_format.md section 2.1).
// Material turns that absence into a 0 contribution rather than an error.
inline constexpr bool is_threshold_process(PhotonProcess p)
{
  return p == PhotonProcess::pair_nuclear || p == PhotonProcess::pair_electron;
}

// Per-subshell photoelectric cross sections (section 3.1): table 100 + d
// holds the photoionisation of the subshell with EADL designator d
// (1 = K, 2 = L1, ...), present only for subshells the element has. The
// grid starts at the subshell's edge — a closed channel below its edge is
// represented by absence of coverage, exactly like a threshold process.
inline constexpr int photon_subshell_table_id(int designator)
{
  return 100 + designator;
}

} // namespace nse::data
