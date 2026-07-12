#pragma once

// The committed photon flux-to-dose reference table, inlined for tests —
// the C++ mirror of tests/references/flux_to_dose_ambient.json (see the
// provenance note there; ICRU Report 95 Table A.5.1a, kerma-approximation
// ambient dose per fluence, pSv cm^2). Keep the two in sync.

#include "nse/tally/dose.hpp"

#include <vector>

namespace nse::test
{

inline nse::tally::FluxToDoseTable ambient_dose_table()
{
  return nse::tally::FluxToDoseTable(
      {1.0e-2, 1.5e-2, 2.0e-2, 3.0e-2, 4.0e-2, 5.0e-2, 6.0e-2, 7.0e-2,
       8.0e-2, 1.0e-1, 1.5e-1, 2.0e-1, 3.0e-1, 4.0e-1, 5.0e-1, 6.0e-1,
       8.0e-1, 1.0e0,  1.5e0,  2.0e0,  3.0e0,  4.0e0,  5.0e0,  6.0e0,
       8.0e0,  1.0e1,  1.5e1,  2.0e1,  3.0e1,  4.0e1,  5.0e1},
      {6.75e-2, 1.53e-1, 2.22e-1, 3.10e-1, 3.45e-1, 3.64e-1, 3.85e-1,
       4.11e-1, 4.43e-1, 5.19e-1, 7.48e-1, 9.98e-1, 1.50e0,  2.00e0,
       2.46e0,  2.91e0,  3.73e0,  4.49e0,  6.13e0,  7.54e0,  9.98e0,
       1.21e1,  1.42e1,  1.61e1,  1.99e1,  2.37e1,  3.33e1,  4.32e1,
       6.41e1,  8.63e1,  1.09e2});
}

} // namespace nse::test
