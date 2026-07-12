// Phase 6 D2: the vacancy-cascade sampler. Toy-element fixtures pin the
// algorithm (deterministic cascade, production cutoff, the overdraw /
// closure rule); the committed EADL data anchors the physics (exact energy
// closure as a property test, chi-square of sampled transitions against
// the tabulated probabilities, K fluorescence yields for Pb and Cu against
// published Krause values, mean Pb K-alpha energy).

#include "nsdb_builder.hpp"

#include "nse/data/data_library.hpp"
#include "nse/data/relaxation_data.hpp"
#include "nse/physics/relaxation.hpp"
#include "nse/random/rng.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <map>
#include <vector>

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using nse::data::DataLibrary;
using nse::data::MappedFile;
using nse::data::RelaxationData;
using nse::physics::sample_vacancy_cascade;
using nse::random::Rng;
using nse::test::NsdbBuilder;

namespace
{

constexpr std::uint64_t kSeed = 0xEAD12026ull;

DataLibrary from_builder(const NsdbBuilder &b)
{
  return DataLibrary::from_file(
      MappedFile::from_buffer(b.build(), "<synthetic>"));
}

// Toy element z=50: K (10 keV) -> radiative 7.5 keV filling from subshell
// 2 (2 keV) -> radiative 1.8 keV filling from subshell 3 (0.4 keV, no
// table). All probabilities 1.0, so every branch is deterministic.
NsdbBuilder radiative_toy()
{
  NsdbBuilder b;
  b.u64(50, 1, 2, std::vector<std::uint64_t>{1, 2, 3});
  b.f64(50, 2, 2, std::vector<double>{0.010, 0.002, 0.0004});
  b.f64(50, 3, 2, std::vector<double>{2.0, 8.0, 18.0});
  b.u64(50, 101, 1, std::vector<std::uint64_t>{2});
  b.u64(50, 101, 2, std::vector<std::uint64_t>{0});
  b.f64(50, 101, 3, std::vector<double>{0.0075});
  b.f64(50, 101, 4, std::vector<double>{1.0});
  b.u64(50, 102, 1, std::vector<std::uint64_t>{3});
  b.u64(50, 102, 2, std::vector<std::uint64_t>{0});
  b.f64(50, 102, 3, std::vector<double>{0.0018});
  b.f64(50, 102, 4, std::vector<double>{1.0});
  return b;
}

} // namespace

TEST_CASE("cascade: deterministic radiative chain", "[physics][relaxation]")
{
  const DataLibrary lib = from_builder(radiative_toy());
  const RelaxationData relax(lib);
  const auto &el = relax.element(50);
  Rng rng(kSeed, 0);
  std::vector<double> photons;

  SECTION("full chain above the cutoff")
  {
    const double dep = sample_vacancy_cascade(el, 1, 1e-3, rng, photons);
    REQUIRE(photons == std::vector<double>{0.0075, 0.0018});
    // Closure: deposit is the residual against the K binding energy.
    REQUIRE_THAT(dep, WithinRel(0.010 - 0.0075 - 0.0018, 1e-12));
  }

  SECTION("production cutoff collapses the outer branch")
  {
    // Cutoff above subshell 2's binding (2 keV): the 1.8 keV photon and
    // everything below join the local deposit.
    const double dep = sample_vacancy_cascade(el, 1, 5e-3, rng, photons);
    REQUIRE(photons == std::vector<double>{0.0075});
    REQUIRE_THAT(dep, WithinRel(0.010 - 0.0075, 1e-12));
  }

  SECTION("starting from an outer vacancy")
  {
    const double dep = sample_vacancy_cascade(el, 2, 1e-3, rng, photons);
    REQUIRE(photons == std::vector<double>{0.0018});
    REQUIRE_THAT(dep, WithinRel(0.002 - 0.0018, 1e-12));
  }

  SECTION("vacancy with no transitions deposits its whole binding energy")
  {
    const double dep = sample_vacancy_cascade(el, 3, 1e-3, rng, photons);
    REQUIRE(photons.empty());
    REQUIRE(dep == 0.0004);
  }
}

TEST_CASE("cascade: Auger transitions push both vacancies",
          "[physics][relaxation]")
{
  // K vacancy relaxes by a pure Auger transition (filling 2, ejecting 2):
  // no K photon, two subshell-2 vacancies, each emitting 1.8 keV.
  NsdbBuilder b;
  b.u64(50, 1, 2, std::vector<std::uint64_t>{1, 2, 3});
  b.f64(50, 2, 2, std::vector<double>{0.010, 0.002, 0.0004});
  b.f64(50, 3, 2, std::vector<double>{2.0, 8.0, 18.0});
  b.u64(50, 101, 1, std::vector<std::uint64_t>{2});
  b.u64(50, 101, 2, std::vector<std::uint64_t>{2});
  b.f64(50, 101, 3, std::vector<double>{0.006});
  b.f64(50, 101, 4, std::vector<double>{1.0});
  b.u64(50, 102, 1, std::vector<std::uint64_t>{3});
  b.u64(50, 102, 2, std::vector<std::uint64_t>{0});
  b.f64(50, 102, 3, std::vector<double>{0.0018});
  b.f64(50, 102, 4, std::vector<double>{1.0});
  const DataLibrary lib = from_builder(b);
  const RelaxationData relax(lib);

  Rng rng(kSeed, 1);
  std::vector<double> photons;
  const double dep = sample_vacancy_cascade(relax.element(50), 1, 1e-3, rng,
                                            photons);
  REQUIRE(photons == std::vector<double>{0.0018, 0.0018});
  // The Auger electron's energy is part of the closing residual.
  REQUIRE_THAT(dep, WithinRel(0.010 - 2 * 0.0018, 1e-12));
}

TEST_CASE("cascade: an overdrawing radiative photon deposits locally",
          "[physics][relaxation]")
{
  // Inconsistent data: the tabulated transition energy (12 keV) exceeds
  // the K binding budget (10 keV). The closure rule deposits it locally
  // instead of emitting, so the residual never goes negative.
  NsdbBuilder b;
  b.u64(50, 1, 2, std::vector<std::uint64_t>{1, 2});
  b.f64(50, 2, 2, std::vector<double>{0.010, 0.0004});
  b.f64(50, 3, 2, std::vector<double>{2.0, 8.0});
  b.u64(50, 101, 1, std::vector<std::uint64_t>{2});
  b.u64(50, 101, 2, std::vector<std::uint64_t>{0});
  b.f64(50, 101, 3, std::vector<double>{0.012});
  b.f64(50, 101, 4, std::vector<double>{1.0});
  const DataLibrary lib = from_builder(b);
  const RelaxationData relax(lib);

  Rng rng(kSeed, 2);
  std::vector<double> photons;
  const double dep = sample_vacancy_cascade(relax.element(50), 1, 1e-3, rng,
                                            photons);
  REQUIRE(photons.empty());
  REQUIRE(dep == 0.010);
}

#ifdef NSE_TEST_DATA_DIR
namespace
{
DataLibrary relaxation_lib()
{
  return DataLibrary::open(std::filesystem::path(NSE_TEST_DATA_DIR) /
                           "processed" / "relaxation.bin");
}
} // namespace

TEST_CASE("cascade: exact energy closure over the committed EADL data",
          "[physics][relaxation][committed]")
{
  // The keystone property (what keeps the V4 audit exact): for ANY element,
  // subshell, cutoff and seed, deposit + sum(photons) == binding(d0).
  const DataLibrary lib = relaxation_lib();
  const RelaxationData relax(lib);

  std::vector<double> photons;
  for(const int z : {6, 13, 26, 29, 74, 82, 92})
  {
    const auto &el = relax.element(z);
    std::uint64_t history = 0;
    for(const std::uint64_t d : el.designators())
    {
      for(const double cutoff : {1e-4, 1e-3, 1e-2})
      {
        Rng rng(kSeed, history++);
        photons.clear();
        const double dep = sample_vacancy_cascade(el, d, cutoff, rng, photons);
        REQUIRE(dep >= 0.0);
        double emitted = 0.0;
        for(const double e : photons)
        {
          REQUIRE(e >= cutoff);
          emitted += e;
        }
        const double binding = el.binding_energy(d);
        REQUIRE_THAT(dep + emitted, WithinRel(binding, 1e-12));
      }
    }
  }
}

TEST_CASE("cascade: K transition frequencies match the EADL probabilities",
          "[physics][relaxation][committed]")
{
  // With the cutoff above the L binding energies only K X-rays emerge, one
  // per radiative K transition, identified by its unique tabulated energy:
  // chi-square of the observed line counts against N * p_i.
  const DataLibrary lib = relaxation_lib();
  const RelaxationData relax(lib);
  const auto &pb = relax.element(82);
  const auto tr = pb.transitions(1);
  REQUIRE_FALSE(tr.empty());

  double p_total = 0.0;
  for(const double p : tr.probability)
    p_total += p;

  constexpr int kN = 200000;
  const double cutoff = 0.05; // MeV: L/M X-rays collapse, K X-rays survive
  std::map<double, int> counts; // keyed by the exact tabulated energy
  std::vector<double> photons;
  Rng rng(kSeed, 42);
  for(int i = 0; i < kN; ++i)
  {
    photons.clear();
    sample_vacancy_cascade(pb, 1, cutoff, rng, photons);
    REQUIRE(photons.size() <= 1); // exactly one K vacancy per cascade
    if(!photons.empty())
      ++counts[photons.front()];
  }

  // A photon is identified only by its energy, and EADL tabulates distinct
  // radiative rows sharing one energy (Pb K has two at 88.00358 keV), so
  // the expectation must be aggregated per ENERGY, matching the
  // observation key — comparing a merged count against each row alone
  // inflates the statistic.
  std::map<double, double> expected_by_energy;
  for(std::size_t i = 0; i < tr.size(); ++i)
  {
    if(tr.ejected[i] != nse::data::kRadiativeTransition)
      continue;
    expected_by_energy[tr.energy[i]] += kN * tr.probability[i] / p_total;
  }
  double chi2 = 0.0;
  int dof = 0;
  for(const auto &[energy, expected] : expected_by_energy)
  {
    if(expected < 5.0)
      continue;
    const double obs = counts[energy];
    chi2 += (obs - expected) * (obs - expected) / expected;
    ++dof;
  }
  INFO("K-line chi2=" << chi2 << " dof=" << dof);
  REQUIRE(dof >= 3);
  REQUIRE(chi2 < dof + 4.0 * std::sqrt(2.0 * dof)); // ~4 sigma
}

TEST_CASE("cascade: K fluorescence yields and Pb K-alpha energy",
          "[physics][relaxation][committed][validation]")
{
  const DataLibrary lib = relaxation_lib();
  const RelaxationData relax(lib);
  std::vector<double> photons;

  // Sampled K fluorescence yield = fraction of K cascades emitting a K
  // X-ray, with the cutoff between the K lines and everything softer.
  const auto k_yield = [&](int z, double cutoff, std::uint64_t stream) {
    const auto &el = relax.element(z);
    constexpr int kN = 100000;
    Rng rng(kSeed, stream);
    int emitted = 0;
    for(int i = 0; i < kN; ++i)
    {
      photons.clear();
      sample_vacancy_cascade(el, 1, cutoff, rng, photons);
      if(!photons.empty())
        ++emitted;
    }
    return static_cast<double>(emitted) / kN;
  };

  // Krause (1979): omega_K(Pb) ~ 0.96, omega_K(Cu) ~ 0.44. A few per cent
  // covers both the EADL-vs-Krause evaluation difference and statistics.
  REQUIRE_THAT(k_yield(82, 0.05, 1), WithinAbs(0.96, 0.03));
  REQUIRE_THAT(k_yield(29, 0.005, 2), WithinAbs(0.44, 0.03));

  // Mean Pb K-alpha energy ~75 keV (K-alpha1 74.97 keV at ~63% of the
  // alpha doublet, K-alpha2 72.81 keV).
  const auto &pb = relax.element(82);
  Rng rng(kSeed, 3);
  double sum = 0.0;
  int n_alpha = 0;
  for(int i = 0; i < 100000; ++i)
  {
    photons.clear();
    sample_vacancy_cascade(pb, 1, 0.05, rng, photons);
    if(!photons.empty() && photons.front() < 0.080)
    { // the K-alpha window; K-beta lines sit at 84-88 keV
      sum += photons.front();
      ++n_alpha;
    }
  }
  REQUIRE(n_alpha > 1000);
  REQUIRE_THAT(sum / n_alpha, WithinAbs(0.0742, 0.002));
}
#endif // NSE_TEST_DATA_DIR
