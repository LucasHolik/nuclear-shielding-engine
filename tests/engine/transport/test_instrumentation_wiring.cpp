// Phase 9 G4a T3: `transport::Instrumentation` reaches all three loops and the
// driver, and CHANGES NOTHING.
//
// This is the claim the part makes rather than one it may assume (the G4a
// gate). A trailing defaulted argument is exactly the kind of change that
// looks inert and is not: it moves four constructor signatures and one
// driver's, and the two things it must not do are move a number and move an
// RNG stream. So each arm below runs the SAME histories twice - once with the
// default all-null wiring, once with a live TrackRecorder wired in - and
// asserts three things:
//
//   * the tally state is BIT-IDENTICAL, compared as stored state (count, mean,
//     M2, max) rather than as a derived summary, which is the form V-P9a
//     compares and for the same reason;
//   * the RNG DRAW COUNT is identical, because two runs can agree on every
//     tally and still have consumed different streams - and the next feature
//     to fork on a draw would be the one that discovered it (G3's M6
//     precedent, applied to the wiring rather than to the mesh);
//   * the recorder is UNTOUCHED. Nothing calls it: the push sites are G4b's,
//     and a recorder that came back with tracks in it would mean one had
//     leaked backwards into the part whose whole claim is that it cannot move
//     a number.

#include "nse/data/data_library.hpp"
#include "nse/data/material.hpp"
#include "nse/data/neutron_data.hpp"
#include "nse/geometry/slab_geometry.hpp"
#include "nse/physics/neutron_process_manager.hpp"
#include "nse/physics/process_manager.hpp"
#include "nse/sim/simulation.hpp"
#include "nse/tally/track_length_tally.hpp"
#include "nse/transport/electron_loop.hpp"
#include "nse/transport/neutron_loop.hpp"
#include "nse/transport/particle.hpp"
#include "nse/transport/particle_stack.hpp"
#include "nse/transport/source.hpp"
#include "nse/transport/track_recorder.hpp"
#include "nse/transport/transport_loop.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

using namespace nse;
using data::DataLibrary;
using data::Material;
using data::NeutronData;
using transport::Instrumentation;
using transport::Particle;
using transport::ParticleStack;
using transport::ParticleType;
using transport::TrackCaps;
using transport::TrackRecorder;

#ifdef NSE_TEST_DATA_DIR
namespace
{

constexpr std::uint64_t kSeed = 0x64A1C0DEull;
constexpr std::uint64_t kHistories = 60;

DataLibrary open_processed(const char *name)
{
  return DataLibrary::open(std::filesystem::path(NSE_TEST_DATA_DIR) /
                           "processed" / name);
}

// What one arm produced: the flux tally's stored state per bin, plus the total
// number of random draws the arm consumed.
struct Arm
{
  std::vector<double> state;
  std::uint64_t draws = 0;
};

void take(Arm &arm, const tally::TrackLengthTally &flux)
{
  for(std::size_t b = 0; b < flux.bins(); ++b)
  {
    const tally::MomentAccumulator &m = flux.results(b);
    arm.state.push_back(static_cast<double>(m.count()));
    arm.state.push_back(m.mean());
    arm.state.push_back(m.m2());
    arm.state.push_back(m.max_score());
  }
}

// Both arms are asserted against each other bit for bit, so this is `==` on
// doubles deliberately - a tolerance here would pass exactly the change the
// case exists to refuse.
void require_identical(const Arm &a, const Arm &b)
{
  REQUIRE(a.state.size() == b.state.size());
  for(std::size_t i = 0; i < a.state.size(); ++i)
  {
    INFO("stored moment " << i);
    CHECK(a.state[i] == b.state[i]);
  }
  CHECK(a.draws == b.draws);
}

// A recorder that could hold anything these runs produced, so "it recorded
// nothing" is a statement about the wiring and not about a cap.
TrackRecorder roomy()
{
  return TrackRecorder(TrackCaps{kHistories, 4096, 100000});
}

void require_untouched(const TrackRecorder &r)
{
  CHECK(r.tracks_recorded() == 0);
  CHECK(r.vertices().empty());
  CHECK(r.tracks_dropped() == 0);
  CHECK(r.vertices_dropped() == 0);
  CHECK_FALSE(r.open());
}

} // namespace

TEST_CASE(
    "G4 T3 - wiring an instrument through the photon loop changes nothing",
    "[transport][instrumentation][wiring][committed]")
{
  const DataLibrary lib = open_processed("photon.bin");
  Material water =
      Material::from_atom_fractions("H2O", {{1, 2.0}, {8, 1.0}}, 1.0);
  water.bind(lib);
  const geometry::SlabGeometry geo =
      geometry::SlabGeometry::stack({{&water, 10.0}});
  const physics::ProcessManager pm = physics::make_photon_processes();
  const transport::LoopConfig cfg;

  auto arm = [&](Instrumentation instr) {
    tally::TrackLengthTally flux(10.0);
    transport::Tallies t;
    t.flux = &flux;
    const transport::TransportLoop loop(geo, pm, cfg, t, instr);
    ParticleStack stack;
    Arm out;
    for(std::uint64_t k = 0; k < kHistories; ++k)
    {
      random::Rng rng(kSeed, k);
      Particle p;
      p.energy = 1.0;
      p.position = {0, 0, 0};
      p.direction = {1, 0, 0};
      p.history = k;
      stack.clear();
      stack.push(p);
      while(!stack.empty())
      {
        Particle q = stack.pop();
        (void)loop.transport(q, rng, stack);
      }
      flux.commit();
      out.draws += rng.draw_index();
    }
    take(out, flux);
    return out;
  };

  TrackRecorder recorder = roomy();
  const Arm unwired = arm(Instrumentation{});
  const Arm wired = arm(Instrumentation{&recorder});

  require_identical(unwired, wired);
  require_untouched(recorder);
}

TEST_CASE("G4 T3 - wiring an instrument through the neutron loop changes "
          "nothing",
          "[transport][instrumentation][wiring][committed]")
{
  const DataLibrary lib = open_processed("neutron.bin");
  const NeutronData nd(lib);
  Material water =
      Material::from_atom_fractions("H2O", {{1, 2.0}, {8, 1.0}}, 1.0);
  water.bind_neutron(nd);
  const geometry::SlabGeometry geo =
      geometry::SlabGeometry::stack({{&water, 10.0}});
  // Photon production off: this arm binds no photon data, so a neutron-born
  // gamma would have no loop to be transported by and the arms would differ in
  // what they left on the stack rather than in anything this case is about.
  const physics::NeutronPhysicsOptions opts{/*photon_production=*/false,
                                            /*inelastic_transport=*/false,
                                            /*production_cutoff=*/1e-3,
                                            /*free_gas=*/false};
  const physics::NeutronProcessManager npm =
      physics::make_neutron_processes(opts);
  const transport::LoopConfig cfg;

  auto arm = [&](Instrumentation instr) {
    tally::TrackLengthTally flux(10.0);
    transport::Tallies t;
    t.flux = &flux;
    const transport::NeutronLoop loop(geo, npm, cfg, t, instr);
    ParticleStack stack;
    Arm out;
    for(std::uint64_t k = 0; k < kHistories; ++k)
    {
      random::Rng rng(kSeed, k);
      Particle p;
      p.type = ParticleType::neutron;
      p.energy = 2.0;
      p.position = {0, 0, 0};
      p.direction = {1, 0, 0};
      p.history = k;
      stack.clear();
      stack.push(p);
      while(!stack.empty())
      {
        Particle q = stack.pop();
        (void)loop.transport(q, rng, stack);
      }
      flux.commit();
      out.draws += rng.draw_index();
    }
    take(out, flux);
    return out;
  };

  TrackRecorder recorder = roomy();
  const Arm unwired = arm(Instrumentation{});
  const Arm wired = arm(Instrumentation{&recorder});

  require_identical(unwired, wired);
  require_untouched(recorder);
}

TEST_CASE("G4 T3 - wiring an instrument through the electron loop changes "
          "nothing",
          "[transport][instrumentation][wiring][committed]")
{
  const DataLibrary lib = open_processed("electron.bin");
  Material al = Material::from_atom_fractions("Al", {{13, 1.0}}, 2.70);
  al.bind_electron(lib);
  const geometry::SlabGeometry geo =
      geometry::SlabGeometry::stack({{&al, 2.0}});
  const transport::LoopConfig cfg;

  auto arm = [&](Instrumentation instr) {
    tally::TrackLengthTally flux(2.0);
    transport::Tallies t;
    t.flux = &flux;
    const transport::ElectronLoop loop(geo, cfg, t, nullptr, instr);
    ParticleStack stack;
    Arm out;
    for(std::uint64_t k = 0; k < kHistories; ++k)
    {
      random::Rng rng(kSeed, k);
      Particle p;
      p.type = ParticleType::electron;
      p.energy = 1.0;
      p.position = {0.1, 0, 0};
      p.direction = {1, 0, 0};
      p.history = k;
      stack.clear();
      (void)loop.transport(p, rng, stack);
      REQUIRE(stack.empty());
      flux.commit();
      out.draws += rng.draw_index();
    }
    take(out, flux);
    return out;
  };

  TrackRecorder recorder = roomy();
  const Arm unwired = arm(Instrumentation{});
  const Arm wired = arm(Instrumentation{&recorder});

  require_identical(unwired, wired);
  require_untouched(recorder);
}

TEST_CASE("G4 T3 - a Simulation takes the wiring and hands it to nobody yet",
          "[transport][instrumentation][wiring][committed]")
{
  // The driver's own signature, through the entry point every compiled run
  // uses. At G4a the recorder gets no further than Simulation's member -
  // transport_chunk learns to clone and pass it at G4c - so what this pins is
  // that accepting it costs the run nothing at all.
  const DataLibrary lib = open_processed("photon.bin");
  Material water =
      Material::from_atom_fractions("H2O", {{1, 2.0}, {8, 1.0}}, 1.0);
  water.bind(lib);
  const geometry::SlabGeometry geo =
      geometry::SlabGeometry::stack({{&water, 10.0}});
  const physics::ProcessManager pm = physics::make_photon_processes();
  const transport::PointIsotropic source(1.0, {0, 0, 0});

  auto arm = [&](Instrumentation instr) {
    tally::TrackLengthTally flux(10.0);
    transport::Tallies t;
    t.flux = &flux;
    const sim::Simulation simulation(geo, pm, source, {}, t, kSeed, nullptr,
                                     nullptr, instr);
    const sim::RunResult r = simulation.run(kHistories);
    Arm out;
    take(out, flux);
    out.state.push_back(r.mean_source_energy);
    out.state.push_back(r.mean_deposited_energy);
    out.state.push_back(r.mean_escaped_energy);
    out.state.push_back(r.mean_q_released);
    return out;
  };

  TrackRecorder recorder = roomy();
  const Arm unwired = arm(Instrumentation{});
  const Arm wired = arm(Instrumentation{&recorder});

  require_identical(unwired, wired); // `draws` is 0 on both: the driver owns
                                     // the streams, so nothing is summed here
  require_untouched(recorder);
}

#endif // NSE_TEST_DATA_DIR
