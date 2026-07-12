// V3 scattered-field / buildup validation (plan sections 8 D1). With
// scattering ON, the buildup factor B = total / uncollided must exceed 1 and
// grow with depth, while the never-scattered (uncollided) beam still obeys
// Beer-Lambert with the full total cross section. Magnitudes are sanity-
// checked against the committed G-P reference
// (tests/references/buildup_gp.json) within a documented, loose tolerance — the
// 1-D-slab / pencil-beam vs point-isotropic-infinite-medium geometry mismatch
// (see the provenance note) makes a tight match physically inappropriate; the
// rigorous Tier-2 Geant4 code-to-code check is deferred (no external code in
// this environment).

#include "nse/data/data_library.hpp"
#include "nse/data/material.hpp"
#include "nse/data/relaxation_data.hpp"
#include "nse/geometry/slab_geometry.hpp"
#include "nse/physics/process_manager.hpp"
#include "nse/sim/simulation.hpp"
#include "nse/tally/surface_tally.hpp"
#include "nse/transport/source.hpp"
#include "nse/transport/transport_loop.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <filesystem>

using namespace nse;
using Catch::Matchers::WithinAbs;
using data::DataLibrary;
using data::Material;

#ifdef NSE_TEST_DATA_DIR
namespace
{
constexpr std::uint64_t kSeed = 0x5CA77E5EDull;

DataLibrary photon_lib()
{
  return DataLibrary::open(std::filesystem::path(NSE_TEST_DATA_DIR) /
                           "processed" / "photon.bin");
}

struct BuildupPoint
{
  double B;          // total / uncollided
  double total;      // transmission (with scatter)
  double uncollided; // never-scattered transmission
  double unc_rel_err;
};

// Run a pencil beam through `mfp` mean-free-paths (measured on the
// without-coherent total, the Phase-3 convention) of `mat`, with full
// scattering physics — optionally the Phase 6 cascade set — and report
// the buildup point.
BuildupPoint buildup(const Material &mat, double energy, double mfp,
                     std::uint64_t n,
                     const nse::data::RelaxationData *relax = nullptr)
{
  const double sigma_woco = mat.sigma_macro_total_without_coherent(energy);
  const double x = mfp / sigma_woco;
  geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&mat, x}});
  physics::ProcessManager pm = physics::make_photon_processes(relax);
  transport::PencilBeam beam(energy, {0, 0, 0}, {1, 0, 0});
  tally::SurfaceTally total, unc;
  transport::LoopConfig cfg; // analog scattering, no VR
  transport::Tallies tallies;
  tallies.transmission = &total;
  tallies.uncollided = &unc;
  sim::Simulation simn(geo, pm, beam, cfg, tallies, kSeed);
  simn.run(n);
  return {total.transmission() / unc.transmission(), total.transmission(),
          unc.transmission(), unc.relative_error()};
}
} // namespace

TEST_CASE("V3: buildup exceeds 1, grows with depth, uncollided is Beer-Lambert",
          "[transport][buildup][validation][committed]")
{
  const DataLibrary lib = photon_lib();
  Material pb = Material::from_atom_fractions("Pb", {{82, 1.0}}, 11.35);
  pb.bind(lib);
  const double E = 1.0;
  const double sigma_total = pb.sigma_macro_total(E); // with coherent
  const double sigma_woco = pb.sigma_macro_total_without_coherent(E);
  const std::uint64_t N = 30000;

  const BuildupPoint b1 = buildup(pb, E, 1.0, N);
  const BuildupPoint b3 = buildup(pb, E, 3.0, N);
  INFO("lead B(1mfp)=" << b1.B << " (total=" << b1.total
                       << " unc=" << b1.uncollided << "); B(3mfp)=" << b3.B);

  // The never-scattered beam is attenuated by the FULL total (coherent
  // removes photons from the uncollided beam too): unc == exp(-Sigma_t x).
  const double x1 = 1.0 / sigma_woco;
  const double expected_unc1 = std::exp(-sigma_total * x1);
  const double se = expected_unc1 * b1.unc_rel_err + 1e-6;
  REQUIRE_THAT(b1.uncollided, WithinAbs(expected_unc1, 4.0 * se));

  // Scattering builds the field up above the uncollided beam, more so
  // deeper in.
  REQUIRE(b1.B > 1.0);
  REQUIRE(b3.B > 1.0);
  REQUIRE(b3.B > b1.B);

  // Loose sanity vs the committed G-P reference (lead, 1 MeV, point-iso
  // infinite medium): B(1mfp)=1.37, B(3mfp)=1.95. A wide +/-40% band
  // absorbs the geometry mismatch documented in buildup_gp.provenance.md.
  REQUIRE_THAT(b1.B, WithinAbs(1.37, 0.40 * 1.37));
  REQUIRE_THAT(b3.B, WithinAbs(1.95, 0.40 * 1.95));
}

TEST_CASE("V3 cascade re-check: buildup with the full photon cascade",
          "[transport][buildup][cascade][validation][committed]")
{
  // Phase 6 D8: rerun the G-P comparison with the cascade set. Published
  // buildup includes secondary photons, so agreement should hold or
  // improve; the kerma-mode test above stays as the Phase 4 regression.
  // At 1 MeV in lead the only cascade channel is K fluorescence (88 keV
  // X-rays, heavily self-absorbed over mfp-scale lead), so the shift is
  // expected to be small; the tolerances match the kerma-mode test's
  // documented geometry-mismatch band.
  const DataLibrary lib = photon_lib();
  const DataLibrary relax_lib =
      DataLibrary::open(std::filesystem::path(NSE_TEST_DATA_DIR) /
                        "processed" / "relaxation.bin");
  const nse::data::RelaxationData relax(relax_lib);
  Material pb = Material::from_atom_fractions("Pb", {{82, 1.0}}, 11.35);
  pb.bind(lib);
  const double E = 1.0;
  const std::uint64_t N = 30000;

  const BuildupPoint b1 = buildup(pb, E, 1.0, N, &relax);
  const BuildupPoint b3 = buildup(pb, E, 3.0, N, &relax);
  INFO("cascade lead B(1mfp)=" << b1.B << " B(3mfp)=" << b3.B);
  REQUIRE(b1.B > 1.0);
  REQUIRE(b3.B > b1.B);
  REQUIRE_THAT(b1.B, WithinAbs(1.37, 0.40 * 1.37));
  REQUIRE_THAT(b3.B, WithinAbs(1.95, 0.40 * 1.95));
}

TEST_CASE("V3: water buildup is larger than lead (less absorption)",
          "[transport][buildup][validation][committed]")
{
  // Water scatters far more than it absorbs, so its buildup at a given mfp
  // is much larger than lead's (G-P: ~2.1 vs ~1.4 at 1 mfp). One moderate
  // depth keeps this affordable despite water's long scatter chains.
  const DataLibrary lib = photon_lib();
  Material water =
      Material::from_atom_fractions("H2O", {{1, 2.0}, {8, 1.0}}, 1.0);
  water.bind(lib);
  Material pb = Material::from_atom_fractions("Pb", {{82, 1.0}}, 11.35);
  pb.bind(lib);

  const double E = 1.0;
  const std::uint64_t N = 20000;
  const double b_water = buildup(water, E, 1.0, N).B;
  const double b_lead = buildup(pb, E, 1.0, N).B;
  INFO("B(water,1mfp)=" << b_water << " B(lead,1mfp)=" << b_lead);
  REQUIRE(b_water > b_lead);
  // G-P water at 1 mfp ~ 2.08; loose +/-40% band.
  REQUIRE_THAT(b_water, WithinAbs(2.08, 0.40 * 2.08));
}

#endif // NSE_TEST_DATA_DIR
