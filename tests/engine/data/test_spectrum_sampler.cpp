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
