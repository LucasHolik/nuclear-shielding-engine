// Phase 7 E3/E4: the BACKSCATTER acceptance gate — THE condensed-history
// acid test (docs 7.7). A normal-incidence electron beam on a range-thick
// elemental slab; eta is the fraction of primaries that re-emerge through the
// entry face (in a range-thick slab all escape is backward, so a history that
// books any escaped energy backscattered). Compared to the committed
// published reference data/electron/backscatter_eta.txt across low-to-high Z.
//
// E4 GRADUATION (plan.txt E4): the strict |eta - ref| <= kEtaAbsTol form,
// low-Z included. E3 shipped this gate in a weakened form because pure GS
// over-predicted low-Z / high-energy backscatter (C @ 1 MeV gave ~0.17 vs
// the published 0.045). E4's data investigation traced that to the elastic
// DATA HANDLING, not the condensed-history method:
//   (1) needle-row moment cancellation (single_scatter_moments lost the
//       ~1e-5 momentum-transfer moments of the >= 10 MeV rows),
//   (2) linear moment interpolation across EEDL's sparse angular grid
//       (a 0.256 -> 10 MeV hole; log-log is the faithful policy, pinned by
//       the pipeline's analytic screened-Rutherford cross-check),
//   (3) the id 11 pdf pairs with the MT=525 large-angle xs (id 2), not the
//       MT=526 total (id 1).
// With those fixed, pure GS matches the published eta everywhere (worst
// observed |diff| 0.047 at 20k histories); the E4 mixed / class-II elastic
// mode (soft-cone GS + discrete hard elastic events) matches equally and is
// the recommended coupled-run configuration (MsConfig::mu_cut = 0.9).
//
// Tolerance (honest, physics-explained, the ESTAR pattern): the committed
// references are representative values from the classic compilations
// (Everhart / Bishop / Hunger-Kuchler / Tabata), which spread by ~0.02-0.03
// among themselves; the EEDL-driven model lands within ~0.05 of them
// (structural), and 4000 histories add ~0.016 (2 sigma) of MC noise at the
// high-Z plateau. kEtaAbsTol = 0.07 covers structural + statistical honestly
// and beats the 0.08 graduation target the E3 review set.
//
// This gate needs the id-11 elastic angular tables (the E4 regeneration of
// electron.bin); it SKIPs only if the committed binary predates them.

#include <catch2/catch_test_macros.hpp>

#include "nse/data/data_library.hpp"
#include "nse/data/electron_tables.hpp"
#include "nse/data/material.hpp"
#include "nse/geometry/slab_geometry.hpp"
#include "nse/physics/electron_process_manager.hpp"
#include "nse/random/rng.hpp"
#include "nse/transport/electron_loop.hpp"
#include "nse/transport/particle.hpp"
#include "nse/transport/particle_stack.hpp"
#include "nse/transport/transport_loop.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#ifdef NSE_TEST_DATA_DIR

using namespace nse;
using data::DataLibrary;
using data::Material;

namespace
{
struct Ref
{
  int z;
  double energy, eta;
};

std::vector<Ref> parse_backscatter(const std::filesystem::path &path)
{
  std::ifstream in(path);
  std::vector<Ref> refs;
  std::string line;
  while(std::getline(in, line))
  {
    if(line.empty() || line[0] == '#')
      continue;
    std::istringstream ss(line);
    Ref r{};
    if(ss >> r.z >> r.energy >> r.eta)
      refs.push_back(r);
  }
  return refs;
}

// Nominal elemental densities (g/cm^3); eta is density-independent (the
// diffusion is scale-invariant), so any positive value works — these keep the
// range-thick slab a sane physical size.
double nominal_density(int z)
{
  switch(z)
  {
  case 6:
    return 2.0; // graphite
  case 13:
    return 2.70; // Al
  case 29:
    return 8.96; // Cu
  case 47:
    return 10.49; // Ag
  case 79:
    return 19.3; // Au
  case 82:
    return 11.35; // Pb
  default:
    return 1.0;
  }
}

// Transport the reference beam and return eta. `mu_cut` > -1 runs the E4
// mixed mode (soft-cone GS + discrete hard elastic via the process manager);
// -1 runs pure full-sphere GS.
double measure_eta(const DataLibrary &lib, const Ref &r, double mu_cut,
                   int histories)
{
  data::MsConfig ms;
  ms.mu_cut = mu_cut;
  Material mat = Material::from_atom_fractions(
      "el" + std::to_string(r.z), {{r.z, 1.0}}, nominal_density(r.z));
  mat.bind_electron(lib, {}, nullptr, &ms);

  physics::ElectronProcessManager epm =
      physics::make_electron_processes(nullptr);
  const double range = mat.electron_csda_range(r.energy);
  geometry::SlabGeometry geo =
      geometry::SlabGeometry::stack({{&mat, 1.2 * range}});
  transport::LoopConfig cfg;
  cfg.electron_ms = true;
  transport::ElectronLoop loop(geo, cfg, {}, mu_cut > -1.0 ? &epm : nullptr);

  int back = 0;
  transport::ParticleStack stack;
  for(int k = 0; k < histories; ++k)
  {
    random::Rng rng(0xBACC5CA77E12ull, static_cast<std::uint64_t>(k));
    transport::Particle p;
    p.type = transport::ParticleType::electron;
    p.energy = r.energy;
    p.position = {0, 0, 0};
    p.direction = {1, 0, 0};
    p.history = static_cast<std::uint64_t>(k);
    stack.clear();
    const transport::StepAudit a = loop.transport(p, rng, stack);
    if(a.escaped > 0.0)
      ++back;
  }
  return static_cast<double>(back) / histories;
}

} // namespace

TEST_CASE("E4 gate: electron backscatter coefficients vs published data",
          "[electron][ms][backscatter]")
{
  const std::filesystem::path data_dir = NSE_TEST_DATA_DIR;
  const DataLibrary lib =
      DataLibrary::open(data_dir / "processed" / "electron.bin");

  const int ang_id =
      data::electron_table_id(data::ElectronTable::elastic_angular);
  const std::vector<Ref> refs =
      parse_backscatter(data_dir / "electron" / "backscatter_eta.txt");
  REQUIRE_FALSE(refs.empty());

  bool any_angular = false;
  for(const Ref &r : refs)
    if(lib.has(r.z, ang_id, data::nsdb::comp_e))
      any_angular = true;
  if(!any_angular)
    SKIP("electron.bin carries no id 11 elastic angular data — regenerate "
         "(tools/data_pipeline); backscatter gate deferred");

  constexpr double kEtaAbsTol = 0.07; // calibrated; see file header
  constexpr double kMuCut = 0.9;      // the recommended coupled-run setting
  constexpr int kHistories = 4000;

  // STRICT gate in the E4 mixed / class-II elastic mode, every reference
  // point, low-Z included — the E4 graduation.
  for(const Ref &r : refs)
  {
    if(!lib.has(r.z, ang_id, data::nsdb::comp_e))
      continue;
    const double eta = measure_eta(lib, r, kMuCut, kHistories);
    INFO("mixed mu_cut=0.9: Z=" << r.z << " E=" << r.energy << " eta=" << eta
                                << " ref=" << r.eta);
    CHECK(std::abs(eta - r.eta) <= kEtaAbsTol);
  }

  // Pure-GS A/B anchors (U6): the fixed data must carry the SAME strict
  // accuracy without the mixed split — the proof the E3 residual was data,
  // not method. Anchors span the regime the fix targeted (low-Z / high-E)
  // and the diffusive high-Z plateau.
  for(const Ref &r : refs)
  {
    const bool anchor = (r.z == 6 && r.energy == 1.0) ||
                        (r.z == 13 && r.energy == 1.0) || (r.z == 79);
    if(!anchor || !lib.has(r.z, ang_id, data::nsdb::comp_e))
      continue;
    const double eta = measure_eta(lib, r, -1.0, kHistories);
    INFO("pure GS: Z=" << r.z << " E=" << r.energy << " eta=" << eta
                       << " ref=" << r.eta);
    CHECK(std::abs(eta - r.eta) <= kEtaAbsTol);
  }
}

TEST_CASE("E4 gate: elastic transport data is monotone through the EEDL "
          "grid hole",
          "[electron][ms][backscatter]")
{
  // The Step-1 findings pinned on the committed binary: carbon's transport
  // mean free path must grow monotonically with energy through the
  // 0.256 -> 10 MeV angular-grid hole (the E3 build was non-monotone there),
  // and the CSDA-range-to-transport-mfp ratio at 1 MeV must sit near the
  // ~0.8 the independent screened-Rutherford cross-check gives (the E3 build
  // gave 2.6, the 100x-off numerics regression gave ~1e-4).
  const std::filesystem::path data_dir = NSE_TEST_DATA_DIR;
  const DataLibrary lib =
      DataLibrary::open(data_dir / "processed" / "electron.bin");
  const int ang_id =
      data::electron_table_id(data::ElectronTable::elastic_angular);
  if(!lib.has(6, ang_id, data::nsdb::comp_e))
    SKIP("electron.bin carries no id 11 elastic angular data — regenerate");

  data::MsConfig ms;
  Material c = Material::from_atom_fractions("C", {{6, 1.0}}, 2.0);
  c.bind_electron(lib, {}, nullptr, &ms);

  double prev = 0.0;
  for(double e : {0.1, 0.2, 0.3, 0.5, 1.0, 2.0, 4.0, 8.0})
  {
    const double mfp = c.electron_transport_mfp(e);
    CHECK(mfp > prev);
    prev = mfp;
  }
  const double ratio =
      c.electron_csda_range(1.0) / c.electron_transport_mfp(1.0);
  CHECK(ratio > 0.5);
  CHECK(ratio < 1.2);
}

#endif // NSE_TEST_DATA_DIR
