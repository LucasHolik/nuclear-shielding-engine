// V-N5d (Phase 8 N5.4): the O2 layered-slab neutron transmission benchmark.
// Committed-binary CI regression (data absence FAILS, never skips); ASCII test
// names only.
//
// N5-D6 rule 2 (O2 RESOLVED): the integral leg is checked for statistical
// compatibility with an independent OpenMC 0.15.3 run of the identical slab on
// the SAME ENDF/B-VIII.0 library neutron.bin was extracted from (a code-to-code
// external reference). The analytic uncollided leg stays a self-contained
// permanent physics anchor. See tests/references/neutron_slab_transmission.{json,
// provenance.md} and openmc_slab_transmission.py.

#include "nse/data/data_library.hpp"
#include "nse/data/material.hpp"
#include "nse/data/neutron_data.hpp"
#include "nse/geometry/slab_geometry.hpp"
#include "nse/physics/neutron_process_manager.hpp"
#include "nse/physics/process_manager.hpp"
#include "nse/sim/simulation.hpp"
#include "nse/tally/surface_tally.hpp"
#include "nse/tally/track_length_tally.hpp"
#include "nse/transport/source.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <filesystem>

using namespace nse;
using Catch::Matchers::WithinRel;
using data::DataLibrary;
using data::Material;
using data::NeutronData;
using transport::ParticleType;

namespace
{
constexpr std::uint64_t kSeed = 0x4E35DBull;

DataLibrary open_processed(const char *name)
{
  return DataLibrary::open(std::filesystem::path(NSE_TEST_DATA_DIR) /
                           "processed" / name);
}
} // namespace

TEST_CASE("V-N5d: layered-slab neutron transmission (O2, rule-3 self-reference)",
          "[neutron][benchmark][validation][committed]")
{
  // A 1D slab stack along +x: water (t_w) then iron (t_fe), a monoenergetic
  // fast-neutron pencil beam on the -x face (SlabGeometry, the V-N2b sibling).
  const DataLibrary nlib = open_processed("neutron.bin");
  const NeutronData nd(nlib);
  Material water =
      Material::from_atom_fractions("Water", {{1, 2.0}, {8, 1.0}}, 1.0);
  Material iron = Material::from_atom_fractions("Iron", {{26, 1.0}}, 7.87);
  water.bind_neutron(nd);
  iron.bind_neutron(nd);

  const double e0 = 2.0;   // MeV beam
  const double t_w = 5.0;  // cm water
  const double t_fe = 3.0; // cm iron
  geometry::SlabGeometry geo =
      geometry::SlabGeometry::stack({{&water, t_w}, {&iron, t_fe}});
  transport::PencilBeam src(e0, {0.001, 0, 0}, {1, 0, 0},
                            ParticleType::neutron);

  // --- Analytic leg (self-contained, permanent): the uncollided (first-flight)
  // transmission is exactly exp(-sum Sigma_t(E) x), with each layer's Sigma_t
  // read from the committed ENDF/B-VIII library - the Beer-Lambert anchor over
  // a layered stack. No external number needed.
  const double sig_w = water.neutron_sigma_total(e0);
  const double sig_fe = iron.neutron_sigma_total(e0);
  const double t_analytic = std::exp(-(sig_w * t_w + sig_fe * t_fe));
  INFO("Sigma_t: water=" << sig_w << " iron=" << sig_fe
                         << " /cm; analytic uncollided T=" << t_analytic);

  tally::SurfaceTally transmission, uncollided;
  transport::Tallies tallies;
  tallies.transmission = &transmission;
  tallies.uncollided = &uncollided;
  // Neutron transmission only (materials are neutron-bound, not photon-bound),
  // so capture gammas are kept local rather than drained through an unbound
  // photon loop.
  physics::NeutronPhysicsOptions popts;
  popts.photon_production = false;
  physics::NeutronProcessManager npm = physics::make_neutron_processes(popts);
  transport::LoopConfig cfg;
  const sim::RunResult r =
      sim::Simulation(geo, physics::make_photon_processes(), src, cfg, tallies,
                      kSeed, nullptr, &npm)
          .run(200000);

  const double t_unc = uncollided.transmission();
  const double t_tot = transmission.transmission();
  INFO("MC uncollided T=" << t_unc << " total T=" << t_tot
                          << " (analytic uncollided=" << t_analytic << ")");

  // The uncollided leg matches the analytic exponential within statistics -
  // a real physics gate that pins the flat Sigma_t lookup on a layered slab.
  REQUIRE(t_unc > 0.0);
  REQUIRE_THAT(t_unc, WithinRel(t_analytic, 0.03));

  // Total transmission exceeds the uncollided (in-scattering adds to it) and is
  // a physical fraction in (0, 1).
  REQUIRE(t_tot > t_unc);
  REQUIRE(t_tot < 1.0);

  // --- Integral leg (EXTERNAL code-to-code, N5-D6 rule 2 - O2 RESOLVED): the
  // total transmission is checked for STATISTICAL COMPATIBILITY with an
  // independent OpenMC 0.15.3 run of the identical slab on the SAME
  // ENDF/B-VIII.0 library neutron.bin was extracted from (sha256 200cc6...,
  // verified in-session). See neutron_slab_transmission.{json,provenance.md}
  // and openmc_slab_transmission.py. The comparison isolates transport/sampling
  // between two independent codes over identical pointwise data.
  const double t_ref = 0.55368;      // OpenMC forward transmission (4e6 particles)
  const double se_ref = 0.00027;     // its 1-sigma
  const double se_eng = t_tot * transmission.relative_error(); // this run's 1-sigma
  const double combined = std::sqrt(se_eng * se_eng + se_ref * se_ref);
  INFO("engine T=" << t_tot << " +/- " << se_eng << " vs OpenMC " << t_ref
                   << " +/- " << se_ref << "  (delta="
                   << std::abs(t_tot - t_ref) / combined << " combined sigma)");
  // Means within combined error bars (the Phase 4 G-P-buildup idiom). The
  // agreement at the pinned seed is ~2 combined sigma (0.55596 vs 0.55368); a
  // 4-sigma band is statistical-compatibility with margin while still catching
  // a genuine transport/data regression (which shifts this sensitive integral
  // by many sigma). The engine value is bitwise-deterministic (same-seed RNG),
  // so this gate never false-fails on statistics.
  REQUIRE(std::abs(t_tot - t_ref) <= 4.0 * combined);
  (void)r;
}
