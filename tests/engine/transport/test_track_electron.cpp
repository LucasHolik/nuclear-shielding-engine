// THE ELECTRON LOOP RECORDS THE CORNER IT TURNED (Phase 9 G4b, T5).
//
// This is the hinge of the whole stage, and G3-D8 already found the defect
// once with a heatmap as the casualty. With multiple scattering on, a
// condensed-history step is NOT a straight line: the random hinge splits it
// into two straight sub-moves with a rotation between them. A polyline built
// per STEP would draw a chord through space the electron never occupied - and
// every total in the project would still balance, because the length is right
// and only its placement is wrong. For the mesh that was a smeared heatmap;
// for the recorder the picture IS the output, so the drawn track would simply
// cut the corner.
//
// G4-D10 answers it by CONSUMING the array the loop already builds rather than
// adding a push of its own: electron_loop.cpp's `moves` / `note()` decompose
// the step into the straight sub-moves it actually walked, and G4 widens their
// gate from "a mesh is wired" to "a mesh or a recorder is wired". That is the
// thing these cases have to be able to tell apart from the obvious wrong
// wiring, so they are POSITIONAL and they run in EVERY MS MODE - off, legacy
// hinge, and exact boundaries - on G3's M7 precedent, because the four move
// shapes are what is being got right and a case run in one mode says nothing
// about the other two.
//
// TWO INSTRUMENTS, AND THEY FAIL DIFFERENTLY:
//   * THE VERTEX COUNT AND THE CORNER. A one-step history in a box far larger
//     than the electron's range records the entry vertex plus one vertex per
//     sub-move: TWO vertices with MS off, THREE with a hinge. A chord
//     implementation records two in every mode, so the count alone separates
//     them - and the corner is then asserted geometrically, as the middle
//     vertex's distance from the straight line joining the other two.
//   * THE MESH AS A SPATIAL WITNESS. Re-scoring the recorded polyline into a
//     mesh identical to the one the loop scored must reproduce it voxel for
//     voxel, in all three modes. That is the same instrument
//     test_track_flight.cpp turns on the flight loop, and it is what catches a
//     sub-move recorded from the wrong origin or with the wrong direction -
//     the two placement errors the G3b review found could keep the whole suite
//     green.
//
// The medium is the synthetic strong scatterer G3b built for exactly this
// (electron_scattering_fixture.hpp): isotropic elastic scattering with a large
// cross section, so a hinge deflection is visible in a voxel rather than in a
// sixth digit.

#include "electron_scattering_fixture.hpp"

#include "nse/data/data_library.hpp"
#include "nse/data/material.hpp"
#include "nse/geometry/csg.hpp"
#include "nse/geometry/csg_navigator.hpp"
#include "nse/physics/electron_process_manager.hpp"
#include "nse/random/rng.hpp"
#include "nse/tally/mesh_grid.hpp"
#include "nse/tally/mesh_tally.hpp"
#include "nse/tally/track_length_tally.hpp"
#include "nse/transport/electron_loop.hpp"
#include "nse/transport/particle.hpp"
#include "nse/transport/particle_stack.hpp"
#include "nse/transport/track_recorder.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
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

namespace
{

constexpr std::uint64_t kSeed = 0xE1EC7405ull;

// The three MS modes, named, so every case below is run in all of them and a
// failure says which one.
struct MsMode
{
  const char *name;
  bool ms;
  bool exact;
  // How many vertices a ONE-STEP history records: the entry vertex plus one
  // per sub-move. A chord implementation would record 2 in all three.
  std::size_t vertices_per_step;
};

const MsMode kModes[] = {{"MS off", false, false, 2},
                         {"legacy hinge", true, false, 3},
                         {"exact boundaries", true, true, 3}};

// A CUTOFF HIGH ENOUGH THAT ONE STEP IS A LONG ONE. The synthetic medium
// stops 4 MeV per cm and scatters isotropically at ~36 per cm, so the step
// length decides everything about how visible a hinge is: at the default 1 keV
// cutoff a whole residual range is ~1e-3 cm, which is 4% of one elastic mean
// free path and deflects through almost nothing (M7 next door has to SEARCH
// its histories for a large deflection for exactly this reason). Cutting off
// at 0.5 MeV instead makes the residual range 0.5 cm - some eighteen mean free
// paths - so the direction after the hinge is unrelated to the direction
// before it and the corner is unmissable.
//
// The residual range that buys is ~0.84 cm, which is READ from the material
// rather than predicted here: the tables are built by integrating the
// interpolated stopping power, so a figure derived from "4 MeV per cm" would
// be a prose number that drifts from its own arithmetic. What the cases assert
// is the BAND it has to be in for them to mean anything - long enough to
// scatter through, short enough to sit inside the box and the mesh - and every
// exact comparison is against the value the material reports.
inline constexpr double kCutoffMeV = 0.5;
inline constexpr double kEnergyMeV = 2.5;

// A step that takes the whole residual range in one go, so every history below
// is exactly ONE step and the vertex count is a statement about the move block
// rather than about how many steps happened to fit. `f_max = 0.9` puts the
// fractional-energy step below the cutoff, which is what makes the range cap
// the binding one; `s_max = inf` takes the MS step cap out of it.
transport::LoopConfig one_step_config(const MsMode &mode)
{
  transport::LoopConfig cfg;
  cfg.energy_cutoff = kCutoffMeV;
  cfg.electron_ms = mode.ms;
  cfg.electron_exact_boundaries = mode.exact;
  cfg.electron_f_max = 0.9;
  cfg.electron_s_max = std::numeric_limits<double>::infinity();
  return cfg;
}

// The perpendicular distance of `mid` from the straight line through `a` and
// `b` - zero exactly when the three are collinear, which is what a chord-drawn
// track would be.
double off_chord(const core::Vec3 &a, const core::Vec3 &mid,
                 const core::Vec3 &b)
{
  const core::Vec3 chord = b - a;
  const double len = chord.norm();
  if(len == 0.0)
    return (mid - a).norm();
  const core::Vec3 u = chord * (1.0 / len);
  const core::Vec3 d = mid - a;
  const core::Vec3 along = u * d.dot(u);
  return (d - along).norm();
}

// Re-score one history's recorded polyline into `witness`, one straight
// segment per consecutive pair of vertices. The weight is the track's start
// weight, which is the weight it kept: these cases run analog, and a vertex
// carries position and energy and not weight (G4-D5).
//
// The energy is the segment's LAST vertex's - vertex i for the segment from
// i-1 to i - which is the corrected reading of G4-D5 and the one the case at
// the foot of this file pins against a binned flux tally. Inert under the mode
// A witness used here, and spelled correctly anyway so a mode-B witness could
// be handed the same helper.
void score_history_into(MeshTally &witness, const TrackRecorder &r,
                        std::uint64_t history)
{
  const std::vector<TrackVertex> &v = r.vertices();
  for(const Track &t : r.tracks())
  {
    if(t.history != history)
      continue;
    for(std::size_t i = 1; i < t.vertex_count; ++i)
    {
      const core::Vec3 &a = v[t.first_vertex + i - 1].position;
      const core::Vec3 &b = v[t.first_vertex + i].position;
      const core::Vec3 delta = b - a;
      const double length = delta.norm();
      if(length == 0.0)
        continue;
      witness.score(a, delta * (1.0 / length), length,
                    v[t.first_vertex + i].energy, t.start_weight);
    }
  }
}

} // namespace

TEST_CASE("G4 T5 - the electron loop records its sub-moves, not the chord",
          "[transport][tracks][electron][wiring][committed]")
{
  const data::DataLibrary lib = test::scattering_lib();
  data::Material mat =
      data::Material::from_atom_fractions("D", {{1, 1.0}}, 1.0);
  const data::MsConfig ms = test::ms_config();
  mat.bind_electron(lib, {}, nullptr, &ms);
  const geometry::CsgNavigator nav = test::electron_box(&mat);

  constexpr std::uint64_t kHistories = 60;
  const double energy = kEnergyMeV;
  const double r_res = mat.electron_restricted_range(energy) -
                       mat.electron_restricted_range(kCutoffMeV);
  // Several elastic mean free paths (~1/36 cm each), so a hinge really turns
  // the electron; and far inside the box, so no face interrupts a step and
  // every history is the interior arm of its mode.
  REQUIRE(r_res > 0.5);
  REQUIRE(r_res < 0.5 * test::kBox);

  for(const MsMode &mode : kModes)
  {
    INFO(mode.name);
    const transport::LoopConfig cfg = one_step_config(mode);
    tally::TrackLengthTally flux(1.0);
    transport::Tallies t;
    t.flux = &flux;
    TrackRecorder recorder(TrackCaps{kHistories, 4096, 100000});
    const transport::ElectronLoop loop(nav, cfg, t, nullptr,
                                       Instrumentation{&recorder});
    ParticleStack stack;
    for(std::uint64_t k = 0; k < kHistories; ++k)
    {
      random::Rng rng(kSeed, k);
      Particle p;
      p.type = ParticleType::electron;
      p.energy = energy;
      p.position = {0, 0, 0};
      p.direction = {1, 0, 0};
      p.history = k;
      stack.clear();
      (void)loop.transport(p, rng, stack);
      REQUIRE(stack.empty());
      flux.commit();
    }

    CHECK_FALSE(recorder.open());
    CHECK(recorder.tracks_dropped() == 0);
    CHECK(recorder.vertices_dropped() == 0);
    REQUIRE(recorder.tracks_recorded() == kHistories);

    // ONE STEP, TAKING THE WHOLE RESIDUAL RANGE: what the flux tally booked is
    // the range itself, in every history, so the vertex count below is a
    // statement about the move block and not about a step count.
    REQUIRE_THAT(flux.region_results(0, 0).mean(),
                 Catch::Matchers::WithinRel(r_res, 1e-12));

    const std::vector<TrackVertex> &v = recorder.vertices();
    std::size_t real_corners = 0;
    for(const Track &tr : recorder.tracks())
    {
      INFO("history " << tr.history);
      // THE ANTI-CHORD ASSERTION, AND IT IS A COUNT. A step-level push would
      // record the entry vertex and the landing point - two vertices - in
      // every mode; the sub-move wiring records one vertex per straight move,
      // which is two with MS off and THREE either side of a hinge.
      REQUIRE(tr.vertex_count == mode.vertices_per_step);
      CHECK(tr.end == TrackEnd::cutoff); // the step took the whole range
      CHECK(tr.start_energy == energy);
      // The entry vertex is where the loop received the particle.
      CHECK(v[tr.first_vertex].position == core::Vec3{0, 0, 0});

      // The sub-move lengths sum to the step the tally booked, whatever the
      // hinge did with the direction between them.
      double walked = 0.0;
      for(std::size_t i = 1; i < tr.vertex_count; ++i)
        walked += (v[tr.first_vertex + i].position -
                   v[tr.first_vertex + i - 1].position)
                      .norm();
      REQUIRE_THAT(walked, Catch::Matchers::WithinRel(r_res, 1e-9));

      if(tr.vertex_count == 3)
      {
        // ...and the corner is a real one: the chord from the first vertex to
        // the last is SHORTER than the path, and the hinge vertex sits off it.
        const core::Vec3 &a = v[tr.first_vertex].position;
        const core::Vec3 &mid = v[tr.first_vertex + 1].position;
        const core::Vec3 &b = v[tr.first_vertex + 2].position;
        CHECK((b - a).norm() <= walked);
        if(off_chord(a, mid, b) > 0.01 * r_res)
          ++real_corners;
      }
    }

    if(mode.vertices_per_step == 3)
    {
      // Isotropic scattering deflects most steps hard, but a hinge is free to
      // turn through nearly nothing - so what is required is that the corner
      // is REAL in most histories rather than in every one. A chord
      // implementation scores zero here and fails the vertex count above as
      // well; this is the geometric half, and it is what would catch a hinge
      // vertex recorded at the step's start or at its end.
      INFO("histories with a corner off the chord: " << real_corners);
      REQUIRE(real_corners > kHistories / 2);
    }
  }
}

TEST_CASE("G4 T5 - the electron polyline is the sub-moves the mesh scored, in "
          "every MS mode",
          "[transport][tracks][electron][mesh][wiring][committed]")
{
  // The spatial witness (see the file header): two pictures of the same walk,
  // one laid down by the loop's own mesh and one by re-scoring the recorded
  // polyline. They agree voxel for voxel or a sub-move was recorded from the
  // wrong origin, along the wrong direction, or not at all.
  //
  // Multi-step histories here, deliberately: the case above is one step and
  // therefore one move shape per mode, and this one lets the electron run to
  // its cutoff over many steps so the hinge, the step cap and the terminal
  // deposit all appear in the same track.
  const data::DataLibrary lib = test::scattering_lib();
  data::Material mat =
      data::Material::from_atom_fractions("D", {{1, 1.0}}, 1.0);
  const data::MsConfig ms = test::ms_config();
  mat.bind_electron(lib, {}, nullptr, &ms);
  const geometry::CsgNavigator nav = test::electron_box(&mat);

  constexpr std::uint64_t kHistories = 40;
  // Sized to the WALK, not to the geometry: the whole residual range is under
  // a centimetre, so the padded box M7 uses (twelve centimetres across) would
  // put every history inside a single voxel and the comparison would be about
  // nothing. 0.05 cm voxels put a dozen or more under even a perfectly
  // straight track, and the box contains the whole walk in every direction.
  const MeshGrid grid({-1.2, -1.2, -1.2}, {1.2, 1.2, 1.2}, 48, 48, 48);

  for(const MsMode &mode : kModes)
  {
    INFO(mode.name);
    transport::LoopConfig cfg;
    cfg.energy_cutoff = kCutoffMeV;
    cfg.electron_ms = mode.ms;
    cfg.electron_exact_boundaries = mode.exact;

    MeshTally mesh(grid, MeshResponse{});
    MeshTally witness(grid, MeshResponse{});
    tally::TrackLengthTally flux(1.0);
    transport::Tallies t;
    t.mesh = &mesh;
    t.flux = &flux;
    TrackRecorder recorder(TrackCaps{kHistories, 65536, 2000000});
    const transport::ElectronLoop loop(nav, cfg, t, nullptr,
                                       Instrumentation{&recorder});
    ParticleStack stack;
    for(std::uint64_t k = 0; k < kHistories; ++k)
    {
      random::Rng rng(kSeed, k);
      Particle p;
      p.type = ParticleType::electron;
      p.energy = kEnergyMeV;
      p.position = {0, 0, 0};
      p.direction = {1, 0, 0};
      p.history = k;
      stack.clear();
      (void)loop.transport(p, rng, stack);
      REQUIRE(stack.empty());
      flux.commit();
      mesh.commit();
      score_history_into(witness, recorder, k);
      witness.commit();
    }
    mesh.settle();
    witness.settle();

    CHECK_FALSE(recorder.open());
    CHECK(recorder.tracks_dropped() == 0);
    CHECK(recorder.vertices_dropped() == 0);
    REQUIRE(recorder.tracks_recorded() == kHistories);
    // A many-step walk, not a one-step one: the comparison below is about a
    // path with corners in it.
    REQUIRE(recorder.vertices().size() > 10 * kHistories);

    // The polyline's total length is the track length the flux tally booked.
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
    REQUIRE_THAT(polyline, Catch::Matchers::WithinRel(booked, 1e-9));

    // ...and it is the same length in the same places.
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
    INFO("lit voxels " << touched);
    REQUIRE(touched > 10);
  }
}

TEST_CASE("G4 T5 - the electron loop names how its tracks ended",
          "[transport][tracks][electron][wiring][committed]")
{
  // G4-O5: the end reason has no consumer until G6, so nothing but a test can
  // stop it rotting - and `unknown`, the value an exit that forgot to name
  // itself leaves behind, is checked in RELEASE too, where end_track()'s Debug
  // assertion is not there to catch it. The electron loop reaches two of the
  // six reasons: it runs to the energy floor, or it leaves the geometry.
  const data::DataLibrary lib = test::scattering_lib();
  data::Material mat =
      data::Material::from_atom_fractions("D", {{1, 1.0}}, 1.0);
  const data::MsConfig ms = test::ms_config();
  mat.bind_electron(lib, {}, nullptr, &ms);

  constexpr std::uint64_t kHistories = 40;

  struct Arm
  {
    const char *name;
    double half_width_cm; // the box the electron is fired into
    double energy_MeV;
    TrackEnd expected;
  };
  // A big box swallows the whole range; a box thinner than one step does not.
  const Arm arms[] = {{"cutoff", test::kBox, 1.0, TrackEnd::cutoff},
                      {"escaped", 0.002, 1.0, TrackEnd::escaped}};

  for(const Arm &arm : arms)
  {
    INFO(arm.name);
    geometry::CsgGeometryBuilder b;
    b.add_cell(
        geometry::Shape::box({-arm.half_width_cm, -test::kBox, -test::kBox},
                             {arm.half_width_cm, test::kBox, test::kBox}),
        &mat);
    const geometry::CsgNavigator nav(b.compile());

    transport::LoopConfig cfg;
    cfg.electron_ms = true;
    TrackRecorder recorder(TrackCaps{kHistories, 65536, 2000000});
    const transport::ElectronLoop loop(nav, cfg, transport::Tallies{}, nullptr,
                                       Instrumentation{&recorder});
    ParticleStack stack;
    for(std::uint64_t k = 0; k < kHistories; ++k)
    {
      random::Rng rng(kSeed, k);
      Particle p;
      p.type = ParticleType::electron;
      p.energy = arm.energy_MeV;
      p.position = {0, 0, 0};
      p.direction = {1, 0, 0};
      p.history = k;
      stack.clear();
      (void)loop.transport(p, rng, stack);
      REQUIRE(stack.empty());
    }

    CHECK_FALSE(recorder.open());
    REQUIRE(recorder.tracks_recorded() == kHistories);
    bool saw_it = false;
    for(const Track &tr : recorder.tracks())
    {
      REQUIRE(tr.end != TrackEnd::unknown);
      if(tr.end == arm.expected)
        saw_it = true;
    }
    CHECK(saw_it);
  }
}

TEST_CASE("G4 T5 - an electron segment carries the energy the flux tally "
          "booked for it",
          "[transport][tracks][electron][wiring][committed]")
{
  // The energy half of T5, and the electron loop reaches it by a different
  // route from the flight loop's: the flux tally is scored ONCE per step with
  // the whole traversed length, while the recorder records one vertex per
  // SUB-MOVE. The per-bin identity survives that only because the sub-moves of
  // one step share the step's energy and their lengths sum to `traversed` - so
  // folding the polyline into the tally's own energy bins reproduces it bin for
  // bin, exactly as it does for a flight step.
  //
  // The convention is the corrected one (track_recorder.hpp): a segment's
  // energy is its LAST vertex's, and the disagreement with the other reading is
  // asserted below as its own control, because the electron's energy falls at
  // EVERY step - a run where the two readings agreed would be one where nothing
  // slowed down.
  const data::DataLibrary lib = test::scattering_lib();
  data::Material mat =
      data::Material::from_atom_fractions("D", {{1, 1.0}}, 1.0);
  const data::MsConfig ms = test::ms_config();
  mat.bind_electron(lib, {}, nullptr, &ms);
  const geometry::CsgNavigator nav = test::electron_box(&mat);

  constexpr std::uint64_t kHistories = 30;
  const std::vector<double> edges = {0.0, 0.25, 0.5, 1.0, 1.5, 2.0, 3.0};

  for(const MsMode &mode : kModes)
  {
    INFO(mode.name);
    transport::LoopConfig cfg;
    cfg.electron_ms = mode.ms;
    cfg.electron_exact_boundaries = mode.exact;

    tally::TrackLengthTally flux(1.0, edges);
    transport::Tallies t;
    t.flux = &flux;
    TrackRecorder recorder(TrackCaps{kHistories, 65536, 2000000});
    const transport::ElectronLoop loop(nav, cfg, t, nullptr,
                                       Instrumentation{&recorder});
    ParticleStack stack;
    for(std::uint64_t k = 0; k < kHistories; ++k)
    {
      random::Rng rng(kSeed, k);
      Particle p;
      p.type = ParticleType::electron;
      p.energy = kEnergyMeV;
      p.position = {0, 0, 0};
      p.direction = {1, 0, 0};
      p.history = k;
      stack.clear();
      (void)loop.transport(p, rng, stack);
      REQUIRE(stack.empty());
      flux.commit();
    }

    const std::size_t bins = flux.bins();
    REQUIRE(bins == edges.size() - 1);
    const auto bin_of = [&](double energy) {
      for(std::size_t i = 0; i + 1 < edges.size(); ++i)
        if(energy >= edges[i] && energy < edges[i + 1])
          return i;
      return bins; // outside the tallied spectrum, as the tally would say
    };
    std::vector<double> by_last(bins, 0.0);
    std::vector<double> by_first(bins, 0.0);
    const std::vector<TrackVertex> &v = recorder.vertices();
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
      INFO("bin " << bin << " [" << edges[bin] << ", " << edges[bin + 1]
                  << ")");
      const double booked =
          flux.region_results(0, bin).mean() * static_cast<double>(kHistories);
      if(booked == 0.0 && by_last[bin] == 0.0)
        continue;
      // A tolerance, not `==`: a segment's length is recomputed here as
      // |b - a| where the loop passed the length it already held, and a step's
      // sub-move lengths are summed here in a different order from the one the
      // loop added them in.
      REQUIRE_THAT(by_last[bin], Catch::Matchers::WithinRel(booked, 1e-9));
      if(std::abs(by_first[bin] - booked) > 1e-6 * booked)
        any_difference = true;
    }
    REQUIRE(any_difference);
  }
}

#ifdef NSE_TEST_DATA_DIR

TEST_CASE("G4 T5 review - a hard event that destroys the primary names its "
          "exit",
          "[transport][tracks][electron][wiring][committed]")
{
  // THE EXIT G4b's OWN COUNT MISSED. T5 states that the electron loop has six
  // exits - the early return and five `break`s - and that `unknown` is
  // therefore never a recorded value. It has SEVEN: in-flight annihilation
  // (E5, D-E5-3) kills the positron INSIDE proc->sample(), and the loop then
  // left through the `while(p.alive)` condition rather than through a `break`,
  // so the `TrackEnd reason` local was never assigned. With a recorder wired
  // that closed the track as `unknown` - which aborts a Debug run on
  // end_track()'s assertion, and in Release is exactly the rotted field G4-O5
  // and the two censuses above exist to prevent.
  //
  // It is driven with the REAL data rather than the synthetic scatterer of the
  // cases above, because the annihilation channel has to actually fire: the
  // Heitler cross section is analytic but its competition is the continuous
  // step, and aluminium at a few MeV is where the two are comparable.
  const data::DataLibrary lib = data::DataLibrary::open(
      std::filesystem::path(NSE_TEST_DATA_DIR) / "processed" / "electron.bin");
  data::Material al =
      data::Material::from_atom_fractions("Al", {{13, 1.0}}, 2.70);
  al.bind_electron(lib); // +inf thresholds: every other hard channel closed

  geometry::CsgGeometryBuilder b;
  b.add_cell(geometry::Shape::box({-test::kBox, -test::kBox, -test::kBox},
                                  {test::kBox, test::kBox, test::kBox}),
             &al);
  const geometry::CsgNavigator nav(b.compile());

  const physics::ElectronProcessManager epm =
      physics::make_electron_processes(nullptr, 1e-3,
                                       /*in_flight_annihilation=*/true);
  // The channel is open for positrons and shut for electrons, so what follows
  // is about an event that can happen rather than about one that cannot.
  REQUIRE(epm.sigma_hard_total(al, 3.0, ParticleType::positron) > 0.0);
  REQUIRE(epm.sigma_hard_total(al, 3.0, ParticleType::electron) == 0.0);

  constexpr std::uint64_t kHistories = 200;
  transport::LoopConfig cfg;
  TrackRecorder recorder(TrackCaps{kHistories, 65536, 2000000});
  const transport::ElectronLoop loop(nav, cfg, transport::Tallies{}, &epm,
                                     Instrumentation{&recorder});

  ParticleStack stack;
  for(std::uint64_t k = 0; k < kHistories; ++k)
  {
    random::Rng rng(kSeed, k);
    Particle p;
    p.type = ParticleType::positron;
    p.energy = 5.0;
    p.position = {0, 0, 0};
    p.direction = {1, 0, 0};
    p.history = k;
    stack.clear();
    // The primary only: the annihilation photons (in flight, or the two the
    // at-rest terminate() emits) are photons and belong to the other loop.
    (void)loop.transport(p, rng, stack);
  }

  CHECK_FALSE(recorder.open());
  REQUIRE(recorder.tracks_recorded() == kHistories);
  std::size_t annihilated = 0;
  for(const Track &tr : recorder.tracks())
  {
    INFO("history " << tr.history);
    // The assertion this case exists for, and it is checked in RELEASE too:
    // end_track()'s Debug assertion is not there to catch it.
    REQUIRE(tr.end != TrackEnd::unknown);
    if(tr.end == TrackEnd::absorbed)
      ++annihilated;
  }
  // The channel really fired - otherwise the case above would pass on a run in
  // which every positron simply reached the cutoff. Asserted as "more than
  // none" rather than at the measured figure (27 of these 200 annihilate in
  // flight, the other 173 reaching the cutoff), because the count is a
  // property of the data and not of the exit under test.
  INFO("positrons annihilated in flight: " << annihilated);
  REQUIRE(annihilated > 0);
}

#endif // NSE_TEST_DATA_DIR
