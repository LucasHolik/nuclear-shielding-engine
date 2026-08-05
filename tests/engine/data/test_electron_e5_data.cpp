// Phase 7 E5 (W2): the straggling / annihilation data layer —
//
//   * Material::electron_soft_loss_variance (Omega2): the toy
//     constant-spectrum element has an analytic Omega2 closed form; the
//     threshold sweep pins the +inf limit (the full ionisation second
//     moment), the w_cut^3/3 restricted form, and monotonicity;
//   * Material::electron_sigma_annihilation: exact against hand-computed
//     Heitler values (the closed form evaluated independently) times the
//     material electron density, at grid points;
//   * data::sample_soft_loss: mean/variance reproduction in BOTH branches
//     against the moment-matched contract, and the clamp's measured moment
//     distortion (mean preserved, variance reduced);
//   * committed-binary physics spot check: Omega2 for aluminium against the
//     free-electron Rutherford/Bohr closed form 0.1535 (Z/A) rho w_cut /
//     beta^2 [MeV^2/cm] — an independent cross-check of the EEDL-derived
//     second moment in the regime w_cut >> binding.

#include "nse/core/constants.hpp"
#include "nse/data/data_library.hpp"
#include "nse/data/electron_tables.hpp"
#include "nse/data/mapped_file.hpp"
#include "nse/data/material.hpp"
#include "nse/data/relaxation_data.hpp"
#include "nse/data/soft_loss_sampler.hpp"
#include "nse/random/rng.hpp"

#include "nsdb_builder.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <filesystem>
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

// The E2 toy element (test_electron_restricted.cpp): constant ionisation xs
// with a uniform recoil spectrum on [0, Wmax], so every Omega2 restriction
// has a closed form: E[W^2 . 1(W<w)] = w^3 / (3 Wmax) for w <= Wmax.
constexpr double kSigmaIon = 5.0;  // barns
constexpr double kWmax = 0.01;     // MeV
constexpr double kBinding = 0.002; // MeV
constexpr double kRad = 1e-9;      // MeV*barn

DataLibrary electron_lib()
{
  namespace t = nse::data;
  const std::vector<double> grid = {1e-4, 1e-2, 1.0, 100.0};
  const std::vector<double> col(grid.size(),
                                kSigmaIon * (kBinding + kWmax / 2));
  const std::vector<double> rad(grid.size(), kRad);
  const std::vector<double> ion(grid.size(), kSigmaIon);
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

TEST_CASE("Omega2: toy element matches the closed form across the w_cut sweep",
          "[e5][straggling][data]")
{
  const DataLibrary elib = electron_lib();
  const DataLibrary rlib = relax_lib();
  const RelaxationData relax(rlib);

  // +inf w_cut (the E1 binding): Omega2 is the FULL ionisation second
  // moment, N sigma Wmax^2/3.
  Material total = Material::from_atom_fractions("H", {{1, 1.0}}, 1.0);
  total.bind_electron(elib);
  const double n = total.number_density(1);
  const double full = n * kSigmaIon * kWmax * kWmax / 3.0;
  for(const double e : {1e-3, 0.05, 1.0, 50.0})
    CHECK_THAT(total.electron_soft_loss_variance(e), WithinRel(full, 1e-12));

  // Restricted binding: Omega2(w_cut) = N sigma w_cut^3 / (3 Wmax), the
  // uniform-spectrum closed form, monotone in w_cut and below the sharp
  // bound w_cut * (soft first moment) = w_cut * N sigma w_cut^2/(2 Wmax).
  double prev = 0.0;
  for(const double w_cut : {0.002, 0.004, 0.008})
  {
    Material m = Material::from_atom_fractions("H", {{1, 1.0}}, 1.0);
    m.bind_electron(elib, ElectronThresholds{w_cut, kInf}, &relax);
    const double omega2 = m.electron_soft_loss_variance(1.0);
    CHECK_THAT(omega2,
               WithinRel(n * kSigmaIon * w_cut * w_cut * w_cut / (3.0 * kWmax),
                         1e-12));
    CHECK(omega2 > prev);
    CHECK(omega2 <= w_cut * (n * kSigmaIon * w_cut * w_cut / (2.0 * kWmax)) *
                        (1 + 1e-12));
    prev = omega2;
  }
}

TEST_CASE("Omega2: queries before bind_electron throw", "[e5][straggling]")
{
  Material m = Material::from_atom_fractions("H", {{1, 1.0}}, 1.0);
  CHECK_THROWS_AS(m.electron_soft_loss_variance(1.0), std::logic_error);
  CHECK_THROWS_AS(m.electron_sigma_annihilation(1.0), std::logic_error);
}

TEST_CASE("Heitler annihilation xs: exact against hand-computed points",
          "[e5][annihilation][data]")
{
  const DataLibrary elib = electron_lib();
  Material m = Material::from_atom_fractions("H", {{1, 1.0}}, 1.0);
  m.bind_electron(elib);

  // sigma_Heitler per electron, barns, evaluated independently of the engine
  // (same closed form, hand-computed with m_e c^2 = 0.51099895 MeV and
  // r_e = 2.8179403262e-13 cm):
  //   E = 0.01 MeV -> 1.2791284342848808
  //   E = 1.0  MeV -> 0.1719295748428573
  //   E = 10.0 MeV -> 0.03829618953818693
  // The material table is n_e * sigma with n_e = N * Z (Z = 1 here), exact
  // at grid points (1e-2, 1.0 are grid points; 10.0 is log-log interpolated
  // between 1 and 100, so only the bracketing is checked there).
  const double n_e = m.number_density(1);
  CHECK_THAT(m.electron_sigma_annihilation(0.01),
             WithinRel(n_e * 1.2791284342848808, 1e-12));
  CHECK_THAT(m.electron_sigma_annihilation(1.0),
             WithinRel(n_e * 0.1719295748428573, 1e-12));
  const double mid = m.electron_sigma_annihilation(10.0);
  CHECK(mid < m.electron_sigma_annihilation(1.0));
  CHECK(mid > m.electron_sigma_annihilation(100.0));

  // Monotone decreasing over the transport window (the 1/beta rise toward
  // rest belongs to the at-rest terminate(), not this table).
  CHECK(m.electron_sigma_annihilation(0.01) >
        m.electron_sigma_annihilation(0.1));
}

TEST_CASE("soft-loss sampler: Gaussian branch reproduces both moments",
          "[e5][straggling]")
{
  random::Rng rng(0xE5E5, 1);
  const double mean = 1.0, var = 0.04; // mean = 5 sigma: Gaussian branch
  const int n = 200000;
  double s1 = 0.0, s2 = 0.0;
  for(int i = 0; i < n; ++i)
  {
    const double x = data::sample_soft_loss(mean, var, 10.0, rng);
    s1 += x;
    s2 += x * x;
  }
  const double m1 = s1 / n;
  const double m2 = s2 / n - m1 * m1;
  CHECK_THAT(m1, WithinAbs(mean, 3e-3));
  CHECK_THAT(m2, WithinRel(var, 2e-2));
}

TEST_CASE("soft-loss sampler: two-point branch matches both moments exactly "
          "in expectation",
          "[e5][straggling]")
{
  random::Rng rng(0xE5E5, 2);
  const double mean = 0.1, var = 0.09;       // mean < 3 sigma: two-point branch
  const double x_expect = mean + var / mean; // 1.0
  const double p_expect = mean / x_expect;   // 0.1
  const int n = 400000;
  double s1 = 0.0, s2 = 0.0;
  int at_x = 0, elsewhere = 0;
  for(int i = 0; i < n; ++i)
  {
    const double x = data::sample_soft_loss(mean, var, 10.0, rng);
    if(x == 0.0)
      continue;
    else if(std::abs(x - x_expect) < 1e-12)
      ++at_x;
    else
      ++elsewhere;
    s1 += x;
    s2 += x * x;
  }
  CHECK(elsewhere == 0); // the support really is {0, x}
  CHECK_THAT(static_cast<double>(at_x) / n, WithinAbs(p_expect, 2e-3));
  const double m1 = s1 / n;
  CHECK_THAT(m1, WithinAbs(mean, 2e-3));
  CHECK_THAT(s2 / n - m1 * m1, WithinRel(var, 3e-2));
}

TEST_CASE("soft-loss sampler: overdraw clamp preserves the mean, distorts "
          "the variance downward (measured)",
          "[e5][straggling]")
{
  // Two-point branch with x > max_loss: x clamps to max_loss and p rescales
  // to mean/max_loss — the mean survives exactly, the variance shrinks.
  random::Rng rng(0xE5E5, 3);
  const double mean = 0.1, var = 0.09, max_loss = 0.5; // x would be 1.0
  const int n = 400000;
  double s1 = 0.0, s2 = 0.0;
  for(int i = 0; i < n; ++i)
  {
    const double x = data::sample_soft_loss(mean, var, max_loss, rng);
    CHECK(x <= max_loss);
    s1 += x;
    s2 += x * x;
  }
  const double m1 = s1 / n;
  const double clamped_var = mean * max_loss - mean * mean; // p x^2 - mean^2
  CHECK_THAT(m1, WithinAbs(mean, 2e-3));
  CHECK_THAT(s2 / n - m1 * m1, WithinRel(clamped_var, 3e-2));
  CHECK(clamped_var < var); // the measured distortion direction

  // Degenerate corners draw nothing and return deterministically.
  const std::uint64_t before = rng.draw_index();
  CHECK(data::sample_soft_loss(0.0, 1.0, 1.0, rng) == 0.0);
  CHECK(data::sample_soft_loss(0.5, 0.0, 1.0, rng) == 0.5);
  CHECK(rng.draw_index() == before);
}

#ifdef NSE_TEST_DATA_DIR

TEST_CASE("Omega2 committed-data spot check: aluminium against the "
          "Rutherford/Bohr closed form",
          "[e5][straggling][committed]")
{
  const DataLibrary elib = DataLibrary::open(
      std::filesystem::path(NSE_TEST_DATA_DIR) / "processed" / "electron.bin");
  const DataLibrary rlib =
      DataLibrary::open(std::filesystem::path(NSE_TEST_DATA_DIR) / "processed" /
                        "relaxation.bin");
  const RelaxationData relax(rlib);
  Material al = Material::from_atom_fractions("Al", {{13, 1.0}}, 2.70);
  const double w_cut = 0.01; // MeV, well above the Al K edge (1.56 keV)
  al.bind_electron(elib, ElectronThresholds{w_cut, w_cut}, &relax);

  // Free-electron Rutherford: dsigma/dW ~ 1/W^2, so the restricted second
  // moment is linear in w_cut:
  //   Omega2 = 0.1535 (Z/A) rho w_cut / beta^2  [MeV^2/cm]
  // (2 pi r_e^2 m_e c^2 N_A = 0.1535 MeV cm^2/g). EEDL's bound-electron
  // spectra deviate from the free-electron form near the binding energies,
  // so the tolerance is honest, not tight: 35% covers the observed ~15-25%
  // deviation band across 0.1-10 MeV with margin (calibrated on the first
  // E5 build; the exact engine-side integral is pinned separately by the
  // toy closed form above and the pipeline gate data-side).
  for(const double e : {0.1, 1.0, 10.0})
  {
    const double m = core::kElectronMassMeV;
    const double beta2 = e * (e + 2.0 * m) / ((e + m) * (e + m));
    const double bohr = 0.1535 * (13.0 / 26.9815) * 2.70 * w_cut / beta2;
    CHECK_THAT(al.electron_soft_loss_variance(e), WithinRel(bohr, 0.35));
  }
}

#endif // NSE_TEST_DATA_DIR
