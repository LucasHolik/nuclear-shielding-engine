#pragma once

// ChunkPartial (Phase 9 G2-D4): one worker's PRIVATE copy of everything a
// chunk of histories scores into, and the ordered fold of it back into the
// master.
//
// WHY IT CLONES `transport::Tallies` AND NOT `TallySet`. Simulation scores
// through the WIRING STRUCT - eleven raw pointers to tally objects the caller
// owns - and knows nothing of TallySet. Compiled runs pass a TallySet's view;
// half the suite passes hand-wired locals, deliberately (G1-D12), because
// those tests are about processes and loops rather than about a product
// concept. A TallySet-shaped partial would leave hand-wired runs on the old
// sequential summation order, which is TWO summation orders - the thing D4(a)
// refused in the abstract and which test_run_setup.cpp's hand-wired-vs-
// compiled bit-exact A/B would turn red the day it landed, for reasons with
// nothing to do with physics.
//
// So the partial is a STRUCTURAL CLONE OF THE WIRED SLOTS: one slot per
// non-null slot in the master, cloned EMPTY from the master's own shape. Each
// tally knows its own regions, edges, volumes and mode, so clone_empty() /
// merge() / clear() live on the TALLY TYPES and the chain reads
//   MomentAccumulator -> BinnedHistoryAccumulator -> each tally -> here.
// TallySet gets none of it.
//
// POOLED AND CLEARED, not allocated per chunk: cloning allocates the whole
// moment array, which is nothing at the cask's ~210 accumulators and is tens
// of megabytes at a mesh's. A merged partial is cleared and handed back.
//
// FORWARD-LOOKING BY DESIGN: G3's mesh slots and G4's recorder are members
// ADDED HERE, not a rework of the pool, the drain or the back-pressure. G3b's
// four arrived exactly that way - four optionals, four clone/merge/clear lines
// and a bumped assertion, with the pool, the drain and the back-pressure
// untouched. G4c's recorder arrived the same way at T6, with one difference
// that is stated rather than left to be noticed: it is NOT a tally slot, so it
// travels in its own wiring struct (`transport::Instrumentation`) and reaches
// each door as a TRAILING DEFAULTED ARGUMENT beside the tallies it belongs to
// - which is what leaves every pre-G4 construction and every pre-G4
// merge_into() compiling unchanged (G4-D14, T3's precedent on the loops).
//
// THE PARTIAL STORES NOTHING ABOUT THE MASTER'S INSTRUMENT, exactly as it
// stores nothing about the master's tallies: it is handed the master's wiring
// at construction to CLONE the shape, and again at the fold to know where to
// fold. A defaulted argument makes "no instrument" the silent case, so the
// refusal that comes with it is what makes the default safe - see merge_into.
//
// THE MESH SLOTS BRING ONE REFUSAL THE OTHERS DO NOT (G3-D4): a partial must be
// SETTLED before it is folded, and merge_into checks that with the shapes
// rather than leaving it to the tally's own merge, so a refusal still leaves
// the master untouched. THE RECORDER BRINGS THE SAME KIND OF ONE (G4-D8): a
// partial holding an unfinished track is a chunk that did not finish, and it
// is refused at that same door, before anything has folded.
//
// Its caller since G2b is the chunked reduction in Simulation::run: one
// partial per pool slot, cloned from the caller's wiring, filled by a worker
// and folded into the master in ascending chunk index.

#include "nse/tally/energy_deposition_tally.hpp"
#include "nse/tally/mesh_tally.hpp"
#include "nse/tally/moment_accumulator.hpp"
#include "nse/tally/surface_tally.hpp"
#include "nse/tally/track_length_tally.hpp"
#include "nse/transport/track_recorder.hpp"
#include "nse/transport/transport_loop.hpp"

#include <optional>

namespace nse::sim
{

// The four per-history energy books the driver keeps ALONGSIDE the tallies
// (they are not wired through `transport::Tallies`, so they need saying out
// loud). They are ordinary MomentAccumulators and inherit merge()/clear() for
// free - with the consequence that is easy to miss: RunResult's four means
// are merge-order products too, not sequential sums.
struct AuditMoments
{
  tally::MomentAccumulator source;
  tally::MomentAccumulator deposited;
  tally::MomentAccumulator escaped;
  tally::MomentAccumulator q_released;

  void merge(const AuditMoments &other)
  {
    tally::require_not_self(this, &other, "AuditMoments::merge");
    source.merge(other.source);
    deposited.merge(other.deposited);
    escaped.merge(other.escaped);
    q_released.merge(other.q_released);
  }

  void clear()
  {
    source.clear();
    deposited.clear();
    escaped.clear();
    q_released.clear();
  }
};

class ChunkPartial
{
public:
  // Clone the master's SHAPE: one empty tally per non-null slot, plus - since
  // G4c T6 - one empty recorder if the master has one, with the master's caps
  // (clone_empty() carries them, which is what makes the two gates equal at
  // the merge door).
  //
  // Refuses ALIASED SLOTS (std::invalid_argument): two non-null slots
  // pointing at ONE tally object cannot be cloned into two without
  // double-merging it. That is not a hypothetical introduced here - such a
  // run is ALREADY wrong today, because commit_tallies() would commit the
  // object twice per history and inflate its N. Refusing names a landmine
  // that has been sitting unlabelled.
  //
  // `instr` IS TRAILING AND DEFAULTED, on T3's precedent and for G4-D14's
  // reason: every pre-G4 construction compiles unchanged and clones no
  // recorder, which is exactly what it did before.
  explicit ChunkPartial(const transport::Tallies &master,
                        transport::Instrumentation instr = {});

  // view() hands out interior pointers, so this object may never move.
  ChunkPartial(const ChunkPartial &) = delete;
  ChunkPartial &operator=(const ChunkPartial &) = delete;
  ChunkPartial(ChunkPartial &&) = delete;
  ChunkPartial &operator=(ChunkPartial &&) = delete;

  // The wiring struct a worker's loops take: the same slots the master had,
  // pointing at THIS object's tallies.
  transport::Tallies view();

  // The OTHER wiring struct a worker's loops take (G4-D1, G4-D8): the same
  // instrument the master had, pointing at THIS object's recorder - and
  // all-null when the master had none, so a non-recording run's loops take the
  // branch they always took. Two functions rather than one returning a pair,
  // because they are two structs at two seams and every caller of view()
  // predates the recorder.
  transport::Instrumentation instrumentation();

  // Fold this chunk's histories into the master, in the caller's order. The
  // master must be the same wiring this partial was built from - the same
  // slots present and the same shapes - and neither side may have an open
  // history (G2-D5), which the tallies themselves enforce.
  //
  // The master must also be a DIFFERENT set of objects from this partial's
  // own. A wiring pointing back at these tallies satisfies every other rule
  // by construction and then merges each accumulator with itself, doubling
  // its history count in silence, so it is refused (std::invalid_argument)
  // alongside the aliased-slot case it is a variant of. `audit` is checked the
  // same way and separately, because it is not one of the wired slots: it
  // folds LAST, so a partial handed its own audit would pass every slot check
  // and then double the four energy books on the way out.
  //
  // `instr` IS TRAILING AND DEFAULTED for the constructor's reason, AND THE
  // DEFAULT IS ONLY SAFE BECAUSE OF THE REFUSAL THAT COMES WITH IT. A partial
  // holding a recorder folded into a master with none would drop that chunk's
  // tracks in silence - a defaulted argument's failure mode exactly - so it is
  // refused with require_same_slot's message and for require_same_slot's
  // reason, IN BOTH DIRECTIONS: present on one side and not the other means
  // this partial was cloned from a different wiring.
  //
  // Three more refusals, each an existing rule read over the new member:
  //   * SELF-MERGE, with the other checks rather than left to
  //     TrackRecorder::merge's own throw, because require_disjoint's
  //     all-or-nothing sentence applies here too - a throw from inside the
  //     fold leaves the master holding some slots and not others;
  //   * AN UNFINISHED TRACK, in the check block for the same reason the mesh's
  //     settled() is - it is the door G4-D8 puts the open-track rule at, and a
  //     refusal there has folded nothing;
  //   * a DIFFERENT HISTORY GATE - two recorders that are pictures of
  //     different history sets. TrackRecorder::merge refuses this itself, and
  //     that is not enough for the same reason the self-merge is not: its
  //     throw comes from INSIDE the fold, with every tally already merged. So
  //     it stands in the check block too. The pool cannot produce one because
  //     clone_empty() carries the caps; a hand-wired caller can.
  void merge_into(const transport::Tallies &master, AuditMoments &audit,
                  transport::Instrumentation instr = {}) const;

  // Empty again, ready for the next chunk. Cleared rather than destroyed, so
  // the pool re-uses the allocation. REFUSES AN UNFINISHED TRACK the way it
  // refuses a dirty tally, and before it clears anything: a partial
  // half-cleared by a refusal is a worse object than the one that was refused.
  void clear();

  AuditMoments &audit() { return audit_; }
  const AuditMoments &audit() const { return audit_; }

private:
  std::optional<tally::SurfaceTally> transmission_;
  std::optional<tally::SurfaceTally> uncollided_;
  std::optional<tally::TrackLengthTally> flux_;
  std::optional<tally::EnergyDepositionTally> deposition_;
  std::optional<tally::TrackLengthTally> flux_photon_;
  std::optional<tally::TrackLengthTally> flux_neutron_;
  std::optional<tally::TrackLengthTally> flux_electron_;
  std::optional<tally::MeshTally> mesh_;
  std::optional<tally::MeshTally> mesh_photon_;
  std::optional<tally::MeshTally> mesh_neutron_;
  std::optional<tally::MeshTally> mesh_electron_;
  // NOT a tally slot and deliberately last: it scores nothing, has no moments
  // and no settle, and the loops reach it through their own wiring struct.
  std::optional<transport::TrackRecorder> tracks_;
  AuditMoments audit_;
};

// ADDING A SLOT TO `transport::Tallies` MUST BREAK THIS BUILD until the
// partial clones it. An unmerged slot reads ZERO at every thread count, so
// V-P9a - which compares thread counts against each other - would pass
// happily; the only thing that would catch it is a test asserting that
// particular tally is non-zero, and a new slot's first day is precisely when
// no such test exists yet. G3's four mesh slots arrived at M5 and this
// assertion is what said the wiring was finished; G4's recorder took the same
// route at T6, through the second assertion below rather than this one.
static_assert(sizeof(transport::Tallies) == 11 * sizeof(void *),
              "transport::Tallies grew or lost a slot: teach ChunkPartial to "
              "clone, merge and clear it (engine/src/sim/chunk_partial.cpp), "
              "then update this assertion. An uncloned slot silently reads "
              "zero at every thread count.");

// AND THE SAME GUARD OVER THE OTHER WIRING STRUCT (G4-D8). The assertion above
// stays at ELEVEN, because the track recorder is deliberately not a tally slot
// - which means it protects nothing about the recorder. Without this one,
// `transport::Instrumentation` would be the single piece of a run's wiring
// that could grow a slot nobody clones, and that is exactly the hole the first
// assertion was written to close. An uncloned instrument is worse than an
// uncloned tally, not better: a tally reads zero, and an instrument shared
// across workers is a data race.
static_assert(sizeof(transport::Instrumentation) == 1 * sizeof(void *),
              "transport::Instrumentation grew or lost a slot: teach "
              "ChunkPartial to clone, merge and clear it "
              "(engine/src/sim/chunk_partial.cpp), then update this assertion. "
              "An uncloned instrument is not merged into the master at any "
              "thread count.");

} // namespace nse::sim
