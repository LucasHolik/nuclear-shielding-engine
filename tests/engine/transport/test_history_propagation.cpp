// Phase 9 G4a T1 (G4-D2, G4-O1): `Particle::history` reaches every secondary.
//
// WHY THIS FILE EXISTS AT ALL, AND WHY IT IS THE FIRST COMMIT OF THE STAGE.
// `Particle::history` (particle.hpp) has been written since Phase 4 - by all
// three sources, and thereafter by every push site, which copy-constructs the
// secondary from its parent - and READ by nothing. A grep over engine/ finds
// writes and no reads. A field nothing reads is a field nothing has ever
// checked: it has never been wrong in a way any test could notice.
//
// G4's track recorder is its first consumer, and it files a track under
// `p.history`. A push site that BUILT a secondary rather than copying one
// would silently file its tracks under history 0, and the picture would be
// wrong in a way no total could catch - every energy book still closes, every
// tally still balances, and the polyline is simply attributed to the wrong
// history. So the propagation is pinned BEFORE anything reads it, in its own
// commit, over every push site the engine has.
//
// THE SITE COUNT IS PART OF THE CHECK. A pin over fifteen of seventeen sites
// reads exactly like a pin over seventeen, so the table below is asserted
// against the census G4-D2 states: eight in physics/process.cpp, five in
// physics/electron_process.cpp, one in physics/neutron_process.cpp
// (push_photon, which serves the capture and inelastic gammas), the two
// end-of-path annihilation photons in transport/electron_loop.cpp and the
// geometry-split copy in transport/flight_loop.hpp. Seventeen in all.
//
// WHAT IT CANNOT PIN (G4-O1, and the reason that risk is written down rather
// than closed): a push site added LATER that constructs a secondary from
// scratch instead of copying the parent. If a stage adds one, it adds a row
// here too - and the count assertion is what makes forgetting it visible.

#include "nse/core/constants.hpp"
#include "nse/data/data_library.hpp"
#include "nse/data/electron_tables.hpp"
#include "nse/data/material.hpp"
#include "nse/data/neutron_data.hpp"
#include "nse/data/relaxation_data.hpp"
#include "nse/geometry/csg.hpp"
#include "nse/geometry/csg_navigator.hpp"
#include "nse/geometry/slab_geometry.hpp"
#include "nse/physics/electron_process.hpp"
#include "nse/physics/neutron_process.hpp"
#include "nse/physics/process.hpp"
#include "nse/physics/process_manager.hpp"
#include "nse/random/rng.hpp"
#include "nse/transport/electron_loop.hpp"
#include "nse/transport/particle.hpp"
#include "nse/transport/particle_stack.hpp"
#include "nse/transport/transport_loop.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

using namespace nse;
using data::DataLibrary;
using data::ElectronThresholds;
using data::Material;
using data::NeutronData;
using data::RelaxationData;
using geometry::CsgGeometryBuilder;
using geometry::CsgNavigator;
using geometry::Shape;
using transport::Particle;
using transport::ParticleStack;
using transport::ParticleType;

#ifdef NSE_TEST_DATA_DIR
namespace
{

constexpr std::uint64_t kSeed = 0x4111C0DEull;
// Deliberately not 0 and not 1: a site that dropped the field entirely would
// hand back a default-constructed 0, and a site that carried a parent index
// from somewhere else would not land on this.
constexpr std::uint64_t kHistory = 0x00C0FFEE12345678ull;
constexpr double kCut = 1e-3;  // energy cutoff / cascade production cutoff
constexpr double kWcut = 0.01; // delta-ray production threshold
constexpr double kKcut = 0.01; // bremsstrahlung production threshold

DataLibrary open_processed(const char *name)
{
  return DataLibrary::open(std::filesystem::path(NSE_TEST_DATA_DIR) /
                           "processed" / name);
}

std::vector<Particle> drain(ParticleStack &s)
{
  std::vector<Particle> out;
  while(!s.empty())
    out.push_back(s.pop());
  return out;
}

std::vector<Particle> only(std::vector<Particle> v, ParticleType type)
{
  std::vector<Particle> out;
  for(const Particle &p : v)
    if(p.type == type)
      out.push_back(p);
  return out;
}

// The one secondary at index `i` of what a site produced, or nothing when the
// site did not fire this draw. Used where two pushes sit side by side in one
// function (the two annihilation photons, the pair's lepton and anti-lepton)
// and only the ORDER tells them apart. The stack is LIFO and drain() pops it,
// so index 0 is the LAST push and index 1 the first - which is why the rows
// below are named for the order they are POPPED in rather than for the order
// the two lines appear in the source.
std::vector<Particle> at(const std::vector<Particle> &v, std::size_t i)
{
  return i < v.size() ? std::vector<Particle>{v[i]} : std::vector<Particle>{};
}

// Draw until the site fires. Several of these sites are conditional on a
// sampled channel or on a cascade emitting above the production cutoff, so a
// single draw is not a test of anything; each attempt gets its own RNG
// SUBSTREAM so the retry is deterministic and reproducible rather than a
// continuation of one stream.
std::vector<Particle>
until_pushed(const std::function<std::vector<Particle>(random::Rng &)> &fire)
{
  for(std::uint64_t sub = 1; sub <= 4000; ++sub)
  {
    random::Rng rng(kSeed, sub);
    std::vector<Particle> out = fire(rng);
    if(!out.empty())
      return out;
  }
  return {};
}

// A parent of the given species at `energy`, carrying kHistory - the field
// every site under test is supposed to hand on untouched.
Particle parent(ParticleType type, double energy)
{
  Particle p;
  p.type = type;
  p.energy = energy;
  p.direction = {1, 0, 0};
  // Not the default. It is not ASSERTED - the geometry-split copy legitimately
  // halves its copy's weight - but it keeps the parent distinctive throughout;
  // `history` is the whole pin.
  p.weight = 0.75;
  p.history = kHistory;
  return p;
}

// One push site: where it is, and how to make it fire. `produce` returns the
// particles THAT SITE pushed (filtered by species or by position, where a
// function holds more than one site) - empty means it never fired, which is a
// failed test rather than a pass, because a site nothing reached is a site
// nothing pinned.
struct Site
{
  const char *file;
  const char *what;
  std::function<std::vector<Particle>()> produce;
};

// Material-local (nuclide, channel) of the first channel of nuclide `za` with
// the given MT.
struct ChannelRef
{
  std::size_t nuclide, channel;
};
ChannelRef find_channel(const Material &m, std::uint64_t za, int mt)
{
  for(std::size_t i = 0; i < m.neutron_nuclide_count(); ++i)
  {
    if(m.neutron_nuclide_za(i) != za)
      continue;
    for(std::size_t c = 0; c < m.neutron_nuclide_channel_count(i); ++c)
      if(m.neutron_channel(i, c).mt == mt)
        return {i, c};
  }
  throw std::runtime_error("no such (za, mt) channel");
}

// Effectively transparent (mfp ~ 1e13 cm): nothing collides inside a cm-scale
// geometry, so the importance crossing is the only event and the split copy is
// the only secondary. The same fixture test_importance_splitting.cpp uses, for
// the same reason.
Material near_vacuum()
{
  return Material::from_atom_fractions("thin H", {{1, 1.0}}, 1e-12);
}

CsgNavigator two_boxes(const Material &m)
{
  CsgGeometryBuilder b;
  b.add_cell(Shape::box({0, -50, -50}, {1, 50, 50}), &m);
  b.add_cell(Shape::box({1, -50, -50}, {2, 50, 50}), &m);
  return CsgNavigator(b.compile());
}

} // namespace

TEST_CASE("G4 T1 - every push site hands the secondary its parent's history",
          "[transport][history][committed]")
{
  const DataLibrary photon_lib = open_processed("photon.bin");
  const DataLibrary relax_lib = open_processed("relaxation.bin");
  const DataLibrary electron_lib = open_processed("electron.bin");
  const DataLibrary neutron_lib = open_processed("neutron.bin");
  const RelaxationData relax(relax_lib);
  const NeutronData neutron_data(neutron_lib);

  // Lead: high-Z, so the photoelectric cascade and the electron-impact vacancy
  // both emit fluorescence well above the production cutoff.
  Material pb = Material::from_atom_fractions("Pb", {{82, 1.0}}, 11.35);
  pb.bind(photon_lib);
  pb.bind_electron(electron_lib, ElectronThresholds{kWcut, kKcut}, &relax);

  Material al = Material::from_atom_fractions("Al", {{13, 1.0}}, 2.70);
  al.bind_electron(electron_lib, ElectronThresholds{kWcut, kKcut}, &relax);

  Material hydrogen = Material::from_atom_fractions("H", {{1, 1.0}}, 0.09);
  hydrogen.bind_neutron(neutron_data);

  Material vacuum = near_vacuum();
  vacuum.bind(photon_lib);

  std::vector<Site> sites;

  // --- physics/process.cpp: eight -------------------------------------------

  sites.push_back(
      {"physics/process.cpp", "Compton recoil electron (coupled)", [&] {
         return until_pushed([&](random::Rng &rng) {
           physics::ComptonProcess compton(/*couple=*/true);
           ParticleStack sec;
           Particle p = parent(ParticleType::photon, 1.0);
           compton.sample(p, pb, rng, sec);
           return drain(sec);
         });
       }});

  sites.push_back({"physics/process.cpp",
                   "photoelectron on the no-cascade path (coupled)", [&] {
                     return until_pushed([&](random::Rng &rng) {
                       // A null RelaxationData takes deposit_or_couple's early
                       // return - the site every data-mismatch fallback also
                       // lands on.
                       physics::PhotoelectricProcess pe(nullptr, kCut,
                                                        /*couple=*/true);
                       ParticleStack sec;
                       Particle p = parent(ParticleType::photon, 0.3);
                       pe.sample(p, pb, rng, sec);
                       return drain(sec);
                     });
                   }});

  sites.push_back(
      {"physics/process.cpp", "photoelectric fluorescence photon", [&] {
         return until_pushed([&](random::Rng &rng) {
           physics::PhotoelectricProcess pe(&relax, kCut,
                                            /*couple=*/false);
           ParticleStack sec;
           Particle p = parent(ParticleType::photon, 0.3);
           pe.sample(p, pb, rng, sec);
           return only(drain(sec), ParticleType::photon);
         });
       }});

  sites.push_back({"physics/process.cpp",
                   "photoelectron on the cascade path (coupled)", [&] {
                     return until_pushed([&](random::Rng &rng) {
                       physics::PhotoelectricProcess pe(&relax, kCut,
                                                        /*couple=*/true);
                       ParticleStack sec;
                       Particle p = parent(ParticleType::photon, 0.3);
                       pe.sample(p, pb, rng, sec);
                       return only(drain(sec), ParticleType::electron);
                     });
                   }});

  sites.push_back(
      {"physics/process.cpp", "pair production electron (coupled)", [&] {
         return until_pushed([&](random::Rng &rng) {
           physics::PairProductionProcess pair(
               data::PhotonProcess::pair_nuclear,
               /*emit_annihilation=*/false, /*couple=*/true);
           ParticleStack sec;
           Particle p = parent(ParticleType::photon, 3.0);
           pair.sample(p, pb, rng, sec);
           return only(drain(sec), ParticleType::electron);
         });
       }});

  sites.push_back(
      {"physics/process.cpp", "pair production positron (coupled)", [&] {
         return until_pushed([&](random::Rng &rng) {
           physics::PairProductionProcess pair(
               data::PhotonProcess::pair_nuclear,
               /*emit_annihilation=*/false, /*couple=*/true);
           ParticleStack sec;
           Particle p = parent(ParticleType::photon, 3.0);
           pair.sample(p, pb, rng, sec);
           return only(drain(sec), ParticleType::positron);
         });
       }});

  for(std::size_t i = 0; i < 2; ++i)
    sites.push_back({"physics/process.cpp",
                     i == 0
                         ? "creation-point annihilation photon (popped first)"
                         : "creation-point annihilation photon (popped second)",
                     [&, i] {
                       return until_pushed([&](random::Rng &rng) {
                         physics::PairProductionProcess pair(
                             data::PhotonProcess::pair_nuclear,
                             /*emit_annihilation=*/true, /*couple=*/false);
                         ParticleStack sec;
                         Particle p = parent(ParticleType::photon, 3.0);
                         pair.sample(p, pb, rng, sec);
                         return at(drain(sec), i);
                       });
                     }});

  // --- physics/electron_process.cpp: five -----------------------------------

  sites.push_back(
      {"physics/electron_process.cpp", "hard-ionisation delta ray", [&] {
         return until_pushed([&](random::Rng &rng) {
           physics::HardIonisationProcess ion(&relax, kCut);
           ParticleStack sec;
           Particle p = parent(ParticleType::electron, 5.0);
           ion.sample(p, pb, rng, sec);
           return only(drain(sec), ParticleType::electron);
         });
       }});

  sites.push_back({"physics/electron_process.cpp",
                   "electron-impact vacancy fluorescence", [&] {
                     return until_pushed([&](random::Rng &rng) {
                       physics::HardIonisationProcess ion(&relax, kCut);
                       ParticleStack sec;
                       Particle p = parent(ParticleType::electron, 5.0);
                       ion.sample(p, pb, rng, sec);
                       return only(drain(sec), ParticleType::photon);
                     });
                   }});

  sites.push_back(
      {"physics/electron_process.cpp", "bremsstrahlung photon", [&] {
         return until_pushed([&](random::Rng &rng) {
           physics::HardBremsProcess brems;
           ParticleStack sec;
           Particle p = parent(ParticleType::electron, 5.0);
           brems.sample(p, pb, rng, sec);
           return drain(sec);
         });
       }});

  for(std::size_t i = 0; i < 2; ++i)
    sites.push_back({"physics/electron_process.cpp",
                     i == 0 ? "in-flight annihilation photon (popped first)"
                            : "in-flight annihilation photon (popped second)",
                     [&, i] {
                       return until_pushed([&](random::Rng &rng) {
                         physics::AnnihilationProcess annihilate;
                         ParticleStack sec;
                         Particle p = parent(ParticleType::positron, 2.0);
                         annihilate.sample(p, pb, rng, sec);
                         return at(drain(sec), i);
                       });
                     }});

  // --- physics/neutron_process.cpp: one -------------------------------------
  // push_photon serves every neutron-born gamma - capture, the
  // charged-particle partials and the inelastic levels - so the one site is
  // pinned once, through the H1 (n,gamma) line that always fires.

  sites.push_back(
      {"physics/neutron_process.cpp", "capture gamma (push_photon)", [&] {
         return until_pushed([&](random::Rng &rng) {
           const physics::AbsorptionProcess absorb(
               /*photon_production=*/true);
           const ChannelRef r = find_channel(hydrogen, 1001, 102);
           const auto ch = hydrogen.neutron_channel(r.nuclide, r.channel);
           ParticleStack sec;
           Particle p = parent(ParticleType::neutron, 2.53e-8);
           absorb.sample(p, hydrogen, r.nuclide, ch, rng, sec);
           return drain(sec);
         });
       }});

  // --- transport/electron_loop.cpp: two -------------------------------------
  // A positron slow enough to stop well inside the slab: terminate() spends
  // its annihilation budget on the two back-to-back 511 keV photons.

  for(std::size_t i = 0; i < 2; ++i)
    sites.push_back({"transport/electron_loop.cpp",
                     i == 0 ? "end-of-path annihilation photon (popped first)"
                            : "end-of-path annihilation photon (popped second)",
                     [&, i] {
                       return until_pushed([&](random::Rng &rng) {
                         const geometry::SlabGeometry geo =
                             geometry::SlabGeometry::stack({{&al, 5.0}});
                         const transport::ElectronLoop loop(geo, {}, {});
                         ParticleStack sec;
                         Particle p = parent(ParticleType::positron, 0.05);
                         p.position = {0.5, 0, 0};
                         loop.transport(p, rng, sec);
                         return at(drain(sec), i);
                       });
                     }});

  // --- transport/flight_loop.hpp: one ---------------------------------------
  // The importance-split copy: crossing 1 -> 2 splits deterministically into
  // two, one of which stays with the loop and one of which is pushed.

  sites.push_back({"transport/flight_loop.hpp", "geometry-split copy", [&] {
                     return until_pushed([&](random::Rng &rng) {
                       const CsgNavigator nav = two_boxes(vacuum);
                       transport::LoopConfig cfg;
                       cfg.vr.importances = {1.0, 2.0};
                       const physics::ProcessManager pm =
                           physics::make_photon_processes();
                       const transport::TransportLoop loop(nav, pm, cfg, {});
                       ParticleStack sec;
                       Particle p = parent(ParticleType::photon, 1.0);
                       p.position = {0.5, 0, 0};
                       loop.transport(p, rng, sec);
                       return drain(sec);
                     });
                   }});

  // THE CENSUS, ASSERTED (G4-D2). Per file as well as in total, so a row that
  // moved between files - or a site quietly covered twice while another went
  // uncovered - shows up as the wrong breakdown rather than the right sum.
  auto count_in = [&](const char *file) {
    std::size_t n = 0;
    for(const Site &s : sites)
      if(std::string(s.file) == file)
        ++n;
    return n;
  };
  CHECK(count_in("physics/process.cpp") == 8);
  CHECK(count_in("physics/electron_process.cpp") == 5);
  CHECK(count_in("physics/neutron_process.cpp") == 1);
  CHECK(count_in("transport/electron_loop.cpp") == 2);
  CHECK(count_in("transport/flight_loop.hpp") == 1);
  REQUIRE(sites.size() == 17);

  for(const Site &s : sites)
  {
    INFO(s.file << ": " << s.what);
    const std::vector<Particle> pushed = s.produce();
    // A site that never fired pins nothing, so it fails here rather than
    // passing vacuously through an empty loop body below.
    REQUIRE_FALSE(pushed.empty());
    for(const Particle &q : pushed)
      CHECK(q.history == kHistory);
  }
}

#endif // NSE_TEST_DATA_DIR
