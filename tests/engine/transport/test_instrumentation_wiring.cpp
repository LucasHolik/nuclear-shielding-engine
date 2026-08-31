// Phase 9 G4 T3/T4/T5: `transport::Instrumentation` reaches all three loops and
// the driver, and RECORDING CHANGES NO NUMBER AND NO RNG STREAM.
//
// This is the claim G4b makes rather than one it may assume (the G4a and G4b
// gates, one file because it is one A/B). Each arm below runs the SAME
// histories twice - once with the default all-null wiring, once with a live
// TrackRecorder wired in - and asserts three things:
//
//   * the tally state is BIT-IDENTICAL, compared as stored state (count, mean,
//     M2, max) rather than as a derived summary, which is the form V-P9a
//     compares and for the same reason;
//   * the RNG DRAW COUNT is identical, because two runs can agree on every
//     tally and still have consumed different streams - and the next feature
//     to fork on a draw would be the one that discovered it (G3's M6
//     precedent, applied to the wiring rather than to the mesh);
//   * the recorder came back with the right SHAPE of content - closed, with a
//     track per history in scope and no drop at caps chosen to be roomy.
//
// AT G4a THE THIRD CLAIM WAS "the recorder is UNTOUCHED", because nothing
// called it, and each arm flipped its assertion in the commit that gave it
// push sites: the two flight-loop arms at T4, the electron arm at T5, and the
// SIMULATION arm at G4c's T6, where transport_chunk learned to clone the
// wiring and the drain learned to fold it back. That last flip is the one this
// file was always going to have to make (RP1): a case saying "the driver hands
// it to nobody yet" is owned by the commit that makes it hand it to somebody,
// and the tree would otherwise be red at T6.
//
// THE ELECTRON ARM RUNS EVERY MS MODE (the G4b gate, on G3's M7 precedent).
// The four move shapes are the thing T5 has to get right, and a case run in
// the default configuration alone says nothing about the other two modes: the
// legacy hinge splits a step into two sub-moves and the exact hinge traces
// each against the geometry, so each mode reaches the recorder by a different
// route through the move block.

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

// The other half of the A/B: the wired arm did record, it recorded the whole
// picture it was asked for, and it closed every track it opened.
//
// A HISTORY IS A SET OF TRACKS, NOT ONE (G4-D3), so what is asserted is that
// every history in scope is represented and nothing out of scope is - never a
// track count, which is the primary plus however many secondaries the physics
// happened to make.
//
// `open()` IS THE ONE THAT EARNS ITS PLACE HERE. It is the merge door's own
// question, and it is false only if every exit the histories below took called
// end_track() - so a loop exit that forgot its close is a red case in THIS
// file, on the ordinary run, rather than a chunk that throws at the fold in
// G4c. `tracks_dropped` and `vertices_dropped` are zero by the caps `roomy()`
// picks, so a non-zero one means the recorder ran out of a budget the case
// meant to be generous, not that the loop misbehaved - which is why they are
// asserted here rather than left to the cap cases in test_track_recorder.cpp.
void require_recorded(const TrackRecorder &r, std::uint64_t histories)
{
  CHECK_FALSE(r.open());
  CHECK(r.tracks_recorded() >= histories);
  CHECK(r.tracks_dropped() == 0);
  CHECK(r.vertices_dropped() == 0);

  std::vector<bool> seen(histories, false);
  std::size_t vertices = 0;
  for(const transport::Track &t : r.tracks())
  {
    // Every recorded track carries at least its entry vertex, names a real
    // range in the vertex array, and belongs to a history the caps admit.
    CHECK(t.vertex_count >= 1);
    CHECK(t.first_vertex + t.vertex_count <= r.vertices().size());
    CHECK_FALSE(t.truncated);
    REQUIRE(t.history < histories);
    seen[static_cast<std::size_t>(t.history)] = true;
    // `unknown` is never a recorded value (G4-D7): it is what a loop exit that
    // forgot to name itself leaves behind, and in Release the Debug assertion
    // in end_track() is not there to catch it.
    CHECK(t.end != transport::TrackEnd::unknown);
    vertices += t.vertex_count;
  }
  // The two arrays agree: the tracks partition the vertices exactly.
  CHECK(vertices == r.vertices().size());
  for(std::uint64_t k = 0; k < histories; ++k)
  {
    INFO("history " << k);
    CHECK(seen[static_cast<std::size_t>(k)]);
  }
}

} // namespace

TEST_CASE(
    "G4 T4 - wiring an instrument through the photon loop changes nothing",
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
  require_recorded(recorder, kHistories);
}

TEST_CASE("G4 T4 - wiring an instrument through the neutron loop changes "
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
  require_recorded(recorder, kHistories);
}

TEST_CASE("G4 T5 - wiring an instrument through the electron loop changes "
          "nothing, in every MS mode",
          "[transport][instrumentation][wiring][electron][committed]")
{
  // THE MODE LOOP IS THE POINT (the G4b gate, on G3's M7 precedent). The
  // electron loop's move block takes a different route in each mode - one
  // straight move with MS off, a hinge splitting the step in two with the
  // legacy mechanics, and a hinge traced against the geometry in exact mode -
  // and T5 widens the gate on the sub-move array all three feed. An A/B run in
  // the default configuration alone would leave two of the three routes
  // untested for the one thing this case exists to say: that recording them
  // moves no number and consumes no draw.
  //
  // MS ON NEEDS A MATERIAL BOUND WITH AN MsConfig, so the arms below bind one
  // and the mode decides whether the loop uses it.
  const DataLibrary lib = open_processed("electron.bin");
  const data::MsConfig ms;
  Material al = Material::from_atom_fractions("Al", {{13, 1.0}}, 2.70);
  al.bind_electron(lib, {}, nullptr, &ms);
  const geometry::SlabGeometry geo =
      geometry::SlabGeometry::stack({{&al, 2.0}});

  struct Mode
  {
    const char *name;
    bool ms;
    bool exact;
  };
  const Mode modes[] = {{"MS off", false, false},
                        {"legacy hinge", true, false},
                        {"exact boundaries", true, true}};

  for(const Mode &mode : modes)
  {
    INFO(mode.name);
    transport::LoopConfig cfg;
    cfg.electron_ms = mode.ms;
    cfg.electron_exact_boundaries = mode.exact;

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
    require_recorded(recorder, kHistories);
  }
}

TEST_CASE("G4 T6 - a compiled run records, and records nothing else",
          "[transport][instrumentation][wiring][committed]")
{
  // The driver's own signature, through the entry point every compiled run
  // uses. AT G4a AND G4b THIS ARM ASSERTED THE RECORDER WAS UNTOUCHED, because
  // the driver stored the wiring and handed it to nobody; T6 is the commit
  // that makes that false on purpose, and it owns the case that said so - the
  // rule a part whose claim is "X does not happen yet" leaves behind (RP1).
  // Same A/B either way: the run's tally state and its four energy means are
  // bit-identical with a recorder live and without one. What changed is the
  // third claim, which is now the `require_recorded` the loop arms above use -
  // making this the first case in the suite that says a COMPILED run records.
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
  require_recorded(recorder, kHistories);
}

#endif // NSE_TEST_DATA_DIR
