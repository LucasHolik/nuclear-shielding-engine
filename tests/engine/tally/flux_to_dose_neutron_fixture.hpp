#pragma once

// The committed neutron flux-to-dose reference table, inlined for tests — the
// C++ mirror of tests/references/flux_to_dose_neutron_ambient.json (see the
// provenance note there; ICRP Publication 74 Table A.42, H*(10) ambient dose
// equivalent per unit neutron fluence, pSv cm^2, transcribed from PNNL-19273).
// Keep the two in sync.

#include "nse/tally/dose.hpp"

#include <vector>

namespace nse::test
{

inline nse::tally::FluxToDoseTable ambient_dose_table_neutron()
{
  return nse::tally::FluxToDoseTable(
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
}

} // namespace nse::test
