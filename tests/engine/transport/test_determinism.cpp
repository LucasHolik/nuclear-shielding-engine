// V5: RNG determinism + thread-count independence (plan section 7). Each
// history's result depends only on (run_seed, history_index), never on the
// order histories are processed. So a history computed in a shuffled order
// (as a future thread pool would) is bit-identical, and a reduction in index
// order is bit-identical regardless of thread count. Phase 4 runs
// single-threaded; the guarantee is structural.

#include "nse/data/data_library.hpp"
#include "nse/data/material.hpp"
#include "nse/geometry/slab_geometry.hpp"
#include "nse/physics/process_manager.hpp"
#include "nse/sim/simulation.hpp"
#include "nse/tally/surface_tally.hpp"
#include "nse/transport/source.hpp"
#include "nse/transport/transport_loop.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <numeric>
#include <random>
#include <vector>

using namespace nse;
using data::DataLibrary;
using data::Material;

#ifdef NSE_TEST_DATA_DIR
namespace {
constexpr std::uint64_t kSeed = 0xD00D5EED0BADF00Dull;

DataLibrary photon_lib() {
    return DataLibrary::open(
        std::filesystem::path(NSE_TEST_DATA_DIR) / "processed" / "photon.bin");
}

// The transmitted weight of a single history, computed in isolation from its
// index — the unit of work a thread would own.
double history_transmission(const geometry::Navigator& nav,
                            const physics::ProcessManager& pm,
                            const transport::Source& src,
                            const transport::LoopConfig& cfg,
                            std::uint64_t seed, std::uint64_t k) {
    random::Rng rng(seed, k);
    transport::Particle primary = src.emit(rng, k);
    tally::SurfaceTally t;
    transport::Tallies tallies;
    tallies.transmission = &t;
    transport::TransportLoop loop(nav, pm, cfg, tallies);
    transport::ParticleStack stack;
    stack.push(primary);
    while (!stack.empty()) {
        transport::Particle p = stack.pop();
        loop.transport(p, rng, stack);
    }
    t.commit();
    return t.transmission();
}
}  // namespace

TEST_CASE("V5: a history is bit-identical regardless of processing order",
          "[transport][determinism][committed]") {
    const DataLibrary lib = photon_lib();
    Material pb = Material::from_atom_fractions("Pb", {{82, 1.0}}, 11.35);
    pb.bind(lib);
    geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&pb, 3.0}});
    physics::ProcessManager pm = physics::make_photon_processes();
    transport::PencilBeam beam(1.0, {0, 0, 0}, {1, 0, 0});
    transport::LoopConfig cfg;
    cfg.vr.implicit_capture = true;
    cfg.vr.roulette = true;

    constexpr std::uint64_t N = 4000;
    std::vector<double> in_order(N), shuffled(N);
    for (std::uint64_t k = 0; k < N; ++k)
        in_order[k] = history_transmission(geo, pm, beam, cfg, kSeed, k);

    std::vector<std::uint64_t> order(N);
    std::iota(order.begin(), order.end(), 0);
    std::mt19937_64 shuffle_rng(12345);
    std::shuffle(order.begin(), order.end(), shuffle_rng);
    for (std::uint64_t k : order)
        shuffled[k] = history_transmission(geo, pm, beam, cfg, kSeed, k);

    // Bit-identical per history, whatever the order.
    for (std::uint64_t k = 0; k < N; ++k) REQUIRE(in_order[k] == shuffled[k]);

    // Therefore a reduction in index order is bit-identical too.
    const double sum_a = std::accumulate(in_order.begin(), in_order.end(), 0.0);
    const double sum_b = std::accumulate(shuffled.begin(), shuffled.end(), 0.0);
    REQUIRE(sum_a == sum_b);
}

TEST_CASE("V5: repeating a run reproduces results bit-for-bit",
          "[transport][determinism][committed]") {
    const DataLibrary lib = photon_lib();
    Material water = Material::from_atom_fractions("H2O", {{1, 2.0}, {8, 1.0}}, 1.0);
    water.bind(lib);
    geometry::SlabGeometry geo = geometry::SlabGeometry::stack({{&water, 8.0}});
    physics::ProcessManager pm = physics::make_photon_processes();
    transport::PencilBeam beam(1.0, {0, 0, 0}, {1, 0, 0});

    auto run_once = [&] {
        tally::SurfaceTally t;
        transport::LoopConfig cfg;
        transport::Tallies tallies;
        tallies.transmission = &t;
        sim::Simulation simn(geo, pm, beam, cfg, tallies, kSeed);
        simn.run(20000);
        return t.transmission();
    };
    REQUIRE(run_once() == run_once());
}

#endif  // NSE_TEST_DATA_DIR
