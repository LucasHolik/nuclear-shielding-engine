#pragma once

// The committed neutron flux-to-dose reference table.
//
// Since Phase 9 G1-D8 the coefficients live in the ENGINE
// (nse::tally::ambient_dose_neutron(), engine/src/tally/dose_tables.cpp); this
// fixture is a one-line forwarder (see flux_to_dose_fixture.hpp for why).
//
// tests/references/flux_to_dose_neutron_ambient.json stays the reference of
// record (see its provenance note; ICRP Publication 74 Table A.42, H*(10)
// ambient dose equivalent per unit neutron fluence, pSv cm^2, transcribed from
// PNNL-19273). The two are kept in sync BY TEST: see "the committed dose
// tables match their references of record" in test_dose.cpp, which transcribes
// the JSON independently and pins every point.

#include "nse/tally/dose_tables.hpp"

namespace nse::test
{

inline const nse::tally::FluxToDoseTable &ambient_dose_table_neutron()
{
  return nse::tally::ambient_dose_neutron();
}

} // namespace nse::test
