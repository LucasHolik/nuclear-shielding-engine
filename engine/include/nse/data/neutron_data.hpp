#pragma once

// NeutronData / NeutronThermalData: bind a DataLibrary mapping of
// neutron.bin / neutron_thermal.bin and hand out the z = 0 directory plus
// per-nuclide (per-law) typed views (docs/data_format.md sections 3.4/3.5).
// Views only, NO physics (SRP) — the sibling of RelaxationData: sampling
// and kinematics live in nse/physics from stage N2 on, and Material's
// neutron binding consumes these views to build its flat Sigma_t tables.
//
// Nuclides are addressed by FILE INDEX (1..N); the directory maps indices
// to ZA/AWR/natural abundance so the engine never hard-codes either
// (the atomic_weights.hpp idiom, D2/D4). Lifetime rule (identical to
// CrossSectionTable / bound Material): everything views the DataLibrary's
// mapping — the library must outlive this object.

#include "nse/data/data_library.hpp"
#include "nse/data/linear_xs_table.hpp"
#include "nse/data/neutron_tables.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace nse::data
{

class NeutronData
{
public:
  // Binds the directory and validates its structure (equal-length ZA /
  // AWR / abundance vectors, ascending unique ZA, per-nuclide grid + total
  // present) — FormatError on any violation.
  explicit NeutronData(const DataLibrary &lib);

  std::size_t nuclide_count() const { return za_.size(); }
  // Directory columns, by nuclide index MINUS ONE (0-based accessors over
  // 1-based file indices; callers pass the 1-based index everywhere else).
  std::uint64_t za(std::size_t index) const { return za_[index - 1]; }
  double awr(std::size_t index) const { return awr_[index - 1]; }
  double abundance(std::size_t index) const { return abundance_[index - 1]; }

  // 1-based file index of a ZA; 0 when absent.
  std::size_t index_of_za(std::uint64_t za) const;
  // 1-based file indices of the naturally occurring isotopes of element Z
  // (ascending A). Empty when the library carries none.
  std::vector<std::size_t> isotopes_of_element(int z) const;

  // Per-nuclide views. `index` is the 1-based file index.
  std::span<const double> grid(std::size_t index) const;
  bool has_table(std::size_t index, int table_id) const;
  // A LinearXsTable over any xs_lin table of the nuclide (total, residual,
  // 1000+MT reaction tables); FormatError when absent.
  LinearXsTable xs(std::size_t index, int table_id) const;
  LinearXsTable total(std::size_t index) const;

  const DataLibrary &library() const { return *lib_; }

private:
  const DataLibrary *lib_;
  std::span<const std::uint64_t> za_;
  std::span<const double> awr_;
  std::span<const double> abundance_;
};

class NeutronThermalData
{
public:
  // Binds the thermal-law directory (AWR + thermal_law_id vectors) and
  // validates each law's grid / bound-inelastic tables.
  explicit NeutronThermalData(const DataLibrary &lib);

  std::size_t law_count() const { return law_ids_.size(); }
  std::uint64_t law_id(std::size_t index) const { return law_ids_[index - 1]; }
  double awr(std::size_t index) const { return awr_[index - 1]; }
  // 1-based file index of a thermal_law_id; 0 when absent.
  std::size_t index_of_law(neutron::ThermalLaw law) const;

  std::span<const double> grid(std::size_t index) const;
  // The law's cutoff energy (MeV) — the top of its grid; below it the
  // bound law replaces free-atom elastic for the designated nuclide (D7).
  double cutoff_energy(std::size_t index) const;
  // Bound incoherent-inelastic cross section (barns per bound atom).
  LinearXsTable inelastic_xs(std::size_t index) const;
  // Incoherent-elastic closed-form parameters (section 3.5); present only
  // for laws with an elastic reaction.
  bool has_elastic(std::size_t index) const;
  double elastic_bound_xs(std::size_t index) const;     // sigma_b, barns
  double elastic_debye_waller(std::size_t index) const; // W, 1/MeV

  const DataLibrary &library() const { return *lib_; }

private:
  const DataLibrary *lib_;
  std::span<const std::uint64_t> law_ids_;
  std::span<const double> awr_;
};

} // namespace nse::data
