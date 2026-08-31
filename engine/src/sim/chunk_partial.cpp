#include "nse/sim/chunk_partial.hpp"

#include <array>
#include <stdexcept>
#include <string>

namespace nse::sim
{

namespace
{

// The flat slot list and the slot names live with the struct they describe
// (transport_loop.hpp), so nothing here can disagree with the run path about
// what the slots are. Short local names for readability only.
using transport::tally_slot_name;
using transport::tally_slots;

// Both sides must have the same slot present-or-absent, or the fold is going
// somewhere other than where it was cloned from.
void require_same_slot(bool partial_has, const void *master_slot,
                       std::size_t index)
{
  if(partial_has == (master_slot != nullptr))
    return;
  throw std::invalid_argument(
      std::string("ChunkPartial::merge_into: slot '") + tally_slot_name(index) +
      "' is present on one side and not the other - this partial was cloned "
      "from a different wiring");
}

// One slot, checked but not yet merged.
template <typename Tally>
void require_mergeable(const Tally *master, const Tally &partial,
                       std::size_t index)
{
  if(!master->same_shape_as(partial))
    throw std::invalid_argument(
        std::string("ChunkPartial::merge_into: slot '") +
        tally_slot_name(index) +
        "' has a different shape in the master than in the partial");
  if(master->dirty() || partial.dirty())
    throw std::logic_error(
        std::string("ChunkPartial::merge_into: slot '") +
        tally_slot_name(index) +
        "' still has an open history (scored but not committed) - merging it "
        "would drop exactly one history's scores");
}

// MeshTally has the two rules above AND a third (G3-D4): a partial that was
// never settled owes every untouched voxel its zero samples, and folding it in
// would fold a chunk that had not finished its bookkeeping. MeshTally::merge
// refuses it too - this is here so the refusal happens with the other CHECKS,
// before any slot has been merged, rather than half way through the fold.
//
// The explicit template argument is what picks the generic overload above
// rather than recursing into this one; the two rules it applies are the same
// two, spelled once.
void require_mergeable(const tally::MeshTally *master,
                       const tally::MeshTally &partial, std::size_t index)
{
  require_mergeable<tally::MeshTally>(master, partial, index);
  if(!partial.settled())
    throw std::logic_error(
        std::string("ChunkPartial::merge_into: slot '") +
        tally_slot_name(index) +
        "' has not been settled - the per-voxel zero samples for its committed "
        "histories have not been folded in, so its counts, means and error "
        "bars are not yet the chunk's. The reduction settles a partial at "
        "chunk end (sim/simulation.cpp's settle_tallies); a hand-wired caller "
        "must call settle() itself.");
}

// THE RECORDER'S HALF OF require_same_slot (G4c T6). It is not one of the
// eleven, so it has no index and no `tally_slot_name` - but the rule and the
// failure are the same one, and it is spelled out here because a recorder is
// where that failure is SILENT: a partial that recorded a chunk's tracks and
// was folded into a master with no recorder would lose them without any
// number moving. Checked in both directions, for require_same_slot's reason.
void require_same_instrument(bool partial_has, const void *master_slot)
{
  if(partial_has == (master_slot != nullptr))
    return;
  throw std::invalid_argument(
      std::string("ChunkPartial::merge_into: the track recorder is present ") +
      (partial_has ? "in this partial and not in the master"
                   : "in the master and not in this partial") +
      " - this partial was cloned from a different wiring. Folding it either "
      "way would drop a chunk's tracks in silence: no tally moves, and the "
      "picture is short by exactly one chunk.");
}

// AND THE OTHER HALF OF "THE SAME WIRING": the two recorders must be pictures
// of the same history set. TrackRecorder::merge refuses this itself, and that
// is NOT enough here, for the reason the self-merge check is hoisted out of it
// too - its throw comes from INSIDE the fold, by which point every tally has
// already been merged and the master is holding a chunk it cannot unwind. The
// pool cannot produce a mismatch (clone_empty() carries the caps); a
// hand-wired caller can, and this file's all-or-nothing sentence has to be
// true for both.
//
// The vertex caps are deliberately NOT checked: they are a budget the
// recorder's own merge absorbs (G4-D6), and an unequal one degrades the
// picture rather than corrupting it. Only the history gate is SHAPE.
void require_same_history_gate(const transport::TrackRecorder *partial,
                               const transport::TrackRecorder *master)
{
  if(partial == nullptr || master == nullptr)
    return; // presence already checked by require_same_instrument
  if(partial->caps().max_histories == master->caps().max_histories)
    return;
  throw std::invalid_argument(
      "ChunkPartial::merge_into: the two track recorders are pictures of "
      "different history sets (max_histories " +
      std::to_string(partial->caps().max_histories) + " in this partial and " +
      std::to_string(master->caps().max_histories) +
      " in the master) - this partial was cloned from a different wiring. "
      "Refused HERE rather than inside TrackRecorder::merge, which refuses it "
      "too: a throw from inside the fold would leave the master holding this "
      "chunk's tallies and not its tracks.");
}

// SurfaceTally has no shape to disagree about, only the open-history rule.
void require_mergeable(const tally::SurfaceTally *master,
                       const tally::SurfaceTally &partial, std::size_t index)
{
  if(master->dirty() || partial.dirty())
    throw std::logic_error(
        std::string("ChunkPartial::merge_into: slot '") +
        tally_slot_name(index) +
        "' still has an open history (scored but not committed) - merging it "
        "would drop exactly one history's scores");
}

// THE MASTER MUST NOT BE THIS PARTIAL, which is the aliasing rule wearing its
// other hat. A wiring pointing at the partial's OWN tallies passes every other
// check by construction - the slots line up and the shapes match, because they
// are the same objects - and then merges each accumulator into ITSELF, which
// doubles its history count and its M2 in silence. Refused at the same door,
// and across ALL slot pairs rather than index by index: folding the partial's
// flux into the partial's flux_photon corrupts both sides just as thoroughly.
void require_disjoint(const std::array<const void *, 11> &mine,
                      const std::array<const void *, 11> &theirs)
{
  for(std::size_t i = 0; i < mine.size(); ++i)
  {
    if(mine[i] == nullptr)
      continue;
    for(std::size_t j = 0; j < theirs.size(); ++j)
      if(theirs[j] == mine[i])
        throw std::invalid_argument(
            std::string("ChunkPartial::merge_into: master slot '") +
            tally_slot_name(j) + "' points at this partial's own '" +
            tally_slot_name(i) +
            "' tally. A partial cannot be folded into itself - each "
            "accumulator would be merged with itself, doubling its history "
            "count and its second moment without any of the shape or "
            "open-history checks noticing.");
  }
}

} // namespace

ChunkPartial::ChunkPartial(const transport::Tallies &master,
                           transport::Instrumentation instr)
{
  // Aliased slots first, before anything is cloned.
  transport::require_distinct_tally_slots(master, "ChunkPartial");

  if(master.transmission)
    transmission_.emplace(master.transmission->clone_empty());
  if(master.uncollided)
    uncollided_.emplace(master.uncollided->clone_empty());
  if(master.flux)
    flux_.emplace(master.flux->clone_empty());
  if(master.deposition)
    deposition_.emplace(master.deposition->clone_empty());
  if(master.flux_photon)
    flux_photon_.emplace(master.flux_photon->clone_empty());
  if(master.flux_neutron)
    flux_neutron_.emplace(master.flux_neutron->clone_empty());
  if(master.flux_electron)
    flux_electron_.emplace(master.flux_electron->clone_empty());
  if(master.mesh)
    mesh_.emplace(master.mesh->clone_empty());
  if(master.mesh_photon)
    mesh_photon_.emplace(master.mesh_photon->clone_empty());
  if(master.mesh_neutron)
    mesh_neutron_.emplace(master.mesh_neutron->clone_empty());
  if(master.mesh_electron)
    mesh_electron_.emplace(master.mesh_electron->clone_empty());

  // The recorder is cloned from the master's OWN caps (clone_empty carries
  // them), which is the whole reason the merge door can refuse a mismatched
  // history gate without the pool ever being able to produce one.
  if(instr.tracks)
    tracks_.emplace(instr.tracks->clone_empty());
}

transport::Tallies ChunkPartial::view()
{
  transport::Tallies t;
  t.transmission = transmission_ ? &*transmission_ : nullptr;
  t.uncollided = uncollided_ ? &*uncollided_ : nullptr;
  t.flux = flux_ ? &*flux_ : nullptr;
  t.deposition = deposition_ ? &*deposition_ : nullptr;
  t.flux_photon = flux_photon_ ? &*flux_photon_ : nullptr;
  t.flux_neutron = flux_neutron_ ? &*flux_neutron_ : nullptr;
  t.flux_electron = flux_electron_ ? &*flux_electron_ : nullptr;
  t.mesh = mesh_ ? &*mesh_ : nullptr;
  t.mesh_photon = mesh_photon_ ? &*mesh_photon_ : nullptr;
  t.mesh_neutron = mesh_neutron_ ? &*mesh_neutron_ : nullptr;
  t.mesh_electron = mesh_electron_ ? &*mesh_electron_ : nullptr;
  return t;
}

transport::Instrumentation ChunkPartial::instrumentation()
{
  transport::Instrumentation i;
  i.tracks = tracks_ ? &*tracks_ : nullptr;
  return i;
}

void ChunkPartial::merge_into(const transport::Tallies &master,
                              AuditMoments &audit,
                              transport::Instrumentation instr) const
{
  transport::require_distinct_tally_slots(master, "ChunkPartial::merge_into");
  // The audit is the LAST thing folded and it is NOT in the wiring struct,
  // so the slot checks below cannot see it. Handed its own audit back, a
  // partial would merge each of the four energy books with itself for exactly
  // the reason the tallies are refused just below - and, being last, it would
  // do so after every slot had already folded correctly, which is the version
  // of this fault nobody would go looking for.
  if(&audit == &audit_)
    throw std::invalid_argument(
        "ChunkPartial::merge_into: the master audit IS this partial's own. "
        "Each of the four energy books would be merged with itself, doubling "
        "its history count and its second moment - fold into the run's audit, "
        "not the partial's.");
  const std::array<const void *, 11> slots = tally_slots(master);
  require_disjoint(
      {transmission_ ? &*transmission_ : nullptr,
       uncollided_ ? &*uncollided_ : nullptr, flux_ ? &*flux_ : nullptr,
       deposition_ ? &*deposition_ : nullptr,
       flux_photon_ ? &*flux_photon_ : nullptr,
       flux_neutron_ ? &*flux_neutron_ : nullptr,
       flux_electron_ ? &*flux_electron_ : nullptr, mesh_ ? &*mesh_ : nullptr,
       mesh_photon_ ? &*mesh_photon_ : nullptr,
       mesh_neutron_ ? &*mesh_neutron_ : nullptr,
       mesh_electron_ ? &*mesh_electron_ : nullptr},
      slots);
  // THE RECORDER'S VERSION OF THE SAME RULE (G4c T6, RP2). It is not in the
  // slot array, so require_disjoint above cannot see it, and it is refused
  // HERE rather than left to TrackRecorder::merge's own throw for
  // require_disjoint's all-or-nothing reason: a throw from inside the fold
  // would leave the master holding some slots and not others.
  if(tracks_ && instr.tracks == &*tracks_)
    throw std::invalid_argument(
        "ChunkPartial::merge_into: the master's track recorder IS this "
        "partial's own. Every track would be appended to the list it was read "
        "from - fold into the run's recorder, not the partial's.");
  require_same_slot(transmission_.has_value(), slots[0], 0);
  require_same_slot(uncollided_.has_value(), slots[1], 1);
  require_same_slot(flux_.has_value(), slots[2], 2);
  require_same_slot(deposition_.has_value(), slots[3], 3);
  require_same_slot(flux_photon_.has_value(), slots[4], 4);
  require_same_slot(flux_neutron_.has_value(), slots[5], 5);
  require_same_slot(flux_electron_.has_value(), slots[6], 6);
  require_same_slot(mesh_.has_value(), slots[7], 7);
  require_same_slot(mesh_photon_.has_value(), slots[8], 8);
  require_same_slot(mesh_neutron_.has_value(), slots[9], 9);
  require_same_slot(mesh_electron_.has_value(), slots[10], 10);
  require_same_instrument(tracks_.has_value(), instr.tracks);
  require_same_history_gate(tracks_ ? &*tracks_ : nullptr, instr.tracks);

  // EVERY slot is checked before ANY slot is merged, so a refusal leaves the
  // master untouched. Checking as we go would leave it holding a chunk folded
  // into three of its eleven tallies - a state no caller could unwind and no
  // later result would look wrong from.
  if(transmission_)
    require_mergeable(master.transmission, *transmission_, 0);
  if(uncollided_)
    require_mergeable(master.uncollided, *uncollided_, 1);
  if(flux_)
    require_mergeable(master.flux, *flux_, 2);
  if(deposition_)
    require_mergeable(master.deposition, *deposition_, 3);
  if(flux_photon_)
    require_mergeable(master.flux_photon, *flux_photon_, 4);
  if(flux_neutron_)
    require_mergeable(master.flux_neutron, *flux_neutron_, 5);
  if(flux_electron_)
    require_mergeable(master.flux_electron, *flux_electron_, 6);
  if(mesh_)
    require_mergeable(master.mesh, *mesh_, 7);
  if(mesh_photon_)
    require_mergeable(master.mesh_photon, *mesh_photon_, 8);
  if(mesh_neutron_)
    require_mergeable(master.mesh_neutron, *mesh_neutron_, 9);
  if(mesh_electron_)
    require_mergeable(master.mesh_electron, *mesh_electron_, 10);
  // THE OPEN-TRACK RULE IS THE OPEN-HISTORY RULE (G2-D5, G4-D8), and it stands
  // at this door rather than at TrackRecorder::merge's for the reason the
  // mesh's settled() does: a partial holding a track that was begun and never
  // ended is a chunk that did not finish, and the refusal has to have folded
  // NOTHING. std::logic_error and not the recorder's own std::invalid_argument
  // deliberately - at this door it is the state of a chunk that is wrong, the
  // way a dirty tally and an unsettled mesh are, rather than the wiring.
  if((tracks_ && tracks_->open()) ||
     (instr.tracks != nullptr && instr.tracks->open()))
    throw std::logic_error(
        "ChunkPartial::merge_into: a track is unfinished - either still open, "
        "or begun and then abandoned instead of closed by an end_track(). A "
        "partial holding one is a chunk that did not finish, and merging it "
        "would file a half-drawn path beside whole ones.");

  if(transmission_)
    master.transmission->merge(*transmission_);
  if(uncollided_)
    master.uncollided->merge(*uncollided_);
  if(flux_)
    master.flux->merge(*flux_);
  if(deposition_)
    master.deposition->merge(*deposition_);
  if(flux_photon_)
    master.flux_photon->merge(*flux_photon_);
  if(flux_neutron_)
    master.flux_neutron->merge(*flux_neutron_);
  if(flux_electron_)
    master.flux_electron->merge(*flux_electron_);
  if(mesh_)
    master.mesh->merge(*mesh_);
  if(mesh_photon_)
    master.mesh_photon->merge(*mesh_photon_);
  if(mesh_neutron_)
    master.mesh_neutron->merge(*mesh_neutron_);
  if(mesh_electron_)
    master.mesh_electron->merge(*mesh_electron_);
  // THE TRACKS FOLD WITH THE REST, and the caller's ascending chunk order is
  // what makes the merged list ascending in history order whatever the chunk
  // size (G4-D6). Nothing about the recorder's fold is arithmetic, so it can
  // sit anywhere in this block; it is here, with the other merges, so that
  // "everything checked, then everything merged" stays one readable shape.
  if(tracks_)
    instr.tracks->merge(*tracks_);
  audit.merge(audit_);
}

void ChunkPartial::clear()
{
  // Same all-or-nothing rule as merge_into, and for the same reason: a
  // partial half-cleared by a refusal is a worse object than the one that was
  // refused.
  const bool open =
      (transmission_ && transmission_->dirty()) ||
      (uncollided_ && uncollided_->dirty()) || (flux_ && flux_->dirty()) ||
      (deposition_ && deposition_->dirty()) ||
      (flux_photon_ && flux_photon_->dirty()) ||
      (flux_neutron_ && flux_neutron_->dirty()) ||
      (flux_electron_ && flux_electron_->dirty()) ||
      (mesh_ && mesh_->dirty()) || (mesh_photon_ && mesh_photon_->dirty()) ||
      (mesh_neutron_ && mesh_neutron_->dirty()) ||
      (mesh_electron_ && mesh_electron_->dirty());
  if(open)
    throw std::logic_error(
        "ChunkPartial::clear: a history is still open (scored but not "
        "committed) - clearing it would drop exactly one history's scores");
  // AND THE RECORDER'S HALF OF IT (G4c T6), checked with the tallies' and
  // before anything has been cleared. A partial half-cleared by a refusal is a
  // worse object than the one that was refused, and an unfinished track is the
  // same fact about the same chunk: it did not finish.
  if(tracks_ && tracks_->open())
    throw std::logic_error(
        "ChunkPartial::clear: a track is unfinished (begun and not ended) - "
        "clearing it would return a partial to the pool as though its chunk "
        "had finished, and the loop exit that skipped its end_track() would "
        "never be heard from again.");

  if(transmission_)
    transmission_->clear();
  if(uncollided_)
    uncollided_->clear();
  if(flux_)
    flux_->clear();
  if(deposition_)
    deposition_->clear();
  if(flux_photon_)
    flux_photon_->clear();
  if(flux_neutron_)
    flux_neutron_->clear();
  if(flux_electron_)
    flux_electron_->clear();
  if(mesh_)
    mesh_->clear();
  if(mesh_photon_)
    mesh_photon_->clear();
  if(mesh_neutron_)
    mesh_neutron_->clear();
  if(mesh_electron_)
    mesh_electron_->clear();
  if(tracks_)
    tracks_->clear();
  audit_.clear();
}

} // namespace nse::sim
