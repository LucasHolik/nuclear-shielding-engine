// Standalone slab-transmission convergence driver (Phase 8 N5, V-N5d support).
//
// Runs the EXACT water(5 cm)+iron(3 cm) 2.0 MeV layered-slab configuration of
// test_neutron_benchmark.cpp at a high history count, so the engine's TOTAL
// transmission can be measured with a tight statistical error and compared to
// the committed OpenMC code-to-code reference (neutron_slab_transmission.json).
// NOT part of ctest (a high-N run is seconds-to-minutes); the V-N5d regression
// keeps a bounded history count.
//
// Usage: nse_slab_benchmark [histories] [seed]
//
// NOT rewired onto nse::sim::RunSetup in Phase 9 G1, deliberately. The scenario
// seam's v1 geometry is the parametric nested-shell stack (coaxial z-cylinders,
// G1-D4); this driver's geometry is a 1-D SlabGeometry stack, which a Scenario
// cannot express. Routing it through the seam would mean adding a geometry kind
// the phase explicitly defers (D11, general CSG editing), so it keeps its
// hand-wiring - which is also fine by G1-D12: it tests transport against an
// analytic and an external reference, not run assembly. Revisit when a
// geometry-kind enum lands - and note that the enum alone would not be enough:
// the numbers below come from two SurfaceTallys (total and uncollided
// transmission), and TallySpec has no surface-tally slot either. Both would
// have to move before this driver could.

#include "nse/data/data_library.hpp"
#include "nse/data/material.hpp"
#include "nse/data/neutron_data.hpp"
#include "nse/geometry/slab_geometry.hpp"
#include "nse/physics/neutron_process_manager.hpp"
#include "nse/physics/process_manager.hpp"
#include "nse/sim/simulation.hpp"
#include "nse/tally/surface_tally.hpp"
#include "nse/transport/source.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

using namespace nse;

int main(int argc, char **argv)
{
  std::uint64_t histories = 2000000;
  std::uint64_t seed = 0x4E35DBull; // the V-N5d seed
  if(argc > 1)
    histories = std::strtoull(argv[1], nullptr, 0);
  if(argc > 2)
    seed = std::strtoull(argv[2], nullptr, 0);

  const auto open = [](const char *n) {
    return data::DataLibrary::open(std::filesystem::path(NSE_TEST_DATA_DIR) /
                                   "processed" / n);
  };
  const data::DataLibrary nlib = open("neutron.bin");
  const data::NeutronData nd(nlib);
  data::Material water =
      data::Material::from_atom_fractions("Water", {{1, 2.0}, {8, 1.0}}, 1.0);
  data::Material iron =
      data::Material::from_atom_fractions("Iron", {{26, 1.0}}, 7.87);
  water.bind_neutron(nd);
  iron.bind_neutron(nd);

  const double e0 = 2.0, t_w = 5.0, t_fe = 3.0;
  geometry::SlabGeometry geo =
      geometry::SlabGeometry::stack({{&water, t_w}, {&iron, t_fe}});
  transport::PencilBeam src(e0, {0.001, 0, 0}, {1, 0, 0},
                            transport::ParticleType::neutron);

  const double sig_w = water.neutron_sigma_total(e0);
  const double sig_fe = iron.neutron_sigma_total(e0);
  const double t_analytic = std::exp(-(sig_w * t_w + sig_fe * t_fe));

  tally::SurfaceTally transmission, uncollided;
  transport::Tallies tallies;
  tallies.transmission = &transmission;
  tallies.uncollided = &uncollided;
  physics::NeutronPhysicsOptions popts;
  popts.photon_production = false;
  physics::NeutronProcessManager npm = physics::make_neutron_processes(popts);
  transport::LoopConfig cfg;

  std::printf("slab benchmark: water 5 cm + iron 3 cm, 2.0 MeV neutron beam\n");
  std::printf("  histories = %llu  seed = 0x%llX\n",
              static_cast<unsigned long long>(histories),
              static_cast<unsigned long long>(seed));
  std::printf("  Sigma_t: water = %.5f /cm, iron = %.5f /cm\n", sig_w, sig_fe);

  const sim::RunResult r =
      sim::Simulation(geo, physics::make_photon_processes(), src, cfg, tallies,
                      seed, nullptr, &npm)
          .run(histories);

  const double t_unc = uncollided.transmission();
  const double t_tot = transmission.transmission();
  std::printf("\n  uncollided T = %.6f (analytic %.6f, ratio %.4f)\n", t_unc,
              t_analytic, t_unc / t_analytic);
  std::printf("  TOTAL      T = %.6f  +/- %.6f  (rel err %.3f%%)\n", t_tot,
              t_tot * transmission.relative_error(),
              1e2 * transmission.relative_error());
  std::printf("  wall clock   = %.1f s\n", r.seconds);
  return 0;
}
