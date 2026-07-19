// Phase 7 E3 (W2): Material's elastic multiple-scattering binding — the id 11
// angular data + id 1 elastic xs combined cold into a MultipleScatteringSampler
// and the transport mean free path, exercised through a synthetic electron.bin.
// The sampler internals are validated in test_multiple_scattering_sampler.cpp;
// here we check the DataLibrary -> Material plumbing and the mixture rule.

#include "nse/data/data_library.hpp"
#include "nse/data/errors.hpp"
#include "nse/data/mapped_file.hpp"
#include "nse/data/material.hpp"
#include "nse/random/rng.hpp"

#include "nsdb_builder.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace nse;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using data::DataLibrary;
using data::Material;
using data::MsConfig;

namespace
{
constexpr int kColId = 9, kRadId = 10, kElasticId = 1, kLargeId = 2,
              kAngId = 11;

DataLibrary wrap(const std::vector<std::byte> &bytes)
{
  return DataLibrary::from_file(data::MappedFile::from_buffer(bytes, "<syn>"),
                                data::VerifyHash::on);
}

MsConfig small_cfg()
{
  MsConfig c;
  c.legendre_terms = 32;
  c.mu_bins = 128;
  c.path_bins = 40;
  c.s_min = 1e-3;
  c.s_max = 1e3;
  return c;
}

// A one-element (Z=1) synthetic electron.bin: constant stopping (id 9/10),
// constant elastic xs (id 1), isotropic elastic angular law (id 11) at two
// incident energies. Isotropic => G_1 = 0 => Sigma_tr = Sigma_el.
DataLibrary iso_lib(double sigma_el_barns)
{
  const std::vector<double> grid = {0.01, 1.0, 100.0};
  const std::vector<double> stop = {1.0, 1.0, 1.0};
  const std::vector<double> elastic(grid.size(), sigma_el_barns);
  const std::vector<double> e_ang = {0.1, 10.0};
  const std::vector<std::uint64_t> offs = {0, 2, 4};
  const std::vector<double> mu = {-1.0, 1.0, -1.0, 1.0};
  const std::vector<double> pdf = {0.5, 0.5, 0.5, 0.5};
  test::NsdbBuilder b;
  b.xs_table(1, kColId, grid, stop);
  b.xs_table(1, kRadId, grid, stop);
  b.xs_table(1, kElasticId, grid, elastic);
  b.xs_table(1, kLargeId, grid, elastic); // E4 pairing: MS reads id 2
  b.angular_table(1, kAngId, e_ang, offs, mu, pdf);
  return wrap(b.build());
}

// Same one-element bin but with a forward-peaked ramp elastic law f(mu) =
// (1 + mu), which does NOT integrate to 1: its mass is 2. The normalised first
// moment is G_1 = 1/3 regardless of the mass, so Sigma_tr = Sigma_el * 2/3 —
// the value only comes out right if the per-element moments are renormalised by
// their true G_0 (not by an already-overwritten g[0]).
DataLibrary ramp_lib(double sigma_el_barns)
{
  const std::vector<double> grid = {0.01, 1.0, 100.0};
  const std::vector<double> stop = {1.0, 1.0, 1.0};
  const std::vector<double> elastic(grid.size(), sigma_el_barns);
  const std::vector<double> e_ang = {0.1, 10.0};
  const std::vector<std::uint64_t> offs = {0, 2, 4};
  const std::vector<double> mu = {-1.0, 1.0, -1.0, 1.0};
  const std::vector<double> pdf = {0.0, 2.0, 0.0,
                                   2.0}; // f(mu) = 1 + mu, mass 2
  test::NsdbBuilder b;
  b.xs_table(1, kColId, grid, stop);
  b.xs_table(1, kRadId, grid, stop);
  b.xs_table(1, kElasticId, grid, elastic);
  b.xs_table(1, kLargeId, grid, elastic); // E4 pairing: MS reads id 2
  b.angular_table(1, kAngId, e_ang, offs, mu, pdf);
  return wrap(b.build());
}

} // namespace

TEST_CASE("Material MS: unbound scattering queries throw", "[material][ms]")
{
  const DataLibrary lib = iso_lib(2.0);
  Material m = Material::from_atom_fractions("H", {{1, 1.0}}, 1.0);
  m.bind_electron(lib); // E1 mode, no ms
  CHECK_FALSE(m.is_scattering_bound());
  CHECK_THROWS_AS(m.electron_sigma_transport(1.0), std::logic_error);
  CHECK_THROWS_AS(m.radiation_length(), std::logic_error);
}

TEST_CASE("Material MS: transport cross section from isotropic law",
          "[material][ms]")
{
  const double sigma_el = 3.0; // barns
  const DataLibrary lib = iso_lib(sigma_el);
  Material m = Material::from_atom_fractions("H", {{1, 1.0}}, 1.0);
  const MsConfig cfg = small_cfg();
  m.bind_electron(lib, {}, nullptr, &cfg);
  REQUIRE(m.is_scattering_bound());

  // Isotropic: Sigma_tr = Sigma_el = N * sigma_el.
  const double sigma_macro = m.number_density(1) * sigma_el;
  CHECK_THAT(m.electron_sigma_transport(1.0), WithinRel(sigma_macro, 1e-6));
  CHECK_THAT(m.electron_transport_mfp(1.0), WithinRel(1.0 / sigma_macro, 1e-6));

  // Sampled net deflection reproduces the analytic <1 - cos> = 1 - exp(-s).
  random::Rng rng(3, 0);
  const double path = 0.3 / sigma_macro; // s = path * Sigma_el = 0.3
  double acc = 0.0;
  const int n = 300000;
  for(int i = 0; i < n; ++i)
    acc += 1.0 - m.sample_ms_deflection_cos(1.0, path, rng);
  CHECK_THAT(acc / n, WithinAbs(1.0 - std::exp(-0.3), 0.01));
  CHECK(m.sample_ms_deflection_cos(1.0, 0.0, rng) == 1.0);
}

TEST_CASE("Material MS: non-unit-mass angular pdf is renormalised",
          "[material][ms]")
{
  // Regression: a tabulated elastic pdf whose integral is not 1 (here mass 2,
  // f(mu) = 1 + mu). Its normalised G_1 is 1/3, so Sigma_tr = Sigma_el * 2/3.
  // A normalisation that divides the moments by an already-overwritten g[0]
  // leaves G_1 at its raw value (2/3 here), halving Sigma_tr — and for a truly
  // forward-peaked real law it drives Sigma_tr NEGATIVE (spurious backscatter).
  const double sigma_el = 5.0; // barns
  const DataLibrary lib = ramp_lib(sigma_el);
  Material m = Material::from_atom_fractions("H", {{1, 1.0}}, 1.0);
  const MsConfig cfg = small_cfg();
  m.bind_electron(lib, {}, nullptr, &cfg);
  REQUIRE(m.is_scattering_bound());

  const double sigma_macro = m.number_density(1) * sigma_el;
  // G_1 = 1/3 -> Sigma_tr = Sigma_el * (1 - 1/3) = (2/3) Sigma_el, strictly
  // positive. (The bug gave (1/3) Sigma_el; a more peaked law, < 0.)
  CHECK_THAT(m.electron_sigma_transport(1.0),
             WithinRel(sigma_macro * (2.0 / 3.0), 1e-6));
  CHECK(m.electron_sigma_transport(1.0) > 0.0);
}

TEST_CASE("Material MS: Highland model is available and bounded",
          "[material][ms]")
{
  const DataLibrary lib = iso_lib(2.0);
  Material m = Material::from_atom_fractions("H", {{1, 1.0}}, 1.0);
  const MsConfig cfg = small_cfg();
  m.bind_electron(lib, {}, nullptr, &cfg);
  CHECK(m.radiation_length() > 0.0);
  random::Rng rng(9, 0);
  for(int i = 0; i < 1000; ++i)
  {
    const double c = m.sample_highland_deflection_cos(1.0, 0.05, rng);
    CHECK(c >= -1.0);
    CHECK(c <= 1.0);
  }
  CHECK(m.sample_highland_deflection_cos(1.0, 0.0, rng) == 1.0);
}

TEST_CASE("Material MS: pairing - the sampler magnitude is the large-angle "
          "xs (id 2)",
          "[material][ms]")
{
  // E4 D-E4-1: the EEDL angular pdf is the large-angle distribution, so
  // Sigma_el for collision counting is id 2 (MT=525), not the id 1 total.
  // Fixture with id 2 == id 1 / 2: Sigma_tr must follow id 2.
  const double sig_tot = 4.0, sig_large = 2.0;
  const std::vector<double> grid = {0.01, 1.0, 100.0};
  const std::vector<double> stop(grid.size(), 1.0);
  const std::vector<double> tot(grid.size(), sig_tot);
  const std::vector<double> large(grid.size(), sig_large);
  const std::vector<double> e_ang = {0.1, 10.0};
  const std::vector<std::uint64_t> offs = {0, 2, 4};
  const std::vector<double> mu = {-1.0, 1.0, -1.0, 1.0};
  const std::vector<double> pdf = {0.5, 0.5, 0.5, 0.5};
  test::NsdbBuilder b;
  b.xs_table(1, kColId, grid, stop);
  b.xs_table(1, kRadId, grid, stop);
  b.xs_table(1, kElasticId, grid, tot);
  b.xs_table(1, kLargeId, grid, large);
  b.angular_table(1, kAngId, e_ang, offs, mu, pdf);
  const DataLibrary lib = wrap(b.build());

  Material m = Material::from_atom_fractions("H", {{1, 1.0}}, 1.0);
  const MsConfig cfg = small_cfg();
  m.bind_electron(lib, {}, nullptr, &cfg);
  // Isotropic: Sigma_tr = Sigma_el(id 2) = N * sig_large, NOT N * sig_tot.
  CHECK_THAT(m.electron_sigma_transport(1.0),
             WithinRel(m.number_density(1) * sig_large, 1e-6));
}

TEST_CASE("Material MS: moments interpolate log-log across grid gaps",
          "[material][ms]")
{
  // E4 D-E4-1: between tabulated angular rows the momentum-transfer moments
  // (1 - G_l) interpolate log-log in energy. Two rows with G_1 = -1/3 and
  // G_1 = +1/3 (ramp laws): at the geometric mid-energy the interpolated
  // 1 - G_1 must be the geometric mean sqrt(4/3 * 2/3), not the arithmetic
  // one (= 1). Linear-in-value interpolation across EEDL's 0.256 -> 10 MeV
  // grid hole is what over-predicted low-Z backscatter at E3.
  const double sigma_el = 3.0;
  const std::vector<double> grid = {0.001, 1.0, 1000.0};
  const std::vector<double> stop(grid.size(), 1.0);
  const std::vector<double> el(grid.size(), sigma_el);
  const std::vector<double> e_ang = {0.01, 100.0}; // 4-decade gap
  const std::vector<std::uint64_t> offs = {0, 2, 4};
  const std::vector<double> mu = {-1.0, 1.0, -1.0, 1.0};
  // f(mu) = (1 -/+ mu)/2: G_1 = -/+ 1/3.
  const std::vector<double> pdf = {1.0, 0.0, 0.0, 1.0};
  test::NsdbBuilder b;
  b.xs_table(1, kColId, grid, stop);
  b.xs_table(1, kRadId, grid, stop);
  b.xs_table(1, kElasticId, grid, el);
  b.xs_table(1, kLargeId, grid, el);
  b.angular_table(1, kAngId, e_ang, offs, mu, pdf);
  const DataLibrary lib = wrap(b.build());

  Material m = Material::from_atom_fractions("H", {{1, 1.0}}, 1.0);
  const MsConfig cfg = small_cfg(); // max_grid_ratio 1.25 densifies the gap
  m.bind_electron(lib, {}, nullptr, &cfg);
  const double sigma_macro = m.number_density(1) * sigma_el;
  // Geometric mid-energy of [0.01, 100] is 1.0; expected 1 - G_1 there is
  // sqrt((4/3)(2/3)) = 0.9428, well separated from the linear-in-value 1.0.
  CHECK_THAT(m.electron_sigma_transport(1.0),
             WithinRel(sigma_macro * std::sqrt(8.0) / 3.0, 2e-3));
  // Row values are exact at the tabulated ends.
  CHECK_THAT(m.electron_sigma_transport(0.01),
             WithinRel(sigma_macro * 4.0 / 3.0, 1e-6));
  CHECK_THAT(m.electron_sigma_transport(100.0),
             WithinRel(sigma_macro * 2.0 / 3.0, 1e-6));
}

TEST_CASE("Material MS: soft-cone split has exact closed forms",
          "[material][ms][mixed]")
{
  // E4 D-E4-2 on the isotropic toy with mu_cut = 0: the hard tail is half
  // the collisions (P(mu < 0) = 1/2), the soft law is U(0, 1) with G_1 =
  // 1/2, so Sigma_soft = Sigma_el / 2 and Sigma_tr^soft = Sigma_soft * 1/2.
  const double sigma_el = 3.0;
  const DataLibrary lib = iso_lib(sigma_el);
  Material m = Material::from_atom_fractions("H", {{1, 1.0}}, 1.0);
  MsConfig cfg = small_cfg();
  cfg.mu_cut = 0.0;
  m.bind_electron(lib, {}, nullptr, &cfg);
  REQUIRE(m.is_mixed_elastic_bound());

  const double sigma_macro = m.number_density(1) * sigma_el;
  CHECK_THAT(m.electron_sigma_hard_elastic(1.0),
             WithinRel(0.5 * sigma_macro, 1e-6));
  CHECK_THAT(m.electron_sigma_transport(1.0),
             WithinRel(0.25 * sigma_macro, 1e-6));
  REQUIRE(m.hard_elastic_channel_count() == 1);
  CHECK(m.hard_elastic_channel_z(0) == 1);
  CHECK_THAT(m.hard_elastic_channel_xs(0, 1.0),
             WithinRel(0.5 * sigma_macro, 1e-6));

  // The tail sampler draws mu ~ U(-1, 0): mean -1/2, never above mu_cut.
  random::Rng rng(11, 0);
  double acc = 0.0, mu_min = 1.0, mu_max = -1.0;
  const int n = 200000;
  for(int i = 0; i < n; ++i)
  {
    const double mu = m.sample_hard_elastic_mu(0, 1.0, rng);
    acc += mu;
    mu_min = std::min(mu_min, mu);
    mu_max = std::max(mu_max, mu);
  }
  CHECK(mu_min >= -1.0);
  CHECK(mu_max <= 0.0);
  CHECK_THAT(acc / n, WithinAbs(-0.5, 0.005));
}

TEST_CASE("Material MS: mu_cut at or above the angular support cut is a "
          "FormatError",
          "[material][ms][mixed]")
{
  // E4 review regression: EEDL cuts every id 11 row at mu = 0.999999, so a
  // mu_cut in [0.999999, 1) passes the bind-time `mu_cut < 1` guard yet
  // leaves an empty soft cone. restrict_to_cone read one past the mu array
  // hunting the cone edge (heap overflow); it must instead surface the
  // no-soft-mass FormatError.
  const std::vector<double> grid = {0.01, 1.0, 100.0};
  const std::vector<double> stop(grid.size(), 1.0);
  const std::vector<double> el(grid.size(), 3.0);
  const std::vector<double> e_ang = {0.1, 10.0};
  const std::vector<std::uint64_t> offs = {0, 2, 4};
  const double cut = 0.999999; // the EEDL large-angle support cut
  const std::vector<double> mu = {-1.0, cut, -1.0, cut};
  const std::vector<double> pdf = {0.5, 0.5, 0.5, 0.5};
  test::NsdbBuilder b;
  b.xs_table(1, kColId, grid, stop);
  b.xs_table(1, kRadId, grid, stop);
  b.xs_table(1, kElasticId, grid, el);
  b.xs_table(1, kLargeId, grid, el);
  b.angular_table(1, kAngId, e_ang, offs, mu, pdf);
  const DataLibrary lib = wrap(b.build());

  for(const double mu_cut : {cut, 0.9999995})
  {
    Material m = Material::from_atom_fractions("H", {{1, 1.0}}, 1.0);
    MsConfig cfg = small_cfg();
    cfg.mu_cut = mu_cut;
    CHECK_THROWS_AS(m.bind_electron(lib, {}, nullptr, &cfg), data::FormatError);
  }
  // Just below the support cut the cone is razor-thin but valid.
  {
    Material m = Material::from_atom_fractions("H", {{1, 1.0}}, 1.0);
    MsConfig cfg = small_cfg();
    cfg.mu_cut = 0.999998;
    m.bind_electron(lib, {}, nullptr, &cfg);
    CHECK(m.is_mixed_elastic_bound());
  }
}

TEST_CASE("Material MS: re-bind without an MsConfig clears the scattering "
          "binding",
          "[material][ms]")
{
  // Phase 7 review regression: bind_electron cleared the E4 mixed-elastic
  // state on re-bind but left ms_ engaged, so a re-bind without an MsConfig
  // kept serving the PREVIOUS binding's sampler and transport tables instead
  // of throwing the unbound-query logic_error.
  const DataLibrary lib = iso_lib(2.0);
  Material m = Material::from_atom_fractions("H", {{1, 1.0}}, 1.0);
  MsConfig cfg = small_cfg();
  cfg.mu_cut = 0.0; // mixed, so the hard-elastic state is exercised too
  m.bind_electron(lib, {}, nullptr, &cfg);
  REQUIRE(m.is_scattering_bound());
  REQUIRE(m.is_mixed_elastic_bound());

  m.bind_electron(lib); // E1 re-bind: no ms
  CHECK_FALSE(m.is_scattering_bound());
  CHECK_FALSE(m.is_mixed_elastic_bound());
  CHECK(m.electron_sigma_hard_elastic(1.0) == 0.0);
  CHECK_THROWS_AS(m.electron_sigma_transport(1.0), std::logic_error);
  CHECK_THROWS_AS(m.radiation_length(), std::logic_error);
  random::Rng rng(11, 0);
  CHECK_THROWS_AS(m.sample_ms_deflection_cos(1.0, 0.1, rng), std::logic_error);

  // Re-binding WITH an MsConfig again rebuilds a live sampler.
  m.bind_electron(lib, {}, nullptr, &cfg);
  CHECK(m.is_scattering_bound());
  CHECK(m.is_mixed_elastic_bound());
}

TEST_CASE("Material MS: requesting MS without id 11 is a FormatError",
          "[material][ms]")
{
  // Stopping + elastic xs present, but no angular table.
  const std::vector<double> grid = {0.01, 1.0, 100.0};
  const std::vector<double> v(grid.size(), 1.0);
  test::NsdbBuilder b;
  b.xs_table(1, kColId, grid, v);
  b.xs_table(1, kRadId, grid, v);
  b.xs_table(1, kElasticId, grid, v);
  b.xs_table(1, kLargeId, grid, v);
  const DataLibrary lib = wrap(b.build());
  Material m = Material::from_atom_fractions("H", {{1, 1.0}}, 1.0);
  const MsConfig cfg = small_cfg();
  CHECK_THROWS_AS(m.bind_electron(lib, {}, nullptr, &cfg), data::FormatError);
}
