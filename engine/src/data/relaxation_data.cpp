#include "nse/data/relaxation_data.hpp"

#include "nse/data/errors.hpp"
#include "nse/data/nsdb.hpp"

#include <algorithm>
#include <string>

namespace nse::data
{

namespace
{

std::string element_identity(int z)
{
  return "relaxation data (z=" + std::to_string(z) + ")";
}

} // namespace

std::size_t RelaxationData::Element::find(std::uint64_t designator) const
{
  const auto it =
      std::lower_bound(designators_.begin(), designators_.end(), designator);
  if(it == designators_.end() || *it != designator)
    return npos;
  return static_cast<std::size_t>(it - designators_.begin());
}

bool RelaxationData::Element::has_subshell(std::uint64_t designator) const
{
  return find(designator) != npos;
}

double RelaxationData::Element::binding_energy(std::uint64_t designator) const
{
  const std::size_t i = find(designator);
  if(i == npos)
    throw RangeError(element_identity(z_) + ": no subshell with designator " +
                     std::to_string(designator));
  return binding_[i];
}

RelaxationData::TransitionView
RelaxationData::Element::transitions(std::uint64_t designator) const
{
  const std::size_t i = find(designator);
  return i == npos ? TransitionView{} : transitions_[i];
}

RelaxationData::RelaxationData(const DataLibrary &lib)
{
  index_.fill(0);
  for(const int z : lib.elements())
  {
    if(z < 1 || z > kMaxZ)
      throw FormatError(element_identity(z) + ": z outside 1..100");

    Element el;
    el.z_ = z;
    el.designators_ =
        lib.u64(z, relaxation_designators_table, nsdb::comp_value);
    el.binding_ = lib.f64(z, relaxation_binding_table, nsdb::comp_value);
    el.occupancy_ = lib.f64(z, relaxation_occupancy_table, nsdb::comp_value);

    const std::size_t n = el.designators_.size();
    if(n == 0 || el.binding_.size() != n || el.occupancy_.size() != n)
      throw FormatError(element_identity(z) +
                        ": designator/binding/occupancy tables must be "
                        "non-empty and of equal length");
    if(!std::is_sorted(el.designators_.begin(), el.designators_.end()) ||
       std::adjacent_find(el.designators_.begin(), el.designators_.end()) !=
           el.designators_.end())
      throw FormatError(element_identity(z) +
                        ": designators must be strictly ascending");
    if(el.designators_.back() > kMaxSubshellDesignator)
      throw FormatError(element_identity(z) +
                        ": designator outside the EADL space (1..39)");

    el.transitions_.resize(n);
    for(std::size_t i = 0; i < n; ++i)
    {
      const int tid =
          relaxation_transition_table_id(static_cast<int>(el.designators_[i]));
      if(!lib.has(z, tid, transition_comp_filling))
        continue; // outermost shells: no evaluated transitions
      TransitionView tv;
      tv.filling = lib.u64(z, tid, transition_comp_filling);
      tv.ejected = lib.u64(z, tid, transition_comp_ejected);
      tv.energy = lib.f64(z, tid, transition_comp_energy);
      tv.probability = lib.f64(z, tid, transition_comp_probability);
      if(tv.filling.empty() || tv.ejected.size() != tv.filling.size() ||
         tv.energy.size() != tv.filling.size() ||
         tv.probability.size() != tv.filling.size())
        throw FormatError(element_identity(z) + ": transition table " +
                          std::to_string(tid) +
                          " components 1-4 must be non-empty and of equal "
                          "length");
      // Every transition must move the vacancy strictly OUTWARD (filling
      // and ejected electrons come from less-bound, higher-designator
      // subshells) — true of all evaluated EADL data, and the invariant
      // the cascade sampler's termination rests on. A cyclic table would
      // otherwise hang transport instead of failing the load.
      const std::uint64_t d = el.designators_[i];
      for(std::size_t row = 0; row < tv.filling.size(); ++row)
      {
        if(tv.filling[row] <= d ||
           (tv.ejected[row] != kRadiativeTransition && tv.ejected[row] <= d))
          throw FormatError(element_identity(z) + ": transition table " +
                            std::to_string(tid) +
                            " must fill from strictly outer subshells");
      }
      el.transitions_[i] = tv;
    }

    index_[static_cast<std::size_t>(z)] =
        static_cast<int>(elements_.size()) + 1;
    elements_.push_back(std::move(el));
  }
}

bool RelaxationData::has_element(int z) const
{
  return z >= 1 && z <= kMaxZ && index_[static_cast<std::size_t>(z)] != 0;
}

const RelaxationData::Element &RelaxationData::element(int z) const
{
  if(!has_element(z))
    throw RangeError(element_identity(z) + ": element not in the library");
  return elements_[static_cast<std::size_t>(
      index_[static_cast<std::size_t>(z)] - 1)];
}

} // namespace nse::data
