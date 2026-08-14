#include "nse/tally/dose_tables.hpp"

#include <array>

namespace nse::tally
{

// The C++ mirror of tests/references/flux_to_dose_ambient.json (ICRU Report 95
// Table A.5.1a). Keep the two in sync.
const FluxToDoseTable &ambient_dose_photon()
{
  static const FluxToDoseTable photon_table(
      {1.0e-2, 1.5e-2, 2.0e-2, 3.0e-2, 4.0e-2, 5.0e-2, 6.0e-2, 7.0e-2,
       8.0e-2, 1.0e-1, 1.5e-1, 2.0e-1, 3.0e-1, 4.0e-1, 5.0e-1, 6.0e-1,
       8.0e-1, 1.0e0,  1.5e0,  2.0e0,  3.0e0,  4.0e0,  5.0e0,  6.0e0,
       8.0e0,  1.0e1,  1.5e1,  2.0e1,  3.0e1,  4.0e1,  5.0e1},
      {6.75e-2, 1.53e-1, 2.22e-1, 3.10e-1, 3.45e-1, 3.64e-1, 3.85e-1, 4.11e-1,
       4.43e-1, 5.19e-1, 7.48e-1, 9.98e-1, 1.50e0,  2.00e0,  2.46e0,  2.91e0,
       3.73e0,  4.49e0,  6.13e0,  7.54e0,  9.98e0,  1.21e1,  1.42e1,  1.61e1,
       1.99e1,  2.37e1,  3.33e1,  4.32e1,  6.41e1,  8.63e1,  1.09e2});
  return photon_table;
}

// The C++ mirror of tests/references/flux_to_dose_neutron_ambient.json (ICRP
// Publication 74 Table A.42, transcribed from PNNL-19273). Keep in sync.
const FluxToDoseTable &ambient_dose_neutron()
{
  static const FluxToDoseTable neutron_table(
      {1.00e-9, 1.00e-8, 2.53e-8, 1.00e-7, 2.00e-7, 5.00e-7, 1.00e-6, 2.00e-6,
       5.00e-6, 1.00e-5, 2.00e-5, 5.00e-5, 1.00e-4, 2.00e-4, 5.00e-4, 1.00e-3,
       2.00e-3, 5.00e-3, 1.00e-2, 2.00e-2, 3.00e-2, 5.00e-2, 7.00e-2, 1.00e-1,
       1.50e-1, 2.00e-1, 3.00e-1, 5.00e-1, 7.00e-1, 9.00e-1, 1.00e0,  1.20e0,
       2.00e0,  3.00e0,  4.00e0,  5.00e0,  6.00e0,  7.00e0,  8.00e0,  9.00e0,
       1.00e1,  1.20e1,  1.40e1,  1.50e1,  1.60e1,  1.80e1,  2.00e1,  3.00e1,
       5.00e1,  7.50e1,  1.00e2,  1.25e2,  1.50e2,  1.75e2,  2.01e2},
      {6.60, 9.00, 10.6, 12.9, 13.5, 13.6, 13.3, 12.9, 12.0, 11.3, 10.6,
       9.90, 9.40, 8.90, 8.30, 7.90, 7.70, 8.00, 10.5, 16.6, 23.7, 41.1,
       60.0, 88.0, 132,  170,  233,  322,  375,  400,  416,  425,  420,
       412,  408,  405,  400,  405,  409,  420,  440,  480,  520,  540,
       555,  570,  600,  515,  400,  330,  285,  260,  245,  250,  260});
  return neutron_table;
}

namespace
{
// Catalogue order: the order dose_table_names() reports and validate()
// quotes.
constexpr std::array<std::string_view, 2> kNames = {"icru95_photon",
                                                    "icrp74_neutron"};
} // namespace

const FluxToDoseTable *find_dose_table(std::string_view name)
{
  if(name == kNames[0])
    return &ambient_dose_photon();
  if(name == kNames[1])
    return &ambient_dose_neutron();
  return nullptr;
}

std::span<const std::string_view> dose_table_names() { return kNames; }

} // namespace nse::tally
