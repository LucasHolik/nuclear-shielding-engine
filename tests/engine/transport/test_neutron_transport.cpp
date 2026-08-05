// V-N2 validation (Phase 8 N2.5): fast-region neutron transport — elastic
// scattering off static nuclei and lumped local absorption — run against the
// committed ENDF/B-VIII.0 neutron.bin. These graduate into permanent CI
// regressions (committed binaries; data absence FAILS, never skips). ASCII
// test names only (CLAUDE.md).
//
//   V-N2a free paths vs Sigma_t exp(-Sigma_t s), incl. inside a resonance
//   V-N2b uncollided transmission = exp(-Sigma_t x) (Beer-Lambert, boron)
//   V-N2c elastic outgoing-energy law off static H / Pb ([alpha E, E])
//   V-N2d hydrogen slowing-down: mean collisions to thermal ~ 18.2, flat
//         collision density per lethargy
//   V-N2e the Q ledger: capture books +Q, the strict V4 identity closes
//   V-N2f same-seed determinism (bitwise-equal tallies)
//   V-N2g implicit capture + roulette + importances A/B vs analog

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "nse/data/data_library.hpp"
#include "nse/data/material.hpp"
#include "nse/data/neutron_data.hpp"
#include "nse/data/neutron_tables.hpp"
#include "nse/geometry/slab_geometry.hpp"
#include "nse/physics/neutron_process.hpp"
#include "nse/physics/neutron_process_manager.hpp"
#include "nse/random/rng.hpp"
#include "nse/sim/simulation.hpp"
#include "nse/transport/neutron_loop.hpp"
#include "nse/transport/particle.hpp"
#include "nse/transport/particle_stack.hpp"
#include "nse/transport/source.hpp"
#include "nse/transport/transport_loop.hpp"

#include <cmath>
#include <filesystem>
#include <vector>

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using namespace nse;
using data::DataLibrary;
using data::Material;
using data::NeutronData;
namespace neutron = nse::data::neutron;

namespace
{
constexpr std::uint64_t kSeed = 0x51ABCDEFull;

// The N2-equivalence configuration (N3-D5 / N4-D6): photon production,
// inelastic transport, AND free-gas motion OFF, so these V-N2 regressions keep
// testing the N2 ledger/streams bit-for-bit even though
// make_neutron_processes() now defaults to the full N3+N4 physics (photon
// production would push neutron-born photons into the photon loop over these
// neutron-only-bound materials; free-gas motion would perturb every H-bearing
// elastic stream). The switches draw no new RNG when off.
const physics::NeutronPhysicsOptions kN2Equiv{/*photon_production=*/false,
                                              /*inelastic_transport=*/false,
                                              /*production_cutoff=*/1e-3,
                                              /*free_gas=*/false};

DataLibrary neutron_lib()
{
  return DataLibrary::open(std::filesystem::path(NSE_TEST_DATA_DIR) /
                           "processed" / "neutron.bin");
}

Material bound(const Material::Composition &atoms, double density,
               const NeutronData &nd, std::string name = "mat")
{
  Material m = Material::from_atom_fractions(std::move(name), atoms, density);
  m.bind_neutron(nd);
  return m;
}

// Material-local index of the elastic channel of the nuclide with ZA `za`.
struct ElasticRef
{
  std::size_t nuclide;
  std::size_t channel;
};
ElasticRef find_elastic(const Material &m, std::uint64_t za)
{
  for(std::size_t i = 0; i < m.neutron_nuclide_count(); ++i)
  {
    if(m.neutron_nuclide_za(i) != za)
      continue;
    for(std::size_t c = 0; c < m.neutron_nuclide_channel_count(i); ++c)
      if(m.neutron_channel(i, c).cls == neutron::NeutronChannelClass::elastic)
        return {i, c};
  }
  throw std::runtime_error("no elastic channel for ZA");
}
} // namespace

TEST_CASE("V-N2a: neutron free paths follow the exponential law",
          "[neutron][transport][validation][committed]")
{
  const DataLibrary lib = neutron_lib();
  const NeutronData nd(lib);
  // Iron: a strong keV-region resonance structure — exercise the lin-lin
  // Sigma_t lookup both on a smooth part and INSIDE a resonance.
  const Material fe = bound({{26, 1.0}}, 7.874, nd, "Fe");

  for(double E : {1.0e-6, 2.6e-2, 1.0}) // MeV: thermal-ish, keV, fast
  {
    const double sigma_t = fe.neutron_sigma_total(E);
    REQUIRE(sigma_t > 0.0);
    random::Rng rng(kSeed, static_cast<std::uint64_t>(E * 1e7));
    const int N = 200000;
    // Chi-square the sampled flight lengths against exp(-Sigma_t s) over
    // deciles of the CDF (each expected N/10).
    constexpr int Bins = 10;
    std::array<long, Bins> hist{};
    double mean = 0.0;
    for(int i = 0; i < N; ++i)
    {
      const double s = rng.exponential_free_path(sigma_t);
      mean += s;
      const double cdf = 1.0 - std::exp(-sigma_t * s);
      int b = static_cast<int>(cdf * Bins);
      b = b < 0 ? 0 : (b >= Bins ? Bins - 1 : b);
      ++hist[static_cast<std::size_t>(b)];
    }
    // Mean free path = 1 / Sigma_t.
    REQUIRE_THAT(mean / N, WithinRel(1.0 / sigma_t, 0.02));
    const double expect = static_cast<double>(N) / Bins;
    double chi2 = 0.0;
    for(long c : hist)
      chi2 += (c - expect) * (c - expect) / expect;
    INFO("E=" << E << " Sigma_t=" << sigma_t << " chi2=" << chi2);
    REQUIRE(chi2 < 30.0); // 9 dof: comfortably below the ~27 (p=0.001) tail
  }
}

TEST_CASE("V-N2b: uncollided transmission is Beer-Lambert (boron slab)",
          "[neutron][transport][validation][committed]")
{
  const DataLibrary lib = neutron_lib();
  const NeutronData nd(lib);
  // Natural boron: B10 (n,alpha) dominates at thermal (1/v, ~3840 b) — a
  // near-pure absorber, so the uncollided beam is attenuated by the full
  // Sigma_t. The uncollided tally makes the check exact regardless of the
  // small elastic share.
  const Material b = bound({{5, 1.0}}, 2.34, nd, "B");
  const double E = 2.53e-8; // 0.0253 eV
  const double sigma_t = b.neutron_sigma_total(E);
  const double x = 2.0 / sigma_t; // 2 mean free paths

  geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&b, x}});
  physics::NeutronProcessManager npm =
      physics::make_neutron_processes(kN2Equiv);
  transport::PencilBeam beam(E, {0, 0, 0}, {1, 0, 0},
                             transport::ParticleType::neutron);
  tally::SurfaceTally total, unc;
  transport::LoopConfig cfg;
  transport::Tallies tallies;
  tallies.transmission = &total;
  tallies.uncollided = &unc;
  sim::Simulation simn(geo, physics::make_photon_processes(), beam, cfg,
                       tallies, kSeed, nullptr, &npm);
  simn.run(200000);

  const double expected = std::exp(-sigma_t * x); // = exp(-2)
  const double se = expected * unc.relative_error() + 1e-6;
  INFO("uncollided=" << unc.transmission() << " expected=" << expected);
  REQUIRE_THAT(unc.transmission(), WithinAbs(expected, 4.0 * se));
}

TEST_CASE("V-N2c: elastic outgoing energy off static H and Pb",
          "[neutron][transport][validation][committed]")
{
  const DataLibrary lib = neutron_lib();
  const NeutronData nd(lib);
  physics::ElasticScatterProcess elastic(/*free_gas=*/false); // static (N4-D6)
  transport::ParticleStack stack;

  auto scatter_hist = [&](const Material &m, std::uint64_t za, double E) {
    const ElasticRef ref = find_elastic(m, za);
    const auto ch = m.neutron_channel(ref.nuclide, ref.channel);
    const double A = m.neutron_nuclide_awr(ref.nuclide);
    const double alpha = std::pow((A - 1.0) / (A + 1.0), 2.0);
    random::Rng rng(kSeed, za);
    constexpr int Bins = 10;
    std::array<long, Bins> hist{};
    const int N = 200000;
    double mu_sum = 0.0;
    for(int i = 0; i < N; ++i)
    {
      transport::Particle p;
      p.type = transport::ParticleType::neutron;
      p.energy = E;
      p.direction = {1, 0, 0};
      const physics::NeutronSampleResult r =
          elastic.sample(p, m, ref.nuclide, ch, rng, stack);
      REQUIRE(r.survived);
      REQUIRE(r.q_released == 0.0);
      // Energy conservation: recoil deposit == E - E_out exactly.
      REQUIRE_THAT(r.energy_deposited, WithinAbs(E - p.energy, 1e-12));
      REQUIRE(p.energy <= E * (1.0 + 1e-9));
      REQUIRE(p.energy >= alpha * E - 1e-12 * E);
      mu_sum += p.direction.x; // lab cosine relative to +x
      int bexp =
          static_cast<int>((p.energy - alpha * E) / ((1.0 - alpha) * E) * Bins);
      bexp = bexp < 0 ? 0 : (bexp >= Bins ? Bins - 1 : bexp);
      ++hist[static_cast<std::size_t>(bexp)];
    }
    // Isotropic CM at sub-100 keV -> outgoing energy uniform on [alpha E, E].
    const double expect = static_cast<double>(N) / Bins;
    double chi2 = 0.0;
    for(long c : hist)
      chi2 += (c - expect) * (c - expect) / expect;
    INFO("ZA=" << za << " E=" << E << " chi2=" << chi2
               << " <mu_lab>=" << mu_sum / N);
    return chi2;
  };

  // Hydrogen (A~1, alpha=0): uniform on [0, E], forward-peaked in the lab.
  const Material h = bound({{1, 1.0}}, 0.07, nd, "H");
  REQUIRE(scatter_hist(h, 1001, 1.0e-2) < 30.0);
  // Lead (A~206, alpha~0.98): uniform on the narrow [alpha E, E] band. Tested
  // at 1 keV, where Pb elastic is still s-wave isotropic (<mu_lab> ~ 0.003);
  // p-wave anisotropy sets in above ~10 keV.
  const Material pb = bound({{82, 1.0}}, 11.35, nd, "Pb");
  REQUIRE(scatter_hist(pb, 82208, 1.0e-3) < 30.0);
}

TEST_CASE("V-N2d: hydrogen slowing-down (mean collisions + lethargy)",
          "[neutron][transport][validation][committed]")
{
  const DataLibrary lib = neutron_lib();
  const NeutronData nd(lib);
  const Material h = bound({{1, 1.0}}, 0.07, nd, "H");
  const physics::ElasticScatterProcess elastic(/*free_gas=*/false); // static
  transport::ParticleStack stack;
  const ElasticRef ref = find_elastic(h, 1001); // H1

  const auto chv = h.neutron_channel(ref.nuclide, ref.channel);
  const double E0 = 2.0;      // MeV
  const double Eth = 2.53e-8; // 0.0253 eV
  random::Rng rng(kSeed, 7);
  const int histories = 4000;
  double coll_sum = 0.0;
  // Collision-density per lethargy u = ln(E0/E) over [0, u_th).
  const double u_th = std::log(E0 / Eth);
  constexpr int Bins = 12;
  std::array<long, Bins> letho{};
  for(int hh = 0; hh < histories; ++hh)
  {
    transport::Particle p;
    p.type = transport::ParticleType::neutron;
    p.energy = E0;
    p.direction = {1, 0, 0};
    int collisions = 0;
    while(p.energy > Eth && collisions < 10000)
    {
      elastic.sample(p, h, ref.nuclide, chv, rng, stack);
      ++collisions;
      const double u = std::log(E0 / p.energy);
      int b = static_cast<int>(u / u_th * Bins);
      if(b >= 0 && b < Bins)
        ++letho[static_cast<std::size_t>(b)];
    }
    coll_sum += collisions;
  }
  const double mean_coll = coll_sum / histories;
  // xi = 1 for hydrogen, so n ~ ln(E0/Eth) / xi = ln(2e6/0.0253) ~ 18.2.
  INFO("mean collisions to thermal = " << mean_coll);
  REQUIRE_THAT(mean_coll, WithinRel(std::log(E0 / Eth), 0.06));
  // Collision density is ~flat per lethargy above thermal (the 1/E flux
  // signature). Ignore the last bin (thermal pile-up at the floor).
  double avg = 0.0;
  for(int b = 0; b + 1 < Bins; ++b)
    avg += letho[static_cast<std::size_t>(b)];
  avg /= (Bins - 1);
  for(int b = 0; b + 1 < Bins; ++b)
    REQUIRE_THAT(static_cast<double>(letho[static_cast<std::size_t>(b)]),
                 WithinRel(avg, 0.15));
}

TEST_CASE("V-N2e: the Q ledger closes and books capture Q",
          "[neutron][transport][validation][committed]")
{
  const DataLibrary lib = neutron_lib();
  const NeutronData nd(lib);
  // Boron at thermal: B10 (n,alpha) Q = +2.79 MeV dominates, so the run is
  // capture-heavy and q_released is strongly positive. The Debug V4 assert
  // inside Simulation::run is the STRICT per-history check; here we also
  // confirm the ensemble identity from the RunResult means (Release).
  const Material b = bound({{5, 1.0}}, 2.34, nd, "B");
  const double E = 2.53e-8;
  const double sigma_t = b.neutron_sigma_total(E);
  const double x = 5.0 / sigma_t; // thick: almost everything captures
  geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&b, x}});
  physics::NeutronProcessManager npm =
      physics::make_neutron_processes(kN2Equiv);
  transport::PencilBeam beam(E, {0, 0, 0}, {1, 0, 0},
                             transport::ParticleType::neutron);
  transport::LoopConfig cfg;
  transport::Tallies tallies;
  sim::Simulation simn(geo, physics::make_photon_processes(), beam, cfg,
                       tallies, kSeed, nullptr, &npm);
  const sim::RunResult r = simn.run(50000);

  INFO("source=" << r.mean_source_energy << " dep=" << r.mean_deposited_energy
                 << " esc=" << r.mean_escaped_energy
                 << " q=" << r.mean_q_released);
  // Analog, no VR: the grown identity source + q_released = deposited +
  // escaped closes to fp round-off (the per-history assert already enforces
  // it; this is the ensemble echo).
  const double scale = r.mean_source_energy + std::abs(r.mean_q_released);
  REQUIRE_THAT(r.energy_balance_residual(), WithinAbs(0.0, 1e-9 * scale));
  // Capture releases positive Q; a near-thermal source carries ~0 kinetic, so
  // essentially all deposited energy is the released B10 Q.
  REQUIRE(r.mean_q_released > 0.5);
  REQUIRE_THAT(r.mean_deposited_energy,
               WithinRel(r.mean_source_energy + r.mean_q_released, 0.05));
}

TEST_CASE("V-N2f: neutron transport is same-seed deterministic",
          "[neutron][transport][validation][committed][determinism]")
{
  const DataLibrary lib = neutron_lib();
  const NeutronData nd(lib);
  const Material h2o = bound({{1, 2.0}, {8, 1.0}}, 1.0, nd, "H2O");
  geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&h2o, 5.0}});
  physics::NeutronProcessManager npm =
      physics::make_neutron_processes(kN2Equiv);
  transport::PencilBeam beam(1.0, {0, 0, 0}, {1, 0, 0},
                             transport::ParticleType::neutron);

  auto run_once = [&]() {
    tally::SurfaceTally total, unc;
    tally::EnergyDepositionTally dep(1);
    transport::LoopConfig cfg;
    transport::Tallies tallies;
    tallies.transmission = &total;
    tallies.uncollided = &unc;
    tallies.deposition = &dep;
    sim::Simulation simn(geo, physics::make_photon_processes(), beam, cfg,
                         tallies, kSeed, nullptr, &npm);
    const sim::RunResult r = simn.run(20000);
    return std::array<double, 4>{total.transmission(), unc.transmission(),
                                 r.mean_deposited_energy, r.mean_q_released};
  };
  const auto a = run_once();
  const auto b = run_once();
  for(int i = 0; i < 4; ++i)
    REQUIRE(a[i] == b[i]); // bitwise equality pins the N2-D7 draw order
}

TEST_CASE("V-N2g: neutron variance reduction is compatible with analog",
          "[neutron][transport][validation][committed][variance]")
{
  const DataLibrary lib = neutron_lib();
  const NeutronData nd(lib);
  // A water slab split into four cells so the importance map can double the
  // population toward the far (transmission) side; a mild absorber makes deep
  // penetration rare enough for VR to help.
  const Material h2o = bound({{1, 2.0}, {8, 1.0}}, 1.0, nd, "H2O");
  const double cell = 3.0; // cm each, 12 cm total
  geometry::SlabGeometry geo = geometry::SlabGeometry::stack(
      {{&h2o, cell}, {&h2o, cell}, {&h2o, cell}, {&h2o, cell}});
  physics::NeutronProcessManager npm =
      physics::make_neutron_processes(kN2Equiv);
  transport::PencilBeam beam(2.0, {0, 0, 0}, {1, 0, 0},
                             transport::ParticleType::neutron);

  auto transmission = [&](bool vr) {
    tally::SurfaceTally total;
    transport::LoopConfig cfg;
    if(vr)
    {
      cfg.vr.implicit_capture = true;
      cfg.vr.roulette = true;
      cfg.vr.importances = {1.0, 2.0, 4.0, 8.0};
    }
    transport::Tallies tallies;
    tallies.transmission = &total;
    sim::Simulation simn(geo, physics::make_photon_processes(), beam, cfg,
                         tallies, kSeed, nullptr, &npm);
    const sim::RunResult r = simn.run(30000);
    const double fom = (total.relative_error() > 0.0 && r.seconds > 0.0)
                           ? 1.0 / (total.relative_error() *
                                    total.relative_error() * r.seconds)
                           : 0.0;
    return std::array<double, 3>{total.transmission(), total.relative_error(),
                                 fom};
  };

  const auto analog = transmission(false);
  const auto vr = transmission(true);
  INFO("analog T=" << analog[0] << " +/- " << analog[1] * analog[0]
                   << " FOM=" << analog[2] << "; VR T=" << vr[0] << " +/- "
                   << vr[1] * vr[0] << " FOM=" << vr[2]);
  // Both estimate the same transmission within combined 1-sigma-ish bars.
  const double sa = analog[1] * analog[0] + 1e-9;
  const double sv = vr[1] * vr[0] + 1e-9;
  const double sigma = std::sqrt(sa * sa + sv * sv);
  REQUIRE_THAT(vr[0], WithinAbs(analog[0], 4.0 * sigma));
  // VR must actually reduce variance on the deep tally (importance sampling
  // toward the far surface): its relative error is lower.
  REQUIRE(vr[1] < analog[1]);
}
