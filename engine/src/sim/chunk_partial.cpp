#include "nse/sim/chunk_partial.hpp"

#include <array>
#include <stdexcept>
#include <string>

namespace nse::sim
{

namespace
{

// The wiring struct as a flat list, in ONE place, so the aliasing check and
// the slot-by-slot walks below cannot disagree about what the slots are. The
// static_assert in the header is what makes "seven" a checked claim rather
// than a remembered one.
std::array<const void *, 7> slot_pointers(const transport::Tallies &t)
{
  return {t.transmission, t.uncollided,   t.flux,         t.deposition,
          t.flux_photon,  t.flux_neutron, t.flux_electron};
}

const char *slot_name(std::size_t i)
{
  // constexpr rather than `static const`: no runtime initialisation at all,
  // so there is nothing for the thread-safety scan to weigh up. It caught
  // this line as a `static const` first, which is the guard doing its job.
  static constexpr const char *kNames[] = {
      "transmission", "uncollided",   "flux",         "deposition",
      "flux_photon",  "flux_neutron", "flux_electron"};
  return kNames[i];
}

// Both sides must have the same slot present-or-absent, or the fold is going
// somewhere other than where it was cloned from.
void require_same_slot(bool partial_has, const void *master_slot,
                       std::size_t index)
{
  if(partial_has == (master_slot != nullptr))
    return;
  throw std::invalid_argument(
      std::string("ChunkPartial::merge_into: slot '") + slot_name(index) +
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
        std::string("ChunkPartial::merge_into: slot '") + slot_name(index) +
        "' has a different shape in the master than in the partial");
  if(master->dirty() || partial.dirty())
    throw std::logic_error(
        std::string("ChunkPartial::merge_into: slot '") + slot_name(index) +
        "' still has an open history (scored but not committed) - merging it "
        "would drop exactly one history's scores");
}

// SurfaceTally has no shape to disagree about, only the open-history rule.
void require_mergeable(const tally::SurfaceTally *master,
                       const tally::SurfaceTally &partial, std::size_t index)
{
  if(master->dirty() || partial.dirty())
    throw std::logic_error(
        std::string("ChunkPartial::merge_into: slot '") + slot_name(index) +
        "' still has an open history (scored but not committed) - merging it "
        "would drop exactly one history's scores");
}

// TWO SLOTS MUST NEVER POINT AT ONE OBJECT. Such a wiring cannot be cloned
// into two tallies without merging that object twice - and it is already wrong
// before any of this: commit_tallies() commits each non-null slot once per
// history, so an object in two slots is committed TWICE per history and its
// history count is inflated. Checked at BOTH doors (construction and the
// fold), because a merge_into handed a different wiring than the partial was
// built from would otherwise slip past the constructor's check.
void require_no_aliases(const transport::Tallies &t, const char *who)
{
  const std::array<const void *, 7> slots = slot_pointers(t);
  for(std::size_t i = 0; i < slots.size(); ++i)
  {
    if(slots[i] == nullptr)
      continue;
    for(std::size_t j = i + 1; j < slots.size(); ++j)
      if(slots[j] == slots[i])
        throw std::invalid_argument(
            std::string(who) + ": tally slots '" + slot_name(i) + "' and '" +
            slot_name(j) +
            "' point at the same object. One object scored through two slots "
            "is already committed twice per history, which inflates its "
            "history count - wire each slot to its own tally.");
  }
}

// THE MASTER MUST NOT BE THIS PARTIAL, which is the aliasing rule wearing its
// other hat. A wiring pointing at the partial's OWN tallies passes every other
// check by construction - the slots line up and the shapes match, because they
// are the same objects - and then merges each accumulator into ITSELF, which
// doubles its history count and its M2 in silence. Refused at the same door,
// and across ALL slot pairs rather than index by index: folding the partial's
// flux into the partial's flux_photon corrupts both sides just as thoroughly.
void require_disjoint(const std::array<const void *, 7> &mine,
                      const std::array<const void *, 7> &theirs)
{
  for(std::size_t i = 0; i < mine.size(); ++i)
  {
    if(mine[i] == nullptr)
      continue;
    for(std::size_t j = 0; j < theirs.size(); ++j)
      if(theirs[j] == mine[i])
        throw std::invalid_argument(
            std::string("ChunkPartial::merge_into: master slot '") +
            slot_name(j) + "' points at this partial's own '" + slot_name(i) +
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
  require_no_aliases(master, "ChunkPartial");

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
  return t;
}

void ChunkPartial::merge_into(const transport::Tallies &master,
                              AuditMoments &audit) const
{
  require_no_aliases(master, "ChunkPartial::merge_into");
  // The audit is the eighth thing folded and it is NOT in the wiring struct,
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
  const std::array<const void *, 7> slots = slot_pointers(master);
  require_disjoint({transmission_ ? &*transmission_ : nullptr,
                    uncollided_ ? &*uncollided_ : nullptr,
                    flux_ ? &*flux_ : nullptr,
                    deposition_ ? &*deposition_ : nullptr,
                    flux_photon_ ? &*flux_photon_ : nullptr,
                    flux_neutron_ ? &*flux_neutron_ : nullptr,
                    flux_electron_ ? &*flux_electron_ : nullptr},
                   slots);
  require_same_slot(transmission_.has_value(), slots[0], 0);
  require_same_slot(uncollided_.has_value(), slots[1], 1);
  require_same_slot(flux_.has_value(), slots[2], 2);
  require_same_slot(deposition_.has_value(), slots[3], 3);
  require_same_slot(flux_photon_.has_value(), slots[4], 4);
  require_same_slot(flux_neutron_.has_value(), slots[5], 5);
  require_same_slot(flux_electron_.has_value(), slots[6], 6);

  // EVERY slot is checked before ANY slot is merged, so a refusal leaves the
  // master untouched. Checking as we go would leave it holding a chunk folded
  // into three of its seven tallies - a state no caller could unwind and no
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
  audit.merge(audit_);
}

void ChunkPartial::clear()
{
  // Same all-or-nothing rule as merge_into, and for the same reason: a
  // partial half-cleared by a refusal is a worse object than the one that was
  // refused.
  const bool open = (transmission_ && transmission_->dirty()) ||
                    (uncollided_ && uncollided_->dirty()) ||
                    (flux_ && flux_->dirty()) ||
                    (deposition_ && deposition_->dirty()) ||
                    (flux_photon_ && flux_photon_->dirty()) ||
                    (flux_neutron_ && flux_neutron_->dirty()) ||
                    (flux_electron_ && flux_electron_->dirty());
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
  audit_.clear();
}

} // namespace nse::sim
