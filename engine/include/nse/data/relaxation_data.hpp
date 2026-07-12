#pragma once

// RelaxationData: binds a DataLibrary mapping of relaxation.bin and hands
// out per-element views — subshell designators, binding energies (MeV),
// occupancies, and per-vacancy transition tables as four parallel spans
// (docs/data_format.md section 3.3). Views only, NO sampling logic (SRP):
// the vacancy-cascade sampler lives in nse::physics (relaxation.hpp) and
// consumes these views, exactly as the processes consume
// CrossSectionTable.
//
// Hot-path discipline (Phase 6 plan): all element views are resolved once
// at construction into flat spans over the mmap, so the per-collision
// lookup is an array index plus small binary searches — no TOC walk, no
// allocation.
//
// Lifetime rule (identical to CrossSectionTable / bound Material): the
// spans view the DataLibrary's mapping — the library must outlive this
// object.
//
// Note (format doc 3.3): relaxation data is NOT window-clipped. Binding
// and transition energies below 100 eV are real values; consumers apply
// their own production cutoff (the cascade sampler's E_prod), never a
// range error.

#include "nse/data/data_library.hpp"
#include "nse/data/relaxation_tables.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace nse::data
{

class RelaxationData
{
public:
  // The four parallel transition-table spans for one subshell vacancy
  // (one row per transition). Empty when the subshell has no evaluated
  // transitions (outermost shells).
  struct TransitionView
  {
    std::span<const std::uint64_t> filling; // filling-electron designator
    std::span<const std::uint64_t> ejected; // Auger designator; 0=radiative
    std::span<const double> energy;         // transition energy, MeV
    std::span<const double> probability;    // per vacancy, sums to ~1

    std::size_t size() const { return filling.size(); }
    bool empty() const { return filling.empty(); }
  };

  // One element's relaxation view. designators() is ascending; binding
  // and occupancy are parallel to it.
  class Element
  {
  public:
    std::span<const std::uint64_t> designators() const { return designators_; }
    std::span<const double> binding_energies() const { return binding_; }
    std::span<const double> occupancies() const { return occupancy_; }

    bool has_subshell(std::uint64_t designator) const;
    // Binding energy (MeV) of subshell `designator`; RangeError if the
    // element does not have that subshell.
    double binding_energy(std::uint64_t designator) const;
    // Transitions filling a vacancy in `designator`; empty view when none
    // are evaluated (or the designator is unknown to this element).
    TransitionView transitions(std::uint64_t designator) const;

    int z() const { return z_; }

  private:
    friend class RelaxationData;
    // Index into designators_ or npos.
    std::size_t find(std::uint64_t designator) const;
    static constexpr std::size_t npos = static_cast<std::size_t>(-1);

    int z_ = 0;
    std::span<const std::uint64_t> designators_;
    std::span<const double> binding_;
    std::span<const double> occupancy_;
    // Parallel to designators_; empty views for subshells without tables.
    std::vector<TransitionView> transitions_;
  };

  // Bind every element present in `lib`, validating structure (parallel
  // arrays of equal length, ascending designators, four equal-length
  // transition components) — FormatError on any violation. The library
  // must outlive this object.
  explicit RelaxationData(const DataLibrary &lib);

  bool has_element(int z) const;
  // The element view for z; RangeError when z is not in the library.
  const Element &element(int z) const;

private:
  static constexpr int kMaxZ = 100;
  std::vector<Element> elements_;
  std::array<int, kMaxZ + 1> index_{}; // z -> elements_ index + 1; 0 = absent
};

} // namespace nse::data
