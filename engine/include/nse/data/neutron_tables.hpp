#pragma once

// Per-library table-id meanings for neutron.bin / neutron_thermal.bin
// (docs/data_format.md sections 3.4/3.5) — the incident-neutron sibling of
// photon_tables.hpp. Giving table ids physical names is a physics concern;
// the generic DataLibrary loader never sees these.
//
// neutron.bin addresses NUCLIDES by file index (1..N), not atomic number;
// the z = 0 directory maps indices to ZA/AWR/abundance. neutron_thermal.bin
// addresses thermal S(alpha,beta) laws by file index with its own z = 0
// directory. NeutronData / NeutronThermalData (neutron_data.hpp) resolve
// the directories; this header is the constant roster only.

#include <cstdint>

namespace nse::data::neutron
{

// --- z = 0 directory table ids (sections 3.4/3.5) -------------------------
inline constexpr int dir_za = 1;           // u64: ZA per nuclide index
inline constexpr int dir_awr = 2;          // f64: AWR per index (both files)
inline constexpr int dir_abundance = 3;    // f64: natural atom fraction
inline constexpr int dir_thermal_laws = 4; // u64: thermal_law_id per index

// --- per-nuclide table ids ------------------------------------------------
inline constexpr int table_grid = 1;     // union energy grid (kind `grid`)
inline constexpr int table_residual = 2; // derived residual lump (xs_lin)
inline constexpr int xs_base = 1000;     // + MT: reaction xs (xs_lin)
inline constexpr int table_total = xs_base + 1; // derived transport total

// Distribution blocks, + MT, per slot (multi-law reactions have 2 slots).
inline constexpr int dist_base[2] = {2000, 4000};    // energy / energy-angle
inline constexpr int angular_base[2] = {3000, 5000}; // angular (kind 2.7+)
inline constexpr int applicability_base[2] = {6000, 7000}; // pair tables
inline constexpr int photon_lines_base = 8000;    // photon-production directory
inline constexpr int photon_spectrum_base = 9000; // continuous photon spectrum

// --- thermal per-law table ids (section 3.5) ------------------------------
// Thermal laws reuse table_grid / table_total for their own grid + bound
// inelastic cross section.
inline constexpr int thermal_inelastic_dist = 2001; // tabulated_ae, lab
inline constexpr int thermal_elastic_params = 21;   // f64 [sigma_b, W]

// --- component ids beyond the photon set (sections 2.8-2.14) --------------
inline constexpr std::uint16_t comp_threshold = 8; // u64[1] threshold index
inline constexpr std::uint16_t comp_scalar = 9;    // f64[1] Q / U
inline constexpr std::uint16_t comp_n_discrete = 10;
inline constexpr std::uint16_t comp_kalbach_r = 11;
inline constexpr std::uint16_t comp_kalbach_a = 12;
inline constexpr std::uint16_t comp_frame = 13;  // u64[1]: 1 lab, 2 cm
inline constexpr std::uint16_t comp_interp = 14; // u64[n] ENDF INT codes
inline constexpr std::uint16_t comp_mu_offsets = 15;
inline constexpr std::uint16_t comp_mu = 16;
inline constexpr std::uint16_t comp_mu_pdf = 17;
inline constexpr std::uint16_t comp_mu_kind = 18; // 0 = discrete cosines
inline constexpr std::uint16_t comp_line_energy = 19;
inline constexpr std::uint16_t comp_flags = 20;

inline constexpr std::uint64_t frame_lab = 1;
inline constexpr std::uint64_t frame_cm = 2;
// photon_lines flag bits
inline constexpr std::uint64_t flag_continuous = 1;
inline constexpr std::uint64_t flag_primary = 2;

// --- reaction channel classification (Phase 8 N2, N2-D2) ------------------
// The transport class a per-nuclide reaction table falls into. Drives the
// collision walk's scatter/absorb split and which NeutronProcess handles a
// selected channel (Open/Closed: N3 swaps the class behind `inelastic` and
// `absorption` without touching the walk). `elastic` is MT=2; `inelastic`
// is the discrete levels (MT 51-90) and the continuum (MT=91); `absorption`
// is radiative capture (MT=102) and the charged-particle partials
// (MT 103-107, 600-849); `residual` is the derived D8 lump (table id 2).
// `thermal_inelastic` (the bound incoherent-inelastic S(alpha,beta) law) and
// `thermal_elastic` (the closed-form incoherent-elastic law) are appended to
// the H1 nuclide when a material declares a thermal law (Phase 8 N4, N4-D4):
// below the law cutoff they REPLACE the free MT=2 elastic for that nuclide.
// Both survive (scatter side of the split).
enum class NeutronChannelClass : std::uint8_t
{
  elastic,
  inelastic,
  absorption,
  residual,
  thermal_inelastic,
  thermal_elastic,
};

// The outgoing-neutron energy-angle law of one inelastic channel slot
// (Phase 8 N3, N3-D3). `level` uses two-body kinematics from Q + AWR (no
// energy sampler stored); the rest sample from their tabulated laws.
enum class NeutronScatterLawKind : std::uint8_t
{
  level,
  kalbach,
  tabulated_ae,
  spectrum,
  evaporation,
};

// How a channel's photon production is resolved at bind time (N3-D2):
//   none          — no photon source; the whole de-excitation/capture budget
//                   deposits (photonless channels, D5);
//   resolved      — a real 8000+MT directory (own MT or a summary MT 3/4);
//   level_fallback — a discrete level with no resolved table: one gamma of the
//                   level energy (-Q), isotropic (counted + documented).
enum class NeutronPhotonMode : std::uint8_t
{
  none,
  resolved,
  level_fallback,
};

// The two summary photon reactions an evaluation may attach gammas to.
inline constexpr int photon_summary_nonelastic = 3; // MT 3 (nonelastic)
inline constexpr int photon_summary_inelastic = 4;  // MT 4 (inelastic)

// Classify a reaction by its ENDF MT. Only the v1 transport set (D8) is
// recognised; any other MT reaching here is a data-set violation the caller
// rejects (never silently lumped).
inline constexpr bool is_inelastic_mt(int mt) { return mt >= 51 && mt <= 91; }
inline constexpr bool is_discrete_level_mt(int mt)
{
  return mt >= 51 && mt <= 90;
}
inline constexpr bool is_absorption_mt(int mt)
{
  return mt == 102 || (mt >= 103 && mt <= 107) || (mt >= 600 && mt <= 849);
}

// --- thermal_law_id enum (section 3.5) ------------------------------------
// Both v1 laws bind hydrogen (H1, ZA 1001).
enum class ThermalLaw : std::uint64_t
{
  none = 0,
  h_in_h2o = 1,
  h_in_ch2 = 2,
};
inline constexpr std::uint64_t thermal_bound_za = 1001;

// The one temperature the pre-processed library is Doppler-broadened at
// (D1/N4-D1). kT for 293.6 K, in MeV (k_B = 8.617333e-11 MeV/K). Temperature
// lives on the Material as this CONSTANT — there is no setter in v1 (a freely
// settable temperature would silently contradict the bound sigma tables).
inline constexpr double boltzmann_MeV_per_K = 8.617333e-11;
inline constexpr double thermal_temperature_K = 293.6;
inline constexpr double thermal_kT =
    boltzmann_MeV_per_K * thermal_temperature_K;

} // namespace nse::data::neutron
