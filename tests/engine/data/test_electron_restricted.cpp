// Phase 7 E2 (W2): Material's Class II restricted stopping power, macroscopic
// hard cross sections and per-channel spectrum sampling. A synthetic element
// with a constant ionisation cross section and a UNIFORM recoil spectrum,
// where the restricted stopping power, the hard cross section and the
// subtracted mean all have exact closed forms — the same "toy element with
// analytic answers" pattern E1 used for the total stopping. The threshold
// sweep pins the E1 A/B mode (w_cut = k_cut = +inf reproduces the total
// tables exactly, hard xs == 0) at one end and the analytic split at the
// other.

#include "nse/data/data_library.hpp"
#include "nse/data/electron_tables.hpp"
#include "nse/data/mapped_file.hpp"
#include "nse/data/material.hpp"
#include "nse/data/relaxation_data.hpp"
#include "nse/random/rng.hpp"

#include "nsdb_builder.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <limits>
#include <vector>

using namespace nse;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using data::DataLibrary;
using data::ElectronThresholds;
using data::Material;
using data::RelaxationData;

namespace
{
constexpr double kInf = std::numeric_limits<double>::infinity();

// Toy element (Z=1): constant ionisation xs sigma_ion on subshell d=1 with a
// uniform recoil spectrum on [0, Wmax], plus a constant collision stopping
// table set to sigma_ion*(B + Wmax/2) exactly (pure ionisation, no
// excitation) and a negligible radiative table.
constexpr double kSigmaIon = 5.0;  // barns
constexpr double kWmax = 0.01;     // MeV
constexpr double kBinding = 0.002; // MeV
constexpr double kRad = 1e-9;      // MeV*barn (negligible radiative)

DataLibrary electron_lib()
{
  namespace t = nse::data;
  const std::vector<double> grid = {1e-4, 1e-2, 1.0, 100.0};
  const std::vector<double> col(grid.size(),
                                kSigmaIon * (kBinding + kWmax / 2));
  const std::vector<double> rad(grid.size(), kRad);
  const std::vector<double> ion(grid.size(), kSigmaIon);
  // Uniform recoil pdf on [0, Wmax] at two incident points spanning the grid.
  const std::vector<double> e_inc = {1e-4, 100.0};
  const std::vector<std::uint64_t> off = {0, 2, 4};
  const std::vector<double> eout = {0.0, kWmax, 0.0, kWmax};
  const std::vector<double> pdf = {1.0 / kWmax, 1.0 / kWmax, 1.0 / kWmax,
                                   1.0 / kWmax};
  test::NsdbBuilder b;
  b.xs_table(1, t::electron_table_id(t::ElectronTable::collision_stopping),
             grid, col);
  b.xs_table(1, t::electron_table_id(t::ElectronTable::radiative_stopping),
             grid, rad);
  b.xs_table(1, t::electron_subshell_table_id(1), grid, ion);
  b.spectrum_table(1, t::electron_recoil_spectrum_table_id(1), e_inc, off, eout,
                   pdf);
  return DataLibrary::from_file(
      data::MappedFile::from_buffer(b.build(), "<syn-e>"),
      data::VerifyHash::on);
}

DataLibrary relax_lib()
{
  test::NsdbBuilder b;
  b.u64(1, 1, 2, std::vector<std::uint64_t>{1}); // designators
  b.f64(1, 2, 2, std::vector<double>{kBinding}); // binding, MeV
  b.f64(1, 3, 2, std::vector<double>{2.0});      // occupancy
  return DataLibrary::from_file(
      data::MappedFile::from_buffer(b.build(), "<syn-r>"),
      data::VerifyHash::on);
}
} // namespace

TEST_CASE("restricted stopping: +inf thresholds reproduce the total tables")
{
  const DataLibrary elib = electron_lib();
  Material m = Material::from_atom_fractions("H", {{1, 1.0}}, 1.0);
  m.bind_electron(elib); // E1 signature

  for(const double e : {1e-3, 0.05, 1.0, 50.0})
  {
    CHECK(m.electron_restricted_range(e) == m.electron_csda_range(e));
    CHECK(m.electron_sigma_hard_ionisation(e) == 0.0);
    CHECK(m.electron_sigma_hard_bremsstrahlung(e) == 0.0);
  }
  CHECK(m.hard_ion_channel_count() == 0);
}

TEST_CASE("restricted stopping: analytic split at a finite w_cut")
{
  const DataLibrary elib = electron_lib();
  const DataLibrary rlib = relax_lib();
  const RelaxationData relax(rlib);
  Material m = Material::from_atom_fractions("H", {{1, 1.0}}, 1.0);
  const double w_cut = 0.004; // MeV
  m.bind_electron(elib, ElectronThresholds{w_cut, kInf}, &relax);

  const double n = m.number_density(1);        // atoms/(barn*cm)
  const double prob = (kWmax - w_cut) / kWmax; // 0.6
  const double emean = (kWmax * kWmax - w_cut * w_cut) / (2 * kWmax);

  REQUIRE(m.hard_ion_channel_count() == 1);
  CHECK(m.hard_ion_channel_z(0) == 1);
  CHECK(m.hard_ion_channel_designator(0) == 1);
  CHECK_THAT(m.hard_ion_channel_binding(0), WithinRel(kBinding, 1e-12));

  // Macroscopic hard ionisation xs = N * sigma_ion * P(W>w_cut).
  const double sig_hard = n * kSigmaIon * prob;
  CHECK_THAT(m.electron_sigma_hard_ionisation(1.0), WithinRel(sig_hard, 1e-10));
  CHECK_THAT(m.hard_ion_channel_xs(0, 1.0), WithinRel(sig_hard, 1e-10));
  CHECK(m.electron_sigma_hard_bremsstrahlung(1.0) == 0.0);

  // Restricted stopping is constant here: S_res = N*sigma_ion*[B t/Wmax +
  // t^2/(2 Wmax)] + N*rad. Check via the restricted range R = (E-e0)/S_res.
  const double s_res_col =
      n * kSigmaIon * (kBinding * w_cut / kWmax + w_cut * w_cut / (2 * kWmax));
  const double s_res = s_res_col + n * kRad;
  const double e0 = m.electron_e_min();
  CHECK_THAT(m.electron_restricted_range(1.0),
             WithinRel((1.0 - e0) / s_res, 1e-6));
  // Restricted range exceeds the total (less stopping power in the soft
  // channel), and the inverse round-trips.
  CHECK(m.electron_restricted_range(1.0) > m.electron_csda_range(1.0));
  const double r = m.electron_restricted_range(0.5);
  CHECK_THAT(m.electron_energy_at_restricted_range(r), WithinRel(0.5, 1e-6));

  // Sanity: subtracted hard mean per event reconstructs the total stopping.
  // S_total_col - S_res_col == N*sigma_ion*(B*prob + emean).
  const double s_total_col = n * kSigmaIon * (kBinding + kWmax / 2);
  CHECK_THAT(s_total_col - s_res_col,
             WithinRel(n * kSigmaIon * (kBinding * prob + emean), 1e-10));
}

TEST_CASE("restricted stopping: sampled delta energy matches the mean")
{
  const DataLibrary elib = electron_lib();
  const DataLibrary rlib = relax_lib();
  const RelaxationData relax(rlib);
  Material m = Material::from_atom_fractions("H", {{1, 1.0}}, 1.0);
  const double w_cut = 0.004;
  m.bind_electron(elib, ElectronThresholds{w_cut, kInf}, &relax);

  random::Rng rng(0xD1, 3);
  const int n = 200000;
  double sum = 0.0;
  int below = 0;
  for(int i = 0; i < n; ++i)
  {
    const double w = m.sample_hard_ion_delta(0, 1.0, rng);
    if(w < w_cut)
      ++below;
    sum += w;
  }
  CHECK(below == 0);
  // Uniform on [w_cut, Wmax] -> conditional mean (w_cut+Wmax)/2 = 0.007.
  CHECK_THAT(sum / n, WithinAbs((w_cut + kWmax) / 2, 5e-5));
}
