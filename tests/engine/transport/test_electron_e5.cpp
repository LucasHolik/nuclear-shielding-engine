// Phase 7 E5 (W3/W4): the finishing-stage transport legs —
//
//   * EXACT BOUNDARIES (D-E5-1): the interrupted random hinge. Config
//     validation (requires MS); the NO-STRADDLE proof on an instrumented
//     layered run (every step's positions stay inside the cell whose books
//     they feed — with convex slab cells that contains every sub-move); V4
//     exact with the mode live; the Debug find_cell assertion rides every
//     exact-mode run here.
//   * STRAGGLING (D-E5-2): the sampled soft loss books exactly (V4 per
//     history); the ensemble mean matches straggling-off within statistics;
//     the deposited-energy variance in a thin toy slab reproduces
//     Omega2 * L in both sampler branches (f_max sweep = the step-size
//     independence / variance-additivity check); the w_cut INVARIANCE of
//     the per-history deposited distribution on committed data (the Class
//     II soundness check, E5 form).
//   * IN-FLIGHT ANNIHILATION (D-E5-3): per-event Liskov identity with the
//     2 m_e c^2 budget term and two-body kinematics (momentum conservation)
//     exact; type-aware selection (electrons never see the channel); the
//     transported in-flight fraction against the analytic CSDA integral
//     (committed data, self-consistency); the photon continuum above
//     511 keV; V5 determinism with every E5 channel live.

#include "nse/core/constants.hpp"
#include "nse/data/data_library.hpp"
#include "nse/data/electron_tables.hpp"
#include "nse/data/mapped_file.hpp"
#include "nse/data/material.hpp"
#include "nse/data/relaxation_data.hpp"
#include "nse/geometry/slab_geometry.hpp"
#include "nse/physics/electron_process.hpp"
#include "nse/physics/electron_process_manager.hpp"
#include "nse/physics/process_manager.hpp"
#include "nse/sim/simulation.hpp"
#include "nse/tally/energy_deposition_tally.hpp"
#include "nse/tally/track_length_tally.hpp"
#include "nse/transport/electron_loop.hpp"
#include "nse/transport/particle.hpp"
#include "nse/transport/particle_stack.hpp"
#include "nse/transport/source.hpp"
#include "nse/transport/transport_loop.hpp"

#include "../data/nsdb_builder.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <cmath>
#include <filesystem>
#include <limits>
#include <utility>
#include <vector>

using namespace nse;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using data::DataLibrary;
using data::ElectronThresholds;
using data::Material;
using data::MsConfig;
using data::RelaxationData;
using transport::Particle;
using transport::ParticleStack;
using transport::ParticleType;

namespace
{
constexpr std::uint64_t kSeed = 0xE5E5E5E5F00Dull;
constexpr double kMe = core::kElectronMassMeV;
constexpr double kInf = std::numeric_limits<double>::infinity();

// The E3 synthetic scattering element: constant stopping plus an isotropic
// elastic law with a large cross section — a strongly diffusive medium where
// hinge steps are short and boundary truncation is frequent.
DataLibrary scattering_lib(double sigma_el_barns)
{
  namespace t = nse::data;
  const std::vector<double> grid = {1e-4, 1e-2, 1.0, 100.0};
  const std::vector<double> col(grid.size(), 3.0);
  const std::vector<double> rad(grid.size(), 1.0);
  const std::vector<double> el(grid.size(), sigma_el_barns);
  const std::vector<double> e_ang = {1e-3, 100.0};
  const std::vector<std::uint64_t> offs = {0, 2, 4};
  const std::vector<double> mu = {-1.0, 1.0, -1.0, 1.0};
  const std::vector<double> pdf = {0.5, 0.5, 0.5, 0.5};
  test::NsdbBuilder b;
  b.xs_table(1, t::electron_table_id(t::ElectronTable::collision_stopping),
             grid, col);
  b.xs_table(1, t::electron_table_id(t::ElectronTable::radiative_stopping),
             grid, rad);
  b.xs_table(1, t::electron_table_id(t::ElectronTable::elastic), grid, el);
  b.xs_table(1, t::electron_table_id(t::ElectronTable::elastic_large_angle),
             grid, el);
  b.angular_table(1, t::electron_table_id(t::ElectronTable::elastic_angular),
                  e_ang, offs, mu, pdf);
  return DataLibrary::from_file(
      data::MappedFile::from_buffer(b.build(), "<syn>"), data::VerifyHash::on);
}

// The E2 toy element (uniform recoil spectrum on [0, Wmax]) — analytic
// Omega2, so the straggling moments have closed forms.
constexpr double kSigmaIon = 5.0;  // barns
constexpr double kWmax = 0.01;     // MeV
constexpr double kBinding = 0.002; // MeV

DataLibrary straggling_lib()
{
  namespace t = nse::data;
  const std::vector<double> grid = {1e-4, 1e-2, 1.0, 100.0};
  const std::vector<double> col(grid.size(),
                                kSigmaIon * (kBinding + kWmax / 2));
  const std::vector<double> rad(grid.size(), 1e-9);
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
      data::MappedFile::from_buffer(b.build(), "<syn-s>"),
      data::VerifyHash::on);
}

DataLibrary toy_relax_lib()
{
  test::NsdbBuilder b;
  b.u64(1, 1, 2, std::vector<std::uint64_t>{1});
  b.f64(1, 2, 2, std::vector<double>{kBinding});
  b.f64(1, 3, 2, std::vector<double>{2.0});
  return DataLibrary::from_file(
      data::MappedFile::from_buffer(b.build(), "<syn-r>"),
      data::VerifyHash::on);
}

class Beam final : public transport::Source
{
public:
  Beam(ParticleType type, double e, core::Vec3 o, core::Vec3 d)
      : type_(type), e_(e), o_(o), d_(d.normalised())
  {}
  Particle emit(random::Rng &, std::uint64_t h) const override
  {
    Particle p;
    p.type = type_;
    p.energy = e_;
    p.position = o_;
    p.direction = d_;
    p.history = h;
    return p;
  }

private:
  ParticleType type_;
  double e_;
  core::Vec3 o_, d_;
};

// Instrumented Navigator (the E5 no-straddle proof): forwards to an inner
// SlabGeometry while checking that every hinted distance_to_boundary query
// is made from a position INSIDE the hinted cell. In exact-boundary mode the
// ElectronLoop never re-resolves the cell between steps, so these positions
// are exactly the step-start and hinge points — and slab cells are convex,
// so both sub-move endpoints in-cell implies the whole sub-move (and every
// deposit booked along it) is contained in the cell. Positions within `tol`
// of a face are skipped (a crossing lands exactly ON the face, where the
// half-open find_cell convention is direction-dependent by design).
class SnoopSlab final : public geometry::Navigator
{
public:
  SnoopSlab(const geometry::SlabGeometry &inner, std::vector<double> faces,
            double tol = 1e-7)
      : inner_(inner), faces_(std::move(faces)), tol_(tol)
  {}
  int find_cell(const core::Vec3 &pos) const override
  {
    return inner_.find_cell(pos);
  }
  double distance_to_boundary(const core::Vec3 &pos,
                              const core::Vec3 &dir) const override
  {
    return inner_.distance_to_boundary(pos, dir);
  }
  double distance_to_boundary(const core::Vec3 &pos, const core::Vec3 &dir,
                              int cell) const override
  {
    if(cell >= 0 && interior(pos))
    {
      ++checked;
      if(inner_.find_cell(pos) != cell)
        ++violations;
    }
    return inner_.distance_to_boundary(pos, dir);
  }
  const data::Material *material(int cell) const override
  {
    return inner_.material(cell);
  }
  int num_cells() const override { return inner_.num_cells(); }

  mutable long checked = 0;
  mutable long violations = 0;

private:
  bool interior(const core::Vec3 &pos) const
  {
    for(const double f : faces_)
      if(std::abs(pos.x - f) <= tol_)
        return false;
    return pos.x > faces_.front() && pos.x < faces_.back();
  }
  const geometry::SlabGeometry &inner_;
  std::vector<double> faces_;
  double tol_;
};

} // namespace

TEST_CASE("E5 config: exact boundaries without MS is a hard error",
          "[e5][boundaries]")
{
  const DataLibrary lib = scattering_lib(200.0);
  Material mat = Material::from_atom_fractions("D", {{1, 1.0}}, 1.0);
  const MsConfig cfg{24, 128, 48, 1e-3, 1e3, -1.0, -1.0};
  mat.bind_electron(lib, {}, nullptr, &cfg);
  geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&mat, 1.0}});
  transport::LoopConfig lc;
  lc.electron_exact_boundaries = true; // electron_ms left false
  CHECK_THROWS_AS(transport::ElectronLoop(geo, lc, {}),
                  std::invalid_argument);
}

TEST_CASE("E5 exact boundaries: no-straddle proof on an instrumented layered "
          "run, V4 exact",
          "[e5][boundaries]")
{
  const DataLibrary lib = scattering_lib(200.0);
  Material mat = Material::from_atom_fractions("D", {{1, 1.0}}, 1.0);
  MsConfig cfg;
  cfg.legendre_terms = 24;
  cfg.mu_bins = 128;
  mat.bind_electron(lib, {}, nullptr, &cfg);

  // Ten thin layers, each a fraction of the transport mfp, so hinge
  // sub-moves truncate at faces constantly — the exact regime the mode is
  // for. One material in all cells keeps the physics translation-invariant;
  // the PROOF is geometric (positions vs booked cells), not spectral.
  const double s = mat.electron_stopping_power(1.0);
  const double range = (1.0 - 1e-3) / s;
  const double dx = range / 10.0;
  std::vector<geometry::SlabGeometry::Slab> slabs(
      10, geometry::SlabGeometry::Slab{&mat, dx});
  geometry::SlabGeometry geo = geometry::SlabGeometry::stack(slabs);
  std::vector<double> faces(11);
  for(int i = 0; i <= 10; ++i)
    faces[static_cast<std::size_t>(i)] = i * dx;
  SnoopSlab snoop(geo, faces);

  physics::ProcessManager pm;
  Beam beam(ParticleType::electron, 1.0, {0, 0, 0}, {1, 0, 0});
  transport::LoopConfig lc;
  lc.electron_ms = true;
  lc.electron_exact_boundaries = true;
  sim::Simulation simn(snoop, pm, beam, lc, {}, kSeed);
  const sim::RunResult r = simn.run(400);

  // The instrumented invariant: every step-start / hinge query position was
  // inside the cell whose tables and tallies that step fed. (The in-loop
  // Debug assertion — find_cell(pos) == cell after every completed step —
  // rides this run too.)
  CHECK(snoop.checked > 10000);
  CHECK(snoop.violations == 0);

  // V4: exact-boundary bookkeeping still balances to the last ulp.
  CHECK_THAT(r.energy_balance_residual(), WithinAbs(0.0, 1e-9));
  CHECK_THAT(r.mean_deposited_energy + r.mean_escaped_energy,
             WithinRel(1.0, 1e-9));
  // The diffusive medium still backscatters with exact boundaries on.
  CHECK(r.mean_escaped_energy > 0.02);
}

TEST_CASE("E5 exact boundaries: A/B against legacy mechanics agrees on the "
          "energy books",
          "[e5][boundaries]")
{
  const DataLibrary lib = scattering_lib(200.0);
  Material mat = Material::from_atom_fractions("D", {{1, 1.0}}, 1.0);
  MsConfig cfg;
  cfg.legendre_terms = 24;
  cfg.mu_bins = 128;
  mat.bind_electron(lib, {}, nullptr, &cfg);
  const double s = mat.electron_stopping_power(1.0);
  const double range = 1.0001 * (1.0 - 1e-3) / s;
  geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&mat, range}});
  physics::ProcessManager pm;
  Beam beam(ParticleType::electron, 1.0, {0, 0, 0}, {1, 0, 0});

  auto run = [&](bool exact) {
    transport::LoopConfig lc;
    lc.electron_ms = true;
    lc.electron_exact_boundaries = exact;
    sim::Simulation simn(geo, pm, beam, lc, {}, kSeed);
    return simn.run(1500);
  };
  const sim::RunResult legacy = run(false);
  const sim::RunResult exact = run(true);

  // Both modes conserve exactly; the semi-infinite single-material
  // backscatter answer is mode-insensitive (the two mechanics differ only in
  // where a step's books land relative to faces, which a translation-
  // invariant target cannot see beyond statistics).
  CHECK_THAT(legacy.energy_balance_residual(), WithinAbs(0.0, 1e-9));
  CHECK_THAT(exact.energy_balance_residual(), WithinAbs(0.0, 1e-9));
  CHECK_THAT(exact.mean_escaped_energy,
             WithinAbs(legacy.mean_escaped_energy, 0.03));
}

TEST_CASE("E5 straggling: books exact per history, mean preserved, variance "
          "= Omega2 * L in both branches",
          "[e5][straggling]")
{
  const DataLibrary elib = straggling_lib();
  const DataLibrary rlib = toy_relax_lib();
  const RelaxationData relax(rlib);
  Material mat = Material::from_atom_fractions("H", {{1, 1.0}}, 1.0);
  // w_cut at the top of the recoil support: NO hard channel opens (the hard
  // xs integrates an empty tail) but the binding is restricted, so ALL
  // ionisation fluctuation is soft — Omega2 equals the full second moment
  // and the transmitted-energy variance has the closed form Omega2 * L.
  mat.bind_electron(elib, ElectronThresholds{kWmax, kInf}, &relax);

  const double n = mat.number_density(1);
  const double omega2 = n * kSigmaIon * kWmax * kWmax / 3.0; // MeV^2/cm
  const double s = mat.electron_stopping_power(1.0);         // MeV/cm
  const double slab = 1.0;                                   // cm
  geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&mat, slab}});

  // Expected moments of the deposited energy for a 1 MeV beam crossing the
  // slab: mean ~ S * L (S constant), variance ~ Omega2 * L. The f_max sweep
  // flips the sampler branch: one ~2.4 cm step at 0.05 (two-point branch,
  // mean/sigma ~ 2) versus many short steps at 0.002 (Gaussian branch) —
  // variance additivity must make them agree (the step-size independence
  // gate).
  auto moments = [&](double f_max, std::uint64_t n_hist) {
    transport::LoopConfig lc;
    lc.electron_f_max = f_max;
    lc.electron_w_cut = kWmax;
    lc.electron_straggling = true;
    transport::ElectronLoop loop(geo, lc, {});
    double s1 = 0.0, s2 = 0.0;
    for(std::uint64_t k = 0; k < n_hist; ++k)
    {
      random::Rng rng(kSeed, k);
      Particle p;
      p.type = ParticleType::electron;
      p.energy = 1.0;
      p.position = {0, 0, 0};
      p.direction = {1, 0, 0};
      p.history = k;
      ParticleStack stack;
      const transport::StepAudit a = loop.transport(p, rng, stack);
      // V4 per history: the sampled loss is the booked loss, exactly.
      REQUIRE_THAT(a.deposited + a.escaped, WithinRel(1.0, 1e-12));
      REQUIRE(stack.empty()); // no hard channel is open
      s1 += a.deposited;
      s2 += a.deposited * a.deposited;
    }
    const double mean = s1 / static_cast<double>(n_hist);
    return std::pair<double, double>(
        mean, s2 / static_cast<double>(n_hist) - mean * mean);
  };

  const auto [m_two, v_two] = moments(0.05, 40000);
  const auto [m_gau, v_gau] = moments(0.002, 40000);

  const double mean_expect = s * slab; // constant S: exact but for S(E) drift
  CHECK_THAT(m_two, WithinRel(mean_expect, 2e-3));
  CHECK_THAT(m_gau, WithinRel(mean_expect, 2e-3));
  // Variance: Omega2 * L within statistics (se ~ var * sqrt(2/N) ~ 1%).
  CHECK_THAT(v_two, WithinRel(omega2 * slab, 0.05));
  CHECK_THAT(v_gau, WithinRel(omega2 * slab, 0.05));

  // Straggling OFF: the deterministic loss, same mean, zero variance.
  transport::LoopConfig off;
  off.electron_w_cut = kWmax;
  transport::ElectronLoop loop(geo, off, {});
  random::Rng rng(kSeed, 7);
  Particle p;
  p.type = ParticleType::electron;
  p.energy = 1.0;
  p.direction = {1, 0, 0};
  p.history = 7;
  ParticleStack stack;
  const transport::StepAudit a = loop.transport(p, rng, stack);
  CHECK_THAT(a.deposited, WithinRel(mean_expect, 1e-6));
}

TEST_CASE("E5 annihilation: per-event Liskov identity with the 2 m_e c^2 "
          "budget and exact two-body kinematics",
          "[e5][annihilation]")
{
  const DataLibrary elib = straggling_lib();
  Material mat = Material::from_atom_fractions("H", {{1, 1.0}}, 1.0);
  mat.bind_electron(elib);

  physics::AnnihilationProcess ann;
  CHECK(ann.applies(ParticleType::positron));
  CHECK_FALSE(ann.applies(ParticleType::electron));

  random::Rng rng(kSeed, 3);
  ParticleStack sec;
  Particle p;
  p.type = ParticleType::positron;
  p.energy = 1.0;
  p.direction = {0, 0, 1};
  p.weight = 0.5;
  p.history = 3;
  const double e_kin = p.energy;
  const double local = ann.sample(p, mat, rng, sec);

  CHECK(local == 0.0);
  CHECK_FALSE(p.alive); // dies in the event; terminate() cannot double-fire
  REQUIRE(sec.size() == 2);
  Particle g1 = sec.pop(), g2 = sec.pop();
  for(const Particle &g : {g1, g2})
  {
    CHECK(g.type == ParticleType::photon);
    CHECK(g.collided);
    CHECK(g.weight == 0.5);
    CHECK(g.history == 3);
    CHECK_THAT(g.direction.norm(), WithinAbs(1.0, 1e-12));
    CHECK(g.energy > 0.0);
  }
  // Liskov + budget (U3): the photons carry the kinetic loss PLUS exactly
  // 2 m_e c^2 — the annihilation budget booked at emission, spent mid-flight.
  CHECK_THAT(g1.energy + g2.energy, WithinRel(e_kin + 2.0 * kMe, 1e-12));
  // Two-body kinematics: photon momenta sum to the positron momentum.
  const double p_mom = std::sqrt(e_kin * (e_kin + 2.0 * kMe));
  const core::Vec3 k_sum = g1.direction * g1.energy + g2.direction * g2.energy;
  CHECK_THAT(k_sum.x, WithinAbs(0.0, 1e-9));
  CHECK_THAT(k_sum.y, WithinAbs(0.0, 1e-9));
  CHECK_THAT(k_sum.z, WithinAbs(p_mom, 1e-9));
}

TEST_CASE("E5 annihilation: sampled photon-energy split follows the Heitler "
          "differential (shape gate)",
          "[e5][annihilation]")
{
  // The per-event kinematics tests above are shape-blind: energy and
  // momentum conserve exactly for ANY split in the kinematic range, so only
  // a distribution gate can catch a defect in the CDF inversion. The
  // reference here integrates the Heitler differential NUMERICALLY
  // (Simpson) — deliberately independent of the engine's closed-form
  // antiderivative, so an error there cannot cancel out.
  const DataLibrary elib = straggling_lib();
  Material mat = Material::from_atom_fractions("H", {{1, 1.0}}, 1.0);
  mat.bind_electron(elib);
  physics::AnnihilationProcess ann;

  for(const double e_kin : {0.5, 2.0})
  {
    const double gamma = 1.0 + e_kin / kMe;
    const double root = std::sqrt(gamma * gamma - 1.0);
    const double zeta_min = 1.0 / (gamma + 1.0 + root);
    const double e_tot = e_kin + 2.0 * kMe;

    // dsigma/dzeta ~ S(zeta) + S(1 - zeta) on [zeta_min, 1/2], the softer
    // photon's reduced energy zeta = k / (E_kin + 2 m_e c^2).
    const auto s_fn = [&](double z) {
      return -(gamma + 1.0) * (gamma + 1.0) +
             (gamma * (gamma + 4.0) + 1.0) / z - 1.0 / (z * z);
    };
    const auto pdf = [&](double z) { return s_fn(z) + s_fn(1.0 - z); };
    const auto simpson = [&](auto f, double a, double b) {
      const int n = 4000;
      const double h = (b - a) / n;
      double s = f(a) + f(b);
      for(int i = 1; i < n; ++i)
        s += f(a + i * h) * (i % 2 ? 4.0 : 2.0);
      return s * h / 3.0;
    };

    // Internal consistency: the differential integrates to the SAME Heitler
    // bracket the total-xs table pins (sigma * (gamma+1)(gamma^2-1) in
    // pi r_e^2 units) — the differential and the total cannot drift apart.
    const double norm = simpson(pdf, zeta_min, 0.5);
    const double bracket = (gamma * (gamma + 4.0) + 1.0) *
                               std::log(gamma + root) -
                           (gamma + 3.0) * root;
    CHECK_THAT(norm, WithinRel(bracket, 1e-6));

    const double mean_ref =
        simpson([&](double z) { return z * pdf(z); }, zeta_min, 0.5) / norm;
    const double z_probe = zeta_min + 0.25 * (0.5 - zeta_min);
    const double cdf_ref = simpson(pdf, zeta_min, z_probe) / norm;

    // Sampled moments (fixed seed: deterministic, no flake margin needed).
    // The tolerances sit ~8 standard errors above the estimator noise and a
    // factor >=4 below the displacement a wrong-shape CDF produces.
    constexpr int kEvents = 200000;
    random::Rng rng(kSeed, 11);
    double zeta_sum = 0.0;
    int below_probe = 0;
    for(int i = 0; i < kEvents; ++i)
    {
      ParticleStack sec;
      Particle p;
      p.type = ParticleType::positron;
      p.energy = e_kin;
      p.direction = {0, 0, 1};
      p.history = 11;
      ann.sample(p, mat, rng, sec);
      REQUIRE(sec.size() == 2);
      const Particle g1 = sec.pop(), g2 = sec.pop();
      const double zeta = std::min(g1.energy, g2.energy) / e_tot;
      REQUIRE(zeta >= zeta_min * (1.0 - 1e-9));
      zeta_sum += zeta;
      if(zeta < z_probe)
        ++below_probe;
    }
    CHECK_THAT(zeta_sum / kEvents, WithinAbs(mean_ref, 1.5e-3));
    CHECK_THAT(static_cast<double>(below_probe) / kEvents,
               WithinAbs(cdf_ref, 5e-3));
  }
}

TEST_CASE("E5 annihilation: type-aware selection keeps the channel "
          "positron-only",
          "[e5][annihilation]")
{
  const DataLibrary elib = straggling_lib();
  Material mat = Material::from_atom_fractions("H", {{1, 1.0}}, 1.0);
  mat.bind_electron(elib); // +inf thresholds: every E2 hard channel closed

  const physics::ElectronProcessManager epm =
      physics::make_electron_processes(nullptr, 1e-3,
                                       /*in_flight_annihilation=*/true);
  CHECK(epm.size() == 4);
  // Electrons: no applicable channel -> zero total, null selection, and the
  // ElectronLoop draws NO free path (the E2 sigma_hard > 0 guard).
  CHECK(epm.sigma_hard_total(mat, 1.0, ParticleType::electron) == 0.0);
  // Positrons see exactly the Heitler table.
  CHECK_THAT(epm.sigma_hard_total(mat, 1.0, ParticleType::positron),
             WithinRel(mat.electron_sigma_annihilation(1.0), 1e-12));
  random::Rng rng(kSeed, 9);
  CHECK(epm.select(mat, 1.0, ParticleType::electron, rng) == nullptr);
  // The factory default stays OFF (the E2-E4 bit-for-bit floor).
  const physics::ElectronProcessManager off =
      physics::make_electron_processes(nullptr);
  CHECK(off.size() == 3);
  CHECK(off.sigma_hard_total(mat, 1.0, ParticleType::positron) == 0.0);
}

#ifdef NSE_TEST_DATA_DIR

namespace
{
DataLibrary open_processed(const char *name)
{
  return DataLibrary::open(std::filesystem::path(NSE_TEST_DATA_DIR) /
                           "processed" / name);
}
} // namespace

TEST_CASE("E5 annihilation: transported in-flight fraction matches the CSDA "
          "integral (self-consistency)",
          "[e5][annihilation][committed]")
{
  const DataLibrary elib = open_processed("electron.bin");
  const auto check_material = [&](Material &mat, double e0,
                                  std::uint64_t n_hist) {
    mat.bind_electron(elib); // pure CSDA (+inf thresholds): the analytic
                             // integral is exact for this transport mode
    const double thick = 10.0 * mat.electron_csda_range(e0);
    geometry::SlabGeometry geo =
        geometry::SlabGeometry::stack({{&mat, thick}});
    const physics::ElectronProcessManager epm =
        physics::make_electron_processes(nullptr, 1e-3, true);
    transport::LoopConfig lc;
    transport::ElectronLoop loop(geo, lc, {}, &epm);

    std::uint64_t in_flight = 0;
    for(std::uint64_t k = 0; k < n_hist; ++k)
    {
      random::Rng rng(kSeed, k);
      Particle p;
      p.type = ParticleType::positron;
      p.energy = e0;
      p.position = {1e-6, 0, 0};
      p.direction = {1, 0, 0};
      p.history = k;
      ParticleStack stack;
      const transport::StepAudit a = loop.transport(p, rng, stack);
      REQUIRE(stack.size() == 2);
      const Particle g1 = stack.pop(), g2 = stack.pop();
      // U3 per history: kinetic books + the photon pair carry E0 + 2 m_e c^2.
      REQUIRE_THAT(a.deposited + a.escaped + g1.energy + g2.energy,
                   WithinRel(e0 + 2.0 * kMe, 1e-9));
      if(g1.energy + g2.energy > 2.0 * kMe + 1e-4)
        ++in_flight;
    }
    const double p_mc =
        static_cast<double>(in_flight) / static_cast<double>(n_hist);

    // P = 1 - exp(-int_cut^E0 Sigma_ann(E)/S(E) dE), trapezoid in ln E over
    // the same Material tables the loop walks.
    const int nq = 4000;
    const double ln_lo = std::log(lc.energy_cutoff), ln_hi = std::log(e0);
    double integral = 0.0, prev = 0.0;
    for(int i = 0; i <= nq; ++i)
    {
      const double ln_e = ln_lo + (ln_hi - ln_lo) * i / nq;
      const double e = std::exp(ln_e);
      const double f =
          e * mat.electron_sigma_annihilation(e) / mat.electron_stopping_power(e);
      if(i > 0)
        integral += 0.5 * (f + prev) * (ln_hi - ln_lo) / nq;
      prev = f;
    }
    const double p_int = 1.0 - std::exp(-integral);
    const double sigma_stat = std::sqrt(p_int * (1.0 - p_int) /
                                        static_cast<double>(n_hist));
    // Self-consistency: statistical agreement plus a small allowance for the
    // step-start free-path sampling (bounded by f_max = 5%).
    CHECK_THAT(p_mc, WithinAbs(p_int, 0.06 * p_int + 4.0 * sigma_stat));
    return p_mc;
  };

  Material al = Material::from_atom_fractions("Al", {{13, 1.0}}, 2.70);
  Material pb = Material::from_atom_fractions("Pb", {{82, 1.0}}, 11.35);
  const double p_al = check_material(al, 2.0, 20000);
  const double p_pb = check_material(pb, 2.0, 10000);
  CHECK(p_al > 0.0);
  CHECK(p_pb > p_al); // higher electron density per cm and shorter range
                      // compete; record whichever way the data lands
}

TEST_CASE("E5 annihilation: the photon spectrum grows a continuum above "
          "511 keV",
          "[e5][annihilation][committed]")
{
  const DataLibrary elib = open_processed("electron.bin");
  const DataLibrary plib = open_processed("photon.bin");
  Material pb = Material::from_atom_fractions("Pb", {{82, 1}}, 11.35);
  pb.bind(plib);
  pb.bind_electron(elib);

  geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&pb, 2.0}});
  physics::ProcessManager pm = physics::make_photon_processes();
  // 0.5 MeV beam: the positron's OWN track-length flux (the tally is
  // particle-type-blind, the E1 511-line test's convention) stays below the
  // line bin, so anything above 0.517 MeV can only be an in-flight photon.
  Beam beam(ParticleType::positron, 0.5, {0, 0, 0}, {1, 0, 0});
  const std::vector<double> edges = {0.001, 0.505, 0.517, 1.6};
  const physics::ElectronProcessManager epm =
      physics::make_electron_processes(nullptr, 1e-3, true);

  // OFF (E1/E4 behaviour): every annihilation photon is exactly 511 keV —
  // nothing above the line. ON: an in-flight pair carries E_kin + 2 m_e c^2,
  // so the harder photon lands ABOVE the line bin.
  auto above_fraction = [&](const physics::ElectronProcessManager *set) {
    tally::TrackLengthTally flux(2.0, edges);
    transport::Tallies tallies;
    tallies.flux = &flux;
    sim::Simulation simn(geo, pm, beam, {}, tallies, kSeed, set);
    simn.run(6000);
    return std::pair<double, double>(flux.flux(1), flux.flux(2));
  };
  const auto [line_off, above_off] = above_fraction(nullptr);
  const auto [line_on, above_on] = above_fraction(&epm);
  CHECK(line_off > 0.0);
  CHECK(above_off == 0.0);
  CHECK(above_on > 0.0);
  CHECK(line_on > 0.0);
}

TEST_CASE("E5 w_cut invariance: the per-history deposited distribution is "
          "threshold-insensitive with straggling on",
          "[e5][straggling][committed]")
{
  const DataLibrary elib = open_processed("electron.bin");
  const DataLibrary rlib = open_processed("relaxation.bin");
  const RelaxationData relax(rlib);

  // A thin water slab (0.2 cm ~ 45% of the 1 MeV CSDA range): the deposited
  // energy per history fluctuates via BOTH channels — explicit hard delta
  // rays above w_cut and the sampled soft loss below it. Sweeping w_cut
  // moves fluctuation between the channels; the distribution's mean and
  // width must stay put (the Class II soundness check in its E5 form).
  // k_cut stays FIXED so the radiative split is identical across the sweep.
  constexpr double kKcut = 0.01;
  auto moments = [&](double w_cut, std::uint64_t n_hist) {
    Material water =
        Material::from_atom_fractions("H2O", {{1, 2.0}, {8, 1.0}}, 1.0);
    water.bind_electron(elib, ElectronThresholds{w_cut, kKcut}, &relax);
    geometry::SlabGeometry geo =
        geometry::SlabGeometry::stack({{&water, 0.2}});
    const physics::ElectronProcessManager epm =
        physics::make_electron_processes(&relax, 1e-3);
    transport::LoopConfig lc;
    lc.electron_w_cut = w_cut;
    lc.electron_k_cut = kKcut;
    lc.electron_straggling = true;
    transport::ElectronLoop eloop(geo, lc, {}, &epm);
    physics::ProcessManager pm; // photons (brems) fly out untouched
    transport::TransportLoop ploop(geo, pm, lc, {});

    double s1 = 0.0, s2 = 0.0;
    for(std::uint64_t k = 0; k < n_hist; ++k)
    {
      random::Rng rng(kSeed, k);
      transport::StepAudit hist;
      ParticleStack stack;
      Particle p;
      p.type = ParticleType::electron;
      p.energy = 1.0;
      p.position = {1e-6, 0, 0};
      p.direction = {1, 0, 0};
      p.history = k;
      stack.push(p);
      while(!stack.empty())
      {
        Particle q = stack.pop();
        const transport::StepAudit a =
            q.type == ParticleType::photon ? ploop.transport(q, rng, stack)
                                           : eloop.transport(q, rng, stack);
        hist.deposited += a.deposited;
        hist.escaped += a.escaped;
      }
      REQUIRE_THAT(hist.deposited + hist.escaped, WithinRel(1.0, 1e-9));
      s1 += hist.deposited;
      s2 += hist.deposited * hist.deposited;
    }
    const double mean = s1 / static_cast<double>(n_hist);
    const double var = s2 / static_cast<double>(n_hist) - mean * mean;
    return std::pair<double, double>(mean, var);
  };

  constexpr std::uint64_t kN = 4000;
  const auto [m5, v5] = moments(0.005, kN);
  const auto [m10, v10] = moments(0.010, kN);
  const auto [m50, v50] = moments(0.050, kN);

  // Means agree within combined standard errors (se ~ sqrt(var/N)).
  const double se = 4.0 * std::sqrt((v5 + v50) / static_cast<double>(kN));
  CHECK_THAT(m10, WithinAbs(m5, se));
  CHECK_THAT(m50, WithinAbs(m5, se));
  // Widths agree within the variance estimator's own noise (~ var
  // sqrt(2/N) ~ 2%) plus a physics allowance for the coarse-threshold end
  // (50 keV deltas have ~mm ranges: transport-vs-smearing edge effects).
  CHECK_THAT(v10, WithinRel(v5, 0.15));
  CHECK_THAT(v50, WithinRel(v5, 0.25));
}

TEST_CASE("E5 determinism: V5 holds with every finishing-stage channel live",
          "[e5][determinism][committed]")
{
  const DataLibrary elib = open_processed("electron.bin");
  const DataLibrary plib = open_processed("photon.bin");
  const DataLibrary rlib = open_processed("relaxation.bin");
  const RelaxationData relax(rlib);

  Material water =
      Material::from_atom_fractions("H2O", {{1, 2.0}, {8, 1.0}}, 1.0);
  water.bind(plib);
  MsConfig ms;
  ms.mu_cut = 0.9; // the E4 recommended mixed setting
  water.bind_electron(elib, ElectronThresholds{0.01, 0.01}, &relax, &ms);
  geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&water, 0.5}});

  const physics::ProcessManager pm =
      physics::make_photon_processes(&relax, 1e-3, /*couple=*/true);
  const physics::ElectronProcessManager epm =
      physics::make_electron_processes(&relax, 1e-3,
                                       /*in_flight_annihilation=*/true);
  transport::LoopConfig lc;
  lc.electron_w_cut = 0.01;
  lc.electron_k_cut = 0.01;
  lc.electron_ms = true;
  lc.electron_exact_boundaries = true;
  lc.electron_straggling = true;
  Beam beam(ParticleType::positron, 1.0, {0.01, 0, 0}, {1, 0, 0});

  auto run_once = [&] {
    sim::Simulation simn(geo, pm, beam, lc, {}, kSeed, &epm);
    const sim::RunResult r = simn.run(300);
    // V4 rides in Debug via the Simulation assert; check the reduction too.
    REQUIRE_THAT(r.energy_balance_residual(), WithinAbs(0.0, 1e-9));
    return std::pair<double, double>(r.mean_deposited_energy,
                                     r.mean_escaped_energy);
  };
  CHECK(run_once() == run_once());
}

TEST_CASE("E5 layered media: exact-vs-legacy interface A/B conserves and is "
          "recorded",
          "[e5][boundaries][committed]")
{
  const DataLibrary elib = open_processed("electron.bin");
  const DataLibrary rlib = open_processed("relaxation.bin");
  const RelaxationData relax(rlib);

  // A low-Z / high-Z / low-Z stack with layers ~ the 1 MeV electron range:
  // the interface-adjacent bins are where boundary-faithful stepping can
  // move energy (D-E5-1). Full production physics: Class II thresholds, GS +
  // mixed elastic, straggling; A/B on the boundary mechanics alone.
  Material al = Material::from_atom_fractions("Al", {{13, 1.0}}, 2.70);
  Material au = Material::from_atom_fractions("Au", {{79, 1.0}}, 19.32);
  MsConfig ms;
  ms.mu_cut = 0.9;
  al.bind_electron(elib, ElectronThresholds{0.01, 0.01}, &relax, &ms);
  au.bind_electron(elib, ElectronThresholds{0.01, 0.01}, &relax, &ms);
  geometry::SlabGeometry geo = geometry::SlabGeometry::stack(
      {{&al, 0.08}, {&au, 0.01}, {&al, 0.08}});
  const physics::ElectronProcessManager epm =
      physics::make_electron_processes(&relax, 1e-3);
  physics::ProcessManager pm;
  Beam beam(ParticleType::electron, 1.0, {1e-6, 0, 0}, {1, 0, 0});

  auto run = [&](bool exact) {
    transport::LoopConfig lc;
    lc.electron_w_cut = 0.01;
    lc.electron_k_cut = 0.01;
    lc.electron_ms = true;
    lc.electron_straggling = true;
    lc.electron_exact_boundaries = exact;
    tally::EnergyDepositionTally dep(3);
    transport::Tallies tallies;
    tallies.deposition = &dep;
    sim::Simulation simn(geo, pm, beam, lc, tallies, kSeed, &epm);
    const sim::RunResult r = simn.run(2000);
    REQUIRE_THAT(r.energy_balance_residual(), WithinAbs(0.0, 1e-9));
    return std::array<double, 3>{dep.deposited(0), dep.deposited(1),
                                 dep.deposited(2)};
  };
  const auto legacy = run(false);
  const auto exact = run(true);

  // Both modes book every cell finitely and agree on the coarse energy
  // split; the interface-bin difference IS the physics the exact mode buys
  // and is REPORTED (captured below) rather than pinned — the published
  // layered-media benchmark comparison calibrates the tolerance (plan E5
  // W4; recorded in plan.txt at merge).
  double total_legacy = 0.0, total_exact = 0.0;
  for(int i = 0; i < 3; ++i)
  {
    CHECK(legacy[static_cast<std::size_t>(i)] >= 0.0);
    CHECK(exact[static_cast<std::size_t>(i)] >= 0.0);
    total_legacy += legacy[static_cast<std::size_t>(i)];
    total_exact += exact[static_cast<std::size_t>(i)];
  }
  CAPTURE(legacy[0], legacy[1], legacy[2], exact[0], exact[1], exact[2]);
  CHECK_THAT(total_exact, WithinAbs(total_legacy, 0.05));
  // The Au layer's own deposit must agree between modes within a loose
  // statistical band (same physics, different step bookkeeping).
  CHECK_THAT(exact[1], WithinRel(legacy[1], 0.20));
}

#endif // NSE_TEST_DATA_DIR
