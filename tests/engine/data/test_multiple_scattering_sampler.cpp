// Phase 7 E3 (W2): the nse::data::MultipleScatteringSampler — the reusable
// Goudsmit-Saunderson net-deflection sampler. Validated against closed-form
// toy single-scatter laws where the transport moment and the limiting
// behaviours are exact, plus a statistical check that the sampled distribution
// reproduces the analytic <1 - cos> the reconstruction was built from.

#include "nse/data/multiple_scattering_sampler.hpp"
#include "nse/random/rng.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <vector>

using namespace nse;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using data::MsConfig;
using data::MultipleScatteringSampler;

namespace
{

// Isotropic single-scatter law f(mu) = 1/2 on [-1, 1] at three energies, unit
// macroscopic elastic cross section: G_1 = 0, so Sigma_tr = Sigma_el and the
// step's collision count s equals its path length.
MultipleScatteringSampler isotropic(MsConfig cfg = {})
{
  const std::vector<double> e = {0.1, 1.0, 10.0};
  const std::vector<std::vector<double>> mu = {
      {-1.0, 1.0}, {-1.0, 1.0}, {-1.0, 1.0}};
  const std::vector<std::vector<double>> pdf = {
      {0.5, 0.5}, {0.5, 0.5}, {0.5, 0.5}};
  const std::vector<double> sigma_el = {1.0, 1.0, 1.0};
  return MultipleScatteringSampler(e, mu, pdf, sigma_el, cfg);
}

// Forward-peaked law f(mu) = (1 + mu) / 2 (linear ramp, mass 1): G_1 =
// int mu (1+mu)/2 dmu = 1/3, so Sigma_tr = Sigma_el * (1 - 1/3) = 2/3.
MultipleScatteringSampler forward_peaked(MsConfig cfg = {})
{
  const std::vector<double> e = {1.0, 10.0};
  const std::vector<std::vector<double>> mu = {{-1.0, 1.0}, {-1.0, 1.0}};
  const std::vector<std::vector<double>> pdf = {{0.0, 1.0}, {0.0, 1.0}};
  const std::vector<double> sigma_el = {2.0, 2.0};
  return MultipleScatteringSampler(e, mu, pdf, sigma_el, cfg);
}

// A strongly forward-peaked screened-Rutherford law f(mu) ~ 1/(1 - mu + 2*eta)^2
// on a fine mu grid clustered at mu = 1 (G_1 ~ 0.9995 for eta = 2.5e-5) — the
// real-EEDL elastic regime. Such a law has Legendre moments out to l ~
// 1/sqrt(eta) (hundreds), so the truncated-L reconstruction rings at small s;
// this exercises the small-angle fallback.
MultipleScatteringSampler screened_rutherford(double eta_screen, double sigma_el,
                                              MsConfig cfg = {})
{
  const int n = 3000;
  std::vector<double> mu(n), pdf(n);
  for(int i = 0; i < n; ++i)
  {
    const double t = static_cast<double>(i) / (n - 1);
    mu[i] = 1.0 - 2.0 * std::pow(1.0 - t, 4.0); // dense near mu = 1
    const double d = 1.0 - mu[i] + 2.0 * eta_screen;
    pdf[i] = 1.0 / (d * d);
  }
  const std::vector<double> e = {1.0};
  const std::vector<std::vector<double>> mus = {mu};
  const std::vector<std::vector<double>> pdfs = {pdf};
  const std::vector<double> sig = {sigma_el};
  return MultipleScatteringSampler(e, mus, pdfs, sig, cfg);
}

} // namespace

TEST_CASE("MS sampler: transport moment matches the analytic law")
{
  const auto iso = isotropic();
  // Sigma_tr = Sigma_el (1 - G_1) = 1 * (1 - 0) = 1.
  CHECK_THAT(iso.sigma_transport(1.0), WithinRel(1.0, 1e-9));
  // <1 - cos> = 1 - exp(-s (1 - G_1)); s = path * sigma_el = path.
  CHECK_THAT(iso.mean_one_minus_cos(1.0, 0.5),
             WithinRel(1.0 - std::exp(-0.5), 1e-9));

  const auto fwd = forward_peaked();
  CHECK_THAT(fwd.sigma_transport(1.0), WithinRel(2.0 * (1.0 - 1.0 / 3.0), 1e-9));
  // s = path * 2; 1 - G_1 = 2/3.
  CHECK_THAT(fwd.mean_one_minus_cos(1.0, 0.25),
             WithinRel(1.0 - std::exp(-0.25 * 2.0 * (2.0 / 3.0)), 1e-9));
}

TEST_CASE("MS sampler: path length zero gives no deflection")
{
  const auto iso = isotropic();
  random::Rng rng(1, 0);
  for(int i = 0; i < 100; ++i)
    CHECK(iso.sample_deflection_cos(1.0, 0.0, rng) == 1.0);
  CHECK(iso.mean_one_minus_cos(1.0, 0.0) == 0.0);
}

TEST_CASE("MS sampler: many collisions relax to isotropic")
{
  // s = path * sigma_el = 500 collisions: essentially uniform on [-1, 1].
  const auto iso = isotropic();
  CHECK(iso.mean_one_minus_cos(1.0, 500.0) > 0.999);

  random::Rng rng(7, 0);
  double mean_cos = 0.0;
  const int n = 200000;
  for(int i = 0; i < n; ++i)
    mean_cos += iso.sample_deflection_cos(1.0, 500.0, rng);
  mean_cos /= n;
  CHECK_THAT(mean_cos, WithinAbs(0.0, 0.01)); // isotropic mean is 0
}

TEST_CASE("MS sampler: sampled mean reproduces the analytic first moment")
{
  // The strong end-to-end check: the reconstructed CDF, inverse-sampled,
  // must reproduce the <1 - cos> = 1 - exp(-s(1-G_1)) the moments predict.
  const auto iso = isotropic();
  const auto fwd = forward_peaked();
  random::Rng rng(42, 0);
  const int n = 400000;

  auto sampled_mean_omc = [&](const MultipleScatteringSampler &s, double energy,
                              double path) {
    double acc = 0.0;
    for(int i = 0; i < n; ++i)
      acc += 1.0 - s.sample_deflection_cos(energy, path, rng);
    return acc / n;
  };

  for(double path : {0.05, 0.2, 0.6})
  {
    CHECK_THAT(sampled_mean_omc(iso, 1.0, path),
               WithinAbs(iso.mean_one_minus_cos(1.0, path), 0.01));
    CHECK_THAT(sampled_mean_omc(fwd, 1.0, path),
               WithinAbs(fwd.mean_one_minus_cos(1.0, path), 0.01));
  }
}

TEST_CASE("MS sampler: strongly forward-peaked law is faithful at small s")
{
  // Regression for the small-s / very-forward-peaked reconstruction blow-up:
  // with G_1 ~ 0.9995 the truncated-Legendre series is unconverged at small s
  // and, before the fallback, produced <1-cos> ~ 100x too large and a spurious
  // ~15% backscatter per step. The sampled first moment must track the EXACT
  // mean_one_minus_cos across a path sweep (including small s, s = path here
  // since sigma_el = 1), and the backward fraction must stay tiny where the
  // true distribution is a narrow forward peak.
  const auto sr = screened_rutherford(2.5e-5, 1.0);
  const double g1 = 1.0 - sr.sigma_transport(1.0);
  CHECK(g1 > 0.999); // genuinely peaked

  random::Rng rng(2025, 0);
  const int n = 300000;
  for(double path : {4.0, 20.0, 100.0, 600.0}) // s = 4 .. 600 collisions
  {
    double omc = 0.0;
    long back = 0;
    for(int i = 0; i < n; ++i)
    {
      const double c = sr.sample_deflection_cos(1.0, path, rng);
      omc += 1.0 - c;
      if(c < 0.0)
        ++back;
    }
    omc /= n;
    const double exact = sr.mean_one_minus_cos(1.0, path);
    // Relative agreement on the mean (the pre-fix bug missed this by ~100x).
    CHECK_THAT(omc, WithinRel(exact, 0.05));
    // Small s => narrow forward peak => negligible backscatter (the pre-fix bug
    // put ~0.15 here). At the largest s a real backward tail is allowed.
    const double pback = static_cast<double>(back) / n;
    if(exact < 0.05)
      CHECK(pback < 0.01);
  }
}

TEST_CASE("MS sampler: forward-peaked law deflects less than isotropic")
{
  const auto iso = isotropic();
  const auto fwd = forward_peaked();
  // At equal collision count the forward-peaked law keeps more forward memory.
  // iso: s = 0.5, 1-G1 = 1;  fwd: s = 0.5, 1-G1 = 2/3.
  CHECK(fwd.mean_one_minus_cos(1.0, 0.25) < iso.mean_one_minus_cos(1.0, 0.5));
}

TEST_CASE("MS sampler: rejects malformed construction")
{
  const std::vector<double> e = {1.0};
  const std::vector<std::vector<double>> mu = {{-1.0, 1.0}};
  const std::vector<std::vector<double>> pdf = {{0.5, 0.5}};
  CHECK_THROWS(MultipleScatteringSampler({1.0, 1.0}, mu, pdf, {1.0})); // sizes
  CHECK_THROWS(MultipleScatteringSampler(e, mu, pdf, {-1.0}));         // sig<=0
  MsConfig bad;
  bad.legendre_terms = 0;
  CHECK_THROWS(MultipleScatteringSampler(e, mu, pdf, {1.0}, bad));
}
