// V1 unit-level physics for the Process seam: per-collision energy
// conservation, Compton binding suppression via S(x,Z), and ProcessManager
// partial-xs selection frequencies (chi-square). Uses the committed photon
// library.

#include "nse/data/data_library.hpp"
#include "nse/data/material.hpp"
#include "nse/physics/kinematics.hpp"
#include "nse/physics/process.hpp"
#include "nse/physics/process_manager.hpp"
#include "nse/random/rng.hpp"
#include "nse/transport/particle.hpp"
#include "nse/transport/particle_stack.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <filesystem>
#include <map>

using namespace nse::physics;
using nse::data::DataLibrary;
using nse::data::Material;
using nse::data::PhotonProcess;
using nse::random::Rng;
using nse::transport::Particle;
using nse::transport::ParticleStack;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

#ifdef NSE_TEST_DATA_DIR
namespace {
constexpr std::uint64_t kSeed = 0x5151515151515151ull;

DataLibrary photon_lib() {
    return DataLibrary::open(
        std::filesystem::path(NSE_TEST_DATA_DIR) / "processed" / "photon.bin");
}

Material bound(const char* name, Material::Composition comp, double rho,
               const DataLibrary& lib) {
    Material m = Material::from_atom_fractions(name, comp, rho);
    m.bind(lib);
    return m;
}

Particle photon(double E, nse::core::Vec3 dir = {0, 0, 1}) {
    Particle p;
    p.energy = E;
    p.direction = dir;
    return p;
}
}  // namespace

TEST_CASE("Factor tables: S and F endpoints and monotonicity",
          "[physics][process][committed]") {
    const DataLibrary lib = photon_lib();
    Material pb = bound("Pb", {{82, 1.0}}, 11.35, lib);
    // S(0,Z) = 0, saturates to Z; F(0,Z) = Z, decays to ~0.
    REQUIRE_THAT(pb.scattering_function(82, 0.0), WithinAbs(0.0, 1e-12));
    REQUIRE_THAT(pb.form_factor(82, 0.0), WithinRel(82.0, 1e-9));
    REQUIRE(pb.scattering_function(82, 1.0) > pb.scattering_function(82, 0.1));
    REQUIRE(pb.form_factor(82, 1.0) < pb.form_factor(82, 0.1));
}

TEST_CASE("Compton conserves energy and scatters the photon",
          "[physics][process][committed]") {
    const DataLibrary lib = photon_lib();
    Material water = bound("H2O", {{1, 2.0}, {8, 1.0}}, 1.0, lib);
    ComptonProcess compton;
    ParticleStack sec;
    Rng rng(kSeed, 1);

    const double E = 1.0;
    const double alpha = E / nse::core::kElectronMassMeV;
    const double e_min = E / (1.0 + 2.0 * alpha);
    for (int i = 0; i < 20000; ++i) {
        Particle p = photon(E);
        const SampleResult r = compton.sample(p, water, rng, sec);
        REQUIRE(r.survived);
        REQUIRE(sec.empty());  // kerma: no secondaries pushed
        // Exact per-collision energy balance.
        REQUIRE_THAT(r.energy_deposited + p.energy, WithinRel(E, 1e-12));
        // Scattered energy within Compton kinematic bounds.
        REQUIRE(p.energy <= E + 1e-12);
        REQUIRE(p.energy >= e_min - 1e-9);
        REQUIRE_THAT(p.direction.norm(), WithinAbs(1.0, 1e-12));
    }
}

TEST_CASE("Rayleigh redirects without depositing or losing energy",
          "[physics][process][committed]") {
    const DataLibrary lib = photon_lib();
    Material pb = bound("Pb", {{82, 1.0}}, 11.35, lib);
    RayleighProcess rayleigh;
    ParticleStack sec;
    Rng rng(kSeed, 2);

    const double E = 0.06;  // keV-scale where Rayleigh is broad and efficient
    for (int i = 0; i < 20000; ++i) {
        Particle p = photon(E);
        const SampleResult r = rayleigh.sample(p, pb, rng, sec);
        REQUIRE(r.survived);
        REQUIRE(r.energy_deposited == 0.0);
        REQUIRE(p.energy == E);  // coherent: energy unchanged exactly
        REQUIRE_THAT(p.direction.norm(), WithinAbs(1.0, 1e-12));
    }
}

TEST_CASE("Absorbing processes deposit everything and die",
          "[physics][process][committed]") {
    const DataLibrary lib = photon_lib();
    Material pb = bound("Pb", {{82, 1.0}}, 11.35, lib);
    ParticleStack sec;
    Rng rng(kSeed, 3);

    PhotoelectricProcess pe;
    PairProductionProcess pair(PhotonProcess::pair_nuclear);
    for (Process* proc : {static_cast<Process*>(&pe), static_cast<Process*>(&pair)}) {
        Particle p = photon(5.0);
        const SampleResult r = proc->sample(p, pb, rng, sec);
        REQUIRE_FALSE(r.survived);
        REQUIRE_THAT(r.energy_deposited, WithinRel(5.0, 1e-15));
        REQUIRE(p.energy == 0.0);
        REQUIRE(proc->is_absorbing());
    }
}

TEST_CASE("S(x,Z) binding suppresses forward Compton scattering",
          "[physics][process][committed]") {
    // At low energy in a high-Z material, binding removes small-angle
    // (small-x) scattering, so the *mean* scattering cosine is smaller than
    // the free Klein-Nishina mean.
    const DataLibrary lib = photon_lib();
    Material pb = bound("Pb", {{82, 1.0}}, 11.35, lib);
    ComptonProcess compton;
    ParticleStack sec;
    Rng rng(kSeed, 4);

    const double E = 0.05;  // 50 keV
    constexpr int kN = 200000;
    double mean_bound = 0.0, mean_free = 0.0;
    for (int i = 0; i < kN; ++i) {
        Particle p = photon(E, {0, 0, 1});
        compton.sample(p, pb, rng, sec);
        mean_bound += p.direction.z;  // = cos of scattering angle
        mean_free += sample_klein_nishina(E, rng);
    }
    mean_bound /= kN;
    mean_free /= kN;
    INFO("mean cos: bound=" << mean_bound << " free=" << mean_free);
    REQUIRE(mean_bound < mean_free);
}

TEST_CASE("ProcessManager sigmas split total into absorption and scatter",
          "[physics][process][committed]") {
    const DataLibrary lib = photon_lib();
    Material water = bound("H2O", {{1, 2.0}, {8, 1.0}}, 1.0, lib);
    ProcessManager pm = make_photon_processes();

    const double E = 0.1;
    const auto s = pm.sigmas(water, E);
    REQUIRE_THAT(s.absorption + s.scatter, WithinRel(s.total, 1e-12));
    // Total equals the Material's with-coherent macroscopic total.
    REQUIRE_THAT(s.total, WithinRel(water.sigma_macro_total(E), 1e-12));
    // Scatter = incoherent + coherent.
    const double scatter_expected =
        water.sigma_macro(PhotonProcess::incoherent, E) +
        water.sigma_macro(PhotonProcess::coherent, E);
    REQUIRE_THAT(s.scatter, WithinRel(scatter_expected, 1e-12));
}

TEST_CASE("ProcessManager selects processes with the right frequencies",
          "[physics][process][committed]") {
    const DataLibrary lib = photon_lib();
    Material water = bound("H2O", {{1, 2.0}, {8, 1.0}}, 1.0, lib);
    ProcessManager pm = make_photon_processes();
    Rng rng(kSeed, 6);

    const double E = 0.1;
    const auto& procs = pm.processes();
    std::map<PhotonProcess, int> counts;
    constexpr int kN = 400000;
    for (int i = 0; i < kN; ++i) {
        const Process* sel = pm.select_collision(water, E, rng);
        REQUIRE(sel != nullptr);
        ++counts[sel->kind()];
    }
    // Chi-square of selection frequencies against Sigma_i / Sigma_t.
    const double total = pm.sigmas(water, E).total;
    double chi2 = 0.0;
    int dof = 0;
    for (const auto& proc : procs) {
        const double expected = proc->macro_xs(water, E) / total * kN;
        if (expected < 1.0) continue;  // skip vanishing pair channels
        const double obs = counts[proc->kind()];
        chi2 += (obs - expected) * (obs - expected) / expected;
        ++dof;
    }
    INFO("selection chi2=" << chi2 << " dof=" << dof);
    REQUIRE(chi2 < 20.0);  // dof <= 3 here, very loose bound
}

TEST_CASE("Free path histograms to Sigma*exp(-Sigma s)",
          "[physics][process][committed]") {
    const DataLibrary lib = photon_lib();
    Material water = bound("H2O", {{1, 2.0}, {8, 1.0}}, 1.0, lib);
    const double sigma = water.sigma_macro_total(1.0);  // 1/cm at 1 MeV
    Rng rng(kSeed, 7);

    constexpr int kBins = 25;
    const double s_max = 5.0 / sigma;  // 5 mean free paths
    const double bw = s_max / kBins;
    std::array<int, kBins> hist{};
    constexpr int kN = 400000;
    int inrange = 0;
    for (int i = 0; i < kN; ++i) {
        const double s = rng.exponential_free_path(sigma);
        if (s < s_max) {
            ++hist[static_cast<std::size_t>(s / bw)];
            ++inrange;
        }
    }
    // Chi-square against the analytic bin probabilities of an exponential.
    double chi2 = 0.0;
    for (std::size_t b = 0; b < kBins; ++b) {
        const double a = b * bw, c = (b + 1) * bw;
        const double prob = std::exp(-sigma * a) - std::exp(-sigma * c);
        const double expected = prob / (1.0 - std::exp(-sigma * s_max)) * inrange;
        const double d = hist[b] - expected;
        chi2 += d * d / expected;
    }
    INFO("free-path chi2=" << chi2);
    REQUIRE(chi2 < 52.6);  // dof 24, p=0.001 critical ~51.2 (loose)
}

#endif  // NSE_TEST_DATA_DIR
