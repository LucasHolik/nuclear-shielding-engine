// ChunkPartial (Phase 9 G2-D4) and the merge chain under it (G2-D3, G2-D5).
//
// These cases drive the merge DIRECTLY rather than through a run, and they
// were written a stage before anything in the engine called it: the arithmetic
// and the refusals were testable then, in a diff with nothing concurrent in
// it, so that when the threads arrived at G2b nothing about the fold was still
// in question. They stay at that level now that Simulation::run is the caller
// - test_reduction.cpp is the same fold seen from a run, one level up.
//
// What is pinned here:
//   * the partial clones exactly the wired slots, and its view() points at
//     its OWN objects;
//   * the fold is a LEFT FOLD in chunk index order, and is a pure function of
//     the partial sequence - the order the partials were FILLED does not
//     enter, which is precisely what makes execution order free and merge
//     order fixed (G2-D3);
//   * the refusals: aliased slots, a shape mismatch, and an open history
//     (G2-D5) - each all-or-nothing, leaving the master untouched;
//   * clear-then-reuse is indistinguishable from a fresh clone, which is what
//     makes a pooled partial safe to hand back.

#include "nse/sim/chunk_partial.hpp"

#include "nse/data/material.hpp"
#include "nse/geometry/slab_geometry.hpp"
#include "nse/physics/process_manager.hpp"
#include "nse/sim/simulation.hpp"
#include "nse/tally/energy_deposition_tally.hpp"
#include "nse/tally/surface_tally.hpp"
#include "nse/tally/track_length_tally.hpp"
#include "nse/transport/source.hpp"
#include "nse/transport/transport_loop.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <vector>

using nse::sim::AuditMoments;
using nse::sim::ChunkPartial;
using nse::tally::EnergyDepositionTally;
using nse::tally::MomentAccumulator;
using nse::tally::SurfaceTally;
using nse::tally::TrackLengthTally;
using nse::transport::Tallies;

namespace
{

constexpr std::size_t kCells = 3;
const std::vector<double> kVolumes = {2.0, 3.0, 5.0};
const std::vector<double> kEdges = {0.1, 1.0, 5.0, 20.0};

// Every slot of the wiring struct, owned. Hand-wired on purpose: the physics
// suite wires Tallies by hand and the partial has to serve those runs too,
// which is the whole argument for cloning the wired slots rather than a
// TallySet (G2-D4).
struct Wiring
{
  SurfaceTally transmission, uncollided;
  TrackLengthTally flux{kVolumes, kEdges};
  EnergyDepositionTally deposition{kCells};
  TrackLengthTally flux_photon{kVolumes, kEdges};
  TrackLengthTally flux_neutron{kVolumes, kEdges};
  TrackLengthTally flux_electron{kVolumes, kEdges};
  AuditMoments audit;

  Tallies view()
  {
    Tallies t;
    t.transmission = &transmission;
    t.uncollided = &uncollided;
    t.flux = &flux;
    t.deposition = &deposition;
    t.flux_photon = &flux_photon;
    t.flux_neutron = &flux_neutron;
    t.flux_electron = &flux_electron;
    return t;
  }
};

// A reproducible per-history score pattern. Not physics - just numbers that
// differ per history, per cell and per bin, so a mis-indexed merge cannot
// hide behind symmetry. The spread is deliberately wide (the 1e3 factor) so
// the variance is not dominated by one term.
double score_of(std::uint64_t history, std::size_t cell, std::size_t bin)
{
  const double h = static_cast<double>(history);
  const double c = static_cast<double>(cell);
  const double b = static_cast<double>(bin);
  return 1.0 + 0.5 * c + 0.25 * b + (h * 37.0 - 1000.0 * (h > 50 ? 1.0 : 0.0));
}

// Run one history into a wiring view: score every slot, then commit, exactly
// as Simulation's commit_tallies() does.
void run_history(const Tallies &t, AuditMoments &audit, std::uint64_t history)
{
  const double w = 1.0 + 0.01 * static_cast<double>(history % 7);
  t.transmission->score(w);
  if(history % 3 == 0)
    t.uncollided->score(w);
  for(std::size_t cell = 0; cell < kCells; ++cell)
  {
    t.deposition->score(cell, w, score_of(history, cell, 0));
    for(std::size_t bin = 0; bin < 3; ++bin)
    {
      const double e = kEdges[bin] + 0.01;
      t.flux->score(cell, w, score_of(history, cell, bin), e);
      t.flux_photon->score(cell, w, score_of(history, cell, bin) * 0.5, e);
      t.flux_neutron->score(cell, w, score_of(history, cell, bin) * 0.25, e);
      t.flux_electron->score(cell, w, score_of(history, cell, bin) * 0.125, e);
    }
  }
  t.transmission->commit();
  t.uncollided->commit();
  t.flux->commit();
  t.deposition->commit();
  t.flux_photon->commit();
  t.flux_neutron->commit();
  t.flux_electron->commit();

  audit.source.add(w * 2.0);
  audit.deposited.add(w * 1.5);
  audit.escaped.add(w * 0.5);
  audit.q_released.add(0.0);
}

void require_same_moments(const MomentAccumulator &a,
                          const MomentAccumulator &b)
{
  REQUIRE(a.count() == b.count());
  REQUIRE(a.mean() == b.mean());
  REQUIRE(a.m2() == b.m2());
  REQUIRE(a.max_score() == b.max_score());
}

// Every number a wiring holds, compared bit for bit. This is the shape V-P9a
// will compare across thread counts.
void require_same_results(Wiring &a, Wiring &b)
{
  require_same_moments(a.transmission.results(), b.transmission.results());
  require_same_moments(a.uncollided.results(), b.uncollided.results());
  for(std::size_t cell = 0; cell < kCells; ++cell)
  {
    INFO("cell " << cell);
    require_same_moments(a.deposition.results(cell),
                         b.deposition.results(cell));
    for(std::size_t bin = 0; bin < a.flux.bins(); ++bin)
    {
      INFO("bin " << bin);
      require_same_moments(a.flux.region_results(cell, bin),
                           b.flux.region_results(cell, bin));
      require_same_moments(a.flux_photon.region_results(cell, bin),
                           b.flux_photon.region_results(cell, bin));
      require_same_moments(a.flux_neutron.region_results(cell, bin),
                           b.flux_neutron.region_results(cell, bin));
      require_same_moments(a.flux_electron.region_results(cell, bin),
                           b.flux_electron.region_results(cell, bin));
    }
  }
  require_same_moments(a.audit.source, b.audit.source);
  require_same_moments(a.audit.deposited, b.audit.deposited);
  require_same_moments(a.audit.escaped, b.audit.escaped);
  require_same_moments(a.audit.q_released, b.audit.q_released);
}

} // namespace

TEST_CASE("a chunk partial clones the wired slots and scores into its own",
          "[sim][chunk][tally]")
{
  Wiring master;
  const Tallies mv = master.view();
  ChunkPartial partial(mv);
  const Tallies pv = partial.view();

  // Same slots present...
  REQUIRE(pv.transmission != nullptr);
  REQUIRE(pv.uncollided != nullptr);
  REQUIRE(pv.flux != nullptr);
  REQUIRE(pv.deposition != nullptr);
  REQUIRE(pv.flux_photon != nullptr);
  REQUIRE(pv.flux_neutron != nullptr);
  REQUIRE(pv.flux_electron != nullptr);
  // ...and every one of them is a DIFFERENT object. A partial that handed
  // back the master's pointers would look correct at one thread and
  // double-count at two.
  REQUIRE(pv.transmission != mv.transmission);
  REQUIRE(pv.uncollided != mv.uncollided);
  REQUIRE(pv.flux != mv.flux);
  REQUIRE(pv.deposition != mv.deposition);
  REQUIRE(pv.flux_photon != mv.flux_photon);
  REQUIRE(pv.flux_neutron != mv.flux_neutron);
  REQUIRE(pv.flux_electron != mv.flux_electron);

  // Cloned EMPTY, and cloned to the master's shape.
  REQUIRE(pv.flux->regions() == kCells);
  REQUIRE(pv.flux->bins() == kEdges.size() - 1);
  REQUIRE(pv.flux->volume(1) == kVolumes[1]);
  REQUIRE(pv.deposition->regions() == kCells);
  REQUIRE(pv.flux->region_results(0, 0).count() == 0);
  REQUIRE(pv.transmission->results().count() == 0);

  // Scoring through the view leaves the master untouched until the fold.
  run_history(pv, partial.audit(), 0);
  REQUIRE(pv.transmission->results().count() == 1);
  REQUIRE(mv.transmission->results().count() == 0);

  partial.merge_into(mv, master.audit);
  REQUIRE(mv.transmission->results().count() == 1);
  REQUIRE(mv.flux->region_results(2, 1).count() == 1);
  REQUIRE(master.audit.source.count() == 1);
}

TEST_CASE("a partial clones only the slots that are wired",
          "[sim][chunk][tally]")
{
  // The common case: most runs wire two or three slots. A partial that
  // materialised all seven would allocate a mesh nobody asked for.
  SurfaceTally transmission;
  EnergyDepositionTally deposition{kCells};
  Tallies master;
  master.transmission = &transmission;
  master.deposition = &deposition;

  ChunkPartial partial(master);
  const Tallies pv = partial.view();
  REQUIRE(pv.transmission != nullptr);
  REQUIRE(pv.deposition != nullptr);
  REQUIRE(pv.uncollided == nullptr);
  REQUIRE(pv.flux == nullptr);
  REQUIRE(pv.flux_photon == nullptr);
  REQUIRE(pv.flux_neutron == nullptr);
  REQUIRE(pv.flux_electron == nullptr);

  AuditMoments audit;
  pv.transmission->score(1.0);
  pv.transmission->commit();
  pv.deposition->score(0, 1.0, 4.0);
  pv.deposition->commit();
  partial.merge_into(master, audit);
  REQUIRE(transmission.results().count() == 1);
  REQUIRE(deposition.results(0).mean() == 4.0);
}

TEST_CASE("a partial refuses aliased slots", "[sim][chunk][tally]")
{
  // Two slots pointing at one object cannot be cloned into two without
  // double-merging it - and such a run is ALREADY wrong today, because
  // commit_tallies() commits that object twice per history and inflates its
  // N. Refusing names a landmine that has been sitting unlabelled.
  TrackLengthTally shared{kVolumes, kEdges};
  Tallies master;
  master.flux = &shared;
  master.flux_photon = &shared;
  REQUIRE_THROWS_AS(ChunkPartial(master), std::invalid_argument);

  SurfaceTally crossings;
  Tallies surfaces;
  surfaces.transmission = &crossings;
  surfaces.uncollided = &crossings;
  REQUIRE_THROWS_AS(ChunkPartial(surfaces), std::invalid_argument);

  // ...and the same two objects, distinct, are fine.
  TrackLengthTally other{kVolumes, kEdges};
  master.flux_photon = &other;
  REQUIRE_NOTHROW(ChunkPartial(master));

  // The fold checks it too, not only the constructor: a merge_into handed a
  // DIFFERENT wiring than the partial was cloned from would otherwise walk
  // straight past the constructor's check and merge one object twice.
  ChunkPartial partial(master);
  AuditMoments audit;
  Tallies aliased = master;
  aliased.flux_photon = aliased.flux;
  REQUIRE_THROWS_AS(partial.merge_into(aliased, audit), std::invalid_argument);
}

TEST_CASE("a run refuses the aliased wiring the partial refuses",
          "[sim][chunk][tally]")
{
  // ONE RULE, BOTH DOORS. The partial cannot clone one object into two slots,
  // and a RUN wired that way was always wrong for a different reason -
  // commit_tallies() commits each non-null slot once per history, so the
  // shared object is committed twice, its history count inflated and its mean
  // halved under an error bar that says nothing is wrong. Until now nothing
  // detected it; the refusal lives with the wiring struct and is checked where
  // a run is BUILT, before any history transports.
  //
  // Nothing is transported here, so no data library is needed - the point is
  // that the constructor never lets the run exist.
  nse::data::Material lead =
      nse::data::Material::from_atom_fractions("Pb", {{82, 1.0}}, 11.35);
  const nse::geometry::SlabGeometry geo =
      nse::geometry::SlabGeometry::stack({{&lead, 1.0}});
  const nse::physics::ProcessManager pm = nse::physics::make_photon_processes();
  const nse::transport::PencilBeam beam(1.0, {0, 0, 0}, {1, 0, 0});
  const nse::transport::LoopConfig cfg;

  TrackLengthTally shared{kVolumes, kEdges};
  Tallies aliased;
  aliased.flux = &shared;
  aliased.flux_photon = &shared;
  REQUIRE_THROWS_AS(nse::sim::Simulation(geo, pm, beam, cfg, aliased, 1234),
                    std::invalid_argument);
  REQUIRE_THROWS_AS(ChunkPartial(aliased), std::invalid_argument);

  // The same two tallies, distinct, build a run and a partial happily.
  TrackLengthTally other{kVolumes, kEdges};
  Tallies fine = aliased;
  fine.flux_photon = &other;
  REQUIRE_NOTHROW(nse::sim::Simulation(geo, pm, beam, cfg, fine, 1234));
  REQUIRE_NOTHROW(ChunkPartial(fine));
}

TEST_CASE("a tally refuses to be merged with itself", "[sim][chunk][tally]")
{
  // The refusal on the OBJECTS, not only at the reduction's door. Chan's
  // combination of an accumulator with a copy of itself is not an error but an
  // answer - the history count doubles and the second moment with it - so
  // every link in the chain names the rule, and refuses whatever its shape or
  // its emptiness.
  MomentAccumulator acc;
  acc.add(2.0);
  REQUIRE_THROWS_AS(acc.merge(acc), std::invalid_argument);

  SurfaceTally surface;
  surface.score(1.0);
  surface.commit();
  REQUIRE_THROWS_AS(surface.merge(surface), std::invalid_argument);

  TrackLengthTally flux{kVolumes, kEdges};
  REQUIRE_THROWS_AS(flux.merge(flux), std::invalid_argument);

  EnergyDepositionTally deposition{kCells};
  REQUIRE_THROWS_AS(deposition.merge(deposition), std::invalid_argument);

  // Empty refuses exactly as loudly as full: a guard that fires only when
  // there is something to corrupt is one nobody can rely on.
  MomentAccumulator empty;
  REQUIRE_THROWS_AS(empty.merge(empty), std::invalid_argument);
  EnergyDepositionTally no_regions{0};
  REQUIRE_THROWS_AS(no_regions.merge(no_regions), std::invalid_argument);

  // And the audit books, which the reduction folds alongside the slots.
  AuditMoments audit;
  REQUIRE_THROWS_AS(audit.merge(audit), std::invalid_argument);
}

TEST_CASE("a partial refuses to be folded into itself", "[sim][chunk][tally]")
{
  // The aliasing rule wearing its other hat, and the one direction the
  // constructor cannot check: a MASTER that points at the partial's own
  // tallies. It satisfies every other rule by construction - the slots line
  // up and the shapes match, because they are the same objects - and then
  // merges each accumulator with itself. Chan's formula on two copies of one
  // accumulator is not an error, it is an ANSWER: the history count doubles
  // and the second moment with it, and nothing downstream can tell.
  Wiring master;
  ChunkPartial partial(master.view());
  const Tallies pv = partial.view();
  AuditMoments audit;
  for(std::uint64_t h = 0; h < 4; ++h)
    run_history(pv, partial.audit(), h);
  const std::uint64_t before = pv.transmission->results().count();
  const double m2_before = pv.flux->region_results(0, 0).m2();

  REQUIRE_THROWS_AS(partial.merge_into(pv, audit), std::invalid_argument);

  // Refused BEFORE anything moved, like every other refusal here.
  REQUIRE(pv.transmission->results().count() == before);
  REQUIRE(pv.flux->region_results(0, 0).m2() == m2_before);

  // A master sharing just ONE object with the partial is the same fault, and
  // so is one where the shared object sits in a different slot - folding the
  // partial's flux into the partial's flux_photon corrupts both sides.
  Tallies one_shared = master.view();
  one_shared.flux = pv.flux;
  REQUIRE_THROWS_AS(partial.merge_into(one_shared, audit),
                    std::invalid_argument);
  Tallies crossed = master.view();
  crossed.flux_photon = pv.flux;
  REQUIRE_THROWS_AS(partial.merge_into(crossed, audit), std::invalid_argument);

  // THE AUDIT IS THE SAME FAULT WHERE THE SLOT CHECKS CANNOT REACH: it is not
  // one of the seven wired slots, and it folds LAST - so a partial handed its
  // own audit passes every check above and then doubles the four energy books
  // on the way out, with all seven tallies already correctly merged.
  const std::uint64_t audit_before = partial.audit().source.count();
  const double audit_m2 = partial.audit().source.m2();
  Wiring elsewhere;
  REQUIRE_THROWS_AS(partial.merge_into(elsewhere.view(), partial.audit()),
                    std::invalid_argument);
  REQUIRE(partial.audit().source.count() == audit_before);
  REQUIRE(partial.audit().source.m2() == audit_m2);
  REQUIRE(elsewhere.transmission.results().count() == 0);

  // ...and the genuine master still folds, so the check has not simply
  // refused everything.
  REQUIRE_NOTHROW(partial.merge_into(master.view(), master.audit));
  REQUIRE(master.transmission.results().count() == before);
}

TEST_CASE("merging refuses a wiring it was not cloned from",
          "[sim][chunk][tally]")
{
  Wiring master;
  const Tallies mv = master.view();
  ChunkPartial partial(mv);
  AuditMoments audit;

  SECTION("a slot present on one side and not the other")
  {
    Tallies fewer = mv;
    fewer.flux_electron = nullptr;
    REQUIRE_THROWS_AS(partial.merge_into(fewer, audit), std::invalid_argument);
  }

  SECTION("a slot of a different shape")
  {
    // Same slots, different region count: the fold would land energy in the
    // wrong cells, or nowhere.
    const std::vector<double> two_cells = {1.0, 2.0};
    TrackLengthTally narrow{two_cells, kEdges};
    Tallies reshaped = mv;
    reshaped.flux = &narrow;
    REQUIRE_THROWS_AS(partial.merge_into(reshaped, audit),
                      std::invalid_argument);
  }

  SECTION("a slot whose energy edges differ in their last bit")
  {
    std::vector<double> nudged = kEdges;
    nudged[1] = std::nextafter(nudged[1], 2.0);
    TrackLengthTally shifted{kVolumes, nudged};
    Tallies reshaped = mv;
    reshaped.flux_photon = &shifted;
    REQUIRE_THROWS_AS(partial.merge_into(reshaped, audit),
                      std::invalid_argument);
  }

  SECTION("and the refusal leaves the master untouched")
  {
    run_history(partial.view(), partial.audit(), 0);
    Tallies fewer = mv;
    fewer.uncollided = nullptr;
    REQUIRE_THROWS(partial.merge_into(fewer, audit));
    // Not "mostly untouched": nothing at all. A half-folded master is a state
    // no caller could unwind and no later result would look wrong from.
    REQUIRE(master.transmission.results().count() == 0);
    REQUIRE(master.flux.region_results(0, 0).count() == 0);
    REQUIRE(master.deposition.results(0).count() == 0);
  }
}

TEST_CASE("merging or clearing an open history is refused",
          "[sim][chunk][tally]")
{
  // G2-D5. "Uncommitted history in the buffer" cannot be detected by looking
  // at the buffer: a history that scored nothing is legal and leaves all
  // zeros, indistinguishable from a committed one. So the flag exists, and it
  // is maintained in Release as well as Debug.
  Wiring master;
  const Tallies mv = master.view();
  ChunkPartial partial(mv);
  const Tallies pv = partial.view();

  pv.flux->score(0, 1.0, 2.0, 0.5); // scored, never committed
  REQUIRE(pv.flux->dirty());
  REQUIRE_THROWS_AS(partial.merge_into(mv, master.audit), std::logic_error);
  REQUIRE_THROWS_AS(partial.clear(), std::logic_error);
  REQUIRE(master.flux.region_results(0, 0).count() == 0);

  pv.flux->commit();
  REQUIRE_FALSE(pv.flux->dirty());
  REQUIRE_NOTHROW(partial.merge_into(mv, master.audit));
  REQUIRE(master.flux.region_results(0, 0).count() == 1);

  // The same rule on the surface tally, whose buffer is one double.
  SurfaceTally s;
  s.score(1.0);
  REQUIRE(s.dirty());
  REQUIRE_THROWS_AS(s.clear(), std::logic_error);
  SurfaceTally t;
  REQUIRE_THROWS_AS(t.merge(s), std::logic_error);
  s.commit();
  REQUIRE_NOTHROW(t.merge(s));
}

TEST_CASE("a history that scores nothing is still a history",
          "[sim][chunk][tally]")
{
  // The reason the dirty flag is a flag. This history touches no bin at all,
  // so every buffer stays zero - and it must still count toward N, and must
  // still leave the partial clean.
  Wiring master;
  ChunkPartial partial(master.view());
  const Tallies pv = partial.view();
  pv.flux->commit();
  REQUIRE_FALSE(pv.flux->dirty());
  REQUIRE(pv.flux->region_results(0, 0).count() == 1);
  REQUIRE(pv.flux->region_results(0, 0).mean() == 0.0);
}

TEST_CASE("clear leaves a partial indistinguishable from a fresh clone",
          "[sim][chunk][tally]")
{
  // A merged partial is CLEARED and handed back to the pool rather than
  // destroyed, so a run's answer must not depend on which pool slot a chunk
  // happened to get.
  Wiring reused_master, fresh_master;

  ChunkPartial reused(reused_master.view());
  for(std::uint64_t h = 0; h < 9; ++h)
    run_history(reused.view(), reused.audit(), h);
  reused.merge_into(reused_master.view(), reused_master.audit);
  reused.clear();

  ChunkPartial fresh(fresh_master.view());

  // Both now run the SAME histories. If clear() left anything behind, these
  // diverge.
  for(std::uint64_t h = 100; h < 105; ++h)
  {
    run_history(reused.view(), reused.audit(), h);
    run_history(fresh.view(), fresh.audit(), h);
  }
  Wiring a, b;
  reused.merge_into(a.view(), a.audit);
  fresh.merge_into(b.view(), b.audit);
  require_same_results(a, b);
}

TEST_CASE("an empty partial folds as a no-op, and a fold into an empty master "
          "copies",
          "[sim][chunk][tally]")
{
  // Both really happen in the reduction: a pool instance that never ran, and
  // the very first chunk to reach the master.
  Wiring master, reference;
  ChunkPartial worked(master.view());
  for(std::uint64_t h = 0; h < 6; ++h)
  {
    run_history(worked.view(), worked.audit(), h);
    run_history(reference.view(), reference.audit, h);
  }

  // First chunk into an untouched master: a straight copy, bit for bit.
  worked.merge_into(master.view(), master.audit);
  require_same_results(master, reference);

  // Then an empty partial on top: nothing moves.
  ChunkPartial untouched(master.view());
  untouched.merge_into(master.view(), master.audit);
  require_same_results(master, reference);
}

TEST_CASE("the fold is a left fold in chunk order, and execution order is free",
          "[sim][chunk][tally]")
{
  // G2-D3, and this is the property the whole reduction rests on: the master
  // is the left fold of the partial sequence in ASCENDING CHUNK INDEX, and
  // that sequence is a pure function of (histories, chunk size). Which order
  // the partials were FILLED in does not enter - which is exactly what lets
  // workers race through chunks in any order while the answer stays fixed.
  constexpr std::uint64_t kHistories = 40;
  constexpr std::uint64_t kChunk = 7; // deliberately not a divisor
  const std::size_t chunks =
      static_cast<std::size_t>((kHistories + kChunk - 1) / kChunk);

  auto fold = [&](const std::vector<std::size_t> &fill_order, Wiring &into) {
    std::vector<std::unique_ptr<ChunkPartial>> partials;
    for(std::size_t c = 0; c < chunks; ++c)
      partials.push_back(std::make_unique<ChunkPartial>(into.view()));
    // Fill in the caller's order...
    for(std::size_t c : fill_order)
      for(std::uint64_t h = c * kChunk;
          h < std::min<std::uint64_t>((c + 1) * kChunk, kHistories); ++h)
        run_history(partials[c]->view(), partials[c]->audit(), h);
    // ...and fold in INDEX order, always.
    for(std::size_t c = 0; c < chunks; ++c)
      partials[c]->merge_into(into.view(), into.audit);
  };

  std::vector<std::size_t> ascending;
  for(std::size_t c = 0; c < chunks; ++c)
    ascending.push_back(c);
  std::vector<std::size_t> scrambled = {3, 0, 5, 1, 4, 2};
  REQUIRE(scrambled.size() == chunks);

  Wiring in_order, out_of_order, again;
  fold(ascending, in_order);
  fold(scrambled, out_of_order);
  fold(ascending, again);

  require_same_results(in_order, out_of_order);
  require_same_results(in_order, again);
  REQUIRE(in_order.transmission.results().count() == kHistories);
  REQUIRE(in_order.flux.region_results(1, 1).count() == kHistories);
  REQUIRE(in_order.audit.source.count() == kHistories);

  // AND THE ORDER IS NOT A FORMALITY. Folding the same partials in DESCENDING
  // index order lands on different last ulps - which is why the reduction
  // fixes the order instead of claiming the merge is associative (it is not,
  // and neither is floating-point addition). If this ever stopped differing,
  // every "bit-identical across thread counts" claim in the project would be
  // resting on nothing.
  Wiring reversed;
  {
    std::vector<std::unique_ptr<ChunkPartial>> partials;
    for(std::size_t c = 0; c < chunks; ++c)
      partials.push_back(std::make_unique<ChunkPartial>(reversed.view()));
    for(std::size_t c = 0; c < chunks; ++c)
      for(std::uint64_t h = c * kChunk;
          h < std::min<std::uint64_t>((c + 1) * kChunk, kHistories); ++h)
        run_history(partials[c]->view(), partials[c]->audit(), h);
    for(std::size_t c = chunks; c-- > 0;)
      partials[c]->merge_into(reversed.view(), reversed.audit);
  }
  int differing = 0;
  for(std::size_t cell = 0; cell < kCells; ++cell)
    for(std::size_t bin = 0; bin < in_order.flux.bins(); ++bin)
      if(reversed.flux.region_results(cell, bin).m2() !=
         in_order.flux.region_results(cell, bin).m2())
        ++differing;
  INFO("differing M2 values out of " << kCells * in_order.flux.bins());
  REQUIRE(differing > 0);
  // ...while the counts, which are integers, are order-blind.
  REQUIRE(reversed.flux.region_results(0, 0).count() ==
          in_order.flux.region_results(0, 0).count());
}

TEST_CASE("a folded run agrees with the unchunked one to rounding",
          "[sim][chunk][tally]")
{
  // The fold is NOT bit-identical to a single sequential pass, and nothing
  // claims it is: floating-point addition is not associative and neither is
  // Chan's combination. What it has to be is the same number to within
  // rounding - a chunk size that changed an answer at the fifth digit would
  // be a bug, not a regrouping.
  constexpr std::uint64_t kHistories = 40;
  constexpr std::uint64_t kChunk = 7;

  Wiring sequential;
  for(std::uint64_t h = 0; h < kHistories; ++h)
    run_history(sequential.view(), sequential.audit, h);

  Wiring chunked;
  for(std::uint64_t start = 0; start < kHistories; start += kChunk)
  {
    ChunkPartial partial(chunked.view());
    for(std::uint64_t h = start;
        h < std::min<std::uint64_t>(start + kChunk, kHistories); ++h)
      run_history(partial.view(), partial.audit(), h);
    partial.merge_into(chunked.view(), chunked.audit);
  }

  for(std::size_t cell = 0; cell < kCells; ++cell)
    for(std::size_t bin = 0; bin < sequential.flux.bins(); ++bin)
    {
      INFO("cell " << cell << " bin " << bin);
      const MomentAccumulator &s = sequential.flux.region_results(cell, bin);
      const MomentAccumulator &c = chunked.flux.region_results(cell, bin);
      REQUIRE(s.count() == c.count());
      REQUIRE(s.max_score() == c.max_score());
      REQUIRE(std::abs(c.mean() - s.mean()) <= 1e-12 * std::abs(s.mean()));
      REQUIRE(std::abs(c.m2() - s.m2()) <= 1e-10 * std::abs(s.m2()));
    }
}
