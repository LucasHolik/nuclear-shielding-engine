// Phase 7 E2 (W2): the nse::data::SpectrumSampler — the reusable ragged
// secondary-spectrum sampler. Validated against closed-form toy distributions
// (uniform and triangular pdfs) where the mass, restricted mean and the
// inverse CDF are all exact, plus the incident-energy convex-combination
// consistency that makes sigma_hard = sigma·prob_above self-consistent.

#include "nse/data/data_library.hpp"
#include "nse/data/mapped_file.hpp"
#include "nse/data/spectrum_sampler.hpp"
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
using data::SpectrumSampler;

namespace
{

DataLibrary wrap(const std::vector<std::byte> &bytes)
{
  return DataLibrary::from_file(data::MappedFile::from_buffer(bytes, "<syn>"),
                                data::VerifyHash::on);
}

// One flat (uniform) distribution on [0,1] at a single incident energy, plus
// a triangular pdf rising 0->2 on [0,1] at a second incident energy.
DataLibrary toy_lib()
{
  const std::vector<double> e_inc = {1.0, 10.0};
  const std::vector<std::uint64_t> offsets = {0, 2, 4};
  const std::vector<double> eout = {0.0, 1.0, /*tri*/ 0.0, 1.0};
  const std::vector<double> pdf = {1.0, 1.0, /*tri*/ 0.0, 2.0};
  test::NsdbBuilder b;
  b.spectrum_table(1, 8, e_inc, offsets, eout, pdf);
  return wrap(b.build());
}

} // namespace

TEST_CASE("spectrum sampler: uniform distribution integrals are exact")
{
  const DataLibrary lib = toy_lib();
  const SpectrumSampler s(lib, 1, 8);

  // Uniform pdf=1 on [0,1] at E=1: P(W>t) = 1-t, E[W·1(W>t)] = (1-t²)/2.
  CHECK_THAT(s.prob_above(1.0, 0.0), WithinRel(1.0, 1e-12));
  CHECK_THAT(s.prob_above(1.0, 0.25), WithinRel(0.75, 1e-12));
  CHECK_THAT(s.energy_above(1.0, 0.0), WithinRel(0.5, 1e-12));
  CHECK_THAT(s.energy_above(1.0, 0.5), WithinRel((1.0 - 0.25) / 2.0, 1e-12));
  CHECK(s.prob_above(1.0, 2.0) == 0.0); // above support
}

TEST_CASE("spectrum sampler: triangular distribution integrals are exact")
{
  const DataLibrary lib = toy_lib();
  const SpectrumSampler s(lib, 1, 8);

  // Triangular pdf(x)=2x on [0,1] at E=10 (norm=1): P(W>t)=1-t²,
  // E[W·1(W>t)] = ∫_t^1 2x² dx = 2/3 (1 - t³).
  CHECK_THAT(s.prob_above(10.0, 0.0), WithinRel(1.0, 1e-12));
  CHECK_THAT(s.prob_above(10.0, 0.5), WithinRel(0.75, 1e-12));
  CHECK_THAT(s.energy_above(10.0, 0.0), WithinRel(2.0 / 3.0, 1e-12));
  CHECK_THAT(s.energy_above(10.0, 0.5),
             WithinRel(2.0 / 3.0 * (1.0 - 0.125), 1e-12));
}

TEST_CASE("spectrum sampler: sampled histogram matches the restricted pdf")
{
  const DataLibrary lib = toy_lib();
  const SpectrumSampler s(lib, 1, 8);
  random::Rng rng(0x5EED, 1);

  // Uniform on [0,1] restricted to >0.25 -> uniform on [0.25,1]; check the
  // sample mean against the analytic conditional mean 0.625.
  const double cutoff = 0.25;
  const int n = 200000;
  double sum = 0.0;
  int below = 0;
  for(int i = 0; i < n; ++i)
  {
    const double w = s.sample_above(1.0, cutoff, rng);
    if(w < cutoff)
      ++below;
    sum += w;
  }
  CHECK(below == 0);
  CHECK_THAT(sum / n, WithinAbs(0.625, 3e-3));
}

TEST_CASE("spectrum sampler: incident interpolation is a convex combination")
{
  const DataLibrary lib = toy_lib();
  const SpectrumSampler s(lib, 1, 8);

  // Halfway (in log E) between the uniform (E=1) and triangular (E=10)
  // distributions, prob_above/energy_above are the convex combination with
  // f = 0.5. At sqrt(10): uniform P(>0.5)=0.5, triangular P(>0.5)=0.75.
  const double e = std::sqrt(10.0);
  CHECK_THAT(s.prob_above(e, 0.5), WithinRel(0.5 * 0.5 + 0.5 * 0.75, 1e-12));
  const double eu = (1.0 - 0.25) / 2.0;        // uniform energy_above(0.5)
  const double et = 2.0 / 3.0 * (1.0 - 0.125); // triangular energy_above(0.5)
  CHECK_THAT(s.energy_above(e, 0.5), WithinRel(0.5 * eu + 0.5 * et, 1e-12));

  // The sampled tail must match: mean over many samples equals
  // energy_above/prob_above at that energy.
  random::Rng rng(0x1234, 7);
  const int n = 300000;
  double sum = 0.0;
  for(int i = 0; i < n; ++i)
    sum += s.sample_above(e, 0.5, rng);
  const double expect = s.energy_above(e, 0.5) / s.prob_above(e, 0.5);
  CHECK_THAT(sum / n, WithinAbs(expect, 4e-3));
}

TEST_CASE("spectrum sampler: angular support (negative outgoing axis) "
          "normalises over the full support")
{
  // E4 review regression: norm_ was computed as the mass above 0, which is
  // the full-support mass only for energy spectra. On an angular table
  // (outgoing axis mu = cos(theta), support from -1) that made prob_below /
  // prob_above wrong by the backward-mass fraction (an isotropic law gave
  // prob_below(E, 0) = 1, twice the true 0.5) and skewed sample_below's row
  // blend wherever the bracketing rows carried different backward masses.
  //
  // Two rows: isotropic on [-1, 1] (E=1) and forward-ramp f = (1+mu)/2
  // (E=10). All masses below are exact closed forms.
  const std::vector<double> e_inc = {1.0, 10.0};
  const std::vector<std::uint64_t> offsets = {0, 2, 4};
  const std::vector<double> mu = {-1.0, 1.0, /*ramp*/ -1.0, 1.0};
  const std::vector<double> pdf = {0.5, 0.5, /*ramp*/ 0.0, 1.0};
  test::NsdbBuilder b;
  b.angular_table(1, 11, e_inc, offsets, mu, pdf);
  const DataLibrary lib = wrap(b.build());
  const SpectrumSampler s(lib, 1, 11);

  // On-row: isotropic P(mu < 0) = 1/2; ramp P(mu < 0) = 1/4. Complements.
  CHECK_THAT(s.prob_below(1.0, 0.0), WithinRel(0.5, 1e-12));
  CHECK_THAT(s.prob_below(10.0, 0.0), WithinRel(0.25, 1e-12));
  CHECK_THAT(s.prob_above(1.0, 0.0), WithinRel(0.5, 1e-12));
  CHECK_THAT(s.prob_above(10.0, 0.0), WithinRel(0.75, 1e-12));
  CHECK_THAT(s.prob_below(1.0, 1.0), WithinRel(1.0, 1e-12));

  // Mid-bracket (log-midpoint, f = 1/2): the convex combination.
  const double e = std::sqrt(10.0);
  CHECK_THAT(s.prob_below(e, 0.0), WithinRel(0.5 * 0.5 + 0.5 * 0.25, 1e-12));

  // sample_below must match the blend: E[mu | mu < 0] is -1/2 for the
  // isotropic row and -1/3 for the ramp; the row pick is weighted by the
  // below-mass shares (0.5 f0 vs 0.25 f1), so with f = 1/2 the expected
  // mean is (0.5 * -1/2 + 0.25 * -1/3) / 0.75.
  random::Rng rng(0xE4A11, 3);
  const int n = 400000;
  double sum = 0.0;
  for(int i = 0; i < n; ++i)
  {
    const double x = s.sample_below(e, 0.0, rng);
    REQUIRE(x <= 0.0);
    sum += x;
  }
  const double expect = (0.5 * -0.5 + 0.25 * -1.0 / 3.0) / 0.75;
  CHECK_THAT(sum / n, WithinAbs(expect, 3e-3));
}

TEST_CASE("spectrum sampler: energy2_below second moments are exact (E5)")
{
  const DataLibrary lib = toy_lib();
  const SpectrumSampler s(lib, 1, 8);
  const double inf = std::numeric_limits<double>::infinity();

  // Uniform pdf=1 on [0,1] at E=1: E[W^2 . 1(W<t)] = t^3/3; full moment 1/3.
  CHECK(s.energy2_below(1.0, 0.0) == 0.0);
  CHECK_THAT(s.energy2_below(1.0, 0.5), WithinRel(0.125 / 3.0, 1e-12));
  CHECK_THAT(s.energy2_below(1.0, 1.0), WithinRel(1.0 / 3.0, 1e-12));
  CHECK_THAT(s.energy2_below(1.0, inf), WithinRel(1.0 / 3.0, 1e-12));

  // Triangular pdf=2x on [0,1] at E=10: E[W^2 . 1(W<t)] = t^4/2; full 1/2.
  CHECK_THAT(s.energy2_below(10.0, 0.5), WithinRel(0.0625 / 2.0, 1e-12));
  CHECK_THAT(s.energy2_below(10.0, inf), WithinRel(0.5, 1e-12));

  // Monotone in the cutoff (the Omega2 foundation).
  CHECK(s.energy2_below(1.0, 0.25) < s.energy2_below(1.0, 0.5));

  // Mid-bracket (log-midpoint, f = 1/2): the convex combination, the same
  // bracket-selection consistency contract as prob/energy_above.
  const double e = std::sqrt(10.0);
  CHECK_THAT(s.energy2_below(e, 0.5),
             WithinRel(0.5 * (0.125 / 3.0) + 0.5 * (0.0625 / 2.0), 1e-12));
}
