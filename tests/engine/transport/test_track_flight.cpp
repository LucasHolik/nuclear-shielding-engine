// THE FLIGHT LOOP RECORDS WHERE THE PARTICLE WENT (Phase 9 G4b, T4).
//
// G4a built a recorder nothing called; T4 gives the generic flight loop -
// which serves BOTH the photon and the neutron transport, one implementation
// and two instantiations - its three push sites. What that commit must not do
// is move a number or an RNG stream, and that A/B lives next door in
// test_instrumentation_wiring.cpp, arm against arm. What it must DO is the
// subject of this file: the recorded polyline has to be where the particle
// actually was.
//
// THE PROBLEM WITH ASSERTING THAT, AND HOW THIS FILE SOLVES IT. V-P9e as first
// written asked for "the positions a single-threaded replay visits, vertex for
// vertex", and G4-D4 refined it because the loop assigns `p.position` at more
// places than it SCORES at: traverse_void's hops and the geometry split's
// boundary bump move the particle without booking anything, so a comparison
// against every assignment would fail a correct recorder. The refined claim is
// that the vertices are the ENDPOINTS OF THE SEGMENTS THE FLUX TALLY BOOKED,
// in order, after the entry position.
//
// A track-length tally cannot testify to that on its own - it stores lengths
// per cell and no positions at all - so the witness here is a SECOND MESH.
// A mesh consumes (origin, direction, length) and lays the length down where
// the segment went, so re-scoring the RECORDED polyline into a mesh identical
// to the one the loop scored gives two spatial pictures that must agree voxel
// for voxel. That comparison fails on a vertex in the wrong place, on a
// segment that was never recorded and on one recorded twice - none of which
// any total could see, which is the whole reason a spatial witness is the
// right one. It is the instrument G3-D8 established for the mesh's own
// sub-move placement, turned on the recorder.
//
// The two cases are the two halves of G4-D4:
//   * in a CONTIGUOUS geometry every position assignment is a scored move, so
//     the two pictures must be equal - the polyline IS the booked segments;
//   * across a VOID the loop deliberately skips assignments, and the claim
//     becomes the collinearity one: the polyline draws ONE STRAIGHT SEGMENT
//     through the gap, which is what the particle did. Asserted as its own
//     case rather than assumed (the G4b gate), and asserted POSITIVELY - the
//     witness must show length in the very voxels the loop's own mesh reads
//     exactly zero in, which is only true if the segment passes through them.
//
// The third case is the one G4-O5 exists for: the end reason has no consumer
// until G6, so nothing but a test can stop it rotting. Every reason the flight
// loop can name is driven, and `unknown` - the value a loop exit that forgot
// to name itself leaves behind - is asserted absent in RELEASE too, where
// end_track()'s Debug assertion is not there to catch it.
//
// AND A CENSUS OVER REASONS IS NOT A CENSUS OVER EXITS, which is the G4b
// review's finding 1 turned back on this loop: an exit that shares its reason
// with another is invisible to the third case, whatever it names. The fourth
// case drives the two such exits that can be driven at all - the early return,
// and the importance-crossing kill - and says why the remaining two cannot be.

#include "track_state.hpp"

#include "nse/data/data_library.hpp"
#include "nse/data/material.hpp"
#include "nse/geometry/csg.hpp"
#include "nse/geometry/csg_navigator.hpp"
#include "nse/geometry/slab_geometry.hpp"
#include "nse/physics/process_manager.hpp"
#include "nse/random/rng.hpp"
#include "nse/tally/mesh_grid.hpp"
#include "nse/tally/mesh_tally.hpp"
#include "nse/tally/track_length_tally.hpp"
#include "nse/transport/particle.hpp"
#include "nse/transport/particle_stack.hpp"
#include "nse/transport/track_recorder.hpp"
#include "nse/transport/transport_loop.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <vector>

using namespace nse;
using tally::MeshGrid;
using tally::MeshResponse;
using tally::MeshTally;
using transport::Instrumentation;
using transport::Particle;
using transport::ParticleStack;
using transport::ParticleType;
using transport::Track;
using transport::TrackCaps;
using transport::TrackEnd;
using transport::TrackRecorder;
using transport::TrackVertex;

#ifdef NSE_TEST_DATA_DIR
namespace
{

constexpr std::uint64_t kSeed = 0x7A11ED60ull;

data::DataLibrary photon_lib()
{
  return data::DataLibrary::open(std::filesystem::path(NSE_TEST_DATA_DIR) /
                                 "processed" / "photon.bin");
}

data::Material water(const data::DataLibrary &lib)
{
  data::Material m =
      data::Material::from_atom_fractions("H2O", {{1, 2.0}, {8, 1.0}}, 1.0);
  m.bind(lib);
  return m;
}

// THE WITNESS re-scoring one history's polyline into a mesh moved to
// track_state.hpp at G4c T7, when the run-level half of V-P9e needed the same
// instrument: the loop-level claim and the run-level one must be witnessed the
// same way rather than two similar ways. The argument for it - why a mesh and
// not a total, why the start weight, why the segment's LAST vertex's energy -
// is written out there.
using nse_test::score_history_into;

// Fire `n` photon histories down +x from `origin`, draining every secondary,
// committing the wired tallies and the witness once per history so the two
// meshes group their samples the same way.
void run_photons(const geometry::Navigator &nav,
                 const physics::ProcessManager &pm,
                 const transport::LoopConfig &cfg, const transport::Tallies &t,
                 TrackRecorder &recorder, MeshTally *witness, std::uint64_t n,
                 double energy_MeV, core::Vec3 origin)
{
  const transport::TransportLoop loop(nav, pm, cfg, t,
                                      Instrumentation{&recorder});
  ParticleStack stack;
  for(std::uint64_t k = 0; k < n; ++k)
  {
    random::Rng rng(kSeed, k);
    Particle p;
    p.type = ParticleType::photon;
    p.energy = energy_MeV;
    p.position = origin;
    p.direction = {1, 0, 0};
    p.history = k;
    stack.clear();
    stack.push(p);
    while(!stack.empty())
    {
      Particle q = stack.pop();
      (void)loop.transport(q, rng, stack);
    }
    if(t.flux)
      t.flux->commit();
    if(t.mesh)
      t.mesh->commit();
    if(witness)
    {
      score_history_into(*witness, recorder, k);
      witness->commit();
    }
  }
  if(t.mesh)
    t.mesh->settle();
  if(witness)
    witness->settle();
}

} // namespace

TEST_CASE("G4 T4 - the flight loop's polyline is the segments the flux tally "
          "booked",
          "[transport][tracks][wiring][committed]")
{
  // A CONTIGUOUS geometry, so every position the loop assigns is the end of a
  // scored move and the two spatial pictures must agree exactly. Analog: no
  // implicit capture, no roulette and no importances, so a track's weight is
  // the weight it started with from end to end.
  const data::DataLibrary lib = photon_lib();
  data::Material w = water(lib);
  geometry::CsgGeometryBuilder b;
  b.add_cell(geometry::Shape::box({-1, -4, -4}, {9, 4, 4}), &w);
  const geometry::CsgNavigator nav(b.compile());
  const physics::ProcessManager pm = physics::make_photon_processes();
  const transport::LoopConfig cfg;
  constexpr std::uint64_t kHistories = 120;

  // Fine enough that a misplaced vertex lands in a different voxel: half a
  // centimetre a side across the whole box.
  const MeshGrid grid({-1, -4, -4}, {9, 4, 4}, 20, 16, 16);
  MeshTally mesh(grid, MeshResponse{});
  MeshTally witness(grid, MeshResponse{});
  tally::TrackLengthTally flux(10.0 * 8.0 * 8.0);
  transport::Tallies t;
  t.mesh = &mesh;
  t.flux = &flux;

  TrackRecorder recorder(TrackCaps{kHistories, 8192, 400000});
  run_photons(nav, pm, cfg, t, recorder, &witness, kHistories, 2.0,
              {-0.999, 0, 0});

  // The run is a real one: every history recorded, nothing dropped, and the
  // recorder closed every track it opened (the merge door's own question).
  CHECK_FALSE(recorder.open());
  CHECK(recorder.tracks_dropped() == 0);
  CHECK(recorder.vertices_dropped() == 0);
  REQUIRE(recorder.tracks_recorded() >= kHistories);
  REQUIRE(recorder.vertices().size() > 2 * recorder.tracks_recorded());

  // THE POLYLINE'S TOTAL LENGTH IS THE FLUX TALLY'S TOTAL TRACK LENGTH. This
  // is the identity in its scalar form - necessary, and on its own not
  // sufficient, which is what the voxel comparison below adds.
  double polyline = 0.0;
  const std::vector<TrackVertex> &v = recorder.vertices();
  for(const Track &tr : recorder.tracks())
    for(std::size_t i = 1; i < tr.vertex_count; ++i)
      polyline += (v[tr.first_vertex + i].position -
                   v[tr.first_vertex + i - 1].position)
                      .norm();
  const double booked =
      flux.region_results(0, 0).mean() * static_cast<double>(kHistories);
  REQUIRE(booked > 0.0);
  // A tolerance and not `==`: a segment's length is recomputed here as
  // |b - a| where the loop passed the sampled `d` it already held, and the two
  // differ in their last ulps. Everything about WHERE it went is exact.
  REQUIRE_THAT(polyline, Catch::Matchers::WithinRel(booked, 1e-12));

  // AND IT IS THE SAME LENGTH IN THE SAME PLACES. Voxel by voxel, the mesh the
  // loop scored and the mesh the recorded polyline scores are one picture.
  REQUIRE(witness.voxels() == mesh.voxels());
  std::size_t touched = 0;
  for(std::size_t voxel = 0; voxel < mesh.voxels(); ++voxel)
  {
    const tally::MomentAccumulator &a = mesh.voxel_results(voxel);
    const tally::MomentAccumulator &c = witness.voxel_results(voxel);
    INFO("voxel " << voxel);
    REQUIRE(a.count() == c.count());
    if(a.mean() == 0.0 && c.mean() == 0.0)
      continue;
    ++touched;
    REQUIRE_THAT(c.mean(), Catch::Matchers::WithinRel(a.mean(), 1e-9));
  }
  // The comparison had something to compare: a picture of two lit voxels would
  // agree with almost anything.
  REQUIRE(touched > 100);
}

TEST_CASE("G4 T4 - a flight across unclaimed space is one straight segment",
          "[transport][tracks][wiring][committed]")
{
  // G4-D4's collinearity half, and the ONE place the recorder's picture is
  // deliberately RICHER than the tallies'. traverse_void() assigns the landed
  // position and scores nothing, because vacuum has no cell to score into -
  // so the loop's own mesh reads exactly zero over the gap (pinned next door,
  // M6). The recorder skips that assignment too, and the two vertices that
  // bracket the gap are therefore joined by ONE segment drawn straight through
  // it: which is what the particle did, since every skipped position lies on
  // that segment.
  //
  // ASSERTED POSITIVELY, because "no vertex in the gap" is also true of a
  // recorder that lost the crossing altogether. The witness mesh - the same
  // polyline, re-scored - must show length in the very voxels the loop's mesh
  // reads zero in, and must still agree with it inside both slabs.
  const data::DataLibrary lib = photon_lib();
  data::Material w = water(lib);

  // The M6 geometry: two 2 cm slabs with a 2 cm VACUUM GAP, six 1 cm voxels
  // over the pair. Voxels 0-1 are the near slab, 2-3 the gap, 4-5 the far one.
  geometry::CsgGeometryBuilder b;
  b.add_cell(geometry::Shape::box({-3, -1, -1}, {-1, 1, 1}), &w);
  b.add_cell(geometry::Shape::box({1, -1, -1}, {3, 1, 1}), &w);
  const geometry::CsgNavigator nav(b.compile());
  const physics::ProcessManager pm = physics::make_photon_processes();
  const transport::LoopConfig cfg;
  constexpr std::uint64_t kHistories = 200;

  const MeshGrid grid({-3, -1, -1}, {3, 1, 1}, 6, 1, 1);
  MeshTally mesh(grid, MeshResponse{});
  MeshTally witness(grid, MeshResponse{});
  transport::Tallies t;
  t.mesh = &mesh;

  TrackRecorder recorder(TrackCaps{kHistories, 8192, 400000});
  // 5 MeV: a mean free path of tens of cm in water, so most photons reach the
  // gap rather than being absorbed before it.
  run_photons(nav, pm, cfg, t, recorder, &witness, kHistories, 5.0,
              {-2.999, 0, 0});

  const std::size_t near_slab[] = {grid.index(0, 0, 0), grid.index(1, 0, 0)};
  const std::size_t gap[] = {grid.index(2, 0, 0), grid.index(3, 0, 0)};
  const std::size_t far_slab[] = {grid.index(4, 0, 0), grid.index(5, 0, 0)};

  // The photons really did cross - both slabs carry length in the LOOP's mesh,
  // so what follows is about a gap in a live picture and not a run that
  // stopped early.
  REQUIRE(mesh.voxel_results(near_slab[0]).mean() > 0.0);
  REQUIRE(mesh.voxel_results(far_slab[1]).mean() > 0.0);
  // Nothing was booked in the gap, exactly.
  REQUIRE(mesh.voxel_results(gap[0]).mean() == 0.0);
  REQUIRE(mesh.voxel_results(gap[1]).mean() == 0.0);

  // NO VERTEX SITS IN THE GAP: the void hops are skipped assignments, not
  // vertices.
  for(const TrackVertex &vx : recorder.vertices())
  {
    INFO("vertex at x = " << vx.position.x);
    CHECK_FALSE((vx.position.x > -1.0 + 1e-6 && vx.position.x < 1.0 - 1e-6));
  }

  // ...AND THE POLYLINE GOES THROUGH IT ANYWAY, which is the half that says
  // the crossing was drawn rather than dropped.
  CHECK(witness.voxel_results(gap[0]).mean() > 0.0);
  CHECK(witness.voxel_results(gap[1]).mean() > 0.0);
  // A straight segment across a 2 cm gap lays 1 cm in each of the two 1 cm
  // voxels per crossing, so the two gap voxels carry the same length as each
  // other for a beam that crosses them all at once. Asserted only as "both
  // lit and within a factor of two", because a scattered photon crosses at an
  // angle and the axis-aligned split is then uneven.
  const double g0 = witness.voxel_results(gap[0]).mean();
  const double g1 = witness.voxel_results(gap[1]).mean();
  CHECK(g1 < 2.0 * g0);
  CHECK(g0 < 2.0 * g1);

  // Inside the two slabs the two pictures are still the same picture: the
  // recorder has added the void segment and changed nothing else.
  for(std::size_t voxel : near_slab)
    REQUIRE_THAT(
        witness.voxel_results(voxel).mean(),
        Catch::Matchers::WithinRel(mesh.voxel_results(voxel).mean(), 1e-9));
  for(std::size_t voxel : far_slab)
    REQUIRE_THAT(
        witness.voxel_results(voxel).mean(),
        Catch::Matchers::WithinRel(mesh.voxel_results(voxel).mean(), 1e-9));
}

TEST_CASE("photons born below cutoff deposit without a flight or RNG draw",
          "[transport][tracks][cutoff][committed]")
{
  const data::DataLibrary lib = photon_lib();
  data::Material material = water(lib);
  const geometry::SlabGeometry geo =
      geometry::SlabGeometry::stack({{&material, 1.0}});
  const physics::ProcessManager pm = physics::make_photon_processes();
  for(double energy : {0.01, 1e-9})
  {
    // The second arm is also below the library floor: no lookup is allowed.
    // Drain from the same stack the secondary dispatcher uses, and score a
    // non-unit weight so a locally killed secondary cannot lose its weight.
    Particle p;
    p.energy = energy;
    p.weight = 0.25;
    p.position = {0.5, 0, 0};
    p.direction = {1, 0, 0};
    ParticleStack stack;
    stack.push(p);
    p = stack.pop();
    TrackRecorder recorder(TrackCaps{1, 16, 16});
    tally::TrackLengthTally flux(1.0);
    tally::EnergyDepositionTally deposition(1);
    transport::Tallies tallies;
    tallies.flux = &flux;
    tallies.deposition = &deposition;
    transport::LoopConfig cfg;
    cfg.energy_cutoff = 0.02;
    const transport::TransportLoop loop(geo, pm, cfg, tallies,
                                        Instrumentation{&recorder});
    random::Rng rng(kSeed, 0), untouched(kSeed, 0);
    const auto audit = loop.transport(p, rng, stack);
    CHECK_FALSE(p.alive);
    CHECK(p.position == core::Vec3{0.5, 0, 0});
    CHECK(audit.deposited == 0.25 * energy);
    CHECK(audit.escaped == 0.0);
    CHECK(audit.vr_delta == 0.0);
    CHECK(stack.empty());
    CHECK(rng.next_double() == untouched.next_double());
    deposition.commit();
    flux.commit();
    CHECK(deposition.deposited(0) == 0.25 * energy);
    CHECK(flux.results().mean() == 0.0);
    REQUIRE(recorder.tracks().size() == 1);
    CHECK(recorder.tracks()[0].end == TrackEnd::cutoff);
    CHECK(recorder.vertices().size() == 1);
  }
}

TEST_CASE("G4 T4 - every way the flight loop ends a track names its reason",
          "[transport][tracks][wiring][committed]")
{
  // G4-D7 puts ONE local and TWO call sites in a loop with TEN exits, and
  // G4-O5 says nothing reads the answer until G6 - so a site that names the
  // wrong reason, or forgets to name one at all, is invisible to every other
  // check in the project. This case is what stops that rotting: each
  // configuration below is chosen to drive one of the loop's exits, and the
  // reason it produces is asserted by name.
  //
  // `unknown` IS CHECKED IN EVERY BUILD, not only where end_track()'s
  // assertion lives: a Debug-only guard is one the release build does not
  // have, and the release build is the one that would quietly colour a track
  // by a reason no exit ever chose.
  const data::DataLibrary lib = photon_lib();
  data::Material w = water(lib);
  data::Material lead =
      data::Material::from_atom_fractions("Pb", {{82, 1.0}}, 11.35);
  lead.bind(lib);
  const physics::ProcessManager pm = physics::make_photon_processes();
  constexpr std::uint64_t kHistories = 200;

  struct Arm
  {
    const char *name;
    const data::Material *material;
    double thickness_cm;
    double energy_MeV;
    transport::LoopConfig cfg;
    TrackEnd expected;
  };

  transport::LoopConfig analog;
  transport::LoopConfig terminal;
  terminal.terminal_collisions = true;
  transport::LoopConfig high_cutoff;
  high_cutoff.energy_cutoff = 0.6; // a single Compton drops a 1 MeV photon
                                   // below this, so the floor is reachable
  transport::LoopConfig weight_floor;
  weight_floor.vr.implicit_capture = true;
  weight_floor.vr.weight_cutoff = 0.9; // one survival-biased collision is
                                       // already below it
  transport::LoopConfig roulette;
  roulette.vr.implicit_capture = true;
  roulette.vr.roulette = true;
  roulette.vr.roulette_weight = 0.999; // every survivor is a candidate
  roulette.vr.roulette_survival = 0.5;
  roulette.vr.weight_cutoff = 1e-12;

  const Arm arms[] = {
      // A thin slab of water at 5 MeV: most photons cross it untouched.
      {"escaped", &w, 0.5, 5.0, analog, TrackEnd::escaped},
      // Thick lead at 60 keV is photoelectric country: the analog collision
      // does not survive.
      {"absorbed", &lead, 5.0, 0.06, analog, TrackEnd::absorbed},
      // Any collision is terminal (the V2 Beer-Lambert mode).
      {"terminal_collision", &w, 20.0, 1.0, terminal,
       TrackEnd::terminal_collision},
      // The energy floor, reached by Compton scattering down to it.
      {"cutoff", &w, 40.0, 1.0, high_cutoff, TrackEnd::cutoff},
      // The deterministic weight floor under implicit capture.
      {"weight_floor", &lead, 5.0, 0.15, weight_floor, TrackEnd::weight_floor},
      // ...and Russian roulette on a low-weight survivor.
      {"rouletted", &w, 40.0, 1.0, roulette, TrackEnd::rouletted}};

  for(const Arm &arm : arms)
  {
    INFO(arm.name);
    const geometry::SlabGeometry geo =
        geometry::SlabGeometry::stack({{arm.material, arm.thickness_cm}});
    tally::TrackLengthTally flux(arm.thickness_cm);
    transport::Tallies t;
    t.flux = &flux;
    TrackRecorder recorder(TrackCaps{kHistories, 8192, 400000});
    run_photons(geo, pm, arm.cfg, t, recorder, nullptr, kHistories,
                arm.energy_MeV, {0, 0, 0});

    REQUIRE(recorder.tracks_recorded() > 0);
    CHECK_FALSE(recorder.open());
    bool saw_it = false;
    for(const Track &tr : recorder.tracks())
    {
      // The one value no exit may ever record, asserted per track and in every
      // build.
      REQUIRE(tr.end != TrackEnd::unknown);
      if(tr.end == arm.expected)
        saw_it = true;
    }
    CHECK(saw_it);
  }
}

TEST_CASE("G4 T4 review - the two exits no configuration above drove name "
          "their reasons",
          "[transport][tracks][wiring][committed]")
{
  // A CENSUS OVER REASONS IS NOT A CENSUS OVER EXITS, and that distinction is
  // the whole of the G4b review's finding 1: the electron loop's unnamed exit
  // survived two end-reason cases because neither wired the process manager
  // that reaches it. The case above has the same shape - it drives six of the
  // flight loop's ten exits, one per REASON, and an exit that shares its
  // reason with another is invisible to it. Two of the four it misses can be
  // driven cheaply and are driven here; both name a reason some other exit
  // also names, which is exactly why neither shows up in a reason census.
  //
  // (The other two are named rather than driven. The `!isfinite(d_bound)`
  // probe needs the particle to sit ON the outermost surface with find_cell
  // still inside it, and `!isfinite(d)` needs a cell whose Sigma_t is zero -
  // no committed material has one at any energy in its window. Neither is
  // constructible from a scenario, so a case for either would be asserting
  // against a geometry the engine cannot be handed.)
  const data::DataLibrary lib = photon_lib();
  data::Material w = water(lib);
  const physics::ProcessManager pm = physics::make_photon_processes();
  constexpr std::uint64_t kHistories = 200;

  SECTION("the early return: born in unclaimed space with nothing ahead")
  {
    // The one exit that is not a `break`. It is `escaped` - which the arm
    // above also produces, from the boundary crossing - so only driving it
    // says the early return names anything at all. What separates it here is
    // the VERTEX COUNT: no move is ever scored, so a track is its entry
    // vertex and nothing else.
    geometry::CsgGeometryBuilder b;
    b.add_cell(geometry::Shape::box({-20, -1, -1}, {-18, 1, 1}), &w);
    const geometry::CsgNavigator nav(b.compile());
    const transport::LoopConfig cfg;
    TrackRecorder recorder(TrackCaps{kHistories, 8192, 400000});
    // Born at the origin flying +x, with the only cell far BEHIND: find_cell
    // says outside, traverse_void finds nothing ahead, the loop returns.
    run_photons(nav, pm, cfg, transport::Tallies{}, recorder, nullptr,
                kHistories, 5.0, {0, 0, 0});

    CHECK_FALSE(recorder.open());
    REQUIRE(recorder.tracks_recorded() == kHistories);
    for(const Track &tr : recorder.tracks())
    {
      INFO("history " << tr.history);
      REQUIRE(tr.end != TrackEnd::unknown);
      CHECK(tr.end == TrackEnd::escaped);
      CHECK(tr.vertex_count == 1);
    }
  }

  SECTION("the importance-crossing kill, which is not the roulette one")
  {
    // `rouletted` names TWO exits (the enum says so), and the arm above drives
    // the low-weight one. Roulette and implicit capture are OFF here, so the
    // importance crossing is the only thing in the loop that can produce the
    // reason at all - and the last vertex of every track that carries it must
    // sit on the interface the crossing happened at, which the low-weight exit
    // (fired after a collision, anywhere in the cell) could not satisfy.
    const geometry::SlabGeometry geo =
        geometry::SlabGeometry::stack({{&w, 2.0}, {&w, 2.0}});
    transport::LoopConfig cfg;
    cfg.vr.importances = {1.0, 0.25}; // roulette three of four crossings
    REQUIRE_FALSE(cfg.vr.roulette);
    REQUIRE_FALSE(cfg.vr.implicit_capture);
    tally::TrackLengthTally flux(4.0);
    transport::Tallies t;
    t.flux = &flux;
    TrackRecorder recorder(TrackCaps{kHistories, 8192, 400000});
    run_photons(geo, pm, cfg, t, recorder, nullptr, kHistories, 5.0, {0, 0, 0});

    CHECK_FALSE(recorder.open());
    REQUIRE(recorder.tracks_recorded() >= kHistories);
    const std::vector<TrackVertex> &v = recorder.vertices();
    std::size_t killed = 0;
    for(const Track &tr : recorder.tracks())
    {
      INFO("history " << tr.history);
      REQUIRE(tr.end != TrackEnd::unknown);
      // Analog transport with importances only: the weight never falls, so
      // the deterministic floor cannot be what stopped anything here.
      CHECK(tr.end != TrackEnd::weight_floor);
      if(tr.end != TrackEnd::rouletted)
        continue;
      ++killed;
      const double x = v[tr.first_vertex + tr.vertex_count - 1].position.x;
      INFO("last vertex at x = " << x);
      CHECK(std::abs(x - 2.0) < 1e-6);
    }
    INFO("tracks killed at the importance crossing: " << killed);
    REQUIRE(killed > 0);
  }
}

TEST_CASE("G4 T4 - a segment carries the energy the flux tally booked for it",
          "[transport][tracks][wiring][committed]")
{
  // THE ENERGY INDEXING, PINNED AGAINST THE TALLY ITSELF, and it is the one
  // thing about a vertex that a positional witness cannot see.
  //
  // G4-D5 asks that a segment's energy be the energy the flux tally booked for
  // that segment, and gets it by pushing the vertex at the flux score with the
  // energy the score used. WHICH VERTEX THAT LANDS ON IS THE PART THE PLAN
  // GOT ONE OFF: the vertex pushed beside segment i's score is segment i's
  // ENDPOINT, not its start. So a segment's energy is its LAST vertex's, and
  // the entry vertex - pushed at begin_track with the particle's entry energy,
  // which is also the first segment's - agrees with both readings. The
  // difference only shows from the second segment on, and it is real: after a
  // Compton scatter the outgoing segment is booked at a LOWER energy than the
  // one arriving at the same point.
  //
  // A BINNED flux tally is what makes that assertable rather than argued. Its
  // per-bin track length is the sum of the lengths of the segments whose
  // booked energy fell in that bin, so folding the polyline into the same bins
  // reproduces it exactly under the right convention - and, asserted below as
  // its own negative control, NOT under the wrong one.
  const data::DataLibrary lib = photon_lib();
  data::Material w = water(lib);
  geometry::CsgGeometryBuilder b;
  b.add_cell(geometry::Shape::box({-1, -4, -4}, {9, 4, 4}), &w);
  const geometry::CsgNavigator nav(b.compile());
  const physics::ProcessManager pm = physics::make_photon_processes();
  const transport::LoopConfig cfg;
  constexpr std::uint64_t kHistories = 120;

  // Bins narrow enough that a Compton scatter usually crosses one.
  const std::vector<double> edges = {0.0,  0.05, 0.1,  0.2, 0.4,
                                     0.75, 1.25, 1.75, 2.5};
  tally::TrackLengthTally flux(10.0 * 8.0 * 8.0, edges);
  transport::Tallies t;
  t.flux = &flux;

  TrackRecorder recorder(TrackCaps{kHistories, 8192, 400000});
  run_photons(nav, pm, cfg, t, recorder, nullptr, kHistories, 2.0,
              {-0.999, 0, 0});

  const std::size_t bins = flux.bins();
  REQUIRE(bins == edges.size() - 1);
  std::vector<double> by_last(bins, 0.0);
  std::vector<double> by_first(bins, 0.0);
  const std::vector<TrackVertex> &v = recorder.vertices();
  const auto bin_of = [&](double energy) {
    for(std::size_t i = 0; i + 1 < edges.size(); ++i)
      if(energy >= edges[i] && energy < edges[i + 1])
        return i;
    return bins; // outside the tallied spectrum, as the tally would say
  };
  for(const Track &tr : recorder.tracks())
    for(std::size_t i = 1; i < tr.vertex_count; ++i)
    {
      const TrackVertex &a = v[tr.first_vertex + i - 1];
      const TrackVertex &c = v[tr.first_vertex + i];
      const double length = (c.position - a.position).norm();
      const std::size_t last = bin_of(c.energy);
      const std::size_t first = bin_of(a.energy);
      if(last < bins)
        by_last[last] += length;
      if(first < bins)
        by_first[first] += length;
    }

  bool any_difference = false;
  for(std::size_t bin = 0; bin < bins; ++bin)
  {
    INFO("bin " << bin << " [" << edges[bin] << ", " << edges[bin + 1] << ")");
    const double booked =
        flux.region_results(0, bin).mean() * static_cast<double>(kHistories);
    if(booked == 0.0 && by_last[bin] == 0.0)
      continue;
    REQUIRE_THAT(by_last[bin], Catch::Matchers::WithinRel(booked, 1e-12));
    if(std::abs(by_first[bin] - booked) > 1e-6 * booked)
      any_difference = true;
  }
  // THE NEGATIVE CONTROL: the two readings really are different here, so the
  // agreement above is a statement about the convention and not about a run
  // where every segment happened to share a bin.
  REQUIRE(any_difference);
}

#endif // NSE_TEST_DATA_DIR
