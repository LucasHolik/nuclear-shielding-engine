// Phase 8 N3.1: the neutron secondary-distribution samplers — PairTable
// (kind 2.10), NeutronSpectrumSampler (2.12), KalbachSampler (2.11) and
// TabulatedAESampler (2.13). Validated against closed-form toy fixtures where
// the mass, mean and inverse CDF are exact, plus a walk over the committed
// neutron.bin asserting every stored distribution is consumable in range.
// ASCII test names only (CLAUDE.md).

#include "nse/data/data_library.hpp"
#include "nse/data/errors.hpp"
#include "nse/data/kalbach_sampler.hpp"
#include "nse/data/mapped_file.hpp"
#include "nse/data/material.hpp"
#include "nse/data/neutron_data.hpp"
#include "nse/data/neutron_photon_production.hpp"
#include "nse/data/neutron_spectrum_sampler.hpp"
#include "nse/data/neutron_tables.hpp"
#include "nse/data/nsdb.hpp"
#include "nse/data/pair_table.hpp"
#include "nse/data/tabulated_ae_sampler.hpp"
#include "nse/random/rng.hpp"

#include "nsdb_builder.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <filesystem>
#include <set>
#include <vector>

using namespace nse;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using data::DataLibrary;
namespace neutron = nse::data::neutron;

namespace
{
constexpr std::uint64_t kSeed = 0x3A5A3B1Eull;

DataLibrary wrap(const std::vector<std::byte> &bytes)
{
  return DataLibrary::from_file(data::MappedFile::from_buffer(bytes, "<syn>"),
                                data::VerifyHash::on);
}

DataLibrary neutron_lib()
{
  return DataLibrary::open(std::filesystem::path(NSE_TEST_DATA_DIR) /
                           "processed" / "neutron.bin");
}
} // namespace

// --- PairTable (kind 2.10) -------------------------------------------------

TEST_CASE("pair table evaluates histogram, lin-lin and log-log")
{
  const std::vector<double> x = {1.0, 2.0, 4.0};
  const std::vector<double> y = {2.0, 4.0, 8.0}; // y = 2x -> log-log exact
  for(std::uint64_t code :
      {std::uint64_t(1), std::uint64_t(2), std::uint64_t(5)})
  {
    test::NsdbBuilder b;
    b.f64(7, 8000, nse::data::nsdb::comp_e, x);
    b.f64(7, 8000, nse::data::nsdb::comp_value, y);
    b.u64(7, 8000, neutron::comp_interp, {code});
    const DataLibrary lib = wrap(b.build());
    const data::PairTable p(lib, 7, 8000);
    CHECK(p.y(0.5) == 2.0); // flat below the grid
    CHECK(p.y(8.0) == 8.0); // flat above the grid
    if(code == 1)
      CHECK(p.y(3.0) == 4.0); // histogram: value of the left node (x=2)
    else
      CHECK_THAT(p.y(3.0), WithinRel(6.0, 1e-12)); // 2x, exact for lin & log
  }
}

TEST_CASE("pair table carries the evaporation restriction energy")
{
  test::NsdbBuilder b;
  b.f64(7, 2091, nse::data::nsdb::comp_e, {1.0, 20.0});
  b.f64(7, 2091, nse::data::nsdb::comp_value, {0.5, 1.5}); // theta(E)
  b.u64(7, 2091, neutron::comp_interp, {2});
  b.u64(7, 2091, neutron::comp_frame, {neutron::frame_lab});
  b.f64(7, 2091, neutron::comp_scalar, {0.3}); // U
  const DataLibrary lib = wrap(b.build());
  const data::PairTable p(lib, 7, 2091);
  REQUIRE(p.has_scalar());
  CHECK_THAT(p.scalar(), WithinRel(0.3, 1e-12));
  CHECK_THAT(p.y(10.5), WithinRel(1.0, 1e-12)); // midpoint of theta
}

// --- NeutronSpectrumSampler (kind 2.12) ------------------------------------

TEST_CASE("neutron spectrum sampler: uniform outgoing energy mean is exact")
{
  test::NsdbBuilder b;
  b.f64(1, 2091, nse::data::nsdb::comp_e, {1.0});
  b.u64(1, 2091, nse::data::nsdb::comp_offsets, {0, 2});
  b.f64(1, 2091, nse::data::nsdb::comp_eout, {0.0, 1.0});
  b.f64(1, 2091, nse::data::nsdb::comp_pdf, {1.0, 1.0});
  b.u64(1, 2091, neutron::comp_interp, {2});
  b.u64(1, 2091, neutron::comp_frame, {neutron::frame_lab});
  const DataLibrary lib = wrap(b.build());
  const data::NeutronSpectrumSampler s(lib, 1, 2091);
  CHECK(!s.frame_cm());
  CHECK_THAT(s.mean_energy(1.0), WithinRel(0.5, 1e-12));

  random::Rng rng(kSeed, 1);
  double sum = 0.0, lo = 1e9, hi = -1e9;
  const int N = 200000;
  for(int i = 0; i < N; ++i)
  {
    const double e = s.sample(1.0, rng);
    sum += e;
    lo = std::min(lo, e);
    hi = std::max(hi, e);
  }
  CHECK_THAT(sum / N, WithinAbs(0.5, 0.01));
  CHECK(lo >= 0.0);
  CHECK(hi <= 1.0);
}

TEST_CASE("neutron spectrum sampler: discrete-line prefix mixes with continuum")
{
  // A photon spectrum: one line at 2.22 MeV (probability 0.5) plus a continuum
  // pdf p(x)=x on [0,1] (mass 0.5). Total mass 1; mean = 0.5*2.22 + 1/3.
  test::NsdbBuilder b;
  b.f64(1, 9102, nse::data::nsdb::comp_e, {1.0});
  b.u64(1, 9102, nse::data::nsdb::comp_offsets, {0, 3});
  b.f64(1, 9102, nse::data::nsdb::comp_eout, {2.22, 0.0, 1.0});
  b.f64(1, 9102, nse::data::nsdb::comp_pdf, {0.5, 0.0, 1.0});
  b.u64(1, 9102, neutron::comp_interp, {2});
  b.u64(1, 9102, neutron::comp_frame, {neutron::frame_lab});
  b.u64(1, 9102, neutron::comp_n_discrete, {1});
  const DataLibrary lib = wrap(b.build());
  const data::NeutronSpectrumSampler s(lib, 1, 9102);
  CHECK_THAT(s.mean_energy(1.0), WithinRel(0.5 * 2.22 + 1.0 / 3.0, 1e-12));

  random::Rng rng(kSeed, 2);
  long lines = 0;
  double sum = 0.0;
  const int N = 400000;
  for(int i = 0; i < N; ++i)
  {
    const double e = s.sample(1.0, rng);
    if(e == 2.22)
      ++lines;
    sum += e;
  }
  CHECK_THAT(static_cast<double>(lines) / N, WithinAbs(0.5, 0.01));
  CHECK_THAT(sum / N, WithinAbs(0.5 * 2.22 + 1.0 / 3.0, 0.01));
}

// A ragged row of length zero (offsets {0, 0} over a single incident point)
// must be rejected at construction, not sampled into out-of-bounds access: the
// "reject corruption, never crash" contract the sibling NeutronAngularTable
// already enforces. Pins the N3.1 empty-row guards.
TEST_CASE("neutron samplers reject an empty ragged row")
{
  namespace nsdb = nse::data::nsdb;

  SECTION("spectrum sampler")
  {
    test::NsdbBuilder b;
    b.f64(1, 2091, nsdb::comp_e, {1.0});
    b.u64(1, 2091, nsdb::comp_offsets, {0, 0});
    b.f64(1, 2091, nsdb::comp_eout, std::vector<double>{});
    b.f64(1, 2091, nsdb::comp_pdf, std::vector<double>{});
    b.u64(1, 2091, neutron::comp_interp, {2});
    b.u64(1, 2091, neutron::comp_frame, {neutron::frame_lab});
    const DataLibrary lib = wrap(b.build());
    REQUIRE_THROWS_AS((data::NeutronSpectrumSampler(lib, 1, 2091)),
                      data::FormatError);
  }

  SECTION("kalbach sampler")
  {
    test::NsdbBuilder b;
    b.f64(1, 4091, nsdb::comp_e, {1.0});
    b.u64(1, 4091, nsdb::comp_offsets, {0, 0});
    b.f64(1, 4091, nsdb::comp_eout, std::vector<double>{});
    b.f64(1, 4091, nsdb::comp_pdf, std::vector<double>{});
    b.f64(1, 4091, neutron::comp_kalbach_r, std::vector<double>{});
    b.f64(1, 4091, neutron::comp_kalbach_a, std::vector<double>{});
    b.u64(1, 4091, neutron::comp_interp, {2});
    b.u64(1, 4091, neutron::comp_frame, {neutron::frame_cm});
    const DataLibrary lib = wrap(b.build());
    REQUIRE_THROWS_AS((data::KalbachSampler(lib, 1, 4091)), data::FormatError);
  }

  SECTION("tabulated_ae sampler: empty first-level energy row")
  {
    test::NsdbBuilder b;
    b.f64(1, 4091, nsdb::comp_e, {1.0});
    b.u64(1, 4091, nsdb::comp_offsets, {0, 0});
    b.f64(1, 4091, nsdb::comp_eout, std::vector<double>{});
    b.f64(1, 4091, nsdb::comp_pdf, std::vector<double>{});
    b.u64(1, 4091, neutron::comp_interp, {2});
    b.u64(1, 4091, neutron::comp_mu_offsets, {0});
    b.f64(1, 4091, neutron::comp_mu, std::vector<double>{});
    b.f64(1, 4091, neutron::comp_mu_pdf, std::vector<double>{});
    b.u64(1, 4091, neutron::comp_mu_kind, std::vector<std::uint64_t>{});
    b.u64(1, 4091, neutron::comp_frame, {neutron::frame_cm});
    const DataLibrary lib = wrap(b.build());
    REQUIRE_THROWS_AS((data::TabulatedAESampler(lib, 1, 4091)),
                      data::FormatError);
  }

  SECTION("tabulated_ae sampler: empty second-level mu row")
  {
    // One valid outgoing point, but its mu sub-row is empty (mu_off {0, 0}).
    test::NsdbBuilder b;
    b.f64(1, 4091, nsdb::comp_e, {1.0});
    b.u64(1, 4091, nsdb::comp_offsets, {0, 1});
    b.f64(1, 4091, nsdb::comp_eout, {0.5});
    b.f64(1, 4091, nsdb::comp_pdf, {1.0});
    b.u64(1, 4091, neutron::comp_interp, {2});
    b.u64(1, 4091, neutron::comp_mu_offsets, {0, 0});
    b.f64(1, 4091, neutron::comp_mu, std::vector<double>{});
    b.f64(1, 4091, neutron::comp_mu_pdf, std::vector<double>{});
    b.u64(1, 4091, neutron::comp_mu_kind, {0});
    b.u64(1, 4091, neutron::comp_frame, {neutron::frame_cm});
    const DataLibrary lib = wrap(b.build());
    REQUIRE_THROWS_AS((data::TabulatedAESampler(lib, 1, 4091)),
                      data::FormatError);
  }

  SECTION("photon production directory")
  {
    test::NsdbBuilder b;
    b.u64(1, 8102, nsdb::comp_offsets, {0, 0});
    b.f64(1, 8102, nsdb::comp_eout, std::vector<double>{});
    b.f64(1, 8102, nsdb::comp_pdf, std::vector<double>{});
    b.u64(1, 8102, neutron::comp_interp, {2});
    b.f64(1, 8102, neutron::comp_line_energy, {2.22});
    b.u64(1, 8102, neutron::comp_flags, {0});
    const DataLibrary lib = wrap(b.build());
    REQUIRE_THROWS_AS((data::NeutronPhotonProduction(lib, 1, 8102, 9102)),
                      data::FormatError);
  }
}

// --- KalbachSampler (kind 2.11) --------------------------------------------

TEST_CASE("kalbach sampler: cosine mean matches r (coth a - 1/a)")
{
  const double a = 2.0, r = 1.0;
  test::NsdbBuilder b;
  b.f64(26, 2091, nse::data::nsdb::comp_e, {1.0});
  b.u64(26, 2091, nse::data::nsdb::comp_offsets, {0, 2});
  b.f64(26, 2091, nse::data::nsdb::comp_eout, {0.1, 0.9});
  b.f64(26, 2091, nse::data::nsdb::comp_pdf, {1.0, 1.0});
  b.f64(26, 2091, neutron::comp_kalbach_r, {r, r});
  b.f64(26, 2091, neutron::comp_kalbach_a, {a, a});
  b.u64(26, 2091, neutron::comp_interp, {2});
  b.u64(26, 2091, neutron::comp_frame, {neutron::frame_cm});
  const DataLibrary lib = wrap(b.build());
  const data::KalbachSampler s(lib, 26, 2091);

  random::Rng rng(kSeed, 3);
  double mu_sum = 0.0, e_lo = 1e9, e_hi = -1e9;
  const int N = 400000;
  for(int i = 0; i < N; ++i)
  {
    const data::KalbachSampler::Sample smp = s.sample(1.0, rng);
    mu_sum += smp.mu;
    e_lo = std::min(e_lo, smp.e_out);
    e_hi = std::max(e_hi, smp.e_out);
    CHECK(smp.mu >= -1.0);
    CHECK(smp.mu <= 1.0);
  }
  const double expected = r * (1.0 / std::tanh(a) - 1.0 / a);
  CHECK_THAT(mu_sum / N, WithinAbs(expected, 0.01));
  CHECK(e_lo >= 0.1);
  CHECK(e_hi <= 0.9);
}

TEST_CASE("kalbach sampler: a=0 is isotropic")
{
  test::NsdbBuilder b;
  b.f64(26, 2091, nse::data::nsdb::comp_e, {1.0});
  b.u64(26, 2091, nse::data::nsdb::comp_offsets, {0, 2});
  b.f64(26, 2091, nse::data::nsdb::comp_eout, {0.1, 0.9});
  b.f64(26, 2091, nse::data::nsdb::comp_pdf, {1.0, 1.0});
  b.f64(26, 2091, neutron::comp_kalbach_r, {0.0, 0.0});
  b.f64(26, 2091, neutron::comp_kalbach_a, {0.0, 0.0});
  b.u64(26, 2091, neutron::comp_interp, {2});
  b.u64(26, 2091, neutron::comp_frame, {neutron::frame_cm});
  const DataLibrary lib = wrap(b.build());
  const data::KalbachSampler s(lib, 26, 2091);
  random::Rng rng(kSeed, 4);
  double mu_sum = 0.0;
  const int N = 200000;
  for(int i = 0; i < N; ++i)
    mu_sum += s.sample(1.0, rng).mu;
  CHECK_THAT(mu_sum / N, WithinAbs(0.0, 0.01)); // isotropic: <mu> = 0
}

// --- TabulatedAESampler (kind 2.13) ----------------------------------------

TEST_CASE("tabulated_ae sampler: discrete and tabulated mu rows")
{
  // One incident energy, one outgoing point at 0.5 MeV carrying a discrete
  // cosine law {-1, +1} with equal probability -> <mu> = 0, only +/-1.
  test::NsdbBuilder b;
  b.f64(26, 2091, nse::data::nsdb::comp_e, {1.0});
  b.u64(26, 2091, nse::data::nsdb::comp_offsets, {0, 1});
  b.f64(26, 2091, nse::data::nsdb::comp_eout, {0.5});
  b.f64(26, 2091, nse::data::nsdb::comp_pdf, {1.0});
  b.u64(26, 2091, neutron::comp_interp, {2});
  b.u64(26, 2091, neutron::comp_frame, {neutron::frame_lab});
  b.u64(26, 2091, neutron::comp_mu_offsets, {0, 2});
  b.f64(26, 2091, neutron::comp_mu, {-1.0, 1.0});
  b.f64(26, 2091, neutron::comp_mu_pdf, {1.0, 1.0}); // equal discrete probs
  b.u64(26, 2091, neutron::comp_mu_kind, {0});       // discrete cosines
  const DataLibrary lib = wrap(b.build());
  const data::TabulatedAESampler s(lib, 26, 2091);

  random::Rng rng(kSeed, 5);
  double mu_sum = 0.0;
  long ends = 0;
  const int N = 100000;
  for(int i = 0; i < N; ++i)
  {
    const data::TabulatedAESampler::Sample smp = s.sample(1.0, rng);
    CHECK(smp.e_out == 0.5);
    CHECK((smp.mu == -1.0 || smp.mu == 1.0));
    mu_sum += smp.mu;
    ++ends;
  }
  CHECK_THAT(mu_sum / ends, WithinAbs(0.0, 0.01));
}

TEST_CASE("tabulated_ae sampler: continuous mu pdf is in range")
{
  // Outgoing point with a uniform tabulated mu pdf on [-1, 1] -> <mu> = 0.
  test::NsdbBuilder b;
  b.f64(26, 2091, nse::data::nsdb::comp_e, {1.0});
  b.u64(26, 2091, nse::data::nsdb::comp_offsets, {0, 1});
  b.f64(26, 2091, nse::data::nsdb::comp_eout, {0.5});
  b.f64(26, 2091, nse::data::nsdb::comp_pdf, {1.0});
  b.u64(26, 2091, neutron::comp_interp, {2});
  b.u64(26, 2091, neutron::comp_frame, {neutron::frame_lab});
  b.u64(26, 2091, neutron::comp_mu_offsets, {0, 2});
  b.f64(26, 2091, neutron::comp_mu, {-1.0, 1.0});
  b.f64(26, 2091, neutron::comp_mu_pdf, {0.5, 0.5});
  b.u64(26, 2091, neutron::comp_mu_kind, {2}); // lin-lin tabulated
  const DataLibrary lib = wrap(b.build());
  const data::TabulatedAESampler s(lib, 26, 2091);
  random::Rng rng(kSeed, 6);
  double mu_sum = 0.0;
  const int N = 200000;
  for(int i = 0; i < N; ++i)
  {
    const double mu = s.sample(1.0, rng).mu;
    CHECK(mu >= -1.0);
    CHECK(mu <= 1.0);
    mu_sum += mu;
  }
  CHECK_THAT(mu_sum / N, WithinAbs(0.0, 0.01));
}

// --- committed neutron.bin: every stored distribution is consumable ---------

TEST_CASE("neutron.bin distributions build and sample in range",
          "[neutron][committed]")
{
  const DataLibrary lib = neutron_lib();
  const data::NeutronData nd(lib);
  random::Rng rng(kSeed, 7);
  int spectra = 0, kalbach = 0, tabae = 0;
  for(std::size_t idx = 1; idx <= nd.nuclide_count(); ++idx)
  {
    const int z = static_cast<int>(idx);
    for(int mt = 0; mt <= 200; ++mt)
    {
      for(int base : {neutron::dist_base[0], neutron::dist_base[1],
                      neutron::photon_spectrum_base})
      {
        const int tid = base + mt;
        if(!lib.has(z, tid, nse::data::nsdb::comp_e))
          continue;
        // Distinguish the kind by its components (data_format 3.4).
        if(lib.has(z, tid, neutron::comp_kalbach_r))
        {
          const data::KalbachSampler s(lib, z, tid);
          const auto smp = s.sample(s.e_max(), rng);
          CHECK(smp.mu >= -1.0);
          CHECK(smp.mu <= 1.0);
          CHECK(smp.e_out >= 0.0);
          ++kalbach;
        }
        else if(lib.has(z, tid, neutron::comp_mu_offsets))
        {
          const data::TabulatedAESampler s(lib, z, tid);
          const auto smp = s.sample(s.e_max(), rng);
          CHECK(smp.mu >= -1.0);
          CHECK(smp.mu <= 1.0);
          CHECK(smp.e_out >= 0.0);
          ++tabae;
        }
        else if(!lib.has(z, tid, nse::data::nsdb::comp_value))
        {
          // A `spectrum` (has eout/pdf, no scalar-value component that would
          // mark it a pair/evaporation table).
          const data::NeutronSpectrumSampler s(lib, z, tid);
          const double e = s.sample(s.e_max(), rng);
          CHECK(e >= 0.0);
          CHECK(s.mean_energy(s.e_max()) >= 0.0);
          ++spectra;
        }
      }
    }
  }
  INFO("spectra=" << spectra << " kalbach=" << kalbach << " tab_ae=" << tabae);
  CHECK(spectra + kalbach + tabae > 0); // the subset carries continuum laws
}

// --- N3-D2: the photon-source resolution reference (committed neutron.bin) --

TEST_CASE("neutron photon-source resolution matches an independent derivation",
          "[neutron][committed]")
{
  const DataLibrary lib = neutron_lib();
  const data::NeutronData nd(lib);
  // Every element present in the subset, expanded to its isotopes by binding.
  std::set<int> elements;
  for(std::size_t i = 1; i <= nd.nuclide_count(); ++i)
    elements.insert(static_cast<int>(nd.za(i) / 1000));

  // Independently reproduce the N3-D2 precedence from the raw library and check
  // the Material agrees channel by channel; also pin the committed totals.
  long resolved = 0, fallback = 0, none = 0, inel_slots = 0, multi = 0;
  auto lines_present = [&](int z, int mt) {
    return lib.has(z, neutron::photon_lines_base + mt,
                   nse::data::nsdb::comp_offsets);
  };
  for(int el : elements)
  {
    data::Material m =
        data::Material::from_atom_fractions("m", {{el, 1.0}}, 1.0);
    m.bind_neutron(nd);
    for(std::size_t i = 0; i < m.neutron_nuclide_count(); ++i)
    {
      const int z = static_cast<int>(m.neutron_nuclide_index(i));
      for(std::size_t c = 0; c < m.neutron_nuclide_channel_count(i); ++c)
      {
        const data::Material::NeutronChannelView ch = m.neutron_channel(i, c);
        const data::Material::NeutronPhotonView pv =
            m.neutron_photon_source(i, c);

        // Independent expectation.
        neutron::NeutronPhotonMode expect = neutron::NeutronPhotonMode::none;
        const bool nonelastic =
            ch.cls == neutron::NeutronChannelClass::absorption ||
            ch.cls == neutron::NeutronChannelClass::inelastic;
        if(nonelastic)
        {
          if(lines_present(z, ch.mt))
            expect = neutron::NeutronPhotonMode::resolved;
          else if(neutron::is_inelastic_mt(ch.mt) &&
                  lines_present(z, neutron::photon_summary_inelastic))
            expect = neutron::NeutronPhotonMode::resolved;
          else if(lines_present(z, neutron::photon_summary_nonelastic))
            expect = neutron::NeutronPhotonMode::resolved;
        }
        if(expect == neutron::NeutronPhotonMode::none &&
           neutron::is_discrete_level_mt(ch.mt))
          expect = neutron::NeutronPhotonMode::level_fallback;
        REQUIRE(pv.mode == expect);

        // A resolved source hands out a live directory; a level fallback books
        // the level energy (-Q > 0).
        if(pv.mode == neutron::NeutronPhotonMode::resolved)
        {
          REQUIRE(pv.production != nullptr);
          REQUIRE(pv.production->products() >= 1);
          ++resolved;
        }
        else if(pv.mode == neutron::NeutronPhotonMode::level_fallback)
        {
          REQUIRE(pv.level_energy > 0.0);
          ++fallback;
        }
        else
          ++none;

        // Inelastic channels carry >= 1 outgoing-neutron slot; others carry 0.
        const std::size_t slots = m.neutron_scatter_slot_count(i, c);
        if(ch.cls == neutron::NeutronChannelClass::inelastic)
        {
          REQUIRE(slots >= 1);
          inel_slots += static_cast<long>(slots);
          if(slots > 1)
          {
            ++multi;
            // Applicability weights are non-negative and finite.
            const double w0 = m.neutron_scatter_applicability(i, c, 0, 1.0);
            const double w1 = m.neutron_scatter_applicability(i, c, 1, 1.0);
            REQUIRE(w0 >= 0.0);
            REQUIRE(w1 >= 0.0);
          }
          else
          {
            REQUIRE(m.neutron_scatter_applicability(i, c, 0, 1.0) == 1.0);
          }
        }
        else
          REQUIRE(slots == 0);
      }
    }
  }

  INFO("resolved=" << resolved << " fallback=" << fallback << " none=" << none
                   << " inel_slots=" << inel_slots << " multi=" << multi);
  // Pinned against the committed ENDF/B-VIII.0 subset (regenerating the binary
  // without updating these fails the suite).
  CHECK(resolved == 857);
  CHECK(fallback == 541);
  CHECK(none == 265);
  CHECK(inel_slots == 682);
  CHECK(multi == 3);
}
