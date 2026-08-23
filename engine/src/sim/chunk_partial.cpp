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

ChunkPartial::ChunkPartial(const transport::Tallies &master)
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

void ChunkPartial::merge_into(const transport::Tallies &master,
                              AuditMoments &audit) const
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
  audit_.clear();
}

} // namespace nse::sim
