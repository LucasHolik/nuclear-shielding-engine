#pragma once

// The storage-cask acceptance harness (Phase 8 N5-D4), engine-side and shared.
// Extracted verbatim from test_neutron_n5.cpp so BOTH the V-N5c CI regression
// (a bounded smoke) and the standalone convergence driver
// (tests/standalone/cask_convergence.cpp - the compute-provisioned R < 10% run
// the plan defers out of CI) build the cask from ONE definition. The dimensions
// still live once, pinned by comment to the app preset (storage_cask.cpp); no
// app dependency (engine tests never link GUI code).
//
// Header-only (inline functions); Catch-free, so the standalone driver links
// against nse::engine alone with its own main().

#include "../tally/flux_to_dose_fixture.hpp"
#include "../tally/flux_to_dose_neutron_fixture.hpp"

#include "nse/data/data_library.hpp"
#include "nse/data/material.hpp"
#include "nse/data/neutron_data.hpp"
#include "nse/data/neutron_tables.hpp"
#include "nse/data/relaxation_data.hpp"
#include "nse/geometry/csg.hpp"
#include "nse/geometry/csg_navigator.hpp"
#include "nse/physics/electron_process_manager.hpp"
#include "nse/physics/neutron_process_manager.hpp"
#include "nse/physics/process_manager.hpp"
#include "nse/sim/simulation.hpp"
#include "nse/tally/dose.hpp"
#include "nse/tally/energy_deposition_tally.hpp"
#include "nse/tally/track_length_tally.hpp"
#include "nse/transport/source.hpp"

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <numbers>
#include <stdexcept>
#include <string>
#include <vector>

namespace nse::cask_test
{

using data::DataLibrary;
using data::Material;
using data::NeutronBindOptions;
using data::NeutronData;
using data::NeutronThermalData;
using data::RelaxationData;
using geometry::Axis;
using geometry::CsgGeometryBuilder;
using geometry::CsgNavigator;
using geometry::Shape;
using transport::ParticleType;
namespace neutron = nse::data::neutron;

// The default seed for the cask harness (the V-N5c/e/f value).
constexpr std::uint64_t kSeed = 0x4E35CA5Bull;

inline DataLibrary open_processed(const char *name)
{
  return DataLibrary::open(std::filesystem::path(NSE_TEST_DATA_DIR) /
                           "processed" / name);
}
inline const NeutronData &neutron_data()
{
  static const DataLibrary lib = open_processed("neutron.bin");
  static const NeutronData data(lib);
  return data;
}
inline const NeutronThermalData &thermal_data()
{
  static const DataLibrary lib = open_processed("neutron_thermal.bin");
  static const NeutronThermalData data(lib);
  return data;
}
inline const DataLibrary &photon_lib()
{
  static const DataLibrary lib = open_processed("photon.bin");
  return lib;
}
inline const RelaxationData &relaxation_data()
{
  static const DataLibrary lib = open_processed("relaxation.bin");
  static const RelaxationData data(lib);
  return data;
}
inline const DataLibrary &electron_lib()
{
  static const DataLibrary lib = open_processed("electron.bin");
  return lib;
}

// --- The cask acceptance harness (N5-D4) ----------------------------------
// The SAME nested-cylinder layout, materials, and importances as the app's
// make_storage_cask (app/src/model/storage_cask.cpp) - engine tests do not
// depend on app code, so the dimensions live once here with a comment pinning
// them to the preset. Six shells; each cell is cylinder_i minus cylinder_{i-1}.
struct CaskShell
{
  const char *material;
  double r, hh, importance;
};
// Pinned to storage_cask.cpp: air cavity 40/90, steel liner 45/95, lead 55/105,
// borated resin 70/120, steel outer 73/123, air detector shell 100/150 cm;
// importances 1,1,2,4,8,16.
constexpr CaskShell kCask[] = {
    {"air", 40.0, 90.0, 1.0},   {"steel", 45.0, 95.0, 1.0},
    {"lead", 55.0, 105.0, 2.0}, {"resin", 70.0, 120.0, 4.0},
    {"steel", 73.0, 123.0, 8.0}, {"air", 100.0, 150.0, 16.0},
};
constexpr std::size_t kDetector = 5; // the outermost air (detector) shell

inline Material make_material(const char *name)
{
  // Air is the NIST dry-air mixture (G1-D3): the single merged composition
  // under that name across the project. The pre-merge harness form was
  // atom {N 0.79, O 0.21} at the same density - a convenience approximation
  // that left two different mixtures alive under one name.
  if(std::string(name) == "air")
    return Material::from_weight_fractions(
        "Air", {{7, 0.755}, {8, 0.232}, {18, 0.013}}, 1.205e-3);
  if(std::string(name) == "steel")
    return Material::from_weight_fractions("Steel", {{6, 0.01}, {26, 0.99}},
                                           7.85);
  if(std::string(name) == "lead")
    return Material::from_atom_fractions("Lead", {{82, 1.0}}, 11.35);
  if(std::string(name) == "resin")
    return Material::from_weight_fractions(
        "Borated resin", {{1, 0.1365}, {5, 0.05}, {6, 0.8135}}, 0.95);
  throw std::logic_error("unknown cask material");
}

// Neutron flux spectrum edges: the whole transported window, inside the ICRP-74
// table coverage (1e-9..201 MeV) and the 20 MeV Watt/library ceiling.
inline std::vector<double> neutron_edges()
{
  std::vector<double> e;
  const double lo = 1.0e-8, hi = 2.0e1;
  const int n = 20;
  for(int i = 0; i <= n; ++i)
    e.push_back(lo * std::pow(hi / lo, double(i) / n));
  return e;
}
// Secondary-photon spectrum edges, inside the photon table coverage (1e-2..50).
inline std::vector<double> photon_edges()
{
  std::vector<double> e;
  const double lo = 1.0e-2, hi = 1.0e1;
  const int n = 14;
  for(int i = 0; i <= n; ++i)
    e.push_back(lo * std::pow(hi / lo, double(i) / n));
  return e;
}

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

// Run the cask once. `coupled` turns on full electron coupling (the O4 arm);
// `importances_on` toggles the VR map (the FOM A/B). Materials are triple-bound
// (photon everywhere, neutron everywhere, electron on the coupled arm).
inline CaskResult run_cask(std::uint64_t histories, bool coupled,
                           bool importances_on, std::uint64_t seed)
{
  const std::vector<double> nedges = neutron_edges();
  const std::vector<double> pedges = photon_edges();
  const std::size_t nnb = nedges.size() - 1, npb = pedges.size() - 1;

  // Materials, one per shell (rebuilt per run so the bindings are fresh).
  std::vector<Material> mats;
  mats.reserve(std::size(kCask));
  for(const CaskShell &s : kCask)
    mats.push_back(make_material(s.material));
  for(Material &m : mats)
  {
    m.bind(photon_lib());
    NeutronBindOptions bopts;
    if(m.name() == "Borated resin")
    {
      bopts.thermal_law = neutron::ThermalLaw::h_in_ch2;
      bopts.thermal = &thermal_data();
    }
    m.bind_neutron(neutron_data(), bopts);
    if(coupled)
      m.bind_electron(electron_lib(), data::ElectronThresholds{0.05, 0.05},
                      &relaxation_data());
  }

  // Geometry + per-cell volumes + importances.
  CsgGeometryBuilder b;
  geometry::ShapeHandle previous;
  std::vector<double> volumes, importances;
  double v_prev = 0.0;
  const double pi = std::numbers::pi;
  for(std::size_t i = 0; i < std::size(kCask); ++i)
  {
    auto cyl = Shape::cylinder(Axis::z, {0, 0, 0}, kCask[i].r, kCask[i].hh);
    b.add_cell(previous ? Shape::difference_of(cyl, previous) : cyl, &mats[i]);
    previous = std::move(cyl);
    const double v = pi * kCask[i].r * kCask[i].r * 2.0 * kCask[i].hh;
    volumes.push_back(v - v_prev);
    v_prev = v;
    importances.push_back(kCask[i].importance);
  }
  const CsgNavigator nav(b.compile());

  tally::TrackLengthTally flux_n(volumes, nedges);
  tally::TrackLengthTally flux_p(volumes, pedges);
  tally::EnergyDepositionTally dep(volumes.size());
  transport::Tallies tallies;
  tallies.flux_neutron = &flux_n;
  tallies.flux_photon = &flux_p;
  tallies.deposition = &dep;

  // Cf-252 Watt source, isotropic, in the cavity centre.
  transport::PointIsotropic inner(1.0, {0, 0, 0}, ParticleType::neutron);
  transport::WattSpectrumSource src(inner, transport::kCf252WattA,
                                    transport::kCf252WattB, 20.0);

  transport::LoopConfig cfg;
  cfg.vr.implicit_capture = true;
  cfg.vr.roulette = true;
  cfg.vr.roulette_weight = 1e-3;
  cfg.vr.roulette_survival = 0.5;
  if(importances_on)
    cfg.vr.importances = importances;
  if(coupled)
  {
    cfg.electron_w_cut = 0.05;
    cfg.electron_k_cut = 0.05;
  }

  physics::NeutronProcessManager npm = physics::make_neutron_processes();
  physics::ProcessManager pm =
      physics::make_photon_processes(&relaxation_data(), 1e-3, coupled);
  physics::ElectronProcessManager epm =
      physics::make_electron_processes(&relaxation_data());

  const sim::RunResult r =
      sim::Simulation(nav, pm, src, cfg, tallies, seed,
                      coupled ? &epm : nullptr, &npm)
          .run(histories);

  CaskResult out;
  out.neutron_re = peak_bin_rel_error(flux_n, kDetector, nnb, out.neutron_flux);
  out.neutron_flux = integrated_flux(flux_n, kDetector, nnb);
  out.photon_re = peak_bin_rel_error(flux_p, kDetector, npb, out.photon_flux);
  out.photon_flux = integrated_flux(flux_p, kDetector, npb);

  // Folded dose at the detector shell: neutron spectrum with the ICRP-74
  // table, secondary-photon spectrum with the committed photon table.
  const tally::FluxToDoseTable ntab = nse::test::ambient_dose_table_neutron();
  const tally::FluxToDoseTable ptab = nse::test::ambient_dose_table();
  std::vector<double> nflux(nnb), pflux(npb);
  for(std::size_t bb = 0; bb < nnb; ++bb)
    nflux[bb] = flux_n.region_flux(kDetector, bb);
  for(std::size_t bb = 0; bb < npb; ++bb)
    pflux[bb] = flux_p.region_flux(kDetector, bb);
  out.neutron_dose = tally::fold_flux_to_dose(nedges, nflux, ntab);
  out.photon_dose = tally::fold_flux_to_dose(pedges, pflux, ptab);
  out.total_dose = out.neutron_dose + out.photon_dose;

  out.resin_residual_fraction = residual_fraction(mats[3], flux_n, 3, nedges);
  out.detector_deposit = dep.deposited(kDetector);
  out.seconds = r.seconds;
  out.energy_residual = r.energy_balance_residual();
  return out;
}

} // namespace nse::cask_test
