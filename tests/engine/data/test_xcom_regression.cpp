// Phase 2 acceptance gate — the Phase 0 XCOM validation (Python
// tools/data_pipeline/data_pipeline/validate_xcom.py) ported 1:1 to C++ and
// run THROUGH THE FULL ENGINE STACK: DataLibrary -> CrossSectionTable ->
// single-element Material. Two independently sourced datasets (EPDL2017 via
// the pipeline, NIST XCOM committed as fixed-column text) are compared at
// every XCOM grid point inside the transport window, using the engine's own
// log-log interpolation and mixture conversion.
//
// The tolerance policy is transcribed constant-for-constant from
// validate_xcom.Config (same names, same values, same physics rationale in
// its module docstring). The tie-down against a silently-diverging port is
// the committed report's counters (data/processed/xcom_validation_report.json):
// identical committed inputs + identical policy => identical counts. Any
// mismatch means this port's interpolation or policy differs from the
// audited Python gate, which is exactly what this test exists to catch.

#include <catch2/catch_test_macros.hpp>

#include "nse/data/atomic_weight.hpp"
#include "nse/data/data_library.hpp"
#include "nse/data/errors.hpp"
#include "nse/data/material.hpp"
#include "nse/data/nsdb.hpp"
#include "nse/data/photon_tables.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#ifdef NSE_TEST_DATA_DIR

using nse::data::CrossSectionTable;
using nse::data::DataLibrary;
using nse::data::EdgeSide;
using nse::data::Material;
using nse::data::PhotonProcess;

namespace {

namespace nsdb = nse::data::nsdb;

// Transport window (data_pipeline/window.py).
constexpr double kWindowLo = 1.0e-4;
constexpr double kWindowHi = 100.0;

// Pair-production thresholds, MeV (validate_xcom.py).
constexpr double kPairNuclearThreshold = 1.021998;
constexpr double kPairElectronThreshold = 2.043996;

// Tolerance policy — transcribed 1:1 from validate_xcom.Config.
struct Config {
    double base_tol = 0.01;          // the ~1% gate
    double dominance_frac = 0.01;    // compare a process only above this share
    double edge_window_rel = 0.02;   // exclusion window around either lib's edges
    double pair_widen_tol = 0.10;    // widened tolerance near pair thresholds
    double pair_widen_span = 2.0;    // widening applies for E < span * threshold
    double low_e_bound_mev = 5e-3;   // few-keV photoelectric region ...
    double low_e_tol = 0.20;         // ... and its tolerance
    double mid_e_bound_mev = 1e-2;   // 5-10 keV photoelectric region ...
    double mid_e_tol = 0.02;         // ... and its tolerance
    double incoherent_tol = 0.015;   // radiative corrections / binding treatment
    double coherent_envelope = 1.0;  // sanity bound only; outside the 1% gate
};

// Which widened-tolerance bucket a comparison fell in (or none).
enum class Widen {
    none,
    pair_threshold,
    low_energy_photoelectric,
    mid_energy_photoelectric,
    incoherent,
    coherent_envelope
};

struct Counts {
    long compared = 0, failed = 0, out_of_window = 0, near_edge = 0,
         non_dominant = 0, no_coverage_zero = 0;
};
struct Widened {
    long pair_threshold = 0, low_energy_photoelectric = 0,
         mid_energy_photoelectric = 0, incoherent = 0, coherent_envelope = 0;
};

// XCOM fixed-column layout (data/photon/element_ZZZ_S.txt): energy MeV then
// mass attenuation coefficients cm^2/g.
enum XcomCol {
    kEnergy = 0,
    kCoherent = 1,
    kIncoherent = 2,
    kPhotoelectric = 3,
    kPairNuclear = 4,
    kPairElectron = 5,
    kTotalWCoherent = 6,
    kTotalWoCoherent = 7
};

struct ProcessSpec {
    const char* name;
    PhotonProcess process;
    XcomCol column;
    std::optional<double> threshold;  // pair processes only
};

// Same order as validate_xcom.processes.
const std::array<ProcessSpec, 5> kProcesses = {{
    {"photoelectric", PhotonProcess::photoelectric, kPhotoelectric, std::nullopt},
    {"incoherent", PhotonProcess::incoherent, kIncoherent, std::nullopt},
    {"coherent", PhotonProcess::coherent, kCoherent, std::nullopt},
    {"pair_nuclear", PhotonProcess::pair_nuclear, kPairNuclear,
     kPairNuclearThreshold},
    {"pair_electron", PhotonProcess::pair_electron, kPairElectron,
     kPairElectronThreshold},
}};

// tolerance(name, energy, threshold) — the documented policy table.
std::pair<double, Widen> tolerance(const Config& c, const std::string& name,
                                   double energy,
                                   std::optional<double> threshold) {
    if (name == "coherent") return {c.coherent_envelope, Widen::coherent_envelope};
    if (name == "incoherent") return {c.incoherent_tol, Widen::incoherent};
    if (name == "photoelectric" || name == "total_wo_coherent") {
        if (energy < c.low_e_bound_mev)
            return {c.low_e_tol, Widen::low_energy_photoelectric};
        if (energy < c.mid_e_bound_mev)
            return {c.mid_e_tol, Widen::mid_energy_photoelectric};
        return {c.base_tol, Widen::none};
    }
    if (threshold && energy < c.pair_widen_span * *threshold)
        return {c.pair_widen_tol, Widen::pair_threshold};
    return {c.base_tol, Widen::none};
}

std::vector<std::array<double, 8>> parse_xcom_file(
    const std::filesystem::path& path) {
    std::ifstream in(path);
    REQUIRE(in.good());
    std::string line;
    std::vector<std::array<double, 8>> rows;
    int line_no = 0;
    while (std::getline(in, line)) {
        if (line_no++ < 2) continue;  // two header lines
        std::istringstream ss(line);
        std::array<double, 8> row{};
        int n = 0;
        double v;
        while (ss >> v) {
            if (n < 8) row[static_cast<std::size_t>(n)] = v;
            ++n;
        }
        if (n == 0) continue;  // blank line
        REQUIRE(n == 8);
        rows.push_back(row);
    }
    REQUIRE_FALSE(rows.empty());
    return rows;
}

// Edge energies (MeV) of BOTH datasets — EPDL subshell table starts and
// duplicated energies in the EPDL photoelectric grid, plus XCOM's own
// duplicated rows (validate_xcom._element_edges).
std::vector<double> element_edges(
    const DataLibrary& lib, int z,
    const std::vector<std::array<double, 8>>& rows) {
    constexpr int kSubshellBase = 100;  // data_format.md section 3
    std::vector<double> edges;
    for (int table_id : lib.tables(z)) {
        if (table_id >= kSubshellBase)
            edges.push_back(lib.f64(z, table_id, nsdb::comp_e).front());
    }
    const auto pe = lib.f64(z, 1, nsdb::comp_e);
    for (std::size_t i = 0; i + 1 < pe.size(); ++i)
        if (pe[i] == pe[i + 1]) edges.push_back(pe[i]);
    for (std::size_t i = 0; i + 1 < rows.size(); ++i)
        if (rows[i][kEnergy] == rows[i + 1][kEnergy])
            edges.push_back(rows[i][kEnergy]);
    return edges;
}

}  // namespace

TEST_CASE("XCOM regression reproduces the Phase 0 gate", "[xcom][committed]") {
    const std::filesystem::path data_dir(NSE_TEST_DATA_DIR);
    const DataLibrary lib =
        DataLibrary::open(data_dir / "processed" / "photon.bin");

    // Collect XCOM files keyed by Z (element_ZZZ_S.txt).
    std::map<int, std::filesystem::path> files;
    for (const auto& entry :
         std::filesystem::directory_iterator(data_dir / "photon")) {
        const std::string stem = entry.path().stem().string();
        if (stem.rfind("element_", 0) != 0) continue;
        const auto first = stem.find('_');
        const auto second = stem.find('_', first + 1);
        const int z = std::stoi(stem.substr(first + 1, second - first - 1));
        files[z] = entry.path();
    }
    REQUIRE(files.size() == 100);

    const Config c;
    Counts counts;
    Widened widened;

    for (const auto& [z, path] : files) {
        // Single-element material — the value stack under test. The
        // barns -> cm^2/g conversion (N_A/A, 1 barn = 1e-24 cm^2) happens
        // inside Material::mu_rho, bit-identical to validate's to_cm2g.
        Material mat = Material::from_atom_fractions(
            "Z" + std::to_string(z), {{z, 1.0}}, 1.0);
        mat.bind(lib);

        // Coverage extents per process, to reproduce validate's
        // sigma-is-None branch (enum value == NSDB table id).
        std::array<std::pair<double, double>, 5> extent;  // (e_min, e_max)
        for (std::size_t i = 0; i < kProcesses.size(); ++i) {
            const int table_id = static_cast<int>(kProcesses[i].process);
            const auto grid = lib.f64(z, table_id, nsdb::comp_e);
            extent[i] = {grid.front(), grid.back()};
        }

        const auto rows = parse_xcom_file(path);
        const std::vector<double> edges = element_edges(lib, z, rows);
        std::map<double, int> seen;

        // consider() — records one comparison and its verdict.
        auto consider = [&](double xcom_val, double pipe_val, double tol,
                            Widen category) {
            counts.compared += 1;
            switch (category) {
                case Widen::pair_threshold: widened.pair_threshold++; break;
                case Widen::low_energy_photoelectric:
                    widened.low_energy_photoelectric++; break;
                case Widen::mid_energy_photoelectric:
                    widened.mid_energy_photoelectric++; break;
                case Widen::incoherent: widened.incoherent++; break;
                case Widen::coherent_envelope: widened.coherent_envelope++; break;
                case Widen::none: break;
            }
            const double rel = pipe_val / xcom_val - 1.0;
            if (std::abs(rel) > tol) counts.failed++;
        };

        for (const auto& row : rows) {
            const double energy = row[kEnergy];
            const EdgeSide side =
                seen[energy] ? EdgeSide::above : EdgeSide::below;
            seen[energy] += 1;

            if (!(kWindowLo <= energy && energy <= kWindowHi)) {
                counts.out_of_window++;
                continue;
            }
            if (!edges.empty()) {
                double closest = std::abs(energy / edges[0] - 1.0);
                for (double edge : edges)
                    closest = std::min(closest, std::abs(energy / edge - 1.0));
                if (closest <= c.edge_window_rel) {
                    counts.near_edge++;
                    continue;
                }
            }

            // Pipeline mu/rho per process (cm^2/g), through Material; the
            // coverage flag reproduces validate's sigma-is-None branch.
            std::array<double, 5> pipe{};
            std::array<bool, 5> covered{};
            for (std::size_t i = 0; i < kProcesses.size(); ++i) {
                covered[i] =
                    energy >= extent[i].first && energy <= extent[i].second;
                pipe[i] = mat.mu_rho(kProcesses[i].process, energy, side);
            }

            const double total_w_coherent = row[kTotalWCoherent];
            for (std::size_t i = 0; i < kProcesses.size(); ++i) {
                const ProcessSpec& p = kProcesses[i];
                const double xcom_val = row[p.column];
                if (xcom_val == 0.0 && pipe[i] == 0.0) continue;
                if (xcom_val < c.dominance_frac * total_w_coherent) {
                    counts.non_dominant++;
                    continue;
                }
                if (xcom_val > 0.0 && !covered[i]) {
                    // Dominant but no table coverage — only legitimate right
                    // at a threshold.
                    counts.no_coverage_zero++;
                    consider(xcom_val, 0.0, c.base_tol, Widen::none);
                    continue;
                }
                const auto [tol, category] =
                    tolerance(c, p.name, energy, p.threshold);
                consider(xcom_val, pipe[i], tol, category);
            }

            // total-without-coherent, through Material's total path.
            const double total_pipe =
                mat.mu_rho_total_without_coherent(energy, side);
            const auto [tol, category] =
                tolerance(c, "total_wo_coherent", energy, std::nullopt);
            consider(row[kTotalWoCoherent], total_pipe, tol, category);
        }
    }

    // Tie-down: reproduce data/processed/xcom_validation_report.json exactly.
    // (Regenerate with `python -m data_pipeline validate`.)
    CHECK(counts.compared == 19607);
    CHECK(counts.out_of_window == 2400);
    CHECK(counts.near_edge == 1272);
    CHECK(counts.non_dominant == 8941);
    CHECK(counts.no_coverage_zero == 0);
    CHECK(widened.pair_threshold == 159);
    CHECK(widened.low_energy_photoelectric == 1226);
    CHECK(widened.mid_energy_photoelectric == 632);
    CHECK(widened.incoherent == 4417);
    CHECK(widened.coherent_envelope == 2133);
    // The gate itself: not one comparison outside its tolerance.
    REQUIRE(counts.failed == 0);
}

#endif  // NSE_TEST_DATA_DIR
