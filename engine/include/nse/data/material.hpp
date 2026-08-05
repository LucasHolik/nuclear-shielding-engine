#pragma once

// Material: composition + density + the mixture rule (docs physics write-up,
// mixture eq.). Composition + mixture rule only (SRP): it owns the
// threshold-below-coverage policy for photon cross sections (Step 3/5), but
// interpolation is CrossSectionTable's job and A_i is atomic_weight's.
//
//   Sigma_mat(E)    = sum_i N_i sigma_i(E)       [1/cm]
//   (mu/rho)_mat(E) = sum_i w_i (mu/rho)_i(E)    [cm^2/g]
//
// Lifetime: a bound Material references the DataLibrary (via the
// CrossSectionTable views it holds); the library must outlive it — the same
// documented rule as CrossSectionTable.

#include "nse/core/constants.hpp"
#include "nse/data/cross_section_table.hpp"
#include "nse/data/data_library.hpp"
#include "nse/data/factor_table.hpp"
#include "nse/data/kalbach_sampler.hpp"
#include "nse/data/multiple_scattering_sampler.hpp"
#include "nse/data/neutron_angular_table.hpp"
#include "nse/data/neutron_data.hpp"
#include "nse/data/neutron_photon_production.hpp"
#include "nse/data/neutron_spectrum_sampler.hpp"
#include "nse/data/pair_table.hpp"
#include "nse/data/photon_tables.hpp"
#include "nse/data/relaxation_data.hpp"
#include "nse/data/spectrum_sampler.hpp"
#include "nse/data/tabulated_ae_sampler.hpp"

#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace nse::data
{

// Physical constants used only for the barns/atom -> macroscopic
// conversion. Aliased from nse::core (CLAUDE.md: one definition) — the
// values are unchanged from the Phase 0 gate (validate_xcom.py), so the C++
// XCOM regression still reproduces its numbers bit-for-bit.
inline constexpr double kAvogadro = core::kAvogadro; // 1/mol
inline constexpr double kBarnCm2 = core::kBarnCm2;   // cm^2/barn

// Class II production thresholds (Phase 7 E2): energy transfers above these
// become explicit discrete secondaries (delta rays / bremsstrahlung photons),
// everything below stays a *restricted* continuous energy loss along the
// step. The defaults (+inf) reproduce E1 TOTAL stopping EXACTLY — no hard
// channel is open — which is the permanent kerma-grade A/B mode (U6).
struct ElectronThresholds
{
  double w_cut = std::numeric_limits<double>::infinity(); // delta ray, MeV
  double k_cut = std::numeric_limits<double>::infinity(); // brems photon, MeV
  bool restricted() const
  {
    return std::isfinite(w_cut) || std::isfinite(k_cut);
  }
};

// Options for the neutron binding (Phase 8 N1, D7). A material that
// declares a thermal S(alpha,beta) law must supply the thermal library;
// a declared law the library lacks is a hard bind error, never a silent
// fallback. Both v1 laws bind hydrogen (H1).
struct NeutronBindOptions
{
  neutron::ThermalLaw thermal_law = neutron::ThermalLaw::none;
  const NeutronThermalData *thermal = nullptr;
};

class Material
{
public:
  // (Z, fraction) pairs; fractions need not be pre-normalised.
  using Composition = std::vector<std::pair<int, double>>;

  // Build from atom (number) fractions or from weight (mass) fractions;
  // the other representation is derived via A_i. Fractions are
  // normalised. Throws RangeError/std::invalid_argument on: empty
  // composition, Z outside 1..100, non-positive fraction, non-positive
  // density.
  static Material from_atom_fractions(std::string name,
                                      const Composition &atom_fractions,
                                      double density_g_cm3);
  static Material from_weight_fractions(std::string name,
                                        const Composition &weight_fractions,
                                        double density_g_cm3);

  // Bind per-element CrossSectionTable views for all five photon
  // processes (table ids 1-5) plus the incoherent scattering function
  // S(x,Z) (id 6) and coherent form factor F(x,Z) (id 7), plus — Phase 6 —
  // whatever per-subshell photoelectric tables (ids 100+d) the library
  // carries for each element. The library must outlive this Material. The
  // 1-7 binding and all pre-Phase-6 APIs are untouched (Phases 2-5 stay
  // bit-for-bit); the subshell binding only adds the narrow queries the
  // photoelectric cascade needs.
  void bind(const DataLibrary &lib);
  bool is_bound() const { return bound_ != nullptr; }

  // --- composition ----------------------------------------------------
  const std::string &name() const { return name_; }
  double density() const { return density_g_cm3_; }
  const std::vector<int> &elements() const { return z_; }
  double mass_fraction(int z) const;
  // Number density in atoms/(barn*cm), so Sigma = sum N_i * sigma_i
  // (barns) needs no further unit juggling.
  double number_density(int z) const;

  // --- photon cross sections (require bind) ---------------------------
  // mass attenuation (cm^2/g) and macroscopic cross section (1/cm) of one
  // process at energy E (MeV). `side` selects the branch at a duplicated
  // edge energy (CrossSectionTable::at). Threshold processes contribute
  // exactly 0 below their first grid point; every other out-of-window
  // lookup propagates RangeError.
  double mu_rho(PhotonProcess p, double energy,
                EdgeSide side = EdgeSide::above) const;
  double sigma_macro(PhotonProcess p, double energy,
                     EdgeSide side = EdgeSide::above) const;

  // Totals over all five processes; the without-coherent variant is
  // XCOM's "total attenuation without coherent" and Phase 3's attenuation
  // baseline. Summation order is photoelectric, incoherent, pair_nuclear,
  // pair_electron (+ coherent for the with-coherent totals) — matching
  // the Phase 0 gate so the regression reproduces bit-for-bit.
  double mu_rho_total(double energy, EdgeSide side = EdgeSide::above) const;
  double mu_rho_total_without_coherent(double energy,
                                       EdgeSide side = EdgeSide::above) const;
  double sigma_macro_total(double energy,
                           EdgeSide side = EdgeSide::above) const;
  double
  sigma_macro_total_without_coherent(double energy,
                                     EdgeSide side = EdgeSide::above) const;

  // The energy window the photon lookups above are defined on — the range a
  // caller may query without a RangeError, given this material's elements
  // (require bind; std::logic_error before it, like the sibling accessors).
  //
  // The floor is the HIGHEST first grid point among the NON-threshold tables
  // (photoelectric, incoherent, coherent) over every element: below it a
  // lookup is off the bottom of some element's grid. The threshold tables
  // (pair production, ~2.09 MeV in the committed libraries) are deliberately
  // excluded, because absence of coverage below a threshold is 0 and not an
  // error — that is this class's own threshold-below-coverage policy, stated
  // at the top of this header, and a window that included them would claim
  // the material is unusable below 2 MeV.
  // The ceiling is the LOWEST last grid point over every element and EVERY
  // table, threshold ones included: above a table's top there is no such
  // exemption. In the committed libraries the photoelectric table is the
  // binding one at ~100 MeV.
  //
  // sim::compile() refuses a run whose transport cutoff sits below the floor
  // or whose source reaches above the ceiling — the same post-bind check the
  // neutron and electron windows already get, and the reason it cannot be a
  // sim::validate() rule: the window exists only once a Material is bound.
  double photon_e_min() const;
  double photon_e_max() const;

  // --- per-element quantities (require bind) --------------------------
  // Macroscopic cross section contributed by element z alone for process p
  // (1/cm): Sigma_i = N_i * sigma_i(E). The Compton process walks the
  // cumulative incoherent shares over elements to pick the struck atom (D3);
  // Z is not present -> RangeError.
  double element_sigma_macro(PhotonProcess p, int z, double energy,
                             EdgeSide side = EdgeSide::above) const;

  // --- per-subshell photoelectric xs (require bind; Phase 6 D1) --------
  // EADL designators of the subshells element z has per-subshell
  // photoelectric tables for (ascending; empty when the library carries
  // none for z). Z not present -> RangeError.
  const std::vector<int> &subshell_designators(int z) const;
  // Macroscopic photoelectric cross section of subshell d of element z
  // (1/cm). Below the subshell's edge the channel is closed: absence of
  // coverage is 0, exactly like a threshold process. Unknown designator ->
  // RangeError.
  double element_subshell_sigma_macro(int z, int d, double energy) const;

  // --- momentum-transfer factors (require bind) -----------------------
  // Incoherent scattering function S(x,Z) and coherent form factor
  // F(x,Z), x in inverse angstroms (Compton binding suppression / Rayleigh
  // angular shape). Z must be present in the composition.
  double scattering_function(int z, double x) const;
  double form_factor(int z, double x) const;

  // --- electron transport data (require bind_electron; Phase 7 E1) ----
  // Bind the derived stopping-power tables of electron.bin (ids 9/10,
  // docs/data_format.md 2.5) and precompute, cold, the material-level
  // tables the CSDA stepper walks per step (U4: flat arrays, non-virtual):
  //   * total stopping power S(E) [MeV/cm] on the union of the element
  //     grids, mixture rule Sigma_i N_i (S_col,i + S_rad,i);
  //   * CSDA range R(E) [cm] = integral dE'/S(E') from the grid floor,
  //     exact per segment for the log-log-tabulated S (each segment is a
  //     power law with a closed-form integral), plus its inverse.
  // The stepper never integrates at runtime — it walks R and its inverse;
  // the two round-trip to floating-point precision. Same lifetime rule as
  // bind(): the library must outlive this Material. Independent of the
  // photon binding — photon-only setups never call this, and every
  // photon API is untouched (Phases 2-6 stay bit-for-bit).
  // E1 signature (thresholds = +inf, no relaxation): TOTAL stopping only,
  // the restricted tables collapse to the total ones and no hard channel
  // opens — byte-for-byte the E1 behaviour.
  void bind_electron(const DataLibrary &lib);
  // E2 signature: additionally builds the Class II restricted stopping /
  // range tables and the macroscopic hard ionisation / bremsstrahlung cross
  // sections + per-channel spectrum samplers (all cold, flat, U4). When
  // `thresholds` is restricted, `relaxation` MUST be non-null (it supplies
  // the per-subshell binding energies the restricted collision loss removes
  // and the vacancy cascade the hard-ionisation Process feeds) and must
  // outlive this Material, like the library. Thresholds = +inf ignores
  // `relaxation` and reproduces the E1 tables exactly.
  // E3 optional argument: when `ms` is non-null the elastic multiple-
  // scattering sampler (Goudsmit-Saunderson over the id 11 angular data) and
  // the elastic transport tables are built cold from the SAME DataLibrary,
  // riding its lifetime like the E1/E2 tables. nullptr (the default) leaves
  // scattering unbound — the E1/E2 straight-line behaviour, bit-for-bit — so
  // photon-only and MS-off runs pay nothing. When requested, every element
  // MUST carry the elastic angular table (id 11) and the large-angle elastic
  // xs (id 2 — the magnitude the EEDL angular pdf pairs with; E4 D-E4-1),
  // else FormatError. An MsConfig with mu_cut enabled additionally builds
  // the E4 mixed-elastic hard channel (soft-cone GS + discrete hard events).
  void bind_electron(const DataLibrary &lib, ElectronThresholds thresholds,
                     const RelaxationData *relaxation = nullptr,
                     const MsConfig *ms = nullptr);
  bool is_electron_bound() const { return electron_bound_ != nullptr; }
  bool is_scattering_bound() const { return ms_.has_value(); }

  // Hot-path queries (Phase 7 E1 stepper). Lookup outside the bound grid
  // is a RangeError (never extrapolate); calls before bind_electron()
  // throw std::logic_error.
  double electron_stopping_power(double energy) const; // MeV/cm, TOTAL
  double electron_csda_range(double energy) const;     // cm, TOTAL
  // Inverse of electron_csda_range: range must be in [0, R(e_max)];
  // energy_at_range(0) is the grid floor (the ~100 eV table edge, below
  // every transport cutoff).
  double electron_energy_at_range(double range) const; // MeV
  // Coverage of the bound electron tables (the stepper's floor/ceiling).
  double electron_e_min() const;
  double electron_e_max() const;

  // --- Class II restricted transport (Phase 7 E2; require bind_electron) --
  // The RESTRICTED stopping power / range: soft (sub-threshold) continuous
  // loss only. Equal to the TOTAL tables when the binding thresholds were
  // +inf (the E1 A/B mode), so the ElectronLoop always walks these. Same
  // exact-per-segment integration and RangeError policy as the total tables.
  double electron_restricted_range(double energy) const;          // cm
  double electron_energy_at_restricted_range(double range) const; // MeV

  // Macroscopic HARD cross sections at E [1/cm] for the per-step free-path
  // competition (0 everywhere in the E1 A/B mode). Flat-table lookups (U4).
  double electron_sigma_hard_ionisation(double energy) const;
  double electron_sigma_hard_bremsstrahlung(double energy) const;

  // Per-channel event data the hard Processes walk (rare, per hard event).
  // Ionisation channels are (element, subshell) pairs with both an
  // ionisation cross section and a recoil spectrum; brems channels are per
  // element. Indices are stable for the Material's lifetime.
  std::size_t hard_ion_channel_count() const;
  int hard_ion_channel_z(std::size_t i) const;
  int hard_ion_channel_designator(std::size_t i) const;
  double hard_ion_channel_binding(std::size_t i) const; // MeV
  // Macroscopic hard xs of channel i at E [1/cm] (share for selection).
  double hard_ion_channel_xs(std::size_t i, double energy) const;
  // Sample the delta-ray energy (> w_cut) from channel i's recoil spectrum.
  double sample_hard_ion_delta(std::size_t i, double energy,
                               random::Rng &rng) const;

  std::size_t hard_brems_channel_count() const;
  int hard_brems_channel_z(std::size_t i) const;
  double hard_brems_channel_xs(std::size_t i, double energy) const;
  double sample_hard_brems_photon(std::size_t i, double energy,
                                  random::Rng &rng) const;

  // --- elastic multiple scattering (Phase 7 E3; require bind_electron+ms) --
  // Macroscopic elastic transport cross section Sigma_tr(E) [1/cm] and its
  // reciprocal, the transport mean free path [cm] — the stepper's s_max cap
  // reads the mfp. Sigma_tr = Sigma_el (1 - <mu>_single), derived cold from
  // the combined elastic angular law; in the E4 mixed mode (MsConfig::mu_cut
  // enabled) both refer to the SOFT cone only — the hard tail is resolved by
  // discrete events, not condensed. Throw std::logic_error if scattering
  // was not bound.
  double electron_sigma_transport(double energy) const; // 1/cm
  double electron_transport_mfp(double energy) const;   // cm
  // Sample cos(theta_net) for the net Goudsmit-Saunderson deflection over a
  // step of geometric length `path_cm` at `energy` (the production MS model,
  // D-E3-1). path_cm <= 0 -> 1.0 (no deflection). One uniform drawn.
  double sample_ms_deflection_cos(double energy, double path_cm,
                                  random::Rng &rng) const;
  // Highland/Gaussian A/B model (D-E3-1): cos(theta_net) from the small-angle
  // RMS formula over the material radiation length. Needs no angular data
  // beyond the radiation length; the permanent independent RMS cross-check.
  double radiation_length() const; // cm
  double sample_highland_deflection_cos(double energy, double path_cm,
                                        random::Rng &rng) const;

  // --- mixed / class-II elastic (Phase 7 E4; MsConfig::mu_cut enabled) ----
  // The hard elastic channel: single scatters with mu < mu_cut fired as
  // discrete events (HardElasticProcess), mirroring the E2 hard/soft split.
  // Bound only when bind_electron(..., ms) was called with cfg.mu_cut > -1;
  // otherwise the total is 0 everywhere (safe for an always-registered
  // process) and the channel list is empty.
  bool is_mixed_elastic_bound() const { return !elastic_channels_.empty(); }
  // Total macroscopic hard elastic cross section [1/cm]:
  // Sigma_i N_i sigma_el,i(E) P_i(mu < mu_cut | E). Flat lookup; 0.0 when
  // the mixed channel is not bound (never throws — the free-path competitor
  // reads it through the process manager on every material).
  double electron_sigma_hard_elastic(double energy) const;
  // Per-channel (per-element) shares for the struck-element selection, and
  // the deflection cosine sampled from that element's angular law restricted
  // to mu < mu_cut (the bound mu_cut is applied internally).
  std::size_t hard_elastic_channel_count() const;
  int hard_elastic_channel_z(std::size_t i) const;
  double hard_elastic_channel_xs(std::size_t i, double energy) const; // 1/cm
  double sample_hard_elastic_mu(std::size_t i, double energy,
                                random::Rng &rng) const;

  // --- soft-loss straggling + in-flight annihilation (Phase 7 E5) ---------
  // Soft-collision straggling coefficient (D-E5-2), built COLD at bind time
  // from the SAME committed recoil spectra the restricted subtraction uses:
  //   Omega2(E; w_cut) = sum_d N_d int_0^{w_cut} W^2 (dsig_ion,d/dW) dW
  // [MeV^2/cm]. The per-step soft-loss variance is Omega2 * ds. Equals the
  // full ionisation second moment at w_cut = +inf (the E1 A/B binding) and 0
  // when the library carries no recoil spectra (toy fixtures — zero-variance
  // straggling is then exact). Flat lookup (U4); throws std::logic_error
  // before bind_electron().
  double electron_soft_loss_variance(double energy) const; // MeV^2/cm

  // --- neutron transport data (require bind_neutron; Phase 8 N1) ----------
  // Third independent binding alongside bind() (photon) and bind_electron()
  // — photon-only and electron runs pay nothing (the E3 precedent). Cold:
  //   * expand the element composition to nuclides via the library's
  //     committed abundance directory (D4) — per-nuclide number densities;
  //   * build the MATERIAL-LEVEL union energy grid (merge of the bound
  //     nuclides' grids over their common coverage) and precompute Sigma_t
  //     on it — ONLY Sigma_t: the flight step needs nothing else, and it
  //     gets one binary search + fma, no per-nuclide loop. Per-channel
  //     splits are per-COLLISION work over the per-nuclide LinearXsTable
  //     views (stage N2+).
  //   * validate the declared thermal law (options): present in the
  //     thermal library, the bound nuclide (H1) present in this material,
  //     AWR consistent — hard FormatError otherwise.
  // Lifetime: the NeutronData (and its DataLibrary), and the thermal
  // library when a law is declared, must outlive this Material.
  void bind_neutron(const NeutronData &data,
                    const NeutronBindOptions &options = {});
  bool is_neutron_bound() const { return neutron_bound_ != nullptr; }

  // Hot-path flight-step lookup: macroscopic total cross section [1/cm]
  // at E (MeV) — one binary search + lin-lin fma on the flat union-grid
  // arrays. RangeError outside the bound coverage; std::logic_error
  // before bind_neutron().
  double neutron_sigma_total(double energy) const;
  // Coverage of the material union grid (intersection of the bound
  // nuclides' evaluations; a neutron below the floor terminates, D11).
  double neutron_e_min() const;
  double neutron_e_max() const;
  std::size_t neutron_grid_size() const; // memory is measured, not guessed

  // Per-nuclide access for the per-collision machinery (N2+): stable
  // indices for this Material's lifetime.
  std::size_t neutron_nuclide_count() const;
  std::uint64_t neutron_nuclide_za(std::size_t i) const;
  double neutron_nuclide_awr(std::size_t i) const;
  // atoms/(barn*cm) of nuclide i (element density * natural abundance).
  double neutron_nuclide_density(std::size_t i) const;
  // The nuclide's 1-based file index in the neutron library (for
  // NeutronData::xs lookups at collisions).
  std::size_t neutron_nuclide_index(std::size_t i) const;

  // --- per-nuclide channel roster (Phase 8 N2, N2-D2; require bind_neutron) --
  // A view of one reaction channel of a bound nuclide: its ENDF MT, transport
  // class, evaluated Q (MeV; 0 for the residual lump), and a pointer to its
  // cross-section table (barns; the residual and total carry no Q). The
  // physics layer walks (nuclide x channel) at a collision, accumulating
  // N_i sigma_c(E), then dispatches to the NeutronProcess handling `cls`.
  // Views only — the LinearXsTable references the neutron library, which must
  // outlive this Material (the N1 lifetime rule).
  struct NeutronChannelView
  {
    int mt = 0;
    neutron::NeutronChannelClass cls = neutron::NeutronChannelClass::residual;
    double q = 0.0;
    const LinearXsTable *xs = nullptr;
    std::size_t channel =
        0; // material-local channel index (for N3 view lookup)
  };
  std::size_t neutron_nuclide_channel_count(std::size_t i) const;
  NeutronChannelView neutron_channel(std::size_t i, std::size_t c) const;
  // Microscopic cross section (barns) of channel c of nuclide i at E — the
  // per-collision selection weight before the number-density factor.
  double neutron_channel_xs(std::size_t i, std::size_t c, double energy) const;

  // Sample the elastic CM scattering cosine of nuclide i at incident energy
  // E from its bound MT=2 angular table (N2-D5). A missing elastic angular
  // table is a hard bind error, so this is always available for a bound
  // material; std::logic_error before bind_neutron().
  double sample_neutron_elastic_mu(std::size_t i, double energy,
                                   random::Rng &rng) const;

  // --- per-channel inelastic scatter law (Phase 8 N3, N3-D3; views only) ----
  // The outgoing-neutron law of one slot of an inelastic channel. Exactly one
  // energy sampler pointer is non-null per `kind` (level uses two-body
  // kinematics from q + awr and no energy sampler); `angular` carries the CM
  // cosine of a level or the separate angle of an uncorrelated (spectrum /
  // evaporation) law, else null (isotropic). All pointers view the neutron
  // library, which must outlive this Material.
  struct NeutronScatterView
  {
    neutron::NeutronScatterLawKind kind = neutron::NeutronScatterLawKind::level;
    bool frame_cm = true;
    double q = 0.0;
    double awr = 1.0;
    const NeutronAngularTable *angular = nullptr;
    const KalbachSampler *kalbach = nullptr;
    const TabulatedAESampler *tabulated_ae = nullptr;
    const NeutronSpectrumSampler *spectrum = nullptr;
    const PairTable *evaporation = nullptr; // theta(E) + restriction U
  };
  // Slot count of inelastic channel c of nuclide i (>= 1 for an inelastic
  // channel, 0 for elastic / absorption / residual). Multi-law reactions have
  // two slots picked by applicability (N3-D2).
  std::size_t neutron_scatter_slot_count(std::size_t i, std::size_t c) const;
  NeutronScatterView neutron_scatter_slot(std::size_t i, std::size_t c,
                                          std::size_t slot) const;
  // Applicability weight of slot at incident energy E (1.0 for single-slot
  // channels) — the physics layer picks the slot proportional to these.
  double neutron_scatter_applicability(std::size_t i, std::size_t c,
                                       std::size_t slot, double energy) const;

  // --- per-channel photon source (Phase 8 N3, N3-D2; views only) -----------
  struct NeutronPhotonView
  {
    neutron::NeutronPhotonMode mode = neutron::NeutronPhotonMode::none;
    double level_energy = 0.0; // level_fallback: the single gamma energy (-Q)
    double awr = 1.0;          // primary-photon line energy shift
    const NeutronPhotonProduction *production = nullptr; // resolved mode
  };
  NeutronPhotonView neutron_photon_source(std::size_t i, std::size_t c) const;

  // The bound thermal law (none when the material declares no law) and
  // its cutoff energy (MeV; 0 when none): below it the bound law replaces
  // free-atom elastic for H1 (D7/D9 — consumed from stage N4).
  neutron::ThermalLaw neutron_thermal_law() const { return thermal_law_; }
  double neutron_thermal_cutoff() const { return thermal_cutoff_; }
  // Material temperature as kT (MeV) — a CONSTANT (293.6 K, the one
  // temperature the library is Doppler-broadened at; N4-D1). No setter in
  // v1: a freely settable temperature would silently contradict the bound
  // sigma tables. The free-gas target sampler and the thermal physics read
  // this; when a multi-temperature library lands it becomes a bind-time
  // field validated against the library (the seam is already here).
  double neutron_kT() const { return neutron::thermal_kT; }

  // --- bound thermal S(alpha,beta) law views (Phase 8 N4; views only) -------
  // Consumed by ThermalScatterProcess for the two thermal channels. Valid only
  // when a law is bound (neutron_thermal_law() != none); std::logic_error
  // otherwise. Lifetime: the sampler views the thermal library, which must
  // outlive this Material (the N1 lifetime rule).
  const TabulatedAESampler &neutron_thermal_inelastic_law() const;
  // The incoherent-elastic law is present only for laws carrying the elastic
  // parameters (H in H2O has it; H in CH2 does not). W is the Debye-Waller
  // factor (1/MeV) driving the closed-form mu sampler (N4-D5).
  bool neutron_thermal_has_elastic() const { return thermal_has_elastic_; }
  double neutron_thermal_debye_waller() const { return thermal_elastic_dw_; }
  // Macroscopic two-photon in-flight annihilation cross section for a
  // positron of kinetic energy E: n_e * sigma_Heitler(E) [1/cm], with n_e
  // the material electron density and sigma the analytic Heitler free-
  // electron-at-rest cross section (D-E5-3 — a documented closed-form
  // deviation from evaluated-data-first: EEDL carries no annihilation data).
  // Tabulated flat on the union grid at bind time (U4); throws
  // std::logic_error before bind_electron().
  double electron_sigma_annihilation(double energy) const; // 1/cm

private:
  struct Element
  {
    int z;
    double atom_fraction;  // normalised
    double mass_fraction;  // normalised
    double number_density; // atoms/(barn*cm)
    // Cross-section tables for processes 1..5, in enum order; filled by
    // bind(). Views into `bound_`.
    std::vector<CrossSectionTable> tables;
    // Momentum-transfer factor tables (ids 6 and 7), also filled by
    // bind(); std::optional because Element is default-constructed first.
    std::optional<FactorTable> incoherent_sf; // S(x,Z), id 6
    std::optional<FactorTable> coherent_ff;   // F(x,Z), id 7
    // Per-subshell photoelectric tables (ids 100+d) present in the
    // library for this element (Phase 6 D1): designators ascending, and
    // the tables parallel to them.
    std::vector<int> subshell_designators;
    std::vector<CrossSectionTable> subshell_tables;
  };

  Material() = default;
  const Element &element(int z) const;
  // Per-element mass-attenuation contribution of one process (cm^2/g),
  // 0 below a threshold process's coverage.
  double element_mu_rho(const Element &el, PhotonProcess p, double energy,
                        EdgeSide side) const;

  // Material-level electron tables, precomputed by bind_electron(). Parallel
  // flat arrays over the union grid; `range` is strictly increasing because
  // S > 0 everywhere, which makes the inverse lookup a plain binary search.
  // Both the TOTAL (E1) and RESTRICTED (E2 soft-only) stopping powers use
  // this shape, over the SAME grid.
  struct ElectronTables
  {
    std::vector<double> e, ln_e; // union grid, MeV
    std::vector<double> s, ln_s; // stopping power, MeV/cm
    std::vector<double> range;   // CSDA range from e.front(), cm
  };
  const ElectronTables &electron_tables() const; // throws before bind

  // Log-log interpolation of a stopping power table and its exact-per-segment
  // range / inverse-range (shared by the total and restricted tables).
  static double stopping_at(const ElectronTables &t, double energy,
                            const std::string &who);
  static double range_at(const ElectronTables &t, double energy,
                         const std::string &who);
  static double energy_at_range(const ElectronTables &t, double range,
                                const std::string &who);
  // Cold: build the per-channel hard-event data (E2). Called by
  // bind_electron when the thresholds are restricted.
  void build_hard_channels(const DataLibrary &lib,
                           const RelaxationData *relaxation);

  // Cold: build the elastic multiple-scattering sampler (E3) from the id 11
  // angular data + id 1 elastic xs, mixture-rule combining per-element
  // single-scatter Legendre moments. Called by bind_electron when `ms` is
  // supplied. Also computes the material radiation length (Highland).
  void build_scattering(const DataLibrary &lib, const MsConfig &cfg);

  // Cold: build the E5 columns on the union grid — the soft-collision
  // straggling coefficient Omega2(E; w_cut) from the committed recoil
  // spectra, and the Heitler in-flight annihilation cross section from the
  // composition's electron density. Called by bind_electron in both the
  // total (+inf) and restricted paths.
  void build_soft_variance(const DataLibrary &lib);
  void build_annihilation();

  // One hard-ionisation channel: an (element, subshell) pair carrying an
  // ionisation cross section and a recoil spectrum, with the subshell
  // binding energy from relaxation data (E2).
  struct IonChannel
  {
    int z, designator;
    double binding;         // MeV
    double number_density;  // atoms/(barn*cm) of the element
    CrossSectionTable xs;   // id 100+d, barns
    SpectrumSampler recoil; // id 200+d
  };
  struct BremsChannel
  {
    int z;
    double number_density;
    CrossSectionTable xs;     // id 3, barns
    SpectrumSampler spectrum; // id 8
  };
  // One hard-elastic channel (E4 mixed mode): an element's angular law
  // (id 11) viewed as a below-mu_cut tail sampler, plus its macroscopic
  // hard cross section tabulated flat on the MS energy grid (ms_e_).
  struct ElasticChannel
  {
    int z;
    SpectrumSampler tail;        // id 11; sampled below mu_cut
    std::vector<double> hard_xs; // N sigma_el P(mu < mu_cut), 1/cm, on ms_e_
  };

  std::string name_;
  double density_g_cm3_ = 0.0;
  std::vector<Element> components_;
  std::vector<int> z_; // element list, same order as components_
  const DataLibrary *bound_ = nullptr;
  ElectronTables electron_;            // TOTAL stopping (E1)
  ElectronTables electron_restricted_; // RESTRICTED stopping (E2)
  ElectronThresholds thresholds_;
  // Macroscopic hard cross sections over electron_.e (E2). Empty / zero in
  // the E1 A/B mode. Linear-in-E interpolation (they cross zero at low E).
  std::vector<double> sigma_hard_ion_, sigma_hard_brems_; // 1/cm
  std::vector<IonChannel> ion_channels_;
  std::vector<BremsChannel> brems_channels_;
  const DataLibrary *electron_bound_ = nullptr;
  // Elastic multiple scattering (E3). Empty unless bind_electron was passed an
  // MsConfig. radiation_length_cm_ is the Highland A/B model's only datum.
  std::optional<MultipleScatteringSampler> ms_;
  double radiation_length_cm_ = 0.0;
  // Mixed / class-II elastic (E4). Empty unless the MsConfig enabled mu_cut.
  // ms_e_/ln_ms_e_ is the (densified) MS energy grid the hard-xs columns are
  // tabulated on; sigma_hard_elastic_ is the per-channel sum.
  double elastic_mu_cut_ = -1.0;
  std::vector<double> ms_e_, ln_ms_e_;
  std::vector<double> sigma_hard_elastic_; // 1/cm, on ms_e_
  std::vector<ElasticChannel> elastic_channels_;
  // E5 columns on electron_.e: the soft-collision straggling coefficient
  // (linear interpolation, like the hard-xs columns — it vanishes at low E)
  // and the log-log-interpolated Heitler annihilation cross section.
  std::vector<double> omega2_;                   // MeV^2/cm
  std::vector<double> sigma_ann_, ln_sigma_ann_; // 1/cm

  // Neutron binding (Phase 8 N1). One entry per bound nuclide; the flat
  // union-grid Sigma_t arrays are the flight-step hot path (D7).
  // One outgoing-neutron law slot of an inelastic channel (Phase 8 N3). Exactly
  // one energy sampler is engaged per `kind` (level stores none); `angular`
  // supplies the CM cosine (level) or the separate angle of an uncorrelated
  // law. All cold views into the neutron library.
  struct NeutronScatterLaw
  {
    neutron::NeutronScatterLawKind kind;
    bool frame_cm;
    std::optional<NeutronAngularTable> angular;
    std::optional<KalbachSampler> kalbach;
    std::optional<TabulatedAESampler> tabulated_ae;
    std::optional<NeutronSpectrumSampler> spectrum;
    std::optional<PairTable> evaporation;
  };
  struct NeutronChannel
  {
    int mt;
    neutron::NeutronChannelClass cls;
    double q; // MeV; 0 for the residual lump
    // Reaction / residual cross section (barns). A view over the neutron
    // library for ordinary channels, over the THERMAL library for
    // thermal_inelastic, and EMPTY for thermal_elastic (its cross section is
    // the bind-time closed-form tabulation below). N4-D3: read only through
    // Material::neutron_channel_xs, never dereferenced by the walk.
    std::optional<LinearXsTable> xs;
    // N3: the inelastic outgoing-neutron law (>= 1 slot for inelastic; empty
    // otherwise) with its per-slot applicability, and the resolved photon
    // source (a key into the nuclide's photon_tables, or the fallback mode).
    std::vector<NeutronScatterLaw> slots;
    std::vector<PairTable> applicability; // per slot when multi-law
    neutron::NeutronPhotonMode photon_mode = neutron::NeutronPhotonMode::none;
    int photon_source_mt = -1; // key into NeutronNuclide::photon_tables
    // N4 thermal gating (H1 in a material with a bound law).
    // `thermal_gated_free` marks the free MT=2 channel that answers 0 below the
    // cutoff (replaced by the thermal channels there). thermal_elastic carries
    // its closed-form xs tabulated onto the below-cutoff material grid (owned):
    // BOTH the flat Sigma_t sum and neutron_channel_xs read this one
    // tabulation, so the N2-D2 walked-sum == flat assert stays exact (N4-D4).
    bool thermal_gated_free = false;
    std::vector<double> thermal_grid =
        {}; // below-cutoff abscissae (thermal_el)
    std::vector<double> thermal_sigma = {}; // matching closed-form sigma, barns
  };
  struct NeutronNuclide
  {
    std::uint64_t za;
    double awr;
    double number_density; // atoms/(barn*cm)
    std::size_t index;     // 1-based file index in the neutron library
    LinearXsTable total;   // transport total, barns
    // Per-nuclide channel roster (N2-D2) and the bound MT=2 elastic angular
    // sampler (N2-D5); both cold views into the neutron library.
    std::vector<NeutronChannel> channels;
    std::optional<NeutronAngularTable> elastic_angular;
    // N3: photon-production directories referenced by this nuclide's channels,
    // keyed by source MT (own MT, or the summary MT 3/4). std::map so nodes
    // are address-stable when the nuclide is moved into place at bind end.
    std::map<int, NeutronPhotonProduction> photon_tables;
  };
  // Cold: enumerate one nuclide's reaction tables into its channel roster
  // (N2-D2), bind its MT=2 elastic angular sampler (N2-D5), build the inelastic
  // scatter laws and resolve each channel's photon source (N3-D2). Static
  // because it only fills the passed nuclide; called only by bind_neutron.
  static void build_neutron_channels(const NeutronData &data, std::size_t index,
                                     NeutronNuclide &nuc);
  std::vector<NeutronNuclide> neutron_nuclides_;
  std::vector<double> neutron_e_;       // material union grid, MeV
  std::vector<double> neutron_sigma_t_; // macroscopic total, 1/cm
  const NeutronData *neutron_bound_ = nullptr;
  neutron::ThermalLaw thermal_law_ = neutron::ThermalLaw::none;
  double thermal_cutoff_ = 0.0;
  // Bound thermal-law state (N4): the incoherent-inelastic lab distribution
  // sampler and the incoherent-elastic Debye-Waller factor. Set at
  // bind_neutron when a law is declared; views the thermal library. The
  // bound cross section sigma_b is not kept: the thermal-elastic xs is
  // tabulated once at bind time (owned by the channel), so only W - which
  // drives the runtime mu sampler - survives onto the Material.
  std::optional<TabulatedAESampler> thermal_inelastic_sampler_;
  bool thermal_has_elastic_ = false;
  double thermal_elastic_dw_ = 0.0; // W, 1/MeV

  static Material finalize(std::string name, std::vector<Element> components,
                           double density_g_cm3);
};

} // namespace nse::data
