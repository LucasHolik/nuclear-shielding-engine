#pragma once

// The committed photon flux-to-dose reference table.
//
// Since Phase 9 G1-D8 the coefficients live in the ENGINE
// (nse::tally::ambient_dose_photon(), engine/src/tally/dose_tables.cpp) — the
// CLI and the Results panel fold a dose too, and a scenario names its table as
// text. This fixture is now a one-line forwarder, so the existing tests keep
// their spelling and no test carries a private copy of the coefficients.
//
// tests/references/flux_to_dose_ambient.json stays the reference of record
// (see its provenance note; ICRU Report 95 Table A.5.1a, kerma-approximation
// ambient dose per fluence, pSv cm^2). The two are kept in sync BY TEST: see
// "the committed dose tables match their references of record" in
// test_dose.cpp, which transcribes the JSON independently and pins every
// point. Forwarding alone would only compare the engine table to itself.

#include "nse/tally/dose_tables.hpp"

namespace nse::test
{

inline const nse::tally::FluxToDoseTable &ambient_dose_table()
{
  return nse::tally::ambient_dose_photon();
}

} // namespace nse::test
