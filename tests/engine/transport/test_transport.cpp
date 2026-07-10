// V2 analytic transport limit + V4 energy audit (plan Step 5). With every
// collision made terminal and coherent excluded, the Monte Carlo transmission
// must equal the Phase 3 Beer-Lambert exp(-mu x) within statistics, tying
// Phase 4 back to Phase 3. Uses the committed photon library.

#include "nse/data/data_library.hpp"
#include "nse/data/material.hpp"
#include "nse/geometry/slab_geometry.hpp"
#include "nse/physics/process_manager.hpp"
#include "nse/random/rng.hpp"
#include "nse/sim/simulation.hpp"
#include "nse/tally/energy_deposition_tally.hpp"
#include "nse/tally/surface_tally.hpp"
#include "nse/transport/particle.hpp"
#include "nse/transport/particle_stack.hpp"
#include "nse/transport/source.hpp"
#include "nse/transport/transport_loop.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <filesystem>

using namespace nse;
using data::DataLibrary;
using data::Material;
using Catch::Matchers::WithinAbs;

#ifdef NSE_TEST_DATA_DIR
namespace {
constexpr std::uint64_t kSeed = 0xBEEF00D5EED1234ull;

DataLibrary photon_lib() {
    return DataLibrary::open(
        std::filesystem::path(NSE_TEST_DATA_DIR) / "processed" / "photon.bin");
}

// Beer-Lambert transmission through thickness x using the without-coherent
// total (the Phase 3 baseline Sigma_t the terminal-collision MC reproduces).
double beer_lambert(const Material& mat, double energy, double x_cm) {
    return std::exp(-mat.sigma_macro_total_without_coherent(energy) * x_cm);
}
}  // namespace

TEST_CASE("V2: terminal-collision MC reproduces Beer-Lambert",
          "[transport][validation][committed]") {
    const DataLibrary lib = photon_lib();

    struct Case {
        const char* name;
        Material::Composition comp;
        double rho, energy, thickness;
    };
    const Case cases[] = {
        {"water", {{1, 2.0}, {8, 1.0}}, 1.0, 1.0, 20.0},
        {"water", {{1, 2.0}, {8, 1.0}}, 1.0, 0.1, 5.0},
        {"lead", {{82, 1.0}}, 11.35, 1.0, 2.0},
        {"aluminium", {{13, 1.0}}, 2.70, 0.5, 6.0},
    };

    for (const Case& c : cases) {
        Material mat = Material::from_atom_fractions(c.name, c.comp, c.rho);
        mat.bind(lib);
        geometry::SlabGeometry geo =
            geometry::SlabGeometry::stack({{&mat, c.thickness}});
        physics::ProcessManager pm =
            physics::make_photon_processes_without_coherent();

        transport::PencilBeam beam(c.energy, {0, 0, 0}, {1, 0, 0});
        tally::SurfaceTally transmission;
        transport::LoopConfig cfg;
        cfg.terminal_collisions = true;
        transport::Tallies tallies;
        tallies.transmission = &transmission;

        sim::Simulation simn(geo, pm, beam, cfg, tallies, kSeed);
        const std::uint64_t N = 400000;
        simn.run(N);

        const double expected = beer_lambert(mat, c.energy, c.thickness);
        const double got = transmission.transmission();
        // Bernoulli standard error; require agreement within 4 sigma.
        const double se = std::sqrt(expected * (1.0 - expected) / N);
        INFO(c.name << " E=" << c.energy << " x=" << c.thickness
                    << " expected=" << expected << " got=" << got
                    << " se=" << se);
        REQUIRE_THAT(got, WithinAbs(expected, 4.0 * se + 1e-6));
    }
}

TEST_CASE("V2: half-value layer transmits exactly one half",
          "[transport][validation][committed]") {
    const DataLibrary lib = photon_lib();
    Material pb = Material::from_atom_fractions("Pb", {{82, 1.0}}, 11.35);
    pb.bind(lib);
    const double E = 1.0;
    const double mu = pb.sigma_macro_total_without_coherent(E);
    const double hvl = std::log(2.0) / mu;  // Phase 3 half-value layer

    geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&pb, hvl}});
    physics::ProcessManager pm = physics::make_photon_processes_without_coherent();
    transport::PencilBeam beam(E, {0, 0, 0}, {1, 0, 0});
    tally::SurfaceTally transmission;
    transport::LoopConfig cfg;
    cfg.terminal_collisions = true;
    transport::Tallies tallies;
    tallies.transmission = &transmission;

    sim::Simulation simn(geo, pm, beam, cfg, tallies, kSeed);
    const std::uint64_t N = 400000;
    simn.run(N);

    const double se = std::sqrt(0.25 / N);
    REQUIRE_THAT(transmission.transmission(), WithinAbs(0.5, 4.0 * se));
}

TEST_CASE("V4: analog transport conserves energy exactly per history",
          "[transport][validation][committed]") {
    const DataLibrary lib = photon_lib();
    Material water = Material::from_atom_fractions("H2O", {{1, 2.0}, {8, 1.0}}, 1.0);
    water.bind(lib);
    geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&water, 15.0}});
    physics::ProcessManager pm = physics::make_photon_processes();

    transport::PencilBeam beam(1.0, {0, 0, 0}, {1, 0, 0});
    transport::LoopConfig cfg;  // analog: no VR, physical collisions
    transport::Tallies tallies;
    sim::Simulation simn(geo, pm, beam, cfg, tallies, kSeed);

    // The Debug assertion inside run() checks the strict balance every
    // history; the ensemble residual must also be ~0.
    const sim::RunResult r = simn.run(50000);
    REQUIRE_THAT(r.mean_source_energy, WithinAbs(1.0, 1e-12));
    REQUIRE_THAT(r.energy_balance_residual(), WithinAbs(0.0, 1e-9));
    REQUIRE(r.mean_deposited_energy > 0.0);  // some scattering deposits energy
    REQUIRE(r.mean_escaped_energy > 0.0);    // some photons leave
}

TEST_CASE("A photon on the outer boundary heading out escapes without collision",
          "[transport][geometry][committed]") {
    // Regression: a primary born on the front face (x=0) heading straight back
    // out (-x) sits on the outermost boundary, where the Navigator reports
    // distance_to_boundary == +inf. It must leave immediately — not be dragged
    // into a spurious collision inside the slab at a point already outside the
    // geometry. Lead is a strong absorber, so the pre-fix collision would have
    // deposited energy the audit still balanced but never should have existed.
    const DataLibrary lib = photon_lib();
    Material pb = Material::from_atom_fractions("Pb", {{82, 1.0}}, 11.35);
    pb.bind(lib);
    geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&pb, 2.0}});
    physics::ProcessManager pm = physics::make_photon_processes();

    tally::SurfaceTally transmission;
    tally::EnergyDepositionTally dep(static_cast<std::size_t>(geo.num_cells()));
    transport::LoopConfig cfg;  // analog
    transport::Tallies tallies;
    tallies.transmission = &transmission;
    tallies.deposition = &dep;
    transport::TransportLoop loop(geo, pm, cfg, tallies);

    random::Rng rng(kSeed, 0);
    transport::ParticleStack stack;
    transport::Particle p;
    p.energy = 1.0;
    p.weight = 1.0;
    p.position = {0.0, 0.0, 0.0};
    p.direction = {-1.0, 0.0, 0.0};

    const transport::StepAudit a = loop.transport(p, rng, stack);
    // All the energy leaves; nothing is deposited; a backward exit is not a
    // (forward) transmission.
    REQUIRE_THAT(a.escaped, WithinAbs(1.0, 1e-12));
    REQUIRE_THAT(a.deposited, WithinAbs(0.0, 1e-12));
    transmission.commit();
    REQUIRE_THAT(transmission.transmission(), WithinAbs(0.0, 1e-12));
    dep.commit();
    REQUIRE_THAT(dep.deposited(0), WithinAbs(0.0, 1e-12));
}

TEST_CASE("An isotropic source on the front face still enters and transmits",
          "[transport][geometry][committed]") {
    // Companion to the escape fix: with the source ON the front face, the
    // forward hemisphere must still transport into the slab (some transmit),
    // and energy must balance exactly per history (the Debug audit runs here).
    // Before the fix the backward hemisphere collided outside the geometry.
    const DataLibrary lib = photon_lib();
    Material water = Material::from_atom_fractions("H2O", {{1, 2.0}, {8, 1.0}}, 1.0);
    water.bind(lib);
    geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&water, 5.0}});
    physics::ProcessManager pm = physics::make_photon_processes();

    transport::PointIsotropic src(1.0, {0.0, 0.0, 0.0});  // on the front face
    tally::SurfaceTally transmission;
    transport::LoopConfig cfg;  // analog
    transport::Tallies tallies;
    tallies.transmission = &transmission;
    sim::Simulation simn(geo, pm, src, cfg, tallies, kSeed);
    const sim::RunResult r = simn.run(20000);

    REQUIRE_THAT(r.mean_source_energy, WithinAbs(1.0, 1e-12));
    REQUIRE_THAT(r.energy_balance_residual(), WithinAbs(0.0, 1e-9));
    // The forward hemisphere reaches the far face: transmission is positive but
    // well under a half (the backward hemisphere leaves immediately).
    REQUIRE(transmission.transmission() > 0.0);
    REQUIRE(transmission.transmission() < 0.5);
}

#endif  // NSE_TEST_DATA_DIR
