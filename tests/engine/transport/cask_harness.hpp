#pragma once

// The storage-cask acceptance harness (Phase 8 N5-D4), rewired onto the Phase 9
// scenario seam (G1-D11).
//
// What used to be here: ~110 lines of hand-wiring - a hard-coded shell table, a
// make_material() switch, per-file DataLibrary accessors, and the
// materials -> binds -> CSG -> volumes -> tallies -> source -> LoopConfig ->
// three managers -> Simulation block. All of it is gone. The cask now comes from
// ONE committed file, examples/cask.nse, which the app opens at startup and
// nse_cli runs in CI; run_cask() loads it, MUTATES the in-memory Scenario for
// its arms (coupling on/off, importances on/off, histories, seed) and compiles.
//
// What stays: CaskResult and the acceptance POST-PROCESSING - peak-bin relative
// error, integrated flux, and the flux-weighted lumped-residual fraction. Those
// are acceptance semantics, not run assembly, and they have no other home.
//
// Reading a committed text file in unit tests keeps them offline and headless,
// and means every test run exercises the scenario parser.
//
// Header-only (inline functions); Catch-free, so the standalone convergence
// driver links against nse::engine alone with its own main().

#include "nse/data/data_set.hpp"
#include "nse/data/material.hpp"
#include "nse/data/neutron_tables.hpp"
#include "nse/sim/report.hpp"
#include "nse/sim/run_setup.hpp"
#include "nse/sim/scenario.hpp"
#include "nse/sim/scenario_io.hpp"
#include "nse/tally/track_length_tally.hpp"

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <vector>

namespace nse::cask_test
{

using data::DataSet;
using data::Material;
namespace neutron = nse::data::neutron;

// The default seed for the cask harness (the V-N5c/e/f value). It is also the
// seed committed in examples/cask.nse; kept here as a named constant because
// the tests pass it explicitly.
constexpr std::uint64_t kSeed = 0x4E35CA5Bull;

// The outermost air shell, where the acceptance numbers are measured.
constexpr std::size_t kDetector = 5;

// The nuclear data, opened once for the whole test binary. Non-movable (bound
// Materials view its libraries), so it is constructed in place.
inline const DataSet &cask_data()
{
  static const DataSet data{std::filesystem::path(NSE_TEST_DATA_DIR)};
  return data;
}

// The committed reference scenario, parsed once. Callers copy and mutate it.
inline const sim::Scenario &cask_scenario()
{
  static const sim::Scenario scenario = sim::read_scenario_file(
      std::filesystem::path(NSE_EXAMPLES_DIR) / "cask.nse");
  return scenario;
}

// --- acceptance post-processing (unchanged semantics) ----------------------

// The largest-flux detector bin's relative error - a conservative proxy for
// "detector-shell flux R < 10%": the integrated flux has a SMALLER relative
// error than any single well-populated bin, so a peak-bin gate implies the
// integral's (the standard trustworthiness rule, tightened).
inline double peak_bin_rel_error(const tally::TrackLengthTally &t,
                                 std::size_t cell, std::size_t nbins,
                                 double &peak_flux_out)
{
  double best = 0.0, best_re = 1.0;
  for(std::size_t b = 0; b < nbins; ++b)
  {
    const double f = t.region_flux(cell, b);
    if(f > best)
    {
      best = f;
      best_re = t.region_relative_error(cell, b);
    }
  }
  peak_flux_out = best;
  return best_re;
}

inline double integrated_flux(const tally::TrackLengthTally &t, std::size_t cell,
                              std::size_t nbins)
{
  double s = 0.0;
  for(std::size_t b = 0; b < nbins; ++b)
    s += t.region_flux(cell, b);
  return s;
}

// The flux-weighted lumped-residual fraction over a cell (N5-D5): pure
// post-processing over the existing per-cell neutron spectrum and the channel
// roster - no new tally, no per-step counter.
//   f_res = sum_bins phi * Sigma_residual(E_mid) / sum_bins phi * Sigma_t(E_mid)
inline double residual_fraction(const Material &mat,
                                const tally::TrackLengthTally &flux_n,
                                std::size_t cell,
                                const std::vector<double> &edges)
{
  double num = 0.0, den = 0.0;
  for(std::size_t b = 0; b + 1 < edges.size(); ++b)
  {
    const double emid = std::sqrt(edges[b] * edges[b + 1]);
    if(emid < mat.neutron_e_min() || emid > mat.neutron_e_max())
      continue;
    const double phi = flux_n.region_flux(cell, b);
    if(phi <= 0.0)
      continue;
    double sig_res = 0.0;
    for(std::size_t i = 0; i < mat.neutron_nuclide_count(); ++i)
    {
      const double dens = mat.neutron_nuclide_density(i);
      for(std::size_t c = 0; c < mat.neutron_nuclide_channel_count(i); ++c)
        if(mat.neutron_channel(i, c).cls ==
           neutron::NeutronChannelClass::residual)
          sig_res += dens * mat.neutron_channel_xs(i, c, emid);
    }
    num += phi * sig_res;
    den += phi * mat.neutron_sigma_total(emid);
  }
  return den > 0.0 ? num / den : 0.0;
}

struct CaskResult
{
  double neutron_flux = 0.0, neutron_re = 0.0;
  double photon_flux = 0.0, photon_re = 0.0;
  double neutron_dose = 0.0, photon_dose = 0.0, total_dose = 0.0;
  double resin_residual_fraction = 0.0;
  double detector_deposit = 0.0;
  double seconds = 0.0;
  double energy_residual = 0.0;
};

// The scenario the arm asks for: the committed cask with `coupled`,
// `importances_on`, `histories` and `seed` overridden.
//
// "Importances off" is spelled as "every importance is 1", which the loop
// treats identically to no importance map at all (a crossing ratio of exactly 1
// takes neither the split nor the roulette branch and draws no RNG) - one
// representation, pinned by test in tests/engine/sim/test_run_setup.cpp.
inline sim::Scenario cask_arm(std::uint64_t histories, bool coupled,
                              bool importances_on, std::uint64_t seed)
{
  sim::Scenario s = cask_scenario();
  s.histories = histories;
  s.seed = seed;
  s.physics.coupling =
      coupled ? sim::CouplingMode::coupled : sim::CouplingMode::kerma;
  if(!importances_on)
    for(sim::ShellSpec &shell : s.shells)
      shell.importance = 1.0;
  return s;
}

// Run the cask once. `coupled` turns on full electron coupling (the O4 arm);
// `importances_on` toggles the VR map (the FOM A/B).
inline CaskResult run_cask(std::uint64_t histories, bool coupled,
                           bool importances_on, std::uint64_t seed)
{
  const sim::Scenario scenario =
      cask_arm(histories, coupled, importances_on, seed);
  const std::unique_ptr<sim::RunSetup> setup =
      sim::compile(scenario, cask_data());
  const sim::RunResult r =
      sim::make_simulation(*setup).run(scenario.histories);

  const std::vector<double> &nedges = scenario.tallies.neutron.edges_MeV;
  const std::vector<double> &pedges = scenario.tallies.photon.edges_MeV;
  const std::size_t nnb = nedges.size() - 1, npb = pedges.size() - 1;
  const tally::TrackLengthTally &flux_n = *setup->tallies().flux_neutron();
  const tally::TrackLengthTally &flux_p = *setup->tallies().flux_photon();

  CaskResult out;
  out.neutron_re = peak_bin_rel_error(flux_n, kDetector, nnb, out.neutron_flux);
  out.neutron_flux = integrated_flux(flux_n, kDetector, nnb);
  out.photon_re = peak_bin_rel_error(flux_p, kDetector, npb, out.photon_flux);
  out.photon_flux = integrated_flux(flux_p, kDetector, npb);

  // Folded dose at the detector shell, through the dose tables the scenario
  // NAMES (icrp74_neutron and icru95_photon) - the same fold the CLI and the
  // Results panel do, not a second copy of it.
  out.neutron_dose =
      sim::fold_cell_dose(*setup, transport::ParticleType::neutron, kDetector)
          .value;
  out.photon_dose =
      sim::fold_cell_dose(*setup, transport::ParticleType::photon, kDetector)
          .value;
  out.total_dose = out.neutron_dose + out.photon_dose;

  out.resin_residual_fraction =
      residual_fraction(setup->cell_material(3), flux_n, 3, nedges);
  out.detector_deposit = setup->tallies().deposition()->deposited(kDetector);
  out.seconds = r.seconds;
  out.energy_residual = r.energy_balance_residual();
  return out;
}

} // namespace nse::cask_test
