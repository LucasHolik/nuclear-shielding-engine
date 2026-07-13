// Phase 7 E1 (W5): the W1 ESTAR acceptance gate re-run for the engine
// materials THROUGH THE FULL C++ STACK — DataLibrary -> Material electron
// binding -> bind-time range integration — against the committed NIST
// ESTAR references (data/electron/). Water, aluminium and lead (the W5
// materials) across the gate window 10 keV - 20 MeV, within the tolerances
// calibrated in W1 (validate_estar.Config; the observed worst cases and
// their physics are documented there): total stopping power 8%, CSDA range
// 10% below 100 keV and 7% above. The Python gate covers all 11 reference
// materials per rebuild; this regression keeps the engine's own value
// stack pinned to the same truth.

#include <catch2/catch_test_macros.hpp>

#include "nse/data/data_library.hpp"
#include "nse/data/material.hpp"

#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#ifdef NSE_TEST_DATA_DIR

using nse::data::DataLibrary;
using nse::data::Material;

namespace
{

// Gate window and tolerances — transcribed from validate_estar.Config.
constexpr double kELo = 0.01, kEHi = 20.0;
constexpr double kLowEBound = 0.1;
constexpr double kStoppingTol = 0.08; // s_col tol; S_rad is < 2% of S here
constexpr double kCsdaLowTol = 0.10;
constexpr double kCsdaTol = 0.07;

// Committed ESTAR columns: E MeV | S_col | S_rad | S_tot (MeV cm2/g) |
// CSDA range (g/cm2).
std::vector<std::array<double, 5>>
parse_estar_file(const std::filesystem::path &path)
{
  std::ifstream in(path);
  REQUIRE(in.good());
  std::string line;
  std::vector<std::array<double, 5>> rows;
  while(std::getline(in, line))
  {
    std::istringstream ss(line);
    std::array<double, 5> row{};
    int n = 0;
    double v;
    while(ss >> v && n < 5)
      row[static_cast<std::size_t>(n++)] = v;
    if(n == 5)
      rows.push_back(row);
  }
  REQUIRE(rows.size() > 50);
  return rows;
}

} // namespace

TEST_CASE("ESTAR regression: engine stopping powers and CSDA ranges",
          "[electron][estar][committed]")
{
  const std::filesystem::path data_dir(NSE_TEST_DATA_DIR);
  const DataLibrary lib =
      DataLibrary::open(data_dir / "processed" / "electron.bin");

  struct Case
  {
    const char *file;
    Material material;
  };
  // Densities are ESTAR's own (each committed file's header), so the
  // per-gram comparison is exact.
  Case cases[] = {
      {"estar_276_Water.txt",
       Material::from_atom_fractions("water", {{1, 2}, {8, 1}}, 1.0)},
      {"estar_013_Al.txt",
       Material::from_atom_fractions("Al", {{13, 1}}, 2.6989)},
      {"estar_082_Pb.txt",
       Material::from_atom_fractions("Pb", {{82, 1}}, 11.35)},
  };

  long compared = 0;
  for(Case &c : cases)
  {
    c.material.bind_electron(lib);
    const double rho = c.material.density();
    const auto rows = parse_estar_file(data_dir / "electron" / c.file);
    for(const auto &row : rows)
    {
      const double e = row[0];
      if(!(kELo <= e && e <= kEHi))
        continue;
      ++compared;

      // Total mass stopping power, engine (MeV/cm -> MeV cm2/g).
      const double s_engine = c.material.electron_stopping_power(e) / rho;
      const double s_ref = row[3];
      REQUIRE(std::abs(s_engine / s_ref - 1.0) <= kStoppingTol);

      // CSDA range, engine (cm -> g/cm2).
      const double r_engine = c.material.electron_csda_range(e) * rho;
      const double tol = e < kLowEBound ? kCsdaLowTol : kCsdaTol;
      REQUIRE(std::abs(r_engine / row[4] - 1.0) <= tol);
    }
  }
  REQUIRE(compared >= 150); // real coverage, not vacuous
}

#endif // NSE_TEST_DATA_DIR
